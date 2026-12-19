#pragma once

#include <cstddef>
#include <memory>
#include <mutex>
#include <vector>

#include "navasync/common/result.hpp"
#include "navasync/document/import_options.hpp"
#include "navasync/models/document.hpp"

namespace navasync::detail {

/// Backend of a Document (one implementation per container family).
class DocumentSource {
 public:
  virtual ~DocumentSource() = default;
  [[nodiscard]] virtual std::size_t pageCount() const = 0;
  /// Precondition: index < pageCount().
  [[nodiscard]] virtual Result<PageMetadata> pageMetadata(std::size_t index) const = 0;
  /// Precondition: index < pageCount().
  [[nodiscard]] virtual Result<Page> loadPage(std::size_t index) const = 0;
};

using SourcePtr = std::unique_ptr<DocumentSource>;

/// PNG / JPEG / TIFF (multi-page TIFF supported). Fills format-specific
/// fields of `metadata`.
Result<SourcePtr> openImageSource(std::vector<unsigned char> bytes, SourceFormat format,
                                  const ImportOptions& options, DocumentMetadata& metadata);

/// PDF through PDFium (returns kUnsupportedFormat when built without it).
Result<SourcePtr> openPdfSource(std::vector<unsigned char> bytes, const ImportOptions& options,
                                DocumentMetadata& metadata);

bool pdfBackendAvailable() noexcept;

#if NAVASYNC_HAVE_PDFIUM
/// PDFium is not thread-safe: every call into it (import and the Step 21.5
/// PDF writer) is serialised by this lock, after ensurePdfiumInitialised().
std::recursive_mutex& pdfiumMutex();
void ensurePdfiumInitialised();
#endif

}  // namespace navasync::detail
