#pragma once

#include <vector>

#include <opencv2/core/mat.hpp>

#include "navasync/common/result.hpp"
#include "navasync/models/staff.hpp"

namespace navasync {

/// Vertical run-length statistics of a binary page (ink = 255).
struct RunLengthStatistics {
  /// Most frequent vertical ink run: the dominant staff line thickness.
  int line_thickness = 0;
  /// Most frequent ink + following paper run: the dominant interline.
  int interline = 0;
  /// All prominent interline peaks (several staff sizes), ascending.
  std::vector<int> interline_candidates;
  std::vector<int> ink_run_histogram;   // index = run length
  std::vector<int> pair_run_histogram;  // index = ink run + paper run
};

/// Compute vertical run-length statistics (runs longer than `max_run` are
/// ignored; 0 = height / 4).
Result<RunLengthStatistics> computeRunLengthStatistics(const cv::Mat& binary, int max_run = 0);

struct StaffDetectionConfig {
  /// Interline search range in pixels; 0 = derived from the image.
  int min_interline = 0;
  int max_interline = 0;
  /// Horizontal opening kernel = factor × smallest interline (removes
  /// noteheads, stems, text and ledger lines from the line evidence).
  double opening_length_factor = 3.0;
  /// Slice width = factor × smallest interline.
  double slice_width_factor = 3.0;
  /// Minimum fraction of a slice's width a row must fill to be a line candidate.
  double min_row_fill = 0.5;
  /// Maximum line thickness as a multiple of the dominant thickness (beams,
  /// which are much thicker, are rejected); also capped at 0.5 interline.
  double max_thickness_factor = 2.5;
  /// Relative tolerance on the regularity of line spacing inside a staff.
  double spacing_tolerance = 0.2;
  /// Allow one interior line to be missing in a slice (gap, beam overlap).
  bool allow_missing_interior_line = true;
  /// Fragments may be linked across this many empty slices.
  int max_gap_slices = 3;
  /// Separate pieces of one staff are merged across gaps up to this many interlines.
  double max_merge_gap_interlines = 20.0;
  /// Minimum staff length in interlines.
  double min_staff_length_interlines = 5.0;
  /// Staves below this confidence are dropped (with a warning).
  double min_confidence = 0.35;
  /// Step between line samples in pixels; 0 = half the interline.
  int sample_step = 0;

  [[nodiscard]] Status validate() const;
};

/// Detects five-line staves in a binary (ink = 255) image, normally the
/// deskewed output of the Deskewer. The input is not modified.
class StaffDetector {
 public:
  explicit StaffDetector(StaffDetectionConfig config = {});
  [[nodiscard]] const StaffDetectionConfig& config() const noexcept { return config_; }
  [[nodiscard]] Result<StaffDetectionResult> detect(const cv::Mat& binary) const;

 private:
  StaffDetectionConfig config_;
};

struct StaffOverlayOptions {
  bool draw_bounds = true;
  bool draw_labels = true;
  bool mark_interpolated = true;  // draw interpolated samples in grey
  int line_thickness = 1;
};

/// Debug visualisation: background (grey, BGR or binary with ink = 255,
/// which is shown as black on white) with every detected staff line drawn in
/// a per-staff colour, bounding boxes and "S<index>/sys<system>" labels.
Result<cv::Mat> drawStaffOverlay(const cv::Mat& background, const StaffDetectionResult& result,
                                 bool background_is_binary, const StaffOverlayOptions& options = {});

}  // namespace navasync
