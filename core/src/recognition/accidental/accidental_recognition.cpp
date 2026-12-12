#include "navasync/recognition/accidental/accidental_recognition.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <mutex>
#include <set>

#include <opencv2/imgproc.hpp>

#include "navasync/common/logging.hpp"
#include "recognition/detail/shape_utils.hpp"

namespace navasync {

using detail::bell;
using detail::ramp;

// --- names ------------------------------------------------------------------------

std::string_view toString(AccidentalType type) noexcept {
  switch (type) {
    case AccidentalType::kSharp: return "sharp";
    case AccidentalType::kFlat: return "flat";
    case AccidentalType::kNatural: return "natural";
    case AccidentalType::kDoubleSharp: return "double_sharp";
    case AccidentalType::kDoubleFlat: return "double_flat";
    case AccidentalType::kUnknown: break;
  }
  return "unknown";
}

bool parseAccidentalType(std::string_view name, AccidentalType& type) {
  for (int t = 0; t <= static_cast<int>(AccidentalType::kDoubleFlat); ++t) {
    if (toString(static_cast<AccidentalType>(t)) == name) {
      type = static_cast<AccidentalType>(t);
      return true;
    }
  }
  return false;
}

int semitoneAlteration(AccidentalType type) noexcept {
  switch (type) {
    case AccidentalType::kSharp: return 1;
    case AccidentalType::kFlat: return -1;
    case AccidentalType::kDoubleSharp: return 2;
    case AccidentalType::kDoubleFlat: return -2;
    default: return 0;
  }
}

std::string_view toString(AccidentalContext context) noexcept {
  switch (context) {
    case AccidentalContext::kLocal: return "local_accidental";
    case AccidentalContext::kKeySignature: return "key_signature";
    case AccidentalContext::kUnknown: break;
  }
  return "unknown";
}

bool parseAccidentalContext(std::string_view name, AccidentalContext& context) {
  for (int c = 0; c <= static_cast<int>(AccidentalContext::kUnknown); ++c) {
    if (toString(static_cast<AccidentalContext>(c)) == name) {
      context = static_cast<AccidentalContext>(c);
      return true;
    }
  }
  return false;
}

std::string_view toString(AccidentalAssociation status) noexcept {
  switch (status) {
    case AccidentalAssociation::kUnassociated: return "unassociated";
    case AccidentalAssociation::kAssociated: return "associated";
    case AccidentalAssociation::kAmbiguous: return "ambiguous";
    case AccidentalAssociation::kKeySignature: return "key_signature";
    case AccidentalAssociation::kManual: return "manually_associated";
  }
  return "unassociated";
}

Status AccidentalRecognitionConfig::validate() const {
  auto bad = [](const std::string& m) {
    return makeError(ErrorCode::kInvalidArgument, "accidental recognition: " + m);
  };
  if (!(min_height > 0 && min_height < max_height)) return bad("invalid height range");
  if (!(min_width > 0 && min_width < max_width)) return bad("invalid width range");
  if (!(max_staff_distance >= 0)) return bad("max_staff_distance must be >= 0");
  if (!(min_confidence >= 0 && min_confidence < 1)) return bad("min_confidence must be in [0, 1)");
  if (!(ambiguity_margin >= 0 && ambiguity_margin < 1)) return bad("ambiguity_margin must be in [0, 1)");
  if (!(template_weight >= 0 && template_weight <= 1)) return bad("template_weight must be in [0, 1]");
  if (!(max_association_gap > 0)) return bad("max_association_gap must be > 0");
  if (!(max_association_dy > 0 && max_association_dy < 1)) return bad("max_association_dy must be in (0, 1)");
  if (!(association_ambiguity > 0 && association_ambiguity <= 1)) return bad("association_ambiguity must be in (0, 1]");
  if (!(key_signature_reach >= 0)) return bad("key_signature_reach must be >= 0");
  if (!(key_signature_spacing > 0)) return bad("key_signature_spacing must be > 0");
  return okStatus();
}

AccidentalRecognizer::AccidentalRecognizer(AccidentalRecognitionConfig config) : config_(config) {}

// --- prototypes for template matching -----------------------------------------------

namespace {

constexpr int kClassCount = 5;

/// Prototype glyphs drawn procedurally at an interline of kProtoD pixels (two
/// engraving variants per class: lighter and heavier). They are independent
/// of any font; matching compares shapes normalised to the bounding box.
constexpr double kProtoD = 24.0;

struct Proto {
  cv::Mat mask;  // cropped to its ink
  double aspect = 1.0;  // width / height
};

class ProtoCanvas {
 public:
  ProtoCanvas() : m_(cv::Mat::zeros(static_cast<int>(8 * kProtoD), static_cast<int>(8 * kProtoD), CV_8UC1)) {}
  cv::Point P(double x, double y) const {
    return {static_cast<int>(std::lround(4 * kProtoD + x * kProtoD)), static_cast<int>(std::lround(4 * kProtoD + y * kProtoD))};
  }
  void line(double x0, double y0, double x1, double y1, double t) {
    cv::line(m_, P(x0, y0), P(x1, y1), 255, std::max(1, static_cast<int>(std::lround(t * kProtoD))), cv::LINE_8);
  }
  void quad(std::initializer_list<std::pair<double, double>> pts) {
    std::vector<cv::Point> poly;
    for (const auto& [x, y] : pts) poly.push_back(P(x, y));
    cv::fillPoly(m_, std::vector<std::vector<cv::Point>>{poly}, 255, cv::LINE_8);
  }
  void arc(double cx, double cy, double a, double b, double angle, double from, double to, double t) {
    cv::ellipse(m_, P(cx, cy), cv::Size(static_cast<int>(std::lround(a * kProtoD)), static_cast<int>(std::lround(b * kProtoD))),
                angle, from, to, 255, std::max(1, static_cast<int>(std::lround(t * kProtoD))), cv::LINE_8);
  }
  void box(double x0, double y0, double x1, double y1) { quad({{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}); }
  Proto finish() const {
    std::vector<cv::Point> nz;
    cv::findNonZero(m_, nz);
    const cv::Rect r = cv::boundingRect(nz);
    return {m_(r).clone(), r.width / static_cast<double>(r.height)};
  }

 private:
  cv::Mat m_;
};

Proto drawSharp(double stroke, double bar, double halfWidth) {
  ProtoCanvas c;
  c.line(-0.22, -1.3, -0.22, 1.4, stroke);
  c.line(0.22, -1.4, 0.22, 1.3, stroke);
  for (double oy : {-0.45, 0.4}) {
    c.quad({{-halfWidth, oy + 0.15}, {halfWidth, oy - 0.15}, {halfWidth, oy - 0.15 + bar}, {-halfWidth, oy + 0.15 + bar}});
  }
  return c.finish();
}

void flatShape(ProtoCanvas& c, double x, double stroke, double bowl) {
  c.line(x, -1.95, x, 0.45, stroke);
  c.arc(x, 0.02, 0.55, 0.4, -32, -110, 105, bowl);
}

Proto drawFlat(double stroke, double bowl) {
  ProtoCanvas c;
  flatShape(c, -0.3, stroke, bowl);
  return c.finish();
}

Proto drawDoubleFlat(double stroke, double bowl) {
  ProtoCanvas c;
  flatShape(c, -0.6, stroke, bowl);
  flatShape(c, 0.05, stroke, bowl);
  return c.finish();
}

Proto drawNatural(double stroke, double bar) {
  ProtoCanvas c;
  c.line(-0.25, -1.4, -0.25, 0.55, stroke);
  c.line(0.25, -0.55, 0.25, 1.4, stroke);
  for (double oy : {-0.45, 0.3}) {
    c.quad({{-0.25, oy + 0.1}, {0.25, oy - 0.1}, {0.25, oy - 0.1 + bar}, {-0.25, oy + 0.1 + bar}});
  }
  return c.finish();
}

Proto drawDoubleSharp(double stroke, double end) {
  ProtoCanvas c;
  c.line(-0.42, -0.42, 0.42, 0.42, stroke);
  c.line(-0.42, 0.42, 0.42, -0.42, stroke);
  for (double sx : {-1.0, 1.0}) {
    for (double sy : {-1.0, 1.0}) c.box(sx * 0.5 - end / 2, sy * 0.5 - end / 2, sx * 0.5 + end / 2, sy * 0.5 + end / 2);
  }
  return c.finish();
}

const std::array<std::vector<Proto>, kClassCount>& prototypes() {
  static const std::array<std::vector<Proto>, kClassCount> protos = [] {
    std::array<std::vector<Proto>, kClassCount> p;
    p[0] = {drawSharp(0.1, 0.3, 0.55), drawSharp(0.14, 0.42, 0.5)};
    p[1] = {drawFlat(0.1, 0.18), drawFlat(0.13, 0.26)};
    p[2] = {drawNatural(0.1, 0.26), drawNatural(0.14, 0.34)};
    p[3] = {drawDoubleSharp(0.16, 0.26), drawDoubleSharp(0.2, 0.34)};
    p[4] = {drawDoubleFlat(0.1, 0.18), drawDoubleFlat(0.13, 0.25)};
    return p;
  }();
  return protos;
}

/// Tolerant overlap of two equally sized masks: the mean of the fractions of
/// each mask's ink lying within one pixel of the other's.
double toleranceOverlap(const cv::Mat& a, const cv::Mat& b) {
  const cv::Mat k = cv::getStructuringElement(cv::MORPH_RECT, cv::Size(3, 3));
  cv::Mat da, db;
  cv::dilate(a, da, k);
  cv::dilate(b, db, k);
  const double na = cv::countNonZero(a), nb = cv::countNonZero(b);
  if (na <= 0 || nb <= 0) return 0.0;
  return 0.5 * (cv::countNonZero(a & db) / na + cv::countNonZero(b & da) / nb);
}

/// Template score of a glyph (cropped to its ink) for each class.
std::array<double, kClassCount> templateScores(const cv::Mat& glyph) {
  std::array<double, kClassCount> out{};
  const double aspect = glyph.cols / static_cast<double>(std::max(1, glyph.rows));
  const auto& protos = prototypes();
  for (int c = 0; c < kClassCount; ++c) {
    for (const Proto& p : protos[static_cast<std::size_t>(c)]) {
      cv::Mat resized;
      cv::resize(glyph, resized, p.mask.size(), 0, 0, cv::INTER_AREA);
      cv::threshold(resized, resized, 100, 255, cv::THRESH_BINARY);
      const double overlap = toleranceOverlap(resized, p.mask);
      const double shape = bell(std::log(aspect / p.aspect), 0.0, 0.3);
      out[static_cast<std::size_t>(c)] = std::max(out[static_cast<std::size_t>(c)], overlap * shape);
    }
  }
  return out;
}

// --- structural features ------------------------------------------------------------

struct Stroke {
  double x = 0;  // centre column (fraction of width)
  double top = 0, bottom = 0;  // fractions of height
  [[nodiscard]] double span() const { return bottom - top; }
};

struct Features {
  double w = 0, h = 0;  // interlines
  double fill = 0;
  std::vector<Stroke> strokes;
  int holes = 0;
  std::vector<cv::Point2d> hole_centres;  // fractions of the box
  double tl = 0, tr = 0, bl = 0, br = 0;  // corner ink presence (0..1)
  double far_tr = 0;                      // top-right corner beyond 75% of the width
  double mid_top = 0, mid_left = 0, centre = 0;
  double right_centroid_y = 0.5;  // ink centroid of the right half (fraction of height)
  double sym_h = 0, sym_v = 0;    // overlap with horizontal / vertical mirror image
  double lower_runs = 0;          // median ink runs per row, rows 62–90% (double flat ≈ 3)
  double top_extent = 0, bottom_extent = 0;  // mean row ink extent (fraction of width), top 35% / rows 60–95%
  double diagonals = 0;           // coverage of both box diagonals by ink (X shapes)
  double on_diagonals = 0;        // share of the ink near a diagonal
};

double inkFraction(const cv::Mat& m, double x0, double y0, double x1, double y1) {
  const int ix0 = std::clamp(static_cast<int>(std::floor(x0 * m.cols)), 0, m.cols - 1);
  const int iy0 = std::clamp(static_cast<int>(std::floor(y0 * m.rows)), 0, m.rows - 1);
  const int ix1 = std::clamp(static_cast<int>(std::ceil(x1 * m.cols)), ix0 + 1, m.cols);
  const int iy1 = std::clamp(static_cast<int>(std::ceil(y1 * m.rows)), iy0 + 1, m.rows);
  const cv::Rect r(ix0, iy0, ix1 - ix0, iy1 - iy0);
  return cv::countNonZero(m(r)) / static_cast<double>(r.area());
}

double mirrorOverlap(const cv::Mat& m, int flip) {
  cv::Mat f;
  cv::flip(m, f, flip);
  const double inter = cv::countNonZero(m & f), uni = cv::countNonZero(m | f);
  return uni > 0 ? inter / uni : 0.0;
}

Features measure(const cv::Mat& m, double d) {
  Features f;
  f.w = m.cols / d;
  f.h = m.rows / d;
  f.fill = cv::countNonZero(m) / static_cast<double>(std::max(1, m.rows * m.cols));
  // Longest vertical run per column, bridging small interruptions (staff
  // removal or scanning gaps).
  const int maxGap = std::max(1, static_cast<int>(std::lround(0.1 * d)));
  std::vector<int> runTop(static_cast<std::size_t>(m.cols), 0), runBottom(static_cast<std::size_t>(m.cols), -1);
  for (int x = 0; x < m.cols; ++x) {
    int bestLen = 0, start = -1, last = -1;
    for (int y = 0; y <= m.rows; ++y) {
      const bool ink = y < m.rows && m.at<unsigned char>(y, x) != 0;
      if (ink) {
        if (start < 0 || y - last - 1 > maxGap) start = y;
        last = y;
        if (last - start + 1 > bestLen) {
          bestLen = last - start + 1;
          runTop[static_cast<std::size_t>(x)] = start;
          runBottom[static_cast<std::size_t>(x)] = last;
        }
      }
    }
  }
  const double minRun = std::max(0.5 * m.rows, 0.95 * d);
  for (int x = 0; x < m.cols;) {
    auto len = [&](int c) { return runBottom[static_cast<std::size_t>(c)] - runTop[static_cast<std::size_t>(c)] + 1; };
    if (len(x) < minRun) {
      ++x;
      continue;
    }
    int x1 = x, top = runTop[static_cast<std::size_t>(x)], bottom = runBottom[static_cast<std::size_t>(x)];
    while (x1 + 1 < m.cols && (len(x1 + 1) >= minRun || (x1 + 2 < m.cols && len(x1 + 2) >= minRun))) {
      ++x1;
      if (len(x1) >= minRun) {
        top = std::min(top, runTop[static_cast<std::size_t>(x1)]);
        bottom = std::max(bottom, runBottom[static_cast<std::size_t>(x1)]);
      }
    }
    Stroke s;
    s.x = ((x + x1) / 2.0 + 0.5) / m.cols;
    s.top = top / static_cast<double>(m.rows);
    s.bottom = (bottom + 1) / static_cast<double>(m.rows);
    f.strokes.push_back(s);
    x = x1 + 1;
  }
  // Holes.
  {
    cv::Mat padded;
    cv::copyMakeBorder(m, padded, 1, 1, 1, 1, cv::BORDER_CONSTANT, 0);
    std::vector<std::vector<cv::Point>> contours;
    std::vector<cv::Vec4i> hierarchy;
    cv::findContours(padded, contours, hierarchy, cv::RETR_CCOMP, cv::CHAIN_APPROX_NONE);
    const double minArea = std::max(1.5, 0.012 * d * d);
    for (std::size_t k = 0; k < contours.size(); ++k) {
      if (hierarchy[k][3] < 0) continue;
      const double a = std::max(cv::contourArea(contours[k]), static_cast<double>(contours[k].size()) / 4.0);
      if (a < minArea) continue;
      ++f.holes;
      const cv::Rect r = cv::boundingRect(contours[k]);
      f.hole_centres.emplace_back((r.x - 1 + r.width / 2.0) / m.cols, (r.y - 1 + r.height / 2.0) / m.rows);
    }
  }
  auto presence = [](double ink) { return ramp(ink, 0.02, 0.12); };
  f.tl = presence(inkFraction(m, 0.0, 0.0, 0.4, 0.22));
  f.tr = presence(inkFraction(m, 0.6, 0.0, 1.0, 0.22));
  f.bl = presence(inkFraction(m, 0.0, 0.78, 0.4, 1.0));
  f.br = presence(inkFraction(m, 0.6, 0.78, 1.0, 1.0));
  f.far_tr = presence(inkFraction(m, 0.75, 0.0, 1.0, 0.22));
  f.mid_top = inkFraction(m, 0.38, 0.0, 0.62, 0.18);
  f.mid_left = inkFraction(m, 0.0, 0.38, 0.18, 0.62);
  f.centre = inkFraction(m, 0.35, 0.35, 0.65, 0.65);
  {
    const cv::Mat right = m(cv::Rect(m.cols / 2, 0, m.cols - m.cols / 2, m.rows));
    const cv::Moments mo = cv::moments(right, true);
    if (mo.m00 > 0) f.right_centroid_y = (mo.m01 / mo.m00 + 0.5) / m.rows;
  }
  f.sym_h = mirrorOverlap(m, 1);
  f.sym_v = mirrorOverlap(m, 0);
  {
    auto extent = [&](double y0, double y1) {
      double sum = 0;
      int rows = 0;
      for (int y = static_cast<int>(y0 * m.rows); y < static_cast<int>(std::ceil(y1 * m.rows)) && y < m.rows; ++y) {
        const auto* row = m.ptr<unsigned char>(y);
        int l = -1, r = -1;
        for (int x = 0; x < m.cols; ++x) {
          if (!row[x]) continue;
          if (l < 0) l = x;
          r = x;
        }
        sum += l < 0 ? 0.0 : (r - l + 1) / static_cast<double>(m.cols);
        ++rows;
      }
      return rows ? sum / rows : 0.0;
    };
    std::vector<int> runs;
    for (int y = static_cast<int>(0.62 * m.rows); y < static_cast<int>(std::ceil(0.9 * m.rows)) && y < m.rows; ++y) {
      const auto* row = m.ptr<unsigned char>(y);
      int count = 0;
      for (int x = 0; x < m.cols; ++x) {
        if (row[x] && (x == 0 || !row[x - 1])) ++count;
      }
      runs.push_back(count);
    }
    if (!runs.empty()) {
      std::nth_element(runs.begin(), runs.begin() + static_cast<std::ptrdiff_t>(runs.size() / 2), runs.end());
      f.lower_runs = runs[runs.size() / 2];
    }
    f.top_extent = extent(0.0, 0.35);
    f.bottom_extent = extent(0.6, 0.95);
  }
  {
    // Both diagonals of an X are inked along their whole length, and its
    // ink lies near them.
    const double r = std::max(1.0, 0.12 * std::min(m.cols, m.rows));
    auto inkNear = [&](double x, double y) {
      const int x0 = std::max(0, static_cast<int>(std::floor(x - r))), x1 = std::min(m.cols - 1, static_cast<int>(std::ceil(x + r)));
      const int y0 = std::max(0, static_cast<int>(std::floor(y - r))), y1 = std::min(m.rows - 1, static_cast<int>(std::ceil(y + r)));
      for (int yy = y0; yy <= y1; ++yy) {
        for (int xx = x0; xx <= x1; ++xx) {
          if (m.at<unsigned char>(yy, xx)) return true;
        }
      }
      return false;
    };
    int hit1 = 0, hit2 = 0;
    const int samples = 16;
    for (int k = 0; k <= samples; ++k) {
      const double t = k / static_cast<double>(samples);
      hit1 += inkNear(t * (m.cols - 1), t * (m.rows - 1)) ? 1 : 0;
      hit2 += inkNear(t * (m.cols - 1), (1 - t) * (m.rows - 1)) ? 1 : 0;
    }
    f.diagonals = std::min(hit1, hit2) / static_cast<double>(samples + 1);
    int near = 0, total = 0;
    const double len = std::hypot(m.cols, m.rows);
    for (int y = 0; y < m.rows; ++y) {
      for (int x = 0; x < m.cols; ++x) {
        if (!m.at<unsigned char>(y, x)) continue;
        ++total;
        // Distances to the two diagonals (normalised box).
        const double d1 = std::abs(m.rows * x - m.cols * y) / len;
        const double d2 = std::abs(m.rows * x + m.cols * y - m.cols * m.rows) / len;
        near += std::min(d1, d2) <= 0.2 * std::min(m.cols, m.rows) ? 1 : 0;
      }
    }
    f.on_diagonals = total ? near / static_cast<double>(total) : 0.0;
  }
  return f;
}

/// Geometric mean with each factor floored (soft evidence never vetoes).
double softMean(std::initializer_list<double> values, double floor = 0.03) {
  double logSum = 0;
  for (double v : values) logSum += std::log(std::max(floor, v));
  return std::exp(logSum / static_cast<double>(values.size()));
}

double countScore(int n, int want, double other = 0.15) { return n == want ? 1.0 : other; }

std::array<double, kClassCount> structuralScores(const Features& f) {
  std::array<double, kClassCount> s{};
  const auto& st = f.strokes;
  const int n = static_cast<int>(st.size());
  const double dense = 1.0 - ramp(f.fill, 0.62, 0.8);  // filled blobs are not accidentals
  // Two long strokes: sharp, natural, double flat.
  double sharp2 = 0.05, natural2 = 0.05, dflat2 = 0.05, sep = 0.0;
  if (n >= 2) {
    const Stroke& a = st.front();
    const Stroke& b = st.back();
    sep = (b.x - a.x) * f.w;  // interlines
    const double minSpan = std::min(a.span(), b.span());
    const double topDiff = b.top - a.top, bottomDiff = b.bottom - a.bottom;  // natural: both > 0
    sharp2 = softMean({ramp(minSpan, 0.55, 0.78), 1.0 - ramp(std::max(std::abs(topDiff), std::abs(bottomDiff)), 0.1, 0.28),
                       bell(sep, 0.45, 0.2), a.x < 0.5 ? 1.0 : 0.2, b.x > 0.5 ? 1.0 : 0.2});
    natural2 = softMean({ramp(minSpan, 0.45, 0.6), 1.0 - ramp(std::max(a.span(), b.span()), 0.82, 0.95),
                         ramp(topDiff, 0.1, 0.22), ramp(bottomDiff, 0.1, 0.22), bell(sep, 0.45, 0.22)});
    dflat2 = softMean({ramp(minSpan, 0.6, 0.8), 1.0 - ramp(std::abs(topDiff), 0.08, 0.25), bell(sep, 0.65, 0.22),
                       a.x < 0.3 ? 1.0 : 0.3});
  }
  const double holes1 = f.holes >= 1 ? 1.0 : 0.45;
  // Gates (decisive evidence, multiplied) × soft evidence (geometric mean).
  auto size = [&](double h0, double h1, double w0, double w1) {
    return ramp(f.h, 0.85 * h0, h0) * (1.0 - ramp(f.h, h1, 1.15 * h1)) * ramp(f.w, 0.85 * w0, w0) *
           (1.0 - ramp(f.w, w1, 1.15 * w1));
  };
  const double emptyTR = 1.0 - ramp(f.tr, 0.3, 0.8);
  const double bowl = ramp(f.bottom_extent / std::max(0.05, f.top_extent), 1.5, 2.2);
  // Sharp.
  s[0] = size(1.8, 3.8, 0.55, 1.6) * (n >= 2 ? 1.0 : 0.3) * ramp(std::min(f.tr, f.bl), 0.2, 0.6) *
         softMean({bell(f.h, 2.8, 0.6), bell(f.w, 1.0, 0.32), countScore(n, 2, n == 3 ? 0.4 : 0.1), sharp2,
                   softMean({f.tl, f.tr, f.bl, f.br}, 0.2), holes1, dense});
  // Flat.
  {
    double stroke = 0.05;
    if (n >= 1) {
      const Stroke& a = st.front();
      stroke = softMean({ramp(a.span(), 0.6, 0.8), a.x < 0.42 ? 1.0 : 0.15, a.top < 0.15 ? 1.0 : 0.3});
    }
    s[1] = size(1.6, 3.4, 0.45, 1.45) * emptyTR * bowl * (n >= 1 ? 1.0 : 0.3) *
           softMean({bell(f.h, 2.4, 0.55), bell(f.w, 0.75, 0.25), countScore(n, 1, 0.12), stroke, f.tl, f.bl, f.br,
                     ramp(f.right_centroid_y, 0.52, 0.66), f.holes <= 1 ? 1.0 : 0.4, dense});
  }
  // Natural.
  s[2] = size(1.8, 3.8, 0.35, 1.1) * (n >= 2 ? 1.0 : 0.3) * (1.0 - ramp(std::min(f.tr, f.bl), 0.3, 0.8)) *
         (1.0 - 0.3 * ramp(f.tr, 0.3, 0.8)) * (1.0 - 0.3 * ramp(f.bl, 0.3, 0.8)) *
         softMean({bell(f.h, 2.8, 0.6), bell(f.w, 0.62, 0.22), countScore(n, 2, 0.1), natural2, f.tl, f.br, holes1, dense});
  // Double sharp: a compact symmetric X without long strokes or holes.
  s[3] = size(0.6, 1.5, 0.6, 1.5) * (1.0 - ramp(f.mid_top, 0.25, 0.5)) * (1.0 - ramp(f.mid_left, 0.25, 0.5)) *
         (f.holes == 0 ? 1.0 : 0.4) * dense *
         softMean({bell(f.h, 1.0, 0.3), bell(f.w, 1.0, 0.3), bell(std::log(f.w / std::max(0.01, f.h)), 0.0, 0.25),
                   countScore(n, 0, 0.1), ramp(std::min(f.sym_h, f.sym_v), 0.4, 0.7), softMean({f.tl, f.tr, f.bl, f.br}, 0.1),
                   ramp(f.centre, 0.15, 0.4), ramp(f.diagonals, 0.75, 0.95), ramp(f.on_diagonals, 0.6, 0.85)});
  // Double flat.
  s[4] = size(1.6, 3.4, 1.0, 2.3) * (n >= 2 ? 1.0 : 0.3) * (1.0 - ramp(f.far_tr, 0.3, 0.8)) * (0.35 + 0.65 * ramp(f.lower_runs, 2.0, 3.0)) *
         softMean({bell(f.h, 2.4, 0.55), bell(f.w, 1.45, 0.4), countScore(n, 2, 0.12), dflat2, f.tl, f.bl, f.br,
                   ramp(f.right_centroid_y, 0.52, 0.66), f.holes >= 1 ? 1.0 : 0.5, dense});
  return s;
}

}  // namespace

Point accidentalReferencePoint(AccidentalType type, const BoundingBox& box) {
  const double cx = box.x + (box.width - 1) / 2.0;
  if (type == AccidentalType::kFlat || type == AccidentalType::kDoubleFlat) {
    // The bowl: its centre lies at ≈ 0.8 of the glyph's height.
    return {cx, box.y + 0.8 * (box.height - 1)};
  }
  return {cx, box.y + (box.height - 1) / 2.0};
}

AccidentalClassification classifyAccidentalGlyph(const cv::Mat& mask, double d, double template_weight) {
  AccidentalClassification c;
  std::vector<cv::Point> nz;
  cv::findNonZero(mask, nz);
  if (nz.empty() || d <= 0) return c;
  const cv::Rect r = cv::boundingRect(nz);
  c.core = r;
  const cv::Mat glyph = mask(r).clone();
  const Features f = measure(glyph, d);
  c.strokes = static_cast<int>(f.strokes.size());
  c.holes = f.holes;
  c.structural = structuralScores(f);
  c.templates = templateScores(glyph);
  int best = 0;
  for (int k = 0; k < kClassCount; ++k) {
    const auto i = static_cast<std::size_t>(k);
    const double t = std::max(1e-3, c.templates[i]), s = std::max(1e-3, c.structural[i]);
    c.scores[i] = std::pow(s, 1.0 - template_weight) * std::pow(t, template_weight);
    if (c.scores[i] > c.scores[static_cast<std::size_t>(best)]) best = k;
  }
  c.type = kAccidentalClasses[static_cast<std::size_t>(best)];
  c.score = c.scores[static_cast<std::size_t>(best)];
  // Reference point (mask coordinates): the bowl of a flat (its hole, else
  // the low ink of the right half), the centre otherwise.
  Point ref = accidentalReferencePoint(c.type, r);
  if (c.type == AccidentalType::kFlat || c.type == AccidentalType::kDoubleFlat) {
    double hy = -1;
    for (const auto& h : f.hole_centres) {
      if (h.y > 0.55) hy = std::max(hy, h.y);
    }
    if (hy > 0) ref.y = r.y + hy * r.height;
    else ref.y = r.y + std::clamp(f.right_centroid_y, 0.6, 0.9) * r.height;
  }
  c.reference = ref;
  return c;
}

double accidentalHeadScore(AccidentalType type, const BoundingBox& acc, const BoundingBox& head, Point head_center,
                           double il, const AccidentalRecognitionConfig& cfg, double* gapOut, double* dyOut) {
  if (il <= 0) return 0.0;
  const Point ref = accidentalReferencePoint(type, acc);
  const double gap = (head.x - (acc.x + acc.width)) / il;
  const double dy = std::abs(ref.y - head_center.y) / il;
  if (gapOut) *gapOut = gap;
  if (dyOut) *dyOut = dy;
  if (gap < -0.35 || gap > cfg.max_association_gap) return 0.0;
  if (dy > cfg.max_association_dy) return 0.0;
  // Nearest columns are preferred; stacked columns of a chord reach further.
  const double gapScore = gap <= 0.35 ? bell(gap, 0.2, 0.35) : bell(gap, 0.35, 1.1);
  return std::clamp(bell(dy, 0.0, 0.17) * gapScore, 0.0, 1.0);
}

AccidentalContext accidentalContextOf(const MusicalSymbol& s) {
  const int c = static_cast<int>(std::lround(s.attribute("context", 0.0)));
  if (c == static_cast<int>(AccidentalContext::kKeySignature)) return AccidentalContext::kKeySignature;
  if (c == static_cast<int>(AccidentalContext::kUnknown)) return AccidentalContext::kUnknown;
  return AccidentalContext::kLocal;
}

AccidentalAssociation accidentalAssociationStatus(const SymbolGraph& graph, const MusicalSymbol& acc) {
  int links = 0;
  bool ambiguous = false, manual = false;
  for (const auto& r : graph.relationships()) {
    if (r.kind != RelationshipKind::kAccidentalNotehead || r.from != acc.id) continue;
    ++links;
    ambiguous = ambiguous || r.ambiguous;
    manual = manual || r.manual;
  }
  if (links == 0) {
    return accidentalContextOf(acc) == AccidentalContext::kKeySignature ? AccidentalAssociation::kKeySignature
                                                                        : AccidentalAssociation::kUnassociated;
  }
  if (manual && links == 1) return AccidentalAssociation::kManual;
  if (ambiguous || links > 1) return AccidentalAssociation::kAmbiguous;
  return AccidentalAssociation::kAssociated;
}

// --- recogniser ---------------------------------------------------------------------

namespace {

struct Glyph {
  cv::Rect box;
  cv::Mat mask;  // box-sized
  int staff = -1;
  double d = 20.0;
  AccidentalClassification cls;
  std::string source;
  std::vector<SymbolId> heads_inside;  // unstemmed noteheads it contains
};

/// Standard key signature positions (staff steps, 0 = top line) on a treble
/// staff; other clefs shift them.
const std::array<int, 7> kSharpSteps{0, 3, -1, 2, 5, 1, 4};
const std::array<int, 7> kFlatSteps{4, 1, 5, 2, 6, 3, 7};

int clefShift(ClefType t) {
  switch (t) {
    case ClefType::kBass: return 2;
    case ClefType::kAlto: return 1;
    case ClefType::kTenor: return -1;
    default: return 0;
  }
}

class Recognizer {
 public:
  Recognizer(const AccidentalRecognitionConfig& cfg, const RecognitionInput& in, const NoteheadDetectionResult& heads,
             const StemDetectionResult& stems, const ClefRecognitionResult& clefs, const std::vector<BoundingBox>& occupied)
      : cfg_(cfg), in_(in), heads_(heads), stems_(stems), clefs_(clefs), occupied_(occupied) {}

