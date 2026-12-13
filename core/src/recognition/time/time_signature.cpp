// Time signature recognition (step 13.2). See time_signature.hpp.

#include "navasync/recognition/time/time_signature.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <map>
#include <numeric>
#include <set>

#include <opencv2/imgproc.hpp>

#include "navasync/common/logging.hpp"
#include "navasync/recognition/measure/measure.hpp"

namespace navasync {

namespace {

// ---------------------------------------------------------------------------
// Digit prototypes and classification

constexpr int kNormH = 32;
constexpr int kNormW = 40;

/// Number of holes (inner contours of a reasonable size) of a binary glyph.
int countHoles(const cv::Mat& glyph) {
  cv::Mat padded;
  cv::copyMakeBorder(glyph, padded, 1, 1, 1, 1, cv::BORDER_CONSTANT, 0);
  padded = padded > 0;
  std::vector<std::vector<cv::Point>> contours;
  std::vector<cv::Vec4i> hierarchy;
  cv::findContours(padded, contours, hierarchy, cv::RETR_CCOMP, cv::CHAIN_APPROX_SIMPLE);
  const double minArea = std::max(3.0, 0.004 * glyph.rows * glyph.rows);
  int holes = 0;
  for (std::size_t i = 0; i < contours.size(); ++i) {
    if (hierarchy[i][3] >= 0 && std::abs(cv::contourArea(contours[i])) >= minArea) ++holes;
  }
  return holes;
}

/// Tight crop of the ink.
cv::Mat tight(const cv::Mat& glyph) {
  std::vector<cv::Point> pts;
  cv::findNonZero(glyph, pts);
  if (pts.empty()) return {};
  return glyph(cv::boundingRect(pts)).clone();
}

/// Height-normalised, aspect-preserving, blurred, zero-mean unit vector.
cv::Mat normalise(const cv::Mat& crop) {
  const double s = static_cast<double>(kNormH) / crop.rows;
  const int w = std::clamp(static_cast<int>(std::lround(crop.cols * s)), 1, kNormW);
  cv::Mat f;
  crop.convertTo(f, CV_32F, 1.0 / 255.0);
  cv::resize(f, f, {w, kNormH}, 0, 0, cv::INTER_AREA);
  cv::Mat canvas = cv::Mat::zeros(kNormH, kNormW, CV_32F);
  f.copyTo(canvas(cv::Rect((kNormW - w) / 2, 0, w, kNormH)));
  cv::GaussianBlur(canvas, canvas, {0, 0}, 1.6);
  canvas -= cv::mean(canvas)[0];
  const double n = cv::norm(canvas);
  if (n > 1e-9) canvas /= n;
  return canvas;
}

struct Proto {
  int digit;
  cv::Mat vec;
  int holes;
};

const std::vector<Proto>& prototypes() {
  static const std::vector<Proto> bank = [] {
    std::vector<Proto> out;
    const int fonts[] = {cv::FONT_HERSHEY_SIMPLEX, cv::FONT_HERSHEY_DUPLEX, cv::FONT_HERSHEY_COMPLEX,
                         cv::FONT_HERSHEY_TRIPLEX};
    for (int font : fonts) {
      for (int thick : {3, 7, 11}) {
        for (int digit = 0; digit <= 9; ++digit) {
          cv::Mat m = cv::Mat::zeros(160, 160, CV_8U);
          cv::putText(m, std::to_string(digit), {35, 120}, font, 2.6, 255, thick, cv::LINE_8);
          const cv::Mat c = tight(m);
          out.push_back({digit, normalise(c), countHoles(c)});
        }
      }
    }
    return out;
  }();
  return bank;
}

// ---------------------------------------------------------------------------
// Common / cut time shape

/// How well a tight binary crop looks like a "C": a bowl closed on the
/// left, top and bottom, open in the right middle, without a hole.
double cShapeScore(const cv::Mat& c) {
  if (c.empty() || c.rows < 6 || c.cols < 4) return 0.0;
  const double aspect = static_cast<double>(c.cols) / c.rows;
  if (aspect < 0.6 || aspect > 1.2) return 0.0;
  auto fraction = [&](double r0, double r1, double c0, double c1) {
    const cv::Rect r(static_cast<int>(c0 * c.cols), static_cast<int>(r0 * c.rows),
                     std::max(1, static_cast<int>((c1 - c0) * c.cols)), std::max(1, static_cast<int>((r1 - r0) * c.rows)));
    return cv::countNonZero(c(r & cv::Rect(0, 0, c.cols, c.rows))) / static_cast<double>(r.area());
  };
  // Left side: ink in every row of the middle part.
  int rows = 0, covered = 0;
  for (int y = c.rows / 5; y < c.rows - c.rows / 5; ++y, ++rows) {
    covered += cv::countNonZero(c.row(y).colRange(0, std::max(1, c.cols * 2 / 5))) > 0;
  }
  const double left = rows ? static_cast<double>(covered) / rows : 0.0;
  // Top and bottom arcs reach the right half.
  auto reachesRight = [&](int y0, int y1) {
    for (int y = y0; y < y1; ++y) {
      if (cv::countNonZero(c.row(y).colRange(c.cols * 3 / 5, c.cols)) > 0) return 1.0;
    }
    return 0.0;
  };
  const double top = reachesRight(0, std::max(1, c.rows / 4));
  const double bottom = reachesRight(c.rows - std::max(1, c.rows / 4), c.rows);
  // Below the ball of the upper end (which may hang to the middle).
  const double open = 1.0 - std::min(1.0, fraction(0.52, 0.68, 0.62, 1.0) / 0.2);
  const double noHole = countHoles(c) == 0 ? 1.0 : 0.0;
  const double hollow = 1.0 - std::min(1.0, fraction(0.3, 0.7, 0.35, 0.65) / 0.35);
  return (left + top + bottom + open + noHole + hollow) / 6.0;
}

bool validDenominator(int d) { return d == 1 || d == 2 || d == 4 || d == 8 || d == 16 || d == 32 || d == 64; }

struct Cluster {
  cv::Rect box;  // page coordinates
  cv::Mat mask;  // ink of its components, box-sized
};

}  // namespace

std::string_view toString(TimeSignatureDisplay d) noexcept {
  switch (d) {
    case TimeSignatureDisplay::kCommon: return "common";
    case TimeSignatureDisplay::kCut: return "cut";
    case TimeSignatureDisplay::kNumeric: break;
  }
  return "numeric";
}

std::string_view toString(TimeSignatureStatus s) noexcept {
  switch (s) {
    case TimeSignatureStatus::kRecognized: return "recognized";
    case TimeSignatureStatus::kAmbiguous: return "ambiguous";
    case TimeSignatureStatus::kUnknown: break;
  }
  return "unknown";
}

std::string_view toString(TimeSignatureRole r) noexcept {
  switch (r) {
    case TimeSignatureRole::kChange: return "change";
    case TimeSignatureRole::kRepeated: return "repeated";
    case TimeSignatureRole::kCourtesy: return "courtesy";
    case TimeSignatureRole::kInitial: break;
  }
  return "initial";
}

Status TimeSignatureConfig::validate() const {
  auto bad = [](const std::string& m) { return makeError(ErrorCode::kInvalidArgument, "time_signature: " + m); };
  if (!(min_digit_height > 0 && max_digit_height > min_digit_height)) return bad("need 0 < min_digit_height < max_digit_height");
  if (!(edge_tolerance > 0 && edge_tolerance < 2)) return bad("edge_tolerance must be in (0, 2)");
  if (!(cluster_gap >= 0 && cluster_gap < 2)) return bad("cluster_gap must be in [0, 2)");
  if (!(min_ambiguous_digit_score >= 0 && min_digit_score >= min_ambiguous_digit_score && min_digit_score <= 1)) {
    return bad("need 0 <= min_ambiguous_digit_score <= min_digit_score <= 1");
  }
  if (!(min_digit_margin >= 0)) return bad("min_digit_margin must be >= 0");
  if (!(min_shape_score > 0 && min_shape_score <= 1)) return bad("min_shape_score must be in (0, 1]");
  if (initial && (initial->numerator < 1 || !validDenominator(initial->denominator))) return bad("invalid initial meter");
  return okStatus();
}

const TimeSignature* TimeSignatureResult::find(std::string_view id) const {
  for (const auto& t : signatures) {
    if (t.id == id) return &t;
  }
  return nullptr;
}

std::optional<Meter> TimeSignatureResult::meterAt(int staff_index, double x) const {
  std::optional<Meter> m;
  for (const auto& s : segments) {
    if (s.staff_index == staff_index && s.x_from <= x) m = s.meter;
  }
  return m;
}

std::vector<std::pair<int, double>> classifyDigit(const cv::Mat& glyph) {
  const cv::Mat c = tight(glyph);
  std::vector<std::pair<int, double>> out;
  if (c.empty()) return out;
  const cv::Mat v = normalise(c);
  const int holes = countHoles(c);
  std::array<double, 10> best;
  best.fill(-1.0);
  for (const auto& p : prototypes()) {
    double s = v.dot(p.vec);
    if (p.holes != holes) s -= 0.15;
    best[static_cast<std::size_t>(p.digit)] = std::max(best[static_cast<std::size_t>(p.digit)], s);
  }
  // A "1" is one vertical stroke: whatever its font (flag at the top, foot
  // at the bottom), nothing stands left of the stroke in the middle rows.
  // An engraved "4" (thick stem, thin diagonal and bar) otherwise
  // correlates best with "1".
  {
    cv::Mat colSum;
    cv::reduce(c > 0, colSum, 0, cv::REDUCE_SUM, CV_32S);
    double maxCol = 0;
    cv::Point at;
    cv::minMaxLoc(colSum, nullptr, &maxCol, nullptr, &at);
    int left = at.x;
    while (left > 0 && colSum.at<int>(0, left - 1) >= 0.5 * maxCol) --left;
    const cv::Mat middle = c.rowRange(c.rows * 3 / 10, std::max(c.rows * 3 / 10 + 1, c.rows * 3 / 4)) > 0;
    const int all = cv::countNonZero(middle);
    const int outside = left > 0 ? cv::countNonZero(middle.colRange(0, left)) : 0;
    if (all > 0 && outside > 0.25 * all) best[1] -= 0.25;
  }
  for (int d = 0; d <= 9; ++d) out.emplace_back(d, best[static_cast<std::size_t>(d)]);
  std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
  return out;
}

Result<TimeSignatureResult> recognizeTimeSignatures(const RecognitionInput& input, const SymbolGraph& graph,
                                                    const TimeSignatureConfig& cfg) {
  if (auto st = cfg.validate(); !st) return st.error();
  const auto t0 = std::chrono::steady_clock::now();
  TimeSignatureResult out;
  const auto& staves = input.staves.staves;
  const int n = static_cast<int>(staves.size());
  if (n == 0 || input.staff_removed.empty()) {
    out.warnings.push_back("no staves: time signatures not searched");
    return out;
  }
  const cv::Mat healed =
      input.staff_mask.empty() ? input.staff_removed : healStaffGaps(input.staff_removed, input.staff_mask);
  const cv::Rect page(0, 0, healed.cols, healed.rows);

  // Symbols per staff.
  std::vector<std::vector<const MusicalSymbol*>> onStaff(static_cast<std::size_t>(n));
  std::vector<std::vector<const MusicalSymbol*>> barlines(static_cast<std::size_t>(n));
  for (const auto& s : graph.symbols()) {
    if (s.type == SymbolType::kBarline) {
      const int f = static_cast<int>(std::lround(s.attribute("first_staff", s.staff_index)));
      const int l = static_cast<int>(std::lround(s.attribute("last_staff", f)));
      for (int i = std::max(0, f); i <= std::min(n - 1, l); ++i) barlines[static_cast<std::size_t>(i)].push_back(&s);
    } else if (s.staff_index >= 0 && s.staff_index < n) {
      onStaff[static_cast<std::size_t>(s.staff_index)].push_back(&s);
    }
  }

  struct Found {
    TimeSignature sig;
    bool at_end = false;
  };
  std::vector<std::vector<Found>> found(static_cast<std::size_t>(n));

  for (int si = 0; si < n; ++si) {
    const Staff& st = staves[static_cast<std::size_t>(si)];
    const double d = std::max(4.0, st.geometry.interline);
    const double lineT = std::max(1.0, st.geometry.line_thickness);
    cv::Rect band(st.bounds.x, static_cast<int>(st.bounds.y - 1.5 * d), st.bounds.width,
                  static_cast<int>(st.bounds.height + 3.0 * d));
    band &= page;
    if (band.area() <= 0) continue;
    auto reject = [&](const cv::Rect& box, const std::string& why) {
      if (cfg.keep_rejected) out.rejected.push_back({si, box, why});
    };

    // Components of the band, clustered horizontally.
    cv::Mat labels, stats, centroids;
    const int count = cv::connectedComponentsWithStats(healed(band) > 0, labels, stats, centroids, 8, CV_32S);
    std::vector<int> comps;
    for (int l = 1; l < count; ++l) {
      const int w = stats.at<int>(l, cv::CC_STAT_WIDTH), h = stats.at<int>(l, cv::CC_STAT_HEIGHT);
      if (stats.at<int>(l, cv::CC_STAT_AREA) < std::max(3.0, 0.03 * d * d) || h > 6.0 * d || w > 6.0 * d) continue;
      const cv::Rect r(stats.at<int>(l, cv::CC_STAT_LEFT) + band.x, stats.at<int>(l, cv::CC_STAT_TOP) + band.y, w, h);
      bool isBarline = false;
      for (const auto* b : barlines[static_cast<std::size_t>(si)]) isBarline = isBarline || (r & b->bounds).area() > 0.5 * r.area();
      if (!isBarline) comps.push_back(l);
    }
    std::sort(comps.begin(), comps.end(),
              [&](int a, int b) { return stats.at<int>(a, cv::CC_STAT_LEFT) < stats.at<int>(b, cv::CC_STAT_LEFT); });
    std::vector<std::vector<int>> groups;
    int groupRight = -1;
    for (int l : comps) {
      const int x = stats.at<int>(l, cv::CC_STAT_LEFT);
      const int r = x + stats.at<int>(l, cv::CC_STAT_WIDTH);
      if (groups.empty() || x - groupRight > cfg.cluster_gap * d) groups.emplace_back();
      groups.back().push_back(l);
      groupRight = groups.back().size() == 1 ? r : std::max(groupRight, r);
    }

    // Digits of one number can stand further apart than cluster_gap: merge
    // neighbouring groups when one fills a staff half like a digit, unless
    // a key signature accidental or a clef is there.
    auto groupBox = [&](const std::vector<int>& g) {
      cv::Rect box;
      for (int l : g) {
        const cv::Rect r(stats.at<int>(l, cv::CC_STAT_LEFT) + band.x, stats.at<int>(l, cv::CC_STAT_TOP) + band.y,
                         stats.at<int>(l, cv::CC_STAT_WIDTH), stats.at<int>(l, cv::CC_STAT_HEIGHT));
        box = box.area() ? (box | r) : r;
      }
      return box;
    };
    auto halfDigit = [&](const cv::Rect& r) {
      const double cx = r.x + r.width / 2.0;
      const double h = r.height / d, tol = cfg.edge_tolerance * d;
      if (h < cfg.min_digit_height || h > cfg.max_digit_height) return false;
      for (int half = 0; half < 2; ++half) {
        const double a0 = st.yForStep(half * 4, cx), a1 = st.yForStep(half * 4 + 4, cx);
        if (std::abs(r.y - a0) <= tol && std::abs(r.br().y - 1 - a1) <= tol) return true;
      }
      return false;
    };
    auto spansStaff = [&](const cv::Rect& r) {
      const double cx = r.x + r.width / 2.0, tol = cfg.edge_tolerance * d;
      return std::abs(r.y - st.yForStep(0, cx)) <= tol && std::abs(r.br().y - 1 - st.yForStep(8, cx)) <= tol;
    };
    auto cPiece = [&](const cv::Rect& r) {
      const double cx = r.x + r.width / 2.0;
      return r.width <= 1.0 * d && r.height >= 1.3 * d && r.height <= 2.9 * d &&
             std::abs(r.y + r.height / 2.0 - st.yForStep(4, cx)) <= 0.6 * d;
    };
    auto excluded = [&](const cv::Rect& r) {
      for (const auto* s : onStaff[static_cast<std::size_t>(si)]) {
        const bool keyAcc = s->type == SymbolType::kAccidental && std::lround(s->attribute("context", 0)) == 1;
        if ((keyAcc || s->type == SymbolType::kClef) &&
            r.contains(cv::Point(static_cast<int>(s->center.x), static_cast<int>(s->center.y)))) {
          return true;
        }
      }
      return false;
    };
    for (std::size_t k = 0; k + 1 < groups.size();) {
      const cv::Rect a = groupBox(groups[k]), b = groupBox(groups[k + 1]);
      const bool aShape = halfDigit(a) || spansStaff(a), bShape = halfDigit(b) || spansStaff(b);
      const double gap = b.x - a.br().x;
      const bool digitNear = gap <= 0.8 * d;
      // Pieces of a common/cut-time C that staff line removal separated
      // (bowl and terminals): narrow, centred on the middle line.
      const bool cPieces = cPiece(a) && cPiece(b) && gap <= 0.6 * d && (a | b).width <= 1.8 * d;
      if (((digitNear && aShape && bShape) || cPieces) && !excluded(a) && !excluded(b) &&
          (a | b).width <= 4.0 * d) {
        groups[k].insert(groups[k].end(), groups[k + 1].begin(), groups[k + 1].end());
        groups.erase(groups.begin() + static_cast<std::ptrdiff_t>(k + 1));
      } else {
        ++k;
      }
    }

    // `groups` may grow inside the loop (see the retry below): index it.
    for (std::size_t gi = 0; gi < groups.size(); ++gi) {
      const std::vector<int> g = groups[gi];
      // A neighbouring note can overlap the signature horizontally (its
      // ledger line, stem or beam), so the cluster leaves the staff, grows
      // too wide, or no digit row fits. Digits stay within the staff: retry
      // once without the components that leave it.
      auto retryInsideStaff = [&](const std::vector<int>& members) {
        const double t = cfg.edge_tolerance * d;
        std::vector<int> inside;
        for (int l : members) {
          const double lx = stats.at<int>(l, cv::CC_STAT_LEFT) + band.x + stats.at<int>(l, cv::CC_STAT_WIDTH) / 2.0;
          const double y0 = stats.at<int>(l, cv::CC_STAT_TOP) + band.y;
          const double y1 = y0 + stats.at<int>(l, cv::CC_STAT_HEIGHT) - 1;
          if (y0 >= st.yForStep(0, lx) - t && y1 <= st.yForStep(8, lx) + t) inside.push_back(l);
        }
        if (inside.empty() || inside.size() == members.size()) return;
        std::sort(inside.begin(), inside.end(), [&](int a, int b) {
          return stats.at<int>(a, cv::CC_STAT_LEFT) < stats.at<int>(b, cv::CC_STAT_LEFT);
        });
        // Without the bridging components the rest may fall apart: split
        // it again at gaps wider than cluster_gap.
        std::vector<int> part;
        int right = -1;
        for (int l : inside) {
          const int x = stats.at<int>(l, cv::CC_STAT_LEFT);
          if (!part.empty() && x - right > cfg.cluster_gap * d) {
            groups.push_back(part);
            part.clear();
          }
          right = part.empty() ? x + stats.at<int>(l, cv::CC_STAT_WIDTH)
                               : std::max(right, x + stats.at<int>(l, cv::CC_STAT_WIDTH));
          part.push_back(l);
        }
        groups.push_back(std::move(part));
      };
      cv::Rect box;
      for (int l : g) {
        const cv::Rect r(stats.at<int>(l, cv::CC_STAT_LEFT), stats.at<int>(l, cv::CC_STAT_TOP),
                         stats.at<int>(l, cv::CC_STAT_WIDTH), stats.at<int>(l, cv::CC_STAT_HEIGHT));
        box = box.area() ? (box | r) : r;
      }
      if (box.width > 5.0 * d || box.width < 0.3 * d || box.height < 1.2 * d) {
        if (box.width > 5.0 * d) retryInsideStaff(g);
        continue;
      }
      Cluster c;
      c.mask = cv::Mat::zeros(box.size(), CV_8U);
      for (int l : g) c.mask.setTo(255, labels(box) == l);
      c.box = box + band.tl();
      const double cx = c.box.x + c.box.width / 2.0;
      const double yTop = st.yForStep(0, cx), yMid = st.yForStep(4, cx), yBot = st.yForStep(8, cx);
      const double tol = cfg.edge_tolerance * d;
      const double top = c.box.y, bottom = c.box.br().y - 1;

      TimeSignature sig;
      sig.staff_index = si;
      sig.system_index = st.system_index;
      sig.bounds = c.box;
      bool candidate = false;

      // --- cut time: a C crossed by a vertical stroke ------------------------
      if (std::abs((top + bottom) / 2.0 - yMid) <= 0.8 * d && c.box.height >= 2.6 * d &&
               c.box.height <= 5.5 * d && c.box.width >= 0.9 * d) {
        cv::Mat colSum;
        cv::reduce(c.mask > 0, colSum, 0, cv::REDUCE_SUM, CV_32S);
        double maxCol = 0;
        cv::minMaxLoc(colSum, nullptr, &maxCol);
        maxCol /= 255.0;
        if (maxCol >= 0.8 * c.box.height) {
          cv::Mat rest = c.mask.clone();
          int strokeL = c.box.width, strokeR = -1, strokeRuns = 0, lastTall = -2;
          for (int x = 0; x < c.mask.cols; ++x) {
            const double h = colSum.at<int>(0, x) / 255.0;
            if (h >= 0.7 * c.box.height) {
              strokeL = std::min(strokeL, x);
              strokeR = std::max(strokeR, x);
            }
            // Runs of the tallest columns: the stroke of a cut C stands out
            // above the C's own wall; the two verticals of a sharp or a
            // natural are about equally tall.
            if (h >= 0.85 * maxCol) {
              if (x > lastTall + 1) ++strokeRuns;
              lastTall = x;
            }
          }
          // Remove the stroke and what sticks out above/below the C.
          const int widen = std::max(1, static_cast<int>(0.06 * d));
          rest.colRange(std::max(0, strokeL - widen), std::min(rest.cols, strokeR + widen + 1)).setTo(0);
          const cv::Mat bowl = tight(rest);
          const double s = bowl.empty() ? 0.0 : cShapeScore(bowl);
          const double strokeRel = (strokeL + strokeR) / 2.0 / c.box.width;
          // One stroke: a sharp or a natural has two separate verticals.
          if (strokeRuns == 1 && !bowl.empty() && bowl.rows >= 1.3 * d && bowl.rows <= 2.9 * d && strokeRel > 0.2 && strokeRel < 0.8 &&
              c.box.height >= bowl.rows + 0.6 * d) {
            // The stroke hides the bowl's middle: judge the C without the
            // "hollow" and "open" terms being spoiled (they are not).
            if (s >= cfg.min_shape_score - 0.1) {
              candidate = true;
              sig.display = TimeSignatureDisplay::kCut;
              sig.score = s;
              sig.meter = Meter{2, 2};
              sig.status = s >= cfg.min_shape_score + 0.05 ? TimeSignatureStatus::kRecognized
                                                           : TimeSignatureStatus::kAmbiguous;
            }
          }
        }
      }
      // --- numeric: two digit rows filling the staff halves -----------------
      // A numerator and a denominator are separate glyphs. One narrow
      // component reaching well into both staff halves is a single symbol
      // (barline, stem, quarter rest) and must not be read as "1 over 1".
      // Only a candidate that is nothing but such a stroke is rejected: fused
      // digits ("1" of 12 touching "1" of 16) come with other digits.
      bool strokeAcross = false;
      for (int l : g) {
        const double y0 = stats.at<int>(l, cv::CC_STAT_TOP) + band.y;
        const double y1 = y0 + stats.at<int>(l, cv::CC_STAT_HEIGHT) - 1;
        if (c.box.width <= 1.1 * d && y0 <= yMid - 1.2 * d && y1 >= yMid + 1.2 * d) {
          strokeAcross = true;
        }
      }
      if (!candidate && strokeAcross && std::abs(top - yTop) <= tol && std::abs(bottom - yBot) <= tol) {
        reject(c.box, "one narrow symbol spans both staff halves (not two digits)");
        continue;
      }
      if (!candidate && std::abs(top - yTop) <= tol && std::abs(bottom - yBot) <= tol) {
        const int split = std::clamp(static_cast<int>(std::lround(yMid)) - c.box.y, 1, c.box.height - 1);
        bool ok = true;
        std::vector<std::vector<TimeDigit>> rows(2);
        for (int half = 0; half < 2 && ok; ++half) {
          const cv::Rect hr = half == 0 ? cv::Rect(0, 0, c.box.width, split + static_cast<int>(lineT / 2))
                                        : cv::Rect(0, split - static_cast<int>(lineT / 2), c.box.width,
                                                   c.box.height - split + static_cast<int>(lineT / 2));
          const cv::Mat piece = c.mask(hr & cv::Rect(0, 0, c.box.width, c.box.height));
          std::vector<cv::Point> pts;
          cv::findNonZero(piece, pts);
          if (pts.empty()) {
            ok = false;
            break;
          }
          const cv::Rect pb = cv::boundingRect(pts);
          const double h = pb.height / d;
          const double pTop = c.box.y + hr.y + pb.y, pBot = pTop + pb.height - 1;
          const double wantTop = half == 0 ? yTop : yMid, wantBot = half == 0 ? yMid : yBot;
          if (h < cfg.min_digit_height || h > cfg.max_digit_height || std::abs(pTop - wantTop) > tol ||
              std::abs(pBot - wantBot) > tol || pb.width > 3.4 * d) {
            ok = false;
            break;
          }
          // Digits: runs of non-empty columns (tiny runs are noise).
          const cv::Mat glyphs = piece(pb);
          cv::Mat colSum;
          cv::reduce(glyphs > 0, colSum, 0, cv::REDUCE_SUM, CV_32S);
          const int total = cv::countNonZero(glyphs);
          for (int x = 0; x < glyphs.cols;) {
            if (colSum.at<int>(0, x) == 0) {
              ++x;
              continue;
            }
            int e = x;
            while (e < glyphs.cols && colSum.at<int>(0, e) > 0) ++e;
            // One digit from columns [x0, x1) of the row (nullopt: noise).
            auto makeDigit = [&](int x0, int x1) -> std::optional<TimeDigit> {
              const cv::Mat dg = glyphs.colRange(x0, x1);
              std::vector<cv::Point> dp;
              cv::findNonZero(dg, dp);
              if (dp.empty() || static_cast<double>(dp.size()) < 0.04 * total) return std::nullopt;
              const cv::Rect db = cv::boundingRect(dp);
              // Shorter than the row: a bit of a neighbour.
              if (db.height < 0.6 * pb.height) return std::nullopt;
              TimeDigit td;
              td.upper = half == 0;
              td.bounds = cv::Rect(c.box.x + hr.x + pb.x + x0 + db.x, c.box.y + hr.y + pb.y + db.y, db.width, db.height);
              auto scores = classifyDigit(dg(db));
              td.value = scores[0].first;
              td.score = scores[0].second;
              for (std::size_t k = 1; k < scores.size() && k < 3; ++k) td.alternatives.push_back(scores[k]);
              return td;
            };
            auto whole = makeDigit(x, e);
            // Touching digits ("12"): split at the thinnest column when the
            // two parts read better than the whole.
            if (e - x > 0.85 * pb.height) {
              const int w = e - x;
              int cut = -1, least = 1 << 30;
              for (int k = x + w * 3 / 10; k < x + w * 7 / 10; ++k) {
                if (colSum.at<int>(0, k) < least) {
                  least = colSum.at<int>(0, k);
                  cut = k;
                }
              }
              auto a = cut > x ? makeDigit(x, cut) : std::nullopt;
              auto b2 = cut > x ? makeDigit(cut, e) : std::nullopt;
              if (a && b2 && std::min(a->score, b2->score) > (whole ? whole->score : 0.0) - 0.02) {
                rows[static_cast<std::size_t>(half)].push_back(*a);
                rows[static_cast<std::size_t>(half)].push_back(*b2);
                whole.reset();
              }
            }
            if (whole) rows[static_cast<std::size_t>(half)].push_back(*whole);
            x = e;
          }
          if (rows[static_cast<std::size_t>(half)].empty() || rows[static_cast<std::size_t>(half)].size() > 2) ok = false;
        }
        if (ok) {
          candidate = true;
          sig.display = TimeSignatureDisplay::kNumeric;
          // Readings: each digit's best or second-best value.
          std::vector<TimeDigit*> all;
          for (auto& r : rows) {
            for (auto& td : r) all.push_back(&td);
          }
          struct Reading {
            Meter m;
            double score;
            bool valid;
          };
          std::vector<Reading> readings;
          const std::size_t combos = std::size_t{1} << all.size();
          for (std::size_t mask = 0; mask < combos; ++mask) {
            int num = 0, den = 0;
            double sum = 0, minScore = 1;
            bool leadingZero = false;
            for (std::size_t k = 0; k < all.size(); ++k) {
              const TimeDigit& td = *all[k];
              const bool alt = (mask >> k) & 1;
              if (alt && td.alternatives.empty()) {
                minScore = -1;
                break;
              }
              const int v = alt ? td.alternatives[0].first : *td.value;
              const double s = alt ? td.alternatives[0].second : td.score;
              sum += s;
              minScore = std::min(minScore, s);
              int& tgt = td.upper ? num : den;
              leadingZero = leadingZero || (tgt == 0 && v == 0);
              tgt = tgt * 10 + v;
            }
            if (minScore < 0) continue;
            const bool valid = !leadingZero && num >= 1 && num <= 32 && validDenominator(den);
            readings.push_back({{num, den}, std::min(sum / static_cast<double>(all.size()), minScore + 0.1), valid});
          }
          std::sort(readings.begin(), readings.end(), [](const Reading& a, const Reading& b) {
            return (a.valid ? a.score : a.score - 0.3) > (b.valid ? b.score : b.score - 0.3);
          });
          double minDigit = 1, minMargin = 1;
          for (const auto* td : all) {
            minDigit = std::min(minDigit, td->score);
            if (!td->alternatives.empty()) minMargin = std::min(minMargin, td->score - td->alternatives[0].second);
          }
          const Reading& best = readings.front();
          sig.score = best.score;
          for (std::size_t k = 1; k < readings.size() && sig.alternatives.size() < 3; ++k) {
            if (readings[k].valid && readings[k].score >= best.score - 0.15) {
              sig.alternatives.emplace_back(readings[k].m, readings[k].score);
            }
          }
          const bool usedAlternative = !(best.m.numerator == 0) && [&] {
            int num = 0, den = 0;
            for (const auto* td : all) (td->upper ? num : den) = (td->upper ? num : den) * 10 + *td->value;
            return Meter{num, den} != best.m;
          }();
          if (best.valid && minDigit >= cfg.min_digit_score && minMargin >= cfg.min_digit_margin && !usedAlternative) {
            sig.status = TimeSignatureStatus::kRecognized;
            sig.meter = best.m;
          } else if (best.valid && best.score >= cfg.min_ambiguous_digit_score) {
            sig.status = TimeSignatureStatus::kAmbiguous;
            sig.meter = best.m;
            if (usedAlternative) sig.warnings.push_back("a digit was read by its second choice to give a valid meter");
            if (minMargin < cfg.min_digit_margin) sig.warnings.push_back("a digit is close to another digit");
          } else if (minDigit >= 0.35 && std::abs(rows[0].front().bounds.x - rows[1].front().bounds.x) <= 0.8 * d) {
            sig.status = TimeSignatureStatus::kUnknown;
            sig.warnings.push_back(best.valid ? "digits not recognised" : "digits do not form a valid meter");
            if (best.score >= 0.3) sig.alternatives.insert(sig.alternatives.begin(), {best.m, best.score});
          } else {
            reject(c.box, "digit-shaped rows, but no digits recognised");
            candidate = false;
          }
          for (auto& r : rows) {
            for (auto& td : r) sig.digits.push_back(td);
          }
        }
      }
      // --- common time: a C centred on the middle line ----------------------
      if (!candidate && std::abs((top + bottom) / 2.0 - yMid) <= 0.6 * d && c.box.height >= 1.3 * d &&
          c.box.width >= 1.0 * d &&
               c.box.height <= 2.9 * d) {
        const double s = cShapeScore(tight(c.mask));
        if (s >= cfg.min_shape_score) {
          candidate = true;
          sig.display = TimeSignatureDisplay::kCommon;
          sig.score = s;
          sig.meter = Meter{4, 4};
          sig.status = s >= cfg.min_shape_score + 0.15 ? TimeSignatureStatus::kRecognized : TimeSignatureStatus::kAmbiguous;
        }
      }
      if (!candidate) {
        retryInsideStaff(g);
        continue;
      }

      // --- position and conflicts -----------------------------------------
      cv::Rect grown = c.box;
      grown.x -= static_cast<int>(0.2 * d);
      grown.width += static_cast<int>(0.4 * d);
      double anchor = st.bounds.x;
      for (const auto* b : barlines[static_cast<std::size_t>(si)]) {
        if (b->bounds.br().x <= c.box.x + 0.2 * d) anchor = std::max<double>(anchor, b->bounds.br().x);
      }
      bool blocked = false, verified = false, notesAfter = false, headInside = false, stemInside = false;
      const char* explained = nullptr;  // another recognised symbol inside it
      std::vector<SymbolId> conflicts;
      for (const auto* s : onStaff[static_cast<std::size_t>(si)]) {
        const bool inside = grown.contains(cv::Point(static_cast<int>(s->center.x), static_cast<int>(s->center.y)));
        if (inside) {
          if (s->verified || s->user_edited) verified = true;
          else conflicts.push_back(s->id);
          headInside = headInside || s->type == SymbolType::kNotehead;
          stemInside = stemInside || s->type == SymbolType::kStem;
          if (s->type == SymbolType::kAccidental) explained = "accidental";
          if (s->type == SymbolType::kClef) explained = "clef";
          if (s->type == SymbolType::kNotehead) explained = "notehead";
          if (s->type == SymbolType::kRest) explained = "rest";
          continue;
        }
        const bool note = s->type == SymbolType::kNotehead || s->type == SymbolType::kRest;
        if (note && s->center.x > anchor && s->center.x < c.box.x) blocked = true;
        if (note && s->center.x > c.box.br().x) notesAfter = true;
      }
      if (verified) {
        reject(c.box, "overlaps a verified symbol");
        continue;
      }
      if (blocked) {
        reject(c.box, "not at a measure start (notes between the barline and it)");
        continue;
      }
      // A stem reads as "1" and a notehead fills a staff half: a recognised
      // notehead together with a stem inside the candidate is a note.
      if (headInside && stemInside && sig.display == TimeSignatureDisplay::kNumeric) {
        reject(c.box, "a recognised note (notehead and stem) lies inside it");
        continue;
      }
      // Digits that were not read clearly, over a symbol the earlier stages
      // did recognise (a sharp, a clef, a repeat sign with its dots), are
      // that symbol. Clearly read digits keep the overlap as a warning.
      if (explained && sig.display == TimeSignatureDisplay::kNumeric && sig.status != TimeSignatureStatus::kRecognized) {
        reject(c.box, std::string("uncertain digits over a recognised ") + explained);
        continue;
      }
      sig.conflicts = std::move(conflicts);
      if (!sig.conflicts.empty()) {
        sig.warnings.push_back(std::to_string(sig.conflicts.size()) + " recognised symbol(s) overlap it");
      }
      found[static_cast<std::size_t>(si)].push_back({std::move(sig), !notesAfter && anchor > st.bounds.x});
    }
  }

  // --- roles, staff slot by staff slot, in reading order -------------------
  std::map<int, std::vector<int>> systems;
  for (int i = 0; i < n; ++i) systems[staves[static_cast<std::size_t>(i)].system_index].push_back(i);
  for (auto& [sys, list] : systems) {
    std::sort(list.begin(), list.end(), [&](int a, int b) {
      return staves[static_cast<std::size_t>(a)].bounds.y < staves[static_cast<std::size_t>(b)].bounds.y;
    });
  }
  // Time signatures stand on every staff of a system at the same place. An
  // uncertain (ambiguous or unknown) reading that no other staff of its
  // system supports is a misread of other symbols (rests, notes).
  for (const auto& [sys, list] : systems) {
    if (list.size() < 2 || !cfg.require_system_support) continue;
    for (int si : list) {
      auto& mine = found[static_cast<std::size_t>(si)];
      const double d = staves[static_cast<std::size_t>(si)].geometry.interline;
      for (std::size_t k = 0; k < mine.size();) {
        const auto& t = mine[k].sig;
        bool supported = t.status == TimeSignatureStatus::kRecognized;
        for (int other : list) {
          if (supported) break;
          if (other == si) continue;
          for (const auto& u : found[static_cast<std::size_t>(other)]) {
            if (std::abs(u.sig.bounds.x - t.bounds.x) <= 2.5 * d) supported = true;
          }
        }
        if (supported) {
          ++k;
          continue;
        }
        if (cfg.keep_rejected) {
          out.rejected.push_back({si, t.bounds, "uncertain reading, and no other staff of the system has a signature here"});
        }
        mine.erase(mine.begin() + static_cast<std::ptrdiff_t>(k));
      }
    }
  }
  // Two signatures do not stand side by side: an uncertain reading right
  // after a recognised one on the same staff (no barline between) is the
  // first note or rest of the measure.
  for (int si = 0; si < n; ++si) {
    auto& mine = found[static_cast<std::size_t>(si)];
    std::sort(mine.begin(), mine.end(), [](const Found& a, const Found& b) { return a.sig.bounds.x < b.sig.bounds.x; });
    const double d = staves[static_cast<std::size_t>(si)].geometry.interline;
    for (std::size_t k = 1; k < mine.size();) {
      const auto& prev = mine[k - 1].sig;
      const auto& t = mine[k].sig;
      bool barlineBetween = false;
      for (const auto* b : barlines[static_cast<std::size_t>(si)]) {
        barlineBetween = barlineBetween || (b->center.x > prev.bounds.br().x && b->center.x < t.bounds.x);
      }
      if (prev.status == TimeSignatureStatus::kRecognized && t.status != TimeSignatureStatus::kRecognized &&
          !barlineBetween && t.bounds.x - prev.bounds.br().x <= 3.0 * d) {
        if (cfg.keep_rejected) out.rejected.push_back({si, t.bounds, "uncertain reading right after another signature"});
        mine.erase(mine.begin() + static_cast<std::ptrdiff_t>(k));
      } else {
        ++k;
      }
    }
  }
  std::map<int, std::optional<Meter>> current, courtesy;
  std::map<int, bool> known;
  std::vector<TimeSignature> all;
  for (const auto& [sys, list] : systems) {
    for (std::size_t slot = 0; slot < list.size(); ++slot) {
      const int si = list[slot];
      const int key = static_cast<int>(slot);
      const Staff& st = staves[static_cast<std::size_t>(si)];
      if (!known[key] && cfg.initial) {
        current[key] = cfg.initial;
        known[key] = true;
      }
      auto& fs = found[static_cast<std::size_t>(si)];
      std::sort(fs.begin(), fs.end(), [](const Found& a, const Found& b) { return a.sig.bounds.x < b.sig.bounds.x; });
      // A courtesy at the previous system end takes effect here.
      if (auto it = courtesy.find(key); it != courtesy.end()) {
        const bool restated = !fs.empty() && fs.front().sig.meter == it->second;
        if (!restated && it->second) {
          current[key] = it->second;
          out.warnings.push_back("staff " + std::to_string(si) +
                                 ": meter announced at the previous system end is not written at its start");
        }
        courtesy.erase(it);
      }
      if (known[key]) out.segments.push_back({si, static_cast<double>(st.bounds.x), current[key], ""});
      for (auto& f : fs) {
        TimeSignature& t = f.sig;
        if (!known[key]) {
          t.role = TimeSignatureRole::kInitial;
        } else if (t.meter && t.meter == current[key]) {
          t.role = TimeSignatureRole::kRepeated;
        } else if (f.at_end) {
          t.role = TimeSignatureRole::kCourtesy;
        } else {
          t.role = TimeSignatureRole::kChange;
        }
        if (t.role == TimeSignatureRole::kCourtesy) {
          courtesy[key] = t.meter;
        } else if (t.role != TimeSignatureRole::kRepeated) {
          current[key] = t.meter;  // an unknown meter is unknown from here
          known[key] = true;
          out.segments.push_back({si, static_cast<double>(t.bounds.x), t.meter, std::to_string(all.size())});
        }
        all.push_back(t);
      }
    }
  }

  // Ids in reading order (staff, x).
  std::vector<std::size_t> idx(all.size());
  std::iota(idx.begin(), idx.end(), std::size_t{0});
  std::stable_sort(idx.begin(), idx.end(), [&](std::size_t a, std::size_t b) {
    if (all[a].staff_index != all[b].staff_index) return all[a].staff_index < all[b].staff_index;
    return all[a].bounds.x < all[b].bounds.x;
  });
  std::vector<std::string> newId(all.size());
  for (std::size_t k = 0; k < idx.size(); ++k) {
    newId[idx[k]] = "T" + std::to_string(k + 1);
    all[idx[k]].id = newId[idx[k]];
  }
  for (auto& s : out.segments) {
    if (!s.signature_id.empty()) s.signature_id = newId[static_cast<std::size_t>(std::stoul(s.signature_id))];
  }
  std::stable_sort(out.segments.begin(), out.segments.end(), [](const TimeSegment& a, const TimeSegment& b) {
    return a.staff_index != b.staff_index ? a.staff_index < b.staff_index : a.x_from < b.x_from;
  });
  for (std::size_t k : idx) out.signatures.push_back(all[k]);

  // Staves of a system (e.g. a piano grand staff) carry the same signature.
  for (auto& t : out.signatures) {
    const auto& list = systems[t.system_index];
    if (list.size() < 2) continue;
    const double d = staves[static_cast<std::size_t>(t.staff_index)].geometry.interline;
    bool agree = true;
    for (int other : list) {
      if (other == t.staff_index) continue;
      const TimeSignature* match = nullptr;
      for (const auto& u : out.signatures) {
        if (u.staff_index == other && std::abs(u.bounds.x - t.bounds.x) <= 2.5 * d) match = &u;
      }
      if (!match) {
        t.warnings.push_back("no time signature at this position on staff " + std::to_string(other));
        agree = false;
      } else if (match->meter != t.meter || match->display != t.display) {
        t.warnings.push_back("differs from the signature on staff " + std::to_string(other));
        agree = false;
      }
    }
    // The same reading on every staff of the system confirms an ambiguous
    // one (each staff was read independently).
    if (agree && t.status == TimeSignatureStatus::kAmbiguous && t.meter) {
      t.status = TimeSignatureStatus::kRecognized;
      t.warnings.push_back("confirmed by the other staves of the system");
    }
  }
  out.elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  NAVASYNC_LOG(kDebug, "time", out.signatures.size() << " time signatures, " << out.rejected.size() << " rejected");
  return out;
}

void associateTimeSignatures(TimeSignatureResult& result, const MeasureStructure& measures) {
  for (auto& t : result.signatures) {
    const double cx = t.bounds.x + t.bounds.width / 2.0;
    const Measure* best = nullptr;
    double bestDist = 1e18;
    for (const auto& m : measures.measures) {
      if (std::find(m.staves.begin(), m.staves.end(), t.staff_index) == m.staves.end()) continue;
      const double dist = cx < m.left.left ? m.left.left - cx : (cx > m.right.right ? cx - m.right.right : 0.0);
      if (dist < bestDist) {
        bestDist = dist;
        best = &m;
      }
    }
    if (best) {
      t.measure_id = best->id;
      t.measure_index = best->logical_index;
    }
  }
}

}  // namespace navasync
