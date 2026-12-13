#include <algorithm>
#include <cmath>
#include <cstdio>

#include <opencv2/imgproc.hpp>

#include "navasync/recognition/symbol_recognition.hpp"
#include "recognition/detail/overlay_utils.hpp"

namespace navasync {

namespace detail {

Result<cv::Mat> overlayCanvas(const OverlayBackground& bg) {
  const cv::Mat& m = bg.image;
  if (m.empty() || m.depth() != CV_8U || (m.channels() != 1 && m.channels() != 3)) {
    return makeError(ErrorCode::kInvalidArgument, "overlay: background must be a non-empty 8-bit grey or BGR image");
  }
  cv::Mat gray;
  if (m.channels() == 3) cv::cvtColor(m, gray, cv::COLOR_BGR2GRAY);
  else gray = bg.is_binary ? 255 - m : m;
  // Lighten so that coloured marks stand out.
  cv::Mat light;
  gray.convertTo(light, CV_8U, 0.45, 140);
  cv::Mat out;
  cv::cvtColor(light, out, cv::COLOR_GRAY2BGR);
  return out;
}

double labelScale(double interline) { return std::clamp(interline / 45.0, 0.3, 1.2); }

void drawLabel(cv::Mat& img, const std::string& text, cv::Point at, const cv::Scalar& color, double scale) {
  const int thickness = scale > 0.6 ? 2 : 1;
  cv::putText(img, text, at, cv::FONT_HERSHEY_SIMPLEX, scale, cv::Scalar(255, 255, 255), thickness + 2, cv::LINE_AA);
  cv::putText(img, text, at, cv::FONT_HERSHEY_SIMPLEX, scale, color, thickness, cv::LINE_AA);
}

std::string confidenceText(double c) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "%.2f", c);
  return buf;
}

cv::Scalar symbolColor(const MusicalSymbol& s) {
  switch (s.type) {
    case SymbolType::kNotehead:
      if (s.subtype == "filled") return {0, 0, 220};
      if (s.subtype == "half") return {200, 0, 200};
      if (s.subtype == "whole") return {220, 110, 0};
      return {0, 150, 255};
    case SymbolType::kStem: return {0, 150, 0};
    case SymbolType::kBeam: return {180, 90, 0};
    case SymbolType::kFlag: return {0, 130, 130};
    case SymbolType::kClef: return {150, 0, 120};
    case SymbolType::kRest: return {0, 90, 200};
    case SymbolType::kAccidental: return {200, 110, 0};
    case SymbolType::kBarline: return {130, 60, 0};
    case SymbolType::kRepeatDot: return {160, 100, 40};
    case SymbolType::kLedgerLine: return {0, 150, 0};
    case SymbolType::kAugmentationDot: return {60, 20, 200};
    default: return {90, 90, 90};
  }
}

void drawSymbolBox(cv::Mat& img, const MusicalSymbol& s, double interline, bool label) {
  const cv::Scalar color = symbolColor(s);
  const int t = s.status == RecognitionStatus::kRecognized ? 2 : 1;
  cv::rectangle(img, s.bounds, color, t, cv::LINE_8);
  if (s.status != RecognitionStatus::kRecognized) {
    // Dashed marker for ambiguous / unresolved symbols: a small cross.
    const cv::Point c(static_cast<int>(s.center.x), static_cast<int>(s.center.y));
    cv::drawMarker(img, c, color, cv::MARKER_TILTED_CROSS, std::max(4, static_cast<int>(interline / 3)), 1);
  }
  if (label) {
    drawLabel(img, s.subtype + " " + confidenceText(s.confidence), cv::Point(s.bounds.x, s.bounds.y - 3), color,
              labelScale(interline));
  }
}

}  // namespace detail

Result<cv::Mat> drawNoteheadOverlay(const OverlayBackground& background, const SymbolRecognitionResult& result) {
  auto canvas = detail::overlayCanvas(background);
  if (!canvas) return canvas;
  cv::Mat out = std::move(canvas).value();
  for (const auto* s : result.graph.ofType(SymbolType::kNotehead)) {
    const double d = result.interline > 0 ? result.interline : std::max(8.0, s->bounds.height / 0.95);
    const cv::Scalar color = detail::symbolColor(*s);
    const cv::Point c(static_cast<int>(std::lround(s->center.x)), static_cast<int>(std::lround(s->center.y)));
    cv::ellipse(out, c, cv::Size(s->bounds.width / 2 + 1, s->bounds.height / 2 + 1), 0, 0, 360, color,
                s->status == RecognitionStatus::kRecognized ? 2 : 1, cv::LINE_AA);
    if (s->status != RecognitionStatus::kRecognized) {
      cv::drawMarker(out, c, color, cv::MARKER_TILTED_CROSS, std::max(4, static_cast<int>(d / 3)), 1);
    }
    detail::drawLabel(out, s->id.str() + " " + detail::confidenceText(s->confidence),
                      cv::Point(s->bounds.x, s->bounds.y - 3), color, detail::labelScale(d));
  }
  return out;
}