  AccidentalRecognitionResult run() {
    AccidentalRecognitionResult result;
    d_ = in_.staves.global_interline > 0 ? in_.staves.global_interline : 20.0;
    buildImages();
    std::vector<Glyph> glyphs;
    collect(availableAll_, "repaired", {}, result, glyphs);
    collectWithSuspects(result, glyphs);
    collectFromOversized(result, glyphs);
    deduplicate(glyphs);
    std::vector<Accidental> accs;
    for (auto& g : glyphs) accs.push_back(toAccidental(g, result));
    std::sort(accs.begin(), accs.end(), [](const Accidental& a, const Accidental& b) {
      if (a.staff_index != b.staff_index) return a.staff_index < b.staff_index;
      if (a.bounds.x != b.bounds.x) return a.bounds.x < b.bounds.x;
      return a.bounds.y < b.bounds.y;
    });
    for (std::size_t k = 0; k < accs.size(); ++k) accs[k].id = {SymbolType::kAccidental, static_cast<std::uint32_t>(k + 1)};
    if (cfg_.detect_parentheses) parentheses(accs);
    keySignatures(accs);
    result.accidentals = std::move(accs);
    associate(result);
    if (!cfg_.keep_rejected) {
      std::erase_if(result.candidates, [](const AccidentalCandidate& c) { return !c.accepted; });
    }
    return result;
  }

