#pragma once

// Internal geometry helpers shared by the symbol recognisers.

#include <algorithm>
#include <cmath>
#include <vector>

#include <opencv2/core.hpp>

namespace navasync::detail {

/// Linear ramp: 0 at lo, 1 at hi (lo > hi gives a decreasing ramp).
inline double ramp(double x, double lo, double hi) {
  if (lo == hi) return x >= hi ? 1.0 : 0.0;
  return std::clamp((x - lo) / (hi - lo), 0.0, 1.0);
}

/// Gaussian bell with value 1 at mu.
inline double bell(double x, double mu, double sigma) {
  const double z = (x - mu) / sigma;
  return std::exp(-0.5 * z * z);
}

inline double iou(const cv::Rect& a, const cv::Rect& b) {
  const double inter = (a & b).area();
  const double uni = a.area() + b.area() - inter;
  return uni > 0 ? inter / uni : 0.0;
}

/// Fraction of a's area covered by b.
inline double coveredBy(const cv::Rect& a, const cv::Rect& b) {
  return a.area() > 0 ? static_cast<double>((a & b).area()) / a.area() : 0.0;
}

inline cv::Point2d rectCenter(const cv::Rect& r) {
  return {r.x + (r.width - 1) / 2.0, r.y + (r.height - 1) / 2.0};
}

/// Geometric mean of positive scores.
inline double geometricMean(std::initializer_list<double> values) {
  double logSum = 0;
  for (double v : values) {
    if (v <= 0) return 0.0;
    logSum += std::log(v);
  }
  return std::exp(logSum / static_cast<double>(values.size()));
}

/// Shape statistics of a binary mask (non-zero = foreground).
struct ShapeStats {
  double area = 0;
  cv::Rect bbox;            // in mask coordinates
  cv::Point2d centroid;     // in mask coordinates
  double major = 0;         // semi-axes of the moment-equivalent ellipse
  double minor = 0;
  double angle_deg = 0;     // orientation of the major axis (0 = horizontal)
  double ellipse_fit = 0;   // area / (π · major · minor): 1 for an ellipse
  double solidity = 0;      // area / convex hull area
  double bbox_fill = 0;     // area / bbox area
};

ShapeStats measureShape(const cv::Mat& mask);

/// Elliptical structuring element of the given diameters (≥ 1).
cv::Mat ellipseKernel(int width, int height);

/// Longest vertical ink run in column x that overlaps rows [y0, y1]
/// (searching at most `reach` rows beyond them), bridging interruptions of
/// up to `max_gap` blank rows. Returns {top, bottom} rows, or {1, 0} (empty)
/// when the column has no ink in [y0, y1].
std::pair<int, int> verticalRunThrough(const cv::Mat& binary, int x, int y0, int y1, int reach, int max_gap = 0);

/// Bounding box of non-zero pixels of `mask` inside `roi` (mask coordinates);
/// empty rect if none.
cv::Rect nonZeroBounds(const cv::Mat& mask, const cv::Rect& roi);

/// Clip r to the image rectangle.
inline cv::Rect clip(const cv::Rect& r, const cv::Size& size) { return r & cv::Rect(0, 0, size.width, size.height); }

}  // namespace navasync::detail
