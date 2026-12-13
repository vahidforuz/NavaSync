#include "navasync/recognition/clef/clef_recognition.hpp"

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

std::string_view toString(ClefShape shape) noexcept {
  switch (shape) {
    case ClefShape::kG: return "G";
    case ClefShape::kF: return "F";
    case ClefShape::kC: return "C";
  }
  return "G";
}

std::string_view toString(ClefType type) noexcept {
  switch (type) {
    case ClefType::kUnknown: return "unknown";
    case ClefType::kTreble: return "treble";
    case ClefType::kBass: return "bass";
    case ClefType::kAlto: return "alto";
    case ClefType::kTenor: return "tenor";
  }
  return "unknown";
}

std::string clefName(ClefShape shape, int step) {
  switch (shape) {
    case ClefShape::kG:
      if (step == 6) return "treble";
      if (step == 8) return "french_violin";
      return "";
    case ClefShape::kF:
      if (step == 2) return "bass";
      if (step == 4) return "baritone_f";
      if (step == 0) return "subbass";
      return "";
    case ClefShape::kC:
      if (step == 4) return "alto";
      if (step == 2) return "tenor";
      if (step == 8) return "soprano";
      if (step == 6) return "mezzo_soprano";
      if (step == 0) return "baritone_c";
      return "";
  }
  return "";
}

namespace {

ClefType supportedType(ClefShape shape, int step) {
  const std::string name = clefName(shape, step);
  if (name == "treble") return ClefType::kTreble;
  if (name == "bass") return ClefType::kBass;
  if (name == "alto") return ClefType::kAlto;
  if (name == "tenor") return ClefType::kTenor;
  return ClefType::kUnknown;
}

/// Full-size glyph heights (interlines) used to flag small clefs.
double fullHeight(ClefShape s) {
  switch (s) {
    case ClefShape::kG: return 7.5;
    case ClefShape::kF: return 3.6;
    case ClefShape::kC: return 4.0;
  }
  return 4.0;
}

}  // namespace

Status ClefRecognitionConfig::validate() const {
  auto bad = [](const std::string& m) { return makeError(ErrorCode::kInvalidArgument, "clef recognition: " + m); };
  if (!(min_part_height > 0.5 && min_part_height < 8)) return bad("min_part_height must be in (0.5, 8)");
  if (!(group_gap >= 0 && group_gap < 2)) return bad("group_gap must be in [0, 2)");
  if (!(dot_reach > 0 && dot_reach < 3)) return bad("dot_reach must be in (0, 3)");
  if (!(min_confidence >= 0 && min_confidence < 1)) return bad("min_confidence must be in [0, 1)");
  if (!(ambiguity_margin >= 0 && ambiguity_margin < 1)) return bad("ambiguity_margin must be in [0, 1)");
  if (!(max_line_offset > 0 && max_line_offset <= 1)) return bad("max_line_offset must be in (0, 1]");
  return okStatus();
}

ClefRecognizer::ClefRecognizer(ClefRecognitionConfig config) : config_(config) {}