 private:
  // --- images -----------------------------------------------------------------------

  /// Staff removal keeps line pixels next to glyphs; between two close
  /// glyphs (the members of a key signature) such a remnant joins them into
  /// one component. Inside each line's band, columns whose ink is exactly a
  /// line-thick run with nothing directly above or below are cleared when
  /// they form a horizontal stretch at least half an interline wide (the
  /// short one-sided contacts restored above are kept).
  void cutLineRemnants() {
    cv::Mat cut = cv::Mat::zeros(repaired_.size(), CV_8UC1);
    for (const auto& staff : in_.staves.staves) {
      for (const auto& line : staff.lines) {
        if (line.points.empty()) continue;
        const double t = std::max(1.0, line.thickness > 0 ? line.thickness : in_.staves.global_line_thickness);
        const int maxRun = static_cast<int>(std::ceil(1.6 * t)) + 1;
        const int x0 = std::max(0, line.left);
        const int x1 = std::min(repaired_.cols - 1, line.right);
        const double d = staff.interlineAt(0.5 * (x0 + x1));
        std::vector<unsigned char> thin(static_cast<std::size_t>(std::max(0, x1 - x0 + 1)), 0);
        std::vector<std::pair<int, int>> spans(thin.size(), {0, -1});
        for (int x = x0; x <= x1; ++x) {
          const double yc = line.yAt(x);
          const int ya = std::max(0, static_cast<int>(std::floor(yc - t - 1)));
          const int yb = std::min(repaired_.rows - 1, static_cast<int>(std::ceil(yc + t + 1)));
          // The ink run crossing the band around the line centre.
          int top = -1, bottom = -1;
          for (int y = ya; y <= yb; ++y) {
            if (!repaired_.at<unsigned char>(y, x)) continue;
            if (top < 0) top = y;
            bottom = y;
          }
          if (top < 0) continue;
          bool contiguous = true;
          for (int y = top; y <= bottom; ++y) contiguous = contiguous && repaired_.at<unsigned char>(y, x) != 0;
          const bool open = (top == 0 || !repaired_.at<unsigned char>(top - 1, x)) &&
                            (bottom + 1 >= repaired_.rows || !repaired_.at<unsigned char>(bottom + 1, x));
          if (contiguous && open && bottom - top + 1 <= maxRun && top > ya && bottom < yb) {
            thin[static_cast<std::size_t>(x - x0)] = 1;
            spans[static_cast<std::size_t>(x - x0)] = {top, bottom};
          }
        }
        const int minStretch = std::max(2, static_cast<int>(std::lround(0.25 * d)));
        int x = 0;
        const int n = static_cast<int>(thin.size());
        while (x < n) {
          if (!thin[static_cast<std::size_t>(x)]) {
            ++x;
            continue;
          }
          const int s = x;
          while (x < n && thin[static_cast<std::size_t>(x)]) ++x;
          if (x - s < minStretch) continue;
          for (int k = s; k < x; ++k) {
            const auto [top, bottom] = spans[static_cast<std::size_t>(k)];
            for (int y = top; y <= bottom; ++y) cut.at<unsigned char>(y, x0 + k) = 255;
          }
        }
      }
    }
    repaired_.setTo(0, cut);
  }

