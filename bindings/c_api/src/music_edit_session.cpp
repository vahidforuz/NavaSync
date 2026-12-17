// Step 16.6: musical editing of the digital score (Session::musicEdit).
//
// Every request becomes one correction transaction of the page's editor
// (one undo / redo step, persisted and carried over recognition reruns like
// every other correction). See navasync/correction/music_edit.hpp.

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "navasync/common/logging.hpp"
#include "navasync/correction/inserted_systems.hpp"
#include "navasync/correction/manual_symbols.hpp"
#include "navasync/correction/music_edit.hpp"
#include "navasync/correction/symbol_editor.hpp"
#include "navasync/io/json_reader.hpp"
#include "navasync/io/json_writer.hpp"
#include "navasync/recognition/duration/duration.hpp"
#include "navasync/navasync_c.h"
#include "session.hpp"

namespace navasync::capi {

namespace {

Error bad(const std::string& message) { return makeError(ErrorCode::kInvalidArgument, "music edit: " + message); }

using Attrs = std::vector<std::pair<std::string, double>>;

std::optional<SymbolId> eventId(const std::string& text) {
  std::string key = text;
  for (const char* prefix : {"note_", "rest_"}) {
    if (key.rfind(prefix, 0) == 0) key = key.substr(5);
  }
  auto id = SymbolId::parse(key);
  if (!id || (id->type != SymbolType::kNotehead && id->type != SymbolType::kRest &&
              id->type != SymbolType::kMusicalEvent)) {
    return std::nullopt;
  }
  return id;
}

/// "sharp" → 1 ...; "context"/"none" → nullopt (with `ok`).
std::optional<int> accidentalValue(const std::string& name, bool& ok) {
  static const std::map<std::string, int, std::less<>> k = {
      {"double_flat", -2}, {"flat", -1}, {"natural", 0}, {"sharp", 1}, {"double_sharp", 2}};
  ok = true;
  if (auto it = k.find(name); it != k.end()) return it->second;
  ok = name.empty() || name == "context" || name == "none";
  return std::nullopt;
}

std::string pitchKey(int step, int octave, int alter) { return pitchName(step, octave, alter); }

/// A chord group number of no existing group (step 17). Manual groups use a
/// range above every symbol index so they never meet a group named after
/// an inserted event (16.7).
int newChordGroup(const SymbolGraph& graph) {
  int top = 10'000'000;
  for (const auto& sym : graph.symbols()) {
    for (const auto& [k, v] : sym.attributes) {
      if (k == kEventChordAttr && v >= top) top = static_cast<int>(v) + 1;
    }
  }
  return top;
}

}  // namespace

Result<std::string> Session::musicEdit(int page, const std::string& request) {
  if (run_active_) return stateError("busy: editing is not possible while a recognition run is in progress");
  auto parsed = parseJson(request);
  if (!parsed) return bad(parsed.error().message);
  const JsonValue& req = *parsed;
  if (!req.isObject()) return bad("the request must be a JSON object");
  const std::string op = req["op"].asString();
  if (op == "copy" || op == "cut" || op == "paste" || op == "duplicate" || op == "validate_clipboard") {
    return musicClipboard(page, req);
  }
  if (isStaffLineOp(op)) return staffLines(page, req);
  std::lock_guard lock(mutex_);
  if (!document_) return stateError("no document is open");
  if (auto st = checkPage(page); !st) return st.error();
  PageData& d = pages_[static_cast<std::size_t>(page)];
  if (d.stages[NS_STAGE_DURATION].state != NS_STATE_COMPLETED) {
    return stateError("musical editing needs the 'duration' stage on this page");
  }
  auto both = durationsLocked(page);
  if (!both) return both.error();
  const PitchInterpretation& notes = both->first;
  const DurationInterpretation& rests = both->second;
  auto context = contextLocked(page);
  if (!context) return context.error();
  const MusicalContextResolutionResult& ctx = *context;

  auto noteOf = [&](const SymbolId& id) -> const InterpretedNote* { return notes.find(id); };
  auto restOf = [&](const SymbolId& id) -> const InterpretedRest* { return rests.findRest(id); };

  // --- listing ---------------------------------------------------------------------
  if (op == "list") {
    JsonWriter w(0);
    w.beginObject();
    w.field("format", "navasync.music_events/1");
    w.field("page_index", static_cast<std::uint64_t>(page));
    w.key("events").beginArray();
    auto duration = [&](const NoteDuration& du) {
      w.key("type");
      if (du.type) w.value(std::string(toString(*du.type)));
      else w.null();
      w.field("dots", static_cast<std::int64_t>(du.dots));
      w.key("tuplet");
      if (du.tuplet) {
        w.beginObject().field("actual", static_cast<std::int64_t>(du.tuplet->actual));
        w.field("normal", static_cast<std::int64_t>(du.tuplet->normal)).endObject();
      } else {
        w.null();
      }
      w.key("written");
      if (du.written) w.value(du.written->str());
      else w.null();
      w.key("effective");
      if (du.effective) w.value(du.effective->str());
      else w.null();
      w.field("full_measure", du.full_measure);
      w.field("duration_status", std::string(toString(du.status)));
      w.field("manual_duration", du.manual_override);
    };
    // One effective (corrected) recognition for the whole listing. It must
    // outlive every symbol pointer taken from it: effectiveRecognition()
    // returns by value, and a pointer into that temporary dangles as soon as
    // the statement ends (heap-use-after-free; a segmentation fault in
    // release builds when the freed symbol vector was unmapped).
    const SymbolRecognitionResult recognition = effectiveRecognition(d);
    auto common = [&](const SymbolId& id, int staff, const std::string& measure, int logical, double x,
                      const std::string& ctxId) {
      const MusicalSymbol* s = recognition.graph.find(id);
      const std::string prov = id.type == SymbolType::kMusicalEvent ? "inserted"
                               : (s && (s->user_edited || s->origin == SymbolOrigin::kManual)) ? "corrected"
                                                                                                : "automatic";
      w.field("id", id.str()).field("provenance", prov);
      w.field("staff_index", static_cast<std::int64_t>(staff)).field("measure_id", measure);
      w.field("measure_index", static_cast<std::int64_t>(logical)).field("order", x, 2);
      w.field("verified", s && s->verified);
      const MusicalContext* c = ctx.contextAt(static_cast<std::size_t>(page), staff, measure, x);
      w.field("context_id", ctxId);
      w.key("clef");
      if (c && c->clef) w.value(*c->clef);
      else w.null();
      w.key("fifths");
      if (c && c->fifths) w.value(static_cast<std::int64_t>(*c->fifths));
      else w.null();
      w.key("meter");
      if (c && c->meter) w.value(std::to_string(c->meter->numerator) + "/" + std::to_string(c->meter->denominator));
      else w.null();
    };
    // Step 17: chord, voice and onset of the event holding a note or rest.
    auto rhythmic = [&](const SymbolId& id) {
      const RhythmicEvent* ev = rests.eventOfSymbol(id);
      const MusicalSymbol* s = recognition.graph.find(id);
      w.key("voice");
      if (ev) w.value(static_cast<std::int64_t>(ev->voice));
      else w.null();
      w.key("onset");
      if (ev && ev->onset) w.value(ev->onset->str());
      else w.null();
      w.key("event_id");
      if (ev) w.value(ev->id);
      else w.null();
      w.key("chord_id");
      if (ev && ev->isChord()) w.value(ev->id);
      else w.null();
      w.key("chord_members").beginArray();
      if (ev && ev->isChord()) {
        for (const auto& h : ev->noteheads) w.value(h.str());
      }
      w.endArray();
      w.field("chord_source", ev ? ev->chord_source : std::string());
      w.field("chord_confidence", ev ? ev->chord_confidence : 0.0, 2);
      w.field("voice_source", ev ? ev->voice_source : std::string());
      w.field("voice_confidence", ev ? ev->voice_confidence : 0.0, 2);
      w.field("voice_ambiguous", ev && ev->voice_ambiguous);
      w.field("manual_voice", s && manualVoice(*s).has_value());
      w.field("stem_direction", static_cast<std::int64_t>(ev ? ev->stem_direction : 0));
    };
    for (const auto& n : notes.notes) {
      w.beginObject();
      w.field("kind", "note");
      common(n.notehead, n.staff_index, n.measure_id, n.logical_measure_index, n.center.x, n.context_id);
      w.key("step");
      if (n.step) w.value(std::string(1, stepLetter(*n.step)));
      else w.null();
      w.key("octave");
      if (n.octave) w.value(static_cast<std::int64_t>(*n.octave));
      else w.null();
      w.key("alter");
      if (n.alter) w.value(static_cast<std::int64_t>(*n.alter));
      else w.null();
      w.field("name", n.name);
      w.key("midi");
      if (n.midi) w.value(static_cast<std::int64_t>(*n.midi));
      else w.null();
      w.key("written_accidental");
      if (n.written_accidental) w.value(static_cast<std::int64_t>(*n.written_accidental));
      else w.null();
      w.field("has_accidental_symbol", n.accidental.has_value());
      // Staff position of the (possibly edited) pitch with the clef in
      // effect; graphic_position is where the notehead was recognised.
      {
        const MusicalContext* c = ctx.contextAt(static_cast<std::size_t>(page), n.staff_index, n.measure_id, n.center.x);
        std::optional<int> pos;
        if (c && c->clef && n.step && n.octave) pos = positionOfPitch(*c->clef, *n.step, *n.octave);
        w.field("position", static_cast<std::int64_t>(pos.value_or(n.position)));
        w.field("graphic_position", static_cast<std::int64_t>(n.position));
      }
      w.field("pitch_status", std::string(toString(n.status)));
      w.field("manual_pitch", n.manual_override);
      if (n.duration) duration(*n.duration);
      rhythmic(n.notehead);
      std::vector<std::string> warns = n.warnings;
      if (n.duration) warns.insert(warns.end(), n.duration->warnings.begin(), n.duration->warnings.end());
      w.key("warnings").beginArray();
      for (const auto& x : warns) w.value(x);
      w.endArray();
      w.endObject();
    }
    for (const auto& r : rests.rests) {
      w.beginObject();
      w.field("kind", "rest");
      common(r.rest, r.staff_index, r.measure_id, r.logical_measure_index, r.center.x, r.context_id);
      duration(r.duration);
      rhythmic(r.rest);
      w.key("warnings").beginArray();
      for (const auto& x : r.duration.warnings) w.value(x);
      w.endArray();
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
  const MeasureStructure measures = measuresLocked(page);
  // Detected staves and those of inserted staff lines (step 16.9).
  const StaffDetectionResult staves = effectiveStaves(d);
  const InsertedLayout inserted = insertedLayout(d);
  std::vector<std::string> created, changed, deleted, warnings;
  std::string label = req["label"].asString();
  CorrectionDraft draft = editor.begin("Music edit");

  auto targets = [&](bool needOne) -> Result<std::vector<SymbolId>> {
    std::vector<SymbolId> out;
    std::set<SymbolId> seen;
    const JsonValue& list = req.has("events") ? req["events"] : req["event"];
    std::vector<std::string> texts;
    if (list.isArray()) {
      for (const auto& v : list.items()) texts.push_back(v.asString());
    } else if (list.isString()) {
      texts.push_back(list.asString());
    }
    if (texts.empty()) return bad("no events given");
    if (needOne && texts.size() != 1) return bad("exactly one event is needed");
    for (const auto& t : texts) {
      auto id = eventId(t);
      if (!id) return bad("'" + t + "' is not a note or rest id");
      if (!noteOf(*id) && !restOf(*id)) return bad("unknown or deleted event " + id->str());
      if (seen.insert(*id).second) out.push_back(*id);
    }
    return out;
  };
  auto update = [&](const SymbolId& id, const Attrs& set, const std::vector<std::string>& erase,
                    std::optional<std::string> subtype = std::nullopt, std::optional<bool> verified = std::nullopt) -> Status {
    const MusicalSymbol* cur = draft.graph().find(id);
    if (!cur) return bad("unknown symbol " + id.str());
    MusicalSymbol s = *cur;
    for (const auto& k : erase) eraseSymbolAttribute(s, k);
    for (const auto& [k, v] : set) setSymbolAttribute(s, k, v);
    if (subtype) s.subtype = *subtype;
    if (verified) s.verified = *verified;
    s.user_edited = true;
    if (auto st = draft.update(std::move(s)); !st) return st;
    changed.push_back(id.str());
    return okStatus();
  };
  auto pitchAttrs = [&](int step, int octave, int alter, std::optional<int> written) {
    Attrs a = pitchOverrideAttributes(step, octave, alter, false);
    if (written) a.emplace_back(std::string(kWrittenAccidentalAttr), *written);
    return a;
  };
  const std::vector<std::string> noWritten{std::string(kWrittenAccidentalAttr)};
  // Duration of a request ("type", "dots", "tuplet"), defaulting to `base`.
  auto durationOf = [&](const JsonValue& v, const NoteDuration* base, bool rest) -> Result<Attrs> {
    int typeCode = base && base->type ? static_cast<int>(*base->type) : -1;
    if (v.has("type")) {
      const auto parsedType = parseNoteType(v["type"].asString());
      if (!parsedType) return bad("unknown duration type '" + v["type"].asString() + "'");
      typeCode = static_cast<int>(*parsedType);
    }
    if (typeCode < 0) return bad("the duration type is unknown; give \"type\"");
    int dots = base ? base->dots : 0;
    if (v.has("dots")) dots = v["dots"].asInt(-1);
    if (dots < 0 || dots > 3) return bad("dots must be 0..3");
    std::optional<TupletRatio> tuplet = base ? base->tuplet : std::nullopt;
    if (v.has("tuplet")) {
      if (v["tuplet"].isNull()) {
        tuplet.reset();
      } else {
        TupletRatio t{v["tuplet"]["actual"].asInt(0), v["tuplet"]["normal"].asInt(0)};
        if (!t.valid()) return bad("tuplet needs actual and normal 1..64");
        tuplet = t;
      }
    }
    bool full = rest && v["full_measure"].asBool(false);
    const auto t = static_cast<NoteType>(typeCode);
    if (full && (t != NoteType::kWhole || dots != 0 || tuplet)) return bad("a full-measure rest is an undotted whole rest");
    return durationOverrideAttributes(t, dots, tuplet, full, false);
  };

  // Place of a new event: staff, measure, ordering x.
  struct Place {
    int staff = -1;
    const Measure* measure = nullptr;
    double x = 0, y = 0;
  };
  auto placeOf = [&](int staff, const std::string& measureId, const JsonValue& v) -> Result<Place> {
    Place p;
    p.staff = staff;
    const Staff* st = nullptr;
    for (const auto& s : staves.staves) {
      if (s.index == staff) st = &s;
    }
    if (!st) return bad("unknown staff " + std::to_string(staff));
    for (const auto& m : measures.measures) {
      if (m.id == measureId && std::find(m.staves.begin(), m.staves.end(), staff) != m.staves.end()) p.measure = &m;
    }
    if (!p.measure) return bad("measure '" + measureId + "' is not on staff " + std::to_string(staff));
    std::vector<double> xs;
    for (const auto& n : notes.notes) {
      if (n.staff_index == staff && n.measure_id == measureId) xs.push_back(n.center.x);
    }
    for (const auto& r : rests.rests) {
      if (r.staff_index == staff && r.measure_id == measureId) xs.push_back(r.center.x);
    }
    std::optional<double> anchor;
    bool before = false;
    if (v.has("after") || v.has("before")) {
      before = v.has("before");
      auto aid = eventId((before ? v["before"] : v["after"]).asString());
      const InterpretedNote* an = aid ? noteOf(*aid) : nullptr;
      const InterpretedRest* ar = aid ? restOf(*aid) : nullptr;
      if (!an && !ar) return bad("unknown anchor event");
      const int as = an ? an->staff_index : ar->staff_index;
      const std::string& am = an ? an->measure_id : ar->measure_id;
      if (as != staff || am != measureId) return bad("the anchor event is not in that staff and measure");
      anchor = an ? an->center.x : ar->center.x;
    }
    p.x = insertionX(p.measure->left.right, p.measure->right.left, xs, anchor, before);
    p.y = st->yForStep(4, p.x);
    return p;
  };
  auto addEvent = [&](const Place& p, bool note, const Attrs& attrs) -> Result<SymbolId> {
    MusicalSymbol s;
    s.type = SymbolType::kMusicalEvent;
    s.subtype = note ? "note" : "rest";
    s.page_index = static_cast<std::size_t>(page);
    s.staff_index = p.staff;
    // An empty box; the exact centre orders the event (repeated insertions
    // between the same neighbours keep distinct midpoints).
    const BoundingBox box{static_cast<int>(std::lround(p.x)), static_cast<int>(std::lround(p.y)), 0, 0};
    placeSymbol(s, box, CoordinateSpace::kProcessed, d.deskew.transform);
    s.bounds = box;
    s.center = Point{p.x, p.y};
    for (const auto& [k, v] : attrs) setSymbolAttribute(s, k, v);
    setSymbolAttribute(s, std::string(kEventMeasureAttr), p.measure->logical_index);
    (void)bindToInsertedStaff(s, inserted, p.staff, p.x);  // stored by place on an inserted line
    s.user_edited = true;
    auto id = draft.add(std::move(s), true);
    if (!id) return id.error();
    created.push_back(id->str());
    return *id;
  };
  // Pitch of a new note at a place: explicit step/octave, or a staff
  // position read with the clef in effect; alteration explicit or from the
  // key and the measure.
  auto newPitch = [&](const Place& p, const JsonValue& v) -> Result<Attrs> {
    const MusicalContext* c = ctx.contextAt(static_cast<std::size_t>(page), p.staff, p.measure->id, p.x);
    int step = 0, octave = 0;
    if (v.has("step")) {
      const std::string s = v["step"].asString();
      const auto st = s.size() == 1 ? parseStepLetter(s[0]) : std::nullopt;
      if (!st || !v["octave"].isNumber()) return bad("step (A-G) needs an octave");
      step = *st;
      octave = v["octave"].asInt(0);
    } else if (v.has("position")) {
      if (!c || !c->clef) return bad("the clef at this place is unknown: give the pitch (step and octave) explicitly");
      const auto dp = pitchOfPosition(*c->clef, v["position"].asInt(0));
      if (!dp) return bad("clef '" + *c->clef + "' is not supported: give the pitch explicitly");
      step = dp->step;
      octave = dp->octave;
    } else {
      return bad("a note needs \"position\" (staff position) or \"step\" and \"octave\"");
    }
    bool ok = false;
    std::optional<int> written = accidentalValue(v["accidental"].asString(), ok);
    if (!ok) return bad("unknown accidental '" + v["accidental"].asString() + "'");
    int alter = 0;
    if (v.has("alter")) {
      alter = v["alter"].asInt(0);
    } else if (written) {
      alter = *written;
    } else {
      auto a = contextualAlteration(notes, p.staff, p.measure->id, p.x, step, octave, c ? c->fifths : std::nullopt,
                                    SymbolId{});
      if (!a) return bad("the key signature here is unknown: choose an accidental");
      alter = *a;
    }
    if (!pitchSupported(step, octave, alter)) return bad("pitch " + pitchName(step, octave, alter) + " is out of range");
    return pitchAttrs(step, octave, alter, written);
  };
  // A request object for a new event's place: its own staff/measure or
  // those of `like` (replacement).
  auto insert = [&](bool note, const JsonValue& v, std::optional<Place> at) -> Result<SymbolId> {
    Place p;
    if (at) {
      p = *at;
    } else {
      auto pl = placeOf(v["staff"].asInt(-1), v["measure_id"].asString(), v);
      if (!pl) return pl.error();
      p = *pl;
    }
    Attrs attrs;
    if (note) {
      auto pa = newPitch(p, v);
      if (!pa) return pa.error();
      attrs = *pa;
    }
    auto da = durationOf(v, nullptr, !note);
    if (!da) return da.error();
    if (!note && v["full_measure"].asBool(false)) {
      const MusicalContext* c = ctx.contextAt(static_cast<std::size_t>(page), p.staff, p.measure->id, p.x);
      if (!c || !c->meter) return bad("the time signature here is unknown: a full-measure rest needs it");
    }
    attrs.insert(attrs.end(), da->begin(), da->end());
    // Step 17: the voice the user is writing in (absent: automatic).
    if (v.has("voice") && !v["voice"].isNull()) {
      const int voice = v["voice"].asInt(0);
      if (voice < 1 || voice > kMaxVoiceNumber) return bad("voice must be 1.." + std::to_string(kMaxVoiceNumber));
      attrs.emplace_back(std::string(kVoiceAttr), voice);
    }
    return addEvent(p, note, attrs);
  };
  auto placeOfEvent = [&](const SymbolId& id) -> Result<Place> {
    const InterpretedNote* n = noteOf(id);
    const InterpretedRest* r = restOf(id);
    Place p;
    p.staff = n ? n->staff_index : r->staff_index;
    const std::string& m = n ? n->measure_id : r->measure_id;
    for (const auto& mm : measures.measures) {
      if (mm.id == m) p.measure = &mm;
    }
    if (!p.measure) return bad(id.str() + " has no measure: it cannot be replaced in place");
    p.x = n ? n->center.x : r->center.x;
    p.y = n ? n->center.y : r->center.y;
    return p;
  };

  Status st = okStatus();
  if (op == "insert_note" || op == "insert_rest") {
    auto id = insert(op == "insert_note", req, std::nullopt);
    if (!id) return id.error();
    if (label.empty()) label = op == "insert_note" ? "Insert note" : "Insert rest";
  } else if (op == "delete") {
    auto ids = targets(false);
    if (!ids) return ids.error();
    for (const auto& id : *ids) {
      if (st = draft.remove(id); !st) return st.error();
      deleted.push_back(id.str());
    }
    if (label.empty()) label = ids->size() == 1 ? "Delete " + ids->front().str() : "Delete " + std::to_string(ids->size()) + " events";
  } else if (op == "set_pitch" || op == "move" || op == "set_accidental") {
    auto ids = targets(false);
    if (!ids) return ids.error();
    // Compute every new pitch first: the operation is all or nothing.
    std::vector<std::tuple<SymbolId, Attrs, std::vector<std::string>>> plan;
    for (const auto& id : *ids) {
      const InterpretedNote* n = noteOf(id);
      if (!n) return bad(id.str() + " is a rest: pitch operations apply to notes only");
      if (op == "set_pitch") {
        const std::string s = req["step"].asString();
        const auto stp = s.size() == 1 ? parseStepLetter(s[0]) : std::nullopt;
        if (!stp || !req["octave"].isNumber()) return bad("set_pitch needs step (A-G), octave and alter or accidental");
        bool ok = false;
        const auto written = accidentalValue(req["accidental"].asString(), ok);
        if (!ok) return bad("unknown accidental");
        int alter = req.has("alter") ? req["alter"].asInt(0) : written.value_or(0);
        if (!req.has("alter") && !written) {
          auto a = contextualAlteration(notes, n->staff_index, n->measure_id, n->center.x, *stp, req["octave"].asInt(0),
                                        n->fifths, id);
          if (!a) return bad("the key signature at " + id.str() + " is unknown: give alter or an accidental");
          alter = *a;
        }
        const int octave = req["octave"].asInt(0);
        if (!pitchSupported(*stp, octave, alter)) return bad("pitch out of range");
        plan.emplace_back(id, pitchAttrs(*stp, octave, alter, written), written ? std::vector<std::string>{} : noWritten);
        continue;
      }
      if (!n->step || !n->octave || !n->alter) return bad("the pitch of " + id.str() + " is not determined: set it first");
      int step = *n->step, octave = *n->octave, alter = *n->alter;
      std::optional<int> written;
      if (op == "set_accidental") {
        bool ok = false;
        written = accidentalValue(req["accidental"].asString(), ok);
        if (!ok || !req.has("accidental")) return bad("accidental must be sharp, flat, natural, double_sharp, double_flat or none");
        if (written) {
          alter = *written;
        } else {
          auto a = contextualAlteration(notes, n->staff_index, n->measure_id, n->center.x, step, octave, n->fifths, id);
          if (!a) return bad("the key signature at " + id.str() + " is unknown: choose an explicit accidental");
          alter = *a;
        }
      } else if (req.has("diatonic")) {
        const auto p = shiftDiatonic(step, octave, req["diatonic"].asInt(0));
        const std::string policy = req["accidental_policy"].asString("context");
        if (policy == "keep") {
          // keep the alteration
        } else if (policy == "context") {
          auto a = contextualAlteration(notes, n->staff_index, n->measure_id, n->center.x, p.step, p.octave, n->fifths, id);
          if (!a) {
            return bad("the key signature at " + id.str() + " is unknown: use accidental_policy \"keep\" or set the accidental");
          }
          alter = *a;
        } else {
          return bad("accidental_policy must be context or keep");
        }
        step = p.step;
        octave = p.octave;
      } else if (req.has("semitones")) {
        const auto sp = shiftChromatic(step, octave, alter, req["semitones"].asInt(0), n->fifths);
        if (!sp) return bad(id.str() + " would leave the MIDI range");
        step = sp->step;
        octave = sp->octave;
        alter = sp->alter;
      } else if (req.has("octaves")) {
        octave += req["octaves"].asInt(0);
      } else {
        return bad("move needs diatonic, semitones or octaves");
      }
      if (!pitchSupported(step, octave, alter)) {
        return bad(id.str() + " would become " + pitchKey(step, octave, alter) + ", outside the supported range");
      }
      plan.emplace_back(id, pitchAttrs(step, octave, alter, written), written ? std::vector<std::string>{} : noWritten);
    }
    for (const auto& [id, attrs, erase] : plan) {
      if (st = update(id, attrs, erase); !st) return st.error();
    }
    if (label.empty()) {
      const std::string what = ids->size() == 1 ? ids->front().str() : std::to_string(ids->size()) + " notes";
      if (op == "set_pitch") label = "Set pitch of " + what;
      else if (op == "set_accidental") label = "Change accidental of " + what;
      else if (req.has("diatonic")) label = "Move " + what + " by " + std::to_string(req["diatonic"].asInt(0)) + " step(s)";
      else if (req.has("semitones")) label = "Transpose " + what + " by " + std::to_string(req["semitones"].asInt(0)) + " semitone(s)";
      else label = "Move " + what + " by " + std::to_string(req["octaves"].asInt(0)) + " octave(s)";
    }
  } else if (op == "set_duration") {
    auto ids = targets(false);
    if (!ids) return ids.error();
    // Step 17: a chord has one duration: every member changes with it.
    {
      std::set<SymbolId> have(ids->begin(), ids->end());
      const std::size_t asked = ids->size();
      for (std::size_t i = 0; i < asked; ++i) {
        if (const RhythmicEvent* ev = rests.eventOfSymbol((*ids)[i]); ev && ev->isChord()) {
          for (const auto& h : ev->noteheads) {
            if (have.insert(h).second) ids->push_back(h);
          }
        }
      }
      if (ids->size() > asked) warnings.push_back("the whole chord changes duration");
    }
    std::vector<std::pair<SymbolId, Attrs>> plan;
    for (const auto& id : *ids) {
      const InterpretedNote* n = noteOf(id);
      const InterpretedRest* r = restOf(id);
      const NoteDuration* base = n ? (n->duration ? &*n->duration : nullptr) : &r->duration;
      auto a = durationOf(req, base, r != nullptr);
      if (!a) return makeError(a.error().code, a.error().message + " (" + id.str() + ")");
      plan.emplace_back(id, *a);
    }
    for (const auto& [id, attrs] : plan) {
      if (st = update(id, attrs, {}); !st) return st.error();
    }
    if (label.empty()) label = "Change duration of " + (ids->size() == 1 ? ids->front().str() : std::to_string(ids->size()) + " events");
  } else if (op == "replace") {
    auto ids = targets(true);
    if (!ids) return ids.error();
    const SymbolId id = ids->front();
    const JsonValue& with = req["with"];
    const std::string kind = with["kind"].asString();
    if (kind != "note" && kind != "rest") return bad("replace needs with.kind note or rest");
    const bool toNote = kind == "note";
    const bool isNote = noteOf(id) != nullptr;
    const NoteDuration* base = isNote ? (noteOf(id)->duration ? &*noteOf(id)->duration : nullptr) : &restOf(id)->duration;
    auto place = placeOfEvent(id);
    if (!place) return place.error();
    auto dur = durationOf(with, base, !toNote);
    if (!dur) return dur.error();
    if (id.type == SymbolType::kMusicalEvent) {
      // Inserted events keep their identity.
      Attrs attrs = *dur;
      std::vector<std::string> erase;
      if (toNote) {
        auto pa = newPitch(*place, with);
        if (!pa) return pa.error();
        attrs.insert(attrs.end(), pa->begin(), pa->end());
        bool ok = false;
        if (!accidentalValue(with["accidental"].asString(), ok)) erase = noWritten;
      } else {
        erase = {std::string(kPitchStepAttr), std::string(kPitchOctaveAttr), std::string(kPitchAlterAttr),
                 std::string(kPitchOverrideAttr), std::string(kPitchVerifiedAttr), std::string(kWrittenAccidentalAttr)};
      }
      if (st = update(id, attrs, erase, toNote ? "note" : "rest"); !st) return st.error();
    } else if (toNote == isNote) {
      Attrs attrs = *dur;
      std::vector<std::string> erase;
      if (toNote) {
        auto pa = newPitch(*place, with);
        if (!pa) return pa.error();
        attrs.insert(attrs.end(), pa->begin(), pa->end());
        bool ok = false;
        if (!accidentalValue(with["accidental"].asString(), ok)) erase = noWritten;
      }
      if (st = update(id, attrs, erase); !st) return st.error();
    } else {
      // A recognised note becomes a rest (or the reverse): the recognised
      // symbol is deleted (kept in the deletion record) and a new event takes
      // its place in the staff, measure and order.
      if (st = draft.remove(id); !st) return st.error();
      deleted.push_back(id.str());
      auto nid = insert(toNote, with, *place);
      if (!nid) return nid.error();
    }
    if (label.empty()) label = std::string(toNote ? (isNote ? "Replace note " : "Convert rest to note ") : (isNote ? "Convert note to rest " : "Replace rest ")) + id.str();
  } else if (op == "verify") {
    auto ids = targets(false);
    if (!ids) return ids.error();
    for (const auto& id : *ids) {
      Attrs attrs;
      if (const InterpretedNote* n = noteOf(id)) {
        if (n->step && n->octave && n->alter && !n->inserted) {
          attrs = pitchOverrideAttributes(*n->step, *n->octave, *n->alter, !n->manual_override);
        }
        if (n->duration && n->duration->type && !n->inserted) {
          const auto& du = *n->duration;
          auto da = durationOverrideAttributes(*du.type, du.dots, du.tuplet, du.full_measure, !du.manual_override);
          attrs.insert(attrs.end(), da.begin(), da.end());
        }
      } else if (const InterpretedRest* r = restOf(id); r && r->duration.type && id.type == SymbolType::kRest) {
        const auto& du = r->duration;
        attrs = durationOverrideAttributes(*du.type, du.dots, du.tuplet, du.full_measure, !du.manual_override);
      }
      if (st = update(id, attrs, {}, std::nullopt, true); !st) return st.error();
    }
    if (label.empty()) label = "Verify " + (ids->size() == 1 ? ids->front().str() : std::to_string(ids->size()) + " events");
  } else if (op == "restore") {
    auto ids = targets(false);
    if (!ids) return ids.error();
    for (const auto& id : *ids) {
      if (id.type == SymbolType::kMusicalEvent) return bad(id.str() + " was inserted: it has no automatic reading (delete it instead)");
      if (st = draft.restore(id); !st) return st.error();
      changed.push_back(id.str());
    }
    if (label.empty()) label = "Restore automatic recognition of " + (ids->size() == 1 ? ids->front().str() : std::to_string(ids->size()) + " events");
  } else if (op == "set_voice") {
    // Step 17: move notes, chords or rests to a voice (null: automatic).
    auto ids = targets(false);
    if (!ids) return ids.error();
    std::optional<int> voice;
    if (!req["voice"].isNull()) {
      voice = req["voice"].asInt(0);
      if (*voice < 1 || *voice > kMaxVoiceNumber) return bad("voice must be 1.." + std::to_string(kMaxVoiceNumber) + " or null");
    }
    std::vector<SymbolId> all;
    std::set<SymbolId> seen;
    for (const auto& id : *ids) {
      const RhythmicEvent* ev = rests.eventOfSymbol(id);
      std::vector<SymbolId> members = ev && !ev->isRest() ? ev->noteheads : std::vector<SymbolId>{id};
      for (const auto& m : members) {
        if (seen.insert(m).second) all.push_back(m);
      }
    }
    if (all.size() > ids->size()) warnings.push_back("whole chords move to the voice");
    for (const auto& id : all) {
      if (voice) st = update(id, {{std::string(kVoiceAttr), *voice}}, {});
      else st = update(id, {}, {std::string(kVoiceAttr)});
      if (!st) return st.error();
    }
    if (label.empty()) {
      label = (voice ? "Move to voice " + std::to_string(*voice) : std::string("Automatic voice for")) + " (" +
              std::to_string(ids->size()) + (ids->size() == 1 ? " event)" : " events)");
    }
  } else if (op == "add_to_chord") {
    // Step 17: a new note at the same rhythmic position as `event` (one
    // event, its duration), at "position" or "step"/"octave".
    auto ids = targets(true);
    if (!ids) return ids.error();
    const SymbolId anchor = ids->front();
    const InterpretedNote* an = noteOf(anchor);
    if (!an) return bad("a chord is built on a note, not a rest");
    if (!an->duration || !an->duration->type) return bad("the note's duration is unknown: set it first");
    auto pl = placeOfEvent(anchor);
    if (!pl) return pl.error();
    Place p = *pl;
    auto pa = newPitch(p, req);
    if (!pa) return pa.error();
    // The same pitch twice in one chord is refused.
    const RhythmicEvent* ev = rests.eventOfSymbol(anchor);
    const std::vector<SymbolId> members = ev ? ev->noteheads : std::vector<SymbolId>{anchor};
    int newStep = -1, newOctave = -1, newAlter = 0;
    for (const auto& [k, v] : *pa) {
      if (k == kPitchStepAttr) newStep = static_cast<int>(v);
      if (k == kPitchOctaveAttr) newOctave = static_cast<int>(v);
      if (k == kPitchAlterAttr) newAlter = static_cast<int>(v);
    }
    for (const auto& m : members) {
      const InterpretedNote* mn = noteOf(m);
      if (mn && mn->step == newStep && mn->octave == newOctave && mn->alter == newAlter) {
        return bad(pitchName(newStep, newOctave, newAlter) + " is already in the chord");
      }
    }
    const NoteDuration& du = *an->duration;
    Attrs attrs = *pa;
    for (const auto& a : durationOverrideAttributes(*du.type, du.dots, du.tuplet, false, false)) attrs.push_back(a);
    const MusicalSymbol* as = draft.graph().find(anchor);
    if (as) {
      if (auto mv = manualVoice(*as)) attrs.emplace_back(std::string(kVoiceAttr), *mv);
    }
    // Chord group: the anchor's, else a new one for every member.
    std::optional<int> group;
    if (as) {
      for (const auto& [k, v] : as->attributes) {
        if (k == kEventChordAttr && v > 0) group = static_cast<int>(v);
      }
    }
    if (!group) group = newChordGroup(draft.graph());
    attrs.emplace_back(std::string(kEventChordAttr), *group);
    auto id = addEvent(p, true, attrs);
    if (!id) return id.error();
    for (const auto& m : members) {
      const MusicalSymbol* ms = draft.graph().find(m);
      if (!ms) continue;
      bool has = false;
      for (const auto& [k, v] : ms->attributes) has = has || (k == kEventChordAttr && static_cast<int>(v) == *group);
      if (!has) {
        if (st = update(m, {{std::string(kEventChordAttr), *group}}, {std::string(kChordSeparateAttr)}); !st) {
          return st.error();
        }
      }
    }
    if (label.empty()) label = "Add " + pitchName(newStep, newOctave, newAlter) + " to chord";
  } else if (op == "make_chord") {
    // Step 17: merge notes of one staff and measure with one duration into a chord.
    auto ids = targets(false);
    if (!ids) return ids.error();
    std::vector<SymbolId> all;
    std::set<SymbolId> seen;
    const InterpretedNote* first = nullptr;
    std::optional<int> voice;
    for (const auto& id : *ids) {
      const InterpretedNote* n = noteOf(id);
      if (!n) return bad(id.str() + " is a rest: only notes form chords");
      if (!first) first = n;
      if (n->staff_index != first->staff_index || n->measure_id != first->measure_id) {
        return bad("chord notes must be in one staff and one measure");
      }
      if (!n->duration || !n->duration->effective || !first->duration || !first->duration->effective ||
          *n->duration->effective != *first->duration->effective) {
        return bad("the notes have different or unknown durations: give them one duration first");
      }
      const RhythmicEvent* ev = rests.eventOfSymbol(id);
      if (const MusicalSymbol* ms = draft.graph().find(id); ms && !voice) voice = manualVoice(*ms);
      for (const auto& m : ev ? ev->noteheads : std::vector<SymbolId>{id}) {
        if (seen.insert(m).second) all.push_back(m);
      }
    }
    if (all.size() < 2) return bad("a chord needs at least two notes");
    const int group = newChordGroup(draft.graph());
    for (const auto& id : all) {
      Attrs a{{std::string(kEventChordAttr), group}};
      if (voice) a.emplace_back(std::string(kVoiceAttr), *voice);
      if (st = update(id, a, {std::string(kChordSeparateAttr)}); !st) return st.error();
    }
    if (label.empty()) label = "Create chord of " + std::to_string(all.size()) + " notes";
  } else if (op == "separate_from_chord") {
    // Step 17: take notes out of their chord (optionally into a voice).
    auto ids = targets(false);
    if (!ids) return ids.error();
    std::optional<int> voice;
    if (req.has("voice") && !req["voice"].isNull()) {
      voice = req["voice"].asInt(0);
      if (*voice < 1 || *voice > kMaxVoiceNumber) return bad("voice must be 1.." + std::to_string(kMaxVoiceNumber));
    }
    for (const auto& id : *ids) {
      const RhythmicEvent* ev = rests.eventOfSymbol(id);
      if (!noteOf(id) || !ev || !ev->isChord()) return bad(id.str() + " is not in a chord");
      Attrs a{{std::string(kChordSeparateAttr), 1}};
      if (voice) a.emplace_back(std::string(kVoiceAttr), *voice);
      if (st = update(id, a, {std::string(kEventChordAttr)}); !st) return st.error();
      // The rest of a manual group of two would be a "chord" of one: fine.
    }
    if (label.empty()) label = "Separate " + std::to_string(ids->size()) + (ids->size() == 1 ? " note" : " notes") + " from chord";
  } else if (op == "reset_edits") {
    // Removes the inserted events and every pitch, duration and accidental
    // edit of the page's notes and rests (other corrections stay).
    if (!req["confirm"].asBool(false)) return bad("reset_edits discards musical edits: pass \"confirm\": true");
    std::vector<std::string> keys = durationOverrideKeys();
    for (auto k : {kPitchStepAttr, kPitchOctaveAttr, kPitchAlterAttr, kPitchOverrideAttr, kPitchVerifiedAttr,
                   kWrittenAccidentalAttr, kVoiceAttr, kEventChordAttr, kChordSeparateAttr}) {
      keys.emplace_back(k);
    }
    std::vector<SymbolId> insertedEvents, edited;
    for (const auto& s : draft.graph().symbols()) {
      if (s.type == SymbolType::kMusicalEvent) {
        // Inserted staff lines (16.9) are structure: they are deleted on
        // their own (their notes and rests are reset here).
        if (!isInsertedSystemSymbol(s)) insertedEvents.push_back(s.id);
      } else if (s.type == SymbolType::kNotehead || s.type == SymbolType::kRest) {
        for (const auto& k : keys) {
          if (std::any_of(s.attributes.begin(), s.attributes.end(), [&](const auto& a) { return a.first == k; })) {
            edited.push_back(s.id);
            break;
          }
        }
      }
    }
    for (const auto& id : insertedEvents) {
      if (st = draft.remove(id); !st) return st.error();
      deleted.push_back(id.str());
    }
    for (const auto& id : edited) {
      if (st = update(id, {}, keys); !st) return st.error();
    }
    if (label.empty()) label = "Reset musical edits";
  } else {
    return bad("unknown op '" + op + "'");
  }

  JsonWriter w(0);
  auto list = [&](const char* key, const std::vector<std::string>& v) {
    w.key(key).beginArray();
    for (const auto& s : v) w.value(s);
    w.endArray();
  };
  const bool dry = req["validate_only"].asBool(false);
  if (!dry) {
    if (draft.empty()) return bad("nothing to change");
    draft.setLabel(label);
    auto c = editor.commit(std::move(draft));
    if (!c) return c.error();
    for (const auto& i : c->warnings) warnings.push_back(i.message);
    NAVASYNC_LOG(kInfo, "music-edit", "page " << page + 1 << ": " << label);
  }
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
