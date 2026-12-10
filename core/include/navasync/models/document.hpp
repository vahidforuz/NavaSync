#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

#include <opencv2/core/mat.hpp>

namespace navasync {

/// Container format of an imported file, detected from its content (magic
/// bytes), never from its extension alone.
enum class SourceFormat : int { kUnknown = 0, kPdf = 1, kPng = 2, kJpeg = 3, kTiff = 4 };

std::string_view toString(SourceFormat format) noexcept;

/// Document-level metadata extracted at import time.
struct DocumentMetadata {
  std::filesystem::path source_path;
  SourceFormat format = SourceFormat::kUnknown;
  std::uintmax_t file_size_bytes = 0;
  /// FNV-1a 64-bit hash of the original file bytes (16 hex digits). Allows
  /// callers to verify that the source was not modified between runs.
  std::string content_hash;
  std::size_t page_count = 0;

  // PDF "Info" dictionary entries (UTF-8; empty when absent or for images).
  std::string title;
  std::string author;
  std::string subject;
  std::string creator;
  std::string producer;
  std::string creation_date;
  std::string modification_date;
  /// PDF version times ten (17 => PDF 1.7); 0 for raster images.
  int pdf_version = 0;
};

/// Page-level metadata. Indexes are 0-based and follow the source order.
struct PageMetadata {
  std::size_t index = 0;

  /// Physical page size in PostScript points (1/72 inch). For PDFs this is the
  /// effective (rotation-applied) page size; for raster images it is derived
  /// from the pixel size and resolution.
  double width_pt = 0.0;
  double height_pt = 0.0;
  /// PDF /Rotate value (0, 90, 180, 270); always 0 for raster images.
  int pdf_rotation_deg = 0;

  /// Size of the raster delivered by Document::loadPage().
  int pixel_width = 0;
  int pixel_height = 0;
  /// Resolution of the raster in dots per inch.
  double dpi_x = 0.0;
  double dpi_y = 0.0;
  /// True when the resolution was read from the file (image density tags) or
  /// chosen for rendering (PDF); false when ImportOptions::fallback_image_dpi
  /// was assumed.
  bool dpi_known = false;

  /// Channel count and bit depth of the source raster before normalisation
  /// (e.g. 4 / 16 for a 16-bit RGBA PNG, 1 / 1 for a bilevel TIFF as decoded).
  int source_channels = 0;
  int source_bit_depth = 0;
};

/// One raster page.
///
/// `image` is always 8-bit, either 1 channel (grey) or 3 channels (BGR).
/// Transparent pixels are composited onto white and 16-bit samples are scaled
/// to 8 bits; the source characteristics remain in `metadata`.
///
/// Ownership contract: processing stages take the page image by const
/// reference and always produce new matrices, so an imported page is never
/// modified downstream.
struct Page {
  PageMetadata metadata;
  cv::Mat image;
};

}  // namespace navasync