  void buildImages() {
    const cv::Mat healed =
        in_.staff_mask.empty() ? in_.staff_removed.clone() : healStaffGaps(in_.staff_removed, in_.staff_mask);
    repaired_ = healed.clone();
    if (!in_.staff_mask.empty()) {
      // Staff pixels touched by a glyph from one side (sharp bars, flat
      // bowls lying on a line): restored in short horizontal runs only, so
      // that the line between two glyphs is not.
      cv::Mat restorable = cv::Mat::zeros(healed.size(), CV_8UC1);
      const int rows = healed.rows;
      for (int x = 0; x < healed.cols; ++x) {
        int y = 0;
        while (y < rows) {
          if (in_.staff_mask.at<unsigned char>(y, x) == 0) {
            ++y;
            continue;
          }
          const int y0 = y;
          while (y < rows && in_.staff_mask.at<unsigned char>(y, x) != 0) ++y;
          const bool above = y0 > 0 && healed.at<unsigned char>(y0 - 1, x) != 0;
          const bool below = y < rows && healed.at<unsigned char>(y, x) != 0;
          if (above || below) {
            for (int k = y0; k < y; ++k) restorable.at<unsigned char>(k, x) = 255;
          }
        }
      }
      const int maxRun = std::max(3, static_cast<int>(std::lround(1.3 * d_)));
      for (int y = 0; y < rows; ++y) {
        const auto* src = restorable.ptr<unsigned char>(y);
        auto* dst = repaired_.ptr<unsigned char>(y);
        int x = 0;
        while (x < healed.cols) {
          if (!src[x]) {
            ++x;
            continue;
          }
          const int x0 = x;
          while (x < healed.cols && src[x]) ++x;
          if (x - x0 <= maxRun) std::fill(dst + x0, dst + x, 255);
        }
      }
    }
    cutLineRemnants();
    // Ink explained by the earlier recognisers.
    cv::Mat known = cv::Mat::zeros(repaired_.size(), CV_8UC1);
    for (const auto& b : occupied_) known(detail::clip(b, known.size())).setTo(255);
    for (const auto& c : clefs_.clefs) known(detail::clip(c.bounds, known.size())).setTo(255);
    // Suspect noteheads: without a stem, or only with short stems (a flat's
    // bowl and stem, a natural's centre and stroke, look like a short note).
    // Their ink (and that of their short stems) is examined both ways.
    std::map<SymbolId, std::vector<const Stem*>> stemsOf;
    for (const auto& a : stems_.associations) {
      for (const auto& st : stems_.stems) {
        if (st.id == a.stem) stemsOf[a.notehead].push_back(&st);
      }
    }
    std::set<SymbolId> suspectStems;
    cv::Mat suspects = cv::Mat::zeros(repaired_.size(), CV_8UC1);
    for (const auto& h : heads_.noteheads) {
      bool suspect = true;
      for (const Stem* st : stemsOf[h.id]) suspect = suspect && st->length < 2.6 && st->noteheads.size() == 1;
      if (!suspect) continue;
      suspects_.push_back(&h);
      for (const Stem* st : stemsOf[h.id]) suspectStems.insert(st->id);
      cv::ellipse(suspects, cv::Point(static_cast<int>(std::lround(h.center.x)), static_cast<int>(std::lround(h.center.y))),
                  cv::Size(h.bounds.width / 2 + 1, h.bounds.height / 2 + 1), 0, 0, 360, 255, cv::FILLED);
    }
    for (const auto& st : stems_.stems) {
      const cv::Rect r(st.bounds.x - 1, st.bounds.y, st.bounds.width + 2, st.bounds.height);
      if (suspectStems.contains(st.id)) {
        suspects(detail::clip(r, suspects.size())).setTo(255);
        suspectStems_.push_back(&st);
      } else {
        known(detail::clip(r, known.size())).setTo(255);
      }
    }
    withHeads_ = repaired_ & ~known;
    for (const auto& h : heads_.noteheads) {
      if (std::find(suspects_.begin(), suspects_.end(), &h) != suspects_.end()) continue;
      cv::ellipse(known, cv::Point(static_cast<int>(std::lround(h.center.x)), static_cast<int>(std::lround(h.center.y))),
                  cv::Size(h.bounds.width / 2 + 1, h.bounds.height / 2 + 1), 0, 0, 360, 255, cv::FILLED);
    }
    availableSuspects_ = repaired_ & ~known;
    availableAll_ = availableSuspects_ & ~suspects;
    healed_ = healed;
  }

