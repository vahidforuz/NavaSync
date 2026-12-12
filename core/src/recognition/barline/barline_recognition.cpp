#include "navasync/recognition/barline/barline_recognition.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <numeric>
#include <set>

#include <opencv2/imgproc.hpp>

#include "navasync/common/logging.hpp"
#include "recognition/detail/shape_utils.hpp"

namespace navasync {

// --- names ----------------------------------------------------------------------

std::string_view toString(BarlineType type) noexcept {
  switch (type) {
    case BarlineType::kSingle: return "single";
    case BarlineType::kDouble: return "double";
    case BarlineType::kFinal: return "final";
    case BarlineType::kStartRepeat: return "start_repeat";
    case BarlineType::kEndRepeat: return "end_repeat";
    case BarlineType::kEndStartRepeat: return "end_start_repeat";
    case BarlineType::kUnknown: break;
  }
  return "unknown";
}

bool parseBarlineType(std::string_view name, BarlineType& type) {
  for (int t = 0; t <= static_cast<int>(BarlineType::kEndStartRepeat); ++t) {
    if (toString(static_cast<BarlineType>(t)) == name) {
      type = static_cast<BarlineType>(t);
      return true;
    }
  }
  return false;
}

std::vector<BarlineType> barlineTypes() {
  return {BarlineType::kSingle,      BarlineType::kDouble,    BarlineType::kFinal,
          BarlineType::kStartRepeat, BarlineType::kEndRepeat, BarlineType::kEndStartRepeat};
}

bool isRepeatBarline(BarlineType t) noexcept {
  return t == BarlineType::kStartRepeat || t == BarlineType::kEndRepeat || t == BarlineType::kEndStartRepeat;
}
bool barlineHasDotsLeft(BarlineType t) noexcept {
  return t == BarlineType::kEndRepeat || t == BarlineType::kEndStartRepeat;
}
bool barlineHasDotsRight(BarlineType t) noexcept {
  return t == BarlineType::kStartRepeat || t == BarlineType::kEndStartRepeat;
}

Status BarlineRecognitionConfig::validate() const {
  auto bad = [](const std::string& m) { return makeError(ErrorCode::kInvalidArgument, "barline: " + m); };
  if (!(min_coverage > 0 && min_coverage <= 1)) return bad("min_coverage must be in (0, 1]");
  if (!(end_tolerance > 0 && end_tolerance <= 3)) return bad("end_tolerance must be in (0, 3]");
  if (!(max_gap >= 0 && max_gap <= 2)) return bad("max_gap must be in [0, 2]");
  if (!(max_line_width > 0 && max_line_width <= 3)) return bad("max_line_width must be in (0, 3]");
  if (!(group_gap > 0 && group_gap <= 4)) return bad("group_gap must be in (0, 4]");
  if (!(heavy_ratio >= 1)) return bad("heavy_ratio must be >= 1");
  if (!(min_heavy_width >= 0)) return bad("min_heavy_width must be >= 0");
  if (!(dot_min_size > 0 && dot_max_size > dot_min_size)) return bad("need 0 < dot_min_size < dot_max_size");
  if (!(dot_max_distance > 0)) return bad("dot_max_distance must be > 0");
  if (!(dot_step_tolerance > 0 && dot_step_tolerance < 2)) return bad("dot_step_tolerance must be in (0, 2)");
  if (!(side_margin >= 0)) return bad("side_margin must be >= 0");
  if (!(min_confidence >= 0 && min_confidence <= 1)) return bad("min_confidence must be in [0, 1]");
  if (!(ambiguity_margin >= 0 && ambiguity_margin <= 1)) return bad("ambiguity_margin must be in [0, 1]");
  return okStatus();
}

// --- context ----------------------------------------------------------------------

BarlineContext barlineContextOf(const SymbolGraph& graph) {
  BarlineContext c;
  for (const auto& s : graph.symbols()) {
    BarlineContext::Item it{s.id, s.bounds, s.center, s.confidence, s.verified, s.origin == SymbolOrigin::kManual};
    switch (s.type) {
      case SymbolType::kNotehead: c.noteheads.push_back(it); break;
      case SymbolType::kStem: c.stems.push_back(it); break;
      case SymbolType::kClef: c.clefs.push_back(it); break;
      case SymbolType::kAccidental: c.accidentals.push_back(it); break;
      case SymbolType::kRest: c.rests.push_back(it); break;
      case SymbolType::kBarline: c.barlines.push_back(it); break;
      default: break;
    }
  }
  return c;
}

namespace {

using detail::ramp;

bool ink(const cv::Mat& m, int x, int y) {
  return x >= 0 && y >= 0 && x < m.cols && y < m.rows && m.at<unsigned char>(y, x) != 0;
}

/// Rows of staff `st` that lie in its four spaces at column x (staff lines
/// excluded), so that coverage does not depend on the lines themselves.
std::vector<int> spaceRows(const Staff& st, double x, int rows) {
  std::vector<int> out;
  const double half = std::max(1.0, st.geometry.line_thickness) / 2.0 + 1.0;
  for (int k = 0; k + 1 < Staff::kLineCount; ++k) {
    const double a = st.lines[static_cast<std::size_t>(k)].yAt(x) + half;
    const double b = st.lines[static_cast<std::size_t>(k + 1)].yAt(x) - half;
    for (int y = static_cast<int>(std::ceil(a)); y <= static_cast<int>(std::floor(b)); ++y) {
      if (y >= 0 && y < rows) out.push_back(y);
    }
  }
  return out;
}

double topLineY(const Staff& st, double x) { return st.lines[0].yAt(x); }
double bottomLineY(const Staff& st, double x) { return st.lines[Staff::kLineCount - 1].yAt(x); }

/// A line stroke found on one staff.
struct Stroke {
  int staff = -1;
  int x0 = 0, x1 = 0;  // inclusive column range of full columns
  double xc = 0.0;
  double width = 0.0;
  double coverage = 0.0;
  int top = 0, bottom = 0;
  int first = -1, last = -1;  // staves covered
  double top_offset = 0.0, bottom_offset = 0.0;
  bool accepted = false;
  bool stem_conflict = false;
  bool ambiguous = false;
  bool interrupted = false;  // joined from pieces on adjacent staves
  std::string rejection;
  std::vector<SymbolId> conflicts;
  double score = 0.0;
};

/// Traces a vertical stroke in the column band [x0, x1] from row `y`
/// upwards (dir -1) or downwards (+1); a row belongs to it when at least
/// half of the band (min 1 px) is inked (one pixel of slack on either side);
/// gaps up to `gap` rows are bridged.
int trace(const cv::Mat& m, int x0, int x1, int y, int dir, int gap) {
  const int need = std::max(1, (x1 - x0 + 1 + 1) / 2);
  // A pixel of slack on either side: edges of thin lines on noisy scans
  // wander by a pixel.
  auto rowInk = [&](int yy) {
    int n = 0, wide = 0;
    for (int x = x0; x <= x1; ++x) n += ink(m, x, yy) ? 1 : 0;
    for (int x = x0 - 1; x <= x1 + 1; ++x) wide += ink(m, x, yy) ? 1 : 0;
    return n >= need || wide >= std::max(need, x1 - x0 + 1);
  };
  int last = y;
  int blank = 0;
  for (int yy = y + dir; yy >= 0 && yy < m.rows; yy += dir) {
    if (rowInk(yy)) {
      last = yy;
      blank = 0;
    } else if (++blank > gap) {
      break;
    }
  }
  return last;
}

/// Width of the stroke at column xc: median of horizontal ink runs through
/// it over the given rows.
double strokeWidth(const cv::Mat& m, int xc, const std::vector<int>& rows) {
  std::vector<int> w;
  for (int y : rows) {
    if (!ink(m, xc, y)) continue;
    int l = xc, r = xc;
    while (ink(m, l - 1, y)) --l;
    while (ink(m, r + 1, y)) ++r;
    w.push_back(r - l + 1);
  }
  if (w.empty()) return 0.0;
  std::nth_element(w.begin(), w.begin() + static_cast<std::ptrdiff_t>(w.size() / 2), w.end());
  return w[w.size() / 2];
}

/// Share of `rows` with ink `probe` pixels outside the stroke edges [xl, xr]
/// (either side): high when the stroke is part of a larger glyph (a clef's
/// spine, an accidental) rather than a free-standing line.
double sideInk(const cv::Mat& m, double xl, double xr, int probe, const std::vector<int>& rows, bool left = true,
               bool right = true) {
  if (rows.empty()) return 0.0;
  const int a = static_cast<int>(std::floor(xl)) - probe, b = static_cast<int>(std::ceil(xr)) + probe;
  int n = 0;
  for (int y : rows) n += ((left && ink(m, a, y)) || (right && ink(m, b, y))) ? 1 : 0;
  return n / static_cast<double>(rows.size());
}

/// Ink attached to one end of a stroke: in the rows within `reach` of the
/// end, the longest horizontal run of ink leaving the stroke sideways
/// (staff-free image). A notehead or a beam at a stem's end gives a run of
/// at least half an interline over several rows; a barline ends free at the
/// staff line.
int attachedRows(const cv::Mat& m, double xl, double xr, int end, int dir, int reach, int minRun,
                 const std::function<bool(int)>& onLine, bool useLeft = true, bool useRight = true) {
  const int a = static_cast<int>(std::floor(xl)), b = static_cast<int>(std::ceil(xr));
  int rows = 0;
  for (int k = 0; k <= reach; ++k) {
    const int y = end - dir * k;  // into the stroke from its end...
    for (int yy : {y, end + dir * k}) {  // ...and just beyond it
      // Rows of a staff line do not count: removal leaves stubs where the
      // lines meet a barline.
      if (yy < 0 || yy >= m.rows || onLine(yy)) continue;
      int left = 0, right = 0;
      for (int x = a - 1; useLeft && x >= 0 && ink(m, x, yy); --x) ++left;
      for (int x = b + 1; useRight && x < m.cols && ink(m, x, yy); ++x) ++right;
      if (std::max(left, right) >= minRun) {
        ++rows;
        break;
      }
    }
  }
  return rows;
}

/// Share of the five lines of `st` that run into the stroke [xl, xr]: on
/// the line's row (±1), a span of `span` pixels beside the stroke (left or
/// right) is inked for at least 80 %. Staff lines meet every barline (on
/// both sides inside the system, on the right at its start, on the left at
/// its end); a brace or bracket stands apart from them.
double lineContact(const cv::Mat& m, const Staff& st, double xl, double xr, int span) {
  int touched = 0;
  for (const auto& line : st.lines) {
    const int y0 = static_cast<int>(std::lround(line.yAt((xl + xr) / 2.0)));
    bool hit = false;
    for (int y = y0 - 1; y <= y0 + 1 && !hit; ++y) {
      for (int side : {-1, +1}) {
        const int from = side < 0 ? static_cast<int>(std::floor(xl)) - 1 : static_cast<int>(std::ceil(xr)) + 1;
        int n = 0;
        for (int k = 0; k < span; ++k) n += ink(m, from + side * k, y) ? 1 : 0;
        hit = hit || n >= 0.8 * span;
      }
    }
    touched += hit ? 1 : 0;
  }
  return touched / 5.0;
}

/// How far the connected ink of a stroke reaches sideways near its ends:
/// the largest horizontal distance beyond [xl, xr] of the stroke's connected
/// component (staff-free image) in the rows within `reach` of either end.
/// A notehead (also an open one), a flag or a beam joined to a stem reaches
/// out by about an interline; a barline stands alone. Rows on staff lines
/// (stubs left by staff removal) are not measured.
double endReach(const cv::Mat& m, double xl, double xr, int top, int bottom, int reach, int span,
                const std::function<bool(int, int)>& onLine) {
  const int x0 = std::max(0, static_cast<int>(std::floor(xl)) - span);
  const int x1 = std::min(m.cols - 1, static_cast<int>(std::ceil(xr)) + span);
  const int y0 = std::max(0, top - reach), y1 = std::min(m.rows - 1, bottom + reach);
  if (x1 <= x0 || y1 <= y0) return 0.0;
  cv::Mat roi = m(cv::Rect(x0, y0, x1 - x0 + 1, y1 - y0 + 1)).clone();
  // The flood does not follow staff-line remnants: line bands are cleared
  // outside the stroke's own columns.
  {
    const int sl = static_cast<int>(std::floor(xl)) - x0 - 1, sr = static_cast<int>(std::ceil(xr)) - x0 + 1;
    for (int y = 0; y < roi.rows; ++y) {
      unsigned char* row = roi.ptr<unsigned char>(y);
      for (int x = 0; x < roi.cols; ++x) {
        if (row[x] != 0 && (x < sl || x > sr) && onLine(x + x0, y + y0)) row[x] = 0;
      }
    }
  }
  // Seeds: inked pixels of the stroke's own columns at both ends.
  const int cx = static_cast<int>(std::lround((xl + xr) / 2.0)) - x0;
  cv::Mat mask = cv::Mat::zeros(roi.rows + 2, roi.cols + 2, CV_8UC1);
  bool seeded = false;
  for (int y : {top - y0, bottom - y0, (top + bottom) / 2 - y0}) {
    for (int dy = -2; dy <= 2; ++dy) {
      const int yy = y + dy;
      if (yy < 0 || yy >= roi.rows || cx < 0 || cx >= roi.cols) continue;
      if (roi.at<unsigned char>(yy, cx) != 0 && mask.at<unsigned char>(yy + 1, cx + 1) == 0) {
        cv::floodFill(roi, mask, cv::Point(cx, yy), 255, nullptr, 0, 0, 8 | cv::FLOODFILL_MASK_ONLY | (255 << 8));
        seeded = true;
      }
    }
  }
  if (!seeded) return 0.0;
  double best = 0.0;
  const int l = static_cast<int>(std::floor(xl)) - x0, r = static_cast<int>(std::ceil(xr)) - x0;
  for (int y = 0; y < roi.rows; ++y) {
    const int gy = y + y0;
    if (gy > top + reach && gy < bottom - reach) continue;  // only near the ends
    const unsigned char* row = mask.ptr<unsigned char>(y + 1) + 1;
    for (int x = 0; x < roi.cols; ++x) {
      if (row[x] == 0) continue;
      if (x < l) best = std::max(best, static_cast<double>(l - x));
      if (x > r) best = std::max(best, static_cast<double>(x - r));
    }
  }
  return best;
}

bool overlapsX(const cv::Rect& r, double x0, double x1, double tol) {
  return r.x <= x1 + tol && r.x + r.width - 1 >= x0 - tol;
}

bool overlapsY(const cv::Rect& r, double y0, double y1, double tol) {
  return r.y <= y1 + tol && r.y + r.height - 1 >= y0 - tol;
}

/// Staves (indices) covered by a stroke [top, bottom] at column x.
std::pair<int, int> coveredStaves(const StaffDetectionResult& staves, double x, double top, double bottom,
                                  double tol, double margin) {
  int first = -1, last = -1;
  for (const auto& st : staves.staves) {
    const double d = st.interlineAt(x);
    // Staff ends are often detected a little short of a barline closing it.
    if (x < st.bounds.x - (margin + 1.0) * d || x > st.bounds.br().x + (margin + 1.0) * d) continue;
    if (top <= topLineY(st, x) + tol * d && bottom >= bottomLineY(st, x) - tol * d) {
      if (first < 0 || st.index < first) first = st.index;
      if (last < 0 || st.index > last) last = st.index;
    }
  }
  // A staff of the same system detected shorter than its neighbour (its
  // lines fade near the page edge) still counts when the stroke runs exactly
  // over its extrapolated lines.
  for (bool grew = first >= 0; grew;) {
    grew = false;
    for (const auto& st : staves.staves) {
      if (st.index != first - 1 && st.index != last + 1) continue;
      const Staff* nb = nullptr;
      for (const auto& o : staves.staves) {
        if (o.index == (st.index < first ? first : last)) nb = &o;
      }
      if (!nb || nb->system_index != st.system_index) continue;
      const double d = st.interlineAt(x);
      if (top <= topLineY(st, x) + tol * d && bottom >= bottomLineY(st, x) - tol * d &&
          (st.index < first ? top >= topLineY(st, x) - tol * d : bottom <= bottomLineY(st, x) + tol * d)) {
        first = std::min(first, st.index);
        last = std::max(last, st.index);
        grew = true;
      }
    }
  }
  return {first, last};
}

/// Number of a staff's five lines inked at column x (within the line
/// thickness of their position).
int linesInkedAt(const cv::Mat& m, const Staff& st, int x) {
  const int tol = std::max(1, static_cast<int>(std::lround(st.geometry.line_thickness / 2.0 + 0.5)));
  int n = 0;
  for (const auto& line : st.lines) {
    const int y = static_cast<int>(std::lround(line.yAt(x)));
    bool hit = false;
    for (int dy = -tol; dy <= tol && !hit; ++dy) hit = ink(m, x, y + dy);
    n += hit ? 1 : 0;
  }
  return n;
}

/// Number of a staff's four spaces inked at their centre at column x.
int spacesInkedAt(const cv::Mat& m, const Staff& st, int x) {
  int n = 0;
  for (std::size_t i = 0; i + 1 < st.lines.size(); ++i) {
    const double y = (st.lines[i].yAt(x) + st.lines[i + 1].yAt(x)) / 2.0;
    n += ink(m, x, static_cast<int>(std::lround(y))) ? 1 : 0;
  }
  return n;
}

/// Staves with their horizontal bounds extended while at least four of the
/// five lines continue with blank spaces between them (gaps up to two
/// interlines bridged; vertical strokes crossing the lines do not count).
StaffDetectionResult withInkExtents(const cv::Mat& m, const StaffDetectionResult& in) {
  StaffDetectionResult out = in;
  for (auto& st : out.staves) {
    const int d = std::max(3, static_cast<int>(std::lround(st.geometry.interline)));
    auto walk = [&](int from, int dir) {
      int last = from, gap = 0;
      for (int x = from + dir; x >= 0 && x < m.cols; x += dir) {
        // Lines, not a vertical stroke (barline, brace) crossing them.
        if (linesInkedAt(m, st, x) >= 4 && spacesInkedAt(m, st, x) <= 1) {
          last = x;
          gap = 0;
        } else if (++gap > 2 * d) {
          break;
        }
      }
      return last;
    };
    const int x0 = walk(st.bounds.x, -1), x1 = walk(st.bounds.br().x - 1, +1);
    st.bounds.width = x1 - x0 + 1;
    st.bounds.x = x0;
  }
  return out;
}

const Staff* staffAt(const StaffDetectionResult& staves, int index) {
  for (const auto& s : staves.staves) {
    if (s.index == index) return &s;
  }
  return nullptr;
}

/// A dot-like component.
struct DotCand {
  cv::Rect box;
  Point center;
  double step = 0.0;
  int staff = -1;
};

}  // namespace

// --- line helpers -------------------------------------------------------------------

std::vector<BarlineLine> synthesizeBarlineLines(BarlineType type, const BoundingBox& box, double thin, double il) {
  thin = std::max(1.0, thin > 0 ? thin : 0.12 * il);
  const double heavy = std::max(thin * 2.5, 0.45 * il);
  std::vector<bool> pattern;  // heavy flags, left to right
  switch (type) {
    case BarlineType::kSingle:
    case BarlineType::kUnknown: pattern = {false}; break;
    case BarlineType::kDouble: pattern = {false, false}; break;
    case BarlineType::kFinal:
    case BarlineType::kEndRepeat: pattern = {false, true}; break;
    case BarlineType::kStartRepeat: pattern = {true, false}; break;
    case BarlineType::kEndStartRepeat: pattern = {false, true, false}; break;
  }
  double total = 0;
  for (bool h : pattern) total += h ? heavy : thin;
  const double gaps = pattern.size() > 1 ? (box.width - total) / static_cast<double>(pattern.size() - 1) : 0.0;
  // Too narrow a box: lines are placed at equal steps across it.
  const bool squeeze = pattern.size() > 1 && gaps < 1.0;
  std::vector<BarlineLine> out;
  double x = box.x;
  for (std::size_t i = 0; i < pattern.size(); ++i) {
    BarlineLine l;
    l.heavy = pattern[i];
    l.width = pattern.size() == 1 ? std::max(1.0, static_cast<double>(box.width)) : (pattern[i] ? heavy : thin);
    if (squeeze) {
      l.width = std::max(1.0, box.width / (2.0 * pattern.size()));
      l.x = box.x + (i + 0.5) * box.width / static_cast<double>(pattern.size());
    } else {
      l.x = x + l.width / 2.0 - 0.5;
      x += l.width + gaps;
    }
    l.top = box.y;
    l.bottom = box.y + box.height - 1;
    out.push_back(l);
  }
  return out;
}

void setBarlineLines(MusicalSymbol& s, const std::vector<BarlineLine>& lines) {
  std::erase_if(s.attributes, [](const auto& kv) { return kv.first.rfind("line", 0) == 0; });
  s.attributes.emplace_back("lines", static_cast<double>(lines.size()));
  for (std::size_t i = 0; i < lines.size(); ++i) {
    const std::string p = "line" + std::to_string(i) + "_";
    s.attributes.emplace_back(p + "x", lines[i].x);
    s.attributes.emplace_back(p + "width", lines[i].width);
    s.attributes.emplace_back(p + "top_y", lines[i].top);
    s.attributes.emplace_back(p + "bottom_y", lines[i].bottom);
    s.attributes.emplace_back(p + "heavy", lines[i].heavy ? 1.0 : 0.0);
  }
}

std::vector<BarlineLine> barlineLines(const MusicalSymbol& s) {
  const int n = static_cast<int>(std::lround(s.attribute("lines", 0)));
  std::vector<BarlineLine> out;
  for (int i = 0; i < n; ++i) {
    const std::string p = "line" + std::to_string(i) + "_";
    const double nan = std::numeric_limits<double>::quiet_NaN();
    BarlineLine l;
    l.x = s.attribute(p + "x", nan);
    l.width = s.attribute(p + "width", 1.0);
    l.top = s.attribute(p + "top_y", s.bounds.y);
    l.bottom = s.attribute(p + "bottom_y", s.bounds.y + s.bounds.height - 1);
    l.heavy = s.attribute(p + "heavy", 0.0) != 0.0;
    if (std::isnan(l.x)) return synthesizeBarlineLines(BarlineType::kUnknown, s.bounds, 0, 20);
    out.push_back(l);
  }
  if (out.empty()) {
    BarlineType t = BarlineType::kUnknown;
    (void)parseBarlineType(s.subtype, t);
    const double il = s.attribute("interline", std::max(8.0, s.bounds.height / 4.0));
    return synthesizeBarlineLines(t, s.bounds, 0, il);
  }
  return out;
}

std::pair<int, int> barlineStaffRange(const MusicalSymbol& s) {
  const int first = static_cast<int>(std::lround(s.attribute("first_staff", s.staff_index)));
  const int last = static_cast<int>(std::lround(s.attribute("last_staff", first)));
  if (first < 0) return {s.staff_index, s.staff_index};
  return {first, std::max(first, last)};
}

std::pair<int, int> stavesCoveredBy(const StaffDetectionResult& staves, const BoundingBox& box) {
  int first = -1, last = -1;
  const double x = box.x + box.width / 2.0;
  for (const auto& st : staves.staves) {
    const double d = st.interlineAt(x);
    if (x < st.bounds.x - d || x > st.bounds.br().x + d) continue;
    const double top = topLineY(st, x), bottom = bottomLineY(st, x);
    const double overlap = std::min<double>(bottom, box.y + box.height - 1) - std::max<double>(top, box.y);
    if (bottom - top > 0 && overlap / (bottom - top) >= 0.6) {
      if (first < 0 || st.index < first) first = st.index;
      if (last < 0 || st.index > last) last = st.index;
    }
  }
  return {first, last};
}

BarlineDots barlineDots(const SymbolGraph& g, const MusicalSymbol& b) {
  BarlineDots out;
  const auto lines = barlineLines(b);
  double cx = b.center.x;
  if (!lines.empty()) cx = (lines.front().x + lines.back().x) / 2.0;
  for (const auto& r : g.relationships()) {
    if (r.kind != RelationshipKind::kRepeatDotBarline || r.to != b.id) continue;
    const MusicalSymbol* d = g.find(r.from);
    if (!d) continue;
    (d->center.x < cx ? out.left : out.right).push_back(d->id);
  }
  return out;
}

BarlineType inferBarlineType(const std::vector<BarlineLine>& lines, int left, int right,
                             std::vector<AlternativeClassification>* alternatives, double* certainty) {
  std::string pattern;
  for (const auto& l : lines) pattern += l.heavy ? 'H' : 'T';
  const bool dl = left > 0, dr = right > 0;
  // Partial dots (one of a pair) weaken the repeat reading.
  const double dotsCertainty = (dl ? (left >= 2 ? 1.0 : 0.75) : 1.0) * (dr ? (right >= 2 ? 1.0 : 0.75) : 1.0);
  BarlineType t = BarlineType::kUnknown;
  double c = 0.0;
  std::vector<AlternativeClassification> alts;
  auto alt = [&](BarlineType a, double conf) { alts.push_back({std::string(toString(a)), conf}); };
  if (dl && dr) {
    t = BarlineType::kEndStartRepeat;
    c = (pattern == "THT" || pattern == "HH" || pattern == "THHT" || pattern == "HTH" || pattern == "TT") ? 0.95 : 0.75;
  } else if (dl) {
    t = BarlineType::kEndRepeat;
    c = pattern == "TH" ? 0.95 : (pattern == "TT" || pattern == "H" || pattern == "T") ? 0.7 : 0.55;
    if (pattern == "T") alt(BarlineType::kSingle, 0.4);
    if (pattern == "TH") alt(BarlineType::kFinal, 0.3);
  } else if (dr) {
    t = BarlineType::kStartRepeat;
    c = pattern == "HT" ? 0.95 : (pattern == "TT" || pattern == "H" || pattern == "T") ? 0.7 : 0.55;
    if (pattern == "T") alt(BarlineType::kSingle, 0.4);
  } else if (pattern == "T") {
    t = BarlineType::kSingle;
    c = 0.95;
  } else if (pattern == "TT") {
    t = BarlineType::kDouble;
    c = 0.95;
  } else if (pattern == "TH") {
    t = BarlineType::kFinal;
    c = 0.95;
    alt(BarlineType::kEndRepeat, 0.25);
  } else if (pattern == "HT") {
    // Heavy-thin without dots: a start repeat whose dots were missed, or a
    // section start in some editions.
    t = BarlineType::kUnknown;
    c = 0.5;
    alt(BarlineType::kStartRepeat, 0.5);
    alt(BarlineType::kDouble, 0.3);
  } else if (pattern == "H") {
    t = BarlineType::kUnknown;
    c = 0.5;
    alt(BarlineType::kSingle, 0.45);
    alt(BarlineType::kFinal, 0.35);
  } else if (pattern == "THT" || pattern == "HH") {
    t = BarlineType::kUnknown;
    c = 0.5;
    alt(BarlineType::kEndStartRepeat, 0.5);
    alt(BarlineType::kDouble, 0.3);
  } else {
    t = BarlineType::kUnknown;
    c = 0.3;
  }
  c *= dotsCertainty;
  if (alternatives) *alternatives = std::move(alts);
  if (certainty) *certainty = c;
  return t;
}

std::vector<std::string> barlineWarnings(const SymbolGraph& g, const MusicalSymbol& b) {
  std::vector<std::string> out;
  BarlineType type = BarlineType::kUnknown;
  if (!parseBarlineType(b.subtype, type) || type == BarlineType::kUnknown) out.push_back("type not determined");
  if (b.status == RecognitionStatus::kAmbiguous && !b.verified) {
    out.push_back(b.alternatives.empty() ? "classification ambiguous"
                                         : "classification ambiguous with " + b.alternatives.front().label);
  }
  if (b.staff_index < 0) out.push_back("no associated staff");
  const auto dots = barlineDots(g, b);
  if (type != BarlineType::kUnknown) {
    if (barlineHasDotsLeft(type) && dots.left.empty()) out.push_back("repeat dots missing on the left");
    if (barlineHasDotsRight(type) && dots.right.empty()) out.push_back("repeat dots missing on the right");
    if (!barlineHasDotsLeft(type) && !dots.left.empty()) out.push_back("repeat dots on the left of a non-repeat barline");
    if (!barlineHasDotsRight(type) && !dots.right.empty()) {
      out.push_back("repeat dots on the right of a non-repeat barline");
    }
  }
  // A stem with the same geometry: one of the two is probably wrong.
  for (const auto& s : g.symbols()) {
    if (s.type != SymbolType::kStem) continue;
    const double inter = (s.bounds & b.bounds).area();
    if (inter > 0.5 * std::min(s.bounds.area(), b.bounds.area())) {
      out.push_back("coincides with stem " + s.id.str() + ": check which one is correct");
    }
  }
  if (b.attribute("connected", 1.0) == 0.0) out.push_back("interrupted between the staves it spans");
  return out;
}

MusicalSymbol toSymbol(const Barline& b, const StaffDetectionResult& staves) {
  MusicalSymbol s;
  s.id = b.id;
  s.type = SymbolType::kBarline;
  s.subtype = std::string(toString(b.type));
  s.page_index = b.page_index;
  s.staff_index = b.first_staff;
  s.bounds = b.bounds;
  s.center = b.center;
  s.confidence = b.confidence;
  s.status = b.type == BarlineType::kUnknown ? RecognitionStatus::kUnresolved : b.status;
  s.alternatives = b.alternatives;
  s.attributes = {{"first_staff", static_cast<double>(b.first_staff)},
                  {"last_staff", static_cast<double>(b.last_staff)},
                  {"system_start", b.system_start ? 1.0 : 0.0},
                  {"connected", b.connected ? 1.0 : 0.0},
                  {"interline", interlineNear(staves, b.center, 20.0)}};
  setBarlineLines(s, b.lines);
  return s;
}

MusicalSymbol toSymbol(const RepeatDot& d) {
  MusicalSymbol s;
  s.id = d.id;
  s.type = SymbolType::kRepeatDot;
  s.subtype = "dot";
  s.page_index = d.page_index;
  s.staff_index = d.staff_index;
  s.bounds = d.bounds;
  s.center = d.center;
  s.confidence = d.confidence;
  s.attributes = {{"staff_step", d.staff_step}, {"side", static_cast<double>(d.side)}};
  return s;
}

// --- recogniser -------------------------------------------------------------------

BarlineRecognizer::BarlineRecognizer(BarlineRecognitionConfig config) : config_(std::move(config)) {}

Result<BarlineDetectionResult> BarlineRecognizer::recognize(const RecognitionInput& input,
                                                            const BarlineContext& ctx) const {
  if (auto st = config_.validate(); !st) return st.error();
  if (auto st = input.validate(); !st) return st.error();
  const auto start = std::chrono::steady_clock::now();
  BarlineDetectionResult res;
  const auto& cfg = config_;
  const cv::Mat& bin = input.binary;
  // Dots are separated from the lines on the staff-free page (healed where
  // staff removal cut through a symbol).
  const cv::Mat dotsImage = input.staff_removed.empty() ? bin : healStaffGaps(input.staff_removed, input.staff_mask);
  // Staff lines may be detected shorter than they are (noise, fading on
  // scans): the extent used here follows the line ink further out.
  const StaffDetectionResult staves = withInkExtents(bin, input.staves);
  if (staves.staves.empty()) {
    res.warnings.push_back("no staff: barlines are not searched");
    return res;
  }

  // 1. Full-height strokes per staff (column coverage over the staff spaces).
  // The horizontal extent of a system: staves whose lines fade towards the
  // page edge are detected shorter than their neighbours, while the
  // barlines closing the system still cross them.
  auto systemExtent = [&](const Staff& st) {
    int x0 = st.bounds.x, x1 = st.bounds.br().x;
    for (const auto& o : staves.staves) {
      if (o.system_index != st.system_index) continue;
      x0 = std::min(x0, o.bounds.x);
      x1 = std::max(x1, o.bounds.br().x);
    }
    return std::pair<int, int>{x0, x1};
  };
  std::vector<Stroke> strokes;
  for (const auto& st : staves.staves) {
    const double d = std::max(3.0, st.geometry.interline > 0 ? st.geometry.interline : staves.global_interline);
    const auto [sx0, sx1] = systemExtent(st);
    const int xs = std::max(0, static_cast<int>(std::floor(sx0 - cfg.side_margin * d)));
    const int xe = std::min(bin.cols - 1, static_cast<int>(std::ceil(sx1 + cfg.side_margin * d)));
    std::vector<double> exact(static_cast<std::size_t>(xe - xs + 1), 0.0), loose(exact.size(), 0.0);
    for (int x = xs; x <= xe; ++x) {
      const auto rows = spaceRows(st, x, bin.rows);
      if (rows.empty()) continue;
      int n0 = 0, n1 = 0;
      for (int y : rows) {
        const bool c = ink(bin, x, y);
        n0 += c ? 1 : 0;
        n1 += (c || ink(bin, x - 1, y) || ink(bin, x + 1, y)) ? 1 : 0;
      }
      exact[static_cast<std::size_t>(x - xs)] = n0 / static_cast<double>(rows.size());
      loose[static_cast<std::size_t>(x - xs)] = n1 / static_cast<double>(rows.size());
    }
    auto full = [&](int x) {
      const auto i = static_cast<std::size_t>(x - xs);
      return exact[i] >= cfg.min_coverage || (loose[i] >= cfg.min_coverage && exact[i] >= 0.5);
    };
    for (int x = xs; x <= xe;) {
      if (!full(x)) {
        ++x;
        continue;
      }
      int x1 = x;
      while (x1 + 1 <= xe && full(x1 + 1)) ++x1;
      Stroke s;
      s.staff = st.index;
      s.x0 = x;
      s.x1 = x1;
      double cov = 0;
      for (int k = x; k <= x1; ++k) cov = std::max(cov, loose[static_cast<std::size_t>(k - xs)]);
      s.coverage = cov;
      strokes.push_back(s);
      x = x1 + 1;
    }
  }

  // 2. Measure every stroke: width, traced extent, staves covered; reject
  // what is not a barline line.
  const int gapRows = [&] {
    return std::max(1, static_cast<int>(std::lround(cfg.max_gap * std::max(3.0, staves.global_interline))));
  }();
  for (auto& s : strokes) {
    const Staff& st = *staffAt(staves, s.staff);
    const double d = std::max(3.0, st.interlineAt((s.x0 + s.x1) / 2.0));
    // Thickest point of the run decides its centre (a slanted thin line
    // gives a run of 2–3 columns).
    s.xc = (s.x0 + s.x1) / 2.0;
    const auto rows = spaceRows(st, s.xc, bin.rows);
    s.width = strokeWidth(bin, static_cast<int>(std::lround(s.xc)), rows);
    if (s.width <= 0) s.width = s.x1 - s.x0 + 1;
    const int hw = static_cast<int>(std::floor((std::max(1.0, s.width) - 1) / 2.0));
    const int bx0 = static_cast<int>(std::lround(s.xc)) - hw, bx1 = static_cast<int>(std::lround(s.xc)) + hw;
    const int mid = static_cast<int>(std::lround((topLineY(st, s.xc) + bottomLineY(st, s.xc)) / 2.0));
    s.top = trace(bin, bx0, bx1, mid, -1, gapRows);
    s.bottom = trace(bin, bx0, bx1, mid, +1, gapRows);
    const auto [first, last] = coveredStaves(staves, s.xc, s.top, s.bottom, cfg.end_tolerance, cfg.side_margin);
    s.first = first < 0 ? s.staff : first;
    s.last = last < 0 ? s.staff : last;
    const Staff& a = *staffAt(staves, s.first);
    const Staff& b = *staffAt(staves, s.last);
    const double da = a.interlineAt(s.xc), db = b.interlineAt(s.xc);
    s.top_offset = (topLineY(a, s.xc) - s.top) / da;          // > 0: above the top line
    s.bottom_offset = (s.bottom - bottomLineY(b, s.xc)) / db;  // > 0: below the bottom line
    const double tolAbove = cfg.end_tolerance, tolBelow = cfg.end_tolerance;
    auto reject = [&](std::string why) {
      if (s.rejection.empty()) s.rejection = std::move(why);
    };
    if (s.width > cfg.max_line_width * d) reject("too wide for a barline line");
    // A free-standing line: no ink right beside it along the staff, nothing
    // (notehead, beam, flag) attached at its ends.
    {
      const int probe = std::max(2, static_cast<int>(std::lround(0.15 * d)));
      const double xl = s.xc - s.width / 2.0, xr = s.xc + s.width / 2.0;
      // Outside the staff's ends (brace, bracket, margin) ink does not count.
      // Ends of the system as detected and as followed along the line ink.
      const auto [sx0, sx1] = systemExtent(st);
      int dx0 = sx0, dx1 = sx1;
      for (const auto& o : input.staves.staves) {
        if (o.system_index != st.system_index) continue;
        dx0 = std::max(dx0, o.bounds.x);
        dx1 = std::min(dx1, o.bounds.br().x);
      }
      // (Beyond the inked ends, or right at the detected ones.)
      const bool atStart = s.xc <= sx0 + 0.6 * d || std::abs(s.xc - dx0) <= 0.6 * d;
      const bool atEnd = s.xc >= sx1 - 0.6 * d || std::abs(s.xc - dx1) <= 0.6 * d;
      // On the staff-free image: blurred staff lines would otherwise count.
      // At the ends of a system (brace, bracket, line stubs left by staff
      // removal) side ink does not count at all.
      const cv::Mat& freeImg = input.staff_removed.empty() ? bin : input.staff_removed;
      if (!atStart && !atEnd && sideInk(freeImg, xl, xr, probe, rows) > 0.35) {
        reject("ink along its side (part of a clef or another glyph)");
      }
      const int reach = std::max(2, static_cast<int>(std::lround(0.6 * d)));
      const int minRun = std::max(3, static_cast<int>(std::lround(0.5 * d)));
      const int need = std::max(2, static_cast<int>(std::lround(0.25 * d)));
      auto onLine = [&](int y) {
        for (const auto& o : staves.staves) {
          const double half = std::max(1.0, o.geometry.line_thickness) / 2.0 + 1.5;
          for (const auto& line : o.lines) {
            if (std::abs(line.yAt(s.xc) - y) <= half) return true;
          }
        }
        return false;
      };
      // Connected glyph parts reaching out near an end (open noteheads and
      // thin flags give no long horizontal run).
      const double er = endReach(freeImg, xl, xr, s.top, s.bottom, std::max(2, static_cast<int>(std::lround(0.8 * d))),
                                 std::max(4, static_cast<int>(std::lround(1.5 * d))), [&](int x, int y) {
                                   for (const auto& o : staves.staves) {
                                     const double half = std::max(1.0, o.geometry.line_thickness) / 2.0 + 2.0;
                                     for (const auto& line : o.lines) {
                                       if (std::abs(line.yAt(x) - y) <= half) return true;
                                     }
                                   }
                                   return false;
                                 });
      if (!atStart && !atEnd && er > 0.5 * d) {
        reject("notehead, flag or beam joined at an end (stem)");
      }
      if (attachedRows(freeImg, xl, xr, s.top, -1, reach, minRun, onLine, !atStart, !atEnd) >= need ||
          attachedRows(freeImg, xl, xr, s.bottom, +1, reach, minRun, onLine, !atStart, !atEnd) >= need) {
        reject("notehead, beam or flag attached at an end (stem)");
      }
    }
    {
      const int span = std::max(3, static_cast<int>(std::lround(0.5 * d)));
      // Only where the staff's lines were detected (they fade towards the
      // page edges of photographs).
      const Staff& detected = *staffAt(input.staves, st.index);
      const bool linesThere = s.xc >= detected.bounds.x - d && s.xc <= detected.bounds.br().x + d;
      const double contact = lineContact(bin, st, s.xc - s.width / 2.0, s.xc + s.width / 2.0, span);
      if (linesThere && contact < 0.6) reject("staff lines do not meet it (brace, bracket or text)");
    }
    // Both ends on the outer staff lines: a brace or a slur traced through
    // the column leaves it before reaching them.
    if (s.top_offset < -tolAbove || s.bottom_offset < -tolBelow) {
      reject("does not reach the outer staff lines (brace, slur or fragment)");
    }
    if (s.top_offset > tolAbove) reject("extends above the staff (stem, clef, bracket or text)");
    if (s.bottom_offset > tolBelow) reject("extends below the staff (stem, clef, bracket or text)");
    // Recognised symbols that explain the stroke.
    const double y0 = s.top, y1 = s.bottom;
    const double xa = s.xc - s.width / 2.0, xb = s.xc + s.width / 2.0;
    for (const auto& c : ctx.clefs) {
      if (overlapsX(c.bounds, xa, xb, 0.1 * d) && overlapsY(c.bounds, y0, y1, 0)) {
        reject("part of clef " + c.id.str());
        s.conflicts.push_back(c.id);
      }
    }
    for (const auto& c : ctx.accidentals) {
      if (overlapsX(c.bounds, xa, xb, 0.05 * d) && overlapsY(c.bounds, y0, y1, 0) &&
          c.bounds.height < 0.8 * (y1 - y0)) {
        reject("part of accidental " + c.id.str());
        s.conflicts.push_back(c.id);
      }
    }
    // Stem evidence: a notehead touching the stroke, an accepted stem on it.
    bool headTouch = false;
    for (const auto& h : ctx.noteheads) {
      if (overlapsX(h.bounds, xa, xb, 0.25 * d) && overlapsY(h.bounds, y0, y1, 0.3 * d)) {
        // A notehead that only touches the outside of a staff-high line is
        // a note written close to the barline; one at an end is a stem's.
        const double hy = h.center.y;
        const bool atEnd = std::abs(hy - y0) < 0.9 * d || std::abs(hy - y1) < 0.9 * d;
        if (atEnd) headTouch = true;
        s.conflicts.push_back(h.id);
      }
    }
    for (const auto& stem : ctx.stems) {
      if (!overlapsX(stem.bounds, xa, xb, 1.0)) continue;
      const double ov = std::min<double>(stem.bounds.br().y, y1) - std::max<double>(stem.bounds.y, y0);
      if (ov > 0.5 * std::min<double>(stem.bounds.height, y1 - y0)) {
        s.stem_conflict = true;
        s.conflicts.push_back(stem.id);
        if (stem.verified || stem.manual) reject("stem " + stem.id.str() + " confirmed by the user");
      }
    }
    if (headTouch) s.stem_conflict = true;
    s.score = std::sqrt(ramp(s.coverage, cfg.min_coverage - 0.1, 1.0) *
                        (1.0 - 0.6 * std::min(1.0, std::abs(s.top_offset) / tolAbove)) *
                        (1.0 - 0.6 * std::min(1.0, std::abs(s.bottom_offset) / tolBelow)));

    s.accepted = s.rejection.empty() && !s.stem_conflict;
  }

  // Barlines interrupted between the staves of a system (a faded or broken
  // system barline): a stroke leaving its staff downwards joins one on the
  // next staff of the system that leaves it upwards at the same x.
  {
    const std::string kBelow = "extends below", kAbove = "extends above";
    auto clean = [](const Stroke& x) {
      for (const auto& c : x.conflicts) {
        if (c.type == SymbolType::kClef || c.type == SymbolType::kAccidental) return false;
      }
      return true;
    };
    for (bool joined = true; joined;) {
      joined = false;
      for (auto& a : strokes) {
        if (a.rejection.rfind(kBelow, 0) != 0 || !clean(a) || std::abs(a.top_offset) > cfg.end_tolerance) continue;
        const Staff* as = staffAt(staves, a.last);
        // The next staff of the system below.
        const Staff* next = nullptr;
        for (const auto& o : staves.staves) {
          if (o.system_index != as->system_index || topLineY(o, a.xc) <= bottomLineY(*as, a.xc)) continue;
          if (!next || topLineY(o, a.xc) < topLineY(*next, a.xc)) next = &o;
        }
        if (!next) continue;
        const double d = as->interlineAt(a.xc);
        for (auto& b : strokes) {
          if (&a == &b || b.first != next->index || b.rejection.rfind(kAbove, 0) != 0 || !clean(b)) continue;
          if (std::abs(b.bottom_offset) > cfg.end_tolerance || std::abs(b.xc - a.xc) > 0.75 * d) continue;
          if (b.top - a.bottom > 3.0 * d) continue;
          a.last = b.last;
          a.bottom = b.bottom;
          a.bottom_offset = b.bottom_offset;
          a.width = std::max(a.width, b.width);
          a.coverage = std::min(a.coverage, b.coverage);
          a.interrupted = true;
          a.rejection.clear();
          for (const auto& c : b.conflicts) a.conflicts.push_back(c);
          a.stem_conflict = a.stem_conflict || b.stem_conflict;
          a.score = std::sqrt(ramp(a.coverage, cfg.min_coverage - 0.1, 1.0) *
                              (1.0 - 0.6 * std::min(1.0, std::abs(a.top_offset) / cfg.end_tolerance)) *
                              (1.0 - 0.6 * std::min(1.0, std::abs(a.bottom_offset) / cfg.end_tolerance)));
          a.accepted = !a.stem_conflict;
          b.rejection = "joined to the stroke above it (barline interrupted between staves)";
          b.accepted = false;
          joined = true;
          break;
        }
        // A stroke reaching the extrapolated top of the next staff that was
        // detected too short to have a stroke of its own.
        if (!a.rejection.empty() && next->bounds.br().x < a.xc - cfg.side_margin * d &&
            a.bottom >= topLineY(*next, a.xc) - 0.5 * d) {
          // Its extent over that staff cannot be verified: ambiguous.
          if (a.bottom >= bottomLineY(*next, a.xc) - cfg.end_tolerance * d) a.last = next->index;
          a.interrupted = true;
          a.ambiguous = true;
          a.rejection.clear();
          a.score = 0.6;
          a.accepted = !a.stem_conflict;
        }
      }
    }
  }

  // Stem conflicts: accepted as barlines only with strong evidence (both
  // ends on the staff lines, aligned with an accepted barline line of
  // another staff of the system, no notehead at an end); flagged ambiguous.
  for (auto& s : strokes) {
    if (!s.rejection.empty() || !s.stem_conflict) continue;
    const Staff& st = *staffAt(staves, s.staff);
    const double d = st.interlineAt(s.xc);
    bool aligned = false;
    for (const auto& o : strokes) {
      if (!o.accepted || o.staff == s.staff) continue;
      const Staff* os = staffAt(staves, o.staff);
      if (!os || os->system_index != st.system_index) continue;
      aligned = aligned || std::abs(o.xc - s.xc) <= 0.6 * d;
    }
    bool headAtEnd = false;
    for (const auto& id : s.conflicts) {
      if (id.type != SymbolType::kNotehead) continue;
      for (const auto& h : ctx.noteheads) {
        if (h.id == id && (std::abs(h.center.y - s.top) < 0.9 * d || std::abs(h.center.y - s.bottom) < 0.9 * d)) {
          headAtEnd = true;
        }
      }
    }
    const bool tight = std::abs(s.top_offset) <= 0.25 && std::abs(s.bottom_offset) <= 0.25;
    if (cfg.resolve_stem_conflicts && aligned && tight && !headAtEnd) {
      s.accepted = true;
      s.ambiguous = true;
    } else {
      s.rejection = headAtEnd ? "stem (notehead at its end)" : "coincides with a stem";
    }
  }

  // 3. Deduplicate strokes of lines spanning several staves (found once per
  // staff) and keep one per physical line.
  std::vector<Stroke> lines;
  for (const auto& s : strokes) {
    if (!s.accepted) continue;
    bool dup = false;
    for (auto& l : lines) {
      if (l.first == s.first && l.last == s.last && s.x0 <= l.x1 + 1 && s.x1 >= l.x0 - 1) {
        dup = true;
        l.ambiguous = l.ambiguous && s.ambiguous;
        break;
      }
    }
    if (!dup) lines.push_back(s);
  }

  // 4. Thin reference width of the page.
  {
    // Most barlines are single thin ones: the median width of every
    // accepted line is the page's thin width (scans and engravings differ
    // too much for an absolute value).
    std::vector<double> thin;
    for (const auto& l : lines) thin.push_back(l.width);
    if (!thin.empty()) {
      std::nth_element(thin.begin(), thin.begin() + static_cast<std::ptrdiff_t>(thin.size() / 2), thin.end());
      res.thin_width = thin[thin.size() / 2];
    } else {
      res.thin_width = std::max(2.0, 0.12 * staves.global_interline);
    }
  }

  // 5. Group lines into barlines: lines close together on a common staff
  // form one barline; barlines sharing a line across staves are merged.
  const std::size_t n = lines.size();
  std::vector<std::size_t> parent(n);
  std::iota(parent.begin(), parent.end(), 0);
  std::function<std::size_t(std::size_t)> root = [&](std::size_t i) {
    return parent[i] == i ? i : parent[i] = root(parent[i]);
  };
  for (std::size_t i = 0; i < n; ++i) {
    for (std::size_t j = i + 1; j < n; ++j) {
      const auto& a = lines[i];
      const auto& b = lines[j];
      if (std::max(a.first, b.first) > std::min(a.last, b.last)) continue;  // no common staff
      const Staff& st = *staffAt(staves, std::max(a.first, b.first));
      const double d = st.interlineAt(a.xc);
      const double gap = std::max(b.x0 - a.x1, a.x0 - b.x1) - 1.0;
      if (gap <= cfg.group_gap * d) parent[root(i)] = root(j);
    }
  }
  std::map<std::size_t, std::vector<std::size_t>> groups;
  for (std::size_t i = 0; i < n; ++i) groups[root(i)].push_back(i);

  std::vector<Barline> barlines;
  for (auto& [r, members] : groups) {
    std::sort(members.begin(), members.end(), [&](std::size_t a, std::size_t b) { return lines[a].xc < lines[b].xc; });
    Barline b;
    b.page_index = input.page_index;
    double x0 = 1e18, x1 = -1e18, y0 = 1e18, y1 = -1e18;
    double evidence = 0;
    bool ambiguous = false;
    for (std::size_t m : members) {
      const auto& l = lines[m];
      BarlineLine bl;
      bl.x = l.xc;
      bl.width = l.width;
      bl.top = l.top;
      bl.bottom = l.bottom;
      const Staff& st = *staffAt(staves, l.staff);
      const double d = st.interlineAt(l.xc);
      bl.heavy = l.width >= cfg.heavy_ratio * res.thin_width && l.width >= cfg.min_heavy_width * d;
      b.lines.push_back(bl);
      x0 = std::min(x0, l.xc - l.width / 2.0);
      x1 = std::max(x1, l.xc + l.width / 2.0);
      y0 = std::min<double>(y0, l.top);
      y1 = std::max<double>(y1, l.bottom);
      b.first_staff = b.first_staff < 0 ? l.first : std::min(b.first_staff, l.first);
      b.last_staff = std::max(b.last_staff, l.last);
      evidence += l.score;
      ambiguous = ambiguous || l.ambiguous;
      for (const auto& c : l.conflicts) {
        if (c.type == SymbolType::kStem) b.conflicting_stems.push_back(c);
      }
    }
    // Lines of the same x merged across staves: keep the longer one.
    std::vector<BarlineLine> merged;
    for (const auto& l : b.lines) {
      if (!merged.empty() && std::abs(merged.back().x - l.x) < std::max(1.0, 0.5 * std::min(merged.back().width, l.width))) {
        auto& m = merged.back();
        m.top = std::min(m.top, l.top);
        m.bottom = std::max(m.bottom, l.bottom);
        m.width = std::max(m.width, l.width);
        m.heavy = m.heavy || l.heavy;
      } else {
        merged.push_back(l);
      }
    }
    b.lines = std::move(merged);
    b.bounds = cv::Rect(static_cast<int>(std::floor(x0 + 0.5)), static_cast<int>(std::floor(y0)),
                        std::max(1, static_cast<int>(std::lround(x1 - x0))), static_cast<int>(std::lround(y1 - y0)) + 1);
    b.center = Point(b.bounds.x + (b.bounds.width - 1) / 2.0, b.bounds.y + (b.bounds.height - 1) / 2.0);
    // Continuous through every gap between the staves it spans?
    b.connected = true;
    if (b.last_staff > b.first_staff) {
      for (int s = b.first_staff; s < b.last_staff; ++s) {
        const Staff* a = staffAt(staves, s);
        const Staff* c = staffAt(staves, s + 1);
        if (!a || !c) continue;
        bool any = false;
        for (const auto& l : b.lines) {
          any = any || (l.top <= bottomLineY(*a, l.x) + 1 && l.bottom >= topLineY(*c, l.x) - 1);
        }
        b.connected = b.connected && any;
      }
    }
    const Staff& fs = *staffAt(staves, b.first_staff);
    const double d = fs.interlineAt(b.center.x);
    b.system_start = b.bounds.x <= fs.bounds.x + 0.5 * d;
    b.confidence = evidence / static_cast<double>(members.size());
    b.status = ambiguous ? RecognitionStatus::kAmbiguous : RecognitionStatus::kRecognized;
    if (ambiguous) b.warnings.push_back("coincides with a stem: confirm it is a barline");
    {
      bool interrupted = false;
      for (std::size_t m : members) interrupted = interrupted || lines[m].interrupted;
      if (interrupted) b.warnings.push_back("interrupted or faded between staves: check its extent");
    }
    {
      const Staff* ls = staffAt(staves, b.last_staff);
      if (ls && fs.system_index != ls->system_index) {
        b.warnings.push_back("spans staves of different systems (staff grouping uncertain)");
      }
    }
    barlines.push_back(std::move(b));
  }

  // 6. Repeat dots next to each barline, per staff it covers.
  cv::Mat labels, stats, centroids;
  const int ncomp = cv::connectedComponentsWithStats(dotsImage, labels, stats, centroids, 8, CV_32S);
  std::vector<DotCand> dotCands;
  for (int i = 1; i < ncomp; ++i) {
    const cv::Rect box(stats.at<int>(i, cv::CC_STAT_LEFT), stats.at<int>(i, cv::CC_STAT_TOP),
                       stats.at<int>(i, cv::CC_STAT_WIDTH), stats.at<int>(i, cv::CC_STAT_HEIGHT));
    const Point c(centroids.at<double>(i, 0), centroids.at<double>(i, 1));
    const int si = nearestStaff(staves, c, 1.0);
    if (si < 0) continue;
    const Staff& st = *staffAt(staves, si);
    const double d = st.interlineAt(c.x);
    const double w = box.width / d, h = box.height / d;
    if (w < cfg.dot_min_size || h < cfg.dot_min_size || w > cfg.dot_max_size || h > cfg.dot_max_size) continue;
    const double area = stats.at<int>(i, cv::CC_STAT_AREA);
    const double aspect = static_cast<double>(box.width) / box.height;
    if (area / box.area() < 0.5 || aspect < 0.55 || aspect > 1.8) {
      res.rejected_dots.emplace_back(box, "not round");
      continue;
    }
    DotCand dc{box, c, st.stepAt(c.y, c.x), si};
    dotCands.push_back(dc);
  }
  std::vector<bool> dotUsed(dotCands.size(), false);
  std::vector<RepeatDot> dots;
  for (std::size_t bi = 0; bi < barlines.size(); ++bi) {
    auto& b = barlines[bi];
    const double left = b.bounds.x, right = b.bounds.x + b.bounds.width - 1;
    for (int si = b.first_staff; si <= b.last_staff; ++si) {
      const Staff* st = staffAt(staves, si);
      if (!st) continue;
      const double d = st->interlineAt(b.center.x);
      for (int side : {-1, +1}) {
        // Dots near steps 3 and 5 on this side.
        std::vector<std::size_t> found[2];
        for (std::size_t k = 0; k < dotCands.size(); ++k) {
          const auto& dc = dotCands[k];
          if (dotUsed[k] || dc.staff != si) continue;
          const double dist = side < 0 ? left - (dc.box.x + dc.box.width - 1) : dc.box.x - right;
          if (dist < -1.0 || dist > cfg.dot_max_distance * d) continue;
          bool occupied = false;
          for (const auto* list : {&ctx.noteheads, &ctx.accidentals, &ctx.rests, &ctx.clefs}) {
            for (const auto& it : *list) occupied = occupied || (it.bounds & dc.box).area() > 0;
          }
          if (occupied) continue;
          for (int j = 0; j < 2; ++j) {
            if (std::abs(dc.step - (j == 0 ? 3.0 : 5.0)) <= cfg.dot_step_tolerance) found[j].push_back(k);
          }
        }
        // Best pair: aligned vertically; a lone dot only when its partner
        // position is empty.
        std::size_t pa = SIZE_MAX, pb = SIZE_MAX;
        double best = 1e18;
        for (std::size_t a : found[0]) {
          for (std::size_t c : found[1]) {
            const double dx = std::abs(dotCands[a].center.x - dotCands[c].center.x);
            if (dx > 0.4 * d) continue;
            const double cost = dx + std::abs(dotCands[a].step - 3.0) + std::abs(dotCands[c].step - 5.0);
            if (cost < best) {
              best = cost;
              pa = a;
              pb = c;
            }
          }
        }
        std::vector<std::size_t> chosen;
        double conf = 0.9;
        if (pa != SIZE_MAX) {
          chosen = {pa, pb};
        } else if (found[0].size() + found[1].size() == 1) {
          chosen = {found[0].empty() ? found[1][0] : found[0][0]};
          conf = 0.5;
        }
        // Augmentation dot of a notehead just before it (same height): not a
        // repeat dot unless it is part of a pair.
        if (chosen.size() == 1) {
          const auto& dc = dotCands[chosen[0]];
          for (const auto& h : ctx.noteheads) {
            const double gap = dc.box.x - (h.bounds.x + h.bounds.width - 1);
            if (gap >= -1 && gap <= 2.0 * d && std::abs(h.center.y - dc.center.y) <= 0.6 * d) {
              res.rejected_dots.emplace_back(dc.box, "augmentation dot of " + h.id.str());
              chosen.clear();
              break;
            }
          }
        }
        for (std::size_t k : chosen) {
          dotUsed[k] = true;
          RepeatDot rd;
          rd.page_index = input.page_index;
          rd.staff_index = si;
          rd.bounds = dotCands[k].box;
          rd.center = dotCands[k].center;
          rd.staff_step = dotCands[k].step;
          rd.side = side;
          rd.confidence = conf;
          rd.barline = SymbolId{SymbolType::kBarline, static_cast<std::uint32_t>(bi)};  // provisional index
          dots.push_back(rd);
          (side < 0 ? b.dots_left : b.dots_right) += 1;
        }
      }
    }
  }

  // A system-start barline has nothing musical to its left: dots there
  // belong to the brace or the margin, and a heavy line in front of the
  // thin start line without dots after it (no start repeat) is the edge of
  // a brace or bracket.
  for (std::size_t bi = 0; bi < barlines.size(); ++bi) {
    auto& b = barlines[bi];
    if (!b.system_start) continue;
    if (b.dots_left > 0) {
      for (auto it = dots.begin(); it != dots.end();) {
        if (it->barline.index == bi && it->side < 0) {
          res.rejected_dots.emplace_back(it->bounds, "left of the system start");
          it = dots.erase(it);
        } else {
          ++it;
        }
      }
      b.dots_left = 0;
    }
    if (b.dots_right == 0 && b.lines.size() >= 2 && b.lines.front().heavy && !b.lines.back().heavy) {
      while (b.lines.size() > 1 && b.lines.front().heavy) b.lines.erase(b.lines.begin());
      double x0 = std::numeric_limits<double>::max(), x1 = 0;
      for (const auto& l : b.lines) {
        x0 = std::min(x0, l.x - l.width / 2.0);
        x1 = std::max(x1, l.x + l.width / 2.0);
      }
      const int right = b.bounds.br().x;
      b.bounds.x = static_cast<int>(std::floor(x0 + 0.5));
      b.bounds.width = std::max(1, std::min(right, static_cast<int>(std::lround(x1))) - b.bounds.x);
      b.center.x = b.bounds.x + (b.bounds.width - 1) / 2.0;
      b.warnings.push_back("brace or bracket edge beside it ignored");
    }
  }

  // 7. Types and confidence. A barline on one staff of a multi-staff system
  // with nothing at the same position on the other staves is doubtful (a
  // piano barline is drawn through, or at least on, every staff).
  for (auto& b : barlines) {
    const Staff* fs = staffAt(staves, b.first_staff);
    int systemStaves = 0;
    for (const auto& st : staves.staves) systemStaves += st.system_index == fs->system_index ? 1 : 0;
    const int covered = b.last_staff - b.first_staff + 1;
    if (systemStaves > 1 && covered < systemStaves && !b.system_start) {
      const double d = fs->interlineAt(b.center.x);
      bool aligned = false;
      for (const auto& o : barlines) {
        if (&o == &b) continue;
        const Staff* os = staffAt(staves, o.first_staff);
        const bool otherStaves = o.last_staff < b.first_staff || o.first_staff > b.last_staff;
        if (os && os->system_index == fs->system_index && otherStaves && std::abs(o.center.x - b.center.x) <= 1.0 * d) {
          aligned = true;
        }
      }
      if (!aligned) {
        b.confidence *= 0.7;
        b.status = RecognitionStatus::kAmbiguous;
        b.warnings.push_back("no barline at this position on the other staves of the system");
      }
    }
  }
  for (auto& b : barlines) {
    // Dot counts per side are summed over staves: two per staff is complete.
    const int staffCount = b.last_staff - b.first_staff + 1;
    const int perL = b.dots_left > 0 ? std::max(1, b.dots_left / staffCount) : 0;
    const int perR = b.dots_right > 0 ? std::max(1, b.dots_right / staffCount) : 0;
    double certainty = 0;
    b.type = inferBarlineType(b.lines, perL > 1 ? 2 : perL, perR > 1 ? 2 : perR, &b.alternatives, &certainty);
    b.confidence = clampConfidence(std::sqrt(b.confidence * certainty));
    if (!b.alternatives.empty() && b.type != BarlineType::kUnknown &&
        b.alternatives.front().confidence >= certainty - cfg.ambiguity_margin) {
      b.status = RecognitionStatus::kAmbiguous;
    }
    if (b.type == BarlineType::kUnknown) b.warnings.push_back("line pattern fits no barline type");
    if ((b.dots_left > 0 && b.dots_left % 2 != 0) || (b.dots_right > 0 && b.dots_right % 2 != 0)) {
      b.warnings.push_back("incomplete pair of repeat dots");
    }
  }

  // Low-confidence barlines are kept as rejected candidates.
  std::vector<bool> keep(barlines.size(), true);
  for (std::size_t i = 0; i < barlines.size(); ++i) keep[i] = barlines[i].confidence >= cfg.min_confidence;

  // 8. Ids in reading order (first staff, then x).
  std::vector<std::size_t> order;
  for (std::size_t i = 0; i < barlines.size(); ++i) {
    if (keep[i]) order.push_back(i);
  }
  std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
    if (barlines[a].first_staff != barlines[b].first_staff) return barlines[a].first_staff < barlines[b].first_staff;
    return barlines[a].center.x < barlines[b].center.x;
  });
  std::map<std::size_t, SymbolId> idOf;
  std::uint32_t next = 1;
  for (std::size_t i : order) {
    barlines[i].id = SymbolId{SymbolType::kBarline, next++};
    idOf[i] = barlines[i].id;
  }
  std::sort(dots.begin(), dots.end(), [&](const RepeatDot& a, const RepeatDot& b) {
    const auto ia = std::find(order.begin(), order.end(), a.barline.index),
               ib = std::find(order.begin(), order.end(), b.barline.index);
    if (ia != ib) return ia < ib;
    if (a.side != b.side) return a.side < b.side;
    return a.center.y < b.center.y;
  });
  std::uint32_t nextDot = 1;
  for (auto& dt : dots) {
    auto it = idOf.find(dt.barline.index);
    if (it == idOf.end()) continue;
    dt.barline = it->second;
    dt.id = SymbolId{SymbolType::kRepeatDot, nextDot++};
    for (std::size_t i : order) {
      if (barlines[i].id == dt.barline) barlines[i].dots.push_back(dt.id);
    }
    res.dots.push_back(dt);
  }
  for (std::size_t i : order) res.barlines.push_back(barlines[i]);

  // Candidates (debugging, tuning and manual review).
  for (const auto& s : strokes) {
    NAVASYNC_LOG(kTrace, "barlines", "staff " << s.staff << " x " << s.xc << " w " << s.width << " rows " << s.top
                                              << "-" << s.bottom << " staves " << s.first << "-" << s.last
                                              << " offsets " << s.top_offset << "/" << s.bottom_offset << " cov "
                                              << s.coverage << (s.accepted ? " accepted" : " rejected: " + s.rejection));
    if (s.accepted && !cfg.keep_rejected) continue;
    if (!s.accepted && !cfg.keep_rejected) continue;
    BarlineCandidate c;
    c.staff_index = s.staff;
    c.bounds = cv::Rect(static_cast<int>(std::lround(s.xc - s.width / 2.0)), s.top,
                        std::max(1, static_cast<int>(std::lround(s.width))), s.bottom - s.top + 1);
    c.width = s.width;
    c.coverage = s.coverage;
    c.top = s.top;
    c.bottom = s.bottom;
    c.top_offset = s.top_offset;
    c.bottom_offset = s.bottom_offset;
    c.first_staff = s.first;
    c.last_staff = s.last;
    c.score = s.score;
    c.accepted = s.accepted;
    c.rejection = s.rejection;
    c.conflicts = s.conflicts;
    res.candidates.push_back(std::move(c));
  }
  for (std::size_t i = 0; i < barlines.size(); ++i) {
    if (keep[i]) continue;
    for (auto& c : res.candidates) {
      if (c.accepted && (c.bounds & barlines[i].bounds).area() > 0) {
        c.accepted = false;
        c.rejection = "barline confidence below the minimum";
      }
    }
  }

  // System-level observations.
  for (const auto& st : staves.staves) {
    int count = 0;
    for (const auto& b : res.barlines) count += (st.index >= b.first_staff && st.index <= b.last_staff) ? 1 : 0;
    if (count == 0) res.warnings.push_back("staff " + std::to_string(st.index) + ": no barline found");
  }
  res.elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  NAVASYNC_LOG(kDebug, "barlines", "page " << input.page_index << ": " << res.barlines.size() << " barlines, "
                                           << res.dots.size() << " repeat dots, " << strokes.size()
                                           << " candidates");
  return res;
}

}  // namespace navasync
