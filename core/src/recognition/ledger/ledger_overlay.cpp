#include <algorithm>
#include <cmath>
#include <cstdio>

#include <opencv2/imgproc.hpp>

#include "navasync/recognition/ledger/ledger_lines.hpp"
#include "navasync/recognition/symbol_recognition.hpp"
#include "recognition/detail/overlay_utils.hpp"

namespace navasync {

namespace {

cv::Point ip(const Point& p) { return {static_cast<int>(std::lround(p.x)), static_cast<int>(std::lround(p.y))}; }

void dashed(cv::Mat& img, Point a, Point b, const cv::Scalar& color, int thickness, double dash) {
  const double len = std::hypot(b.x - a.x, b.y - a.y);
  if (len < 1) return;
  const int n = std::max(1, static_cast<int>(len / dash));
  for (int i = 0; i < n; i += 2) {
    const double t0 = static_cast<double>(i) / n, t1 = std::min(1.0, static_cast<double>(i + 1) / n);
    cv::line(img, ip(a + (b - a) * t0), ip(a + (b - a) * t1), color, thickness, cv::LINE_AA);
  }
}

const cv::Scalar kDetected(0, 150, 0), kManual(200, 90, 0), kAmbiguous(0, 140, 255), kWarning(0, 0, 220),
    kInferred(200, 0, 200);

cv::Scalar assignmentColor(StaffAssignmentStatus s) {
  switch (s) {
    case StaffAssignmentStatus::kAutomatic: return kDetected;
    case StaffAssignmentStatus::kAmbiguous: return kAmbiguous;
    case StaffAssignmentStatus::kManual: return kManual;
    case StaffAssignmentStatus::kUnassigned: return kWarning;
  }
  return kWarning;
}

}  // namespace

Result<cv::Mat> drawLedgerLineOverlay(const OverlayBackground& background, const SymbolRecognitionResult& result,
                                      const ExtendedStaffGeometry& geometry) {
  auto canvas = detail::overlayCanvas(background);
  if (!canvas) return canvas.error();
  cv::Mat img = std::move(canvas).value();
  const double il = result.interline > 0 ? result.interline : 20.0;
  const double scale = detail::labelScale(il);
  const int t = std::max(2, static_cast<int>(il / 8));
  // Inferred (not observed) ledger positions of the noteheads.
  for (const auto& n : geometry.noteheads) {
    for (const auto& rl : n.required_ledgers) {
      if (rl.evidence != LedgerEvidence::kInferred) continue;
      const Point a(n.center.x - 0.9 * il, rl.y), b(n.center.x + 0.9 * il, rl.y);
      dashed(img, a, b, kInferred, std::max(1, t / 2), std::max(3.0, il / 5));
    }
  }
  for (const auto& l : geometry.ledger_lines) {
    cv::Scalar color = l.evidence == LedgerEvidence::kManual ? kManual : kDetected;
    if (l.status != RecognitionStatus::kRecognized) color = kAmbiguous;
    if (!l.warnings.empty()) color = kWarning;
    cv::line(img, ip(l.left), ip(l.right), color, t, cv::LINE_AA);
    const Point c((l.left.x + l.right.x) / 2.0, (l.left.y + l.right.y) / 2.0);
    for (const auto& hid : l.noteheads) {
      if (const auto* n = geometry.notehead(hid)) cv::line(img, ip(c), ip(n->center), color, 1, cv::LINE_AA);
    }
    std::string label = l.id.str() + " " + std::to_string(l.position);
    if (l.evidence != LedgerEvidence::kManual) label += " " + detail::confidenceText(l.confidence);
    if (l.verified) label += " v";
    detail::drawLabel(img, label, cv::Point(static_cast<int>(l.right.x) + 3, static_cast<int>(l.right.y) + 4), color,
                      scale * 0.8);
  }
  return img;
}

Result<cv::Mat> drawExtendedStaffGeometryOverlay(const OverlayBackground& background, const StaffDetectionResult& staves,
                                                 const ExtendedStaffGeometry& geometry) {
  auto canvas = detail::overlayCanvas(background);
  if (!canvas) return canvas.error();
  cv::Mat img = std::move(canvas).value();
  for (const auto& es : geometry.staves) {
    if (es.staff_index < 0 || es.staff_index >= static_cast<int>(staves.staves.size())) continue;
    const Staff& st = staves.staves[static_cast<std::size_t>(es.staff_index)];
    const double il = std::max(4.0, es.interline);
    const double scale = detail::labelScale(il) * 0.8;
    const int lo = std::min(-2, es.min_position - (es.min_position % 2 != 0 ? 1 : 0));
    const int hi = std::max(10, es.max_position + (es.max_position % 2 != 0 ? 1 : 0));
    for (int p = lo; p <= hi; p += 2) {
      if (p >= 0 && p <= 8) continue;
      const bool observed = std::find(es.observed_ledger_positions.begin(), es.observed_ledger_positions.end(), p) !=
                            es.observed_ledger_positions.end();
      const bool inferred = std::find(es.inferred_ledger_positions.begin(), es.inferred_ledger_positions.end(), p) !=
                            es.inferred_ledger_positions.end();
      if (!observed && !inferred && p != -2 && p != 10) continue;
      const cv::Scalar color = observed ? kDetected : (inferred ? kInferred : cv::Scalar(170, 170, 170));
      Point prev;
      for (int x = st.geometry.left; x <= st.geometry.right; x += std::max(4, static_cast<int>(il))) {
        const Point cur(x, yForPosition(st, p, x));
        if (x != st.geometry.left) dashed(img, prev, cur, color, 1, std::max(3.0, il / 4));
        prev = cur;
      }
      detail::drawLabel(img, std::to_string(p),
                        cv::Point(st.geometry.left - static_cast<int>(1.4 * il),
                                  static_cast<int>(yForPosition(st, p, st.geometry.left)) + 4),
                        color, scale);
    }
    detail::drawLabel(img, "S" + std::to_string(es.staff_index) + " / sys " + std::to_string(es.system_index),
                      cv::Point(st.geometry.left, static_cast<int>(st.lines[0].yAt(st.geometry.left) - 0.4 * il)),
                      cv::Scalar(90, 90, 90), scale);
  }
  for (const auto& n : geometry.noteheads) {
    const cv::Scalar color = assignmentColor(n.assignment);
    const double il =
        n.staff_index >= 0 && n.staff_index < static_cast<int>(geometry.staves.size())
            ? std::max(4.0, geometry.staves[static_cast<std::size_t>(n.staff_index)].interline)
            : 20.0;
    cv::circle(img, ip(n.center), std::max(2, static_cast<int>(il / 4)), color, 1, cv::LINE_AA);
    char buf[48];
    if (n.staff_index >= 0) std::snprintf(buf, sizeof buf, "%d%s", n.position, n.uncertainty >= 0.3 ? "?" : "");
    else std::snprintf(buf, sizeof buf, "-");
    detail::drawLabel(img, buf, cv::Point(static_cast<int>(n.center.x + 0.7 * il), static_cast<int>(n.center.y - 0.3 * il)),
                      color, detail::labelScale(il) * 0.7);
    for (const auto& rl : n.required_ledgers) {
      const Point a(n.center.x - 0.7 * il, rl.y), b(n.center.x + 0.7 * il, rl.y);
      if (rl.evidence == LedgerEvidence::kInferred) dashed(img, a, b, kInferred, 1, std::max(3.0, il / 5));
    }
  }
  return img;
}

}  // namespace navasync
