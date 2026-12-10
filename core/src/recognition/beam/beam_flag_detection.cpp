#include "navasync/recognition/beam/beam_flag_detection.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <numeric>
#include <optional>

#include <opencv2/imgproc.hpp>

#include "navasync/common/logging.hpp"
#include "recognition/detail/shape_utils.hpp"

namespace navasync {

using detail::bell;
using detail::geometricMean;
using detail::ramp;

Status BeamFlagDetectionConfig::validate() const {
  auto bad = [](const std::string& m) { return makeError(ErrorCode::kInvalidArgument, "beam/flag detection: " + m); };
  if (!(min_beam_thickness > 0.05 && min_beam_thickness < max_beam_thickness)) {
    return bad("need 0.05 < min_beam_thickness < max_beam_thickness");
  }
  if (!(min_beam_length > 0 && min_beam_length < max_hook_length)) {
    return bad("need 0 < min_beam_length < max_hook_length");
  }
  if (!(max_beam_slope > 0 && max_beam_slope < 2)) return bad("max_beam_slope must be in (0, 2)");
  if (!(max_thickness_variation > 0 && max_thickness_variation < 1)) {
    return bad("max_thickness_variation must be in (0, 1)");
  }
  if (!(stem_tolerance >= 0 && max_beam_depth > 0 && max_beam_gap >= 0)) return bad("invalid stem/gap tolerances");
  if (!(flag_reach > 0.3 && max_flag_extent > 1 && flag_start > 0 && min_flag_width > 0)) {
    return bad("invalid flag geometry");
  }
  if (!(min_flag_width < flag_reach)) return bad("min_flag_width must be < flag_reach");
  if (!(min_confidence >= 0 && min_confidence < 1)) return bad("min_confidence must be in [0, 1)");
  return okStatus();
}

BeamFlagDetector::BeamFlagDetector(BeamFlagDetectionConfig config) : config_(config) {}

namespace {

double median(std::vector<double> v) {
  if (v.empty()) return 0.0;
  std::nth_element(v.begin(), v.begin() + static_cast<long>(v.size() / 2), v.end());
  return v[v.size() / 2];
}

/// Vertical ink run of one column inside a component.
struct Run {
  int x = 0, top = 0, bottom = 0;
};

/// Column runs linked left to right into one band (a beam candidate).
struct Track {
  std::vector<Run> runs;
  // Fit of the band's centre line y = a + k·x.
  double a = 0, k = 0;
  double thickness = 0;  // median vertical thickness (pixels)
  double variation = 0;  // std / mean of the vertical thickness
  double rms = 0;        // centre-line residual
  [[nodiscard]] int x0() const { return runs.front().x; }
  [[nodiscard]] int x1() const { return runs.back().x; }
  [[nodiscard]] double y(double x) const { return a + k * x; }

  void fit() {
    double sx = 0, sy = 0, sxx = 0, sxy = 0;
    const double n = static_cast<double>(runs.size());
    std::vector<double> t;
    for (const Run& r : runs) {
      const double cy = (r.top + r.bottom) / 2.0;
      sx += r.x;
      sy += cy;
      sxx += static_cast<double>(r.x) * r.x;
      sxy += r.x * cy;
      t.push_back(r.bottom - r.top + 1);
    }
    const double den = n * sxx - sx * sx;
    k = den != 0 ? (n * sxy - sx * sy) / den : 0.0;
    a = (sy - k * sx) / n;
    double err = 0;
    for (const Run& r : runs) {
      const double e = (r.top + r.bottom) / 2.0 - y(r.x);
      err += e * e;
    }
    rms = std::sqrt(err / n);
    thickness = median(t);
    const double mean = std::accumulate(t.begin(), t.end(), 0.0) / n;
    double var = 0;
    for (double v : t) var += (v - mean) * (v - mean);
    variation = mean > 0 ? std::sqrt(var / n) / mean : 1.0;
  }
};

struct StemRef {
  std::size_t stem = 0;  // index into stems
  double x = 0;          // stem x at the beam
  double depth = 0;      // distance of the beam centre from the stem's free end
};

struct BeamWork {
  Track track;
  BeamCandidate candidate;
  std::vector<StemRef> stems;
  bool partial = false;
};

class Detector {
 public:
  Detector(const BeamFlagDetectionConfig& cfg, const RecognitionInput& in, const NoteheadDetectionResult& nh,
           const StemDetectionResult& st)
      : cfg_(cfg), in_(in), nh_(nh), st_(st) {}

