#include "navasync/correction/manual_symbols.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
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
  deriveAttributes(sym, in.staves);
  p.duplicates = findDuplicates(graph, sym.type, sym.bounds);
  p.symbol = std::move(sym);
  return p;
}

}  // namespace navasync
