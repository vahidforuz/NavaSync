#include "navasync/recognition/stem/stem_detection.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <optional>

#include <opencv2/imgproc.hpp>

#include "navasync/common/logging.hpp"
#include "recognition/detail/shape_utils.hpp"

namespace navasync {

using detail::geometricMean;
using detail::ramp;

std::string_view toString(StemDirection direction) noexcept {
  switch (direction) {
    case StemDirection::kUp: return "up";
    case StemDirection::kDown: return "down";
    case StemDirection::kUnknown: return "unknown";
  }
  return "unknown";
}

Status StemDetectionConfig::validate() const {
  auto bad = [](const std::string& m) { return makeError(ErrorCode::kInvalidArgument, "stem detection: " + m); };
  if (!(max_width > 0.05 && max_width < 1.0)) return bad("max_width must be in (0.05, 1)");
  if (!(min_segment > 0.2 && min_segment <= min_length)) return bad("min_segment must be in (0.2, min_length]");
  if (!(min_length > 0 && min_length < max_length)) return bad("need 0 < min_length < max_length");
  if (!(max_gap >= 0 && max_gap < 1.0)) return bad("max_gap must be in [0, 1)");
  if (!(max_slant >= 0 && max_slant < 0.5)) return bad("max_slant must be in [0, 0.5)");
  if (!(head_contact >= 0 && head_contact < 1.0)) return bad("head_contact must be in [0, 1)");
  if (!(head_end_distance > 0 && head_end_distance < 2.0)) return bad("head_end_distance must be in (0, 2)");
  if (!(barline_tolerance >= 0)) return bad("barline_tolerance must be >= 0");
  if (!(width_tolerance >= 1.0)) return bad("width_tolerance must be >= 1");
  if (!(min_confidence >= 0 && min_confidence < 1)) return bad("min_confidence must be in [0, 1)");
  return okStatus();
}

StemDetector::StemDetector(StemDetectionConfig config) : config_(config) {}

namespace {

/// Pixels belonging to horizontal ink runs no longer than `max_run`.
cv::Mat thinHorizontalRuns(const cv::Mat& binary, int max_run) {
  cv::Mat out = cv::Mat::zeros(binary.size(), CV_8UC1);
  for (int y = 0; y < binary.rows; ++y) {
    const auto* row = binary.ptr<unsigned char>(y);
    auto* o = out.ptr<unsigned char>(y);
    int x = 0;
    while (x < binary.cols) {
      if (!row[x]) {
        ++x;
        continue;
      }
      int e = x;
      while (e < binary.cols && row[e]) ++e;
      if (e - x <= max_run) std::fill(o + x, o + e, static_cast<unsigned char>(255));
      x = e;
    }
  }
  return out;
}

/// A traced thin vertical stroke: centre line x = a + b·y over [top, bottom].
struct Stroke {
  double a = 0, b = 0;
  double top = 0, bottom = 0;
  double width = 0;  // mean pixels per row of the thin part
  double rms = 0;    // line-fit residual (pixels)
  int gaps = 0;
  cv::Rect thin;     // thin component box
  [[nodiscard]] double x(double y) const { return a + b * y; }
};

struct Attachment {
  std::size_t head = 0;  // index into noteheads
  double contact = 0;    // 0..1
  int side = 0;
};

struct Accepted {
  Stem stem;
  std::vector<Attachment> heads;  // from the head end outwards
  std::size_t candidate = 0;      // index into result.candidates
  bool conventional = true;       // stem on the usual side of its end head
};

class Detector {
 public:
  Detector(const StemDetectionConfig& cfg, const RecognitionInput& in, const NoteheadDetectionResult& nh)
      : cfg_(cfg), in_(in), nh_(nh) {}