  BeamFlagDetectionResult run() {
    BeamFlagDetectionResult result;
    healed_ = in_.staff_mask.empty() ? in_.staff_removed : healStaffGaps(in_.staff_removed, in_.staff_mask);
    d_ = in_.staves.global_interline > 0 ? in_.staves.global_interline : 20.0;

    std::vector<BeamWork> beams = beamCandidates();
    for (auto& b : beams) attachStems(b);
    for (auto& b : beams) evaluateBeam(b);
    thicknessConsistency(beams);
    assemble(result, beams);
    detectFlags(result);
    return result;
  }

 private:
  // --- beams -------------------------------------------------------------------

  std::vector<BeamWork> beamCandidates() {
    const int k = std::max(3, static_cast<int>(std::lround(cfg_.min_beam_thickness * d_)));
    cv::Mat opened;
    cv::morphologyEx(healed_, opened, cv::MORPH_OPEN, detail::ellipseKernel(k, k));
    cv::Mat labels, stats, centroids;
    const int n = cv::connectedComponentsWithStats(opened, labels, stats, centroids, 8, CV_32S);
    std::vector<Track> tracks;
    for (int i = 1; i < n; ++i) {
      const cv::Rect box(stats.at<int>(i, cv::CC_STAT_LEFT), stats.at<int>(i, cv::CC_STAT_TOP),
                         stats.at<int>(i, cv::CC_STAT_WIDTH), stats.at<int>(i, cv::CC_STAT_HEIGHT));
      if (box.width < cfg_.min_beam_length * d_ * 0.8) continue;
      if (insideNoteheads(box, stats.at<int>(i, cv::CC_STAT_AREA), labels, i)) continue;
      linkRuns(labels(box), i, box, tracks);
    }
    // Join collinear pieces (a beam interrupted by noise or a stem gap).
    std::sort(tracks.begin(), tracks.end(), [](const Track& p, const Track& q) { return p.x0() < q.x0(); });
    for (auto& t : tracks) t.fit();
    std::vector<Track> joined;
    for (auto& t : tracks) {
      bool merged = false;
      for (auto& o : joined) {
        const int gap = t.x0() - o.x1() - 1;
        if (gap < 0 || gap > cfg_.max_beam_gap * d_) continue;
        const double xm = (o.x1() + t.x0()) / 2.0;
        const double tol = std::max(2.0, 0.25 * std::max(o.thickness, t.thickness));
        if (std::abs(o.y(xm) - t.y(xm)) > tol) continue;
        if (std::abs(o.thickness - t.thickness) > 0.35 * std::max(o.thickness, t.thickness)) continue;
        o.runs.insert(o.runs.end(), t.runs.begin(), t.runs.end());
        o.fit();
        merged = true;
        break;
      }
      if (!merged) joined.push_back(std::move(t));
    }
    std::vector<BeamWork> out;
    for (auto& t : joined) {
      if ((t.x1() - t.x0() + 1) < cfg_.min_beam_length * d_ * 0.8) continue;
      BeamWork w;
      w.track = std::move(t);
      out.push_back(std::move(w));
    }
    return out;
  }

  /// Opened noteheads are solid blobs too; components mostly inside a
  /// detected head are skipped.
  bool insideNoteheads(const cv::Rect& box, int area, const cv::Mat& labels, int label) const {
    int inside = 0;
    for (const auto& h : nh_.noteheads) {
      const cv::Rect r = (h.bounds + cv::Size(4, 4) - cv::Point(2, 2)) & box;
      if (r.area() == 0) continue;
      inside += cv::countNonZero(labels(r) == label);
    }
    return inside > 0.5 * area;
  }

