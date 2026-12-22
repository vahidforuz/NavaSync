#include "document_source.hpp"

#if NAVASYNC_HAVE_PDFIUM

#include <cmath>
#include <mutex>
#include <string>

#include <cpp/fpdf_scopers.h>
#include <fpdf_doc.h>
#include <fpdf_edit.h>
#include <fpdfview.h>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "navasync/common/logging.hpp"

namespace navasync::detail {

/// PDFium is not thread-safe: every call into it is serialised by this lock.
std::recursive_mutex& pdfiumMutex() {
  static std::recursive_mutex mutex;
  return mutex;
}

/// Initialise PDFium once per process. FPDF_DestroyLibrary is deliberately
/// never called: other Documents may still be alive during static
/// destruction, and the OS reclaims everything at exit.
void ensurePdfiumInitialised() {
  static std::once_flag once;
  std::call_once(once, [] {
    FPDF_LIBRARY_CONFIG config{};
    config.version = 2;
    config.m_pUserFontPaths = nullptr;
    config.m_pIsolate = nullptr;
    config.m_v8EmbedderSlot = 0;
    FPDF_InitLibraryWithConfig(&config);
    NAVASYNC_LOG(kInfo, "pdf", "PDFium initialised");
  });
}

namespace {

Error pdfiumError(const std::string& context) {
  switch (FPDF_GetLastError()) {
    case FPDF_ERR_FILE: return makeError(ErrorCode::kIoError, context + ": file not readable");
    case FPDF_ERR_FORMAT: return makeError(ErrorCode::kCorruptedData, context + ": not a valid PDF or corrupted");
    case FPDF_ERR_PASSWORD: return makeError(ErrorCode::kPasswordProtected, context + ": password required or incorrect");
    case FPDF_ERR_SECURITY: return makeError(ErrorCode::kUnsupportedFormat, context + ": unsupported security handler");
    case FPDF_ERR_PAGE: return makeError(ErrorCode::kCorruptedData, context + ": page not found or content error");
    default: return makeError(ErrorCode::kCorruptedData, context + ": unknown PDFium error");
  }
}

/// UTF-16LE (as returned by FPDF_GetMetaText) to UTF-8.
std::string utf16leToUtf8(const std::vector<unsigned char>& buf) {
  std::string out;
  const std::size_t units = buf.size() / 2;
  for (std::size_t i = 0; i < units; ++i) {
    std::uint32_t cp = buf[2 * i] | (buf[2 * i + 1] << 8);
    if (cp == 0) break;
    if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < units) {
      const std::uint32_t lo = buf[2 * i + 2] | (buf[2 * i + 3] << 8);
      if (lo >= 0xDC00 && lo <= 0xDFFF) {
        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
        ++i;
      }
    }
    if (cp < 0x80) {
      out += static_cast<char>(cp);
    } else if (cp < 0x800) {
      out += static_cast<char>(0xC0 | (cp >> 6));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
      out += static_cast<char>(0xE0 | (cp >> 12));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
      out += static_cast<char>(0xF0 | (cp >> 18));
      out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
      out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (cp & 0x3F));
    }
  }
  return out;
}

std::string metaText(FPDF_DOCUMENT doc, const char* tag) {
  const unsigned long len = FPDF_GetMetaText(doc, tag, nullptr, 0);
  if (len <= 2) return {};
  std::vector<unsigned char> buf(len);
  FPDF_GetMetaText(doc, tag, buf.data(), len);
  return utf16leToUtf8(buf);
}

class PdfSource final : public DocumentSource {
 public:
  PdfSource(std::vector<unsigned char> bytes, ScopedFPDFDocument doc, std::vector<PageMetadata> pages,
            ImportOptions options)
      : bytes_(std::move(bytes)), doc_(std::move(doc)), pages_(std::move(pages)), options_(std::move(options)) {}

  ~PdfSource() override {
    std::lock_guard lock(pdfiumMutex());
    doc_.reset();  // must happen before bytes_ is released and under the lock
  }

  std::size_t pageCount() const override { return pages_.size(); }

  Result<PageMetadata> pageMetadata(std::size_t index) const override { return pages_[index]; }