  StemDetectionResult run() {
    StemDetectionResult result;
    healed_ = in_.staff_mask.empty() ? in_.staff_removed : healStaffGaps(in_.staff_removed, in_.staff_mask);
    d_ = in_.staves.global_interline > 0 ? in_.staves.global_interline : 20.0;
    double maxD = d_;
    for (const auto& s : in_.staves.staves) maxD = std::max(maxD, s.geometry.interline);
    const int maxRun = std::max(3, static_cast<int>(std::lround(cfg_.max_width * maxD)));
    gapPx_ = std::max(1, static_cast<int>(std::lround(cfg_.max_gap * d_)));

    // Thin vertical strokes from two views: thin runs of the page opened
    // with a vertical line (keeps the stem column where flags, heads or
    // beams make the page's horizontal runs wide), and thin horizontal runs
    // of the page itself (keeps inclined stems, whose columns are short).
    // Strokes found in both are merged below.
    const int segment = std::max(3, static_cast<int>(std::lround(cfg_.min_segment * d_)));
    cv::Mat vertical;
    cv::morphologyEx(healed_, vertical, cv::MORPH_OPEN, cv::getStructuringElement(cv::MORPH_RECT, cv::Size(1, segment)));
    std::vector<Stroke> strokes;
    for (const cv::Mat& view : {vertical, healed_}) {
      cv::Mat thin = thinHorizontalRuns(view, maxRun);
      cv::morphologyEx(thin, thin, cv::MORPH_CLOSE,
                       cv::getStructuringElement(cv::MORPH_RECT, cv::Size(1, gapPx_ + 1)));
      cv::Mat labels, stats, centroids;
      const int n = cv::connectedComponentsWithStats(thin, labels, stats, centroids, 8, CV_32S);
      for (int i = 1; i < n; ++i) {
        const cv::Rect box(stats.at<int>(i, cv::CC_STAT_LEFT), stats.at<int>(i, cv::CC_STAT_TOP),
                           stats.at<int>(i, cv::CC_STAT_WIDTH), stats.at<int>(i, cv::CC_STAT_HEIGHT));
        const double d = interlineNear(in_.staves, detail::rectCenter(box), d_);
        if (box.height < cfg_.min_segment * d) continue;
        const double area = stats.at<int>(i, cv::CC_STAT_AREA);
        if (area / box.height > cfg_.max_width * d + 1.0) continue;
        if (auto st = fit(labels(box), i, box)) strokes.push_back(*st);
      }
    }
    mergeStrokes(strokes);

    std::vector<Accepted> accepted;
    for (const Stroke& s : strokes) evaluate(s, result, accepted);

    widthConsistency(result, accepted);
    resolveConflicts(result, accepted);
    std::vector<Stem> stems;
    std::vector<std::vector<Attachment>> stemHeads;
    for (auto& a : accepted) {
      stems.push_back(std::move(a.stem));
      stemHeads.push_back(std::move(a.heads));
    }
    finish(result, stems, stemHeads);
    if (!cfg_.keep_rejected) {
      std::erase_if(result.candidates, [](const StemCandidate& c) { return !c.accepted; });
    }
    return result;
  }

 private:
  std::optional<Stroke> fit(const cv::Mat& comp, int label, const cv::Rect& box) {
    // Least-squares line x = a + b·y through the row centres.
    double sy = 0, sx = 0, syy = 0, sxy = 0;
    int rows = 0;
    long pixels = 0;
    std::vector<std::pair<double, double>> centres;
    for (int y = 0; y < comp.rows; ++y) {
      const int* row = comp.ptr<int>(y);
      double sum = 0;
      int count = 0;
      for (int x = 0; x < comp.cols; ++x) {
        if (row[x] == label) {
          sum += x;
          ++count;
        }
      }
      if (!count) continue;
      const double cx = box.x + sum / count, cy = box.y + y;
      centres.emplace_back(cy, cx);
      sy += cy;
      sx += cx;
      syy += cy * cy;
      sxy += cx * cy;
      ++rows;
      pixels += count;
    }
    if (rows < 2) return std::nullopt;
    const double den = rows * syy - sy * sy;
    Stroke s;
    s.b = den != 0 ? (rows * sxy - sx * sy) / den : 0.0;
    s.a = (sx - s.b * sy) / rows;
    double err = 0;
    for (auto [y, x] : centres) err += (x - s.x(y)) * (x - s.x(y));
    s.rms = std::sqrt(err / rows);
    s.width = static_cast<double>(pixels) / rows;
    s.top = box.y;
    s.bottom = box.br().y - 1;
    s.thin = box;
    return s;
  }

