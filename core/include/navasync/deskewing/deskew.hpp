#pragma once

#include <string>
#include <utility>
#include <vector>

#include <opencv2/core/mat.hpp>

#include "navasync/common/result.hpp"
#include "navasync/models/geometry.hpp"

namespace navasync {

/// Configuration of skew and orientation detection.
///
/// Angle convention: a positive skew angle means the staff lines rise to the
/// right as displayed (content rotated counter-clockwise). Orientation is the
/// clockwise quarter-turn (0, 90, 180, 270) by which the content is rotated
/// relative to upright; correction applies the opposite rotation.
struct DeskewConfig {
  /// Search range for the skew angle: [-max_skew_deg, +max_skew_deg].
  double max_skew_deg = 10.0;
  double coarse_step_deg = 0.25;
  double fine_step_deg = 0.01;
  /// Skew angles with a smaller magnitude are reported but not corrected.
  double min_correction_deg = 0.05;
  /// Estimates with a lower confidence are reported but not applied.
  double min_confidence = 0.3;
  /// Minimum horizontal run (px) for a pixel to count as line evidence;
  /// 0 = automatic (max(8, width / 150)).
  int min_run_length = 0;
  /// Upper bound on evidence points (deterministically subsampled).
  int max_sample_points = 400000;
  /// Profile peakiness (normalised to 1 for uniform ink) considered strong.
  double strong_peakiness = 6.0;

  /// Detect 90/180/270 degree rotations.
  bool detect_orientation = true;
  /// Required ratio of horizontal vs vertical line evidence to decide
  /// between 0/180 and 90/270.
  double quarter_turn_min_ratio = 1.5;
  /// Required ratio of left vs right symbol density at the ends of staves
  /// (clefs, key and time signatures sit at the left) to decide upright vs
  /// upside down.
  double upside_down_min_ratio = 1.3;

  [[nodiscard]] Status validate() const;
};

/// Skew estimate produced by the projection-profile search.
struct SkewEstimate {
  double angle_deg = 0.0;
  double confidence = 0.0;  // 0..1
  double peakiness = 0.0;   // profile sharpness at the best angle (1 = uniform)
  std::size_t evidence_points = 0;
  bool at_search_limit = false;
  /// (angle, score) pairs of the coarse search, for debugging/plots.
  std::vector<std::pair<double, double>> profile;
};

/// Estimate the dominant near-horizontal line angle of a binary image
/// (CV_8UC1, ink = 255).
Result<SkewEstimate> estimateSkew(const cv::Mat& binary, const DeskewConfig& config = {});

/// Full deskew decision for one page.
struct DeskewResult {
  /// Detected skew (after orientation correction), degrees, see DeskewConfig.
  double skew_angle_deg = 0.0;
  double skew_confidence = 0.0;
  /// Detected clockwise content rotation: 0, 90, 180 or 270.
  int orientation_deg = 0;
  double orientation_confidence = 0.0;
  bool skew_corrected = false;
  bool orientation_corrected = false;
  /// False when a warning was raised about the reliability of the estimate.
  bool reliable = true;
  std::vector<std::string> warnings;

  /// Maps input pixel coordinates to output pixel coordinates (and back).
  CoordinateTransform transform;
  /// Corrected images (empty when the corresponding input was empty).
  cv::Mat binary;
  cv::Mat gray;
  cv::Mat color;
};

class Deskewer {
 public:
  explicit Deskewer(DeskewConfig config = {});
  [[nodiscard]] const DeskewConfig& config() const noexcept { return config_; }

  /// Decide orientation and skew from `binary` and compute the transform,
  /// without warping any image (result images are left empty).
  [[nodiscard]] Result<DeskewResult> estimate(const cv::Mat& binary) const;

  /// estimate() and then warp `binary` and, if given, `gray`/`color`
  /// (same size as `binary`). Inputs are never modified.
  [[nodiscard]] Result<DeskewResult> run(const cv::Mat& binary, const cv::Mat& gray = {},
                                         const cv::Mat& color = {}) const;

  /// Apply a transform to an image. Binary images (`is_binary`) are
  /// interpolated linearly and re-thresholded with a black border; others
  /// use linear interpolation with a white border. Exact quarter turns are
  /// applied losslessly.
  [[nodiscard]] static Result<cv::Mat> warp(const cv::Mat& image, const CoordinateTransform& transform,
                                            bool is_binary);

  /// Transform that rotates content by `orientation_deg` counter-clockwise
  /// (undoing a clockwise rotation) followed by a skew correction of
  /// `skew_deg`, with the canvas enlarged so that nothing is clipped.
  [[nodiscard]] static CoordinateTransform correctionTransform(cv::Size source, int orientation_deg, double skew_deg);

 private:
  DeskewConfig config_;
};

}  // namespace navasync