  /// Splits a component into bands: column runs linked to the run of the
  /// previous column they overlap.
  static void linkRuns(const cv::Mat& comp, int label, const cv::Rect& box, std::vector<Track>& tracks) {
    std::vector<Track> active;
    std::vector<int> lastX;
    for (int x = 0; x < comp.cols; ++x) {
      std::vector<Run> runs;
      for (int y = 0; y < comp.rows;) {
        if (comp.at<int>(y, x) != label) {
          ++y;
          continue;
        }
        int e = y;
        while (e < comp.rows && comp.at<int>(e, x) == label) ++e;
        runs.push_back({box.x + x, box.y + y, box.y + e - 1});
        y = e;
      }
      std::vector<bool> claimed(active.size(), false);
      for (const Run& r : runs) {
        // Active tracks this run continues.
        std::vector<std::size_t> over;
        for (std::size_t t = 0; t < active.size(); ++t) {
          if (claimed[t] || lastX[t] < box.x + x - 2) continue;
          const Run& p = active[t].runs.back();
          if (std::min(p.bottom, r.bottom) - std::max(p.top, r.top) + 1 > 0) over.push_back(t);
        }
        if (over.size() >= 2) {
          // Beams of two levels touching in this column (the white gap
          // closed): split the run between the tracks at the midpoints of
          // their previous centres.
          std::sort(over.begin(), over.end(), [&](std::size_t p, std::size_t q) {
            return active[p].runs.back().top < active[q].runs.back().top;
          });
          for (std::size_t j = 0; j < over.size(); ++j) {
            auto centre = [&](std::size_t t) { return (active[t].runs.back().top + active[t].runs.back().bottom) / 2.0; };
            const int lo = j == 0 ? r.top : static_cast<int>(std::floor((centre(over[j - 1]) + centre(over[j])) / 2)) + 1;
            const int hi = j + 1 == over.size()
                               ? r.bottom
                               : static_cast<int>(std::floor((centre(over[j]) + centre(over[j + 1])) / 2));
            const Run& p = active[over[j]].runs.back();
            // Keep the piece no thicker than the track so far.
            const int t0 = std::max(lo, std::min(p.top, hi));
            const int t1 = std::min(hi, std::max(p.bottom, t0));
            if (t1 < t0) continue;
            active[over[j]].runs.push_back({r.x, t0, t1});
            lastX[over[j]] = r.x;
            claimed[over[j]] = true;
          }
          continue;
        }
        if (over.size() == 1) {
          claimed[over[0]] = true;
          active[over[0]].runs.push_back(r);
          lastX[over[0]] = r.x;
        } else {
          Track t;
          t.runs.push_back(r);
          active.push_back(std::move(t));
          lastX.push_back(r.x);
          claimed.push_back(true);
        }
      }
    }
    for (auto& t : active) {
      if (t.runs.size() >= 3) tracks.push_back(std::move(t));
    }
  }

  /// x of a stem at row y (linear between its ends).
  static double stemX(const Stem& s, double y) {
    const double dy = s.free_end.y - s.head_end.y;
    if (std::abs(dy) < 1e-9) return s.free_end.x;
    return s.head_end.x + (y - s.head_end.y) * (s.free_end.x - s.head_end.x) / dy;
  }

  void attachStems(BeamWork& b) const {
    const Track& t = b.track;
    const double tol = cfg_.stem_tolerance * d_;
    for (std::size_t i = 0; i < st_.stems.size(); ++i) {
      const Stem& s = st_.stems[i];
      if (s.direction == StemDirection::kUnknown) continue;
      const double yb = t.y(s.free_end.x);
      const double xs = stemX(s, yb);
      if (xs < t.x0() - tol || xs > t.x1() + tol) continue;
      const double ymin = std::min(s.head_end.y, s.free_end.y), ymax = std::max(s.head_end.y, s.free_end.y);
      if (yb < ymin - t.thickness || yb > ymax + t.thickness) continue;
      const double depth = std::abs(yb - s.free_end.y);
      if (depth > cfg_.max_beam_depth * d_) continue;
      if (depth >= std::abs(yb - s.head_end.y)) continue;  // nearer to the heads than to the free end
      b.stems.push_back({i, xs, depth});
    }
    std::sort(b.stems.begin(), b.stems.end(), [](const StemRef& p, const StemRef& q) { return p.x < q.x; });
  }

