#include "navasync/recognition/ledger/ledger_lines.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <set>
#include <tuple>

#include <opencv2/imgproc.hpp>

#include "navasync/common/logging.hpp"

namespace navasync {

// --- staff-relative positions -------------------------------------------------------

double staffPosition(const Staff& staff, Point p) { return 2.0 * (Staff::kLineCount - 1) - staff.stepAt(p.y, p.x); }

double yForPosition(const Staff& staff, int position, double x) {
  return staff.yForStep(2 * (Staff::kLineCount - 1) - position, x);
}

int quantizePosition(double position) { return static_cast<int>(std::lround(position)); }

bool isLedgerPosition(int position) { return position % 2 == 0 && (position >= 10 || position <= -2); }

std::vector<int> requiredLedgerPositions(int position) {
  std::vector<int> out;
  for (int q = 10; q <= position; q += 2) out.push_back(q);
  for (int q = -2; q >= position; q -= 2) out.push_back(q);
  return out;
}

std::string_view toString(LedgerEvidence evidence) noexcept {
  switch (evidence) {
    case LedgerEvidence::kDetected: return "detected";
    case LedgerEvidence::kManual: return "manual";
    case LedgerEvidence::kInferred: return "inferred";
  }
  return "inferred";
}

std::string_view toString(StaffAssignmentStatus status) noexcept {
  switch (status) {
    case StaffAssignmentStatus::kAutomatic: return "automatic";
    case StaffAssignmentStatus::kAmbiguous: return "ambiguous";
    case StaffAssignmentStatus::kManual: return "manual";
    case StaffAssignmentStatus::kUnassigned: return "unassigned";
  }
  return "unassigned";
}

Status LedgerLineDetectionConfig::validate() const {
  auto bad = [](const std::string& m) { return makeError(ErrorCode::kInvalidArgument, "ledger: " + m); };
  if (!(max_thickness > 0 && max_thickness <= 1.0)) return bad("max_thickness must be in (0, 1]");
  if (!(thickness_factor >= 1.0 && thickness_factor <= 10.0)) return bad("thickness_factor must be in [1, 10]");
  if (!(min_length > 0 && max_length > min_length && max_length <= 20)) return bad("need 0 < min_length < max_length <= 20");
  if (!(min_segment > 0 && min_segment <= min_length)) return bad("min_segment must be in (0, min_length]");
  if (!(merge_gap >= 0 && merge_gap <= 5)) return bad("merge_gap must be in [0, 5]");
  if (!(max_slope > 0 && max_slope <= 1)) return bad("max_slope must be in (0, 1]");
  if (!(position_tolerance > 0 && position_tolerance < 1)) return bad("position_tolerance must be in (0, 1)");
  if (max_ledger_count < 1 || max_ledger_count > 12) return bad("max_ledger_count must be in [1, 12]");
  if (!(max_overhang >= 0 && max_overhang <= 5)) return bad("max_overhang must be in [0, 5]");
  if (!(min_head_overlap >= 0 && min_head_overlap <= 1)) return bad("min_head_overlap must be in [0, 1]");
  if (!(assignment_margin >= 0 && assignment_margin <= 10)) return bad("assignment_margin must be in [0, 10]");
  if (!(max_staff_distance > 0 && max_staff_distance <= 20)) return bad("max_staff_distance must be in (0, 20]");
  if (!(min_confidence >= 0 && min_confidence <= 1)) return bad("min_confidence must be in [0, 1]");
  return okStatus();
}

namespace {

/// A ledger line's centre line (from a detection or a graph symbol).
struct LineRef {
  SymbolId id;
  Point left, right;
  double thickness = 2.0;
  int staff = -1;
  bool manual = false;
};

double lineYAt(const LineRef& l, double x) {
  const double dx = l.right.x - l.left.x;
  if (std::abs(dx) < 1e-9) return (l.left.y + l.right.y) / 2.0;
  const double t = std::clamp((x - l.left.x) / dx, 0.0, 1.0);
  return l.left.y + t * (l.right.y - l.left.y);
}

double attr(const MusicalSymbol& s, std::string_view key, double fallback) { return s.attribute(key, fallback); }

bool hasAttr(const MusicalSymbol& s, std::string_view key) {
  return std::any_of(s.attributes.begin(), s.attributes.end(), [&](const auto& kv) { return kv.first == key; });
}

void setAttr(MusicalSymbol& s, const std::string& key, double value) {
  for (auto& [k, v] : s.attributes) {
    if (k == key) {
      v = value;
      return;
    }
  }
  s.attributes.emplace_back(key, value);
}

/// End points of a ledger symbol: its attributes, else the box's centre line.
std::pair<Point, Point> endsOf(const MusicalSymbol& s) {
  const double cy = s.bounds.y + (s.bounds.height - 1) / 2.0;
  Point l(attr(s, "left_x", s.bounds.x), attr(s, "left_y", cy));
  Point r(attr(s, "right_x", s.bounds.x + s.bounds.width - 1), attr(s, "right_y", cy));
  if (r.x < l.x) std::swap(l, r);
  return {l, r};
}

LineRef refOf(const MusicalSymbol& s) {
  LineRef r;
  r.id = s.id;
  std::tie(r.left, r.right) = endsOf(s);
  r.thickness = attr(s, "thickness_px", std::max(1, s.bounds.height));
  r.staff = s.staff_index;
  r.manual = s.origin == SymbolOrigin::kManual;
  return r;
}

std::vector<LineRef> ledgerRefs(const SymbolGraph& g) {
  std::vector<LineRef> out;
  for (const auto* s : g.ofType(SymbolType::kLedgerLine)) {
    if (s->attribute("deleted", 0) != 0) continue;
    out.push_back(refOf(*s));
  }
  return out;
}

bool validStaff(const StaffDetectionResult& staves, int i) {
  return i >= 0 && i < static_cast<int>(staves.staves.size());
}

const Staff& staffAt(const StaffDetectionResult& staves, int i) { return staves.staves[static_cast<std::size_t>(i)]; }

/// Interlines outside the staff (0 inside) of a continuous position.
double outsideDistance(double position) {
  if (position > 8.0) return (position - 8.0) / 2.0;
  if (position < 0.0) return -position / 2.0;
  return 0.0;
}

/// The ledger line of `lines` at `position` of `staff` that covers column x.
const LineRef* ledgerAt(const std::vector<LineRef>& lines, const Staff& staff, int position, double x, double il,
                        int order) {
  const double ey = yForPosition(staff, position, x);
  const double tol = (0.3 + 0.05 * order) * il;
  const LineRef* best = nullptr;
  double bestD = tol;
  for (const auto& l : lines) {
    if (x < l.left.x - 0.3 * il || x > l.right.x + 0.3 * il) continue;
    const double d = std::abs(lineYAt(l, x) - ey);
    if (d <= bestD) {
      bestD = d;
      best = &l;
    }
  }
  return best;
}

/// Noteheads sharing a stem with `head`.
std::vector<const MusicalSymbol*> stemPartners(const SymbolGraph& g, const SymbolId& head) {
  std::set<SymbolId> stems;
  for (const auto& r : g.relationships()) {
    if (r.kind == RelationshipKind::kNoteheadStem && r.from == head) stems.insert(r.to);
  }
  std::vector<const MusicalSymbol*> out;
  if (stems.empty()) return out;
  for (const auto& r : g.relationships()) {
    if (r.kind != RelationshipKind::kNoteheadStem || r.from == head || !stems.contains(r.to)) continue;
    if (const MusicalSymbol* h = g.find(r.from)) out.push_back(h);
  }
  return out;
}

std::vector<StaffCandidate> candidatesImpl(const SymbolGraph& g, const StaffDetectionResult& staves,
                                           const MusicalSymbol& head, const std::vector<LineRef>& lines,
                                           double max_distance) {
  std::vector<StaffCandidate> out;
  const Point c = head.center;
  const auto partners = stemPartners(g, head.id);
  for (std::size_t i = 0; i < staves.staves.size(); ++i) {
    const Staff& st = staves.staves[i];
    const double il = st.interlineAt(c.x);
    if (!(il > 1.0)) continue;
    const double outside_x =
        std::max({0.0, st.bounds.x - c.x, c.x - static_cast<double>(st.bounds.x + st.bounds.width)});
    if (outside_x > 2.0 * il) continue;
    StaffCandidate cand;
    cand.staff_index = static_cast<int>(i);
    cand.continuous_position = staffPosition(st, c);
    const double dist = outsideDistance(cand.continuous_position);
    if (dist > max_distance) continue;
    cand.position = quantizePosition(cand.continuous_position);
    const auto req = requiredLedgerPositions(cand.position);
    cand.ledgers_required = static_cast<int>(req.size());
    for (std::size_t k = 0; k < req.size(); ++k) {
      if (ledgerAt(lines, st, req[k], c.x, il, static_cast<int>(k))) ++cand.ledgers_found;
    }
    for (const auto* p : partners) {
      const double pp = staffPosition(st, p->center);
      if (pp >= -1.5 && pp <= 9.5) cand.stem_support = true;
    }
    const int missing = cand.ledgers_required - cand.ledgers_found;
    cand.score = cand.ledgers_found - 1.2 * missing - 0.1 * cand.ledgers_required - 0.05 * dist +
                 (cand.stem_support ? 2.5 : 0.0);
    out.push_back(cand);
  }
  std::sort(out.begin(), out.end(), [](const StaffCandidate& a, const StaffCandidate& b) {
    if (a.score != b.score) return a.score > b.score;
    return a.staff_index < b.staff_index;
  });
  return out;
}

/// Staff decision for a notehead from its candidates (manual staves kept).
struct Assignment {
  int staff = -1;
  StaffAssignmentStatus status = StaffAssignmentStatus::kUnassigned;
};

Assignment decide(const MusicalSymbol& head, const std::vector<StaffCandidate>& cands, double margin) {
  Assignment a;
  if (head.user_edited || head.verified) {
    a.staff = head.staff_index;
    a.status = head.staff_index >= 0 ? StaffAssignmentStatus::kManual : StaffAssignmentStatus::kUnassigned;
    return a;
  }
  if (cands.empty()) return a;
  a.staff = cands.front().staff_index;
  a.status = StaffAssignmentStatus::kAutomatic;
  if (cands.size() > 1 && cands[0].score - cands[1].score < margin) {
    a.status = StaffAssignmentStatus::kAmbiguous;
    // Keep the recognised staff when it is one of the tied candidates.
    for (std::size_t i = 0; i < 2; ++i) {
      if (cands[i].staff_index == head.staff_index) a.staff = head.staff_index;
    }
  }
  return a;
}

/// Horizontal support of a notehead by a line: the head's centre lies over
/// the line and the line covers enough of the head's width.
bool coversHead(const LineRef& l, const MusicalSymbol& head, double il, double min_overlap) {
  const double hx0 = head.bounds.x, hx1 = head.bounds.x + head.bounds.width - 1;
  if (head.center.x < l.left.x - 0.3 * il || head.center.x > l.right.x + 0.3 * il) return false;
  const double ov = std::min(hx1, l.right.x) - std::max(hx0, l.left.x) + 1;
  return ov >= min_overlap * std::max(1.0, hx1 - hx0 + 1);
}

/// Whether a line at `ledger_position` (on the head's staff) is one the
/// head needs, geometrically.
bool supports(int ledger_position, int head_position) {
  const auto req = requiredLedgerPositions(head_position);
  return std::find(req.begin(), req.end(), ledger_position) != req.end();
}

// --- image analysis -----------------------------------------------------------------

struct Sample {
  int x = 0;
  double y = 0.0;
  int thick = 0;
};

/// A thin horizontal stroke (or several joined across the ink between them).
struct Piece {
  int x0 = 0, x1 = 0;
  std::vector<Sample> samples;
  double a = 0.0, b = 0.0;  // y = a + b x
  double thickness = 0.0;

