#include "recognition/detail/shape_utils.hpp"

#include <opencv2/imgproc.hpp>

namespace navasync::detail {

ShapeStats measureShape(const cv::Mat& mask) {
  ShapeStats s;
  const cv::Moments m = cv::moments(mask, true);
  s.area = m.m00;
  if (s.area <= 0) return s;
  s.centroid = {m.m10 / m.m00, m.m01 / m.m00};
  const double a = m.mu20 / m.m00, b = m.mu11 / m.m00, c = m.mu02 / m.m00;
  const double disc = std::sqrt(std::max(0.0, (a - c) * (a - c) / 4 + b * b));
  const double l1 = (a + c) / 2 + disc, l2 = std::max(1e-9, (a + c) / 2 - disc);
  // A uniform ellipse with semi-axes A, B has variances A²/4, B²/4.
  s.major = 2 * std::sqrt(l1);
  s.minor = 2 * std::sqrt(l2);
  s.angle_deg = 0.5 * std::atan2(2 * b, a - c) * 180.0 / CV_PI;
  s.ellipse_fit = s.area / (CV_PI * s.major * s.minor);

  std::vector<cv::Point> pts;
  cv::findNonZero(mask, pts);
  s.bbox = cv::boundingRect(pts);
  s.bbox_fill = s.area / std::max(1, s.bbox.area());
  std::vector<cv::Point> hull;
  cv::convexHull(pts, hull);
  // Hull of pixel centres underestimates the pixel area by about half the
  // perimeter; compensate so that solid convex shapes score ≈ 1.
  const double hullArea = cv::contourArea(hull) + cv::arcLength(hull, true) / 2.0 + 1.0;
  s.solidity = std::min(1.0, s.area / hullArea);
  return s;
}

cv::Mat ellipseKernel(int width, int height) {
  return cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(std::max(1, width), std::max(1, height)));
}

std::pair<int, int> verticalRunThrough(const cv::Mat& binary, int x, int y0, int y1, int reach) {
  if (x < 0 || x >= binary.cols) return {1, 0};
  y0 = std::max(0, y0);
  y1 = std::min(binary.rows - 1, y1);
  std::pair<int, int> best{1, 0};
  int y = y0;
  while (y <= y1) {
    if (binary.at<unsigned char>(y, x) == 0) {
      ++y;
      continue;
    }
    int top = y, bottom = y;
    const int minTop = std::max(0, y0 - reach), maxBottom = std::min(binary.rows - 1, y1 + reach);
    while (top - 1 >= minTop && binary.at<unsigned char>(top - 1, x) != 0) --top;
    while (bottom + 1 <= maxBottom && binary.at<unsigned char>(bottom + 1, x) != 0) ++bottom;
    if (bottom - top > best.second - best.first) best = {top, bottom};
    y = bottom + 1;
  }
  return best;
}

cv::Rect nonZeroBounds(const cv::Mat& mask, const cv::Rect& roi) {
  std::vector<cv::Point> pts;
  cv::findNonZero(mask(roi), pts);
  if (pts.empty()) return {};
  return cv::boundingRect(pts) + roi.tl();
}

}  // namespace navasync::detail
