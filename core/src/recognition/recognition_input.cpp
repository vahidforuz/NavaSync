#include "navasync/recognition/recognition_input.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace navasync {

Status RecognitionInput::validate() const {
  auto binaryOk = [](const cv::Mat& m) { return !m.empty() && m.type() == CV_8UC1; };
  if (!binaryOk(binary) || !binaryOk(staff_removed)) {
    return makeError(ErrorCode::kInvalidArgument, "recognition: binary and staff_removed must be non-empty CV_8UC1");
  }
  if (binary.size() != staff_removed.size()) {
    return makeError(ErrorCode::kInvalidArgument, "recognition: binary and staff_removed sizes differ");
  }
  if (!staff_mask.empty() && (staff_mask.type() != CV_8UC1 || staff_mask.size() != binary.size())) {
    return makeError(ErrorCode::kInvalidArgument, "recognition: staff_mask must be CV_8UC1 of the page size");
  }
  return okStatus();
}

cv::Mat healStaffGaps(const cv::Mat& staff_removed, const cv::Mat& staff_mask) {
  cv::Mat out = staff_removed.clone();
  if (staff_mask.empty()) return out;
  const int rows = staff_removed.rows;
  for (int x = 0; x < staff_removed.cols; ++x) {
    int y = 0;
    while (y < rows) {
      if (staff_mask.at<unsigned char>(y, x) == 0) {
        ++y;
        continue;
      }
      const int y0 = y;
      while (y < rows && staff_mask.at<unsigned char>(y, x) != 0) ++y;
      const int y1 = y - 1;  // removed run [y0, y1]
      const bool above = y0 > 0 && staff_removed.at<unsigned char>(y0 - 1, x) != 0;
      const bool below = y1 + 1 < rows && staff_removed.at<unsigned char>(y1 + 1, x) != 0;
      if (above && below) {
        for (int k = y0; k <= y1; ++k) out.at<unsigned char>(k, x) = 255;
      }
    }
  }
  return out;
}

namespace {

/// Signed distance in interlines from p to the staff's vertical extent
/// (0 inside), and whether the staff covers p.x horizontally.
double staffDistance(const Staff& s, cv::Point2d p, bool& covers) {
  const double margin = s.geometry.interline * 2;
  covers = p.x >= s.geometry.left - margin && p.x <= s.geometry.right + margin;
  const double x = std::clamp(p.x, static_cast<double>(s.geometry.left), static_cast<double>(s.geometry.right));
  const double top = s.lines[0].yAt(x);
  const double bottom = s.lines[Staff::kLineCount - 1].yAt(x);
  const double d = std::max(1e-6, s.interlineAt(x));
  if (p.y < top) return (top - p.y) / d;
  if (p.y > bottom) return (p.y - bottom) / d;
  return 0.0;
}

}  // namespace

int nearestStaff(const StaffDetectionResult& staves, cv::Point2d p, double max_distance_interlines) {
  int best = -1;
  double bestScore = std::numeric_limits<double>::max();
  for (std::size_t i = 0; i < staves.staves.size(); ++i) {
    bool covers = false;
    const double dist = staffDistance(staves.staves[i], p, covers);
    if (dist > max_distance_interlines) continue;
    const double score = dist + (covers ? 0.0 : 1000.0);
    if (score < bestScore) {
      bestScore = score;
      best = static_cast<int>(i);
    }
  }
  return best;
}

double interlineNear(const StaffDetectionResult& staves, cv::Point2d p, double fallback) {
  const int s = nearestStaff(staves, p, 1e9);
  if (s >= 0) {
    const double d = staves.staves[static_cast<std::size_t>(s)].interlineAt(p.x);
    if (d > 1.0) return d;
  }
  if (staves.global_interline > 1.0) return staves.global_interline;
  return fallback;
}

}  // namespace navasync