  [[nodiscard]] double yAt(double x) const { return a + b * x; }

  void fit() {
    const double n = static_cast<double>(samples.size());
    double sx = 0, sy = 0, sxx = 0, sxy = 0;
    for (const auto& s : samples) {
      sx += s.x;
      sy += s.y;
      sxx += static_cast<double>(s.x) * s.x;
      sxy += s.x * s.y;
    }
    const double den = n * sxx - sx * sx;
    if (n < 2 || std::abs(den) < 1e-9) {
      b = 0.0;
      a = n > 0 ? sy / n : 0.0;
    } else {
      b = (n * sxy - sx * sy) / den;
      a = (sy - b * sx) / n;
    }
    std::vector<int> t;
    for (const auto& s : samples) t.push_back(s.thick);
    if (!t.empty()) {
      std::nth_element(t.begin(), t.begin() + static_cast<long>(t.size() / 2), t.end());
      thickness = t[t.size() / 2];
    }
  }
};

bool inkAt(const cv::Mat& m, int x, int y) {
  return x >= 0 && y >= 0 && x < m.cols && y < m.rows && m.at<unsigned char>(y, x) != 0;
}

/// Thin horizontal ink near the expected height of ledger position `pos`
/// of `st`, followed column by column over [x0, x1]: in each column the
/// vertical ink run (measured over its full extent) nearest the expected
/// height — or the previous column's line, so that distorted lines are
/// followed — within ±0.3 interline is taken when it is no thicker than
/// `tmax`. Thicker ink there (a notehead or stem crossing the line, a beam)
/// is marked so that the fragments on both sides can be joined.
struct Column {
  char state = 'E';  // 'T' thin line, 'K' thick ink, 'E' empty
  double y = 0.0;
  int thick = 0;
};

std::vector<Column> trackColumns(const cv::Mat& ink, const Staff& st, int pos, int x0, int x1, double il, int tmax) {
  std::vector<Column> cols(static_cast<std::size_t>(std::max(0, x1 - x0 + 1)));
  const int win = std::max(2, static_cast<int>(std::lround(0.3 * il)));
  double prevY = -1.0;
  for (int x = x0; x <= x1; ++x) {
    Column& c = cols[static_cast<std::size_t>(x - x0)];
    const double yExp = yForPosition(st, pos, x);
    const double ref = prevY >= 0 && std::abs(prevY - yExp) < win ? prevY : yExp;
    const int lo = static_cast<int>(std::floor(yExp)) - win, hi = static_cast<int>(std::ceil(yExp)) + win;
    if (hi < 0 || lo >= ink.rows) continue;
    double bestD = 1e18;
    bool thick = false;
    int y = std::max(0, lo);
    // Start at the top of a run that enters the window from above.
    while (y > 0 && ink.at<unsigned char>(y - 1, x) != 0 && ink.at<unsigned char>(y, x) != 0) --y;
    while (y <= std::min(hi, ink.rows - 1)) {
      if (ink.at<unsigned char>(y, x) == 0) {
        ++y;
        continue;
      }
      int e = y;
      while (e + 1 < ink.rows && ink.at<unsigned char>(e + 1, x) != 0) ++e;
      const int len = e - y + 1;
      const double centre = (y + e) / 2.0;
      if (len <= tmax) {
        const double d = std::abs(centre - ref);
        if (d < bestD && std::abs(centre - yExp) <= win) {
          bestD = d;
          c.state = 'T';
          c.y = centre;
          c.thick = len;
        }
      } else {
        thick = true;
      }
      y = e + 1;
    }
    if (c.state != 'T' && thick) c.state = 'K';
    prevY = c.state == 'T' ? c.y : -1.0;
  }
  return cols;
}

/// Runs of thin columns (at least `kw` long) as pieces.
std::vector<Piece> piecesOf(const std::vector<Column>& cols, int x0, int kw) {
  std::vector<Piece> out;
  std::size_t i = 0;
  while (i < cols.size()) {
    if (cols[i].state != 'T') {
      ++i;
      continue;
    }
    Piece p;
    p.x0 = x0 + static_cast<int>(i);
    while (i < cols.size() && cols[i].state == 'T') {
      p.samples.push_back({x0 + static_cast<int>(i), cols[i].y, cols[i].thick});
      ++i;
    }
    p.x1 = x0 + static_cast<int>(i) - 1;
    if (p.x1 - p.x0 + 1 < kw || p.samples.size() < 2) continue;
    p.fit();
    out.push_back(std::move(p));
  }
  return out;
}

/// Joins pieces at one height whose gap is filled with ink (a notehead or a
/// stem crossing the line, removed by the thin-stroke filter).
/// Median height of the (up to) four samples at one end of a piece.
double endHeight(const Piece& p, bool right) {
  std::vector<std::pair<int, double>> xs;
  for (const auto& smp : p.samples) xs.emplace_back(smp.x, smp.y);
  std::sort(xs.begin(), xs.end());
  const std::size_t n = std::min<std::size_t>(4, xs.size());
  std::vector<double> ys;
  for (std::size_t i = 0; i < n; ++i) ys.push_back(right ? xs[xs.size() - 1 - i].second : xs[i].second);
  if (ys.empty()) return p.yAt(right ? p.x1 : p.x0);
  std::nth_element(ys.begin(), ys.begin() + static_cast<long>(ys.size() / 2), ys.end());
  return ys[ys.size() / 2];
}

std::vector<Piece> mergePieces(std::vector<Piece> pieces, const cv::Mat& ink, double il, double merge_gap) {
  std::sort(pieces.begin(), pieces.end(), [](const Piece& a, const Piece& b) { return a.x0 < b.x0; });
  std::vector<Piece> lines;
  const double maxDy = std::max(1.5, 0.15 * il);
  for (auto& p : pieces) {
    int best = -1;
    double bestDy = maxDy;
    for (int i = static_cast<int>(lines.size()) - 1; i >= 0; --i) {
      const Piece& l = lines[static_cast<std::size_t>(i)];
      if (p.x0 < l.x1 - 2) continue;
      const int gap = p.x0 - l.x1 - 1;
      if (gap > merge_gap * il) continue;
      // Short fragments (either side of a notehead) have unreliable
      // slopes: compare the heights at their facing ends.
      const double yl = endHeight(l, true), yp = endHeight(p, false);
      const double dy = std::abs(yl - yp);
      if (dy > bestDy) continue;
      const double ratio = std::max(l.thickness, p.thickness) / std::max(1.0, std::min(l.thickness, p.thickness));
      if (ratio > 2.5) continue;
      if (gap > 2) {
        int filled = 0;
        for (int x = l.x1 + 1; x < p.x0; ++x) {
          const double t = (x - l.x1) / static_cast<double>(p.x0 - l.x1);
          const double y = yl + t * (yp - yl);
          const int yi = static_cast<int>(std::lround(y));
          if (inkAt(ink, x, yi) || inkAt(ink, x, yi - 1) || inkAt(ink, x, yi + 1)) ++filled;
        }
        if (filled < 0.85 * gap) continue;
      }
      best = i;
      bestDy = dy;
    }
    if (best < 0) {
      lines.push_back(std::move(p));
      continue;
    }
    Piece& l = lines[static_cast<std::size_t>(best)];
    l.samples.insert(l.samples.end(), p.samples.begin(), p.samples.end());
    l.x1 = std::max(l.x1, p.x1);
    l.fit();
  }
  return lines;
}

/// A geometric fit of a physical line to one staff.
struct Fit {
  int staff = -1;
  double continuous = 0.0;
  int position = 0;
  double residual = 0.0;
  double il = 0.0;
  double slope = 0.0;  // relative to the staff lines
  std::string rejection;
};

/// A physical line found in the image (possibly in the regions of two staves).
struct Physical {
  Piece geom;
  std::vector<Fit> fits;
  BoundingBox bounds;
  // Decision
  std::vector<SymbolId> heads;
  int staff = -1;
  std::string rejection;
  double confidence = 0.0;
  bool ambiguous = false;
  std::vector<std::string> warnings;
  int alternative = -1;
  bool between = false;
};

BoundingBox boundsOf(const Piece& p) {
  double y0 = 1e18, y1 = -1e18;
  for (const auto& s : p.samples) {
    y0 = std::min(y0, s.y - s.thick / 2.0);
    y1 = std::max(y1, s.y + s.thick / 2.0);
  }
  const int top = static_cast<int>(std::floor(y0 + 0.5)), bottom = static_cast<int>(std::ceil(y1 - 0.5));
  return BoundingBox(p.x0, top, p.x1 - p.x0 + 1, std::max(1, bottom - top + 1));
}

double iou(const cv::Rect& a, const cv::Rect& b) {
  const double i = (a & b).area();
  return i / std::max(1.0, static_cast<double>(a.area() + b.area()) - i);
}

bool overlapsMostly(const BoundingBox& line, const BoundingBox& other, double fraction) {
  return (line & other).area() >= fraction * std::max(1, line.area());
}

/// An unrecognised notehead-sized blob on or beside the line (a notehead
/// the detector missed): a head-sized window, centred on the line or half
/// an interline above or below it, holding enough ink besides the line
/// (filled heads and hollow rings alike) and overlapping no known symbol.
bool missedHeadBlob(const cv::Mat& ink, const Piece& line, double il, const SymbolGraph& g) {
  const int w = std::max(3, static_cast<int>(std::lround(1.1 * il))), h = std::max(3, static_cast<int>(std::lround(0.8 * il)));
  const int half = static_cast<int>(std::ceil(line.thickness / 2.0)) + 1;
  const int step = std::max(1, w / 4);
  for (int x = line.x0; x + w - 1 <= line.x1 + w / 2; x += step) {
    for (double off : {0.0, -0.5, 0.5}) {
      const double cy = line.yAt(x + w / 2.0) + off * il;
      const cv::Rect r = cv::Rect(x, static_cast<int>(std::lround(cy - h / 2.0)), w, h) & cv::Rect(0, 0, ink.cols, ink.rows);
      if (r.area() < 0.8 * w * h) continue;
      int count = 0, total = 0;
      for (int yy = r.y; yy < r.y + r.height; ++yy) {
        for (int xx = r.x; xx < r.x + r.width; ++xx) {
          if (std::abs(yy - line.yAt(xx)) <= half) continue;  // the line itself
          ++total;
          count += ink.at<unsigned char>(yy, xx) != 0 ? 1 : 0;
        }
      }
      if (total == 0 || count < 0.35 * total) continue;
      bool known = false;
      for (const auto& s : g.symbols()) {
        if (s.type == SymbolType::kLedgerLine) continue;
        if ((s.bounds & r).area() > 0.2 * r.area()) known = true;
      }
      if (!known) return true;
    }
  }
  return false;
}

}  // namespace

// --- staff assignment (public) ---------------------------------------------------------

std::vector<StaffCandidate> staffCandidates(const SymbolGraph& graph, const StaffDetectionResult& staves,
                                            const MusicalSymbol& notehead, double max_distance) {
  return candidatesImpl(graph, staves, notehead, ledgerRefs(graph), max_distance);
}

std::vector<std::pair<SymbolId, double>> ledgerLineSupportedNoteheads(const SymbolGraph& graph,
                                                                      const StaffDetectionResult& staves,
                                                                      const MusicalSymbol& ledger) {
  std::vector<std::pair<SymbolId, double>> out;
  if (!validStaff(staves, ledger.staff_index)) return out;
  const Staff& st = staffAt(staves, ledger.staff_index);
  const LineRef ref = refOf(ledger);
  const Point c((ref.left.x + ref.right.x) / 2.0, (ref.left.y + ref.right.y) / 2.0);
  const double il = std::max(1.0, st.interlineAt(c.x));
  const int pos = 2 * static_cast<int>(std::lround(staffPosition(st, c) / 2.0));
  if (!isLedgerPosition(pos)) return out;
  const auto refs = ledgerRefs(graph);
  for (const auto* h : graph.ofType(SymbolType::kNotehead)) {
    const int staff = decide(*h, candidatesImpl(graph, staves, *h, refs, 8.0), 0.5).staff;
    if (staff != ledger.staff_index && h->staff_index != ledger.staff_index) continue;
    if (!supports(pos, quantizePosition(staffPosition(st, h->center)))) continue;
    if (!coversHead(ref, *h, il, 0.3)) continue;
    out.emplace_back(h->id, std::abs(h->center.x - c.x) / il);
  }
  std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
  return out;
}

// --- detection -------------------------------------------------------------------------

LedgerLineDetector::LedgerLineDetector(LedgerLineDetectionConfig config) : config_(std::move(config)) {}

Result<LedgerLineDetectionResult> LedgerLineDetector::detect(const RecognitionInput& input,
                                                             const SymbolGraph& graph) const {
  if (auto st = config_.validate(); !st) return st.error();
  if (auto st = input.validate(); !st) return st.error();
  const auto start = std::chrono::steady_clock::now();
  const LedgerLineDetectionConfig& cfg = config_;
  LedgerLineDetectionResult out;
  const cv::Mat& ink = input.staff_removed;
  const cv::Rect page(0, 0, ink.cols, ink.rows);
  const StaffDetectionResult& staves = input.staves;

  // Symbols whose horizontal strokes are not ledger lines.
  std::vector<std::pair<BoundingBox, const char*>> exclusions;
  for (const auto& s : graph.symbols()) {
    switch (s.type) {
      case SymbolType::kBeam: exclusions.emplace_back(s.bounds, "beam"); break;
      case SymbolType::kAccidental: exclusions.emplace_back(s.bounds, "accidental"); break;
      case SymbolType::kRest: exclusions.emplace_back(s.bounds, "rest"); break;
      case SymbolType::kClef: exclusions.emplace_back(s.bounds, "clef"); break;
      default: break;
    }
  }

  // 1. Thin horizontal strokes at the ledger positions above and below
  // every staff, following the local staff geometry.
  std::vector<Physical> lines;
  for (std::size_t si = 0; si < staves.staves.size(); ++si) {
    const Staff& st = staves.staves[si];
    const double il = st.geometry.interline > 1 ? st.geometry.interline : st.interlineAt((st.bounds.x + st.bounds.br().x) / 2.0);
    if (!(il > 2.0)) continue;
    const double lt = std::max(1.0, st.geometry.line_thickness);
    const int tmax = std::max(2, static_cast<int>(std::floor(std::min(cfg.max_thickness * il, cfg.thickness_factor * lt + 1.0))));
    const int kw = std::max(3, static_cast<int>(std::lround(cfg.min_segment * il)));
    const int x0 = std::max(0, static_cast<int>(st.geometry.left - 1.5 * il));
    const int x1 = std::min(ink.cols - 1, static_cast<int>(st.geometry.right + 1.5 * il));
    if (x1 - x0 < kw) continue;
    std::vector<int> positions;
    for (int k = 1; k <= cfg.max_ledger_count; ++k) {
      positions.push_back(8 + 2 * k);
      positions.push_back(-2 * k);
    }
    for (int pos : positions) {
      const StaffLine& edge = st.lines[pos > 8 ? 0 : Staff::kLineCount - 1];
      const auto cols = trackColumns(ink, st, pos, x0, x1, il, tmax);
      auto merged = mergePieces(piecesOf(cols, x0, kw), ink, il, cfg.merge_gap);
      for (auto& piece : merged) {
        Fit f;
        f.staff = static_cast<int>(si);
        f.il = il;
        const double len = (piece.x1 - piece.x0 + 1) / il;
        const double cx = (piece.x0 + piece.x1) / 2.0;
        const double cy = piece.yAt(cx);
        const double staffSlope = (edge.yAt(cx + il) - edge.yAt(cx - il)) / (2.0 * il);
        f.slope = std::abs(piece.b - staffSlope);
        f.continuous = staffPosition(st, Point(cx, cy));
        f.position = pos;
        f.residual = f.continuous - f.position;
        if (piece.thickness > tmax) f.rejection = "too_thick";
        else if (len < cfg.min_length) f.rejection = "too_short";
        else if (len > cfg.max_length) f.rejection = "too_long";
        else if (f.slope > cfg.max_slope) f.rejection = "sloped";
        else if (std::abs(f.residual) > cfg.position_tolerance) f.rejection = "off_position";
        const BoundingBox box = boundsOf(piece);
        // The same physical line seen from the neighbouring staff.
        Physical* same = nullptr;
        for (auto& l : lines) {
          if (iou(l.bounds, box) > 0.5) same = &l;
        }
        if (same) {
          same->fits.push_back(f);
          continue;
        }
        Physical ph;
        ph.geom = std::move(piece);
        ph.bounds = box;
        ph.fits.push_back(f);
        lines.push_back(std::move(ph));
      }
    }
  }

  // 2. Exclusions by known symbols.
  for (auto& l : lines) {
    for (const auto& [box, why] : exclusions) {
      if (overlapsMostly(l.bounds, box, 0.6)) {
        for (auto& f : l.fits) {
          if (f.rejection.empty()) f.rejection = why;
        }
      }
    }
  }
  auto okFit = [](const Physical& l, int staff) -> const Fit* {
    for (const auto& f : l.fits) {
      if (f.rejection.empty() && (staff < 0 || f.staff == staff)) return &f;
    }
    return nullptr;
  };

  // 3. Staff assignment of the noteheads with the geometric candidates as
  // ledger evidence.
  std::vector<LineRef> refs;
  for (const auto& l : lines) {
    if (!okFit(l, -1)) continue;
    LineRef r;
    r.left = Point(l.geom.x0, l.geom.yAt(l.geom.x0));
    r.right = Point(l.geom.x1, l.geom.yAt(l.geom.x1));
    r.thickness = l.geom.thickness;
    refs.push_back(r);
  }
  struct HeadInfo {
    const MusicalSymbol* head;
    Assignment assignment;
    std::vector<StaffCandidate> candidates;
  };
  std::vector<HeadInfo> heads;
  for (const auto* h : graph.ofType(SymbolType::kNotehead)) {
    HeadInfo hi{h, {}, candidatesImpl(graph, staves, *h, refs, cfg.max_staff_distance)};
    hi.assignment = decide(*h, hi.candidates, cfg.assignment_margin);
    heads.push_back(std::move(hi));
  }

  // 4. Notehead association and acceptance.
  for (auto& l : lines) {
    const Fit* any = okFit(l, -1);
    if (!any) {
      l.rejection = l.fits.front().rejection;
      continue;
    }
    LineRef ref;
    ref.left = Point(l.geom.x0, l.geom.yAt(l.geom.x0));
    ref.right = Point(l.geom.x1, l.geom.yAt(l.geom.x1));
    std::map<int, int> votes;
    double hx0 = 1e18, hx1 = -1e18;
    for (const auto& hi : heads) {
      const int s = hi.assignment.staff;
      if (s < 0) continue;
      const Fit* f = okFit(l, s);
      if (!f) continue;
      const Staff& st = staffAt(staves, s);
      const int q = quantizePosition(staffPosition(st, hi.head->center));
      if (!supports(f->position, q)) continue;
      if (!coversHead(ref, *hi.head, f->il, cfg.min_head_overlap)) continue;
      l.heads.push_back(hi.head->id);
      ++votes[s];
      hx0 = std::min(hx0, static_cast<double>(hi.head->bounds.x));
      hx1 = std::max(hx1, static_cast<double>(hi.head->bounds.br().x - 1));
      if (hi.assignment.status == StaffAssignmentStatus::kAmbiguous) l.ambiguous = true;
    }
    if (!l.heads.empty()) {
      int bestVotes = 0;
      for (const auto& [s, v] : votes) {
        if (v > bestVotes) {
          bestVotes = v;
          l.staff = s;
        }
      }
      if (votes.size() > 1) l.warnings.push_back("its noteheads are assigned to different staves");
      const Fit* f = okFit(l, l.staff);
      // Heads the line spans next to it (the other head of a second) also
      // explain its length.
      const Staff& lst = staffAt(staves, l.staff);
      for (const auto& hi : heads) {
        if (hi.assignment.staff != l.staff) continue;
        const double hp = staffPosition(lst, hi.head->center);
        if (std::abs(hp - f->position) > 1.5) continue;
        if (!coversHead(ref, *hi.head, f->il, 0.5)) continue;
        hx0 = std::min(hx0, static_cast<double>(hi.head->bounds.x));
        hx1 = std::max(hx1, static_cast<double>(hi.head->bounds.br().x - 1));
      }
      if (l.geom.x0 < hx0 - cfg.max_overhang * f->il || l.geom.x1 > hx1 + cfg.max_overhang * f->il) {
        l.rejection = "overhang";
        l.heads.clear();
        continue;
      }
    } else {
      // No notehead needs it: a tenuto, an underline or a missed notehead.
      const Fit* f = any;
      for (const auto& fit : l.fits) {
        if (fit.rejection.empty() && std::abs(fit.residual) < std::abs(f->residual)) f = &fit;
      }
      if (cfg.keep_unassociated_with_blob && missedHeadBlob(ink, l.geom, f->il, graph)) {
        l.staff = f->staff;
        l.ambiguous = true;
        l.warnings.push_back("no recognised notehead uses it; an unrecognised notehead-sized blob touches it");
      } else {
        l.rejection = "no_notehead";
        continue;
      }
    }
    const Fit* f = okFit(l, l.staff);
    for (const auto& fit : l.fits) {
      if (fit.staff != l.staff && fit.rejection.empty()) l.alternative = fit.staff;
    }
    // Between the staves of one system.
    const Staff& st = staffAt(staves, l.staff);
    for (std::size_t k = 0; k < staves.staves.size(); ++k) {
      const Staff& o = staves.staves[k];
      if (static_cast<int>(k) == l.staff || o.system_index != st.system_index) continue;
      const double cx = (l.geom.x0 + l.geom.x1) / 2.0, cy = l.geom.yAt(cx);
      const double top = std::min(st.lines[4].yAt(cx), o.lines[4].yAt(cx));
      const double bottom = std::max(st.lines[0].yAt(cx), o.lines[0].yAt(cx));
      if (cy > top && cy < bottom) l.between = true;
    }
    const double lt = std::max(1.0, st.geometry.line_thickness);
    const double len = (l.geom.x1 - l.geom.x0 + 1) / f->il;
    const double fThick = l.geom.thickness <= 2.0 * lt + 1.0 ? 1.0 : 0.75;
    const double fPos = 1.0 - 0.5 * std::abs(f->residual) / cfg.position_tolerance;
    const double fSlope = 1.0 - 0.4 * f->slope / cfg.max_slope;
    const double fLen = len >= 1.2 && len <= 3.6 ? 1.0 : 0.8;
    const double fAssoc = l.heads.empty() ? 0.5 : 1.0;
    l.confidence = clampConfidence(fThick * fPos * fSlope * fLen * fAssoc);
    if (l.confidence < cfg.min_confidence) {
      l.rejection = "low_confidence";
      l.heads.clear();
      continue;
    }
    if (l.ambiguous && !l.heads.empty()) l.warnings.push_back("the staff of its noteheads is ambiguous");
  }

  // Inner rungs of a ladder: a line no recognised notehead needs is kept
  // (ambiguous) when the next ledger line farther out, above the same
  // stretch, was kept — the notehead those lines serve was not recognised.
  for (bool changed = true; changed;) {
    changed = false;
    for (auto& l : lines) {
      if (l.rejection != "no_notehead") continue;
      for (const auto& fit : l.fits) {
        if (!fit.rejection.empty()) continue;
        const int outer = fit.position + (fit.position > 0 ? 2 : -2);
        const Physical* support = nullptr;
        for (const auto& m : lines) {
          if (!m.rejection.empty() || m.staff != fit.staff) continue;
          const Fit* mf = okFit(m, m.staff);
          if (!mf || mf->position != outer) continue;
          const int ov = std::min(l.geom.x1, m.geom.x1) - std::max(l.geom.x0, m.geom.x0) + 1;
          const int shorter = std::min(l.geom.x1 - l.geom.x0, m.geom.x1 - m.geom.x0) + 1;
          if (ov >= 0.5 * shorter) support = &m;
        }
        if (!support) continue;
        l.rejection.clear();
        l.staff = fit.staff;
        l.ambiguous = true;
        l.confidence = clampConfidence(0.9 * support->confidence);
        l.warnings.push_back("no recognised notehead uses it; it continues a ledger ladder kept farther out");
        changed = true;
        break;
      }
    }
  }

  // 5. Results in reading order.
  std::vector<const Physical*> accepted;
  for (const auto& l : lines) {
    if (l.rejection.empty()) accepted.push_back(&l);
    if (!cfg.keep_rejected && !l.rejection.empty()) continue;
    LedgerLineCandidate c;
    c.bounds = l.bounds;
    c.left = Point(l.geom.x0, l.geom.yAt(l.geom.x0));
    c.right = Point(l.geom.x1, l.geom.yAt(l.geom.x1));
    const Fit* f = l.rejection.empty() ? okFit(l, l.staff) : &l.fits.front();
    c.staff_index = f->staff;
    c.thickness = l.geom.thickness;
    c.length = (l.geom.x1 - l.geom.x0 + 1) / f->il;
    c.slope = f->slope;
    c.continuous_position = f->continuous;
    c.position = f->position;
    c.score = l.confidence;
    c.accepted = l.rejection.empty();
    c.rejection = l.rejection;
    out.candidates.push_back(c);
  }
  std::sort(accepted.begin(), accepted.end(), [](const Physical* a, const Physical* b) {
    if (a->staff != b->staff) return a->staff < b->staff;
    if (a->geom.x0 != b->geom.x0) return a->geom.x0 < b->geom.x0;
    return a->bounds.y < b->bounds.y;
  });
  std::uint32_t next = 1;
  for (const Physical* l : accepted) {
    const Fit* f = okFit(*l, l->staff);
    LedgerLine g;
    g.id = SymbolId{SymbolType::kLedgerLine, next++};
    g.page_index = input.page_index;
    g.staff_index = l->staff;
    g.system_index = staffAt(staves, l->staff).system_index;
    g.bounds = l->bounds;
    g.left = Point(l->geom.x0, l->geom.yAt(l->geom.x0));
    g.right = Point(l->geom.x1, l->geom.yAt(l->geom.x1));
    g.thickness = l->geom.thickness;
    g.interline = f->il;
    g.length = (l->geom.x1 - l->geom.x0 + 1) / f->il;
    g.continuous_position = f->continuous;
    g.position = f->position;
    g.residual = f->residual;
    g.confidence = l->confidence;
    g.status = l->ambiguous ? RecognitionStatus::kAmbiguous : RecognitionStatus::kRecognized;
    g.noteheads = l->heads;
    g.between_staves = l->between;
    g.alternative_staff = l->alternative;
    g.warnings = l->warnings;
    out.ledger_lines.push_back(std::move(g));
  }

  // 6. Staff reassignments and remaining ambiguity.
  int missing = 0;
  for (const auto& hi : heads) {
    const MusicalSymbol& h = *hi.head;
    if (hi.assignment.status == StaffAssignmentStatus::kAmbiguous) out.ambiguous_noteheads.push_back(h.id);
    const bool automatic = h.origin == SymbolOrigin::kAutomatic && !h.user_edited && !h.verified;
    if (automatic && hi.assignment.staff >= 0 && hi.assignment.status == StaffAssignmentStatus::kAutomatic &&
        hi.assignment.staff != h.staff_index) {
      out.reassignments.push_back({h.id, h.staff_index, hi.assignment.staff});
    }
    for (const auto& c : hi.candidates) {
      if (c.staff_index == hi.assignment.staff && c.ledgers_found < c.ledgers_required) ++missing;
    }
  }
  if (!out.ambiguous_noteheads.empty()) {
    out.warnings.push_back(std::to_string(out.ambiguous_noteheads.size()) +
                           " notehead(s) with an ambiguous staff assignment (alternatives kept)");
  }
  if (missing > 0) {
    out.warnings.push_back(std::to_string(missing) + " notehead(s) outside the staff lack ledger line evidence");
  }
  out.elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  NAVASYNC_LOG(kDebug, "ledger", "page " << input.page_index << ": " << out.ledger_lines.size() << " ledger lines of "
                                         << out.candidates.size() << " candidates");
  return out;
}

// --- graph integration -----------------------------------------------------------------

MusicalSymbol toSymbol(const LedgerLine& l, const CoordinateTransform& transform) {
  MusicalSymbol s;
  s.id = l.id;
  s.type = SymbolType::kLedgerLine;
  s.subtype = l.position >= 10 ? "above" : "below";
  s.page_index = l.page_index;
  s.staff_index = l.staff_index;
  s.bounds = l.bounds;
  s.center = Point((l.left.x + l.right.x) / 2.0, (l.left.y + l.right.y) / 2.0);
  s.original_bounds = mapRectToSource(transform, s.bounds);
  s.original_center = transform.toSource(s.center);
  s.confidence = l.confidence;
  s.status = l.status;
  s.attributes = {{"position", static_cast<double>(l.position)},
                  {"position_continuous", l.continuous_position},
                  {"residual", l.residual},
                  {"side", l.position >= 10 ? 1.0 : -1.0},
                  {"left_x", l.left.x},
                  {"left_y", l.left.y},
                  {"right_x", l.right.x},
                  {"right_y", l.right.y},
                  {"thickness_px", l.thickness},
                  {"length_interlines", l.length},
                  {"interline", l.interline},
                  {"between_staves", l.between_staves ? 1.0 : 0.0},
                  {"alternative_staff", static_cast<double>(l.alternative_staff)}};
  return s;
}

void applyLedgerLines(SymbolGraph& graph, const LedgerLineDetectionResult& result, const StaffDetectionResult& staves,
                      const CoordinateTransform& transform) {
  for (const auto& l : result.ledger_lines) {
    graph.add(toSymbol(l, transform));
    for (const auto& h : l.noteheads) {
      if (graph.find(h)) {
        graph.relate({l.id, h, RelationshipKind::kLedgerLineNotehead, l.confidence, false, false});
      }
    }
  }
  for (const auto& r : result.reassignments) {
    const MusicalSymbol* h = graph.find(r.notehead);
    if (!h || h->user_edited || h->verified || !validStaff(staves, r.to_staff)) continue;
    MusicalSymbol copy = *h;
    copy.staff_index = r.to_staff;
    setAttr(copy, "staff_step", staffAt(staves, r.to_staff).stepAt(copy.center.y, copy.center.x));
    graph.replace(copy);
  }
}

void deriveLedgerLineAttributes(MusicalSymbol& s, const StaffDetectionResult& staves) {
  auto [l, r] = endsOf(s);
  // End points outside the box (after a move without remapping) follow it.
  if (l.x < s.bounds.x - 1 || r.x > s.bounds.br().x || l.y < s.bounds.y - 1 || l.y > s.bounds.br().y ||
      r.y < s.bounds.y - 1 || r.y > s.bounds.br().y) {
    const double cy = s.bounds.y + (s.bounds.height - 1) / 2.0;
    l = Point(s.bounds.x, cy);
    r = Point(s.bounds.x + s.bounds.width - 1, cy);
  }
  setAttr(s, "left_x", l.x);
  setAttr(s, "left_y", l.y);
  setAttr(s, "right_x", r.x);
  setAttr(s, "right_y", r.y);
  if (!hasAttr(s, "thickness_px")) setAttr(s, "thickness_px", std::max(1, s.bounds.height));
  const Point c((l.x + r.x) / 2.0, (l.y + r.y) / 2.0);
  if (!validStaff(staves, s.staff_index)) {
    s.subtype = "unknown";
    for (const char* k : {"position", "position_continuous", "residual", "side"}) {
      std::erase_if(s.attributes, [&](const auto& kv) { return kv.first == k; });
    }
    return;
  }
  const Staff& st = staffAt(staves, s.staff_index);
  const double il = st.interlineAt(c.x);
  const double cp = staffPosition(st, c);
  const int pos = cp > 4.0 ? std::max(10, 2 * static_cast<int>(std::lround(cp / 2.0)))
                           : std::min(-2, 2 * static_cast<int>(std::lround(cp / 2.0)));
  setAttr(s, "position", pos);
  setAttr(s, "position_continuous", cp);
  setAttr(s, "residual", cp - pos);
  setAttr(s, "side", pos >= 10 ? 1.0 : -1.0);
  setAttr(s, "interline", il);
  setAttr(s, "length_interlines", il > 0 ? (r.x - l.x + 1) / il : 0.0);
  s.subtype = pos >= 10 ? "above" : "below";
}

// --- warnings ------------------------------------------------------------------------------

namespace {

struct LedgerIssue {
  std::string code;
  std::string message;
};

std::vector<LedgerIssue> ledgerIssues(const SymbolGraph& g, const StaffDetectionResult& staves, const MusicalSymbol& s) {
  std::vector<LedgerIssue> out;
  const std::string id = s.id.str();
  std::vector<const MusicalSymbol*> heads;
  for (const auto& r : g.relationships()) {
    if (r.kind == RelationshipKind::kLedgerLineNotehead && r.from == s.id) {
      if (const MusicalSymbol* h = g.find(r.to)) heads.push_back(h);
    }
  }
  if (heads.empty()) {
    out.push_back({"ledger_line_without_notehead", "ledger line " + id + " is not associated with a notehead"});
  }
  if (!validStaff(staves, s.staff_index)) {
    if (s.staff_index >= 0) out.push_back({"ledger_line_invalid_staff", "ledger line " + id + " refers to a missing staff"});
    return out;
  }
  const Staff& st = staffAt(staves, s.staff_index);
  const auto ref = refOf(s);
  const Point c((ref.left.x + ref.right.x) / 2.0, (ref.left.y + ref.right.y) / 2.0);
  const double cp = staffPosition(st, c);
  const int pos = 2 * static_cast<int>(std::lround(cp / 2.0));
  if (cp > -1.0 && cp < 9.0) {
    out.push_back({"ledger_line_inside_staff", "ledger line " + id + " lies inside the staff (position " +
                                                   std::to_string(quantizePosition(cp)) + ")"});
  } else if (std::abs(cp - pos) > 0.45) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.2f", cp);
    out.push_back({"ledger_line_off_position",
                   "ledger line " + id + " lies between ledger positions (position " + buf + ") — check it"});
  }
  const double il = st.interlineAt(c.x);
  for (const MusicalSymbol* h : heads) {
    const int q = quantizePosition(staffPosition(st, h->center));
    if (!supports(pos, q) || !coversHead(ref, *h, il, 0.2)) {
      out.push_back({"ledger_association_implausible", "ledger line " + id + " is associated with " + h->id.str() +
                                                           ", which does not need a ledger line at position " +
                                                           std::to_string(pos) + " there — check it"});
    }
  }
  return out;
}

}  // namespace