  // --- candidates -------------------------------------------------------------------

  /// Components of `image`, with nearby fragments of the same glyph grouped.
  void collect(const cv::Mat& image, const std::string& source, const std::vector<const Notehead*>& needHead,
               AccidentalRecognitionResult& result, std::vector<Glyph>& out) {
    cv::Mat labels, stats, centroids;
    const int n = cv::connectedComponentsWithStats(image, labels, stats, centroids, 8, CV_32S);
    struct Part {
      cv::Rect box;
      std::vector<int> labels;
    };
    std::vector<Part> parts;
    const int minArea = std::max(3, static_cast<int>(0.02 * d_ * d_));
    for (int i = 1; i < n; ++i) {
      if (stats.at<int>(i, cv::CC_STAT_AREA) < minArea) continue;
      const cv::Rect box(stats.at<int>(i, cv::CC_STAT_LEFT), stats.at<int>(i, cv::CC_STAT_TOP),
                         stats.at<int>(i, cv::CC_STAT_WIDTH), stats.at<int>(i, cv::CC_STAT_HEIGHT));
      if (box.height > cfg_.max_height * d_ * 1.6 || box.width > cfg_.max_width * d_ * 1.6) continue;
      parts.push_back({box, {i}});
    }
    // Group fragments (a glyph cut by staff removal or broken by scanning)
    // when their union keeps a plausible size.
    // Sweep over the parts sorted by left edge: a merge keeps the left edge
    // of the earlier part, so the order stays valid; passes repeat until
    // nothing merges (a grown part may reach new neighbours).
    const int gap = std::max(1, static_cast<int>(std::lround(0.12 * d_)));
    std::sort(parts.begin(), parts.end(), [](const Part& a, const Part& b) { return a.box.x < b.box.x; });
    bool merged = true;
    while (merged) {
      merged = false;
      for (std::size_t a = 0; a < parts.size(); ++a) {
        for (std::size_t b = a + 1; b < parts.size();) {
          if (parts[b].box.x > parts[a].box.x + parts[a].box.width + gap) break;
          const cv::Rect ea(parts[a].box.x - gap, parts[a].box.y - gap, parts[a].box.width + 2 * gap,
                            parts[a].box.height + 2 * gap);
          const cv::Rect u = parts[a].box | parts[b].box;
          // Only fragments: at least one part must be small.
          const cv::Rect& small = parts[a].box.area() < parts[b].box.area() ? parts[a].box : parts[b].box;
          if ((ea & parts[b].box).area() <= 0 || u.width > 1.75 * d_ || u.height > 3.6 * d_ ||
              (small.height > 1.6 * d_ && small.width > 0.5 * d_)) {
            ++b;
            continue;
          }
          parts[a].box = u;
          parts[a].labels.insert(parts[a].labels.end(), parts[b].labels.begin(), parts[b].labels.end());
          parts.erase(parts.begin() + static_cast<std::ptrdiff_t>(b));
          merged = true;
        }
      }
    }
    for (const Part& p : parts) {
      const cv::Point2d centre = detail::rectCenter(p.box);
      const int si = nearestStaff(in_.staves, centre, cfg_.max_staff_distance);
      if (si < 0) continue;
      const double d = in_.staves.staves[static_cast<std::size_t>(si)].interlineAt(centre.x);
      const double w = p.box.width / d, h = p.box.height / d;
      if (h < cfg_.min_height || h > cfg_.max_height || w < cfg_.min_width || w > cfg_.max_width) continue;
      {
        // Nothing but the clef (and the brace before it) lies within three
        // interlines of the staff start: no accidental precedes the clef.
        const Staff& st = in_.staves.staves[static_cast<std::size_t>(si)];
        if (p.box.br().x < st.geometry.left + 3.0 * d) continue;
      }
      if (hangsFromStem(p.box, d)) {
        AccidentalCandidate c;
        c.bounds = p.box;
        c.staff_index = si;
        c.width = w;
        c.height = h;
        c.source = source;
        c.rejection = "attached to a stem's free end (flag)";
        result.candidates.push_back(c);
        continue;
      }
      std::vector<SymbolId> inside;
      if (!needHead.empty()) {
        for (const Notehead* hd : needHead) {
          if (p.box.contains(cv::Point(static_cast<int>(hd->center.x), static_cast<int>(hd->center.y)))) {
            inside.push_back(hd->id);
          }
        }
        // Only glyphs larger than the heads they contain are of interest here.
        if (inside.empty()) continue;
      }
      cv::Mat mask = cv::Mat::zeros(p.box.size(), CV_8UC1);
      for (int l : p.labels) mask |= (labels(p.box) == l);
      Glyph g;
      g.box = p.box;
      g.mask = mask;
      g.staff = si;
      g.d = d;
      g.source = source;
      g.heads_inside = std::move(inside);
      g.cls = classifyAccidentalGlyph(g.mask, d, cfg_.template_weight);
      {
        // Staff line remnants sticking out at the glyph's sides widen it.
        // Without them the glyph is classified again; the better reading
        // wins (a bowl touching a line may look like a remnant too).
        const cv::Rect core = withoutLineStubs(mask, p.box.tl(), in_.staves.staves[static_cast<std::size_t>(si)], d);
        if (core.size() != mask.size()) {
          cv::Mat trimmed = mask(core).clone();
          auto cls = classifyAccidentalGlyph(trimmed, d, cfg_.template_weight);
          if (cls.score > g.cls.score) {
            g.mask = std::move(trimmed);
            g.box = core + p.box.tl();
            g.cls = std::move(cls);
          }
        }
      }
      AccidentalCandidate c;
      c.bounds = g.box;
      c.staff_index = si;
      c.width = g.box.width / d;
      c.height = g.box.height / d;
      c.strokes = g.cls.strokes;
      c.holes = g.cls.holes;
      c.scores = g.cls.scores;
      c.structural = g.cls.structural;
      c.templates = g.cls.templates;
      c.score = g.cls.score;
      c.best = g.cls.type;
      c.source = source;
      if (g.cls.score < cfg_.min_confidence) {
        c.rejection = "low confidence";
      } else if (!g.heads_inside.empty() && g.cls.score < std::max(0.6, cfg_.min_confidence)) {
        c.rejection = "contains a notehead and is not clearly an accidental";
      }
      c.accepted = c.rejection.empty();
      result.candidates.push_back(c);
      if (c.accepted) {
        out.push_back(std::move(g));
      }
    }
  }

