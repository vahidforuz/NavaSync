#include "binary_ops.hpp"

#include <opencv2/core.hpp>

namespace navasync::detail {

cv::Mat bridgeSinglePixelGaps(const cv::Mat& bin) {
  CV_Assert(bin.type() == CV_8UC1);
  cv::Mat out = bin.clone();
  for (int y = 1; y + 1 < bin.rows; ++y) {
    const auto* up = bin.ptr<unsigned char>(y - 1);
    const auto* row = bin.ptr<unsigned char>(y);
    const auto* down = bin.ptr<unsigned char>(y + 1);
    auto* o = out.ptr<unsigned char>(y);
    for (int x = 1; x + 1 < bin.cols; ++x) {
      if (row[x] != 0) continue;
      // A break is bridged when one neighbour is in the pixel's own row
      // (column) and the other is in the same or an adjacent one: a straight
      // or one-step staircase break. Neighbours both offset to the same side
      // belong to the adjacent row's own break and are left to it.
      const bool l0 = row[x - 1], r0 = row[x + 1];
      const bool lAny = up[x - 1] || l0 || down[x - 1];
      const bool rAny = up[x + 1] || r0 || down[x + 1];
      const bool u0 = up[x], d0 = down[x];
      const bool uAny = up[x - 1] || u0 || up[x + 1];
      const bool dAny = down[x - 1] || d0 || down[x + 1];
      // Fully inked neighbour columns/rows indicate parallel strokes, not a break.
      const bool fullLeft = up[x - 1] && l0 && down[x - 1];
      const bool fullRight = up[x + 1] && r0 && down[x + 1];
      const bool fullAbove = up[x - 1] && u0 && up[x + 1];
      const bool fullBelow = down[x - 1] && d0 && down[x + 1];
      const bool horizontalGap = ((l0 && rAny) || (lAny && r0)) && !u0 && !d0 && !(fullLeft && fullRight);
      const bool verticalGap = ((u0 && dAny) || (uAny && d0)) && !l0 && !r0 && !(fullAbove && fullBelow);
      if (horizontalGap || verticalGap) o[x] = 255;
    }
  }
  return out;
}

}  // namespace navasync::detail