std::vector<std::string> ledgerLineWarnings(const SymbolGraph& graph, const StaffDetectionResult& staves,
                                            const MusicalSymbol& ledger) {
  std::vector<std::string> out;
  for (auto& i : ledgerIssues(graph, staves, ledger)) out.push_back(std::move(i.message));
  return out;
}

// --- extended staff geometry -------------------------------------------------------------

const NoteheadGeometry* ExtendedStaffGeometry::notehead(const SymbolId& id) const {
  for (const auto& n : noteheads) {
    if (n.notehead == id) return &n;
  }
  return nullptr;
}

const LedgerLineGeometry* ExtendedStaffGeometry::ledgerLine(const SymbolId& id) const {
  for (const auto& l : ledger_lines) {
    if (l.id == id) return &l;
  }
  return nullptr;
}

ExtendedStaffGeometry buildExtendedStaffGeometry(const SymbolGraph& graph, const StaffDetectionResult& staves,
                                                 const CoordinateTransform& transform, std::size_t page_index,
                                                 const LedgerLineDetectionConfig& config) {
  ExtendedStaffGeometry geo;
  geo.page_index = page_index;
  const auto refs = ledgerRefs(graph);
  std::map<SymbolId, const MusicalSymbol*> ledgerSyms;
  for (const auto* s : graph.ofType(SymbolType::kLedgerLine)) ledgerSyms[s->id] = s;
  std::map<SymbolId, std::vector<SymbolId>> ledgersOfHead, headsOfLedger;
  for (const auto& r : graph.relationships()) {
    if (r.kind != RelationshipKind::kLedgerLineNotehead) continue;
    ledgersOfHead[r.to].push_back(r.from);
    headsOfLedger[r.from].push_back(r.to);
  }

  geo.staves.resize(staves.staves.size());
  for (std::size_t i = 0; i < staves.staves.size(); ++i) {
    auto& es = geo.staves[i];
    es.staff_index = static_cast<int>(i);
    es.system_index = staves.staves[i].system_index;
    es.interline = staves.staves[i].geometry.interline;
    es.line_thickness = staves.staves[i].geometry.line_thickness;
  }
  std::vector<std::set<int>> observed(staves.staves.size()), inferred(staves.staves.size());

  // Ledger lines.
  for (const auto& [id, s] : ledgerSyms) {
    LedgerLineGeometry lg;
    lg.id = id;
    lg.page_index = s->page_index;
    lg.staff_index = s->staff_index;
    lg.evidence = s->origin == SymbolOrigin::kManual ? LedgerEvidence::kManual : LedgerEvidence::kDetected;
    lg.verified = s->verified;
    lg.user_edited = s->user_edited;
    lg.confidence = s->confidence;
    lg.status = s->status;
    lg.bounds = s->bounds;
    lg.original_bounds = s->original_bounds;
    std::tie(lg.left, lg.right) = endsOf(*s);
    lg.original_left = transform.toSource(lg.left);
    lg.original_right = transform.toSource(lg.right);
    lg.noteheads = headsOfLedger[id];
    lg.warnings = ledgerLineWarnings(graph, staves, *s);
    if (validStaff(staves, s->staff_index)) {
      const Staff& st = staffAt(staves, s->staff_index);
      lg.system_index = st.system_index;
      lg.continuous_position = staffPosition(st, Point((lg.left.x + lg.right.x) / 2.0, (lg.left.y + lg.right.y) / 2.0));
      lg.position = lg.continuous_position > 4.0 ? std::max(10, 2 * static_cast<int>(std::lround(lg.continuous_position / 2.0)))
                                                 : std::min(-2, 2 * static_cast<int>(std::lround(lg.continuous_position / 2.0)));
      lg.residual = lg.continuous_position - lg.position;
      if (s->attribute("deleted", 0) == 0) observed[static_cast<std::size_t>(s->staff_index)].insert(lg.position);
      auto& es = geo.staves[static_cast<std::size_t>(s->staff_index)];
      es.min_position = std::min(es.min_position, lg.position);
      es.max_position = std::max(es.max_position, lg.position);
    }
    geo.ledger_lines.push_back(std::move(lg));
  }

  // Noteheads.
  int ambiguous = 0, missingHeads = 0, unassigned = 0;
  for (const auto* h : graph.ofType(SymbolType::kNotehead)) {
    NoteheadGeometry ng;
    ng.notehead = h->id;
    ng.page_index = h->page_index;
    ng.graph_staff_index = h->staff_index;
    ng.center = h->center;
    ng.original_center = h->original_center;
    ng.candidates = candidatesImpl(graph, staves, *h, refs, config.max_staff_distance);
    const Assignment a = decide(*h, ng.candidates, config.assignment_margin);
    ng.assignment = a.status;
    ng.staff_index = validStaff(staves, a.staff) ? a.staff : -1;
    if (ng.staff_index < 0) ng.assignment = StaffAssignmentStatus::kUnassigned;
    ng.ledger_lines = ledgersOfHead[h->id];
    if (ng.staff_index < 0) {
      ++unassigned;
      ng.uncertainty = 1.0;
      ng.reference = "none";
      ng.warnings.push_back("not assigned to a staff");
      geo.noteheads.push_back(std::move(ng));
      continue;
    }
    const Staff& st = staffAt(staves, ng.staff_index);
    ng.system_index = st.system_index;
    const double x = h->center.x;
    const double il = st.interlineAt(x);
    double cp = staffPosition(st, h->center);
    ng.reference = cp >= -1.0 && cp <= 9.0 ? "staff_lines" : "extrapolated";
    // Outside the staff: measure from the nearest observed ledger line of
    // this staff that covers the head (follows local spacing and curvature).
    if (ng.reference == "extrapolated") {
      const LineRef* nearest = nullptr;
      int nearestPos = 0;
      double nearestD = 1e18;
      for (const auto& r : refs) {
        if (r.staff != ng.staff_index || x < r.left.x - 0.3 * il || x > r.right.x + 0.3 * il) continue;
        const double lp = staffPosition(st, Point(x, lineYAt(r, x)));
        const int lpos = 2 * static_cast<int>(std::lround(lp / 2.0));
        if (!isLedgerPosition(lpos) || std::abs(lp - lpos) > config.position_tolerance) continue;
        if (std::abs(lpos - cp) < nearestD) {
          nearestD = std::abs(lpos - cp);
          nearest = &r;
          nearestPos = lpos;
        }
      }
      if (nearest && nearestD <= 3.0) {
        // Local half interline: between two observed ledger lines when
        // there are, else the staff's at this column.
        double half = il / 2.0;
        for (const auto& r : refs) {
          if (&r == nearest || r.staff != ng.staff_index || x < r.left.x - 0.3 * il || x > r.right.x + 0.3 * il) continue;
          const double lp = staffPosition(st, Point(x, lineYAt(r, x)));
          const int lpos = 2 * static_cast<int>(std::lround(lp / 2.0));
          if (std::abs(lpos - nearestPos) == 2 && std::abs(lp - lpos) <= config.position_tolerance) {
            half = std::abs(lineYAt(r, x) - lineYAt(*nearest, x)) / 2.0;
          }
        }
        if (half > 0.5) {
          cp = nearestPos + (lineYAt(*nearest, x) - h->center.y) / half;
          ng.reference = "ledger_line";
          ng.reference_ledger = nearest->id;
        }
      }
    }
    ng.continuous_position = cp;
    ng.position = quantizePosition(cp);
    ng.residual = cp - ng.position;
    double u = std::min(1.0, 2.0 * std::abs(ng.residual));
    if (std::abs(ng.residual) > 0.35) {
      char buf[96];
      std::snprintf(buf, sizeof buf, "position %.2f lies between a line and a space", cp);
      ng.warnings.push_back(buf);
    }
    const auto req = requiredLedgerPositions(ng.position);
    int missing = 0;
    for (std::size_t k = 0; k < req.size(); ++k) {
      RequiredLedger rl;
      rl.position = req[k];
      rl.y = yForPosition(st, req[k], x);
      // Prefer a ledger associated with the head, else any covering line.
      const LineRef* found = nullptr;
      for (const auto& lid : ng.ledger_lines) {
        for (const auto& r : refs) {
          if (r.id != lid) continue;
          const double lp = staffPosition(st, Point(x, lineYAt(r, x)));
          if (std::abs(lp - req[k]) <= 1.0) found = &r;
        }
      }
      if (!found) found = ledgerAt(refs, st, req[k], x, il, static_cast<int>(k));
      if (found) {
        rl.ledger = found->id;
        rl.evidence = found->manual ? LedgerEvidence::kManual : LedgerEvidence::kDetected;
      } else {
        rl.evidence = LedgerEvidence::kInferred;
        ++missing;
        inferred[static_cast<std::size_t>(ng.staff_index)].insert(req[k]);
        ng.warnings.push_back("no ledger line observed at position " + std::to_string(req[k]) + " (inferred only)");
      }
      ng.required_ledgers.push_back(rl);
    }
    if (missing > 0) {
      ++missingHeads;
      u = std::max(u, 0.3);
    }
    for (const auto& lid : ng.ledger_lines) {
      bool needed = false;
      for (const auto& rl : ng.required_ledgers) needed = needed || (rl.ledger && *rl.ledger == lid);
      if (!needed) ng.warnings.push_back("associated ledger line " + lid.str() + " is not required at this position");
    }
    if (ng.assignment == StaffAssignmentStatus::kAmbiguous) {
      ++ambiguous;
      u = std::max(u, 0.5);
      std::string alts;
      for (const auto& c : ng.candidates) {
        if (c.staff_index != ng.staff_index) alts += (alts.empty() ? "" : ", ") + std::to_string(c.staff_index);
      }
      ng.warnings.push_back("staff assignment is ambiguous (also possible: staff " + alts + ")");
    }
    if (ng.graph_staff_index != ng.staff_index) {
      ng.warnings.push_back("the recognised staff (" + std::to_string(ng.graph_staff_index) +
                            ") differs from the staff supported by the current evidence");
    }
    ng.uncertainty = u;
    auto& es = geo.staves[static_cast<std::size_t>(ng.staff_index)];
    ++es.notehead_count;
    if (ng.assignment == StaffAssignmentStatus::kAmbiguous) ++es.ambiguous_noteheads;
    es.min_position = std::min(es.min_position, ng.position);
    es.max_position = std::max(es.max_position, ng.position);
    geo.noteheads.push_back(std::move(ng));
  }
  for (std::size_t i = 0; i < geo.staves.size(); ++i) {
    geo.staves[i].observed_ledger_positions.assign(observed[i].begin(), observed[i].end());
    for (int p : inferred[i]) {
      if (!observed[i].contains(p)) geo.staves[i].inferred_ledger_positions.push_back(p);
    }
  }
  if (ambiguous > 0) geo.warnings.push_back(std::to_string(ambiguous) + " notehead(s) with an ambiguous staff assignment");
  if (missingHeads > 0) geo.warnings.push_back(std::to_string(missingHeads) + " notehead(s) with inferred ledger positions only");
  if (unassigned > 0) geo.warnings.push_back(std::to_string(unassigned) + " notehead(s) without staff");
  return geo;
}