  Result<Page> loadPage(std::size_t index) const override {
    const PageMetadata& pm = pages_[index];
    const auto pixels = static_cast<std::size_t>(pm.pixel_width) * static_cast<std::size_t>(pm.pixel_height);
    if (pm.pixel_width <= 0 || pm.pixel_height <= 0) {
      return makeError(ErrorCode::kCorruptedData, "page " + std::to_string(index) + " has an empty size");
    }
    if (pixels > options_.max_page_pixels) {
      return makeError(ErrorCode::kResourceExhausted,
                       "page " + std::to_string(index) + " would need " + std::to_string(pixels) +
                           " pixels at " + std::to_string(pm.dpi_x) + " dpi; limit is " +
                           std::to_string(options_.max_page_pixels));
    }

    std::lock_guard lock(pdfiumMutex());
    NAVASYNC_LOG(kDebug, "pdf", "rendering page " << index << " at " << pm.pixel_width << "x" << pm.pixel_height);
    ScopedFPDFPage page(FPDF_LoadPage(doc_.get(), static_cast<int>(index)));
    if (!page) {
      NAVASYNC_LOG(kWarning, "pdf", "FPDF_LoadPage failed for page " << index << " (PDFium error "
                                                                     << FPDF_GetLastError() << ")");
      return pdfiumError("loading page " + std::to_string(index));
    }
    ScopedFPDFBitmap bitmap(FPDFBitmap_Create(pm.pixel_width, pm.pixel_height, /*alpha=*/0));
    if (!bitmap) {
      return makeError(ErrorCode::kResourceExhausted, "cannot allocate a " + std::to_string(pm.pixel_width) +
                                                          "x" + std::to_string(pm.pixel_height) + " bitmap");
    }
    FPDFBitmap_FillRect(bitmap.get(), 0, 0, pm.pixel_width, pm.pixel_height, 0xFFFFFFFF);
    const int flags = options_.render_pdf_annotations ? FPDF_ANNOT : 0;
    FPDF_RenderPageBitmap(bitmap.get(), page.get(), 0, 0, pm.pixel_width, pm.pixel_height, 0, flags);

    const auto* buffer = static_cast<unsigned char*>(FPDFBitmap_GetBuffer(bitmap.get()));
    const int stride = FPDFBitmap_GetStride(bitmap.get());
    if (buffer == nullptr || stride <= 0) return makeError(ErrorCode::kInternal, "PDFium returned no pixels");
    // Wrap (no copy), then convert into an independent BGR matrix.
    const cv::Mat bgrx(pm.pixel_height, pm.pixel_width, CV_8UC4, const_cast<unsigned char*>(buffer),
                       static_cast<std::size_t>(stride));
    Page out;
    out.metadata = pm;
    try {
      cv::cvtColor(bgrx, out.image, cv::COLOR_BGRA2BGR);
    } catch (const cv::Exception& e) {
      return makeError(ErrorCode::kInternal, std::string("colour conversion failed: ") + e.what());
    }
    NAVASYNC_LOG(kDebug, "pdf", "rendered page " << index << " at " << pm.dpi_x << " dpi ("
                                                  << pm.pixel_width << "x" << pm.pixel_height << ")");
    return out;
  }

 private:
  std::vector<unsigned char> bytes_;  // PDFium reads from this buffer lazily
  ScopedFPDFDocument doc_;
  std::vector<PageMetadata> pages_;
  ImportOptions options_;
};

}  // namespace

bool pdfBackendAvailable() noexcept { return true; }

Result<SourcePtr> openPdfSource(std::vector<unsigned char> bytes, const ImportOptions& options,
                                DocumentMetadata& metadata) {
  ensurePdfiumInitialised();
  std::lock_guard lock(pdfiumMutex());

  ScopedFPDFDocument doc(FPDF_LoadMemDocument64(
      bytes.data(), bytes.size(), options.pdf_password.empty() ? nullptr : options.pdf_password.c_str()));
  if (!doc) return pdfiumError("opening PDF");

  const int count = FPDF_GetPageCount(doc.get());
  if (count <= 0) return makeError(ErrorCode::kCorruptedData, "PDF contains no pages");

  int version = 0;
  if (FPDF_GetFileVersion(doc.get(), &version)) metadata.pdf_version = version;
  metadata.title = metaText(doc.get(), "Title");
  metadata.author = metaText(doc.get(), "Author");
  metadata.subject = metaText(doc.get(), "Subject");
  metadata.creator = metaText(doc.get(), "Creator");
  metadata.producer = metaText(doc.get(), "Producer");
  metadata.creation_date = metaText(doc.get(), "CreationDate");
  metadata.modification_date = metaText(doc.get(), "ModDate");

  std::vector<PageMetadata> pages;
  pages.reserve(static_cast<std::size_t>(count));
  for (int i = 0; i < count; ++i) {
    FS_SIZEF size{};
    if (!FPDF_GetPageSizeByIndexF(doc.get(), i, &size)) return pdfiumError("reading size of page " + std::to_string(i));
    PageMetadata pm;
    pm.index = static_cast<std::size_t>(i);
    pm.width_pt = size.width;   // already reflects /Rotate
    pm.height_pt = size.height;
    {
      ScopedFPDFPage page(FPDF_LoadPage(doc.get(), i));
      if (!page) return pdfiumError("loading page " + std::to_string(i));
      pm.pdf_rotation_deg = FPDFPage_GetRotation(page.get()) * 90;
    }
    pm.dpi_x = pm.dpi_y = options.pdf_dpi;
    pm.dpi_known = true;
    pm.pixel_width = static_cast<int>(std::lround(pm.width_pt / 72.0 * options.pdf_dpi));
    pm.pixel_height = static_cast<int>(std::lround(pm.height_pt / 72.0 * options.pdf_dpi));
    pm.source_channels = 3;
    pm.source_bit_depth = 8;
    pages.push_back(pm);
  }
  metadata.page_count = pages.size();
  NAVASYNC_LOG(kInfo, "pdf", "opened PDF " << metadata.pdf_version / 10 << "." << metadata.pdf_version % 10
                                           << " with " << count << " page(s)");
  return SourcePtr(std::make_unique<PdfSource>(std::move(bytes), std::move(doc), std::move(pages), options));
}

}  // namespace navasync::detail

#else  // !NAVASYNC_HAVE_PDFIUM

namespace navasync::detail {

bool pdfBackendAvailable() noexcept { return false; }

Result<SourcePtr> openPdfSource(std::vector<unsigned char>, const ImportOptions&, DocumentMetadata&) {
  return makeError(ErrorCode::kUnsupportedFormat, "this build of MaestroVision has no PDF support (PDFium disabled)");
}

}  // namespace navasync::detail

#endif
