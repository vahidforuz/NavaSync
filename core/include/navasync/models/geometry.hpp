#pragma once

#include <opencv2/core/matx.hpp>
#include <opencv2/core/types.hpp>

namespace navasync {

/// Affine mapping between the pixel coordinates of two images (pixel centres
/// at integer coordinates), e.g. from an imported page to its deskewed
/// version. Keeps both directions so that results found on a processed image
/// can be mapped back onto the original scan.
struct CoordinateTransform {
  cv::Matx23d forward = cv::Matx23d(1, 0, 0, 0, 1, 0);  // source → target
  cv::Matx23d inverse = cv::Matx23d(1, 0, 0, 0, 1, 0);  // target → source
  cv::Size source_size;
  cv::Size target_size;

  static CoordinateTransform identity(cv::Size size);
  /// Build from a forward matrix (the inverse is computed).
  static CoordinateTransform fromForward(const cv::Matx23d& forward, cv::Size source, cv::Size target);

  [[nodiscard]] cv::Point2d toTarget(cv::Point2d p) const;
  [[nodiscard]] cv::Point2d toSource(cv::Point2d p) const;

  /// `this` followed by `next` (next.source_size must equal target_size).
  [[nodiscard]] CoordinateTransform then(const CoordinateTransform& next) const;

  [[nodiscard]] bool isIdentity(double tolerance = 1e-9) const;
};

}  // namespace navasync
