#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include <opencv2/core/mat.hpp>

#include "navasync/common/result.hpp"
#include "navasync/models/staff.hpp"

namespace navasync {

struct StaffRemovalConfig {
  /// Disable to pass the binary image through unchanged (recognition
  /// algorithms that work with staff lines present).
  bool enabled = true;
  /// A vertical run crossing a line is pure staff line when its length is at
  /// most max(thickness + run_extra, run_factor × thickness).
  double run_factor = 1.25;
  int run_extra = 1;
  /// Tolerance (px) around the expected line band when locating the run.
  double band_tolerance = 1.5;
  /// Restore runs crossed by thin oblique strokes (the stroke enters the
  /// line on one side and leaves it on the other within a few columns).
  bool reconstruct_crossings = true;
  /// Remove leftover fragments lying entirely inside a line band.
  bool remove_residues = true;
  /// Opt-in: where a wide, solid symbol touches the line from one side only
  /// (a notehead or rest sitting in a space), remove the line's own rows
  /// instead of keeping a short stub. Narrow contacts (stems and barlines
  /// ending on a line, narrower than min_contact_width_interlines) and thin
  /// ones (hollow notehead arcs, shallower than min_contact_body_interlines)
  /// are always kept. Off by default because it also shaves the symbol pixels
  /// that overlap the line rows.
  bool trim_one_sided_contacts = false;
  double min_contact_body_interlines = 0.3;
  double min_contact_width_interlines = 0.5;
  /// Process this many interlines beyond each detected staff end (stubs).
  double end_extension_interlines = 0.25;

  [[nodiscard]] Status validate() const;
};

struct StaffRemovalResult {
  bool performed = false;
  /// Binary image without staff lines (ink = 255).
  cv::Mat staff_removed;
  /// Pixels that were removed (ink = 255).
  cv::Mat staff_mask;
  /// Staff-line pixels kept because a symbol crosses or touches the line.
  cv::Mat protected_mask;
  std::size_t removed_pixels = 0;
  std::size_t protected_pixels = 0;
  std::size_t reconstructed_runs = 0;
  std::size_t trimmed_contacts = 0;
  std::size_t residue_pixels = 0;
  std::vector<std::string> warnings;
};

/// Removes staff lines from a binary image (ink = 255) using the geometry
/// produced by StaffDetector. Inputs are not modified; the original binary is
/// always staff_removed | staff_mask.
class StaffRemover {
 public:
  explicit StaffRemover(StaffRemovalConfig config = {});
  [[nodiscard]] const StaffRemovalConfig& config() const noexcept { return config_; }
  [[nodiscard]] Result<StaffRemovalResult> remove(const cv::Mat& binary, const StaffDetectionResult& staves) const;

 private:
  StaffRemovalConfig config_;
};

/// Before/after visualisation: kept ink black, removed staff pixels red,
/// protected intersections green, on white.
Result<cv::Mat> drawRemovalComparison(const cv::Mat& binary, const StaffRemovalResult& result);

}  // namespace navasync
