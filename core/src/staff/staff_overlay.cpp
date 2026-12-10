#include <array>
#include <cmath>
#include <string>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "navasync/staff/staff_detection.hpp"

namespace navasync {

namespace {
const std::array<cv::Scalar, 6> kPalette{cv::Scalar(40, 40, 230), cv::Scalar(30, 160, 30), cv::Scalar(220, 110, 20),
                                         cv::Scalar(0, 150, 230), cv::Scalar(170, 40, 170), cv::Scalar(140, 140, 0)};
}  // namespace

Result<cv::Mat> drawStaffOverlay(const cv::Mat& background, const StaffDetectionResult& result,
                                 bool background_is_binary, const StaffOverlayOptions& options) {
  if (background.empty()) return makeError(ErrorCode::kInvalidArgument, "overlay: empty background");
  if (background.depth() != CV_8U || (background.channels() != 1 && background.channels() != 3)) {
    return makeError(ErrorCode::kInvalidArgument, "overlay: background must be 8-bit grey or BGR");
  }
  cv::Mat canvas;
  if (background.channels() == 1) {
    cv::Mat grey = background_is_binary ? cv::Mat(255 - background) : background;
    // Lighten the page so the overlay stands out.
    cv::Mat light;
    grey.convertTo(light, CV_8U, 0.6, 255 * 0.4);
    cv::cvtColor(light, canvas, cv::COLOR_GRAY2BGR);
  } else {
    background.convertTo(canvas, CV_8U, 0.6, 255 * 0.4);
  }

  const double fontScale = std::max(0.4, result.global_interline / 25.0);
  for (const Staff& staff : result.staves) {
    const cv::Scalar colour = kPalette[static_cast<std::size_t>(staff.index) % kPalette.size()];
    for (const StaffLine& line : staff.lines) {
      for (std::size_t i = 0; i + 1 < line.points.size(); ++i) {
        const bool seen = line.observed[i] && line.observed[i + 1];
        const cv::Scalar c = (!seen && options.mark_interpolated) ? cv::Scalar(150, 150, 150) : colour;
        cv::line(canvas, cv::Point(static_cast<int>(std::lround(line.points[i].x)), static_cast<int>(std::lround(line.points[i].y))),
                 cv::Point(static_cast<int>(std::lround(line.points[i + 1].x)), static_cast<int>(std::lround(line.points[i + 1].y))),
                 c, options.line_thickness, cv::LINE_AA);
      }
    }
    if (options.draw_bounds) cv::rectangle(canvas, staff.bounds, colour, 1);
    if (options.draw_labels) {
      const std::string label = "S" + std::to_string(staff.index) + "/sys" + std::to_string(staff.system_index) +
                                " c=" + std::to_string(static_cast<int>(std::lround(staff.confidence * 100))) + "%";
      cv::putText(canvas, label, cv::Point(staff.bounds.x, std::max(12, staff.bounds.y - 4)), cv::FONT_HERSHEY_SIMPLEX,
                  fontScale, colour, 1, cv::LINE_AA);
    }
  }
  return canvas;
}

}  // namespace navasync