  void evaluateBeam(BeamWork& b) const {
    const Track& t = b.track;
    BeamCandidate& c = b.candidate;
    const double cosA = 1.0 / std::sqrt(1.0 + t.k * t.k);
    c.left = {static_cast<double>(t.x0()), t.y(t.x0())};
    c.right = {static_cast<double>(t.x1()), t.y(t.x1())};
    c.slope = t.k;
    c.thickness = t.thickness * cosA;
    c.thickness_variation = t.variation;
    c.length = (t.x1() - t.x0() + 1) / cosA / d_;
    int top = t.runs.front().top, bottom = t.runs.front().bottom;
    for (const Run& r : t.runs) {
      top = std::min(top, r.top);
      bottom = std::max(bottom, r.bottom);
    }
    c.bounds = cv::Rect(t.x0(), top, t.x1() - t.x0() + 1, bottom - top + 1);
    c.stems = static_cast<int>(b.stems.size());

    auto reject = [&](const std::string& why) {
      if (c.rejection.empty()) c.rejection = why;
    };
    const double thick = c.thickness / d_;
    if (thick < cfg_.min_beam_thickness) reject("thinner than a beam");
    if (thick > cfg_.max_beam_thickness) reject("thicker than a beam");
    if (std::abs(t.k) > cfg_.max_beam_slope) reject("too steep");
    if (c.length < cfg_.min_beam_length) reject("too short");
    if (t.variation > cfg_.max_thickness_variation) reject("irregular thickness");
    if (t.rms > std::max(1.5, 0.15 * d_)) reject("not straight");
    // A beam is a band with parallel edges: its box is as tall as the
    // thickness plus the rise over its length.
    const double band = t.thickness + std::abs(t.k) * (t.x1() - t.x0()) + std::max(2.0, 0.15 * d_);
    if (c.bounds.height > band) reject("not a straight band");

    const double tol = cfg_.stem_tolerance * d_;
    double overhang = 0;
    if (b.stems.empty()) {
      reject("no stem attached");
    } else if (b.stems.size() == 1) {
      const double xs = b.stems.front().x;
      const bool atEnd = std::abs(xs - t.x0()) <= tol || std::abs(xs - t.x1()) <= tol;
      if (c.length > cfg_.max_hook_length) reject("one stem only");
      else if (!atEnd) reject("partial beam not at its stem");
      // Hooks are short: flag parts and other blobs at a single stem must
      // look clearly like a band.
      else if (t.variation > 0.6 * cfg_.max_thickness_variation) reject("irregular partial beam");
      b.partial = true;
    } else {
      overhang = std::max(b.stems.front().x - t.x0(), t.x1() - b.stems.back().x);
      overhang = std::max(0.0, overhang);
    }
    const double size = bell(thick, 0.5, 0.2);
    const double straight = 1.0 - ramp(t.rms, 0.1 * d_, 0.3 * d_);
    const double regular = 1.0 - 0.7 * ramp(t.variation, 0.12, cfg_.max_thickness_variation);
    const double support = b.partial ? 0.85 : 1.0;
    const double ends = 1.0 - 0.6 * ramp(overhang, tol, 1.2 * d_);
    c.score = b.stems.empty() ? 0.0 : geometricMean({std::max(1e-3, size), std::max(1e-3, straight), regular, support, ends});
    if (c.rejection.empty() && c.score < cfg_.min_confidence) reject("low confidence");
    c.accepted = c.rejection.empty();
  }

