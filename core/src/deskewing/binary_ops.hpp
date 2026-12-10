#pragma once

#include <opencv2/core/mat.hpp>

namespace navasync::detail {

/// Fill background pixels that sit in a one-pixel break of a thin stroke.
///
/// Interpolated rotation breaks thin lines at isolated columns where their
/// staircase steps (possibly jumping one row). A pixel is filled when it has
/// ink on both sides along one axis (the neighbours may be offset by one
/// pixel across that axis) and no ink directly beside it across the axis.
/// Two parallel strokes separated by a one-pixel channel are never merged.
cv::Mat bridgeSinglePixelGaps(const cv::Mat& binary);

}  // namespace navasync::detail
