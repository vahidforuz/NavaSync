#include "navasync/recognition/dot/augmentation_dots.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include <opencv2/imgproc.hpp>

#include "navasync/recognition/symbol_recognition.hpp"
#include "recognition/detail/overlay_utils.hpp"

namespace navasync {

Status AugmentationDotConfig::validate() const {
  auto bad = [](const std::string& m) { return makeError(ErrorCode::kInvalidArgument, "augmentation dots: " + m); };
  if (!(min_size > 0.05 && min_size < max_size && max_size <= 1.5)) return bad("need 0.05 < min_size < max_size <= 1.5");
  if (!(max_aspect >= 1.0 && max_aspect <= 4.0)) return bad("max_aspect must be in [1, 4]");
  if (!(min_fill > 0.0 && min_fill <= 1.0)) return bad("min_fill must be in (0, 1]");
  if (!(min_gap > -1.0 && min_gap < max_gap && max_gap <= 6.0)) return bad("need -1 < min_gap < max_gap <= 6");
  if (!(max_vertical > 0.0 && max_vertical <= 2.0)) return bad("max_vertical must be in (0, 2]");
  if (!(chain_gap > 0.0 && chain_gap <= 4.0)) return bad("chain_gap must be in (0, 4]");
  if (!(chain_vertical > 0.0 && chain_vertical <= 1.0)) return bad("chain_vertical must be in (0, 1]");
  if (!(ambiguity_margin >= 0.0 && ambiguity_margin <= 2.0)) return bad("ambiguity_margin must be in [0, 2]");
  return okStatus();
}

namespace {

struct Candidate {
  BoundingBox bounds;
  Point center;
  double diameter = 0.0, fill = 0.0, il = 0.0;
  int staff = -1;
  std::vector<DotAnchor> anchors;
  int order = 1;
};

/// Nearest staff (vertically) to y at column x, with its interline.
std::pair<int, double> dotStaff(const StaffDetectionResult& staves, const Point& p) {
  int best = -1;
  double bestD = std::numeric_limits<double>::infinity(), il = staves.global_interline;
  for (std::size_t i = 0; i < staves.staves.size(); ++i) {
    const Staff& st = staves.staves[i];
    const double top = st.yForStep(0, p.x), bottom = st.yForStep(8, p.x);
    const double d = p.y < top ? top - p.y : (p.y > bottom ? p.y - bottom : 0.0);
    if (d < bestD) {
      bestD = d;
      best = static_cast<int>(i);
      il = st.interlineAt(p.x);
    }
  }
  return {best, il > 0 ? il : 20.0};
}

double overlapShare(const BoundingBox& a, const BoundingBox& b) {
  const BoundingBox i = a & b;
  return a.area() > 0 ? static_cast<double>(i.area()) / a.area() : 0.0;
}

bool alive(const MusicalSymbol& s) { return s.attribute("deleted", 0.0) == 0.0; }

}  // namespace

Result<AugmentationDotResult> AugmentationDotDetector::detect(const RecognitionInput& input,
                                                              const SymbolGraph& graph) const {
  if (auto st = config_.validate(); !st) return st.error();
  AugmentationDotResult out;
  const cv::Mat& ink = input.staff_removed.empty() ? input.binary : input.staff_removed;
  if (ink.empty() || input.staves.staves.empty()) return out;

  std::vector<const MusicalSymbol*> anchors, blockers, heads, barlines;
  for (const auto& s : graph.symbols()) {
    if (!alive(s)) continue;
    switch (s.type) {
      case SymbolType::kNotehead: heads.push_back(&s); anchors.push_back(&s); blockers.push_back(&s); break;
      case SymbolType::kRest: anchors.push_back(&s); blockers.push_back(&s); break;
      case SymbolType::kBarline: barlines.push_back(&s); blockers.push_back(&s); break;
      case SymbolType::kAugmentationDot: break;
      default: blockers.push_back(&s); break;
    }
  }

  cv::Mat labels, stats, centroids;
  const int n = cv::connectedComponentsWithStats(ink, labels, stats, centroids, 8, CV_32S);
  std::vector<Candidate> cands;
  auto reject = [&](const BoundingBox& b, const char* why) {
    if (config_.keep_rejected) out.rejected.push_back({b, why});
  };
  for (int i = 1; i < n; ++i) {
    const BoundingBox b(stats.at<int>(i, cv::CC_STAT_LEFT), stats.at<int>(i, cv::CC_STAT_TOP),
                        stats.at<int>(i, cv::CC_STAT_WIDTH), stats.at<int>(i, cv::CC_STAT_HEIGHT));
    const int area = stats.at<int>(i, cv::CC_STAT_AREA);
    const Point c(centroids.at<double>(i, 0), centroids.at<double>(i, 1));
    const auto [staff, il] = dotStaff(input.staves, c);
    // Cheap size gate first (most components are much larger or tiny).
    const double size = std::max(b.width, b.height);
    if (size < config_.min_size * il || size > config_.max_size * il || area < 3) continue;
    ++out.candidates;
    const double aspect = static_cast<double>(std::max(b.width, b.height)) / std::max(1, std::min(b.width, b.height));
    const double fill = static_cast<double>(area) / std::max(1, b.area());
    if (std::min(b.width, b.height) < config_.min_size * il || aspect > config_.max_aspect || fill < config_.min_fill) {
      reject(b, "shape");
      continue;
    }
    // Part of a recognised symbol (accidental fragment, flag tip, clef dot, ...).
    bool part = false;
    for (const auto* s : blockers) {
      if (overlapShare(b, s->bounds) > 0.3) {
        part = true;
        reject(b, s->type == SymbolType::kRepeatDot ? "repeat_dot" : "part_of_symbol");
        break;
      }
    }
    if (part) continue;
    Candidate cd;
    cd.bounds = b;
    cd.center = c;
    cd.diameter = (b.width + b.height) / 2.0;
    cd.fill = fill;
    cd.il = il;
    cd.staff = staff;
    cands.push_back(cd);
  }

  std::sort(cands.begin(), cands.end(), [](const Candidate& a, const Candidate& b) { return a.center.x < b.center.x; });
  std::vector<Candidate> accepted;
  for (auto& cd : cands) {
    const double il = cd.il;
    // Staccato / fermata: centred over (or under) a notehead.
    bool over = false;
    for (const auto* h : heads) {
      const double dy = std::abs(cd.center.y - h->center.y);
      if (std::abs(cd.center.x - h->center.x) <= 0.35 * h->bounds.width && dy >= 0.35 * il && dy <= 3.5 * il) {
        over = true;
        break;
      }
    }
    if (over) {
      reject(cd.bounds, "staccato_or_fermata");
      continue;
    }
    // Repeat dots not recognised as such: in the spaces either side of the
    // middle line, right beside a barline.
    bool repeat = false;
    for (const auto* bl : barlines) {
      const double gap = cd.center.x < bl->center.x ? bl->bounds.x - (cd.bounds.x + cd.bounds.width)
                                                    : cd.bounds.x - (bl->bounds.x + bl->bounds.width);
      if (gap > 1.2 * il || cd.center.y < bl->bounds.y || cd.center.y > bl->bounds.y + bl->bounds.height) continue;
      if (cd.staff >= 0) {
        const double step = input.staves.staves[static_cast<std::size_t>(cd.staff)].stepAt(cd.center.y, cd.center.x);
        if (std::abs(step - 3.0) < 0.5 || std::abs(step - 5.0) < 0.5) repeat = true;
      }
    }
    if (repeat) {
      reject(cd.bounds, "repeat_dot");
      continue;
    }
    // Next dot of an accepted dot (double / triple dots).
    const Candidate* prev = nullptr;
    for (const auto& a : accepted) {
      const double gap = cd.bounds.x - (a.bounds.x + a.bounds.width);
      if (gap >= -1 && gap <= config_.chain_gap * il && std::abs(cd.center.y - a.center.y) <= config_.chain_vertical * il) {
        if (!prev || a.center.x > prev->center.x) prev = &a;
      }
    }
    if (prev) {
      cd.anchors = prev->anchors;
      cd.order = prev->order + 1;
      accepted.push_back(cd);
      continue;
    }
    // The note or rest it follows.
    for (const auto* s : anchors) {
      const double gap = cd.bounds.x - (s->bounds.x + s->bounds.width);
      if (gap < config_.min_gap * il || gap > config_.max_gap * il) continue;
      double dy = 0.0;
      if (s->type == SymbolType::kNotehead) {
        const double raw = std::abs(cd.center.y - s->center.y);
        if (raw > config_.max_vertical * il) continue;
        // A dot sits in the head's space, or half a space off for a line note.
        dy = std::min(raw, std::abs(raw - 0.5 * il));
      } else {
        const double top = s->bounds.y - 0.3 * il, bottom = s->bounds.y + s->bounds.height + 0.3 * il;
        if (cd.center.y < top || cd.center.y > bottom) continue;
        dy = 0.0;
      }
      cd.anchors.push_back({s->id, std::max(0.0, gap) / il + 1.5 * dy / il});
    }
    if (cd.anchors.empty()) {
      reject(cd.bounds, "no_note");
      continue;
    }
    std::sort(cd.anchors.begin(), cd.anchors.end(), [](const DotAnchor& a, const DotAnchor& b) {
      return a.score != b.score ? a.score < b.score : a.symbol < b.symbol;
    });
    const double best = cd.anchors.front().score;
    std::erase_if(cd.anchors, [&](const DotAnchor& a) { return a.score > best + config_.ambiguity_margin; });
    accepted.push_back(cd);
  }

  std::uint32_t next = 1;
  for (const auto& cd : accepted) {
    AugmentationDot d;
    d.id = {SymbolType::kAugmentationDot, next++};
    d.page_index = input.page_index;
    d.staff_index = cd.staff;
    d.bounds = cd.bounds;
    d.center = cd.center;
    d.diameter = cd.diameter;
    d.fill = cd.fill;
    d.anchors = cd.anchors;
    d.order = cd.order;
    d.ambiguous = cd.anchors.size() > 1;
    // Roundness and association quality (no learned score).
    const double shape = std::clamp(cd.fill / 0.79, 0.0, 1.0);
    const double fit = std::clamp(1.0 - cd.anchors.front().score / 3.0, 0.0, 1.0);
    d.confidence = std::clamp(0.5 * shape + 0.5 * fit, 0.0, 1.0) * (d.ambiguous ? 0.6 : 1.0);
    out.dots.push_back(std::move(d));
  }
  int ambiguous = 0;
  for (const auto& d : out.dots) ambiguous += d.ambiguous ? 1 : 0;
  if (ambiguous > 0) out.warnings.push_back(std::to_string(ambiguous) + " augmentation dot(s) with an ambiguous note");
  return out;
}

void applyAugmentationDots(SymbolGraph& graph, const AugmentationDotResult& result, const CoordinateTransform& transform) {
  for (const auto& d : result.dots) {
    MusicalSymbol s;
    s.id = d.id;
    s.type = SymbolType::kAugmentationDot;
    s.subtype = "augmentation";
    s.page_index = d.page_index;
    s.staff_index = d.staff_index;
    s.bounds = d.bounds;
    s.center = d.center;
    s.original_bounds = mapRectToSource(transform, d.bounds);
    s.original_center = transform.toSource(d.center);
    s.confidence = d.confidence;
    s.status = d.ambiguous ? RecognitionStatus::kAmbiguous : RecognitionStatus::kRecognized;
    s.attributes = {{"order", static_cast<double>(d.order)}, {"diameter_px", d.diameter}, {"fill", d.fill}};
    graph.add(s);
    for (const auto& a : d.anchors) {
      const auto* target = graph.find(a.symbol);
      if (!target) continue;
      const RelationshipKind kind = target->type == SymbolType::kRest ? RelationshipKind::kAugmentationDotRest
                                                                       : RelationshipKind::kAugmentationDotNotehead;
      graph.relate({d.id, a.symbol, kind, d.confidence, d.ambiguous, false});
    }
  }
}

Result<cv::Mat> drawAugmentationDotOverlay(const OverlayBackground& background, const SymbolGraph& graph,
                                           const AugmentationDotResult* detection) {
  auto canvas = detail::overlayCanvas(background);
  if (!canvas) return canvas.error();
  cv::Mat img = std::move(canvas).value();
  double il = 20.0;
  for (const auto* h : graph.ofType(SymbolType::kNotehead)) {
    il = std::max(8.0, h->bounds.height * 1.1);
    break;
  }
  const double scale = detail::labelScale(il);
  const cv::Scalar dotColor(200, 40, 160), ambiguousColor(0, 140, 255), rejectedColor(150, 150, 150);
  if (detection) {
    for (const auto& r : detection->rejected) {
      cv::rectangle(img, r.bounds, rejectedColor, 1);
      detail::drawLabel(img, r.reason, cv::Point(r.bounds.x, r.bounds.y + r.bounds.height + 10), rejectedColor, scale * 0.7);
    }
  }
  for (const auto* d : graph.ofType(SymbolType::kAugmentationDot)) {
    if (!alive(*d)) continue;
    const cv::Point c(static_cast<int>(std::lround(d->center.x)), static_cast<int>(std::lround(d->center.y)));
    bool ambiguous = false;
    for (const auto& r : graph.relationships()) {
      if (r.from != d->id) continue;
      const auto* t = graph.find(r.to);
      if (!t) continue;
      ambiguous |= r.ambiguous;
      const cv::Point tc(static_cast<int>(std::lround(t->center.x)), static_cast<int>(std::lround(t->center.y)));
      cv::line(img, c, tc, r.ambiguous ? ambiguousColor : dotColor, 1, cv::LINE_AA);
    }
    cv::circle(img, c, std::max(3, static_cast<int>(d->bounds.width)), ambiguous ? ambiguousColor : dotColor, 2, cv::LINE_AA);
    detail::drawLabel(img, d->id.str(), cv::Point(d->bounds.x, d->bounds.y - 4), ambiguous ? ambiguousColor : dotColor,
                      scale * 0.8);
  }
  return img;
}

}  // namespace navasync
