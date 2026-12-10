#pragma once

#include <opencv2/core/mat.hpp>

#include "navasync/common/result.hpp"

namespace navasync::detail {

/// Convert any decoded raster into the canonical page format: 8-bit, 1 (grey)
/// or 3 (BGR) channels. Alpha is composited onto white, 16-bit samples are
/// scaled, floating point data is assumed to be in [0, 1].
Result<cv::Mat> normalizeRaster(const cv::Mat& src);

}  // namespace navasync::detail