  /// Ink of the healed page within ±1 pixel of the centre line at row y.
  bool inkAt(const Stroke& s, int y) const {
    if (y < 0 || y >= healed_.rows) return false;
    const int xc = static_cast<int>(std::lround(s.x(y)));
    const auto* row = healed_.ptr<unsigned char>(y);
    for (int x = std::max(0, xc - 1); x <= std::min(healed_.cols - 1, xc + 1); ++x) {
      if (row[x]) return true;
    }
    return false;
  }

  /// Follows the stroke through beams, heads, flags and short gaps.
  void trace(Stroke& s) const {
    const int limit = static_cast<int>(cfg_.max_length * d_);
    for (int dir : {-1, +1}) {
      const int start = static_cast<int>(dir < 0 ? s.top : s.bottom);
      int last = start, y = start;
      int gaps = 0;
      bool inGap = false;
      while (std::abs(y - start) < limit) {
        y += dir;
        if (y < 0 || y >= healed_.rows) break;
        if (inkAt(s, y)) {
          if (inGap) ++gaps;
          inGap = false;
          last = y;
        } else {
          inGap = true;
          if (std::abs(y - last) > gapPx_) break;
        }
      }
      if (dir < 0) s.top = last;
      else s.bottom = last;
      s.gaps += gaps;
    }
  }

  /// Traces every stroke, then merges strokes that became one stem (pieces
  /// separated by heads in a chord or by a wider interruption).
  void mergeStrokes(std::vector<Stroke>& strokes) const {
    for (auto& s : strokes) trace(s);
    std::sort(strokes.begin(), strokes.end(), [](const Stroke& p, const Stroke& q) { return p.top < q.top; });
    std::vector<Stroke> out;
    for (const auto& s : strokes) {
      bool merged = false;
      for (auto& o : out) {
        const double y = std::clamp((s.top + s.bottom) / 2, o.top, o.bottom);
        const bool overlap = s.top <= o.bottom + gapPx_ && s.bottom >= o.top - gapPx_;
        if (overlap && std::abs(s.x(y) - o.x(y)) <= std::max(2.0, (s.width + o.width) / 2)) {
          // Keep the line fit of the longer and straighter thin part.
          if (s.thin.height / (1.0 + s.rms) > o.thin.height / (1.0 + o.rms)) {
            o.a = s.a;
            o.b = s.b;
            o.rms = s.rms;
            o.width = s.width;
            o.thin = s.thin;
          }
          o.top = std::min(o.top, s.top);
          o.bottom = std::max(o.bottom, s.bottom);
          o.gaps += s.gaps + 1;
          merged = true;
          break;
        }
      }
      if (!merged) out.push_back(s);
    }
    strokes = std::move(out);
  }

  /// Noteheads touching the stroke along its length.
  std::vector<Attachment> attached(const Stroke& s, double d) const {
    std::vector<Attachment> out;
    const double half = s.width / 2;
    const double tol = cfg_.head_contact * d + half + 1.0;
    for (std::size_t i = 0; i < nh_.noteheads.size(); ++i) {
      const auto& h = nh_.noteheads[i];
      const double cy = h.center.y;
      if (cy < s.top - 0.3 * d || cy > s.bottom + 0.3 * d) continue;
      const double xs = s.x(cy);
      const double left = h.bounds.x, right = h.bounds.br().x - 1;
      if (xs < left - tol || xs > right + tol) continue;
      // The stem runs along the left or right edge, not through the middle.
      const double edge = std::min(std::abs(xs - left), std::abs(xs - right));
      const double maxEdge = std::max(tol, 0.22 * h.bounds.width + half);
      if (edge > maxEdge) continue;
      Attachment a;
      a.head = i;
      a.side = xs > h.center.x ? +1 : -1;
      // Outside the box: contact decreases with the gap.
      const double gap = std::max(0.0, std::max(left - (xs + half), (xs - half) - right));
      a.contact = 1.0 - 0.6 * ramp(gap, 0.0, tol) - 0.3 * ramp(edge, 0.12 * h.bounds.width + half, maxEdge);
      out.push_back(a);
    }
    return out;
  }

