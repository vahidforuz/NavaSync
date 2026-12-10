#pragma once

#include <opencv2/core.hpp>

namespace navasync::test {

/// Pixel-level agreement between a predicted binary mask and ground truth
/// (both CV_8UC1, non-zero = foreground).
struct MaskScore {
  double precision = 0;
  double recall = 0;
  double f1 = 0;
  double accuracy = 0;
};

inline MaskScore scoreMask(const cv::Mat& predicted, const cv::Mat& truth) {
  cv::Mat p = predicted > 0, t = truth > 0;
  const double tp = cv::countNonZero(p & t);
  const double fp = cv::countNonZero(p & ~t);
  const double fn = cv::countNonZero(~p & t);
  const double total = static_cast<double>(p.total());
  MaskScore s;
  s.precision = tp + fp > 0 ? tp / (tp + fp) : 1.0;
  s.recall = tp + fn > 0 ? tp / (tp + fn) : 1.0;
  s.f1 = s.precision + s.recall > 0 ? 2 * s.precision * s.recall / (s.precision + s.recall) : 0.0;
  s.accuracy = (total - fp - fn) / total;
  return s;
}

/// Fraction of `truth` foreground pixels that are also set in `predicted`.
inline double coverage(const cv::Mat& predicted, const cv::Mat& truth) {
  const double n = cv::countNonZero(truth);
  return n > 0 ? cv::countNonZero((predicted > 0) & (truth > 0)) / n : 1.0;
}

}  // namespace navasync::test
