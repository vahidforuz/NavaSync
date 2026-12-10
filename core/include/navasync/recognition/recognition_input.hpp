#pragma once

#include <cstddef>

#include <opencv2/core/mat.hpp>

#include "navasync/common/result.hpp"
#include "navasync/models/geometry.hpp"
#include "navasync/models/staff.hpp"

namespace navasync {

/// Everything a symbol recogniser may look at for one page. All images share
/// the pixel grid of the deskewed page (binary convention: CV_8UC1, ink =
/// 255) and are never modified by recognisers.
///
/// Recognisers use both views: `staff_removed` isolates symbols, while
/// `binary` (staff lines present) and `staff_mask` let them check symbol/line
/// contacts and repair symbols damaged by staff removal.
struct RecognitionInput {
  std::size_t page_index = 0;
  /// Deskewed binary page with staff lines.
  cv::Mat binary;
  /// Deskewed binary page without staff lines.
  cv::Mat staff_removed;
  /// Pixels removed as staff lines (may be empty: nothing removed).
  cv::Mat staff_mask;
  /// Staff geometry (deskewed coordinates).
  StaffDetectionResult staves;
  /// Imported page → deskewed page; used to report original coordinates.
  CoordinateTransform transform;

  /// Checks image types and sizes.
  [[nodiscard]] Status validate() const;
};

/// Re-adds removed staff-line pixels where symbol ink continues directly
/// above and below the removed run in the same column, i.e. where staff
/// removal cut through a symbol (a notehead or stem crossing a line). Pure
/// staff line (paper above or below) stays removed. Returns a new image.
cv::Mat healStaffGaps(const cv::Mat& staff_removed, const cv::Mat& staff_mask);

/// Index of the staff nearest to `p` (vertical distance to the staff's
/// lines at p.x, staves overlapping p.x horizontally preferred), or -1 when
/// there is no staff or the point lies more than `max_distance_interlines`
/// interlines outside every staff.
int nearestStaff(const StaffDetectionResult& staves, cv::Point2d p, double max_distance_interlines = 8.0);

/// Interline to use at `p`: that of the nearest staff, else the global
/// interline, else `fallback`.
double interlineNear(const StaffDetectionResult& staves, cv::Point2d p, double fallback = 20.0);

}  // namespace navasync
