// Step 16.9: staff lines (systems) inserted anywhere in the digital score
// (Session::staffLines, reached through ns_session_music_edit).
//
// An inserted staff line is a manual symbol of the page's corrected graph
// (see navasync/correction/inserted_systems.hpp). Every request that changes
// something is one correction transaction: one undo / redo step, saved with
// the project's corrections and carried across recognition reruns.

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>

#include "navasync/common/logging.hpp"
#include "navasync/correction/inserted_systems.hpp"
#include "navasync/correction/manual_symbols.hpp"
#include "navasync/io/json_reader.hpp"
#include "navasync/io/json_writer.hpp"
#include "navasync/navasync_c.h"
#include "session.hpp"

namespace navasync::capi {

bool isStaffLineOp(const std::string& op) {
  static const std::set<std::string, std::less<>> ops = {"list_systems",   "insert_system",  "delete_system",
                                                         "set_system_measures", "insert_measure", "delete_measure",
                                                         "set_system_context"};
  return ops.contains(op);
}

namespace {

Error bad(const std::string& message) { return makeError(ErrorCode::kInvalidArgument, "staff line: " + message); }

/// A system of the page in score order (the sub-systems of a system whose
/// staves are measured separately are merged).
struct PageSystem {
  int system_index = -1;
  std::vector<int> staves;
  std::vector<const Measure*> measures;  // of the top staff, left to right
  std::optional<InsertedSystem> inserted;
  double order = 0.0;
  int events = 0;  // notes and rests on its staves
};

/// Context values at a place, per staff (top to bottom).
struct ContextValues {
  std::vector<std::optional<std::string>> clefs;
  std::optional<int> fifths;
  std::optional<Meter> meter;
  TimeSignatureDisplay display = TimeSignatureDisplay::kNumeric;
};

/// "treble" etc., or an error; JSON null → nullopt with `ok`.
Result<std::optional<std::string>> clefOf(const JsonValue& v) {
  if (v.isNull()) return std::optional<std::string>{};
  const std::string name = v.asString();
  if (!insertedClefCode(name)) return bad("unsupported clef '" + name + "' (treble, bass, alto or tenor)");
  return std::optional<std::string>{name};
}

/// {"beats", "beat_type", "symbol"} → meter and display.
Status timeOf(const JsonValue& v, std::optional<Meter>& meter, TimeSignatureDisplay& display) {
  if (v.isNull()) {
    meter.reset();
    display = TimeSignatureDisplay::kNumeric;
    return okStatus();
  }
  const std::string symbol = v["symbol"].asString();
  display = symbol == "common" ? TimeSignatureDisplay::kCommon
            : symbol == "cut"  ? TimeSignatureDisplay::kCut
                               : TimeSignatureDisplay::kNumeric;
  if (!symbol.empty() && symbol != "common" && symbol != "cut" && symbol != "numeric") {
    return bad("time symbol must be numeric, common or cut");
  }
  Meter m{v["beats"].asInt(0), v["beat_type"].asInt(0)};
  if (display == TimeSignatureDisplay::kCommon && (m.numerator == 0 || m.denominator == 0)) m = {4, 4};
  if (display == TimeSignatureDisplay::kCut && (m.numerator == 0 || m.denominator == 0)) m = {2, 2};
  meter = m;
  return okStatus();
}

}  // namespace

Result<std::string> Session::staffLines(int page, const JsonValue& req) {
  const std::string op = req["op"].asString();
  std::lock_guard lock(mutex_);
  if (!document_) return stateError("no document is open");
  if (auto st = checkPage(page); !st) return st.error();
  PageData& d = pages_[static_cast<std::size_t>(page)];
  if (d.stages[NS_STAGE_DURATION].state != NS_STATE_COMPLETED) {
    return stateError("staff lines can be inserted once the 'duration' stage is completed on this page");
  }
  const SymbolRecognitionResult recognition = effectiveRecognition(d);
  const SymbolGraph& graph = recognition.graph;
  const StaffDetectionResult staves = effectiveStaves(d);
  const MeasureStructure measures = measuresLocked(page);
  auto context = contextLocked(page);
  if (!context) return context.error();
  const MusicalContextResolutionResult& ctx = *context;

  // --- the page's systems in score order ------------------------------------------
  std::vector<PageSystem> systems;
  {
    std::map<int, std::size_t> slot;
    for (const auto& sm : measures.systems) {
      auto it = slot.find(sm.system_index);
      if (it == slot.end()) {
        it = slot.emplace(sm.system_index, systems.size()).first;
        PageSystem ps;
        ps.system_index = sm.system_index;
        systems.push_back(std::move(ps));
      }
      PageSystem& ps = systems[it->second];
      for (int s : sm.staves) {
        if (std::find(ps.staves.begin(), ps.staves.end(), s) == ps.staves.end()) ps.staves.push_back(s);
      }
      if (ps.measures.empty()) {
        for (std::size_t mi : sm.measures) ps.measures.push_back(&measures.measures[mi]);
      }
    }
    const auto orders = systemOrders(staves, graph);
    for (auto& ps : systems) {
      std::sort(ps.staves.begin(), ps.staves.end());
      for (const auto& [sys, order] : orders) {
        if (sys == ps.system_index) ps.order = order;
      }
      for (const auto& st : staves.staves) {
        if (st.index != ps.staves.front() || st.inserted_system.empty()) continue;
        if (auto id = SymbolId::parse(st.inserted_system)) {
          if (const MusicalSymbol* s = graph.find(*id)) ps.inserted = readInsertedSystem(*s);
        }
      }
      for (const auto& s : graph.symbols()) {
        const bool event = s.type == SymbolType::kNotehead || s.type == SymbolType::kRest ||
                           (s.type == SymbolType::kMusicalEvent && (s.subtype == "note" || s.subtype == "rest"));
        if (!event || s.attribute("deleted", 0.0) != 0.0) continue;
        if (std::find(ps.staves.begin(), ps.staves.end(), s.staff_index) != ps.staves.end()) ++ps.events;
      }
    }
  }
  auto contextOf = [&](const PageSystem& ps, bool atEnd, std::size_t pageIndex) {
    ContextValues v;
    if (ps.measures.empty()) return v;
    const Measure* m = atEnd ? ps.measures.back() : ps.measures.front();
    bool top = true;
    for (int s : ps.staves) {
      // End: the context in effect at the end of the last measure. Start:
      // the first known value of each kind in the first measure (a header
      // read just after the measure start still opens the line).
      MusicalContext c;
      if (atEnd) {
        if (const MusicalContext* e = ctx.contextAt(pageIndex, s, m->id, std::numeric_limits<double>::max())) c = *e;
      } else {
        std::vector<const MusicalContext*> list;
        for (const auto& x : ctx.contexts) {
          if (x.page_index == pageIndex && x.staff_index == s && x.measure_id == m->id) list.push_back(&x);
        }
        std::stable_sort(list.begin(), list.end(), [](const auto* a, const auto* b) { return a->x < b->x; });
        for (const auto* x : list) {
          if (!c.clef) c.clef = x->clef;
          if (!c.fifths) c.fifths = x->fifths;
          if (!c.meter) {
            c.meter = x->meter;
            c.display = x->display;
          }
        }
      }
      v.clefs.push_back(c.clef);
      if (top) {
        v.fifths = c.fifths;
        v.meter = c.meter;
        if (c.display) v.display = *c.display;
        top = false;
      }
    }
    return v;
  };
  auto findInserted = [&](const std::string& text) -> Result<const PageSystem*> {
    const auto id = SymbolId::parse(text);
    for (const auto& ps : systems) {
      if (ps.inserted && id && ps.inserted->id == *id) return &ps;
    }
    if (id && graph.find(*id) && isInsertedSystemSymbol(*graph.find(*id))) {
      return bad(text + " has no staves on this page");
    }
    return bad("'" + text + "' is not an inserted staff line; staff lines of the scanned page come from the image and "
               "cannot be deleted or restructured here");
  };

  // --- listing ---------------------------------------------------------------------
  if (op == "list_systems") {
    JsonWriter w(0);
    w.beginObject();
    w.field("format", "navasync.staff_lines/1");
    w.field("page_index", static_cast<std::uint64_t>(page));
    auto values = [&](const char* key, const ContextValues& v) {
      w.key(key).beginObject();
      w.key("clefs").beginArray();
      for (const auto& c : v.clefs) {
        if (c) w.value(*c);
        else w.null();
      }
      w.endArray();
      w.key("fifths");
      if (v.fifths) w.value(*v.fifths);
      else w.null();
      w.key("time");
      if (v.meter) {
        w.beginObject().field("beats", v.meter->numerator).field("beat_type", v.meter->denominator);
        w.field("symbol", std::string(toString(v.display))).endObject();
      } else {
        w.null();
      }
      w.endObject();
    };
    w.key("systems").beginArray();
    for (std::size_t k = 0; k < systems.size(); ++k) {
      const PageSystem& ps = systems[k];
      w.beginObject();
      w.field("position", static_cast<std::int64_t>(k));
      w.field("system_index", ps.system_index);
      w.field("inserted", ps.inserted.has_value());
      if (ps.inserted) w.field("id", ps.inserted->id.str());
      else w.key("id").null();
      w.field("order", ps.order, 6);
      w.key("staves").beginArray();
      for (int s : ps.staves) w.value(s);
      w.endArray();
      w.key("measures").beginArray();
      for (const Measure* m : ps.measures) {
        w.beginObject().field("id", m->id).field("logical_index", m->logical_index).endObject();
      }
      w.endArray();
      w.field("events", ps.events);
      values("start_context", contextOf(ps, false, static_cast<std::size_t>(page)));
      values("end_context", contextOf(ps, true, static_cast<std::size_t>(page)));
      if (ps.inserted) {
        // Stored choices: null = inherited from the preceding staff line.
        ContextValues own;
        own.clefs = ps.inserted->clefs;
        own.fifths = ps.inserted->fifths;
        own.meter = ps.inserted->meter;
        own.display = ps.inserted->display;
        values("settings", own);
      }
      w.endObject();
    }
    w.endArray();
    w.endObject();
    return w.str();
  }

  // --- editing ---------------------------------------------------------------------
  auto ed = editorLocked(page);
  if (!ed) return ed.error();
  CorrectionEditor& editor = **ed;
  CorrectionDraft draft = editor.begin("Staff line");
  std::vector<std::string> created, changed, deleted, warnings;
  std::string label = req["label"].asString();
  const bool confirm = req["confirm"].asBool(false);

  auto stored = [&](const SymbolId& id) -> Result<MusicalSymbol> {
    const MusicalSymbol* s = draft.graph().find(id);
    if (!s) return bad("unknown staff line " + id.str());
    return *s;
  };
  auto save = [&](MusicalSymbol s, const InsertedSystem& sys) -> Status {
    if (const std::string problem = checkInsertedSystem(sys); !problem.empty()) return bad(problem);
    writeInsertedSystem(s, sys);
    s.user_edited = true;
    if (auto st = draft.update(std::move(s)); !st) return st;
    changed.push_back(sys.id.str());
    return okStatus();
  };
  // Events stored on a system (all of them, or those of some measures).
  auto boundEvents = [&](const SymbolId& system, const std::set<int>* serials) {
    std::vector<SymbolId> out;
    for (const auto& s : draft.graph().symbols()) {
      const auto idx = boundSystemIndex(s);
      if (!idx || *idx != system.index) continue;
      if (serials) {
        int serial = -1;
        for (const auto& [k, v] : s.attributes) {
          if (k == kInsertedMeasureAttr) serial = static_cast<int>(std::lround(v));
        }
        if (!serials->contains(serial)) continue;
      }
      out.push_back(s.id);
    }
    return out;
  };
  auto removeEvents = [&](const std::vector<SymbolId>& ids) -> Status {
    for (const auto& id : ids) {
      if (auto st = draft.remove(id); !st) return st;
      deleted.push_back(id.str());
    }
    return okStatus();
  };
  // Context requested in `req` on top of `base` (absent: keep; null: inherit).
  auto requestedContext = [&](InsertedSystem& sys, bool fromRequestOnly) -> Status {
    if (req.has("clefs")) {
      if (!req["clefs"].isArray()) return bad("clefs must be an array (one per staff; null = inherited)");
      const auto& items = req["clefs"].items();
      if (static_cast<int>(items.size()) > sys.staves) return bad("more clefs than staves");
      sys.clefs.assign(static_cast<std::size_t>(sys.staves), std::nullopt);
      for (std::size_t k = 0; k < items.size(); ++k) {
        auto c = clefOf(items[k]);
        if (!c) return c.error();
        sys.clefs[k] = *c;
      }
    } else if (fromRequestOnly) {
      sys.clefs.assign(static_cast<std::size_t>(sys.staves), std::nullopt);
    }
    if (req.has("fifths")) {
      if (req["fifths"].isNull()) sys.fifths.reset();
      else if (!req["fifths"].isNumber()) return bad("fifths must be a number -7..7 or null");
      else sys.fifths = req["fifths"].asInt(0);
    }
    if (req.has("time")) {
      if (auto st = timeOf(req["time"], sys.meter, sys.display); !st) return st;
    }
    return okStatus();
  };

  Status st = okStatus();
  if (op == "insert_system") {
    const int count = req["count"].asInt(1);
    if (count < 1 || count > kMaxInsertedSystemsPerRequest) {
      return bad("insert 1.." + std::to_string(kMaxInsertedSystemsPerRequest) + " staff lines at once");
    }
    const int measureCount = req["measures"].asInt(4);
    if (measureCount < 1 || measureCount > kMaxInsertedMeasures) {
      return bad("a staff line holds 1.." + std::to_string(kMaxInsertedMeasures) + " measures");
    }
    const std::string position = req["position"].asString("end");
    // Index in `systems` of the new lines' successor (systems.size(): end).
    std::size_t at = systems.size();
    const PageSystem* anchor = nullptr;
    if (position == "start") {
      at = 0;
    } else if (position == "end") {
      at = systems.size();
    } else if (position == "above" || position == "below") {
      std::optional<std::size_t> found;
      if (req.has("system")) {
        const auto id = SymbolId::parse(req["system"].asString());
        for (std::size_t k = 0; k < systems.size(); ++k) {
          if (systems[k].inserted && id && systems[k].inserted->id == *id) found = k;
        }
      } else if (req.has("system_index")) {
        for (std::size_t k = 0; k < systems.size(); ++k) {
          if (systems[k].system_index == req["system_index"].asInt(-1)) found = k;
        }
      } else if (req.has("measure_id")) {
        const std::string mid = req["measure_id"].asString();
        for (std::size_t k = 0; k < systems.size(); ++k) {
          for (const Measure* m : systems[k].measures) {
            if (m->id == mid) found = k;
          }
          if (!found) {
            for (const auto& m : measures.measures) {
              if (m.id == mid && m.system_index == systems[k].system_index) found = k;
            }
          }
        }
      } else {
        return bad("above / below needs the staff line: system_index, system (inserted id) or measure_id");
      }
      if (!found) return bad("unknown staff line on this page");
      anchor = &systems[*found];
      at = position == "above" ? *found : *found + 1;
    } else {
      return bad("position must be start, end, above or below");
    }
    const PageSystem* prev = at > 0 ? &systems[at - 1] : nullptr;
    const PageSystem* next = at < systems.size() ? &systems[at] : nullptr;
    const double lo = prev ? prev->order : (next ? next->order - 1.0 : 0.0);
    const double hi = next ? next->order : (prev ? prev->order + 1.0 : static_cast<double>(count));
    if (!(hi > lo) || (hi - lo) / (count + 1) < 1e-9) {
      return bad("too many staff lines inserted at the same place; insert next to another line");
    }

    // Staves: requested, else those of the neighbouring line.
    const PageSystem* model = anchor ? anchor : (prev ? prev : next);
    const int stavesCount = req.has("staves") ? req["staves"].asInt(0)
                                             : (model ? static_cast<int>(model->staves.size()) : 1);
    if (stavesCount < 1 || stavesCount > kMaxInsertedStaves) {
      return bad("a staff line holds 1.." + std::to_string(kMaxInsertedStaves) + " staves");
    }

    InsertedSystem proto;
    proto.staves = stavesCount;
    for (int k = 1; k <= measureCount; ++k) proto.measures.push_back(k);
    proto.next_serial = measureCount + 1;
    if (auto s2 = requestedContext(proto, true); !s2) return s2.error();

    // Inheritance: values not given follow the preceding line when it has
    // the same staves (on this page, or the last line of the previous page).
    std::optional<ContextValues> before;
    if (prev && static_cast<int>(prev->staves.size()) == stavesCount) {
      before = contextOf(*prev, true, static_cast<std::size_t>(page));
    } else if (!prev && page > 0 &&
               pages_[static_cast<std::size_t>(page - 1)].stages[NS_STAGE_BARLINES].state == NS_STATE_COMPLETED) {
      const MeasureStructure pm = measuresLocked(page - 1);
      if (!pm.systems.empty() && static_cast<int>(pm.systems.back().staves.size()) == stavesCount &&
          !pm.systems.back().measures.empty()) {
        PageSystem last;
        last.system_index = pm.systems.back().system_index;
        last.staves = pm.systems.back().staves;
        std::sort(last.staves.begin(), last.staves.end());
        last.measures.push_back(&pm.measures[pm.systems.back().measures.back()]);
        before = contextOf(last, true, static_cast<std::size_t>(page - 1));
      }
    }
    // Explicit fallback: the following line's opening context.
    const std::optional<ContextValues> after =
        next && static_cast<int>(next->staves.size()) == stavesCount
            ? std::optional<ContextValues>(contextOf(*next, false, static_cast<std::size_t>(page)))
            : std::nullopt;
    std::vector<std::string> unknown;
    for (int k = 0; k < stavesCount; ++k) {
      auto& c = proto.clefs[static_cast<std::size_t>(k)];
      if (c) continue;
      const bool inherited = before && static_cast<std::size_t>(k) < before->clefs.size() && before->clefs[k];
      if (inherited) continue;
      if (after && static_cast<std::size_t>(k) < after->clefs.size() && after->clefs[k]) c = after->clefs[k];
      else unknown.push_back("clef of staff " + std::to_string(k + 1));
    }
    if (!req.has("fifths") && !(before && before->fifths)) {
      if (after && after->fifths) proto.fifths = after->fifths;
      else unknown.push_back("key signature");
    }
    if (!req.has("time") && !(before && before->meter)) {
      if (after && after->meter) {
        proto.meter = after->meter;
        proto.display = after->display;
      } else {
        unknown.push_back("time signature");
      }
    }
    if (!unknown.empty()) {
      std::string list;
      for (std::size_t i = 0; i < unknown.size(); ++i) list += (i ? ", " : "") + unknown[i];
      warnings.push_back("unknown here and not chosen: " + list + " (choose it in the staff line settings)");
    }
    if (const std::string problem = checkInsertedSystem(proto); !problem.empty()) return bad(problem);
    for (int i = 0; i < count; ++i) {
      InsertedSystem sys = proto;
      sys.order = lo + (hi - lo) * (i + 1) / (count + 1);
      MusicalSymbol s;
      s.type = SymbolType::kMusicalEvent;
      s.subtype = std::string(kInsertedSystemSubtype);
      s.page_index = static_cast<std::size_t>(page);
      s.staff_index = -1;
      s.bounds = BoundingBox{0, 0, 0, 0};
      s.original_bounds = s.bounds;
      writeInsertedSystem(s, sys);
      s.user_edited = true;
      auto id = draft.add(std::move(s), true);
      if (!id) return id.error();
      created.push_back(id->str());
    }
    if (label.empty()) {
      const std::string what = count == 1 ? "staff line" : std::to_string(count) + " staff lines";
      label = position == "start" ? "Insert " + what + " at the beginning"
              : position == "end" ? "Insert " + what + " at the end"
                                  : "Insert " + what + (position == "above" ? " above" : " below");
    }
  } else if (op == "delete_system") {
    std::vector<std::string> texts;
    if (req["systems"].isArray()) {
      for (const auto& v : req["systems"].items()) texts.push_back(v.asString());
    } else {
      texts.push_back(req["system"].asString());
    }
    if (texts.empty() || texts.front().empty()) return bad("no staff line given");
    int content = 0;
    std::vector<SymbolId> ids;
    for (const auto& t : texts) {
      auto ps = findInserted(t);
      if (!ps) return ps.error();
      ids.push_back((*ps)->inserted->id);
      content += static_cast<int>(boundEvents((*ps)->inserted->id, nullptr).size());
    }
    if (content > 0 && !confirm) {
      return bad("the staff line contains " + std::to_string(content) +
                 " notes or rests: confirm to delete it with its content (\"confirm\": true)");
    }
    for (const auto& id : ids) {
      if (st = removeEvents(boundEvents(id, nullptr)); !st) return st.error();
      if (st = draft.remove(id); !st) return st.error();
      deleted.push_back(id.str());
    }
    if (label.empty()) label = ids.size() == 1 ? "Delete staff line" : "Delete " + std::to_string(ids.size()) + " staff lines";
  } else if (op == "set_system_measures" || op == "insert_measure" || op == "delete_measure" ||
             op == "set_system_context") {
    auto ps = findInserted(req["system"].asString());
    if (!ps) return ps.error();
    InsertedSystem sys = *(*ps)->inserted;
    auto sym = stored(sys.id);
    if (!sym) return sym.error();
    std::set<int> dropped;
    if (op == "set_system_measures") {
      const int n = req["measures"].asInt(0);
      if (n < 1 || n > kMaxInsertedMeasures) {
        return bad("a staff line holds 1.." + std::to_string(kMaxInsertedMeasures) + " measures");
      }
      while (static_cast<int>(sys.measures.size()) > n) {
        dropped.insert(sys.measures.back());
        sys.measures.pop_back();
      }
      while (static_cast<int>(sys.measures.size()) < n) sys.measures.push_back(sys.next_serial++);
      if (label.empty()) label = "Set staff line to " + std::to_string(n) + (n == 1 ? " measure" : " measures");
    } else if (op == "insert_measure") {
      const int n = static_cast<int>(sys.measures.size());
      int at = req["at"].asInt(n);
      if (req.has("before") || req.has("after")) {
        const std::string mid = (req.has("before") ? req["before"] : req["after"]).asString();
        at = -1;
        for (int k = 0; k < n; ++k) {
          if (sys.measureId(sys.measures[static_cast<std::size_t>(k)]) == mid) at = req.has("before") ? k : k + 1;
        }
        if (at < 0) return bad("measure '" + mid + "' is not on this staff line");
      }
      if (at < 0 || at > n) return bad("measure position must be 0.." + std::to_string(n));
      if (n >= kMaxInsertedMeasures) return bad("a staff line holds at most " + std::to_string(kMaxInsertedMeasures) + " measures");
      sys.measures.insert(sys.measures.begin() + at, sys.next_serial++);
      if (label.empty()) label = "Add a measure to the staff line";
    } else if (op == "delete_measure") {
      const std::string mid = req["measure_id"].asString();
      auto it = std::find_if(sys.measures.begin(), sys.measures.end(), [&](int serial) { return sys.measureId(serial) == mid; });
      if (it == sys.measures.end()) return bad("measure '" + mid + "' is not on this staff line");
      if (sys.measures.size() == 1) return bad("a staff line keeps at least one measure: delete the staff line instead");
      dropped.insert(*it);
      sys.measures.erase(it);
      if (label.empty()) label = "Delete a measure of the staff line";
    } else {
      if (st = requestedContext(sys, false); !st) return st.error();
      if (label.empty()) label = "Change staff line clef, key or time";
    }
    if (!dropped.empty()) {
      const auto lost = boundEvents(sys.id, &dropped);
      if (!lost.empty() && !confirm) {
        return bad("the removed measures contain " + std::to_string(lost.size()) +
                   " notes or rests: confirm to remove them (\"confirm\": true)");
      }
      if (st = removeEvents(lost); !st) return st.error();
    }
    if (st = save(std::move(*sym), sys); !st) return st.error();
  } else {
    return bad("unknown op '" + op + "'");
  }

  const bool dry = req["validate_only"].asBool(false);
  if (!dry) {
    if (draft.empty()) return bad("nothing to change");
    draft.setLabel(label);
    auto c = editor.commit(std::move(draft));
    if (!c) return c.error();
    for (const auto& i : c->warnings) warnings.push_back(i.message);
    NAVASYNC_LOG(kInfo, "staff-line", "page " << page + 1 << ": " << label);
  }
  JsonWriter w(0);
  auto list = [&](const char* key, const std::vector<std::string>& v) {
    w.key(key).beginArray();
    for (const auto& s : v) w.value(s);
    w.endArray();
  };
  w.beginObject();
  w.field("format", "navasync.music_edit/1").field("op", op).field("label", label).field("validated_only", dry);
  list("created", created);
  list("changed", changed);
  list("deleted", deleted);
  list("warnings", warnings);
  w.endObject();
  return w.str();
}

}  // namespace navasync::capi