Result<cv::Mat> drawStemOverlay(const OverlayBackground& background, const SymbolRecognitionResult& result,
                                bool show_rejected) {
  auto canvas = detail::overlayCanvas(background);
  if (!canvas) return canvas;
  cv::Mat out = std::move(canvas).value();
  const double d = result.interline > 0 ? result.interline : 20.0;
  if (show_rejected) {
    for (const auto& c : result.stems.candidates) {
      if (c.accepted) continue;
      cv::line(out, cv::Point2d(c.x_at_top, c.top), cv::Point2d(c.x_at_bottom, c.bottom), cv::Scalar(160, 160, 160), 1,
               cv::LINE_AA);
    }
  }
  // Heads (thin outline) and associations.
  for (const auto* s : result.graph.ofType(SymbolType::kNotehead)) {
    cv::rectangle(out, s->bounds, detail::symbolColor(*s), 1);
  }
  for (const auto& a : result.stems.associations) {
    const MusicalSymbol* h = result.graph.find(a.notehead);
    const MusicalSymbol* st = result.graph.find(a.stem);
    if (!h || !st) continue;
    const double x = st->attribute("head_end_x", st->center.x);
    const cv::Scalar color = a.ambiguous ? cv::Scalar(0, 140, 255) : cv::Scalar(0, 160, 0);
    cv::line(out, cv::Point2d(h->center), cv::Point2d(x, h->center.y), color, 1, cv::LINE_AA);
  }
  for (const auto& st : result.stems.stems) {
    const cv::Scalar color = st.status != RecognitionStatus::kRecognized ? cv::Scalar(0, 140, 255)
                             : st.direction == StemDirection::kUp   ? cv::Scalar(0, 170, 0)
                                                                    : cv::Scalar(220, 80, 0);
    cv::line(out, cv::Point2d(st.head_end), cv::Point2d(st.free_end), color, 2, cv::LINE_AA);
    cv::circle(out, cv::Point2d(st.free_end), 2, color, cv::FILLED, cv::LINE_AA);
    const cv::Point label(static_cast<int>(st.free_end.x) + 3,
                          static_cast<int>(st.free_end.y) + (st.direction == StemDirection::kDown ? 12 : -3));
    detail::drawLabel(out, st.id.str() + " " + detail::confidenceText(st.confidence), label, color,
                      detail::labelScale(d));
  }
  return out;
}

Result<cv::Mat> drawBeamFlagOverlay(const OverlayBackground& background, const SymbolRecognitionResult& result) {
  auto canvas = detail::overlayCanvas(background);
  if (!canvas) return canvas;
  cv::Mat out = std::move(canvas).value();
  const double d = result.interline > 0 ? result.interline : 20.0;
  const auto& bf = result.beams_flags;
  for (const auto& c : bf.beam_candidates) {
    if (!c.accepted) cv::rectangle(out, c.bounds, cv::Scalar(170, 170, 170), 1);
  }
  for (const auto& st : result.stems.stems) {
    cv::line(out, cv::Point2d(st.head_end), cv::Point2d(st.free_end), cv::Scalar(120, 120, 120), 1, cv::LINE_AA);
  }
  static const cv::Scalar levelColor[] = {{200, 90, 0}, {0, 140, 230}, {160, 0, 160}, {0, 150, 0}};
  for (const auto& b : bf.beams) {
    const cv::Scalar color = b.status != RecognitionStatus::kRecognized ? cv::Scalar(0, 120, 255)
                                                                         : levelColor[(std::max(1, b.level) - 1) % 4];
    const int t = std::max(2, static_cast<int>(std::lround(b.thickness / 2)));
    if (b.partial) {
      // Dashed centre line for partial beams.
      const int n = 6;
      for (int i = 0; i < n; i += 2) {
        cv::line(out, cv::Point2d(b.left + (b.right - b.left) * (i / double(n))),
                 cv::Point2d(b.left + (b.right - b.left) * ((i + 1) / double(n))), color, t, cv::LINE_AA);
      }
    } else {
      cv::line(out, cv::Point2d(b.left), cv::Point2d(b.right), color, t, cv::LINE_AA);
    }
    // Level 1 labelled at the left end, deeper levels at the right end so
    // that stacked labels do not overlap.
    const cv::Point at = b.level <= 1 ? cv::Point(b.bounds.x, b.bounds.y - 3)
                                      : cv::Point(b.bounds.br().x + 3, static_cast<int>(b.right.y) + 4);
    detail::drawLabel(out, b.id.str() + " L" + std::to_string(b.level) + " " + detail::confidenceText(b.confidence), at,
                      color, detail::labelScale(d));
  }
  for (const auto& f : bf.flags) {
    const cv::Scalar color = f.status != RecognitionStatus::kRecognized ? cv::Scalar(0, 120, 255) : cv::Scalar(0, 130, 130);
    cv::rectangle(out, f.bounds, color, 2);
    detail::drawLabel(out, f.id.str() + " x" + std::to_string(f.count) + " " + detail::confidenceText(f.confidence),
                      cv::Point(f.bounds.br().x + 2, f.bounds.y + 10), color, detail::labelScale(d));
  }
  for (const auto& g : bf.groups) {
    cv::rectangle(out, g.bounds + cv::Size(8, 8) - cv::Point(4, 4), cv::Scalar(200, 160, 0), 1);
  }
  return out;
}