  bool spansStaff(const Stroke& s, double d) const {
    const double tol = cfg_.barline_tolerance * d;
    const double x = s.x((s.top + s.bottom) / 2);
    bool topOk = false, bottomOk = false;
    for (const auto& st : in_.staves.staves) {
      if (x < st.geometry.left - d || x > st.geometry.right + d) continue;
      if (std::abs(st.yForStep(0, x) - s.top) <= tol) topOk = true;
      if (std::abs(st.yForStep(8, x) - s.bottom) <= tol) bottomOk = true;
    }
    return topOk && bottomOk;
  }

  void evaluate(const Stroke& s, StemDetectionResult& result, std::vector<Accepted>& accepted) {
    const double ymid = (s.top + s.bottom) / 2;
    const double d = interlineNear(in_.staves, {s.x(ymid), ymid}, d_);
    StemCandidate c;
    c.top = s.top;
    c.bottom = s.bottom;
    c.x_at_top = s.x(s.top);
    c.x_at_bottom = s.x(s.bottom);
    c.width = s.width;
    c.slant = s.b;
    const int x0 = static_cast<int>(std::lround(std::min(c.x_at_top, c.x_at_bottom) - (s.width - 1) / 2));
    const int x1 = static_cast<int>(std::lround(std::max(c.x_at_top, c.x_at_bottom) + (s.width - 1) / 2));
    c.bounds = cv::Rect(x0, static_cast<int>(s.top), std::max(1, x1 - x0 + 1), static_cast<int>(s.bottom - s.top) + 1);
    c.staff_index = nearestStaff(in_.staves, {s.x(ymid), ymid}, 6.0);

    auto reject = [&](const std::string& why) {
      if (c.rejection.empty()) c.rejection = why;
    };
    if (std::abs(s.b) > cfg_.max_slant) reject("inclined");
    if (s.rms > 1.2) reject("curved");

    std::vector<Attachment> heads = attached(s, d);
    c.heads = static_cast<int>(heads.size());
    const double endTol = cfg_.head_end_distance * d;
    std::vector<Attachment> topEnd, bottomEnd;
    for (const auto& a : heads) {
      const double cy = nh_.noteheads[a.head].center.y;
      if (std::abs(cy - s.bottom) <= endTol) bottomEnd.push_back(a);
      if (std::abs(cy - s.top) <= endTol) topEnd.push_back(a);
    }

    StemDirection dir = StemDirection::kUnknown;
    if (!bottomEnd.empty() && topEnd.empty()) dir = StemDirection::kUp;
    else if (!topEnd.empty() && bottomEnd.empty()) dir = StemDirection::kDown;
    else if (!topEnd.empty() && !bottomEnd.empty()) {
      // Heads at both ends: the end whose head has the stem on the
      // conventional side (up stems right of their heads, down stems left)
      // is the head end.
      auto conventionalAt = [](const std::vector<Attachment>& end, int side) {
        return std::any_of(end.begin(), end.end(), [&](const Attachment& a) { return a.side == side; });
      };
      const bool up = conventionalAt(bottomEnd, +1), down = conventionalAt(topEnd, -1);
      if (up != down) dir = up ? StemDirection::kUp : StemDirection::kDown;
    }

    if (heads.empty()) reject(spansStaff(s, d) ? "barline (spans the staff, no notehead)" : "no notehead attached");
    else if (topEnd.empty() && bottomEnd.empty()) reject("noteheads only along the stroke");

    // Head end: centre of the farthest attached head at that end.
    Point headEnd, freeEnd;
    std::vector<Attachment> ordered = heads;
    if (dir != StemDirection::kUnknown || !heads.empty()) {
      const bool up = dir != StemDirection::kDown;
      std::sort(ordered.begin(), ordered.end(), [&](const Attachment& p, const Attachment& q) {
        const double yp = nh_.noteheads[p.head].center.y, yq = nh_.noteheads[q.head].center.y;
        return up ? yp > yq : yp < yq;
      });
      if (!ordered.empty()) {
        const double hy = nh_.noteheads[ordered.front().head].center.y;
        headEnd = {s.x(hy), hy};
        const double fy = up ? s.top : s.bottom;
        freeEnd = {s.x(fy), fy};
        const double nearest = nh_.noteheads[ordered.back().head].center.y;  // head closest to the free end
        // With heads at both ends (two voices sharing one stroke) the
        // direction stays unknown and there is no free end to check.
        if (dir != StemDirection::kUnknown && std::abs(fy - nearest) < 0.9 * d) {
          // A head near the free end, on the side conventional for the
          // opposite direction, is a second voice sharing the stroke: keep
          // the stem with unknown direction (ambiguous) instead.
          const Attachment& far = ordered.back();
          const int otherSide = dir == StemDirection::kUp ? -1 : +1;
          if (ordered.size() > 1 && far.side == otherSide && ordered.front().side == -otherSide) {
            dir = StemDirection::kUnknown;
          } else {
            reject("no free end");
          }
        }
      }
    }
    c.length = cv::norm(headEnd - freeEnd) / d;
    if (!heads.empty() && c.rejection.empty()) {
      if (c.length < cfg_.min_length) reject("too short");
      if (c.length > cfg_.max_length) reject("too long");
    }
    // Whole notes have no stem: a stroke touching only confident whole notes
    // is something else (barline, accidental of the next note).
    if (!heads.empty() && c.rejection.empty()) {
      bool allWhole = true;
      for (const auto& a : heads) {
        const auto& h = nh_.noteheads[a.head];
        allWhole = allWhole && h.type == NoteheadType::kWhole && h.confidence >= 0.8;
      }
      if (allWhole) reject("whole notes have no stem");
    }

    double contact = 0;
    for (const auto& a : (dir == StemDirection::kDown ? topEnd : bottomEnd.empty() ? topEnd : bottomEnd)) {
      contact = std::max(contact, a.contact * std::sqrt(nh_.noteheads[a.head].confidence));
    }
    const double straight = 1.0 - ramp(s.rms, 0.5, 1.5);
    const double vertical = 1.0 - 0.5 * ramp(std::abs(s.b), 0.04, std::max(0.05, cfg_.max_slant));
    const double width = 1.0 - 0.6 * ramp(s.width / d, 0.2, cfg_.max_width);
    const double length = ramp(c.length, 0.8 * cfg_.min_length, cfg_.min_length + 0.7);
    const double direction = dir == StemDirection::kUnknown ? 0.6 : 1.0;
    // Up stems are on the right of their end head, down stems on the left.
    const bool conventional = ordered.empty() || dir == StemDirection::kUnknown ||
                              ordered.front().side == (dir == StemDirection::kUp ? +1 : -1);
    const double side = conventional ? 1.0 : 0.85;
    c.score = heads.empty() ? 0.0 : geometricMean({std::max(1e-3, contact), straight, vertical, width,
                                                   std::max(1e-3, length), direction, side});
    if (c.rejection.empty() && c.score < cfg_.min_confidence) reject("low confidence");
    c.accepted = c.rejection.empty();

    if (c.accepted) {
      Stem st;
      st.page_index = in_.page_index;
      st.direction = dir;
      st.head_end = headEnd;
      st.free_end = freeEnd;
      st.length = c.length;
      st.width = s.width;
      st.slant = s.b;
      st.gaps = s.gaps;
      st.confidence = clampConfidence(c.score);
      st.status = dir == StemDirection::kUnknown ? RecognitionStatus::kAmbiguous : RecognitionStatus::kRecognized;
      const double ya = std::min(headEnd.y, freeEnd.y), yb = std::max(headEnd.y, freeEnd.y);
      const int bx0 = static_cast<int>(std::lround(std::min(headEnd.x, freeEnd.x) - (s.width - 1) / 2));
      const int bx1 = static_cast<int>(std::lround(std::max(headEnd.x, freeEnd.x) + (s.width - 1) / 2));
      st.bounds = cv::Rect(bx0, static_cast<int>(std::lround(ya)), std::max(1, bx1 - bx0 + 1),
                           static_cast<int>(std::lround(yb - ya)) + 1);
      st.center = (headEnd + freeEnd) * 0.5;
      st.staff_index = nh_.noteheads[ordered.front().head].staff_index;
      if (st.staff_index < 0) st.staff_index = c.staff_index;
      accepted.push_back({std::move(st), ordered, result.candidates.size(), conventional});
    }
    // Rejected candidates are dropped at the end when not kept (accepted ones
    // may still be rejected by the page-level checks below).
    result.candidates.push_back(std::move(c));
  }

