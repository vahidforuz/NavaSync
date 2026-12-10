#pragma once

#include <span>
#include <vector>

#include "navasync/models/document.hpp"

namespace navasync::detail {

/// Header facts read directly from a raster file, independent of the decoder.
struct RasterHeaderInfo {
  int width = 0;
  int height = 0;
  int channels = 0;        // samples per pixel, 0 if unknown
  int bits_per_sample = 0; // 0 if unknown
  double dpi_x = 0.0;
  double dpi_y = 0.0;
  bool dpi_known = false;
};

/// Parse PNG (IHDR, pHYs), JPEG (SOFn, JFIF APP0) or TIFF (every IFD of the
/// chain: ImageWidth/Length, BitsPerSample, SamplesPerPixel, X/YResolution,
/// ResolutionUnit). Returns one entry per page (several for multi-page TIFF);
/// fields stay zero when absent. Robust against truncated/malformed input.
std::vector<RasterHeaderInfo> parseRasterHeaders(std::span<const unsigned char> bytes,
                                                 SourceFormat format);

}  // namespace navasync::detail