  /// Beams of one page share one thickness: much thicker segments are two
  /// beams merged by the scan or solid symbols.
  void thicknessConsistency(std::vector<BeamWork>& beams) const {
    std::vector<double> t;
    for (const auto& b : beams) {
      if (b.candidate.accepted) t.push_back(b.candidate.thickness);
    }
    if (t.size() < 3) return;
    const double m = median(t);
    for (auto& b : beams) {
      if (b.candidate.accepted && b.candidate.thickness > 1.6 * m) {
        b.candidate.accepted = false;
        b.candidate.rejection = "thicker than the page's beams";
      }
    }
  }

  void assemble(BeamFlagDetectionResult& result, std::vector<BeamWork>& work) {
    std::vector<std::size_t> accepted;
    for (std::size_t i = 0; i < work.size(); ++i) {
      if (work[i].candidate.accepted) accepted.push_back(i);
    }
    // Reading order: staff of the first stem, then x.
    auto staffOf = [&](const BeamWork& b) { return st_.stems[b.stems.front().stem].staff_index; };
    std::sort(accepted.begin(), accepted.end(), [&](std::size_t p, std::size_t q) {
      if (staffOf(work[p]) != staffOf(work[q])) return staffOf(work[p]) < staffOf(work[q]);
      if (work[p].track.x0() != work[q].track.x0()) return work[p].track.x0() < work[q].track.x0();
      return work[p].candidate.left.y < work[q].candidate.left.y;
    });
    // Levels per stem: beams ordered by depth from the free end.
    std::map<std::size_t, std::vector<std::pair<double, std::size_t>>> perStem;  // stem → (depth, beam slot)
    for (std::size_t slot = 0; slot < accepted.size(); ++slot) {
      for (const auto& r : work[accepted[slot]].stems) perStem[r.stem].emplace_back(r.depth, slot);
    }
    std::map<std::pair<std::size_t, std::size_t>, int> levelOf;  // (stem, slot) → level
    std::map<std::pair<std::size_t, std::size_t>, bool> clash;
    for (auto& [stem, list] : perStem) {
      std::sort(list.begin(), list.end());
      int level = 0;
      double lastDepth = -1e9;
      for (const auto& [depth, slot] : list) {
        // Two beams at the same depth on one stem (overlapping segments):
        // same level, ambiguous.
        const bool same = depth - lastDepth < 0.5 * work[accepted[slot]].track.thickness;
        if (!same) ++level;
        levelOf[{stem, slot}] = std::max(1, level);
        if (same) {
          clash[{stem, slot}] = true;
        }
        lastDepth = depth;
      }
    }
    // Groups: union-find over stems joined by beams.
    std::vector<std::size_t> parent(st_.stems.size());
    std::iota(parent.begin(), parent.end(), 0);
    auto find = [&](std::size_t x) {
      while (parent[x] != x) x = parent[x] = parent[parent[x]];
      return x;
    };
    for (std::size_t slot : accepted) {
      const auto& refs = work[slot].stems;
      for (std::size_t j = 1; j < refs.size(); ++j) parent[find(refs[j].stem)] = find(refs[0].stem);
    }

    std::vector<double> thick;
    for (std::size_t slot = 0; slot < accepted.size(); ++slot) {
      BeamWork& w = work[accepted[slot]];
      Beam b;
      b.id = {SymbolType::kBeam, static_cast<std::uint32_t>(slot + 1)};
      b.page_index = in_.page_index;
      b.staff_index = staffOf(w);
      b.bounds = w.candidate.bounds;
      b.left = w.candidate.left;
      b.right = w.candidate.right;
      b.center = (b.left + b.right) * 0.5;
      b.slope = w.candidate.slope;
      b.thickness = w.candidate.thickness;
      b.partial = w.partial;
      b.confidence = clampConfidence(w.candidate.score);
      std::map<int, int> votes;
      bool ambiguous = false;
      for (const auto& r : w.stems) {
        const int level = levelOf[{r.stem, slot}];
        ++votes[level];
        const bool clashes = clash[{r.stem, slot}];
        ambiguous = ambiguous || clashes;
        BeamStemAssociation as;
        as.beam = b.id;
        as.stem = st_.stems[r.stem].id;
        as.level = level;
        as.ambiguous = clashes;
        as.confidence = clampConfidence(b.confidence * (clashes ? 0.5 : 1.0));
        result.beam_stems.push_back(as);
        b.stems.push_back(as.stem);
      }
      int bestVotes = 0;
      for (const auto& [level, v] : votes) {
        if (v > bestVotes) {
          bestVotes = v;
          b.level = level;
        }
      }
      if (votes.size() > 1 || ambiguous) b.status = RecognitionStatus::kAmbiguous;
      thick.push_back(b.thickness);
      result.beams.push_back(std::move(b));
    }
    result.beam_thickness = median(thick);

    // Groups in reading order of their first beam.
    std::map<std::size_t, int> groupOfRoot;
    for (std::size_t slot = 0; slot < accepted.size(); ++slot) {
      const std::size_t root = find(work[accepted[slot]].stems.front().stem);
      auto it = groupOfRoot.find(root);
      int g;
      if (it == groupOfRoot.end()) {
        g = static_cast<int>(result.groups.size());
        groupOfRoot[root] = g;
        BeamGroup grp;
        grp.index = g;
        grp.bounds = result.beams[slot].bounds;
        result.groups.push_back(grp);
      } else {
        g = it->second;
      }
      Beam& b = result.beams[slot];
      b.group = g;
      BeamGroup& grp = result.groups[static_cast<std::size_t>(g)];
      grp.bounds |= b.bounds;
      auto lv = std::find_if(grp.levels.begin(), grp.levels.end(), [&](const BeamLevel& l) { return l.level == b.level; });
      if (lv == grp.levels.end()) {
        grp.levels.push_back({b.level, {}});
        lv = grp.levels.end() - 1;
      }
      lv->beams.push_back(b.id);
      for (const auto& r : work[accepted[slot]].stems) {
        const SymbolId id = st_.stems[r.stem].id;
        if (std::find(grp.stems.begin(), grp.stems.end(), id) == grp.stems.end()) grp.stems.push_back(id);
      }
    }
    for (auto& grp : result.groups) {
      std::sort(grp.levels.begin(), grp.levels.end(), [](const BeamLevel& p, const BeamLevel& q) { return p.level < q.level; });
      std::sort(grp.stems.begin(), grp.stems.end(), [&](const SymbolId& p, const SymbolId& q) {
        return stemById(p).free_end.x < stemById(q).free_end.x;
      });
    }
    for (auto& w : work) {
      if (w.candidate.accepted || cfg_.keep_rejected) result.beam_candidates.push_back(w.candidate);
    }
  }

