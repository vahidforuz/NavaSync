#include "navasync/correction/manual_symbols.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <string>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "navasync/recognition/symbol_recognition.hpp"

namespace navasync {

// --- attributes ------------------------------------------------------------------------

void setSymbolAttribute(MusicalSymbol& s, const std::string& key, double value) {
  for (auto& [k, v] : s.attributes) {
    if (k == key) {
      v = value;
      return;
    }
  }
  s.attributes.emplace_back(key, value);
}

bool hasSymbolAttribute(const MusicalSymbol& s, std::string_view key) {
  return std::any_of(s.attributes.begin(), s.attributes.end(), [&](const auto& a) { return a.first == key; });
}

void eraseSymbolAttribute(MusicalSymbol& s, std::string_view key) {
  std::erase_if(s.attributes, [&](const auto& a) { return a.first == key; });
}

namespace {

const Staff* staffOf(const StaffDetectionResult& staves, int index) {
  for (const auto& st : staves.staves) {
    if (st.index == index) return &st;
  }
  return nullptr;
}

int nearestEven(double step) { return 2 * static_cast<int>(std::lround(step / 2.0)); }

int flagCount(const std::string& subtype) {
  if (subtype == "double") return 2;
  if (subtype == "triple") return 3;
  if (subtype == "quadruple") return 4;
  return 1;
}

std::string flagSubtypeOf(int count) {
  switch (count) {
    case 2: return "double";
    case 3: return "triple";
    case 4: return "quadruple";
    default: return "single";
  }
}

/// Expected heavy pattern of a barline type ("" = any).
std::string expectedPattern(BarlineType t) {
  switch (t) {
    case BarlineType::kSingle: return "T";
    case BarlineType::kDouble: return "TT";
    case BarlineType::kFinal:
    case BarlineType::kEndRepeat: return "TH";
    case BarlineType::kStartRepeat: return "HT";
    case BarlineType::kEndStartRepeat: return "THT";
    case BarlineType::kUnknown: break;
  }
  return "";
}

/// Barline attributes: staves covered, lines consistent with the type and
/// the box, system start, interline.
void deriveBarline(MusicalSymbol& s, const StaffDetectionResult& staves, const std::set<std::string>& keep) {
  auto set = [&](const std::string& k, double v) {
    if (!keep.contains(k)) setSymbolAttribute(s, k, v);
  };
  // Staves: explicit first/last staff win; otherwise the staves the box
  // covers, unless the user chose a staff outside them.
  if (keep.contains("first_staff") || keep.contains("last_staff")) {
    int first = static_cast<int>(std::lround(s.attribute("first_staff", s.staff_index)));
    int last = static_cast<int>(std::lround(s.attribute("last_staff", first)));
    if (last < first) std::swap(first, last);
    setSymbolAttribute(s, "first_staff", first);
    setSymbolAttribute(s, "last_staff", last);
    if (s.staff_index < first || s.staff_index > last) s.staff_index = first;
  } else {
    auto [first, last] = stavesCoveredBy(staves, s.bounds);
    if (first < 0 || (s.staff_index >= 0 && (s.staff_index < first || s.staff_index > last))) {
      first = last = s.staff_index;
    }
    s.staff_index = first;
    set("first_staff", first);
    set("last_staff", last);
  }
  const Staff* st = staffOf(staves, s.staff_index);
  const double il = st ? st->interlineAt(s.center.x) : interlineNear(staves, s.center, 20.0);
  set("interline", il);
  if (!keep.contains("system_start")) {
    set("system_start", st && s.bounds.x <= st->bounds.x + 0.5 * il ? 1.0 : 0.0);
  }
  if (!hasSymbolAttribute(s, "connected")) set("connected", 1.0);
  // Lines: kept when they match the type and lie in the box, else drawn
  // from the type.
  BarlineType type = BarlineType::kUnknown;
  (void)parseBarlineType(s.subtype, type);
  auto lines = barlineLines(s);
  std::string pattern;
  for (const auto& l : lines) pattern += l.heavy ? 'H' : 'T';
  const std::string want = expectedPattern(type);
  bool fits = hasSymbolAttribute(s, "lines") && (want.empty() || pattern == want ||
                                                 (type == BarlineType::kEndStartRepeat && pattern == "HH"));
  const double x0 = s.bounds.x - 1.0, x1 = s.bounds.x + s.bounds.width;
  for (const auto& l : lines) fits = fits && l.x >= x0 && l.x <= x1;
  if (!fits && !keep.contains("lines")) {
    double thin = 0;
    for (const auto& l : lines) thin = (!l.heavy && (thin == 0 || l.width < thin)) ? l.width : thin;
    lines = synthesizeBarlineLines(type, s.bounds, thin, il);
  }
  for (auto& l : lines) {
    l.top = std::max<double>(l.top, s.bounds.y);
    l.bottom = std::min<double>(l.bottom, s.bounds.y + s.bounds.height - 1);
    if (l.bottom < l.top) {
      l.top = s.bounds.y;
      l.bottom = s.bounds.y + s.bounds.height - 1;
    }
    l.width = std::min<double>(l.width, s.bounds.width);
  }
  if (!keep.contains("lines")) setBarlineLines(s, lines);
}

}  // namespace

void deriveAttributes(MusicalSymbol& s, const StaffDetectionResult& staves, const std::set<std::string>& keep) {
  auto set = [&](const std::string& k, double v) {
    if (!keep.contains(k)) setSymbolAttribute(s, k, v);
  };
  auto erase = [&](const std::string& k) {
    if (!keep.contains(k)) eraseSymbolAttribute(s, k);
  };
  const Staff* staff = staffOf(staves, s.staff_index);
  const double il = staff ? staff->interlineAt(s.center.x) : interlineNear(staves, s.center, 20.0);
  switch (s.type) {
    case SymbolType::kNotehead:
      if (staff) set("staff_step", staff->stepAt(s.center.y, s.center.x));
      else erase("staff_step");
      break;
    case SymbolType::kRest: {
      if (staff) set("staff_step", staff->stepAt(s.center.y, s.center.x));
      else erase("staff_step");
      // Whole rests hang from a line, half rests sit on one.
      if (staff && s.subtype == "whole") set("line_step", nearestEven(staff->stepAt(s.bounds.y, s.center.x)));
      else if (staff && s.subtype == "half")
        set("line_step", nearestEven(staff->stepAt(s.bounds.y + s.bounds.height, s.center.x)));
      else erase("line_step");
      const int hooks = s.subtype == "eighth" ? 1 : s.subtype == "sixteenth" ? 2 : s.subtype == "thirty_second" ? 3 : 0;
      if (hooks > 0) set("hooks", hooks);
      else erase("hooks");
      break;
    }
    case SymbolType::kClef: {
      // Reference line of the clef's shape (step 0 = top line, 8 = bottom).
      static const std::map<std::string, std::pair<int, int>, std::less<>> kRef = {
          {"treble", {0, 6}}, {"bass", {1, 2}}, {"alto", {2, 4}}, {"tenor", {2, 2}}};
      if (auto it = kRef.find(s.subtype); it != kRef.end()) {
        set("shape", it->second.first);
        set("reference_step", it->second.second);
        set("reference_line", (8 - it->second.second) / 2 + 1);  // lines counted from the bottom
      }
      if (staff) {
        set("measured_step", staff->stepAt(s.center.y, s.center.x));
        set("change", s.center.x > staff->bounds.x + 4.0 * il ? 1.0 : 0.0);
      } else {
        erase("measured_step");
      }
      if (!hasSymbolAttribute(s, "small")) set("small", 0.0);
      break;
    }
    case SymbolType::kFlag:
      set("count", flagCount(s.subtype));
      if (!hasSymbolAttribute(s, "stem_up")) set("stem_up", 1.0);
      break;
    case SymbolType::kStem:
      set("length_interlines", il > 0 ? s.bounds.height / il : 0.0);
      set("width_px", s.bounds.width);
      break;
    case SymbolType::kAccidental: {
      AccidentalType t = AccidentalType::kUnknown;
      (void)parseAccidentalType(s.subtype, t);
      set("semitones", semitoneAlteration(t));
      const Point ref = accidentalReferencePoint(t, s.bounds);
      set("reference_x", ref.x);
      set("reference_y", ref.y);
      set("interline", il);
      if (staff) set("staff_step", staff->stepAt(ref.y, ref.x));
      else erase("staff_step");
      if (!hasSymbolAttribute(s, "context")) set("context", static_cast<double>(static_cast<int>(AccidentalContext::kLocal)));
      if (!hasSymbolAttribute(s, "courtesy")) set("courtesy", 0.0);
      if (!hasSymbolAttribute(s, "parenthesized")) set("parenthesized", 0.0);
      break;
    }
    case SymbolType::kBarline: deriveBarline(s, staves, keep); break;
    case SymbolType::kLedgerLine: deriveLedgerLineAttributes(s, staves); break;
    case SymbolType::kRepeatDot:
    case SymbolType::kAugmentationDot:
      if (staff) set("staff_step", staff->stepAt(s.center.y, s.center.x));
      else erase("staff_step");
      break;
    default:
      break;
  }
}

/// Points stored as attributes (stem ends, beam ends: keys "*_x"/"*_y")
/// follow a moved or resized box; the beam slope is recomputed.
void remapPointAttributes(MusicalSymbol& s, const BoundingBox& from, const std::set<std::string>& keep) {
  const BoundingBox& to = s.bounds;
  auto mapX = [&](double x) { return from.width > 0 ? to.x + (x - from.x) * to.width / static_cast<double>(from.width) : to.x; };
  auto mapY = [&](double y) {
    return from.height > 0 ? to.y + (y - from.y) * to.height / static_cast<double>(from.height) : to.y;
  };
  for (auto& [k, v] : s.attributes) {
    if (keep.contains(k) || k.size() < 3) continue;
    const std::string_view tail(k.data() + k.size() - 2, 2);
    if (tail == "_x") v = mapX(v);
    else if (tail == "_y") v = mapY(v);
  }
  if (s.type == SymbolType::kBeam && !keep.contains("slope")) {
    const double dx = s.attribute("right_x") - s.attribute("left_x");
    if (std::abs(dx) > 0) setSymbolAttribute(s, "slope", (s.attribute("right_y") - s.attribute("left_y")) / dx);
  }
}

std::pair<Point, Point> stemEnds(const MusicalSymbol& stem) {
  if (hasSymbolAttribute(stem, "free_end_y") && hasSymbolAttribute(stem, "head_end_y")) {
    return {Point(stem.attribute("free_end_x", stem.center.x), stem.attribute("free_end_y")),
            Point(stem.attribute("head_end_x", stem.center.x), stem.attribute("head_end_y"))};
  }
  const Point top(stem.center.x, stem.bounds.y), bottom(stem.center.x, stem.bounds.y + stem.bounds.height);
  if (stem.subtype == "down") return {bottom, top};
  return {top, bottom};
}

namespace {

bool inkAt(const cv::Mat& m, int x, int y) {
  return x >= 0 && y >= 0 && x < m.cols && y < m.rows && m.at<unsigned char>(y, x) != 0;
}

/// Vertical ink run through (x, y) in `m` (allowing `gap` blank rows),
/// limited to [lo, hi]; {y, y-1} when (x, y) is blank.
std::pair<int, int> verticalRun(const cv::Mat& m, int x, int y, int lo, int hi, int gap) {
  if (!inkAt(m, x, y)) return {y, y - 1};
  int t = y, b = y;
  for (int k = y - 1, blank = 0; k >= lo && blank <= gap; --k) {
    if (inkAt(m, x, k)) {
      t = k;
      blank = 0;
    } else {
      ++blank;
    }
  }
  for (int k = y + 1, blank = 0; k <= hi && blank <= gap; ++k) {
    if (inkAt(m, x, k)) {
      b = k;
      blank = 0;
    } else {
      ++blank;
    }
  }
  return {t, b};
}

/// Thickness of a horizontal-ish stroke at column x near y (vertical run
/// length), or `fallback` when the run is implausible.
double strokeThickness(const cv::Mat& m, double x, double y, double il, double fallback) {
  const int cx = static_cast<int>(std::lround(x));
  for (int d = 0; d <= static_cast<int>(0.4 * il); ++d) {
    for (int sgn : {1, -1}) {
      const int yy = static_cast<int>(std::lround(y)) + sgn * d;
      if (!inkAt(m, cx, yy)) continue;
      const auto [t, b] = verticalRun(m, cx, yy, yy - static_cast<int>(il), yy + static_cast<int>(il), 0);
      const double len = b - t + 1;
      if (len >= 0.25 * il && len <= 1.0 * il) return len;
      return fallback;
    }
  }
  return fallback;
}

Status checkPoint(const RecognitionInput& in, Point p) {
  if (p.x < 0 || p.y < 0 || p.x >= in.binary.cols || p.y >= in.binary.rows) {
    return makeError(ErrorCode::kInvalidArgument, "the point lies outside the page");
  }
  return okStatus();
}

MusicalSymbol manualSymbol(const RecognitionInput& in, SymbolType type) {
  MusicalSymbol s;
  s.type = type;
  s.page_index = in.page_index;
  s.origin = SymbolOrigin::kManual;
  return s;
}

void setBox(MusicalSymbol& s, const BoundingBox& box) {
  s.bounds = box;
  s.center = Point(box.x + box.width / 2.0, box.y + box.height / 2.0);
}

std::string fmt(double v) {
  char buf[32];
  std::snprintf(buf, sizeof buf, "%.0f", v);
  return buf;
}

}  // namespace

// --- stems -----------------------------------------------------------------------------

Result<SymbolProposal> proposeStem(const RecognitionInput& in, const SymbolGraph& graph, Point a, Point b, bool snap) {
  if (auto st = in.validate(); !st) return st.error();
  if (auto st = checkPoint(in, a); !st) return st.error();
  if (auto st = checkPoint(in, b); !st) return st.error();
  const Point mid((a.x + b.x) / 2, (a.y + b.y) / 2);
  const double il = interlineNear(in.staves, mid, 20.0);
  const bool click = std::hypot(a.x - b.x, a.y - b.y) < 0.5 * il;
  double top = click ? mid.y - 0.25 * il : std::min(a.y, b.y);
  double bottom = click ? mid.y + 0.25 * il : std::max(a.y, b.y);
  const int defaultWidth = std::max(2, static_cast<int>(std::lround(1.2 * std::max(1.0, in.staves.global_line_thickness))));
  int left = static_cast<int>(std::lround(mid.x - defaultWidth / 2.0)), right = left + defaultWidth - 1;

  SymbolProposal out;
  out.method = "manual";
  out.message = "Stem drawn by hand.";
  if (snap) {
    // Staff lines cross every column alike, so the binary page (with lines)
    // keeps stems that staff removal cut.
    const cv::Mat& ink = in.binary;
    const int y0 = std::clamp(static_cast<int>(top), 0, ink.rows - 1);
    const int y1 = std::clamp(static_cast<int>(bottom), 0, ink.rows - 1);
    const int x0 = std::max(0, static_cast<int>(std::floor(mid.x - 0.5 * il)));
    const int x1 = std::min(ink.cols - 1, static_cast<int>(std::ceil(mid.x + 0.5 * il)));
    std::vector<int> count(static_cast<std::size_t>(x1 - x0 + 1), 0);
    int best = -1, bestCount = 0;
    for (int x = x0; x <= x1; ++x) {
      int c = 0;
      for (int y = y0; y <= y1; ++y) c += inkAt(ink, x, y) ? 1 : 0;
      count[static_cast<std::size_t>(x - x0)] = c;
      // Ties go to the column nearest the line.
      if (c > bestCount || (c == bestCount && best >= 0 && std::abs(x - mid.x) < std::abs(best - mid.x))) {
        bestCount = c;
        best = x;
      }
    }
    const int span = y1 - y0 + 1;
    bool found = false;
    if (best >= 0 && bestCount >= std::max(2, static_cast<int>(0.6 * span))) {
      int l = best, r = best;
      auto cnt = [&](int x) { return count[static_cast<std::size_t>(x - x0)]; };
      while (l - 1 >= x0 && cnt(l - 1) >= 0.6 * bestCount) --l;
      while (r + 1 <= x1 && cnt(r + 1) >= 0.6 * bestCount) ++r;
      if (r - l + 1 <= std::max(3.0, 0.4 * il)) {
        // Follow the ink of the stem's central column up and down.
        const int extend = static_cast<int>((click ? 4.0 : 0.75) * il);
        const int seed = [&] {
          for (int d = 0; d <= span; ++d) {
            const int yy = (y0 + y1) / 2 + ((d % 2) ? -(d + 1) / 2 : d / 2);
            if (inkAt(ink, best, yy)) return yy;
          }
          return (y0 + y1) / 2;
        }();
        auto [t, bt] = verticalRun(ink, best, seed, y0 - extend, y1 + extend, 2);
        if (bt - t + 1 >= 1.5 * il) {
          top = t;
          bottom = bt;
          left = l;
          right = r;
          found = true;
          out.method = "ink";
          out.message = "Snapped to the vertical ink at x = " + fmt(best) + " (" + fmt(bt - t + 1) + " px long).";
        }
      }
    }
    if (!found) out.message = "No stem-like vertical ink near the line: the stem is placed as drawn.";
  }
  if (bottom - top < 2) return makeError(ErrorCode::kInvalidArgument, "draw the stem as a vertical line along it");

  MusicalSymbol& s = out.symbol = manualSymbol(in, SymbolType::kStem);
  setBox(s, BoundingBox(left, static_cast<int>(std::lround(top)), right - left + 1,
                        static_cast<int>(std::lround(bottom - top)) + 1));
  const double cx = s.center.x;

  // Noteheads touching the stem; the side (top/bottom) with heads closest
  // to its end is the head end.
  struct Touch {
    const MusicalSymbol* head;
    bool atBottom;
    double distance;  // to that end
  };
  std::vector<Touch> touches;
  for (const auto& h : graph.symbols()) {
    if (h.type != SymbolType::kNotehead) continue;
    const bool horiz = left <= h.bounds.x + h.bounds.width + 0.25 * il && right >= h.bounds.x - 0.25 * il;
    const bool vert = h.center.y >= top - 0.6 * il && h.center.y <= bottom + 0.6 * il;
    if (!horiz || !vert) continue;
    const bool lower = h.center.y > s.center.y;
    touches.push_back({&h, lower, lower ? std::abs(bottom - h.center.y) : std::abs(h.center.y - top)});
  }
  std::string dir = "unknown";
  if (!touches.empty()) {
    const auto nearest = std::min_element(touches.begin(), touches.end(),
                                          [](const Touch& x, const Touch& y) { return x.distance < y.distance; });
    dir = nearest->atBottom ? "up" : "down";
  }
  s.subtype = dir;
  const bool up = dir != "down";
  const Point headEnd(cx, up ? bottom : top), freeEnd(cx, up ? top : bottom);
  int linked = 0;
  const MusicalSymbol* nearestHead = nullptr;
  double nearestD = 1e9;
  for (const auto& t : touches) {
    if (t.atBottom != up) continue;  // heads at the free end belong to other stems
    out.links.push_back({t.head->id, RelationshipKind::kNoteheadStem, false, "touches the stem's head end"});
    ++linked;
    if (t.distance < nearestD) {
      nearestD = t.distance;
      nearestHead = t.head;
    }
  }
  s.staff_index = nearestHead && nearestHead->staff_index >= 0 ? nearestHead->staff_index
                                                                : associateStaff(in.staves, headEnd).staff_index;
  s.attributes = {{"length_interlines", 0.0},
                  {"width_px", 0.0},
                  {"slant", 0.0},
                  {"head_end_x", headEnd.x},
                  {"head_end_y", headEnd.y},
                  {"free_end_x", freeEnd.x},
                  {"free_end_y", freeEnd.y},
                  {"gaps", 0.0},
                  {"noteheads", static_cast<double>(linked)}};
  deriveAttributes(s, in.staves);
  out.staff = associateStaff(in.staves, headEnd);
  out.staff.staff_index = s.staff_index;
  out.duplicates = findDuplicates(graph, SymbolType::kStem, s.bounds);
  if (dir == "unknown") out.message += " No notehead touches it: direction unknown.";
  else out.message += " Direction " + dir + " (" + std::to_string(linked) + " notehead(s) at its end).";
  return out;
}

// --- beams -----------------------------------------------------------------------------

Result<SymbolProposal> proposeBeam(const RecognitionInput& in, const SymbolGraph& graph,
                                   std::optional<std::pair<Point, Point>> line, const std::vector<SymbolId>& stemIds) {
  if (auto st = in.validate(); !st) return st.error();
  if (!line && stemIds.empty()) return makeError(ErrorCode::kInvalidArgument, "a beam needs a line or stems");
  std::vector<const MusicalSymbol*> stems;
  for (const auto& id : stemIds) {
    const MusicalSymbol* s = graph.find(id);
    if (!s || s->type != SymbolType::kStem) return makeError(ErrorCode::kInvalidArgument, id.str() + " is not a stem");
    stems.push_back(s);
  }
  Point a, b;
  if (line) {
    a = line->first;
    b = line->second;
    if (a.x > b.x) std::swap(a, b);
    if (auto st = checkPoint(in, a); !st) return st.error();
    if (auto st = checkPoint(in, b); !st) return st.error();
  }
  const Point ref = line ? Point((a.x + b.x) / 2, (a.y + b.y) / 2) : stemEnds(*stems.front()).first;
  const double il = interlineNear(in.staves, ref, 20.0);
  if (line && b.x - a.x < 0.5 * il) {
    return makeError(ErrorCode::kInvalidArgument, "draw the beam from its left end to its right end");
  }
  auto lineY = [&](double x) { return a.y + (b.y - a.y) * (x - a.x) / (b.x - a.x); };

  SymbolProposal out;
  if (line && stems.empty()) {
    // Stems crossed by (or ending at) the line.
    for (const auto& s : graph.symbols()) {
      if (s.type != SymbolType::kStem) continue;
      const double x = s.center.x;
      if (x < a.x - 0.3 * il || x > b.x + 0.3 * il) continue;
      const double y = lineY(std::clamp(x, a.x, b.x));
      if (y >= s.bounds.y - 0.5 * il && y <= s.bounds.y + s.bounds.height + 0.5 * il) stems.push_back(&s);
    }
  }
  std::sort(stems.begin(), stems.end(), [](const auto* x, const auto* y) { return x->center.x < y->center.x; });
  int upVotes = 0;
  for (const auto* s : stems) {
    const auto [free, head] = stemEnds(*s);
    upVotes += free.y < head.y ? 1 : -1;
  }
  const bool up = upVotes >= 0;

  // Level: drawn line → 1 + beams on these stems nearer their free ends;
  // stems only → the lowest level none of their beams uses.
  std::set<SymbolId> outer;
  std::set<int> used;
  for (const auto* s : stems) {
    for (const auto& r : graph.relationshipsOf(s->id)) {
      if (r.kind != RelationshipKind::kBeamStem || r.to != s->id) continue;
      const MusicalSymbol* beam = graph.find(r.from);
      if (!beam) continue;
      used.insert(static_cast<int>(beam->attribute("level", 1)));
      if (line) {
        const double mine = lineY(std::clamp(s->center.x, a.x, b.x));
        if (up ? beam->center.y < mine : beam->center.y > mine) outer.insert(beam->id);
      }
    }
  }
  int level = static_cast<int>(outer.size()) + 1;
  if (!line) {
    level = 1;
    while (used.contains(level)) ++level;
  }

  if (!line) {
    const double offset = (level - 1) * 0.75 * il * (up ? 1.0 : -1.0);
    a = stemEnds(*stems.front()).first;
    b = stems.size() > 1 ? stemEnds(*stems.back()).first : Point(a.x + 1.2 * il, a.y);
    a.y += offset;
    b.y += offset;
    out.method = "stems";
    out.message = "Beam joining the free ends of " + std::to_string(stems.size()) + " stem(s), level " +
                  std::to_string(level) + ".";
  } else {
    out.method = "manual";
    out.message = "Beam drawn by hand, crossing " + std::to_string(stems.size()) + " stem(s), level " +
                  std::to_string(level) + ".";
  }
  const double thickness = strokeThickness(in.binary, (a.x + b.x) / 2, (a.y + b.y) / 2, il, 0.5 * il);

  MusicalSymbol& s = out.symbol = manualSymbol(in, SymbolType::kBeam);
  const double y0 = std::min(a.y, b.y) - thickness / 2, y1 = std::max(a.y, b.y) + thickness / 2;
  setBox(s, BoundingBox(static_cast<int>(std::lround(a.x)), static_cast<int>(std::lround(y0)),
                        std::max(1, static_cast<int>(std::lround(b.x - a.x))),
                        std::max(1, static_cast<int>(std::lround(y1 - y0)))));
  s.subtype = stems.size() >= 2 ? "full" : "partial";
  s.attributes = {{"level", static_cast<double>(level)},
                  {"group", 0.0},
                  {"slope", (b.y - a.y) / std::max(1.0, b.x - a.x)},
                  {"thickness_px", thickness},
                  {"left_x", a.x},
                  {"left_y", a.y},
                  {"right_x", b.x},
                  {"right_y", b.y},
                  {"stems", static_cast<double>(stems.size())}};
  for (const auto* st : stems) {
    out.links.push_back({st->id, RelationshipKind::kBeamStem, true, "the beam crosses the stem"});
  }
  s.staff_index = !stems.empty() && stems.front()->staff_index >= 0 ? stems.front()->staff_index
                                                                     : associateStaff(in.staves, s.center).staff_index;
  out.staff = associateStaff(in.staves, s.center);
  out.staff.staff_index = s.staff_index;
  for (const auto& id : findDuplicates(graph, SymbolType::kBeam, s.bounds)) {
    const MusicalSymbol* d = graph.find(id);
    if (d && static_cast<int>(d->attribute("level", 1)) == level) out.duplicates.push_back(id);
  }
  if (stems.empty()) out.message += " No stem found under it: link the stems afterwards.";
  return out;
}

// --- flags -----------------------------------------------------------------------------

Result<SymbolProposal> proposeFlag(const RecognitionInput& in, const SymbolGraph& graph, std::optional<SymbolId> stemId,
                                   std::optional<Point> point, int count) {
  if (auto st = in.validate(); !st) return st.error();
  const MusicalSymbol* stem = nullptr;
  if (stemId) {
    stem = graph.find(*stemId);
    if (!stem || stem->type != SymbolType::kStem) {
      return makeError(ErrorCode::kInvalidArgument, stemId->str() + " is not a stem");
    }
  } else if (point) {
    const double il = interlineNear(in.staves, *point, 20.0);
    double bestD = 2.5 * il;
    for (const auto& s : graph.symbols()) {
      if (s.type != SymbolType::kStem) continue;
      const Point free = stemEnds(s).first;
      // Distance to the stem's upper half towards the free end, or inside it.
      const double d = s.bounds.contains(cv::Point(static_cast<int>(point->x), static_cast<int>(point->y)))
                           ? 0.0
                           : std::hypot(point->x - free.x, point->y - free.y);
      if (d < bestD) {
        bestD = d;
        stem = &s;
      }
    }
    if (!stem) return makeError(ErrorCode::kInvalidArgument, "no stem near the point: add the stem first");
  } else {
    return makeError(ErrorCode::kInvalidArgument, "a flag needs a stem or a point");
  }
  count = std::clamp(count, 1, 4);
  const auto [free, head] = stemEnds(*stem);
  const bool up = free.y < head.y;
  const double il = interlineNear(in.staves, free, 20.0);
  const double stemLen = std::abs(head.y - free.y);
  const double len = std::min(std::max(stemLen - 0.5 * il, 1.0 * il), (2.4 + 0.8 * (count - 1)) * il);
  const int x = stem->bounds.x + stem->bounds.width;
  cv::Rect region(x, static_cast<int>(std::lround(up ? free.y : free.y - len)), static_cast<int>(std::lround(1.2 * il)),
                  static_cast<int>(std::lround(len)));
  region &= cv::Rect(0, 0, in.binary.cols, in.binary.rows);
  if (region.area() <= 0) return makeError(ErrorCode::kInvalidArgument, "the stem's free end lies on the page edge");

  SymbolProposal out;
  out.method = "manual";
  out.message = "Flag on " + stem->id.str() + " (stem " + (up ? "up" : "down") + ").";
  // Fit the box to the ink beside the stem (staff lines removed).
  const cv::Mat ink = in.staff_mask.empty() ? in.staff_removed : healStaffGaps(in.staff_removed, in.staff_mask);
  std::vector<cv::Point> pts;
  cv::findNonZero(ink(region), pts);
  BoundingBox box = region;
  if (static_cast<double>(pts.size()) >= 0.08 * region.area()) {
    cv::Rect fit = cv::boundingRect(pts);
    fit.x += region.x;
    fit.y += region.y;
    if (fit.width >= 0.4 * il && fit.height >= 0.8 * il) {
      box = cv::Rect(x, fit.y, fit.x + fit.width - x, fit.height);
      out.method = "ink";
      out.message += " Box fitted to the ink.";
    }
  }
  MusicalSymbol& s = out.symbol = manualSymbol(in, SymbolType::kFlag);
  setBox(s, box);
  s.subtype = flagSubtypeOf(count);
  s.staff_index = stem->staff_index;
  s.attributes = {{"count", static_cast<double>(count)}, {"stem_up", up ? 1.0 : 0.0}};
  out.links.push_back({stem->id, RelationshipKind::kFlagStem, true, "the flag hangs from the stem's free end"});
  out.staff = associateStaff(in.staves, s.center);
  out.staff.staff_index = s.staff_index;
  for (const auto& r : graph.relationshipsOf(stem->id)) {
    if (r.kind == RelationshipKind::kFlagStem && r.to == stem->id) out.duplicates.push_back(r.from);
  }
  for (const auto& id : findDuplicates(graph, SymbolType::kFlag, s.bounds)) {
    if (std::find(out.duplicates.begin(), out.duplicates.end(), id) == out.duplicates.end()) out.duplicates.push_back(id);
  }
  return out;
}

// --- relationship suggestions --------------------------------------------------------

namespace {

/// Distance (interlines) of a notehead from a stem's head end, if the head
/// touches the stem there; nullopt otherwise.
std::optional<double> headOnStem(const MusicalSymbol& head, const MusicalSymbol& stem, double il) {
  const double tol = 0.3 * il;
  const int sl = stem.bounds.x, sr = stem.bounds.x + stem.bounds.width;
  const int hl = head.bounds.x, hr = head.bounds.x + head.bounds.width;
  if (sl > hr + tol || sr < hl - tol) return std::nullopt;
  const double top = stem.bounds.y - 0.6 * il, bottom = stem.bounds.y + stem.bounds.height + 0.6 * il;
  if (head.center.y < top || head.center.y > bottom) return std::nullopt;
  const auto [free, headEnd] = stemEnds(stem);
  const double dHead = std::abs(head.center.y - headEnd.y), dFree = std::abs(head.center.y - free.y);
  if (stem.subtype != "unknown" && dFree < dHead) return std::nullopt;  // at the beam/flag end
  const double gap = std::max({0.0, static_cast<double>(sl - hr), static_cast<double>(hl - sr)});
  return (gap + dHead) / il;
}

/// Beam end points (attributes, else the box's diagonal).
std::pair<Point, Point> beamLine(const MusicalSymbol& b) {
  if (hasSymbolAttribute(b, "left_x") && hasSymbolAttribute(b, "right_x")) {
    return {Point(b.attribute("left_x"), b.attribute("left_y")), Point(b.attribute("right_x"), b.attribute("right_y"))};
  }
  const double cy = b.center.y;
  return {Point(b.bounds.x, cy), Point(b.bounds.x + b.bounds.width, cy)};
}

std::optional<double> beamOnStem(const MusicalSymbol& beam, const MusicalSymbol& stem, double il) {
  const auto [l, r] = beamLine(beam);
  const double x = stem.center.x;
  if (x < l.x - 0.4 * il || x > r.x + 0.4 * il) return std::nullopt;
  const double t = r.x > l.x ? std::clamp((x - l.x) / (r.x - l.x), 0.0, 1.0) : 0.5;
  const double y = l.y + t * (r.y - l.y);
  const double top = stem.bounds.y - 0.5 * il, bottom = stem.bounds.y + stem.bounds.height + 0.5 * il;
  if (y < top || y > bottom) return std::nullopt;
  return std::abs(y - stemEnds(stem).first.y) / il;
}

std::optional<double> flagOnStem(const MusicalSymbol& flag, const MusicalSymbol& stem, double il) {
  const double stemRight = stem.bounds.x + stem.bounds.width;
  const double dx = std::abs(flag.bounds.x - stemRight);
  if (dx > 0.6 * il) return std::nullopt;
  const Point free = stemEnds(stem).first;
  const double top = flag.bounds.y - 0.75 * il, bottom = flag.bounds.y + flag.bounds.height + 0.75 * il;
  if (free.y < top || free.y > bottom) return std::nullopt;
  const double dy = std::min(std::abs(free.y - flag.bounds.y), std::abs(free.y - (flag.bounds.y + flag.bounds.height)));
  return (dx + dy) / il;
}

}  // namespace

Result<LinkSuggestions> suggestLinks(const StaffDetectionResult& staves, const SymbolGraph& graph, const SymbolId& id) {
  const MusicalSymbol* x = graph.find(id);
  if (!x) return makeError(ErrorCode::kInvalidArgument, "unknown symbol " + id.str());
  LinkSuggestions out;
  out.id = id;
  out.staff = associateStaff(staves, x->center);
  const double il = interlineNear(staves, x->center, 20.0);
  auto add = [&](const MusicalSymbol& other, RelationshipKind kind, bool xIsFrom, double d, const char* reason) {
    const SymbolId& from = xIsFrom ? x->id : other.id;
    const SymbolId& to = xIsFrom ? other.id : x->id;
    if (graph.hasRelationship(from, to, kind) || other.page_index != x->page_index) return;
    out.links.push_back({other.id, kind, xIsFrom, reason, d});
  };
  for (const auto& o : graph.symbols()) {
    if (o.id == x->id) continue;
    switch (x->type) {
      case SymbolType::kNotehead:
        if (o.type == SymbolType::kStem) {
          if (auto d = headOnStem(*x, o, il)) add(o, RelationshipKind::kNoteheadStem, true, *d, "the head touches the stem's head end");
        }
        break;
      case SymbolType::kStem:
        if (o.type == SymbolType::kNotehead) {
          if (auto d = headOnStem(o, *x, il)) add(o, RelationshipKind::kNoteheadStem, false, *d, "the head touches the stem's head end");
        } else if (o.type == SymbolType::kBeam) {
          if (auto d = beamOnStem(o, *x, il)) add(o, RelationshipKind::kBeamStem, false, *d, "the beam crosses the stem");
        } else if (o.type == SymbolType::kFlag) {
          if (auto d = flagOnStem(o, *x, il)) add(o, RelationshipKind::kFlagStem, false, *d, "the flag starts at the stem's free end");
        }
        break;
      case SymbolType::kBeam:
        if (o.type == SymbolType::kStem) {
          if (auto d = beamOnStem(*x, o, il)) add(o, RelationshipKind::kBeamStem, true, *d, "the beam crosses the stem");
        }
        break;
      case SymbolType::kFlag:
        if (o.type == SymbolType::kStem) {
          if (auto d = flagOnStem(*x, o, il)) add(o, RelationshipKind::kFlagStem, true, *d, "the flag starts at the stem's free end");
        }
        break;
      default:
        break;
    }
  }
  if (x->type == SymbolType::kAccidental) {
    for (const auto& l : accidentalLinkSuggestions(graph, *x, il, 0.5)) {
      if (const MusicalSymbol* o = graph.find(l.other)) add(*o, l.kind, true, l.distance, "the notehead is right of the accidental at its height");
    }
  } else if (x->type == SymbolType::kLedgerLine) {
    for (const auto& [head, d] : ledgerLineSupportedNoteheads(graph, staves, *x)) {
      if (const MusicalSymbol* o = graph.find(head)) {
        add(*o, RelationshipKind::kLedgerLineNotehead, true, d, "the notehead needs a ledger line at this position");
      }
    }
  }
  if (x->type == SymbolType::kNotehead) {
    // Ledger lines this head needs.
    for (const auto* l : graph.ofType(SymbolType::kLedgerLine)) {
      for (const auto& [head, d] : ledgerLineSupportedNoteheads(graph, staves, *l)) {
        if (head == x->id) add(*l, RelationshipKind::kLedgerLineNotehead, false, d, "the head needs this ledger line");
      }
    }
    // Accidentals that would alter this head.
    for (const auto* a : graph.ofType(SymbolType::kAccidental)) {
      for (const auto& l : accidentalLinkSuggestions(graph, *a, interlineNear(staves, a->center, 20.0), 0.5)) {
        if (l.other == x->id) add(*a, l.kind, false, l.distance, "the accidental is left of the head at its height");
      }
    }
  }
  std::sort(out.links.begin(), out.links.end(), [](const auto& a, const auto& b) { return a.distance < b.distance; });
  return out;
}

// --- boxes drawn by the user -----------------------------------------------------------

Result<SymbolProposal> describeSymbol(const RecognitionInput& in, const RecognitionConfig& config,
                                      const SymbolGraph& graph, MusicalSymbol sym) {
  if (auto st = in.validate(); !st) return st.error();
  if ((sym.bounds & cv::Rect(0, 0, in.binary.cols, in.binary.rows)).area() <= 0) {
    return makeError(ErrorCode::kInvalidArgument, "the box lies outside the page");
  }
  SymbolProposal p;
  p.method = "manual";
  sym.page_index = in.page_index;
  sym.origin = SymbolOrigin::kManual;
  sym.id = {};
  p.staff = associateStaff(in.staves, sym.center);
  sym.staff_index = p.staff.staff_index;
  p.message = "Manually drawn " + std::string(toString(sym.type)) + ".";
  if (sym.type == SymbolType::kNotehead && sym.subtype.empty()) {
    const cv::Mat healed = in.staff_mask.empty() ? in.staff_removed : healStaffGaps(in.staff_removed, in.staff_mask);
    sym.subtype = estimateNoteheadFill(healed, sym.bounds).first;
  }
  if ((sym.type == SymbolType::kClef || sym.type == SymbolType::kRest) && sym.subtype.empty()) {
    const int il = static_cast<int>(interlineNear(in.staves, sym.center, 20.0));
    const cv::Rect window(sym.bounds.x - il, sym.bounds.y - il, sym.bounds.width + 2 * il, sym.bounds.height + 2 * il);
    auto r = recognizeWindow(in, config, window,
                             {sym.type == SymbolType::kClef ? RecognitionStage::kClefs : RecognitionStage::kRests});
    const MusicalSymbol* best = nullptr;
    if (r) {
      for (const auto& c : r->graph.symbols()) {
        if (c.type != sym.type || c.subtype == "unknown") continue;
        if ((c.bounds & sym.bounds).area() < 0.3 * std::min(c.bounds.area(), sym.bounds.area())) continue;
        if (!best || c.confidence > best->confidence) best = &c;
      }
    }
    if (best) {
      sym.subtype = best->subtype;
      p.method = "detector";
      p.detector_confidence = best->confidence;
      p.message = "The " + std::string(toString(sym.type)) + " recogniser reads this box as " + best->subtype + ".";
    } else {
      sym.subtype = sym.type == SymbolType::kClef ? "treble" : "quarter";
      p.message += " Not recognised automatically: choose its class.";
    }
  }
  if (sym.type == SymbolType::kAccidental) {
    const double il = interlineNear(in.staves, sym.center, 20.0);
    if (sym.subtype.empty()) {
      // Classify the ink inside the box (staff lines removed, gaps healed).
      const cv::Mat healed = in.staff_mask.empty() ? in.staff_removed : healStaffGaps(in.staff_removed, in.staff_mask);
      const cv::Rect box = sym.bounds & cv::Rect(0, 0, healed.cols, healed.rows);
      const AccidentalClassification c = classifyAccidentalGlyph(healed(box), il, config.accidental.template_weight);
      if (c.type != AccidentalType::kUnknown && c.score >= 0.3) {
        sym.subtype = std::string(toString(c.type));
        p.method = "detector";
        p.detector_confidence = c.score;
        p.message = "The accidental classifier reads this box as " + sym.subtype + ".";
      } else {
        sym.subtype = "sharp";
        p.message += " Not recognised automatically: choose its class.";
      }
    }
    deriveAttributes(sym, in.staves);
    p.links = accidentalLinkSuggestions(graph, sym, il);
  }
  deriveAttributes(sym, in.staves);
  p.duplicates = findDuplicates(graph, sym.type, sym.bounds);
  p.symbol = std::move(sym);
  return p;
}

std::vector<ProposedLink> accidentalLinkSuggestions(const SymbolGraph& graph, const MusicalSymbol& acc, double il,
                                                    double ambiguity) {
  AccidentalType t = AccidentalType::kUnknown;
  (void)parseAccidentalType(acc.subtype, t);
  if (t == AccidentalType::kUnknown) t = AccidentalType::kSharp;
  AccidentalRecognitionConfig cfg;
  // A little more tolerant than the automatic association (the user decides).
  cfg.max_association_dy = 0.6;
  cfg.max_association_gap = 4.0;
  std::vector<std::pair<double, const MusicalSymbol*>> scored;
  for (const auto* h : graph.ofType(SymbolType::kNotehead)) {
    if (h->page_index != acc.page_index) continue;
    double gap = 0, dy = 0;
    const double s = accidentalHeadScore(t, acc.bounds, h->bounds, h->center, il, cfg, &gap, &dy);
    if (s <= 0.02) continue;
    // A head at this height between the accidental and h takes it.
    bool blocked = false;
    for (const auto* o : graph.ofType(SymbolType::kNotehead)) {
      if (o == h) continue;
      if (o->bounds.x >= acc.bounds.br().x - 0.2 * il && o->bounds.br().x <= h->bounds.x + 0.1 * il &&
          std::abs(o->center.y - h->center.y) < 0.5 * il) {
        blocked = true;
      }
    }
    if (!blocked) scored.emplace_back(s, h);
  }
  std::sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
  std::vector<ProposedLink> out;
  for (const auto& [s, h] : scored) {
    if (s < ambiguity * scored.front().first) break;
    out.push_back({h->id, RelationshipKind::kAccidentalNotehead, true, "the notehead is right of the accidental at its height",
                   1.0 - s});
  }
  return out;
}

Result<SymbolProposal> proposeAccidental(const RecognitionInput& in, const RecognitionConfig& config,
                                         const SymbolGraph& current, Point p) {
  if (auto st = in.validate(); !st) return st.error();
  const cv::Size size = in.binary.size();
  if (p.x < 0 || p.y < 0 || p.x >= size.width || p.y >= size.height) {
    return makeError(ErrorCode::kInvalidArgument, "the point lies outside the page");
  }
  const double il = interlineNear(in.staves, p, 20.0);
  auto around = [&](Point c, double hw, double hh) {
    const cv::Rect r(static_cast<int>(std::floor(c.x - hw)), static_cast<int>(std::floor(c.y - hh)),
                     static_cast<int>(std::ceil(2 * hw)), static_cast<int>(std::ceil(2 * hh)));
    return r & cv::Rect(0, 0, size.width, size.height);
  };
  SymbolProposal out;
  MusicalSymbol& s = out.symbol;
  s.type = SymbolType::kAccidental;
  s.page_index = in.page_index;
  s.origin = SymbolOrigin::kManual;

  // 1. The recognisers up to the accidental stage in a window (the noteheads
  //    and stems around give the same context as a full run).
  const cv::Rect window = around(p, 4.0 * il, 4.0 * il);
  RecognitionConfig rc = config;
  rc.enabled = true;
  auto r = recognizeWindow(in, rc, window, {RecognitionStage::kAccidentals});
  if (!r) return r.error();
  const cv::Point ip(static_cast<int>(p.x), static_cast<int>(p.y));
  const Accidental* best = nullptr;
  double bestD = std::numeric_limits<double>::max();
  for (const auto& a : r->accidentals.accidentals) {
    const double d = std::hypot(a.center.x - p.x, a.center.y - p.y);
    if ((a.bounds.contains(ip) || d < 1.2 * il) && d < bestD) {
      best = &a;
      bestD = d;
    }
  }
  if (best) {
    s.bounds = best->bounds;
    s.subtype = std::string(toString(best->type));
    s.alternatives = best->alternatives;
    out.method = "detector";
    out.detector_confidence = best->confidence;
    out.message = "The accidental recogniser found a " + s.subtype + " here (score " +
                  std::to_string(static_cast<int>(std::lround(best->confidence * 100))) + "%).";
    if (best->context == AccidentalContext::kKeySignature) {
      setSymbolAttribute(s, "context", static_cast<double>(static_cast<int>(AccidentalContext::kKeySignature)));
      out.message += " It looks like part of a key signature.";
    }
  } else {
    const AccidentalCandidate* cand = nullptr;
    double candD = std::numeric_limits<double>::max();
    for (const auto& c : r->accidentals.candidates) {
      const double d = std::hypot(c.bounds.x + c.bounds.width / 2.0 - p.x, c.bounds.y + c.bounds.height / 2.0 - p.y);
      if ((c.bounds.contains(ip) || d < 1.0 * il) && d < candD && c.best != AccidentalType::kUnknown) {
        cand = &c;
        candD = d;
      }
    }
    if (cand) {
      s.bounds = cand->bounds;
      s.subtype = std::string(toString(cand->best));
      out.method = "candidate";
      out.message = "The recogniser examined a candidate here but rejected it (" + cand->rejection + ", best match " +
                    s.subtype + " " + std::to_string(static_cast<int>(std::lround(cand->score * 100))) +
                    "%). Check the class and the box.";
    } else {
      // The ink at the point, classified directly.
      const cv::Mat healed = in.staff_mask.empty() ? in.staff_removed : healStaffGaps(in.staff_removed, in.staff_mask);
      const cv::Rect search = around(p, 1.0 * il, 1.8 * il);
      cv::Mat labels, stats, centroids;
      const int n = cv::connectedComponentsWithStats(healed(search), labels, stats, centroids, 8, CV_32S);
      int pick = -1;
      double pickD = std::numeric_limits<double>::max();
      for (int k = 1; k < n; ++k) {
        if (stats.at<int>(k, cv::CC_STAT_AREA) < std::max(4.0, 0.05 * il * il)) continue;
        const double d = std::hypot(centroids.at<double>(k, 0) + search.x - p.x, centroids.at<double>(k, 1) + search.y - p.y);
        if (d < pickD) {
          pickD = d;
          pick = k;
        }
      }
      if (pick > 0) {
        const cv::Rect b(stats.at<int>(pick, cv::CC_STAT_LEFT) + search.x, stats.at<int>(pick, cv::CC_STAT_TOP) + search.y,
                         stats.at<int>(pick, cv::CC_STAT_WIDTH), stats.at<int>(pick, cv::CC_STAT_HEIGHT));
        const cv::Mat mask = labels(b - search.tl()) == pick;
        const AccidentalClassification c = classifyAccidentalGlyph(mask, il, config.accidental.template_weight);
        s.bounds = b;
        s.subtype = c.type == AccidentalType::kUnknown ? "sharp" : std::string(toString(c.type));
        out.method = "ink";
        out.message = "No accidental was recognised here; the box follows the ink (closest class " + s.subtype + ", " +
                      std::to_string(static_cast<int>(std::lround(c.score * 100))) + "%). Adjust it if needed.";
      } else {
        s.bounds = around(p, 0.5 * il, 1.3 * il);
        s.subtype = "sharp";
        out.method = "none";
        out.message = "No ink was found here; a default-sized box is proposed.";
      }
    }
  }
  s.center = Point(s.bounds.x + (s.bounds.width - 1) / 2.0, s.bounds.y + (s.bounds.height - 1) / 2.0);
  s.original_bounds = mapRectToSource(in.transform, s.bounds);
  s.original_center = in.transform.toSource(s.center);
  out.staff = associateStaff(in.staves, s.center);
  s.staff_index = out.staff.staff_index;
  deriveAttributes(s, in.staves);
  out.links = s.attribute("context") == static_cast<double>(static_cast<int>(AccidentalContext::kKeySignature))
                  ? std::vector<ProposedLink>{}
                  : accidentalLinkSuggestions(current, s, il);
  out.duplicates = findDuplicates(current, SymbolType::kAccidental, s.bounds);
  return out;
}

// --- barlines (step 12) ------------------------------------------------------------------

Result<SymbolProposal> proposeBarline(const RecognitionInput& in, const RecognitionConfig& config,
                                      const SymbolGraph& current, Point a, Point b) {
  if (auto st = in.validate(); !st) return st.error();
  const cv::Size size = in.binary.size();
  for (const Point& p : {a, b}) {
    if (p.x < 0 || p.y < 0 || p.x >= size.width || p.y >= size.height) {
      return makeError(ErrorCode::kInvalidArgument, "the point lies outside the page");
    }
  }
  if (a.y > b.y) std::swap(a, b);
  const Point mid((a.x + b.x) / 2.0, (a.y + b.y) / 2.0);
  const double il = interlineNear(in.staves, mid, 20.0);
  SymbolProposal out;
  MusicalSymbol& s = out.symbol;
  s.type = SymbolType::kBarline;
  s.page_index = in.page_index;
  s.origin = SymbolOrigin::kManual;

  // Staves of the system around the point (all staves a drawn line touches).
  const StaffAssociation near = associateStaff(in.staves, mid);
  int first = -1, last = -1;
  if (near.staff_index >= 0) {
    const Staff* st = staffOf(in.staves, near.staff_index);
    for (const auto& o : in.staves.staves) {
      if (o.system_index != st->system_index) continue;
      first = first < 0 ? o.index : std::min(first, o.index);
      last = std::max(last, o.index);
    }
  }
  // 1. The barline recogniser in a window around the point.
  const double x0 = std::min(a.x, b.x) - 3.0 * il, x1 = std::max(a.x, b.x) + 3.0 * il;
  double y0 = std::min(a.y, b.y) - 2.0 * il, y1 = std::max(a.y, b.y) + 2.0 * il;
  if (first >= 0) {
    y0 = std::min(y0, staffOf(in.staves, first)->yForStep(0, mid.x) - 2.0 * il);
    y1 = std::max(y1, staffOf(in.staves, last)->yForStep(8, mid.x) + 2.0 * il);
  }
  const cv::Rect window = cv::Rect(static_cast<int>(std::floor(x0)), static_cast<int>(std::floor(y0)),
                                   static_cast<int>(std::ceil(x1 - x0)), static_cast<int>(std::ceil(y1 - y0))) &
                          cv::Rect(0, 0, size.width, size.height);
  auto r = BarlineRecognizer(config.barline).recognize(maskedRecognitionInput(in, window), barlineContextOf(current));
  if (!r) return r.error();
  const Barline* best = nullptr;
  double bestD = std::numeric_limits<double>::max();
  for (const auto& bl : r->barlines) {
    const double d = std::abs(bl.center.x - mid.x);
    const bool coversY = mid.y >= bl.bounds.y - 1.0 * il && mid.y <= bl.bounds.br().y + 1.0 * il;
    if (d <= 1.5 * il && coversY && d < bestD) {
      best = &bl;
      bestD = d;
    }
  }
  if (best) {
    s = toSymbol(*best, in.staves);
    s.id = SymbolId{};
    s.origin = SymbolOrigin::kManual;
    out.method = "detector";
    out.detector_confidence = best->confidence;
    out.message = "The barline recogniser found a " + std::string(toString(best->type)) + " barline here (score " +
                  std::to_string(static_cast<int>(std::lround(best->confidence * 100))) + "%)";
    if (best->last_staff > best->first_staff) {
      out.message += ", spanning staves " + std::to_string(best->first_staff + 1) + "–" +
                     std::to_string(best->last_staff + 1);
    }
    out.message += ".";
    for (const auto& w : best->warnings) out.message += " " + w + ".";
    for (const auto& d : r->dots) {
      if (d.barline != best->id) continue;
      MusicalSymbol dot = toSymbol(d);
      dot.id = SymbolId{};
      placeSymbol(dot, dot.bounds, CoordinateSpace::kProcessed, in.transform);
      if (findDuplicates(current, SymbolType::kRepeatDot, dot.bounds).empty()) out.extras.push_back(std::move(dot));
    }
  } else {
    const BarlineCandidate* cand = nullptr;
    double candD = std::numeric_limits<double>::max();
    for (const auto& c : r->candidates) {
      const double d = std::abs(c.bounds.x + c.bounds.width / 2.0 - mid.x);
      if (!c.accepted && d <= 1.0 * il && d < candD) {
        cand = &c;
        candD = d;
      }
    }
    if (cand) {
      s.bounds = cand->bounds;
      s.subtype = "single";
      out.method = "candidate";
      out.message = "A vertical stroke was examined here but not accepted as a barline (" + cand->rejection +
                    "). Check that it really is a barline before adding it.";
      if (cand->first_staff >= 0) {
        setSymbolAttribute(s, "first_staff", cand->first_staff);
        setSymbolAttribute(s, "last_staff", cand->last_staff);
      }
    } else {
      // Along the drawn line (or the click) over the staves it touches.
      int f = -1, l = -1;
      for (const auto& st : in.staves.staves) {
        const double top = st.yForStep(0, mid.x), bottom = st.yForStep(8, mid.x);
        if (b.y >= top - 0.5 * il && a.y <= bottom + 0.5 * il) {
          f = f < 0 ? st.index : std::min(f, st.index);
          l = std::max(l, st.index);
        }
      }
      if (f < 0) {
        f = l = near.staff_index;
      }
      const double w = std::max(2.0, std::round(0.12 * il));
      if (f >= 0) {
        const double top = staffOf(in.staves, f)->yForStep(0, mid.x);
        const double bottom = staffOf(in.staves, l)->yForStep(8, mid.x);
        s.bounds = cv::Rect(static_cast<int>(std::lround(mid.x - w / 2)), static_cast<int>(std::floor(top)),
                            static_cast<int>(w), static_cast<int>(std::ceil(bottom - top)) + 1);
        setSymbolAttribute(s, "first_staff", f);
        setSymbolAttribute(s, "last_staff", l);
      } else {
        s.bounds = cv::Rect(static_cast<int>(std::lround(mid.x - w / 2)), static_cast<int>(std::lround(mid.y - 2 * il)),
                            static_cast<int>(w), static_cast<int>(4 * il));
      }
      s.subtype = "single";
      const bool inked = in.binary.at<unsigned char>(static_cast<int>(mid.y), static_cast<int>(mid.x)) != 0;
      out.method = inked ? "ink" : "none";
      out.message = inked ? "No barline was recognised here; a single barline is proposed along the line."
                          : "No ink was found here; a single barline is proposed over the staff.";
    }
  }
  s.bounds &= cv::Rect(0, 0, size.width, size.height);
  placeSymbol(s, s.bounds, CoordinateSpace::kProcessed, in.transform);
  out.staff = associateStaff(in.staves, s.center);
  const auto [f, l] = barlineStaffRange(s);
  s.staff_index = f >= 0 ? f : out.staff.staff_index;
  std::set<std::string> keep;
  if (hasSymbolAttribute(s, "first_staff")) keep = {"first_staff", "last_staff"};
  deriveAttributes(s, in.staves, keep);
  s.confidence = 0.0;  // a confirmed manual barline carries no recognition score
  out.duplicates = findDuplicates(current, SymbolType::kBarline, s.bounds);
  // Existing unattached repeat dots right next to it.
  for (const auto* d : current.ofType(SymbolType::kRepeatDot)) {
    bool attached = false;
    for (const auto& rel : current.relationshipsOf(d->id)) attached = attached || rel.from == d->id;
    const double gap = std::max(s.bounds.x - d->bounds.br().x, d->bounds.x - s.bounds.br().x);
    if (!attached && gap <= 1.3 * il && d->center.y >= s.bounds.y && d->center.y <= s.bounds.br().y) {
      out.links.push_back({d->id, RelationshipKind::kRepeatDotBarline, false, "an unattached repeat dot beside it",
                           gap / il});
    }
  }
  return out;
}

}  // namespace navasync
