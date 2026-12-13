#include <algorithm>
#include <cmath>
#include <vector>

#include <opencv2/imgproc.hpp>

#include "navasync/recognition/pitch/pitch.hpp"
#include "recognition/detail/overlay_utils.hpp"

namespace navasync {

Result<cv::Mat> drawPitchOverlay(const OverlayBackground& background, const PitchInterpretation& pitches,
                                 double interline) {
  auto canvas = detail::overlayCanvas(background);
  if (!canvas) return canvas.error();
  cv::Mat img = std::move(canvas).value();
  const double il = interline > 0 ? interline : 20.0;
  const double scale = detail::labelScale(il);
  const int t = std::max(1, static_cast<int>(il / 10));
  const cv::Scalar kResolved(0, 140, 0), kAmbiguous(0, 140, 255), kUnresolved(0, 0, 220), kManual(200, 90, 0);
  std::vector<cv::Rect> placed;
  for (const auto& n : pitches.notes) {
    cv::Scalar color = n.status == PitchStatus::kResolved
                           ? kResolved
                           : (n.status == PitchStatus::kAmbiguous ? kAmbiguous : kUnresolved);
    if (n.manual_override || n.verified) color = kManual;
    cv::rectangle(img, n.bounds, color, t);
    std::string text = n.status == PitchStatus::kUnresolved ? "?" : n.name;
    if (n.manual_override || n.verified) text += "*";
    if (n.status == PitchStatus::kAmbiguous) text += "?";
    int base = 0;
    const cv::Size size = cv::getTextSize(text, cv::FONT_HERSHEY_SIMPLEX, scale, 1, &base);
    // Candidate places: right of the head, above, below, left; first free.
    const cv::Rect& b = n.bounds;
    const int gap = std::max(2, static_cast<int>(il / 6));
    const std::vector<cv::Point> spots{
        {b.x + b.width + gap, b.y + b.height / 2 + size.height / 2},
        {b.x, b.y - gap},
        {b.x, b.y + b.height + gap + size.height},
        {b.x - gap - size.width, b.y + b.height / 2 + size.height / 2},
        {b.x + b.width + gap, b.y - gap},
        {b.x + b.width + gap, b.y + b.height + gap + size.height},
    };
    cv::Point at = spots.front();
    for (const auto& s : spots) {
      const cv::Rect r(s.x, s.y - size.height, size.width, size.height + base);
      if (std::none_of(placed.begin(), placed.end(), [&](const cv::Rect& o) { return (o & r).area() > 0; })) {
        at = s;
        break;
      }
    }
    placed.emplace_back(at.x, at.y - size.height, size.width, size.height + base);
    detail::drawLabel(img, text, at, color, scale);
  }
  return img;
}

}  // namespace navasync