// --- recalculation -----------------------------------------------------------------------

Result<LedgerRecalculation> planLedgerRecalculation(const RecognitionInput& input, const SymbolGraph& corrected,
                                                    const std::vector<MusicalSymbol>& deleted, bool redetect,
                                                    const LedgerLineDetectionConfig& config) {
  if (auto st = config.validate(); !st) return st.error();
  LedgerRecalculation plan;
  auto userOwned = [](const MusicalSymbol& s) {
    return s.origin == SymbolOrigin::kManual || s.user_edited || s.verified;
  };
  // The graph the new detection sees: no ledger lines (the detector ignores them).
  SymbolGraph base;
  for (const auto& s : corrected.symbols()) {
    if (s.type != SymbolType::kLedgerLine) base.add(s);
  }
  for (const auto& r : corrected.relationships()) {
    if (base.find(r.from) && base.find(r.to)) base.relate(r);
  }
  std::vector<const MusicalSymbol*> kept;
  for (const auto* s : corrected.ofType(SymbolType::kLedgerLine)) {
    if (redetect && !userOwned(*s)) plan.removed.push_back(s->id);
    else kept.push_back(s);
  }
  LedgerLineDetectionResult detection;
  if (redetect) {
    auto d = LedgerLineDetector(config).detect(input, base);
    if (!d) return d.error();
    detection = std::move(d).value();
    for (const auto& l : detection.ledger_lines) {
      bool dup = false;
      for (const auto* k : kept) dup = dup || iou(k->bounds, l.bounds) > 0.3;
      if (dup) continue;
      bool wasDeleted = false;
      for (const auto& del : deleted) {
        if (del.type != SymbolType::kLedgerLine) continue;
        const double side = std::max(1, std::min(del.bounds.height, l.bounds.height));
        const double dy = std::abs((del.bounds.y + del.bounds.height / 2.0) - (l.bounds.y + l.bounds.height / 2.0));
        const bool xOverlap = std::min(del.bounds.br().x, l.bounds.br().x) - std::max(del.bounds.x, l.bounds.x) >
                              0.5 * std::min(del.bounds.width, l.bounds.width);
        wasDeleted = wasDeleted || iou(del.bounds, l.bounds) > 0.3 || (xOverlap && dy <= std::max(3.0, 1.5 * side));
      }
      if (wasDeleted) {
        ++plan.suppressed;
        continue;
      }
      plan.added.push_back(toSymbol(l, input.transform));
      plan.added_noteheads.push_back(l.noteheads);
    }
  }
  // Associations of the ledger lines that stay, from the current geometry.
  std::vector<LineRef> refs;
  for (const auto* k : kept) refs.push_back(refOf(*k));
  for (const auto& a : plan.added) refs.push_back(refOf(a));
  std::map<SymbolId, Assignment> assigned;
  for (const auto* h : corrected.ofType(SymbolType::kNotehead)) {
    assigned[h->id] = decide(*h, candidatesImpl(corrected, input.staves, *h, refs, config.max_staff_distance),
                             config.assignment_margin);
  }
  for (const auto* k : kept) {
    if (k->attribute("deleted", 0) != 0) continue;
    const LineRef ref = refOf(*k);
    std::set<SymbolId> want;
    if (validStaff(input.staves, k->staff_index)) {
      const Staff& st = staffAt(input.staves, k->staff_index);
      const Point c((ref.left.x + ref.right.x) / 2.0, (ref.left.y + ref.right.y) / 2.0);
      const double cp = staffPosition(st, c);
      const int pos = 2 * static_cast<int>(std::lround(cp / 2.0));
      const double il = st.interlineAt(c.x);
      for (const auto* h : corrected.ofType(SymbolType::kNotehead)) {
        if (assigned[h->id].staff != k->staff_index) continue;
        const int q = quantizePosition(staffPosition(st, h->center));
        if (supports(pos, q) && coversHead(ref, *h, il, config.min_head_overlap)) want.insert(h->id);
      }
    }
    std::set<SymbolId> have;
    for (const auto& r : corrected.relationships()) {
      if (r.kind != RelationshipKind::kLedgerLineNotehead || r.from != k->id) continue;
      have.insert(r.to);
      if (!r.manual && !want.contains(r.to)) plan.unrelated.push_back(r);
    }
    for (const auto& h : want) {
      if (!have.contains(h)) plan.related.push_back({k->id, h, RelationshipKind::kLedgerLineNotehead, 0.8, false, false});
    }
  }
  return plan;
}

}  // namespace navasync
