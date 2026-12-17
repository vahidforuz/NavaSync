#pragma once

#include <array>
#include <string>
#include <vector>

#include <opencv2/core/types.hpp>

namespace navasync {

/// One detected staff line, described by centre-line samples so that slightly
/// curved or residually skewed lines are represented faithfully.
///
/// Coordinates are pixels of the image the detection ran on (normally the
/// deskewed page; use the deskew CoordinateTransform to map them back to the
/// original scan).
struct StaffLine {
  /// Centre-line samples with strictly increasing x, covering [left, right].
  std::vector<cv::Point2d> points;
  /// Per sample: 1 if the line was observed in the image there, 0 if the
  /// position was interpolated (gap in the line, or hidden by a symbol).
  std::vector<unsigned char> observed;
  /// Median vertical thickness in pixels.
  double thickness = 0.0;
  /// Fraction of samples where the line was observed.
  double coverage = 0.0;
  int left = 0;
  int right = 0;

  /// Centre y at column x (linear interpolation; constant beyond the ends).
  [[nodiscard]] double yAt(double x) const;
};

/// Summary geometry of a staff (values at the staff's horizontal middle).
struct StaffGeometry {
  /// Distance between consecutive line centres (mean over the staff).
  double interline = 0.0;
  /// Mean line thickness.
  double line_thickness = 0.0;
  int left = 0;
  int right = 0;
  /// Centre y of the top and bottom lines at the middle column.
  double top = 0.0;
  double bottom = 0.0;
  /// Mean line angle in degrees (positive: rising to the right).
  double angle_deg = 0.0;
};

/// A five-line staff.
///
/// Vertical positions are addressed by *steps* (half interlines), the unit of
/// future pitch calculation: step 0 is the top line, 1 the first space, ...,
/// 8 the bottom line; negative steps lie above the staff and steps > 8 below
/// it (ledger-line positions are the even steps outside 0..8).
struct Staff {
  static constexpr int kLineCount = 5;

  int index = 0;         // order on the page (top to bottom, then left to right)
  int system_index = 0;  // staves joined by a system barline share an index
  std::array<StaffLine, kLineCount> lines;  // top to bottom
  StaffGeometry geometry;
  cv::Rect bounds;       // lines' bounding box, thickness included
  double confidence = 0.0;
  /// Step 16.9: id ("E12") of the inserted system this synthetic staff
  /// belongs to; empty for a detected staff. Synthetic staves have no image
  /// evidence (see navasync/correction/inserted_systems.hpp).
  std::string inserted_system;

  /// Local interline at column x.
  [[nodiscard]] double interlineAt(double x) const;
  /// y coordinate of step `step` at column x.
  [[nodiscard]] double yForStep(int step, double x) const;
  /// Continuous step value of y at column x (inverse of yForStep).
  [[nodiscard]] double stepAt(double y, double x) const;
};

/// Output of the staff detector.
struct StaffDetectionResult {
  std::vector<Staff> staves;
  int system_count = 0;
  /// Page-level estimates from run-length statistics.
  double global_interline = 0.0;
  double global_line_thickness = 0.0;
  /// Distinct interlines found on the page (several staff sizes).
  std::vector<double> interline_candidates;
  /// Mean staff confidence (0 when no staff was found).
  double confidence = 0.0;
  std::vector<std::string> warnings;
  cv::Size image_size;
};

}  // namespace navasync