  /// The part of `mask` (whose top-left corner is at `origin` on the page)
  /// without thin pieces of staff line at its left and right sides: columns
  /// whose only ink is a line-thick run centred on one of the staff's lines
  /// (ledger positions included). Real glyph columns hold more ink or ink
  /// away from the lines, so trimming stops there.
  static cv::Rect withoutLineStubs(const cv::Mat& mask, cv::Point origin, const Staff& staff, double d) {
    const cv::Rect all(0, 0, mask.cols, mask.rows);
    double thickness = 0;
    for (const auto& l : staff.lines) thickness = std::max(thickness, l.thickness);
    if (thickness <= 0) thickness = std::max(1.0, staff.geometry.line_thickness);
    const int thin = static_cast<int>(std::ceil(thickness + 2.0));
    auto onLine = [&](int x, double yc) {
      const double px = origin.x + x;
      for (int step = -12; step <= 20; step += 2) {  // lines and ledger lines
        if (std::abs(staff.yForStep(step, px) - (origin.y + yc)) <= 0.5 * thickness + 1.5) return true;
      }
      return false;
    };
    auto stub = [&](int x) {
      int first = -1, last = -1, runs = 0;
      for (int y = 0; y < mask.rows; ++y) {
        if (!mask.at<unsigned char>(y, x)) continue;
        if (last != y - 1) ++runs;
        if (first < 0) first = y;
        last = y;
      }
      return runs == 1 && last - first + 1 <= thin && onLine(x, 0.5 * (first + last));
    };
    const int maxTrim = static_cast<int>(0.5 * d);
    int left = 0, right = mask.cols - 1;
    while (left < right && left < maxTrim && stub(left)) ++left;
    while (right > left && mask.cols - 1 - right < maxTrim && stub(right)) --right;
    if (left == 0 && right == mask.cols - 1) return all;
    if (right - left + 1 < std::max(2, static_cast<int>(0.25 * d))) return all;
    const cv::Rect cols(left, 0, right - left + 1, mask.rows);
    std::vector<cv::Point> inner;
    cv::findNonZero(mask(cols), inner);
    return inner.empty() ? all : cv::boundingRect(inner) + cols.tl();
  }

  /// Ink starting right of a stem near its free end: an undetected flag.
  bool hangsFromStem(const cv::Rect& box, double d) const {
    for (const auto& st : stems_.stems) {
      if (std::find(suspectStems_.begin(), suspectStems_.end(), &st) != suspectStems_.end()) continue;
      const double stemRight = st.bounds.x + st.bounds.width;
      if (box.x < stemRight - 0.15 * d || box.x > stemRight + 0.35 * d) continue;
      const double fy = st.free_end.y;
      const bool up = st.free_end.y < st.head_end.y;
      // The flag starts at the free end and runs towards the head.
      const double near = up ? box.y - fy : fy - (box.y + box.height);
      if (near > -0.6 * d && near < 0.5 * d) return true;
    }
    return false;
  }

  /// Accidentals touching noteheads (tight engraving; on degraded scans the
  /// heads may be undetected, or their erased ellipse leaves a fringe that
  /// joins the accidental). Components of the image with the heads kept that
  /// are too large for an accidental or contain a notehead centre have their
  /// filled notehead-sized blobs removed by a morphological opening
  /// (accidental strokes are thinner than the structuring element), and the
  /// remainder is examined again.
  void collectFromOversized(AccidentalRecognitionResult& result, std::vector<Glyph>& glyphs) {
    cv::Mat labels, stats, centroids;
    const int n = cv::connectedComponentsWithStats(withHeads_, labels, stats, centroids, 8, CV_32S);
    std::vector<unsigned char> holdsHead(static_cast<std::size_t>(n), 0);
    for (const auto& h : heads_.noteheads) {
      const cv::Point c(static_cast<int>(std::lround(h.center.x)), static_cast<int>(std::lround(h.center.y)));
      if (c.x < 0 || c.y < 0 || c.x >= labels.cols || c.y >= labels.rows) continue;
      const int l = labels.at<int>(c);
      if (l > 0) holdsHead[static_cast<std::size_t>(l)] = 1;
    }
    cv::Mat oversized = cv::Mat::zeros(withHeads_.size(), CV_8UC1);
    bool any = false;
    for (int i = 1; i < n; ++i) {
      const double w = stats.at<int>(i, cv::CC_STAT_WIDTH) / d_, h = stats.at<int>(i, cv::CC_STAT_HEIGHT) / d_;
      if (w <= cfg_.max_width && h <= cfg_.max_height && !holdsHead[static_cast<std::size_t>(i)]) continue;
      const cv::Rect box(stats.at<int>(i, cv::CC_STAT_LEFT), stats.at<int>(i, cv::CC_STAT_TOP),
                         stats.at<int>(i, cv::CC_STAT_WIDTH), stats.at<int>(i, cv::CC_STAT_HEIGHT));
      oversized(box) |= (labels(box) == i);
      any = true;
    }
    if (!any) return;
    const int kw = std::max(3, static_cast<int>(std::lround(0.62 * d_)));
    const int kh = std::max(3, static_cast<int>(std::lround(0.45 * d_)));
    cv::Mat blobs;
    cv::morphologyEx(oversized, blobs, cv::MORPH_OPEN, cv::getStructuringElement(cv::MORPH_ELLIPSE, {kw, kh}));
    {
      // Only blobs as wide as a notehead: the filled centre of a blurred
      // natural or sharp survives the opening too, but is narrower.
      cv::Mat bl, bs, bc;
      const int bn = cv::connectedComponentsWithStats(blobs, bl, bs, bc, 8, CV_32S);
      for (int i = 1; i < bn; ++i) {
        if (bs.at<int>(i, cv::CC_STAT_WIDTH) >= 0.95 * d_) continue;
        const cv::Rect b(bs.at<int>(i, cv::CC_STAT_LEFT), bs.at<int>(i, cv::CC_STAT_TOP), bs.at<int>(i, cv::CC_STAT_WIDTH),
                         bs.at<int>(i, cv::CC_STAT_HEIGHT));
        blobs(b).setTo(0, bl(b) == i);
      }
    }
    cv::dilate(blobs, blobs, cv::getStructuringElement(cv::MORPH_RECT, {3, 3}));
    const cv::Mat rest = oversized & ~blobs;
    std::vector<Glyph> extra;
    collect(rest, "split_from_noteheads", {}, result, extra);
    for (auto& g : extra) {
      // A stem left over between removed heads is not an accidental: the
      // classifier rejects single strokes, but stem stubs with a piece of
      // head can pass, so a stricter threshold applies here.
      if (g.cls.score < std::max(0.6, cfg_.min_confidence)) continue;
      glyphs.push_back(std::move(g));
    }
  }