  const Stem& stemById(const SymbolId& id) const {
    for (const auto& s : st_.stems) {
      if (s.id == id) return s;
    }
    return st_.stems.front();
  }

  // --- flags ---------------------------------------------------------------------

  void detectFlags(BeamFlagDetectionResult& result) {
    std::vector<bool> beamed(st_.stems.size(), false);
    for (const auto& a : result.beam_stems) {
      for (std::size_t i = 0; i < st_.stems.size(); ++i) {
        if (st_.stems[i].id == a.stem) beamed[i] = true;
      }
    }
    // Residual ink: the page without stems and noteheads.
    cv::Mat residual = healed_.clone();
    for (const Stem& s : st_.stems) {
      const int y0 = static_cast<int>(std::floor(std::min(s.head_end.y, s.free_end.y)));
      const int y1 = static_cast<int>(std::ceil(std::max(s.head_end.y, s.free_end.y)));
      for (int y = std::max(0, y0); y <= std::min(residual.rows - 1, y1); ++y) {
        const double x = stemX(s, y);
        const int xa = std::max(0, static_cast<int>(std::lround(x - (s.width - 1) / 2)) - 1);
        const int xb = std::min(residual.cols - 1, static_cast<int>(std::lround(x + (s.width - 1) / 2)) + 1);
        if (xa <= xb) residual(cv::Rect(xa, y, xb - xa + 1, 1)).setTo(0);
      }
    }
    for (const auto& h : nh_.noteheads) residual(detail::clip(h.bounds, residual.size())).setTo(0);
    cv::Mat labels;
    cv::connectedComponents(residual, labels, 8, CV_32S);

    std::vector<Flag> flags;
    for (std::size_t i = 0; i < st_.stems.size(); ++i) {
      if (beamed[i] || st_.stems[i].direction == StemDirection::kUnknown) continue;
      FlagCandidate c;
      std::optional<Flag> f = flagOn(st_.stems[i], residual, labels, c);
      if (f) flags.push_back(std::move(*f));
      if (c.accepted || (cfg_.keep_rejected && !c.rejection.empty() && c.rejection != "no ink at the stem tip")) {
        result.flag_candidates.push_back(std::move(c));
      }
    }
    std::sort(flags.begin(), flags.end(), [](const Flag& p, const Flag& q) {
      if (p.staff_index != q.staff_index) return p.staff_index < q.staff_index;
      return p.center.x < q.center.x;
    });
    for (std::size_t k = 0; k < flags.size(); ++k) {
      flags[k].id = {SymbolType::kFlag, static_cast<std::uint32_t>(k + 1)};
      result.flag_stems.push_back({flags[k].id, flags[k].stem, flags[k].confidence});
    }
    result.flags = std::move(flags);
  }

