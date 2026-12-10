#include "navasync/models/geometry.hpp"

#include <cmath>

#include <opencv2/core.hpp>

namespace navasync {

namespace {
cv::Matx33d toHomogeneous(const cv::Matx23d& m) {
  return {m(0, 0), m(0, 1), m(0, 2), m(1, 0), m(1, 1), m(1, 2), 0, 0, 1};
}
cv::Matx23d fromHomogeneous(const cv::Matx33d& m) {
  return {m(0, 0), m(0, 1), m(0, 2), m(1, 0), m(1, 1), m(1, 2)};
}
cv::Point2d apply(const cv::Matx23d& m, cv::Point2d p) {
  return {m(0, 0) * p.x + m(0, 1) * p.y + m(0, 2), m(1, 0) * p.x + m(1, 1) * p.y + m(1, 2)};
}
}  // namespace

CoordinateTransform CoordinateTransform::identity(cv::Size size) {
  CoordinateTransform t;
  t.source_size = size;
  t.target_size = size;
  return t;
}

CoordinateTransform CoordinateTransform::fromForward(const cv::Matx23d& forward, cv::Size source, cv::Size target) {
  CoordinateTransform t;
  t.forward = forward;
  t.inverse = fromHomogeneous(toHomogeneous(forward).inv());
  t.source_size = source;
  t.target_size = target;
  return t;
}

cv::Point2d CoordinateTransform::toTarget(cv::Point2d p) const { return apply(forward, p); }

cv::Point2d CoordinateTransform::toSource(cv::Point2d p) const { return apply(inverse, p); }

CoordinateTransform CoordinateTransform::then(const CoordinateTransform& next) const {
  CoordinateTransform t;
  t.forward = fromHomogeneous(toHomogeneous(next.forward) * toHomogeneous(forward));
  t.inverse = fromHomogeneous(toHomogeneous(inverse) * toHomogeneous(next.inverse));
  t.source_size = source_size;
  t.target_size = next.target_size;
  return t;
}

bool CoordinateTransform::isIdentity(double tolerance) const {
  const cv::Matx23d id(1, 0, 0, 0, 1, 0);
  for (int r = 0; r < 2; ++r) {
    for (int c = 0; c < 3; ++c) {
      if (std::abs(forward(r, c) - id(r, c)) > tolerance) return false;
    }
  }
  return source_size == target_size;
}

}  // namespace navasync