  /// Glyphs that include stemless noteheads (a flat's bowl, a natural's
  /// centre or a sharp's centre detected as a head).
  void collectWithSuspects(AccidentalRecognitionResult& result, std::vector<Glyph>& glyphs) {
    if (suspects_.empty()) return;
    std::vector<Glyph> extra;
    collect(availableSuspects_, "repaired_with_heads", suspects_, result, extra);
    for (auto& g : extra) {
      // Larger than the heads: at least 1.6 head heights tall.
      double headH = 0;
      for (const Notehead* h : suspects_) {
        for (const auto& id : g.heads_inside) {
          if (h->id == id) headH = std::max(headH, static_cast<double>(h->bounds.height));
        }
      }
      if (g.box.height < 1.6 * headH && g.cls.type != AccidentalType::kDoubleSharp) continue;
      glyphs.push_back(std::move(g));
    }
  }

  /// One glyph per place: overlapping detections keep the best score.
  static void deduplicate(std::vector<Glyph>& glyphs) {
    std::sort(glyphs.begin(), glyphs.end(), [](const Glyph& a, const Glyph& b) { return a.cls.score > b.cls.score; });
    std::vector<Glyph> kept;
    for (auto& g : glyphs) {
      bool dup = false;
      for (const auto& k : kept) {
        const double inter = (g.box & k.box).area();
        if (inter > 0.3 * std::min(g.box.area(), k.box.area())) dup = true;
      }
      if (!dup) kept.push_back(std::move(g));
    }
    glyphs = std::move(kept);
  }

