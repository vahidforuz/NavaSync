#include "navasync/document/document.hpp"

#include <cstdio>
#include <fstream>
#include <system_error>

#include "document_source.hpp"
#include "navasync/common/logging.hpp"
#include "navasync/document/format_detection.hpp"

namespace navasync {

// ---------------------------------------------------------------- options

Status ImportOptions::validate() const {
  auto dpiOk = [](double dpi) { return dpi >= kMinDpi && dpi <= kMaxDpi; };
  if (!dpiOk(pdf_dpi)) {
    return makeError(ErrorCode::kInvalidArgument, "pdf_dpi must be within [36, 1200], got " + std::to_string(pdf_dpi));
  }
  if (!dpiOk(fallback_image_dpi)) {
    return makeError(ErrorCode::kInvalidArgument,
                     "fallback_image_dpi must be within [36, 1200], got " + std::to_string(fallback_image_dpi));
  }
  if (max_page_pixels == 0) return makeError(ErrorCode::kInvalidArgument, "max_page_pixels must be positive");
  if (max_file_bytes == 0) return makeError(ErrorCode::kInvalidArgument, "max_file_bytes must be positive");
  return okStatus();
}

// ---------------------------------------------------------------- Document

Document::Document(DocumentMetadata metadata, std::unique_ptr<detail::DocumentSource> source)
    : metadata_(std::move(metadata)), source_(std::move(source)) {}
Document::Document(Document&&) noexcept = default;
Document& Document::operator=(Document&&) noexcept = default;
Document::~Document() = default;

const DocumentMetadata& Document::metadata() const noexcept { return metadata_; }

std::size_t Document::pageCount() const noexcept { return source_ ? source_->pageCount() : 0; }

Result<PageMetadata> Document::pageMetadata(std::size_t index) const {
  if (index >= pageCount()) {
    return makeError(ErrorCode::kOutOfRange,
                     "page index " + std::to_string(index) + " >= page count " + std::to_string(pageCount()));
  }
  return source_->pageMetadata(index);
}

Result<Page> Document::loadPage(std::size_t index) const {
  if (index >= pageCount()) {
    return makeError(ErrorCode::kOutOfRange,
                     "page index " + std::to_string(index) + " >= page count " + std::to_string(pageCount()));
  }
  return source_->loadPage(index);
}

Result<std::vector<Page>> Document::loadAllPages() const {
  std::vector<Page> pages;
  pages.reserve(pageCount());
  for (std::size_t i = 0; i < pageCount(); ++i) {
    auto page = loadPage(i);
    if (!page) return page.error();
    pages.push_back(std::move(page).value());
  }
  return pages;
}

// ---------------------------------------------------------------- Importer

namespace {

std::string fnv1a64Hex(const std::vector<unsigned char>& bytes) {
  std::uint64_t h = 0xcbf29ce484222325ull;
  for (unsigned char b : bytes) {
    h ^= b;
    h *= 0x100000001b3ull;
  }
  char buf[17];
  std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(h));
  return buf;
}

}  // namespace

DocumentImporter::DocumentImporter(ImportOptions options) : options_(std::move(options)) {}

bool DocumentImporter::pdfSupported() noexcept { return detail::pdfBackendAvailable(); }

Result<Document> DocumentImporter::open(const std::filesystem::path& path) const {
  if (auto st = options_.validate(); !st) return st.error();
  namespace fs = std::filesystem;
  std::error_code ec;
  const auto status = fs::status(path, ec);
  if (ec || !fs::exists(status)) {
    if (ec && ec != std::errc::no_such_file_or_directory) {
      return makeError(ErrorCode::kIoError, "cannot stat '" + path.string() + "': " + ec.message());
    }
    return makeError(ErrorCode::kFileNotFound, "file not found: '" + path.string() + "'");
  }
  if (fs::is_directory(status)) {
    return makeError(ErrorCode::kInvalidArgument, "'" + path.string() + "' is a directory");
  }
  if (!fs::is_regular_file(status)) {
    return makeError(ErrorCode::kInvalidArgument, "'" + path.string() + "' is not a regular file");
  }
  const auto size = fs::file_size(path, ec);
  if (ec) return makeError(ErrorCode::kIoError, "cannot read size of '" + path.string() + "': " + ec.message());
  if (size > options_.max_file_bytes) {
    return makeError(ErrorCode::kResourceExhausted, "'" + path.string() + "' is " + std::to_string(size) +
                                                        " bytes; limit is " + std::to_string(options_.max_file_bytes));
  }

  std::vector<unsigned char> bytes(static_cast<std::size_t>(size));
  {
    std::ifstream in(path, std::ios::binary);
    if (!in) return makeError(ErrorCode::kIoError, "cannot open '" + path.string() + "' for reading");
    if (size > 0 && !in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size))) {
      return makeError(ErrorCode::kIoError, "failed reading '" + path.string() + "'");
    }
  }
  return openMemory(std::move(bytes), path);
}

Result<Document> DocumentImporter::openMemory(std::vector<unsigned char> bytes,
                                              const std::filesystem::path& name) const {
  if (auto st = options_.validate(); !st) return st.error();
  const std::string label = name.empty() ? std::string("<memory>") : name.string();
  if (bytes.empty()) return makeError(ErrorCode::kCorruptedData, "'" + label + "' is empty");
  if (bytes.size() > options_.max_file_bytes) {
    return makeError(ErrorCode::kResourceExhausted, "'" + label + "' exceeds max_file_bytes");
  }

  const SourceFormat format = detectFormat(bytes);
  if (format == SourceFormat::kUnknown) {
    const SourceFormat claimed = formatFromExtension(name);
    if (claimed != SourceFormat::kUnknown) {
      return makeError(ErrorCode::kCorruptedData, "'" + label + "' has a ." + std::string(toString(claimed)) +
                                                      " extension but its content is not a valid " +
                                                      std::string(toString(claimed)) + " file");
    }
    return makeError(ErrorCode::kUnsupportedFormat,
                     "'" + label + "' is not a supported format (PDF, PNG, JPEG, TIFF)");
  }

  DocumentMetadata metadata;
  metadata.source_path = name;
  metadata.format = format;
  metadata.file_size_bytes = bytes.size();
  metadata.content_hash = fnv1a64Hex(bytes);

  auto source = format == SourceFormat::kPdf ? detail::openPdfSource(std::move(bytes), options_, metadata)
                                             : detail::openImageSource(std::move(bytes), format, options_, metadata);
  if (!source) {
    NAVASYNC_LOG(kWarning, "import", "failed to open '" << label << "': " << source.error().describe());
    Error err = source.error();
    err.message = "'" + label + "': " + err.message;
    return err;
  }
  metadata.page_count = (*source)->pageCount();
  NAVASYNC_LOG(kInfo, "import", "opened '" << label << "' (" << toString(format) << ", " << metadata.page_count
                                           << " page(s), " << metadata.file_size_bytes << " bytes)");
  return Document(std::move(metadata), std::move(source).value());
}

Result<std::vector<Page>> DocumentImporter::importAllPages(const std::filesystem::path& path) const {
  auto doc = open(path);
  if (!doc) return doc.error();
  return doc->loadAllPages();
}

}  // namespace navasync