  /// Removes accepted stems for which `drop` holds and records `reason` on
  /// their candidates.
  template <typename Pred>
  static void dropWhere(StemDetectionResult& result, std::vector<Accepted>& accepted, Pred drop,
                        const std::string& reason) {
    std::vector<Accepted> kept;
    for (std::size_t i = 0; i < accepted.size(); ++i) {
      if (drop(i)) {
        StemCandidate& c = result.candidates[accepted[i].candidate];
        c.accepted = false;
        c.rejection = reason;
      } else {
        kept.push_back(std::move(accepted[i]));
      }
    }
    accepted = std::move(kept);
  }

  /// Stems of one page are drawn with one pen: an accepted stroke much
  /// wider than the median (the stacked outer edges of flags, a thick clef
  /// stroke) is rejected.
  void widthConsistency(StemDetectionResult& result, std::vector<Accepted>& accepted) const {
    if (accepted.size() < 3) return;
    std::vector<double> w;
    for (const auto& a : accepted) w.push_back(a.stem.width);
    std::nth_element(w.begin(), w.begin() + static_cast<long>(w.size() / 2), w.end());
    const double median = w[w.size() / 2];
    const double limit = std::max(cfg_.width_tolerance * median, median + 2.5);
    dropWhere(result, accepted, [&](std::size_t i) { return accepted[i].stem.width > limit; },
              "wider than the page's stems");
  }