  Accidental toAccidental(const Glyph& g, AccidentalRecognitionResult& result) const {
    Accidental a;
    a.page_index = in_.page_index;
    a.staff_index = g.staff;
    a.bounds = g.box;
    a.center = detail::rectCenter(g.box);
    a.type = g.cls.type;
    a.reference = {g.box.x + g.cls.reference.x, g.box.y + g.cls.reference.y};
    a.confidence = clampConfidence(g.cls.score);
    const Staff& staff = in_.staves.staves[static_cast<std::size_t>(g.staff)];
    a.staff_step = staff.stepAt(a.reference.y, a.reference.x);
    // Alternatives: every other class with a meaningful score.
    std::vector<std::pair<double, AccidentalType>> ranked;
    for (int k = 0; k < kClassCount; ++k) ranked.emplace_back(g.cls.scores[static_cast<std::size_t>(k)], kAccidentalClasses[static_cast<std::size_t>(k)]);
    std::sort(ranked.begin(), ranked.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
    for (std::size_t k = 1; k < ranked.size(); ++k) {
      if (ranked[k].first >= 0.2) a.alternatives.push_back({std::string(toString(ranked[k].second)), clampConfidence(ranked[k].first)});
    }
    if (ranked.size() > 1 && ranked[0].first - ranked[1].first < cfg_.ambiguity_margin) {
      a.status = RecognitionStatus::kAmbiguous;
      a.warnings.push_back("classification ambiguous with " + std::string(toString(ranked[1].second)));
    }
    if (!g.heads_inside.empty()) {
      for (const auto& id : g.heads_inside) result.noteheads_inside.push_back(id);
      a.warnings.push_back("contained " + std::to_string(g.heads_inside.size()) +
                           " notehead detection(s), removed as part of the accidental");
    }
    // A glyph touching the staff-removed image's other ink is likely merged.
    return a;
  }

  // --- parentheses (courtesy accidentals) ---------------------------------------------

  void parentheses(std::vector<Accidental>& accs) const {
    cv::Mat labels, stats, centroids;
    const int n = cv::connectedComponentsWithStats(availableAll_, labels, stats, centroids, 8, CV_32S);
    for (auto& a : accs) {
      const double d = in_.staves.staves[static_cast<std::size_t>(a.staff_index)].interlineAt(a.center.x);
      bool left = false, right = false;
      for (int i = 1; i < n; ++i) {
        const cv::Rect b(stats.at<int>(i, cv::CC_STAT_LEFT), stats.at<int>(i, cv::CC_STAT_TOP),
                         stats.at<int>(i, cv::CC_STAT_WIDTH), stats.at<int>(i, cv::CC_STAT_HEIGHT));
        if (b.width > 0.5 * d || b.height < 0.55 * a.bounds.height || b.height > 1.6 * a.bounds.height) continue;
        const int overlapY = std::min(b.br().y, a.bounds.br().y) - std::max(b.y, a.bounds.y);
        if (overlapY < 0.5 * b.height) continue;
        const double gapLeft = (a.bounds.x - b.br().x) / d, gapRight = (b.x - a.bounds.br().x) / d;
        // Curvature: the middle rows bulge outwards.
        const cv::Mat m = labels(b) == i;
        auto extreme = [&](int y, bool leftmost) {
          const auto* row = m.ptr<unsigned char>(y);
          int pos = -1;
          for (int x = 0; x < m.cols; ++x) {
            if (row[x] && (pos < 0 || !leftmost)) pos = x;
            if (row[x] && leftmost) break;
          }
          return pos;
        };
        const int mid = m.rows / 2, top = m.rows / 8, bottom = m.rows - 1 - m.rows / 8;
        if (gapLeft >= -0.05 && gapLeft <= 0.6) {
          const int xm = extreme(mid, true), xt = extreme(top, true), xb = extreme(bottom, true);
          if (xm >= 0 && xt >= 0 && xb >= 0 && xm < std::min(xt, xb)) left = true;
        }
        if (gapRight >= -0.05 && gapRight <= 0.6) {
          const int xm = extreme(mid, false), xt = extreme(top, false), xb = extreme(bottom, false);
          if (xm >= 0 && xt >= 0 && xb >= 0 && xm > std::max(xt, xb)) right = true;
        }
      }
      if (left && right) {
        a.parenthesized = true;
        a.courtesy = true;
      }
    }
  }

  // --- key signature context ------------------------------------------------------------

  void keySignatures(std::vector<Accidental>& accs) const {
    std::map<int, std::vector<Accidental*>> byStaff;
    for (auto& a : accs) byStaff[a.staff_index].push_back(&a);
    for (auto& [si, list] : byStaff) {
      const Staff& staff = in_.staves.staves[static_cast<std::size_t>(si)];
      const double d = staff.interlineAt(staff.geometry.left + 4 * staff.geometry.interline);
      // The initial clef (if any) and where the key signature may start.
      double start = staff.geometry.left;
      ClefType clef = ClefType::kUnknown;
      for (const auto& c : clefs_.clefs) {
        if (c.staff_index != si || c.change) continue;
        if (c.bounds.x > staff.geometry.left + 6 * d) continue;
        start = std::max(start, static_cast<double>(c.bounds.br().x));
        clef = c.type;
      }
      std::sort(list.begin(), list.end(), [](const Accidental* a, const Accidental* b) { return a->bounds.x < b->bounds.x; });
      // Noteheads of this staff, left to right.
      std::vector<const Notehead*> heads;
      for (const auto& h : heads_.noteheads) {
        if (h.staff_index == si && !removedHead(h.id)) heads.push_back(&h);
      }
      auto headBetween = [&](double x0, double x1) {
        for (const auto* h : heads) {
          if (h->bounds.x >= x0 && h->bounds.x < x1) return true;
        }
        return false;
      };
      std::vector<Accidental*> group;
      for (Accidental* a : list) {
        if (group.empty()) {
          // Without a recognised clef, leave room for an undetected one
          // (a clef is about three interlines wide).
          const double reach = (clef == ClefType::kUnknown ? 3.5 : 0.0) + cfg_.key_signature_reach;
          if (a->bounds.x < start - 0.5 * d || a->bounds.x > start + reach * d) continue;
          if (headBetween(staff.geometry.left, a->bounds.x)) break;
          group.push_back(a);
          continue;
        }
        const Accidental* prev = group.back();
        if (a->bounds.x > prev->bounds.br().x + cfg_.key_signature_spacing * d) break;
        if (headBetween(prev->bounds.br().x, a->bounds.x)) break;
        if (group.size() >= 7) break;
        group.push_back(a);
      }
      if (group.empty()) continue;
      // Members of one type (sharps or flats; naturals for cancellations).
      const AccidentalType t = group.front()->type;
      std::size_t same = 0;
      while (same < group.size() && group[same]->type == t) ++same;
      group.resize(same);
      // The last member right before a note at its height is more likely a
      // local accidental of that note when the group is a single glyph.
      auto localBefore = [&](const Accidental* a) {
        for (const auto* h : heads) {
          double gap = 0, dy = 0;
          const double s = accidentalHeadScore(a->type, a->bounds, h->bounds, h->center, d, cfg_, &gap, &dy);
          if (s > 0.3 && gap < 1.1) return true;
        }
        return false;
      };
      double pattern = 0.0;
      if (t == AccidentalType::kSharp || t == AccidentalType::kFlat) {
        const auto& ref = t == AccidentalType::kSharp ? kSharpSteps : kFlatSteps;
        std::vector<int> shifts;
        if (clef != ClefType::kUnknown) shifts.push_back(clefShift(clef));
        else shifts = {0, 2, 1, -1};
        auto fits = [&](std::size_t k, int shift) {
          const double step = group[k]->staff_step;
          // Same pitch class an octave apart is also accepted.
          const double e = ref[k] + shift;
          return std::abs(step - e) < 0.6 || std::abs(step - (e + 7)) < 0.6 || std::abs(step - (e - 7)) < 0.6;
        };
        int bestShift = shifts.front();
        for (int shift : shifts) {
          int matched = 0;
          for (std::size_t k = 0; k < group.size(); ++k) matched += fits(k, shift) ? 1 : 0;
          const double p = matched / static_cast<double>(group.size());
          if (p > pattern) {
            pattern = p;
            bestShift = shift;
          }
        }
        // Trailing glyphs off the pattern with a note right after them are
        // local accidentals of that note (e.g. the first note of the staff).
        while (group.size() > 1 && !fits(group.size() - 1, bestShift) && localBefore(group.back())) group.pop_back();
        int matched = 0;
        for (std::size_t k = 0; k < group.size(); ++k) matched += fits(k, bestShift) ? 1 : 0;
        pattern = matched / static_cast<double>(group.size());
      } else if (t == AccidentalType::kNatural) {
        pattern = group.size() >= 2 ? 0.7 : 0.3;
      }
      const double sizeEvidence = group.size() >= 3 ? 1.0 : group.size() == 2 ? 0.85 : 0.6;
      const double score = std::clamp(0.35 + 0.4 * pattern + 0.25 * sizeEvidence - (group.size() == 1 && localBefore(group[0]) ? 0.45 : 0.0), 0.0, 1.0);
      for (Accidental* a : group) {
        a->key_signature_score = score;
        if (score >= 0.6) {
          a->context = AccidentalContext::kKeySignature;
        } else if (score >= 0.45) {
          a->context = AccidentalContext::kUnknown;
          a->warnings.push_back("may belong to a key signature (pattern match " +
                                std::to_string(static_cast<int>(std::lround(100 * pattern))) + "%)");
        }
      }
    }
  }

  bool removedHead(const SymbolId& id) const { return removed_.contains(id); }

  // --- notehead association ---------------------------------------------------------------

  void associate(AccidentalRecognitionResult& result) {
    for (const auto& id : result.noteheads_inside) removed_.insert(id);
    struct Pair {
      double score;
      std::size_t a;
      const Notehead* h;
      double gap, dy;
    };
    std::vector<Pair> pairs;
    for (std::size_t i = 0; i < result.accidentals.size(); ++i) {
      const Accidental& a = result.accidentals[i];
      if (a.context == AccidentalContext::kKeySignature || a.type == AccidentalType::kUnknown) continue;
      const double d = in_.staves.staves[static_cast<std::size_t>(a.staff_index)].interlineAt(a.center.x);
      for (const auto& h : heads_.noteheads) {
        if (removedHead(h.id)) continue;
        double gap = 0, dy = 0;
        // The measured reference point (bowl of a flat) is more precise
        // than the box-derived one.
        double s = accidentalHeadScore(a.type, a.bounds, h.bounds, h.center, d, cfg_, &gap, &dy);
        if (s <= 0) continue;
        dy = std::abs(a.reference.y - h.center.y) / d;
        if (dy > cfg_.max_association_dy) continue;
        // In a chord, accidentals of other notes may stand between this one
        // and its head (staggered columns): their widths do not count as
        // distance.
        double between = 0;
        for (const auto& o : result.accidentals) {
          if (&o == &a || o.context == AccidentalContext::kKeySignature) continue;
          if (o.bounds.x < a.bounds.br().x - 0.2 * d || o.bounds.br().x > h.bounds.x + 0.2 * d) continue;
          if (std::abs(o.center.y - h.center.y) > 4.0 * d) continue;
          between += o.bounds.width / d + 0.15;
        }
        const double effective = std::max(0.0, gap - between);
        s = std::clamp(bell(dy, 0.0, 0.17) *
                           (effective <= 0.35 ? bell(effective, 0.2, 0.35) : bell(effective, 0.35, 1.1)),
                       0.0, 1.0);
        // Another head at this height between the accidental and h takes it.
        bool blocked = false;
        for (const auto& o : heads_.noteheads) {
          if (&o == &h || removedHead(o.id)) continue;
          if (o.bounds.x >= a.bounds.br().x - 0.2 * d && o.bounds.br().x <= h.bounds.x + 0.1 * d &&
              std::abs(o.center.y - h.center.y) < 0.5 * d) {
            blocked = true;
          }
        }
        if (blocked) continue;
        pairs.push_back({s, i, &h, gap, dy});
      }
    }
    std::sort(pairs.begin(), pairs.end(), [](const Pair& p, const Pair& q) { return p.score > q.score; });
    std::vector<int> best(result.accidentals.size(), -1);
    std::set<SymbolId> taken;
    for (std::size_t k = 0; k < pairs.size(); ++k) {
      const Pair& p = pairs[k];
      if (best[p.a] >= 0 || taken.contains(p.h->id) || p.score < 0.15) continue;
      best[p.a] = static_cast<int>(k);
      taken.insert(p.h->id);
    }
    for (std::size_t i = 0; i < result.accidentals.size(); ++i) {
      Accidental& a = result.accidentals[i];
      if (a.context == AccidentalContext::kKeySignature) continue;
      if (best[i] < 0) {
        if (a.context == AccidentalContext::kLocal) a.warnings.push_back("no notehead found to the right at the same height");
        continue;
      }
      const Pair& b = pairs[static_cast<std::size_t>(best[i])];
      std::vector<const Pair*> alternatives;
      for (const auto& p : pairs) {
        if (p.a != i || p.h == b.h || p.score < cfg_.association_ambiguity * b.score) continue;
        // Heads taken by another accidental are not alternatives.
        bool other = false;
        for (std::size_t j = 0; j < result.accidentals.size(); ++j) {
          if (j != i && best[j] >= 0 && pairs[static_cast<std::size_t>(best[j])].h == p.h) other = true;
        }
        if (!other) alternatives.push_back(&p);
      }
      const bool ambiguous = !alternatives.empty();
      result.associations.push_back({a.id, b.h->id, clampConfidence(b.score), ambiguous, b.gap, b.dy});
      for (const Pair* p : alternatives) {
        result.associations.push_back({a.id, p->h->id, clampConfidence(p->score), true, p->gap, p->dy});
      }
      if (ambiguous) a.warnings.push_back("association ambiguous: several noteheads fit");
      if (a.context == AccidentalContext::kUnknown && !ambiguous && b.score > 0.5) {
        // A clear note right after it: a local accidental after all.
        a.context = AccidentalContext::kLocal;
      }
    }
  }

  const AccidentalRecognitionConfig& cfg_;
  const RecognitionInput& in_;
  const NoteheadDetectionResult& heads_;
  const StemDetectionResult& stems_;
  const ClefRecognitionResult& clefs_;
  const std::vector<BoundingBox>& occupied_;
  double d_ = 20.0;
  cv::Mat healed_, repaired_, availableAll_, availableSuspects_, withHeads_;
  std::vector<const Notehead*> suspects_;
  std::vector<const Stem*> suspectStems_;
  std::set<SymbolId> removed_;
};

}  // namespace

Result<AccidentalRecognitionResult> AccidentalRecognizer::recognize(const RecognitionInput& input,
                                                                    const NoteheadDetectionResult& noteheads,
                                                                    const StemDetectionResult& stems,
                                                                    const ClefRecognitionResult& clefs,
                                                                    const std::vector<BoundingBox>& occupied) const {
  if (auto st = config_.validate(); !st) return st.error();
  if (auto st = input.validate(); !st) return st.error();
  const auto start = std::chrono::steady_clock::now();
  AccidentalRecognitionResult result;
  if (input.staves.staves.empty()) {
    result.warnings.push_back("no staves: accidental recognition skipped");
    return result;
  }
  try {
    result = Recognizer(config_, input, noteheads, stems, clefs, occupied).run();
  } catch (const cv::Exception& e) {
    return makeError(ErrorCode::kProcessingFailed, std::string("accidental recognition failed: ") + e.what());
  }
  std::size_t ambiguous = 0, unassociated = 0, key = 0;
  std::set<SymbolId> linked;
  for (const auto& a : result.associations) linked.insert(a.accidental);
  for (const auto& a : result.accidentals) {
    if (a.status == RecognitionStatus::kAmbiguous) ++ambiguous;
    if (a.context == AccidentalContext::kKeySignature) ++key;
    else if (!linked.contains(a.id)) ++unassociated;
  }
  if (ambiguous > 0) result.warnings.push_back(std::to_string(ambiguous) + " accidental(s) with an ambiguous class");
  if (unassociated > 0) result.warnings.push_back(std::to_string(unassociated) + " local accidental(s) without a notehead");
  result.elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  NAVASYNC_LOG(kDebug, "accidental", result.accidentals.size() << " accidentals (" << key << " key signature), "
                                                               << result.associations.size() << " associations, "
                                                               << result.candidates.size() << " candidates");
  return result;
}

}  // namespace navasync