Result<cv::Mat> drawClefOverlay(const OverlayBackground& background, const SymbolRecognitionResult& result) {
  auto canvas = detail::overlayCanvas(background);
  if (!canvas) return canvas;
  cv::Mat out = std::move(canvas).value();
  const double d = result.interline > 0 ? result.interline : 20.0;
  for (const auto& c : result.clefs.candidates) {
    if (!c.accepted) cv::rectangle(out, c.bounds, cv::Scalar(170, 170, 170), 1);
  }
  for (const auto& c : result.clefs.clefs) {
    const bool known = c.type != ClefType::kUnknown;
    const cv::Scalar color = !known ? cv::Scalar(0, 120, 255)
                             : c.status != RecognitionStatus::kRecognized ? cv::Scalar(0, 180, 255)
                                                                          : cv::Scalar(150, 0, 120);
    cv::rectangle(out, c.bounds, color, known ? 2 : 1);
    // Reference line: a horizontal mark through the clef.
    const int yRef = static_cast<int>(std::lround(c.reference_y));
    const int reach = static_cast<int>(std::lround(0.4 * d));
    cv::line(out, {c.bounds.x - reach, yRef}, {c.bounds.br().x + reach, yRef}, color, 2, cv::LINE_AA);
    std::string label = c.id.str() + " " + std::string(toString(c.type));
    if (!known && !c.alternatives.empty()) label += " (" + c.alternatives.front().label + ")";
    label += " L" + std::to_string(c.reference_line) + " " + detail::confidenceText(c.confidence);
    if (c.change) label += " change";
    detail::drawLabel(out, label, cv::Point(c.bounds.x, c.bounds.y - 3), color, detail::labelScale(d));
  }
  return out;
}

Result<cv::Mat> drawRestOverlay(const OverlayBackground& background, const SymbolRecognitionResult& result) {
  auto canvas = detail::overlayCanvas(background);
  if (!canvas) return canvas;
  cv::Mat out = std::move(canvas).value();
  const double d = result.interline > 0 ? result.interline : 20.0;
  for (const auto& c : result.rests.candidates) {
    if (!c.accepted) cv::rectangle(out, c.bounds, cv::Scalar(170, 170, 170), 1);
  }
  for (const auto& r : result.rests.rests) {
    const cv::Scalar color = r.type == RestType::kUnknown                 ? cv::Scalar(0, 120, 255)
                             : r.status != RecognitionStatus::kRecognized ? cv::Scalar(0, 180, 255)
                                                                          : cv::Scalar(0, 90, 200);
    cv::rectangle(out, r.bounds, color, 2);
    std::string label = r.id.str() + " " + std::string(toString(r.type));
    if (r.type == RestType::kUnknown && !r.alternatives.empty()) label += " (" + r.alternatives.front().label + ")";
    label += " " + detail::confidenceText(r.confidence);
    detail::drawLabel(out, label, cv::Point(r.bounds.x, r.bounds.y - 3), color, detail::labelScale(d));
  }
  return out;
}

Result<cv::Mat> drawSymbolOverlay(const OverlayBackground& background, const SymbolRecognitionResult& result) {
  auto canvas = detail::overlayCanvas(background);
  if (!canvas) return canvas;
  cv::Mat out = std::move(canvas).value();
  const SymbolGraph& g = result.graph;
  // Relationships first (underneath the boxes).
  for (const auto& rel : g.relationships()) {
    const MusicalSymbol* a = g.find(rel.from);
    const MusicalSymbol* b = g.find(rel.to);
    if (!a || !b) continue;
    const cv::Scalar color = rel.ambiguous ? cv::Scalar(0, 180, 255) : cv::Scalar(120, 120, 120);
    cv::line(out, cv::Point2d(a->center), cv::Point2d(b->center), color, 1, cv::LINE_AA);
  }
  for (const auto& s : g.symbols()) {
    if (s.type == SymbolType::kMusicalEvent) continue;  // inserted in the digital score: not in the image
    const double d = result.interline > 0 ? result.interline : 20.0;
    detail::drawSymbolBox(out, s, d, s.type != SymbolType::kStem);
  }
  return out;
}

}  // namespace navasync