  /// Competing stems: two accepted stems on the same column (a stroke split
  /// by a long gap), or two stems of the same direction terminated by the same
  /// head (a stem and the near-vertical outer edge of its flags). The stem on
  /// the conventional side, then the more confident one, wins.
  void resolveConflicts(StemDetectionResult& result, std::vector<Accepted>& accepted) const {
    auto better = [&](const Accepted& p, const Accepted& q) {
      if (p.conventional != q.conventional) return p.conventional;
      return p.stem.confidence >= q.stem.confidence;
    };
    std::vector<bool> drop(accepted.size(), false);
    for (std::size_t i = 0; i < accepted.size(); ++i) {
      for (std::size_t j = i + 1; j < accepted.size(); ++j) {
        if (drop[i] || drop[j]) continue;
        const Stem& p = accepted[i].stem;
        const Stem& q = accepted[j].stem;
        const cv::Rect grown(p.bounds.x - 2, p.bounds.y, p.bounds.width + 4, p.bounds.height);
        const bool sameColumn = (grown & q.bounds).area() > 0 &&
                                (p.bounds & q.bounds).height > 0.5 * std::min(p.bounds.height, q.bounds.height);
        const bool sameEnd = p.direction == q.direction && p.direction != StemDirection::kUnknown &&
                             !accepted[i].heads.empty() && !accepted[j].heads.empty() &&
                             accepted[i].heads.front().head == accepted[j].heads.front().head;
        if (sameColumn || sameEnd) drop[better(accepted[i], accepted[j]) ? j : i] = true;
      }
    }
    dropWhere(result, accepted, [&](std::size_t i) { return drop[i]; }, "competing stem on the same notehead");
  }

