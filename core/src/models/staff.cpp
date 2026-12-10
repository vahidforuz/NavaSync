#include "navasync/models/staff.hpp"

#include <algorithm>
#include <cmath>

namespace navasync {

double StaffLine::yAt(double x) const {
  if (points.empty()) return 0.0;
  if (x <= points.front().x) return points.front().y;
  if (x >= points.back().x) return points.back().y;
  const auto it = std::lower_bound(points.begin(), points.end(), x,
                                   [](const cv::Point2d& p, double v) { return p.x < v; });
  const cv::Point2d& b = *it;
  const cv::Point2d& a = *(it - 1);
  const double t = (x - a.x) / (b.x - a.x);
  return a.y + t * (b.y - a.y);
}

double Staff::interlineAt(double x) const {
  return (lines[kLineCount - 1].yAt(x) - lines[0].yAt(x)) / (kLineCount - 1);
}

double Staff::yForStep(int step, double x) const {
  if (step >= 0 && step <= 2 * (kLineCount - 1)) {
    const int line = step / 2;
    if (step % 2 == 0) return lines[static_cast<std::size_t>(line)].yAt(x);
    return (lines[static_cast<std::size_t>(line)].yAt(x) + lines[static_cast<std::size_t>(line + 1)].yAt(x)) / 2.0;
  }
  const double half = interlineAt(x) / 2.0;
  if (step < 0) return lines[0].yAt(x) + step * half;
  return lines[kLineCount - 1].yAt(x) + (step - 2 * (kLineCount - 1)) * half;
}

double Staff::stepAt(double y, double x) const {
  const double top = lines[0].yAt(x);
  const double bottom = lines[kLineCount - 1].yAt(x);
  if (y <= top || y >= bottom) {
    const double half = interlineAt(x) / 2.0;
    if (half <= 0) return 0.0;
    return y <= top ? (y - top) / half : 2.0 * (kLineCount - 1) + (y - bottom) / half;
  }
  for (int l = 0; l + 1 < kLineCount; ++l) {
    const double a = lines[static_cast<std::size_t>(l)].yAt(x);
    const double b = lines[static_cast<std::size_t>(l + 1)].yAt(x);
    if (y <= b) return 2.0 * l + 2.0 * (y - a) / std::max(1e-9, b - a);
  }
  return 2.0 * (kLineCount - 1);
}

}  // namespace navasync