namespace {

/// The page without staff lines, for clef segmentation. Removes, on each
/// staff line, the vertical black runs of the binary page no taller than a
/// line (plus blur): a symbol crossing the line keeps its pixels, so no gap
/// healing is needed. Unlike the general staff removal (step 5), which
/// keeps line pixels near symbols, this leaves no line stubs joining a clef
/// to the system barline or to the key signature (common on photographed
/// pages, where the lines are locally thicker than their mean).
cv::Mat lineFreeImage(const cv::Mat& binary, const StaffDetectionResult& staves) {
  cv::Mat out = binary.clone();
  const int rows = out.rows, cols = out.cols;
  struct Run {
    int x, a, b;
  };
  std::vector<Run> erased;
  for (const Staff& staff : staves.staves) {
    const double d = staff.geometry.interline;
    const double t = std::max(1.0, staff.geometry.line_thickness);
    if (d <= 0) continue;
    const int reach = static_cast<int>(std::ceil(t / 2 + std::max(2.0, 0.15 * d)));
    const int maxRun = static_cast<int>(std::lround(std::max(1.8 * t, t + 0.25 * d)));
    const int margin = static_cast<int>(std::lround(d));
    const int x0 = std::max(0, staff.geometry.left - margin), x1 = std::min(cols - 1, staff.geometry.right + margin);
    for (int step = 0; step <= 8; step += 2) {
      for (int x = x0; x <= x1; ++x) {
        const int yc = static_cast<int>(std::lround(staff.yForStep(step, x)));
        const int lo = std::max(0, yc - reach), hi = std::min(rows - 1, yc + reach);
        for (int y = lo; y <= hi; ++y) {
          if (!out.at<unsigned char>(y, x)) continue;
          int a = y, b = y;
          while (a > 0 && out.at<unsigned char>(a - 1, x)) --a;
          while (b + 1 < rows && out.at<unsigned char>(b + 1, x)) ++b;
          if (b - a + 1 <= maxRun) {
            for (int k = a; k <= b; ++k) out.at<unsigned char>(k, x) = 0;
            erased.push_back({x, a, b});
          }
          y = b;
        }
      }
    }
  }
  // A symbol crossing a line (also diagonally) continues just above and just
  // below the erased run: put the run back. Bare line stubs stay erased.
  auto inkNear = [&](int y, int x) {
    if (y < 0 || y >= rows) return false;
    for (int dx = -2; dx <= 2; ++dx) {
      const int xx = x + dx;
      if (xx >= 0 && xx < cols && out.at<unsigned char>(y, xx)) return true;
    }
    return false;
  };
  std::vector<Run> restore;
  for (const Run& r : erased) {
    if (inkNear(r.a - 1, r.x) && inkNear(r.b + 1, r.x)) restore.push_back(r);
  }
  for (const Run& r : restore) {
    for (int k = r.a; k <= r.b; ++k) out.at<unsigned char>(k, r.x) = 255;
  }
  // System barlines and braces (vertical runs longer than any clef stroke,
  // > 8.5 interlines): a clef touching the barline at the system start
  // would otherwise be one component with it.
  double d = staves.global_interline;
  if (d <= 0 && !staves.staves.empty()) d = staves.staves.front().geometry.interline;
  if (d > 0) {
    const int longRun = static_cast<int>(std::lround(8.5 * d));
    for (int x = 0; x < cols; ++x) {
      for (int y = 0; y < rows; ++y) {
        if (!out.at<unsigned char>(y, x)) continue;
        int b = y;
        while (b + 1 < rows && out.at<unsigned char>(b + 1, x)) ++b;
        if (b - y + 1 > longRun) {
          for (int k = y; k <= b; ++k) out.at<unsigned char>(k, x) = 0;
        }
        y = b;
      }
    }
  }
  return out;
}

struct Component {
  cv::Rect box;
  int area = 0;
  int label = 0;
};

class Recognizer {
 public:
  Recognizer(const ClefRecognitionConfig& cfg, const RecognitionInput& in, const NoteheadDetectionResult& nh,
             const StemDetectionResult& st)
      : cfg_(cfg), in_(in), nh_(nh), st_(st) {}

  ClefRecognitionResult run() {
    ClefRecognitionResult result;
    std::vector<Clef> clefs;
    // Pass 1: the staff-removed page with gaps healed (clean pages).
    segment(in_.staff_mask.empty() ? in_.staff_removed : healStaffGaps(in_.staff_removed, in_.staff_mask));
    detect(result, clefs, {});
    // Pass 2, for staves still without a clef at their start: the page with
    // the staff lines cut from the binary image and barlines/braces
    // removed. On photographed pages the step-5 removal keeps line stubs
    // that join the clef to the system barline or the key signature, so
    // pass 1 sees one large non-clef shape there.
    std::vector<int> missing;
    for (std::size_t k = 0; k < in_.staves.staves.size(); ++k) {
      const Staff& staff = in_.staves.staves[k];
      const bool found = std::any_of(clefs.begin(), clefs.end(), [&](const Clef& c) {
        return c.staff_index == static_cast<int>(k) &&
               c.bounds.x <= staff.geometry.left + 8 * staff.geometry.interline;
      });
      if (!found) missing.push_back(static_cast<int>(k));
    }
    if (!missing.empty() && !in_.binary.empty()) {
      segment(lineFreeImage(in_.binary, in_.staves));
      recovery_ = true;
      detect(result, clefs, missing);
      recovery_ = false;
    }
    finish(result, clefs);
    return result;
  }

