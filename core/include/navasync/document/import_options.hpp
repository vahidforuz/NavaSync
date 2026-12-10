#pragma once

#include <cstddef>
#include <string>

#include "navasync/common/result.hpp"

namespace navasync {

/// Configuration of DocumentImporter.
struct ImportOptions {
  static constexpr double kDefaultDpi = 300.0;
  static constexpr double kMinDpi = 36.0;
  static constexpr double kMaxDpi = 1200.0;

  /// Resolution used to rasterise PDF pages.
  double pdf_dpi = kDefaultDpi;
  /// Resolution assumed for raster images without density information.
  double fallback_image_dpi = kDefaultDpi;
  /// Upper bound on pixels per page (protects mobile devices against
  /// pathological page sizes). Pages exceeding it fail with
  /// ErrorCode::kResourceExhausted.
  std::size_t max_page_pixels = 100'000'000;
  /// Upper bound on input file size in bytes (the file is read into memory).
  std::size_t max_file_bytes = 512ull * 1024 * 1024;
  /// Render PDF annotations (e.g. stamps) together with page content.
  bool render_pdf_annotations = true;
  /// Password for encrypted PDFs (empty: none).
  std::string pdf_password;

  /// Checks ranges; returns kInvalidArgument with an explanation otherwise.
  [[nodiscard]] Status validate() const;
};

}  // namespace navasync
