#include "navasync/staff/staff_detection.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <optional>
#include <sstream>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "navasync/common/logging.hpp"

namespace navasync {

namespace {

constexpr int kLines = Staff::kLineCount;

Status requireBinary(const cv::Mat& m) {
  if (m.empty()) return makeError(ErrorCode::kInvalidArgument, "staff detection: empty image");
  if (m.type() != CV_8UC1) return makeError(ErrorCode::kInvalidArgument, "staff detection: expected CV_8UC1 binary");
  return okStatus();
}

double median(std::vector<double> v) {
  if (v.empty()) return 0.0;
  const auto mid = v.begin() + static_cast<std::ptrdiff_t>(v.size() / 2);
  std::nth_element(v.begin(), mid, v.end());
  return *mid;
}

/// A horizontal band of rows filled by line evidence inside one slice.
struct Candidate {
  double center = 0;
  int top = 0;
  int bottom = 0;
  [[nodiscard]] int thickness() const { return bottom - top + 1; }
};

/// Five equally spaced line candidates inside one slice.
struct Fragment {
  int slice = 0;
  int x0 = 0;
  int x1 = 0;  // exclusive
  std::array<double, kLines> c{};
  std::array<bool, kLines> seen{};
  double spacing = 0;
  double thickness = 0;  // mean thickness of the observed lines
  [[nodiscard]] double xMid() const { return (x0 + x1 - 1) / 2.0; }
};

struct Track {
  std::vector<Fragment> frags;
  [[nodiscard]] const Fragment& last() const { return frags.back(); }
  [[nodiscard]] const Fragment& first() const { return frags.front(); }
  [[nodiscard]] double spacing() const {
    std::vector<double> s;
    for (const auto& f : frags) s.push_back(f.spacing);
    return median(s);
  }
  [[nodiscard]] double thickness() const {
    std::vector<double> t;
    for (const auto& f : frags) t.push_back(f.thickness);
    return median(t);
  }
};

std::vector<Candidate> sliceCandidates(const cv::Mat& lines, int x0, int x1, double minFill, int maxThickness) {
  cv::Mat profile;
  cv::reduce(lines.colRange(x0, x1), profile, 1, cv::REDUCE_SUM, CV_32S);
  const double threshold = minFill * (x1 - x0) * 255.0;
  std::vector<Candidate> out;
  int y = 0;
  const int rows = lines.rows;
  while (y < rows) {
    if (profile.at<int>(y, 0) < threshold) { ++y; continue; }
    Candidate c;
    c.top = y;
    double wsum = 0, ysum = 0;
    while (y < rows && profile.at<int>(y, 0) >= threshold) {
      const double w = profile.at<int>(y, 0);
      wsum += w;
      ysum += w * y;
      ++y;
    }
    c.bottom = y - 1;
    c.center = ysum / wsum;
    if (c.thickness() <= maxThickness) out.push_back(c);
  }
  return out;
}

/// Find groups of five equally spaced candidates.
std::vector<Fragment> findFragments(const std::vector<Candidate>& cands, int slice, int x0, int x1, double sMin,
                                    double sMax, double tolRel, bool allowMissing,
                                    const std::vector<double>& interlines) {
  // Spacing must match one of the page's interline peaks (when known).
  auto plausibleSpacing = [&](double s) {
    if (s < sMin || s > sMax) return false;
    if (interlines.empty()) return true;
    for (double d : interlines) {
      if (std::abs(s - d) <= std::max(1.5, 0.2 * d)) return true;
    }
    return false;
  };
  std::vector<Fragment> frags;
  std::vector<bool> used(cands.size(), false);
  const std::size_t n = cands.size();

  auto tryMatch = [&](std::size_t i, bool missingOk) -> std::optional<std::pair<Fragment, std::vector<std::size_t>>> {
    for (std::size_t j = i + 1; j < n; ++j) {
      if (used[j]) continue;
      const double d = cands[j].center - cands[i].center;
      for (int kj = 1; kj <= (missingOk ? 2 : 1); ++kj) {
        const double s = d / kj;
        if (!plausibleSpacing(s)) continue;
        const double tol = std::max(1.5, tolRel * s);
        Fragment f;
        f.slice = slice;
        f.x0 = x0;
        f.x1 = x1;
        f.c[0] = cands[i].center;
        f.seen[0] = true;
        f.c[static_cast<std::size_t>(kj)] = cands[j].center;
        f.seen[static_cast<std::size_t>(kj)] = true;
        std::vector<std::size_t> members{i, j};
        int missing = kj - 1;  // kj == 2 means line 1 is missing
        bool ok = true;
        for (int k = kj + 1; k < kLines && ok; ++k) {
          const double expected = cands[i].center + k * s;
          std::size_t best = n;
          double bestDist = tol;
          for (std::size_t m = j + 1; m < n; ++m) {
            if (used[m]) continue;
            const double dist = std::abs(cands[m].center - expected);
            if (dist <= bestDist) { bestDist = dist; best = m; }
            if (cands[m].center > expected + tol) break;
          }
          if (best < n) {
            f.c[static_cast<std::size_t>(k)] = cands[best].center;
            f.seen[static_cast<std::size_t>(k)] = true;
            members.push_back(best);
          } else if (k < kLines - 1 && missingOk && missing == 0) {
            ++missing;  // interior line may be missing
          } else {
            ok = false;
          }
        }
        if (!ok) continue;
        // Refine the spacing from the outer lines and verify regularity.
        f.spacing = (f.c[kLines - 1] - f.c[0]) / (kLines - 1);
        const double rtol = std::max(1.5, tolRel * f.spacing);
        bool regular = true;
        for (int k = 0; k < kLines; ++k) {
          if (f.seen[static_cast<std::size_t>(k)] && std::abs(f.c[static_cast<std::size_t>(k)] - (f.c[0] + k * f.spacing)) > rtol) {
            regular = false;
          }
        }
        double thickSum = 0;
        for (std::size_t m : members) {
          if (cands[m].thickness() > 0.5 * f.spacing) regular = false;
          thickSum += cands[m].thickness();
        }
        if (!regular || !plausibleSpacing(f.spacing)) continue;
        f.thickness = thickSum / static_cast<double>(members.size());
        for (int k = 0; k < kLines; ++k) {
          if (!f.seen[static_cast<std::size_t>(k)]) f.c[static_cast<std::size_t>(k)] = f.c[0] + k * f.spacing;
        }
        return std::make_pair(f, members);
      }
      if (d > 2 * sMax) break;
    }
    return std::nullopt;
  };

  for (std::size_t i = 0; i < n; ++i) {
    if (used[i]) continue;
    auto match = tryMatch(i, false);
    if (!match && allowMissing) match = tryMatch(i, true);
    if (!match) continue;
    for (std::size_t m : match->second) used[m] = true;
    frags.push_back(match->first);
  }
  return frags;
}

/// Piecewise-linear prediction of line k's centre from the track fragments.
class LinePredictor {
 public:
  explicit LinePredictor(const Track& track) {
    for (const auto& f : track.frags) xs_.push_back(f.xMid());
    for (int k = 0; k < kLines; ++k) {
      for (const auto& f : track.frags) ys_[static_cast<std::size_t>(k)].push_back(f.c[static_cast<std::size_t>(k)]);
    }
  }
  [[nodiscard]] double operator()(int k, double x) const {
    const auto& ys = ys_[static_cast<std::size_t>(k)];
    if (x <= xs_.front()) return ys.front();
    if (x >= xs_.back()) return ys.back();
    const auto it = std::lower_bound(xs_.begin(), xs_.end(), x);
    const auto i = static_cast<std::size_t>(it - xs_.begin());
    const double t = (x - xs_[i - 1]) / (xs_[i] - xs_[i - 1]);
    return ys[i - 1] + t * (ys[i] - ys[i - 1]);
  }