  void finish(StemDetectionResult& result, std::vector<Stem>& stems, std::vector<std::vector<Attachment>>& heads) {
    // Reading order and ids.
    std::vector<std::size_t> order(stems.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](std::size_t p, std::size_t q) {
      if (stems[p].staff_index != stems[q].staff_index) return stems[p].staff_index < stems[q].staff_index;
      if (stems[p].center.x != stems[q].center.x) return stems[p].center.x < stems[q].center.x;
      return stems[p].center.y < stems[q].center.y;
    });
    std::map<std::size_t, int> perHead;
    for (const auto& hs : heads) {
      for (const auto& a : hs) ++perHead[a.head];
    }
    std::vector<double> widths;
    std::vector<double> contactSum(nh_.noteheads.size(), 0.0);
    for (const auto& hs : heads) {
      for (const auto& a : hs) contactSum[a.head] += a.contact;
    }
    for (std::size_t k = 0; k < order.size(); ++k) {
      Stem& st = stems[order[k]];
      st.id = {SymbolType::kStem, static_cast<std::uint32_t>(k + 1)};
      widths.push_back(st.width);
      bool ambiguousEnd = false;
      for (std::size_t m = 0; m < heads[order[k]].size(); ++m) {
        const Attachment& a = heads[order[k]][m];
        const Notehead& h = nh_.noteheads[a.head];
        NoteheadStemAssociation as;
        as.notehead = h.id;
        as.stem = st.id;
        as.side = a.side;
        as.at_end = m == 0;
        as.ambiguous = perHead[a.head] > 1 || st.direction == StemDirection::kUnknown;
        // Competing stems share the head's support.
        as.confidence = clampConfidence(perHead[a.head] > 1 ? a.contact * a.contact / contactSum[a.head] : a.contact);
        if (as.ambiguous && as.at_end) ambiguousEnd = true;
        st.noteheads.push_back(h.id);
        result.associations.push_back(as);
      }
      if (ambiguousEnd) st.status = RecognitionStatus::kAmbiguous;
    }
    std::vector<Stem> sorted;
    for (std::size_t i : order) sorted.push_back(std::move(stems[i]));
    result.stems = std::move(sorted);
    for (std::size_t i = 0; i < nh_.noteheads.size(); ++i) {
      if (perHead.count(i)) ++result.stemmed_noteheads;
      else ++result.stemless_noteheads;
    }
    if (!widths.empty()) {
      std::nth_element(widths.begin(), widths.begin() + static_cast<long>(widths.size() / 2), widths.end());
      result.median_width = widths[widths.size() / 2];
    }
  }

  const StemDetectionConfig& cfg_;
  const RecognitionInput& in_;
  const NoteheadDetectionResult& nh_;
  cv::Mat healed_;
  double d_ = 20.0;
  int gapPx_ = 3;
};

}  // namespace

Result<StemDetectionResult> StemDetector::detect(const RecognitionInput& input,
                                                 const NoteheadDetectionResult& noteheads) const {
  if (auto st = config_.validate(); !st) return st.error();
  if (auto st = input.validate(); !st) return st.error();
  const auto start = std::chrono::steady_clock::now();
  StemDetectionResult result;
  if (input.staves.staves.empty()) {
    result.warnings.push_back("no staves: stem detection skipped");
    return result;
  }
  try {
    result = Detector(config_, input, noteheads).run();
  } catch (const cv::Exception& e) {
    return makeError(ErrorCode::kProcessingFailed, std::string("stem detection failed: ") + e.what());
  }
  if (!noteheads.noteheads.empty() && result.stems.empty()) {
    result.warnings.push_back("noteheads were found but no stem");
  }
  result.elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  NAVASYNC_LOG(kDebug, "stem", result.stems.size() << " stems, " << result.associations.size()
                                                   << " associations, " << result.candidates.size()
                                                   << " candidates");
  return result;
}

std::size_t applyStemEvidence(NoteheadDetectionResult& noteheads, const StemDetectionResult& stems) {
  std::size_t changed = 0;
  for (auto& h : noteheads.noteheads) {
    if (h.type != NoteheadType::kHollow && h.type != NoteheadType::kWhole) continue;
    double best = 0;
    for (const auto& a : stems.associations) {
      if (a.notehead == h.id) best = std::max(best, a.confidence);
    }
    if (best <= 0) continue;
    const NoteheadType old = h.type;
    h.type = NoteheadType::kHalf;
    h.stem_evidence = true;
    h.status = RecognitionStatus::kRecognized;
    // The previous label stays as an alternative with a reduced score.
    std::vector<AlternativeClassification> alts;
    for (const auto& a : h.alternatives) {
      if (a.label != "half") alts.push_back(a);
    }
    if (old == NoteheadType::kWhole) alts.push_back({"whole", clampConfidence(1.0 - best)});
    h.alternatives = std::move(alts);
    ++changed;
  }
  return changed;
}

}  // namespace navasync