  std::optional<Flag> flagOn(const Stem& s, const cv::Mat& residual, const cv::Mat& labels, FlagCandidate& c) const {
    c.stem = s.id;
    const double d = interlineNear(in_.staves, s.free_end, d_);
    const int dirY = s.direction == StemDirection::kUp ? +1 : -1;  // from the tip towards the heads
    const double tip = s.free_end.y;
    // Flags are on the right of the stem.
    const int right = static_cast<int>(std::lround(std::max(s.head_end.x, s.free_end.x) + (s.width - 1) / 2)) + 1;
    const int reach = static_cast<int>(std::lround(cfg_.flag_reach * d));
    const double toHead = std::abs(s.head_end.y - tip) - 0.6 * d;
    const double extent = std::min(cfg_.max_flag_extent * d, toHead);
    const int ya = static_cast<int>(std::lround(dirY > 0 ? tip - 0.3 * d : tip - extent));
    const int yb = static_cast<int>(std::lround(dirY > 0 ? tip + extent : tip + 0.3 * d));
    const cv::Rect zone = detail::clip(cv::Rect(right + 1, ya, reach, yb - ya + 1), residual.size());
    if (zone.area() == 0) {
      c.rejection = "no ink at the stem tip";
      return std::nullopt;
    }
    // Components touching the stem's right side inside the zone.
    const cv::Rect strip = detail::clip(cv::Rect(right + 1, ya, 2, yb - ya + 1), residual.size());
    std::vector<int> touching;
    double first = 1e9;
    for (int y = strip.y; y < strip.br().y; ++y) {
      for (int x = strip.x; x < strip.br().x; ++x) {
        const int l = labels.at<int>(y, x);
        if (l <= 0) continue;
        if (std::find(touching.begin(), touching.end(), l) == touching.end()) touching.push_back(l);
        first = std::min(first, std::abs(y - tip));
      }
    }
    if (touching.empty()) {
      c.rejection = "no ink at the stem tip";
      return std::nullopt;
    }
    cv::Mat mask = cv::Mat::zeros(zone.size(), CV_8UC1);
    for (int l : touching) mask |= (labels(zone) == l);
    const cv::Rect local = detail::nonZeroBounds(mask, cv::Rect(0, 0, mask.cols, mask.rows));
    c.bounds = local + zone.tl();
    c.width = (c.bounds.br().x - right) / d;

    // Count: flags crossing vertical scan lines.
    std::vector<int> counts;
    // Close to the stem every flag crosses once (further out, the tail of
    // the last flag curls back and would be counted twice).
    for (double f : {0.2, 0.3, 0.4}) {
      const int x = static_cast<int>(std::lround(f * d)) - 2;  // mask starts 2 px right of the stem
      if (x < 0 || x >= mask.cols) {
        counts.push_back(0);
        continue;
      }
      int runs = 0, gap = 2;
      for (int y = 0; y < mask.rows; ++y) {
        if (mask.at<unsigned char>(y, x)) {
          if (gap > 1) ++runs;
          gap = 0;
        } else {
          ++gap;
        }
      }
      counts.push_back(runs);
    }
    std::sort(counts.begin(), counts.end());
    c.count = counts[1];
    const double along = dirY > 0 ? c.bounds.br().y - tip : tip - c.bounds.y;
    c.count_from_extent = 1 + std::max(0, static_cast<int>(std::lround((along / d - 2.2) / 0.8)));

    auto reject = [&](const std::string& why) {
      if (c.rejection.empty()) c.rejection = why;
    };
    if (first > cfg_.flag_start * d) reject("does not start at the stem tip");
    if (c.width < cfg_.min_flag_width) reject("too narrow");
    if (c.count == 0) reject("no flag crossing the scan lines");
    if (c.count > 4) reject("too many strokes");

    const SymbolId endHead = s.noteheads.empty() ? SymbolId{} : s.noteheads.front();
    double headScore = 1.0;
    for (const auto& h : nh_.noteheads) {
      if (h.id == endHead && h.type != NoteheadType::kFilled) headScore = 0.5;  // flags belong to filled heads
    }
    const bool agree = c.count == c.count_from_extent;
    const double contact = 1.0 - ramp(first, 0.25 * d, cfg_.flag_start * d);
    const double width = ramp(c.width, cfg_.min_flag_width, cfg_.min_flag_width + 0.3);
    c.score = geometricMean({std::max(1e-3, contact), std::max(1e-3, width), agree ? 1.0 : 0.65, headScore});
    if (c.rejection.empty() && c.score < cfg_.min_confidence) reject("low confidence");
    c.accepted = c.rejection.empty();
    if (!c.accepted) return std::nullopt;

    Flag f;
    f.page_index = in_.page_index;
    f.staff_index = s.staff_index;
    f.bounds = c.bounds;
    f.center = detail::rectCenter(c.bounds);
    f.stem = s.id;
    f.count = c.count;
    f.direction = s.direction;
    f.confidence = clampConfidence(c.score);
    if (!agree) {
      f.status = RecognitionStatus::kAmbiguous;
      f.alternatives.push_back({std::to_string(c.count_from_extent), clampConfidence(0.5 * c.score)});
    }
    return f;
  }