  void segment(const cv::Mat& image) {
    healed_ = image;
    comps_.clear();
    cv::Mat stats, centroids;
    const int n = cv::connectedComponentsWithStats(healed_, labels_, stats, centroids, 8, CV_32S);
    for (int i = 1; i < n; ++i) {
      comps_.push_back({cv::Rect(stats.at<int>(i, cv::CC_STAT_LEFT), stats.at<int>(i, cv::CC_STAT_TOP),
                                 stats.at<int>(i, cv::CC_STAT_WIDTH), stats.at<int>(i, cv::CC_STAT_HEIGHT)),
                        stats.at<int>(i, cv::CC_STAT_AREA), i});
    }
  }

  /// Seeds and evaluates groups of the current segmentation. With `only`
  /// non-empty, accepts start-of-staff clefs on those staves only.
  void detect(ClefRecognitionResult& result, std::vector<Clef>& clefs, const std::vector<int>& only) {
    // Seeds: tall parts near a staff, largest first.
    std::vector<std::size_t> seeds;
    for (std::size_t i = 0; i < comps_.size(); ++i) {
      const auto& c = comps_[i];
      const cv::Point2d centre = detail::rectCenter(c.box);
      const int staff = nearestStaff(in_.staves, centre, 3.0);
      if (staff < 0) continue;
      const Staff& st = in_.staves.staves[static_cast<std::size_t>(staff)];
      const double d = st.geometry.interline;
      if (c.box.height < cfg_.min_part_height * d || c.box.height > 10 * d || c.box.width > 4 * d) continue;
      if (!only.empty() && (std::find(only.begin(), only.end(), staff) == only.end() ||
                            c.box.x > st.geometry.left + 8 * d)) {
        continue;
      }
      seeds.push_back(i);
    }
    std::sort(seeds.begin(), seeds.end(), [&](std::size_t p, std::size_t q) { return comps_[p].area > comps_[q].area; });
    std::vector<bool> used(comps_.size(), false);
    for (std::size_t s : seeds) {
      if (used[s]) continue;
      std::vector<std::size_t> group = grow(s, used);
      ClefCandidate c;
      std::optional<Clef> clef = evaluate(group, c);
      if (clef && !only.empty() && std::find(only.begin(), only.end(), clef->staff_index) == only.end()) {
        c.accepted = false;
        c.rejection = "second pass: staff already has a clef";
        clef.reset();
      }
      if (clef) {
        for (std::size_t g : group) used[g] = true;
        clefs.push_back(std::move(*clef));
      }
      if (c.accepted || cfg_.keep_rejected) result.candidates.push_back(std::move(c));
    }
  }

 private:
  /// The seed plus neighbouring tall pieces (C-clef bars) and dots on its
  /// right (F clef).
  std::vector<std::size_t> grow(std::size_t seed, const std::vector<bool>& used) const {
    const cv::Rect sb = comps_[seed].box;
    const double d = interlineNear(in_.staves, detail::rectCenter(sb), 20.0);
    std::vector<std::size_t> group{seed};
    cv::Rect box = sb;
    // Tall neighbours, left or right, overlapping vertically.
    for (int pass = 0; pass < 2; ++pass) {
      for (std::size_t i = 0; i < comps_.size(); ++i) {
        if (used[i] || std::find(group.begin(), group.end(), i) != group.end()) continue;
        const cv::Rect b = comps_[i].box;
        if (b.height < 0.6 * sb.height) continue;
        const int gap = std::max(b.x - box.br().x, box.x - b.br().x);
        if (gap > cfg_.group_gap * d) continue;
        const int overlap = std::min(b.br().y, box.br().y) - std::max(b.y, box.y);
        if (overlap < 0.7 * std::min(b.height, box.height)) continue;
        if ((box | b).width > 4 * d) continue;
        group.push_back(i);
        box |= b;
      }
    }
    // Small pieces (dots, balls) inside or right of the box.
    const cv::Rect zone(box.x, box.y, box.width + static_cast<int>(cfg_.dot_reach * d), box.height);
    for (std::size_t i = 0; i < comps_.size(); ++i) {
      if (used[i] || std::find(group.begin(), group.end(), i) != group.end()) continue;
      const cv::Rect b = comps_[i].box;
      // Pass 2: dots touching a staff line keep a short line remnant.
      if (b.width > 0.6 * d || b.height > (recovery_ ? 1.0 : 0.6) * d) continue;
      if ((b & zone) != b) continue;
      group.push_back(i);
    }
    return group;
  }

