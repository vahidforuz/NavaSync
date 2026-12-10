#pragma once

#include <cstddef>
#include <filesystem>
#include <memory>
#include <vector>

#include "navasync/common/result.hpp"
#include "navasync/document/import_options.hpp"
#include "navasync/models/document.hpp"

namespace navasync {

namespace detail {
class DocumentSource;
}

/// An opened score document (PDF or raster image).
///
/// The original file bytes are read once and kept in memory, unmodified, for
/// the lifetime of the Document. Pages are decoded/rendered lazily by
/// loadPage(), so large multi-page PDFs do not have to be held in memory as
/// rasters all at once.
///
/// A Document is move-only. It is safe to use different Document objects
/// from different threads; a single Document must not be used concurrently.
class Document {
 public:
  Document(Document&&) noexcept;
  Document& operator=(Document&&) noexcept;
  Document(const Document&) = delete;
  Document& operator=(const Document&) = delete;
  ~Document();

  [[nodiscard]] const DocumentMetadata& metadata() const noexcept;
  [[nodiscard]] std::size_t pageCount() const noexcept;

  /// Metadata of one page without rasterising it.
  [[nodiscard]] Result<PageMetadata> pageMetadata(std::size_t index) const;

  /// Decode (image) or render (PDF) one page. Every call returns a new,
  /// independent raster.
  [[nodiscard]] Result<Page> loadPage(std::size_t index) const;

  /// Load every page in source order.
  [[nodiscard]] Result<std::vector<Page>> loadAllPages() const;

 private:
  friend class DocumentImporter;
  Document(DocumentMetadata metadata, std::unique_ptr<detail::DocumentSource> source);

  DocumentMetadata metadata_;
  std::unique_ptr<detail::DocumentSource> source_;
};

/// Entry point of the import module.
class DocumentImporter {
 public:
  explicit DocumentImporter(ImportOptions options = {});

  [[nodiscard]] const ImportOptions& options() const noexcept { return options_; }

  /// Open a file. The format is detected from the file content.
  ///
  /// Errors: kFileNotFound, kIoError, kInvalidArgument (directory, bad
  /// options), kUnsupportedFormat, kCorruptedData, kPasswordProtected,
  /// kResourceExhausted.
  [[nodiscard]] Result<Document> open(const std::filesystem::path& path) const;

  /// Open in-memory data (`name` is used for diagnostics only).
  [[nodiscard]] Result<Document> openMemory(std::vector<unsigned char> bytes,
                                            const std::filesystem::path& name = {}) const;

  /// Convenience: open() followed by loadAllPages().
  [[nodiscard]] Result<std::vector<Page>> importAllPages(const std::filesystem::path& path) const;

  /// True when this build can read PDFs (compiled with PDFium).
  [[nodiscard]] static bool pdfSupported() noexcept;

 private:
  ImportOptions options_;
};

}  // namespace navasync