  const BeamFlagDetectionConfig& cfg_;
  const RecognitionInput& in_;
  const NoteheadDetectionResult& nh_;
  const StemDetectionResult& st_;
  cv::Mat healed_;
  double d_ = 20.0;
};

}  // namespace

Result<BeamFlagDetectionResult> BeamFlagDetector::detect(const RecognitionInput& input,
                                                         const NoteheadDetectionResult& noteheads,
                                                         const StemDetectionResult& stems) const {
  if (auto st = config_.validate(); !st) return st.error();
  if (auto st = input.validate(); !st) return st.error();
  const auto start = std::chrono::steady_clock::now();
  BeamFlagDetectionResult result;
  if (input.staves.staves.empty()) {
    result.warnings.push_back("no staves: beam/flag detection skipped");
    return result;
  }
  if (stems.stems.empty()) {
    result.warnings.push_back("no stems: beam/flag detection skipped");
    return result;
  }
  try {
    result = Detector(config_, input, noteheads, stems).run();
  } catch (const cv::Exception& e) {
    return makeError(ErrorCode::kProcessingFailed, std::string("beam/flag detection failed: ") + e.what());
  }
  result.elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  NAVASYNC_LOG(kDebug, "beam", result.beams.size() << " beams in " << result.groups.size() << " groups, "
                                                   << result.flags.size() << " flags");
  return result;
}

}  // namespace navasync