  std::optional<Clef> evaluate(const std::vector<std::size_t>& group, ClefCandidate& c) {
    cv::Rect box;
    for (std::size_t g : group) box = box.area() ? box | comps_[g].box : comps_[g].box;
    c.bounds = box;
    c.staff_index = nearestStaff(in_.staves, detail::rectCenter(box), 3.0);
    auto reject = [&](const std::string& why) {
      if (c.rejection.empty()) c.rejection = why;
    };
    if (c.staff_index < 0) {
      reject("far from every staff");
      return std::nullopt;
    }
    const Staff& staff = in_.staves.staves[static_cast<std::size_t>(c.staff_index)];
    const double d = staff.interlineAt(box.x + box.width / 2.0);
    // Notes: a recognised stem lying in the group is not part of a clef.
    for (const auto& s : st_.stems) {
      const cv::Point mid(static_cast<int>(std::lround(s.center.x)), static_cast<int>(std::lround(s.center.y)));
      if (!box.contains(mid)) continue;
      for (std::size_t g : group) {
        if (labels_.at<int>(mid) == comps_[g].label || labels_.at<int>(mid + cv::Point(1, 0)) == comps_[g].label ||
            labels_.at<int>(mid - cv::Point(1, 0)) == comps_[g].label) {
          reject("contains a stem (note)");
          return std::nullopt;
        }
      }
    }
    c.height = box.height / d;
    c.width = box.width / d;

    cv::Mat mask = cv::Mat::zeros(box.size(), CV_8UC1);
    for (std::size_t g : group) mask |= (labels_(box) == comps_[g].label);

    // Dots: small round pieces in the right part.
    std::vector<cv::Point2d> dots;
    for (std::size_t g : group) {
      const cv::Rect b = comps_[g].box;
      if (b.width > 0.6 * d || b.height > (recovery_ ? 1.0 : 0.6) * d || b.width < 0.12 * d) continue;
      if (b.x < box.x + 0.55 * box.width) continue;
      const double aspect = static_cast<double>(b.width) / b.height;
      if (aspect < (recovery_ ? 0.45 : 0.6) || aspect > 1.6) continue;
      dots.push_back(detail::rectCenter(b));
    }
    // A pair of dots one interline apart.
    std::optional<double> dotMid;
    for (std::size_t i = 0; i < dots.size() && !dotMid; ++i) {
      for (std::size_t j = i + 1; j < dots.size(); ++j) {
        const double dy = std::abs(dots[i].y - dots[j].y), dx = std::abs(dots[i].x - dots[j].x);
        if (dy > 0.6 * d && dy < 1.5 * d && dx < 0.4 * d) {
          dotMid = (dots[i].y + dots[j].y) / 2;
          break;
        }
      }
    }
    c.dots = dotMid ? 2 : std::min<int>(1, static_cast<int>(dots.size()));

    // Holes.
    std::vector<std::vector<cv::Point>> contours;
    std::vector<cv::Vec4i> hierarchy;
    cv::findContours(mask.clone(), contours, hierarchy, cv::RETR_CCOMP, cv::CHAIN_APPROX_NONE);
    std::vector<std::pair<cv::Point2d, double>> holes;
    for (std::size_t i = 0; i < contours.size(); ++i) {
      if (hierarchy[i][3] < 0) continue;
      const cv::Moments m = cv::moments(contours[i]);
      if (m.m00 < 0.03 * d * d) continue;
      holes.push_back({{box.x + m.m10 / m.m00, box.y + m.m01 / m.m00}, m.m00});
    }
    c.holes = static_cast<int>(holes.size());

    // Thick bar along the left edge (C clef).
    {
      const int band = std::max(2, static_cast<int>(std::lround(0.2 * d)));
      const int minRun = std::max(3, static_cast<int>(std::lround(0.28 * d)));
      int rows = 0, barRows = 0;
      for (int y = box.height / 20; y < box.height - box.height / 20; ++y) {
        ++rows;
        const auto* row = mask.ptr<unsigned char>(y);
        int x = 0;
        while (x < std::min(band, mask.cols) && !row[x]) ++x;
        if (x >= band) continue;
        int e = x;
        while (e < mask.cols && row[e]) ++e;
        if (e - x >= minRun) ++barRows;
      }
      c.bar = rows ? static_cast<double>(barRows) / rows : 0.0;
    }
    // Top/bottom mirror symmetry.
    {
      cv::Mat flipped;
      cv::flip(mask, flipped, 0);
      const double inter = cv::countNonZero(mask & flipped), uni = cv::countNonZero(mask | flipped);
      c.symmetry = uni > 0 ? inter / uni : 0.0;
    }

    const double top = staff.yForStep(0, box.x + box.width / 2.0), bottom = staff.yForStep(8, box.x + box.width / 2.0);
    const double above = (top - box.y) / d, below = (box.br().y - bottom) / d;
    const double h = c.height, w = c.width;
    // Each shape: the geometric mean of supporting features, multiplied by
    // the gate of its defining feature (G: height and top, F: the two dots, C: the
    // thick bar and the symmetry).
    c.score_g = geometricMean({holes.empty() ? 0.35 : 1.0, 1.0 - 0.6 * c.bar, std::max(1e-3, ramp(w, 0.9, 1.3)),
                               std::max(0.2, ramp(above + below, 0.0, 1.0))}) *
                ramp(h, 4.6, 5.4) * (1 - ramp(h, 8.6, 9.5)) *
                // Every G clef (also small and French violin ones) rises
                // above the top line; chords with ledger lines below do not.
                ramp(above, 0.1, 0.35);
    c.score_f = geometricMean({std::max(1e-3, ramp(h, 2.2, 2.6) * (1 - ramp(h, 4.4, 5.0))), 1.0 - 0.6 * c.bar,
                               std::max(1e-3, ramp(w, 1.3, 1.8)), 1.0 - 0.5 * ramp(c.symmetry, 0.5, 0.8)}) *
                (c.dots == 2 ? 1.0 : c.dots == 1 ? 0.55 : 0.2);
    c.score_c = geometricMean({std::max(1e-3, ramp(h, 2.6, 2.9) * (1 - ramp(h, 4.6, 5.2))),
                               std::max(1e-3, ramp(w, 1.3, 1.6)), c.dots == 2 ? 0.5 : 1.0}) *
                std::sqrt(ramp(c.bar, 0.5, 0.85) * ramp(c.symmetry, 0.4, 0.7));

    std::vector<std::pair<double, ClefShape>> scores{
        {c.score_g, ClefShape::kG}, {c.score_f, ClefShape::kF}, {c.score_c, ClefShape::kC}};
    std::sort(scores.begin(), scores.end(), [](const auto& p, const auto& q) { return p.first > q.first; });
    const auto [best, shape] = scores[0];
    if (best < cfg_.min_confidence) {
      reject("not a clef shape");
      return std::nullopt;
    }

    // Reference point.
    double yRef = 0;
    double refQuality = 1.0;
    switch (shape) {
      case ClefShape::kG: {
        // The spiral wraps the reference line at ≈ 61 % of the height; a
        // hole of the spiral close to that point refines it.
        const double expected = box.y + 0.61 * box.height;
        yRef = expected;
        refQuality = 0.85;
        double nearest = 0.5 * d;
        for (const auto& [p, a] : holes) {
          if (std::abs(p.y - expected) < nearest) {
            nearest = std::abs(p.y - expected);
            yRef = (p.y + expected) / 2;
            refQuality = 1.0;
          }
        }
        break;
      }
      case ClefShape::kF:
        if (dotMid) yRef = *dotMid;
        else {
          yRef = box.y + 0.19 * box.height;
          refQuality = 0.7;
          // One dot (the other lost to a staff line or merged with it): the
          // dots straddle the reference line, so the line is half an
          // interline above or below it; take the side nearer the body
          // estimate.
          if (recovery_ && dots.size() == 1) {
            const double up = dots[0].y - d / 2, down = dots[0].y + d / 2;
            yRef = std::abs(up - yRef) <= std::abs(down - yRef) ? up : down;
            refQuality = 0.8;
          }
        }
        break;
      case ClefShape::kC: yRef = box.y + box.height / 2.0; break;
    }
    const double cx = box.x + box.width / 2.0;
    c.measured_step = staff.stepAt(yRef, cx);
    const int step = static_cast<int>(std::lround(c.measured_step / 2.0)) * 2;
    const double offset = std::abs(c.measured_step - step);
    if (offset > cfg_.max_line_offset) {
      reject("reference point between lines");
      return std::nullopt;
    }
    if (step < -4 || step > 12) {
      reject("reference line far outside the staff");
      return std::nullopt;
    }

    Clef clef;
    clef.page_index = in_.page_index;
    clef.staff_index = c.staff_index;
    clef.bounds = box;
    clef.center = detail::rectCenter(box);
    clef.shape = shape;
    clef.reference_step = step;
    clef.reference_line = step >= 0 && step <= 8 ? 5 - step / 2 : 0;
    clef.measured_step = c.measured_step;
    clef.reference_y = staff.yForStep(step, cx);
    clef.small = h < 0.88 * fullHeight(shape);
    clef.type = supportedType(shape, step);
    const double position = 1.0 - 0.5 * ramp(offset, 0.3, cfg_.max_line_offset);
    clef.confidence = clampConfidence(best * position * refQuality);
    const double margin = best - scores[1].first;
    if (clef.type == ClefType::kUnknown) {
      clef.status = RecognitionStatus::kUnresolved;
      const std::string name = clefName(shape, step);
      clef.alternatives.push_back(
          {name.empty() ? std::string(toString(shape)) + "_clef_step_" + std::to_string(step) : name, clef.confidence});
    } else if (margin < cfg_.ambiguity_margin) {
      clef.status = RecognitionStatus::kAmbiguous;
    }
    // Other shapes on the same reference point, by score.
    for (std::size_t k = 1; k < scores.size(); ++k) {
      if (scores[k].first < 0.1) continue;
      const ClefShape other = scores[k].second;
      const std::string name = clefName(other, step);
      clef.alternatives.push_back({name.empty() ? std::string(toString(other)) + "_clef_step_" + std::to_string(step)
                                                : name,
                                   clampConfidence(scores[k].first * position)});
    }
    c.accepted = true;
    return clef;
  }

