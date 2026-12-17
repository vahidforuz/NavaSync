#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>

#include "navasync/recognition/measure/measure.hpp"
#include "navasync/correction/inserted_systems.hpp"
#include "navasync/recognition/recognition_input.hpp"

namespace navasync {

std::string_view toString(BoundarySource s) noexcept {
  return s == BoundarySource::kInferred ? "inferred" : "observed";
}

std::string_view toString(BoundaryStatus s) noexcept {
  switch (s) {
    case BoundaryStatus::kResolved: return "resolved";
    case BoundaryStatus::kPartial: return "partial";
    case BoundaryStatus::kInferred: return "inferred";
    case BoundaryStatus::kAmbiguous: return "ambiguous";
  }
  return "resolved";
}

const Measure* MeasureStructure::find(std::string_view id) const {
  for (const auto& m : measures) {
    if (m.id == id) return &m;
  }
  return nullptr;
}

const SymbolMeasureAssociation* MeasureStructure::associationOf(const SymbolId& symbol) const {
  for (const auto& a : associations) {
    if (a.symbol == symbol) return &a;
  }
  return nullptr;
}

const Measure* MeasureStructure::measureOf(const SymbolId& symbol) const {
  const auto* a = associationOf(symbol);
  return a ? find(a->measure_id) : nullptr;
}

double measureAnchor(const Measure& m) { return (m.left.right + m.right.left) / 2.0; }

namespace {

constexpr double kInf = std::numeric_limits<double>::infinity();

const Staff* staffAt(const StaffDetectionResult& staves, int index) {
  for (const auto& s : staves.staves) {
    if (s.index == index) return &s;
  }
  return nullptr;
}

/// A barline as the measure builder sees it.
struct BarInfo {
  const MusicalSymbol* symbol = nullptr;
  int first = -1, last = -1;
  double left = 0, right = 0;
  BarlineType type = BarlineType::kUnknown;
  bool system_start = false;
  [[nodiscard]] double center() const { return (left + right) / 2.0; }
};

BarInfo barInfo(const MusicalSymbol& s) {
  BarInfo b;
  b.symbol = &s;
  std::tie(b.first, b.last) = barlineStaffRange(s);
  const auto lines = barlineLines(s);
  b.left = s.bounds.x;
  b.right = s.bounds.x + s.bounds.width - 1;
  if (!lines.empty()) {
    b.left = lines.front().x - lines.front().width / 2.0;
    b.right = lines.back().x + lines.back().width / 2.0;
  }
  (void)parseBarlineType(s.subtype, b.type);
  b.system_start = s.attribute("system_start", 0.0) != 0.0;
  return b;
}

double boundaryUncertainty(const std::vector<const MusicalSymbol*>& bars, bool complete) {
  double u = 0.0;
  for (const auto* s : bars) {
    double v = 0.0;
    if (!s->verified && s->origin == SymbolOrigin::kAutomatic) v = 0.5 * (1.0 - s->confidence);
    if (!s->verified && (s->status != RecognitionStatus::kRecognized)) v += 0.3;
    u = std::max(u, v);
  }
  if (!complete) u += 0.4;
  return std::min(1.0, u);
}

/// Aligned boundaries of a set of staves from the barlines that touch them.
std::vector<MeasureBoundary> alignBoundaries(const std::vector<BarInfo>& bars, const std::vector<int>& staves,
                                             double d, double tolerance) {
  std::vector<const BarInfo*> sorted;
  for (const auto& b : bars) {
    bool touches = false;
    for (int s : staves) touches = touches || (s >= b.first && s <= b.last);
    if (touches) sorted.push_back(&b);
  }
  std::sort(sorted.begin(), sorted.end(), [](const BarInfo* a, const BarInfo* b) { return a->center() < b->center(); });
  std::vector<std::vector<const BarInfo*>> clusters;
  for (const BarInfo* b : sorted) {
    if (!clusters.empty()) {
      auto& c = clusters.back();
      double cx = 0;
      for (const auto* x : c) cx += x->center();
      cx /= static_cast<double>(c.size());
      if (std::abs(b->center() - cx) <= tolerance * d) {
        c.push_back(b);
        continue;
      }
    }
    clusters.push_back({b});
  }
  std::vector<MeasureBoundary> out;
  for (const auto& c : clusters) {
    MeasureBoundary mb;
    mb.source = BoundarySource::kObserved;
    mb.left = kInf;
    mb.right = -kInf;
    std::set<int> covered;
    std::vector<const MusicalSymbol*> syms;
    std::vector<const BarInfo*> byStaff = c;
    std::sort(byStaff.begin(), byStaff.end(), [](const BarInfo* a, const BarInfo* b) {
      return a->first != b->first ? a->first < b->first : a->center() < b->center();
    });
    int bestSpan = -1;
    bool allVerified = true;
    for (const BarInfo* b : byStaff) {
      mb.barlines.push_back(b->symbol->id);
      syms.push_back(b->symbol);
      mb.left = std::min(mb.left, b->left);
      mb.right = std::max(mb.right, b->right);
      for (int s : staves) {
        if (s >= b->first && s <= b->last) covered.insert(s);
      }
      if (b->last - b->first > bestSpan) {
        bestSpan = b->last - b->first;
        mb.type = b->type;
      }
      allVerified = allVerified && b->symbol->verified;
      if (b->symbol->status != RecognitionStatus::kRecognized && !b->symbol->verified) {
        mb.warnings.push_back("barline " + b->symbol->id.str() + " is " +
                              std::string(toString(b->symbol->status)));
      }
    }
    // Different types at one boundary (e.g. final on one staff, single on
    // the other): keep the most frequent, warn.
    std::set<BarlineType> types;
    for (const BarInfo* b : byStaff) types.insert(b->type);
    if (types.size() > 1) mb.warnings.push_back("barlines of different types at this boundary");
    mb.staves.assign(covered.begin(), covered.end());
    mb.complete = covered.size() == staves.size();
    if (!mb.complete) {
      for (int s : staves) {
        if (!covered.count(s)) mb.warnings.push_back("no barline on staff " + std::to_string(s));
      }
    }
    mb.verified = allVerified;
    mb.key = mb.barlines.front().str();
    mb.uncertainty = boundaryUncertainty(syms, mb.complete);
    out.push_back(std::move(mb));
  }
  return out;
}

MeasureBoundary inferred(std::string key, double x, double uncertainty, std::string warning) {
  MeasureBoundary b;
  b.key = std::move(key);
  b.source = BoundarySource::kInferred;
  b.left = b.right = x;
  b.complete = true;
  b.verified = false;
  b.uncertainty = uncertainty;
  if (!warning.empty()) b.warnings.push_back(std::move(warning));
  return b;
}

bool isContent(const MusicalSymbol& s) { return s.type == SymbolType::kNotehead || s.type == SymbolType::kRest; }

}  // namespace

MeasureStructure buildMeasures(const SymbolGraph& graph, const StaffDetectionResult& staves,
                               const CoordinateTransform& transform, std::size_t page_index, int first_logical_index,
                               bool is_first_page, const MeasureConfig& cfg) {
  MeasureStructure out;
  out.page_index = page_index;
  out.first_logical_index = first_logical_index;
  if (staves.staves.empty()) {
    out.warnings.push_back("no staff on the page: no measures");
    for (const auto& s : graph.symbols()) out.unassigned.push_back(s.id);
    return out;
  }

  std::vector<BarInfo> bars;
  for (const auto& s : graph.symbols()) {
    if (s.type == SymbolType::kBarline) bars.push_back(barInfo(s));
  }
  // Systems (staves sharing system_index), in page order.
  std::map<int, std::vector<int>> systems;
  for (const auto& st : staves.staves) systems[st.system_index].push_back(st.index);
  std::vector<std::pair<int, std::vector<int>>> ordered(systems.begin(), systems.end());
  // Page order: detected systems top to bottom, inserted systems (step
  // 16.9) at their stored place among them.
  std::map<int, std::size_t> systemRank;
  {
    const auto orders = systemOrders(staves, graph);
    for (std::size_t r = 0; r < orders.size(); ++r) systemRank[orders[r].first] = r;
  }
  std::sort(ordered.begin(), ordered.end(), [&](const auto& a, const auto& b) {
    const auto ra = systemRank.find(a.first), rb = systemRank.find(b.first);
    if (ra != systemRank.end() && rb != systemRank.end() && ra->second != rb->second) return ra->second < rb->second;
    return *std::min_element(a.second.begin(), a.second.end()) < *std::min_element(b.second.begin(), b.second.end());
  });

  // Content x positions per staff (noteheads and rests).
  std::map<int, std::vector<double>> content;
  for (const auto& s : graph.symbols()) {
    if (isContent(s) && s.staff_index >= 0) content[s.staff_index].push_back(s.center.x);
  }
  auto contentBetween = [&](const std::vector<int>& sts, double a, double b) {
    int n = 0;
    for (int s : sts) {
      for (double x : content[s]) n += (x > a && x < b) ? 1 : 0;
    }
    return n;
  };

  int logical = first_logical_index;
  std::map<int, std::size_t> slotOfStaff;
  for (const auto& [sysIndex, sysStaves0] : ordered) {
    std::vector<int> sysStaves = sysStaves0;
    std::sort(sysStaves.begin(), sysStaves.end());
    // Step 16.9: an inserted system has its own measures (no barlines).
    if (const Staff* top = staffAt(staves, sysStaves.front()); top && !top->inserted_system.empty()) {
      const auto sid = SymbolId::parse(top->inserted_system);
      const MusicalSymbol* sym = sid ? graph.find(*sid) : nullptr;
      const auto ins = sym ? readInsertedSystem(*sym) : std::nullopt;
      if (!ins) continue;
      const double il = top->geometry.interline;
      const double header = kInsertedHeaderInterlines * il, width = kInsertedMeasureInterlines * il;
      SystemMeasures sm;
      sm.system_index = sysIndex;
      sm.staves = sysStaves;
      const std::size_t n = ins->measures.size();
      for (std::size_t k = 0; k <= n; ++k) {
        MeasureBoundary b;
        b.key = ins->id.str() + (k < n ? "m" + std::to_string(ins->measures[k]) : std::string("end"));
        b.source = BoundarySource::kObserved;
        b.left = b.right = header + static_cast<double>(k) * width;
        b.type = BarlineType::kSingle;
        b.staves = sysStaves;
        b.complete = true;
        b.verified = true;
        sm.boundaries.push_back(std::move(b));
      }
      for (std::size_t k = 0; k < n; ++k) {
        Measure m;
        m.left = sm.boundaries[k];
        m.right = sm.boundaries[k + 1];
        m.id = "M" + m.left.key;
        m.logical_index = logical++;
        m.page_index = page_index;
        m.system_index = sysIndex;
        m.system_slot = static_cast<int>(out.systems.size());
        m.staves = sysStaves;
        for (int s : sysStaves) {
          const Staff* st = staffAt(staves, s);
          const double x0 = m.left.right + 1, x1 = m.right.left - 1;
          const double topY = st->yForStep(0, (x0 + x1) / 2) - 1.5 * il;
          const double bottomY = st->yForStep(8, (x0 + x1) / 2) + 1.5 * il;
          StaffMeasure smr;
          smr.staff_index = s;
          smr.region = BoundingBox(static_cast<int>(std::floor(x0)), static_cast<int>(std::floor(topY)),
                                   std::max(1, static_cast<int>(std::ceil(x1 - x0))),
                                   std::max(1, static_cast<int>(std::ceil(bottomY - topY))));
          smr.original_region = smr.region;  // virtual: no image counterpart
          m.staff_measures.push_back(std::move(smr));
        }
        m.status = BoundaryStatus::kResolved;
        m.verified = true;
        sm.measures.push_back(out.measures.size());
        out.measures.push_back(std::move(m));
      }
      for (int s : sysStaves) slotOfStaff[s] = out.systems.size();
      out.systems.push_back(std::move(sm));
      continue;
    }
    double d = 0;
    for (int s : sysStaves) d += staffAt(staves, s)->geometry.interline;
    d = std::max(3.0, d / static_cast<double>(sysStaves.size()));
    // Grouping check: do the staves' barlines agree?
    std::vector<std::vector<int>> subsystems{sysStaves};
    bool uncertain = false;
    if (sysStaves.size() > 1) {
      const auto all = alignBoundaries(bars, sysStaves, d, cfg.alignment_tolerance);
      int counted = 0, complete = 0;
      for (const auto& b : all) {
        bool start = false;
        for (const auto& id : b.barlines) {
          if (const auto* s = graph.find(id)) start = start || s->attribute("system_start", 0.0) != 0.0;
        }
        if (start) continue;
        ++counted;
        complete += b.complete ? 1 : 0;
      }
      if (counted >= 2 && complete < cfg.min_complete_share * counted) {
        uncertain = true;
        subsystems.clear();
        for (int s : sysStaves) subsystems.push_back({s});
        out.warnings.push_back("system " + std::to_string(sysIndex + 1) +
                               ": barlines of its staves rarely align (" + std::to_string(complete) + " of " +
                               std::to_string(counted) +
                               " boundaries cover every staff): measures are reconstructed per staff");
      }
    }

    for (const auto& sub : subsystems) {
      SystemMeasures sm;
      sm.system_index = sysIndex;
      sm.staves = sub;
      sm.grouping_uncertain = uncertain;
      double staffLeft = kInf, staffRight = -kInf;
      for (int s : sub) {
        const Staff* st = staffAt(staves, s);
        staffLeft = std::min<double>(staffLeft, st->bounds.x);
        staffRight = std::max<double>(staffRight, st->bounds.br().x - 1);
      }
      // Staff lines fading on a scan are detected shorter than they are:
      // the barlines and symbols on the staves show how far they reach.
      for (const auto& b : bars) {
        if (b.last < sub.front() || b.first > sub.back()) continue;
        staffLeft = std::min(staffLeft, b.left);
        staffRight = std::max(staffRight, b.right);
      }
      for (const auto& s : graph.symbols()) {
        if (s.type == SymbolType::kBarline || s.type == SymbolType::kRepeatDot) continue;
        if (std::find(sub.begin(), sub.end(), s.staff_index) == sub.end()) continue;
        staffRight = std::max<double>(staffRight, s.bounds.br().x - 1);
      }
      const std::string sysKey = "P" + std::to_string(page_index + 1) + "S" + std::to_string(sysIndex + 1) +
                                 (sub.size() < sysStaves.size() ? "T" + std::to_string(sub.front() + 1) : "");
      auto bounds = alignBoundaries(bars, sub, d, cfg.alignment_tolerance);

      // Start: a system barline at the staff start, else inferred.
      std::vector<MeasureBoundary> seq;
      std::size_t i = 0;
      if (!bounds.empty() && bounds.front().left <= staffLeft + 0.5 * d) {
        seq.push_back(bounds.front());
        i = 1;
      } else {
        seq.push_back(inferred(sysKey + "start", staffLeft, 0.1, ""));
      }
      // Header: nothing but clef/key/time before the first internal barline
      // (e.g. a start repeat after the key signature): that barline starts
      // the first measure.
      if (i < bounds.size() && contentBetween(sub, seq.front().right, bounds[i].left) == 0 &&
          bounds[i].left - seq.front().right <= 12.0 * d && bounds[i].right < staffRight - cfg.end_tolerance * d) {
        seq.front() = bounds[i];
        ++i;
      }
      for (; i < bounds.size(); ++i) seq.push_back(bounds[i]);
      // End: a barline near the staff end closes the system; a last barline
      // followed by no notes or rests (courtesy clef/key) as well.
      if (seq.size() > 1 && seq.back().right >= staffRight - cfg.end_tolerance * d) {
        // closed by a barline
      } else if (seq.size() > 1 && contentBetween(sub, seq.back().right, staffRight + d) == 0) {
        // trailing header only
      } else {
        seq.push_back(inferred(sysKey + "end", staffRight, 0.6, "no barline at the end of the system"));
      }
      sm.boundaries = seq;

      // Measures between consecutive boundaries.
      for (std::size_t k = 0; k + 1 < seq.size(); ++k) {
        Measure m;
        m.left = seq[k];
        m.right = seq[k + 1];
        m.id = "M" + m.left.key;
        m.logical_index = logical++;
        m.page_index = page_index;
        m.system_index = sysIndex;
        m.system_slot = static_cast<int>(out.systems.size());
        m.staves = sub;
        for (int s : sub) {
          const Staff* st = staffAt(staves, s);
          const double sd = st->geometry.interline;
          const double x0 = m.left.source == BoundarySource::kInferred ? m.left.left : m.left.right + 1;
          const double x1 = m.right.source == BoundarySource::kInferred ? m.right.right : m.right.left - 1;
          const double top = st->yForStep(0, (x0 + x1) / 2) - 1.5 * sd;
          const double bottom = st->yForStep(8, (x0 + x1) / 2) + 1.5 * sd;
          StaffMeasure smr;
          smr.staff_index = s;
          smr.region = BoundingBox(static_cast<int>(std::floor(x0)), static_cast<int>(std::floor(top)),
                                   std::max(1, static_cast<int>(std::ceil(x1 - x0))),
                                   std::max(1, static_cast<int>(std::ceil(bottom - top))));
          smr.original_region = mapRectToSource(transform, smr.region);
          m.staff_measures.push_back(std::move(smr));
        }
        auto statusOf = [](const MeasureBoundary& b, bool isEnd) {
          for (const auto& w : b.warnings) {
            if (w.find("ambiguous") != std::string::npos || w.find("unresolved") != std::string::npos) {
              return BoundaryStatus::kAmbiguous;
            }
          }
          if (b.source == BoundarySource::kObserved && b.type == BarlineType::kUnknown) return BoundaryStatus::kAmbiguous;
          if (!b.complete) return BoundaryStatus::kPartial;
          if (b.source == BoundarySource::kInferred && isEnd) return BoundaryStatus::kInferred;
          return BoundaryStatus::kResolved;
        };
        const BoundaryStatus a = statusOf(m.left, false), b = statusOf(m.right, true);
        auto rank = [](BoundaryStatus s) {
          switch (s) {
            case BoundaryStatus::kAmbiguous: return 3;
            case BoundaryStatus::kPartial: return 2;
            case BoundaryStatus::kInferred: return 1;
            case BoundaryStatus::kResolved: return 0;
          }
          return 0;
        };
        m.status = rank(a) >= rank(b) ? a : b;
        m.uncertainty = std::max(m.left.uncertainty, m.right.uncertainty);
        const bool leftOk = m.left.source == BoundarySource::kInferred ? true : m.left.verified;
        const bool rightOk = m.right.source == BoundarySource::kObserved && m.right.verified;
        m.verified = leftOk && rightOk && (m.left.source == BoundarySource::kObserved || k == 0);
        for (const auto& w : m.left.warnings) m.warnings.push_back("left boundary: " + w);
        for (const auto& w : m.right.warnings) m.warnings.push_back("right boundary: " + w);
        sm.measures.push_back(out.measures.size());
        out.measures.push_back(std::move(m));
      }
      for (int s : sub) slotOfStaff[s] = out.systems.size();
      out.systems.push_back(std::move(sm));
    }
  }

  // --- symbol → measure ---------------------------------------------------------
  // Measure index containing x on a staff (header before the first measure,
  // trailing symbols after the last one belong to the first / last measure).
  auto locate = [&](int staff, double x, std::string& method, bool& crosses, const BoundingBox* box) -> int {
    auto it = slotOfStaff.find(staff);
    if (it == slotOfStaff.end()) return -1;
    const SystemMeasures& sm = out.systems[it->second];
    if (sm.measures.empty()) return -1;
    const auto& bs = sm.boundaries;
    if (box) {
      for (std::size_t k = 0; k < bs.size(); ++k) {
        if (bs[k].source == BoundarySource::kObserved && box->x <= bs[k].right && box->br().x - 1 >= bs[k].left) {
          crosses = true;
        }
      }
    }
    for (std::size_t k = 0; k < sm.measures.size(); ++k) {
      const double a = bs[k].center(), b = bs[k + 1].center();
      if (x >= a && x < b) return static_cast<int>(sm.measures[k]);
    }
    if (x < bs.front().center()) {
      method = "header";
      return static_cast<int>(sm.measures.front());
    }
    return static_cast<int>(sm.measures.back());
  };

  std::map<SymbolId, int> measureOfSymbol;
  std::map<SymbolId, SymbolMeasureAssociation> assoc;
  auto assign = [&](const MusicalSymbol& s, int staff, double x, std::string method) {
    bool crosses = false;
    std::string m = method;
    const int idx = locate(staff, x, m, crosses, &s.bounds);
    if (idx < 0) {
      out.unassigned.push_back(s.id);
      return;
    }
    SymbolMeasureAssociation a;
    a.symbol = s.id;
    a.measure_id = out.measures[static_cast<std::size_t>(idx)].id;
    a.logical_index = out.measures[static_cast<std::size_t>(idx)].logical_index;
    a.staff_index = staff;
    a.method = m;
    a.crosses_boundary = crosses && s.type != SymbolType::kBarline;
    measureOfSymbol[s.id] = idx;
    assoc[s.id] = a;
  };
  auto anchored = [&](const MusicalSymbol& s) {
    for (const auto& [k, v] : s.attributes) {
      if (k == kMeasureAnchorAttribute) return true;
    }
    return false;
  };
  auto staffOf = [&](const MusicalSymbol& s) {
    if (s.staff_index >= 0) return s.staff_index;
    return nearestStaff(staves, s.center, 4.0);
  };
  // Linked symbols, for structure-based assignment.
  std::map<SymbolId, std::vector<SymbolId>> headsOfStem, stemsOf, headOfAccidental;
  for (const auto& r : graph.relationships()) {
    switch (r.kind) {
      case RelationshipKind::kNoteheadStem: headsOfStem[r.to].push_back(r.from); break;
      case RelationshipKind::kBeamStem:
      case RelationshipKind::kFlagStem: stemsOf[r.from].push_back(r.to); break;
      case RelationshipKind::kAccidentalNotehead:
        if (!r.ambiguous) headOfAccidental[r.from].push_back(r.to);
        break;
      default: break;
    }
  }
  // Pass 1: manual anchors and positional symbols.
  std::vector<const MusicalSymbol*> later;
  for (const auto& s : graph.symbols()) {
    if (s.type == SymbolType::kBarline) continue;  // boundaries themselves
    if (isInsertedSystemSymbol(s)) continue;       // a system, not a symbol in it
    if (isBoundToInsertedSystem(s) && s.staff_index < 0) {  // its system is gone
      out.unassigned.push_back(s.id);
      continue;
    }
    const int staff = staffOf(s);
    if (staff < 0) {
      out.unassigned.push_back(s.id);
      continue;
    }
    if (anchored(s)) {
      assign(s, staff, s.attribute(kMeasureAnchorAttribute), "manual");
      continue;
    }
    const bool structural = (s.type == SymbolType::kStem && headsOfStem.count(s.id)) ||
                            ((s.type == SymbolType::kBeam || s.type == SymbolType::kFlag) && stemsOf.count(s.id)) ||
                            (s.type == SymbolType::kAccidental && headOfAccidental.count(s.id));
    if (structural) {
      later.push_back(&s);
      continue;
    }
    assign(s, staff, s.center.x, "position");
  }
  // Pass 2: stems through noteheads; pass 3: beams/flags through stems and
  // accidentals through noteheads.
  auto viaLinks = [&](const MusicalSymbol& s, const std::vector<SymbolId>& links, const char* method) {
    std::map<int, int> votes;
    for (const auto& id : links) {
      auto it = measureOfSymbol.find(id);
      if (it != measureOfSymbol.end()) ++votes[it->second];
    }
    if (votes.empty()) {
      const int staff = staffOf(s);
      if (staff >= 0) assign(s, staff, s.center.x, "position");
      else out.unassigned.push_back(s.id);
      return;
    }
    int best = votes.begin()->first;
    for (const auto& [m, n] : votes) {
      if (n > votes[best] || (n == votes[best] && out.measures[static_cast<std::size_t>(m)].logical_index <
                                                     out.measures[static_cast<std::size_t>(best)].logical_index)) {
        best = m;
      }
    }
    const Measure& mm = out.measures[static_cast<std::size_t>(best)];
    SymbolMeasureAssociation a;
    a.symbol = s.id;
    a.measure_id = mm.id;
    a.logical_index = mm.logical_index;
    a.staff_index = staffOf(s) >= 0 ? staffOf(s) : mm.staves.front();
    a.method = method;
    if (votes.size() > 1) {
      a.ambiguous = true;
      for (const auto& [m, n] : votes) a.candidates.push_back(out.measures[static_cast<std::size_t>(m)].id);
    }
    // Crossing check on the symbol's own box.
    std::string ignored;
    bool crosses = false;
    (void)locate(a.staff_index, s.center.x, ignored, crosses, &s.bounds);
    a.crosses_boundary = crosses;
    measureOfSymbol[s.id] = best;
    assoc[s.id] = a;
  };
  for (const auto* s : later) {
    if (s->type == SymbolType::kStem) viaLinks(*s, headsOfStem[s->id], "notehead");
  }
  for (const auto* s : later) {
    if (s->type == SymbolType::kBeam || s->type == SymbolType::kFlag) viaLinks(*s, stemsOf[s->id], "stem");
    if (s->type == SymbolType::kAccidental) viaLinks(*s, headOfAccidental[s->id], "notehead");
  }

  // Collect per measure, in the graph's order.
  for (const auto& s : graph.symbols()) {
    auto it = assoc.find(s.id);
    if (it == assoc.end()) continue;
    const auto& a = it->second;
    out.associations.push_back(a);
    Measure& m = out.measures[static_cast<std::size_t>(measureOfSymbol[s.id])];
    m.symbols.push_back(s.id);
    for (auto& smr : m.staff_measures) {
      if (smr.staff_index == a.staff_index) smr.symbols.push_back(s.id);
    }
    if (a.ambiguous) {
      m.warnings.push_back(s.id.str() + " may belong to several measures");
    }
    if (a.method == "manual") m.warnings.push_back(s.id.str() + " assigned manually");
  }

  // Content flags and the pickup check.
  for (auto& m : out.measures) {
    int notes = 0;
    for (const auto& id : m.symbols) {
      if (const auto* s = graph.find(id); s && isContent(*s)) ++notes;
    }
    m.empty = notes == 0;
    if (m.empty) m.warnings.push_back("no notehead or rest");
  }
  if (is_first_page && !out.measures.empty()) {
    Measure& first = out.measures.front();
    const SystemMeasures& sm = out.systems[static_cast<std::size_t>(first.system_slot)];
    if (sm.measures.size() >= 3) {
      std::vector<double> widths;
      for (std::size_t k = 1; k < sm.measures.size(); ++k) {
        const Measure& m = out.measures[sm.measures[k]];
        widths.push_back(m.right.left - m.left.right);
      }
      std::nth_element(widths.begin(), widths.begin() + static_cast<std::ptrdiff_t>(widths.size() / 2), widths.end());
      const double median = widths[widths.size() / 2];
      double from = first.left.right;
      double firstContent = kInf;
      for (const auto& id : first.symbols) {
        if (const auto* s = graph.find(id); s && isContent(*s)) firstContent = std::min(firstContent, s->bounds.x * 1.0);
      }
      if (firstContent < kInf) from = std::max(from, firstContent - 1.0 * (median > 0 ? median * 0.05 : 0));
      const double width = first.right.left - from;
      if (!first.empty && median > 0 && width < cfg.pickup_ratio * median) {
        first.possible_pickup = true;
        first.warnings.push_back("possibly a pickup (anacrusis) measure: narrower than the others");
      }
    }
  }
  return out;
}

}  // namespace navasync