 private:
  std::vector<double> xs_;
  std::array<std::vector<double>, kLines> ys_;
};

/// Vertical ink run in column x of `mask` closest to `yPred` within ±radius.
struct ColumnRun {
  bool found = false;
  double center = 0;
  int length = 0;
};

ColumnRun findRun(const cv::Mat& mask, int x, double yPred, double radius) {
  ColumnRun best;
  const int y0 = std::max(0, static_cast<int>(std::floor(yPred - radius)));
  const int y1 = std::min(mask.rows - 1, static_cast<int>(std::ceil(yPred + radius)));
  double bestDist = 1e300;
  int y = y0;
  while (y <= y1) {
    if (mask.at<unsigned char>(y, x) == 0) { ++y; continue; }
    int top = y;
    while (top > 0 && mask.at<unsigned char>(top - 1, x) != 0) --top;
    int bottom = y;
    while (bottom + 1 < mask.rows && mask.at<unsigned char>(bottom + 1, x) != 0) ++bottom;
    const double c = (top + bottom) / 2.0;
    if (std::abs(c - yPred) < bestDist) {
      bestDist = std::abs(c - yPred);
      best = {true, c, bottom - top + 1};
    }
    y = bottom + 1;
  }
  return best;
}

}  // namespace

// ---------------------------------------------------------------- statistics

Result<RunLengthStatistics> computeRunLengthStatistics(const cv::Mat& binary, int max_run) {
  if (auto st = requireBinary(binary); !st) return st.error();
  if (max_run <= 0) max_run = std::max(8, binary.rows / 4);
  RunLengthStatistics s;
  s.ink_run_histogram.assign(static_cast<std::size_t>(max_run + 1), 0);
  s.pair_run_histogram.assign(static_cast<std::size_t>(max_run + 1), 0);
  const int step = binary.cols > 2000 ? 2 : 1;
  for (int x = 0; x < binary.cols; x += step) {
    int y = 0;
    // Skip the leading paper run (not bounded by ink above).
    while (y < binary.rows && binary.at<unsigned char>(y, x) == 0) ++y;
    while (y < binary.rows) {
      const int inkStart = y;
      while (y < binary.rows && binary.at<unsigned char>(y, x) != 0) ++y;
      const int ink = y - inkStart;
      const int paperStart = y;
      while (y < binary.rows && binary.at<unsigned char>(y, x) == 0) ++y;
      const int paper = y - paperStart;
      if (ink <= max_run) ++s.ink_run_histogram[static_cast<std::size_t>(ink)];
      if (y < binary.rows && ink + paper <= max_run) ++s.pair_run_histogram[static_cast<std::size_t>(ink + paper)];
    }
  }
  const auto& ih = s.ink_run_histogram;
  s.line_thickness = static_cast<int>(std::max_element(ih.begin() + 1, ih.end()) - ih.begin());
  if (ih[static_cast<std::size_t>(s.line_thickness)] == 0) s.line_thickness = 0;

  // Interline peaks: smoothed pair histogram, ignoring distances that cannot
  // be an interline (shorter than 2 line thicknesses + 2).
  const auto& ph = s.pair_run_histogram;
  const int minD = std::max(4, 2 * s.line_thickness + 2);
  std::vector<double> smooth(ph.size(), 0.0);
  for (std::size_t i = 1; i + 1 < ph.size(); ++i) smooth[i] = (ph[i - 1] + 2.0 * ph[i] + ph[i + 1]) / 4.0;
  double peak = 0;
  for (std::size_t i = static_cast<std::size_t>(minD); i < smooth.size(); ++i) {
    if (smooth[i] > peak) { peak = smooth[i]; s.interline = static_cast<int>(i); }
  }
  if (peak > 0) {
    for (std::size_t i = static_cast<std::size_t>(minD); i + 1 < smooth.size(); ++i) {
      if (smooth[i] >= 0.25 * peak && smooth[i] >= smooth[i - 1] && smooth[i] > smooth[i + 1]) {
        const int d = static_cast<int>(i);
        if (s.interline_candidates.empty() || d > 1.25 * s.interline_candidates.back()) {
          s.interline_candidates.push_back(d);
        } else if (smooth[i] > smooth[static_cast<std::size_t>(s.interline_candidates.back())]) {
          s.interline_candidates.back() = d;
        }
      }
    }
  }
  return s;
}

// ---------------------------------------------------------------- config

Status StaffDetectionConfig::validate() const {
  auto bad = [](const std::string& m) { return Status(makeError(ErrorCode::kInvalidArgument, m)); };
  if (min_interline < 0 || max_interline < 0) return bad("interline bounds must be >= 0");
  if (max_interline > 0 && min_interline > max_interline) return bad("min_interline > max_interline");
  if (opening_length_factor <= 0 || slice_width_factor <= 0) return bad("length factors must be positive");
  if (min_row_fill <= 0 || min_row_fill > 1) return bad("min_row_fill must be in (0, 1]");
  if (max_thickness_factor < 1) return bad("max_thickness_factor must be >= 1");
  if (spacing_tolerance <= 0 || spacing_tolerance >= 0.5) return bad("spacing_tolerance must be in (0, 0.5)");
  if (max_gap_slices < 0) return bad("max_gap_slices must be >= 0");
  if (max_merge_gap_interlines < 0 || min_staff_length_interlines < 0) return bad("lengths must be >= 0");
  if (min_confidence < 0 || min_confidence > 1) return bad("min_confidence must be in [0, 1]");
  if (sample_step < 0) return bad("sample_step must be >= 0");
  return okStatus();
}

// ---------------------------------------------------------------- detector

StaffDetector::StaffDetector(StaffDetectionConfig config) : config_(std::move(config)) {}

Result<StaffDetectionResult> StaffDetector::detect(const cv::Mat& binary) const {
  if (auto st = requireBinary(binary); !st) return st.error();
  if (auto st = config_.validate(); !st) return st.error();
  const StaffDetectionConfig& cfg = config_;

  StaffDetectionResult result;
  result.image_size = binary.size();

  auto statsR = computeRunLengthStatistics(binary);
  if (!statsR) return statsR.error();
  const RunLengthStatistics& stats = *statsR;
  result.global_line_thickness = stats.line_thickness;
  result.global_interline = stats.interline;
  for (int d : stats.interline_candidates) result.interline_candidates.push_back(d);

  if (stats.line_thickness == 0 || stats.interline == 0) {
    result.warnings.push_back("page contains no ink; no staves detected");
    return result;
  }

  int dMin = stats.interline;
  for (int d : stats.interline_candidates) dMin = std::min(dMin, d);
  if (cfg.min_interline > 0) dMin = std::max(dMin, cfg.min_interline);
  const double sMin = cfg.min_interline > 0 ? cfg.min_interline : std::max(4.0, 2.0 * stats.line_thickness + 1);
  const double sMax = cfg.max_interline > 0 ? cfg.max_interline : std::max(8.0, binary.rows / 10.0);
  const int maxThickness = std::max(3, static_cast<int>(std::lround(cfg.max_thickness_factor * stats.line_thickness)) + 1);

  // Interline hints: explicit bounds override the run-length peaks.
  std::vector<double> interlineHints;
  if (cfg.min_interline == 0 && cfg.max_interline == 0) interlineHints = result.interline_candidates;

  // Line evidence: long horizontal strokes only.
  const int kernel = std::max(9, static_cast<int>(std::lround(cfg.opening_length_factor * dMin)));
  cv::Mat lines;
  cv::morphologyEx(binary, lines, cv::MORPH_OPEN, cv::getStructuringElement(cv::MORPH_RECT, {kernel, 1}));

  // Per-slice fragments.
  const int sliceWidth = std::clamp(static_cast<int>(std::lround(cfg.slice_width_factor * dMin)), 12,
                                    std::max(12, binary.cols / 4));
  const int sliceCount = (binary.cols + sliceWidth - 1) / sliceWidth;
  std::vector<std::vector<Fragment>> bySlice(static_cast<std::size_t>(sliceCount));
  for (int k = 0; k < sliceCount; ++k) {
    const int x0 = k * sliceWidth;
    const int x1 = std::min(binary.cols, x0 + sliceWidth);
    if (x1 - x0 < sliceWidth / 2) continue;
    const auto cands = sliceCandidates(lines, x0, x1, cfg.min_row_fill, maxThickness);
    bySlice[static_cast<std::size_t>(k)] =
        findFragments(cands, k, x0, x1, sMin, sMax, cfg.spacing_tolerance, cfg.allow_missing_interior_line,
                      interlineHints);
  }

  // Link fragments into tracks.
  std::vector<Track> tracks;
  for (int k = 0; k < sliceCount; ++k) {
    for (const Fragment& f : bySlice[static_cast<std::size_t>(k)]) {
      Track* best = nullptr;
      double bestDist = 1e300;
      for (Track& t : tracks) {
        const Fragment& l = t.last();
        if (l.slice >= k || k - l.slice - 1 > cfg.max_gap_slices) continue;
        const double dc = std::abs(l.c[0] - f.c[0]);
        const double ds = std::abs(t.spacing() - f.spacing);
        if (dc <= 0.5 * f.spacing && ds <= 0.25 * f.spacing && dc < bestDist) {
          bestDist = dc;
          best = &t;
        }
      }
      if (best != nullptr) best->frags.push_back(f); else tracks.push_back(Track{{f}});
    }
  }
  // Merge pieces of one staff separated by long interruptions.
  bool merged = true;
  while (merged) {
    merged = false;
    std::sort(tracks.begin(), tracks.end(), [](const Track& a, const Track& b) { return a.first().x0 < b.first().x0; });
    for (std::size_t a = 0; a < tracks.size() && !merged; ++a) {
      for (std::size_t b = 0; b < tracks.size() && !merged; ++b) {
        if (a == b) continue;
        const Fragment& la = tracks[a].last();
        const Fragment& fb = tracks[b].first();
        const double s = tracks[a].spacing();
        if (fb.x0 < la.x1) continue;
        if (fb.x0 - la.x1 > cfg.max_merge_gap_interlines * s) continue;
        if (std::abs(la.c[0] - fb.c[0]) > 0.5 * s || std::abs(s - tracks[b].spacing()) > 0.25 * s) continue;
        tracks[a].frags.insert(tracks[a].frags.end(), tracks[b].frags.begin(), tracks[b].frags.end());
        tracks.erase(tracks.begin() + static_cast<std::ptrdiff_t>(b));
        merged = true;
      }
    }
  }

  // Build staves.
  std::vector<Staff> staves;
  for (const Track& track : tracks) {
    const double s = track.spacing();
    const int span = track.last().x1 - track.first().x0;
    if (track.frags.size() < 2 || span < cfg.min_staff_length_interlines * s) continue;
    const LinePredictor predict(track);
    // Samples thicker than this are symbols merged with the line (beams, ...).
    const double trackThickness = track.thickness();
    const int maxRun = std::min(maxThickness, std::max(static_cast<int>(std::lround(trackThickness)) + 2,
                                                       static_cast<int>(std::lround(1.5 * trackThickness))));
    const double tolY = std::max(1.0, stats.line_thickness / 2.0 + 1.0);

    auto staffColumn = [&](int x) {
      int hits = 0;
      for (int k = 0; k < kLines; ++k) {
        const double yc = predict(k, x);
        const int y0 = std::max(0, static_cast<int>(std::floor(yc - tolY)));
        const int y1 = std::min(lines.rows - 1, static_cast<int>(std::ceil(yc + tolY)));
        for (int y = y0; y <= y1; ++y) {
          if (lines.at<unsigned char>(y, x) != 0) { ++hits; break; }
        }
      }
      return hits >= 3;
    };
    const int maxGapPx = std::max(3, static_cast<int>(std::lround(s)));
    auto extend = [&](int start, int dir) {
      int lastGood = start;
      for (int x = start; x >= 0 && x < binary.cols; x += dir) {
        if (staffColumn(x)) lastGood = x;
        else if (std::abs(x - lastGood) > maxGapPx) break;
      }
      return lastGood;
    };
    const int left = extend(static_cast<int>(track.first().xMid()), -1);
    const int right = extend(static_cast<int>(track.last().xMid()), +1);
    if (right - left < cfg.min_staff_length_interlines * s) continue;

    Staff staff;
    const int step = cfg.sample_step > 0 ? cfg.sample_step : std::max(2, static_cast<int>(std::lround(s / 2)));
    std::vector<int> xs;
    for (int x = left; x < right; x += step) xs.push_back(x);
    xs.push_back(right);
    const double radius = std::max(2.0, 0.3 * s);

    for (int k = 0; k < kLines; ++k) {
      StaffLine& line = staff.lines[static_cast<std::size_t>(k)];
      line.left = left;
      line.right = right;
      std::vector<double> thick;
      std::optional<std::pair<int, double>> prev;
      for (int x : xs) {
        double yPred = predict(k, x);
        if (prev) yPred = prev->second + (predict(k, x) - predict(k, prev->first));
        const ColumnRun run = findRun(lines, x, yPred, radius);
        const bool ok = run.found && run.length <= maxRun;
        line.points.emplace_back(x, ok ? run.center : yPred);
        line.observed.push_back(ok ? 1 : 0);
        if (ok) {
          thick.push_back(run.length);
          prev = std::make_pair(x, run.center);
        }
      }
      // Interpolate unobserved samples between observed neighbours.
      const std::size_t n = line.points.size();
      std::size_t i = 0;
      while (i < n) {
        if (line.observed[i]) { ++i; continue; }
        std::size_t j = i;
        while (j < n && !line.observed[j]) ++j;
        if (i > 0 && j < n) {
          const cv::Point2d a = line.points[i - 1], b = line.points[j];
          for (std::size_t m = i; m < j; ++m) {
            line.points[m].y = a.y + (b.y - a.y) * (line.points[m].x - a.x) / (b.x - a.x);
          }
        } else if (i > 0) {
          const double off = line.points[i - 1].y - predict(k, line.points[i - 1].x);
          for (std::size_t m = i; m < j; ++m) line.points[m].y = predict(k, line.points[m].x) + off;
        } else if (j < n) {
          const double off = line.points[j].y - predict(k, line.points[j].x);
          for (std::size_t m = i; m < j; ++m) line.points[m].y = predict(k, line.points[m].x) + off;
        }
        i = j;
      }
      line.thickness = thick.empty() ? stats.line_thickness : median(thick);
      line.coverage = static_cast<double>(thick.size()) / static_cast<double>(n);
    }

    // Geometry and confidence.
    StaffGeometry& g = staff.geometry;
    g.left = left;
    g.right = right;
    const double mid = (left + right) / 2.0;
    g.top = staff.lines[0].yAt(mid);
    g.bottom = staff.lines[kLines - 1].yAt(mid);
    std::vector<double> spacings;
    double covSum = 0, covMin = 1.0, thickSum = 0, thickMin = 1e300, thickMax = 0;
    for (int k = 0; k < kLines; ++k) {
      const auto& l = staff.lines[static_cast<std::size_t>(k)];
      covSum += l.coverage;
      covMin = std::min(covMin, l.coverage);
      thickSum += l.thickness;
      thickMin = std::min(thickMin, l.thickness);
      thickMax = std::max(thickMax, l.thickness);
    }
    for (std::size_t p = 0; p < xs.size(); ++p) {
      for (int k = 0; k + 1 < kLines; ++k) {
        spacings.push_back(staff.lines[static_cast<std::size_t>(k + 1)].points[p].y -
                           staff.lines[static_cast<std::size_t>(k)].points[p].y);
      }
    }
    const double meanSp = std::accumulate(spacings.begin(), spacings.end(), 0.0) / static_cast<double>(spacings.size());
    double var = 0;
    for (double v : spacings) var += (v - meanSp) * (v - meanSp);
    const double cv = meanSp > 0 ? std::sqrt(var / static_cast<double>(spacings.size())) / meanSp : 1.0;
    g.interline = meanSp;
    g.line_thickness = thickSum / kLines;
    {
      // Least-squares slope of the middle line.
      const auto& pts = staff.lines[2].points;
      double sx = 0, sy = 0, sxx = 0, sxy = 0;
      for (const auto& p : pts) { sx += p.x; sy += p.y; sxx += p.x * p.x; sxy += p.x * p.y; }
      const double nn = static_cast<double>(pts.size());
      const double den = nn * sxx - sx * sx;
      const double slope = den != 0 ? (nn * sxy - sx * sy) / den : 0.0;
      g.angle_deg = -std::atan(slope) * 180.0 / 3.14159265358979323846;
    }
    double yMin = 1e300, yMax = -1e300;
    for (const auto& p : staff.lines[0].points) yMin = std::min(yMin, p.y);
    for (const auto& p : staff.lines[kLines - 1].points) yMax = std::max(yMax, p.y);
    const int top = std::max(0, static_cast<int>(std::floor(yMin - staff.lines[0].thickness / 2.0)));
    const int bottom = std::min(binary.rows - 1, static_cast<int>(std::ceil(yMax + staff.lines[kLines - 1].thickness / 2.0)));
    staff.bounds = cv::Rect(left, top, right - left + 1, bottom - top + 1);

    // Mean and weakest line: a staff with an invented line scores low.
    const double coverage = 0.5 * (covSum / kLines) + 0.5 * covMin;
    const double regularity = std::clamp(1.0 - cv / 0.15, 0.0, 1.0);
    const double thicknessConsistency = thickMax > 0 ? thickMin / thickMax : 0.0;
    staff.confidence = std::clamp(0.5 * coverage + 0.3 * regularity + 0.2 * thicknessConsistency, 0.0, 1.0);
    staves.push_back(std::move(staff));
  }

  // Remove conflicting detections: staves that share lines (vertical
  // overlap of more than one interline over a common x range) cannot both
  // be real; the most confident (then longest) one wins.
  std::sort(staves.begin(), staves.end(), [](const Staff& a, const Staff& b) {
    if (std::abs(a.confidence - b.confidence) > 1e-9) return a.confidence > b.confidence;
    return a.geometry.right - a.geometry.left > b.geometry.right - b.geometry.left;
  });
  std::vector<Staff> unique;
  for (auto& s : staves) {
    bool dup = false;
    for (const auto& u : unique) {
      const double overlapY = std::min(s.geometry.bottom, u.geometry.bottom) - std::max(s.geometry.top, u.geometry.top);
      const int overlapX = std::min(s.geometry.right, u.geometry.right) - std::max(s.geometry.left, u.geometry.left);
      const int shorter = std::min(s.geometry.right - s.geometry.left, u.geometry.right - u.geometry.left);
      if (overlapY > std::min(s.geometry.interline, u.geometry.interline) && overlapX > shorter / 2) dup = true;
    }
    if (dup) {
      NAVASYNC_LOG(kDebug, "staff", "dropped a conflicting staff candidate at y=" << s.geometry.top);
      continue;
    }
    if (s.confidence < cfg.min_confidence) {
      std::ostringstream w;
      w << "discarded a staff candidate at y=" << s.geometry.top << " with low confidence " << s.confidence;
      result.warnings.push_back(w.str());
      continue;
    }
    unique.push_back(std::move(s));
  }
  std::sort(unique.begin(), unique.end(), [](const Staff& a, const Staff& b) {
    if (std::abs(a.geometry.top - b.geometry.top) > a.geometry.interline * 2) return a.geometry.top < b.geometry.top;
    return a.geometry.left < b.geometry.left;
  });

  // Systems: consecutive staves joined by a vertical ink line near their start.
  int system = 0;
  for (std::size_t i = 0; i < unique.size(); ++i) {
    unique[i].index = static_cast<int>(i);
    if (i == 0) { unique[i].system_index = 0; continue; }
    const Staff& a = unique[i - 1];
    const Staff& b = unique[i];
    bool connected = false;
    const int d = static_cast<int>(std::lround(a.geometry.interline));
    const int xFrom = std::max(0, std::max(a.geometry.left, b.geometry.left) - 2 * d);
    const int xTo = std::min(binary.cols - 1, std::min(a.geometry.left, b.geometry.left) + 3 * d);
    for (int x = xFrom; x <= xTo && !connected; ++x) {
      const int y0 = static_cast<int>(std::lround(a.lines[kLines - 1].yAt(x)));
      const int y1 = static_cast<int>(std::lround(b.lines[0].yAt(x)));
      if (y1 <= y0) continue;
      int ink = 0;
      for (int y = y0; y <= y1; ++y) ink += binary.at<unsigned char>(y, x) != 0;
      connected = ink >= 0.95 * (y1 - y0 + 1);
    }
    if (!connected) ++system;
    unique[i].system_index = system;
  }
  result.system_count = unique.empty() ? 0 : system + 1;
  result.staves = std::move(unique);

  if (result.staves.empty()) {
    result.warnings.push_back("no staves detected");
  } else {
    double sum = 0;
    for (const auto& s : result.staves) sum += s.confidence;
    result.confidence = sum / static_cast<double>(result.staves.size());
  }
  for (const auto& w : result.warnings) NAVASYNC_LOG(kWarning, "staff", w);
  NAVASYNC_LOG(kInfo, "staff", "detected " << result.staves.size() << " staves in " << result.system_count
                                           << " systems (interline " << stats.interline << ", thickness "
                                           << stats.line_thickness << ")");
  return result;
}

}  // namespace navasync