  void finish(ClefRecognitionResult& result, std::vector<Clef>& clefs) const {
    std::sort(clefs.begin(), clefs.end(), [](const Clef& p, const Clef& q) {
      if (p.staff_index != q.staff_index) return p.staff_index < q.staff_index;
      return p.center.x < q.center.x;
    });
    int lastStaff = -1;
    for (std::size_t k = 0; k < clefs.size(); ++k) {
      Clef& c = clefs[k];
      c.id = {SymbolType::kClef, static_cast<std::uint32_t>(k + 1)};
      c.change = c.staff_index == lastStaff;
      lastStaff = c.staff_index;
      for (const auto& h : nh_.noteheads) {
        const cv::Rect inner(c.bounds.x + 1, c.bounds.y + 1, c.bounds.width - 2, c.bounds.height - 2);
        if (inner.contains(cv::Point(static_cast<int>(h.center.x), static_cast<int>(h.center.y))) &&
            detail::coveredBy(h.bounds, c.bounds) > 0.8) {
          result.noteheads_inside.push_back(h.id);
        }
      }
    }
    result.clefs = std::move(clefs);
  }

  const ClefRecognitionConfig& cfg_;
  const RecognitionInput& in_;
  const NoteheadDetectionResult& nh_;
  const StemDetectionResult& st_;
  cv::Mat healed_, labels_;
  bool recovery_ = false;  ///< pass 2 (line-free segmentation at staff starts)
  std::vector<Component> comps_;
};

}  // namespace

Result<ClefRecognitionResult> ClefRecognizer::recognize(const RecognitionInput& input,
                                                        const NoteheadDetectionResult& noteheads,
                                                        const StemDetectionResult& stems) const {
  if (auto st = config_.validate(); !st) return st.error();
  if (auto st = input.validate(); !st) return st.error();
  const auto start = std::chrono::steady_clock::now();
  ClefRecognitionResult result;
  if (input.staves.staves.empty()) {
    result.warnings.push_back("no staves: clef recognition skipped");
    return result;
  }
  try {
    result = Recognizer(config_, input, noteheads, stems).run();
  } catch (const cv::Exception& e) {
    return makeError(ErrorCode::kProcessingFailed, std::string("clef recognition failed: ") + e.what());
  }
  // Staves without a clef at their start.
  std::vector<bool> has(input.staves.staves.size(), false);
  for (const auto& c : result.clefs) {
    if (c.staff_index >= 0) has[static_cast<std::size_t>(c.staff_index)] = true;
  }
  for (std::size_t i = 0; i < has.size(); ++i) {
    if (!has[i]) result.warnings.push_back("staff " + std::to_string(i) + ": no clef found");
  }
  result.elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  NAVASYNC_LOG(kDebug, "clef", result.clefs.size() << " clefs, " << result.candidates.size() << " candidates");
  return result;
}

}  // namespace navasync
