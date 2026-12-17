// Step 16.7: the musical clipboard (copy, cut, paste, duplicate) of the
// digital score editor, reached through Session::musicEdit ("op": copy |
// cut | paste | duplicate | validate_clipboard).
//
// The clipboard holds structured musical data (navasync.music_clipboard/1):
// pitch, written accidental, duration, chord grouping and the relative
// measure / staff placement of each event — never ids, image boxes,
// recognition confidences or source noteheads. Pasting creates new inserted
// events (kMusicalEvent, new "E" ids) in one correction transaction.

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "navasync/common/logging.hpp"
#include "navasync/correction/manual_symbols.hpp"
#include "navasync/correction/music_edit.hpp"
#include "navasync/correction/symbol_editor.hpp"
#include "navasync/io/json_reader.hpp"
#include "navasync/io/json_writer.hpp"
#include "navasync/navasync_c.h"
#include "navasync/recognition/duration/duration.hpp"
#include "session.hpp"

namespace navasync::capi {

namespace {

constexpr std::string_view kClipboardFormat = "navasync.music_clipboard/1";

Error bad(const std::string& message) { return makeError(ErrorCode::kInvalidArgument, "music clipboard: " + message); }

using Attrs = std::vector<std::pair<std::string, double>>;

/// One copied event.
struct ClipEvent {
  bool note = true;
  int step = 0, octave = 0, alter = 0;
  std::optional<int> written;  // written accidental
  NoteType type = NoteType::kQuarter;
  int dots = 0;
  std::optional<TupletRatio> tuplet;
  bool full_measure = false;
  int measure = 0;          // logical measure index (document order)
  int staff = 0;            // staff position inside its system (0 = top)
  int page = 0;             // source page (orders passages from several pages)
  double x = 0;             // order inside the measure
  std::optional<int> chord;  // chord group inside the clipboard
  // Step 17: voice (0: one voice, automatic) and onset in its measure.
  int voice = 0;
  std::optional<Rational> onset;
};

std::optional<Rational> parseRationalText(const std::string& t) {
  const auto slash = t.find('/');
  try {
    if (slash == std::string::npos) return Rational::make(std::stoll(t), 1);
    return Rational::make(std::stoll(t.substr(0, slash)), std::stoll(t.substr(slash + 1)));
  } catch (...) {
    return std::nullopt;
  }
}

/// Effective length of a clipboard event (quarters).
std::optional<Rational> clipLength(const ClipEvent& e) {
  auto d = dottedDuration(baseDuration(e.type), e.dots);
  if (d && e.tuplet) d = tupletDuration(*d, *e.tuplet);
  return d;
}

std::optional<SymbolId> clipEventId(const std::string& text) {
  auto id = SymbolId::parse(text);
  if (!id || (id->type != SymbolType::kNotehead && id->type != SymbolType::kRest &&
              id->type != SymbolType::kMusicalEvent)) {
    return std::nullopt;
  }
  return id;
}

std::string clipboardJson(const std::vector<ClipEvent>& events, int page) {
  std::set<int> measures, staves;
  int notes = 0, rests = 0;
  for (const auto& e : events) {
    (e.note ? notes : rests)++;
    measures.insert(e.measure);
    staves.insert(e.staff);
  }
  JsonWriter w(0);
  w.beginObject();
  w.field("format", std::string(kClipboardFormat));
  w.field("source_page", static_cast<std::int64_t>(page));
  w.key("counts").beginObject();
  w.field("notes", static_cast<std::int64_t>(notes)).field("rests", static_cast<std::int64_t>(rests));
  w.field("measures", static_cast<std::uint64_t>(measures.size()));
  w.field("staves", static_cast<std::uint64_t>(staves.size()));
  w.endObject();
  w.key("events").beginArray();
  for (const auto& e : events) {
    w.beginObject();
    w.field("kind", e.note ? "note" : "rest");
    if (e.note) {
      w.field("step", std::string(1, stepLetter(e.step)));
      w.field("octave", static_cast<std::int64_t>(e.octave)).field("alter", static_cast<std::int64_t>(e.alter));
      w.key("written_accidental");
      if (e.written) w.value(static_cast<std::int64_t>(*e.written));
      else w.null();
    }
    w.field("type", std::string(toString(e.type))).field("dots", static_cast<std::int64_t>(e.dots));
    w.key("tuplet");
    if (e.tuplet) {
      w.beginObject().field("actual", static_cast<std::int64_t>(e.tuplet->actual));
      w.field("normal", static_cast<std::int64_t>(e.tuplet->normal)).endObject();
    } else {
      w.null();
    }
    w.field("full_measure", e.full_measure);
    w.field("measure_index", static_cast<std::int64_t>(e.measure));
    w.field("staff_in_system", static_cast<std::int64_t>(e.staff));
    w.field("page", static_cast<std::int64_t>(e.page)).field("x", e.x, 2);
    w.key("chord");
    if (e.chord) w.value(static_cast<std::int64_t>(*e.chord));
    else w.null();
    w.key("voice");
    if (e.voice > 0) w.value(static_cast<std::int64_t>(e.voice));
    else w.null();
    w.key("onset");
    if (e.onset) w.value(e.onset->str());
    else w.null();
    w.endObject();
  }
  w.endArray();
  w.endObject();
  return w.str();
}

/// Validates and reads a clipboard document (any page; several merged
/// copies are accepted as long as each event is complete).
Result<std::vector<ClipEvent>> parseClipboard(const JsonValue& j) {
  if (!j.isObject() || j["format"].asString() != kClipboardFormat) {
    return bad("not a navasync.music_clipboard/1 document");
  }
  std::vector<ClipEvent> out;
  int i = 0;
  for (const auto& v : j["events"].items()) {
    const std::string where = "event " + std::to_string(++i);
    ClipEvent e;
    const std::string kind = v["kind"].asString();
    if (kind != "note" && kind != "rest") return bad(where + ": kind must be note or rest");
    e.note = kind == "note";
    if (e.note) {
      const std::string s = v["step"].asString();
      const auto st = s.size() == 1 ? parseStepLetter(s[0]) : std::nullopt;
      if (!st || !v["octave"].isNumber() || !v["alter"].isNumber()) return bad(where + ": pitch incomplete");
      e.step = *st;
      e.octave = v["octave"].asInt(0);
      e.alter = v["alter"].asInt(0);
      if (!pitchSupported(e.step, e.octave, e.alter)) return bad(where + ": pitch out of range");
      if (v["written_accidental"].isNumber()) e.written = v["written_accidental"].asInt(0);
    }
    const auto t = parseNoteType(v["type"].asString());
    if (!t) return bad(where + ": unknown duration type '" + v["type"].asString() + "'");
    e.type = *t;
    e.dots = v["dots"].asInt(0);
    if (e.dots < 0 || e.dots > 3) return bad(where + ": dots must be 0..3");
    if (v["tuplet"].isObject()) {
      TupletRatio r{v["tuplet"]["actual"].asInt(0), v["tuplet"]["normal"].asInt(0)};
      if (!r.valid()) return bad(where + ": invalid tuplet");
      e.tuplet = r;
    }
    e.full_measure = !e.note && v["full_measure"].asBool(false);
    e.measure = v["measure_index"].asInt(0);
    e.staff = v["staff_in_system"].asInt(0);
    if (e.staff < 0) return bad(where + ": staff_in_system must be >= 0");
    e.page = v["page"].asInt(0);
    e.x = v["x"].asNumber(0);
    if (v["chord"].isNumber()) e.chord = v["chord"].asInt(0);
    if (v["voice"].isNumber()) {
      e.voice = v["voice"].asInt(0);
      if (e.voice < 1 || e.voice > kMaxVoiceNumber) return bad(where + ": voice must be 1.." + std::to_string(kMaxVoiceNumber));
    }
    if (v["onset"].isString()) {
      e.onset = parseRationalText(v["onset"].asString());
      if (!e.onset || e.onset->num < 0) return bad(where + ": invalid onset");
    }
    out.push_back(e);
  }
  if (out.empty()) return bad("the clipboard is empty");
  std::stable_sort(out.begin(), out.end(), [](const ClipEvent& a, const ClipEvent& b) {
    if (a.measure != b.measure) return a.measure < b.measure;
    if (a.page != b.page) return a.page < b.page;
    return a.x < b.x;
  });
  return out;
}

}  // namespace

Result<std::string> Session::musicClipboard(int page, const JsonValue& req) {
  const std::string op = req["op"].asString();
  if (op == "validate_clipboard") {
    auto clip = parseClipboard(req["clipboard"]);
    if (!clip) return clip.error();
    return clipboardJson(*clip, req["clipboard"]["source_page"].asInt(page));
  }
  std::lock_guard lock(mutex_);
  if (!document_) return stateError("no document is open");
  if (auto st = checkPage(page); !st) return st.error();
  PageData& d = pages_[static_cast<std::size_t>(page)];
  if (d.stages[NS_STAGE_DURATION].state != NS_STATE_COMPLETED) {
    return stateError("the musical clipboard needs the 'duration' stage on this page");
  }
  auto both = durationsLocked(page);
  if (!both) return both.error();
  const PitchInterpretation& notes = both->first;
  const DurationInterpretation& rests = both->second;
  auto context = contextLocked(page);
  if (!context) return context.error();
  const MusicalContextResolutionResult& ctx = *context;
  const MeasureStructure measures = measuresLocked(page);
  // Owned copy: pointers into the graph are kept below (no reliance on
  // reference lifetime extension of effectiveRecognition()'s temporary).
  const SymbolRecognitionResult recognition = effectiveRecognition(d);
  const SymbolGraph& graph = recognition.graph;
  // Detected staves and those of inserted staff lines (step 16.9).
  const StaffDetectionResult pageStaves = effectiveStaves(d);
  const InsertedLayout inserted = insertedLayout(d);

  auto staffOf = [&](int index) -> const Staff* {
    for (const auto& s : pageStaves.staves) {
      if (s.index == index) return &s;
    }
    return nullptr;
  };
  // Staves of a system, top to bottom.
  auto systemStaves = [&](int system) {
    std::vector<int> out;
    for (const auto& s : pageStaves.staves) {
      if (s.system_index == system) out.push_back(s.index);
    }
    std::sort(out.begin(), out.end());
    return out;
  };
  auto staffInSystem = [&](int index) {
    const Staff* s = staffOf(index);
    if (!s) return 0;
    const auto list = systemStaves(s->system_index);
    return static_cast<int>(std::find(list.begin(), list.end(), index) - list.begin());
  };
  auto measureById = [&](const std::string& id) -> const Measure* {
    for (const auto& m : measures.measures) {
      if (m.id == id) return &m;
    }
    return nullptr;
  };

  // --- copy ---------------------------------------------------------------------
  // Chord groups: noteheads on one firm stem (2+ heads), or inserted chords.
  std::map<SymbolId, int> headsOfStem;
  for (const auto& n : notes.notes) {
    if (n.duration && n.duration->stem) ++headsOfStem[*n.duration->stem];
  }
  auto copyEvents = [&](const JsonValue& list) -> Result<std::vector<ClipEvent>> {
    std::vector<ClipEvent> out;
    std::map<SymbolId, int> chordIds;
    std::map<std::string, int> eventChords;
    std::set<SymbolId> seen;
    for (const auto& v : list.items()) {
      const auto id = clipEventId(v.asString());
      if (!id) return bad("'" + v.asString() + "' is not a note or rest id");
      if (!seen.insert(*id).second) continue;
      ClipEvent e;
      e.page = page;
      if (const InterpretedNote* n = notes.find(*id)) {
        if (!n->step || !n->octave || !n->alter) return bad("the pitch of " + id->str() + " is unknown: set it first");
        if (!n->duration || !n->duration->type) return bad("the duration of " + id->str() + " is unknown: set it first");
        e.note = true;
        e.step = *n->step;
        e.octave = *n->octave;
        e.alter = *n->alter;
        e.written = n->written_accidental;
        e.type = *n->duration->type;
        e.dots = n->duration->dots;
        e.tuplet = n->duration->tuplet;
        e.measure = n->logical_measure_index;
        e.staff = staffInSystem(n->staff_index);
        e.x = n->center.x;
        // Step 17: the reconstructed chord (stem, manual group or aligned
        // stemless heads), voice and onset.
        if (const RhythmicEvent* ev = rests.eventOfSymbol(*id)) {
          if (ev->isChord()) {
            auto [it, fresh] = eventChords.try_emplace(ev->id, static_cast<int>(eventChords.size()) + 1);
            (void)fresh;
            e.chord = it->second;
          }
          if (ev->voice_source != "single") e.voice = ev->voice;
          e.onset = ev->onset;
        } else {
          std::optional<SymbolId> key;
          if (n->duration->stem && headsOfStem[*n->duration->stem] >= 2) key = n->duration->stem;
          else key = eventChordKey(graph, n->notehead);
          if (key) {
            auto [it, fresh] = chordIds.try_emplace(*key, static_cast<int>(chordIds.size()) + 1000);
            (void)fresh;
            e.chord = it->second;
          }
        }
      } else if (const InterpretedRest* r = rests.findRest(*id)) {
        if (r->duration.multi_measure_count) return bad(id->str() + " is a multi-measure rest: it cannot be copied");
        if (!r->duration.type && !r->duration.full_measure) {
          return bad("the duration of " + id->str() + " is unknown: set it first");
        }
        e.note = false;
        e.type = r->duration.type.value_or(NoteType::kWhole);
        e.dots = r->duration.dots;
        e.tuplet = r->duration.tuplet;
        e.full_measure = r->duration.full_measure;
        e.measure = r->logical_measure_index;
        e.staff = staffInSystem(r->staff_index);
        e.x = r->center.x;
        if (const RhythmicEvent* ev = rests.eventOfSymbol(*id)) {
          if (ev->voice_source != "single") e.voice = ev->voice;
          e.onset = ev->onset;
        }
      } else {
        return bad("unknown or deleted event " + id->str());
      }
      out.push_back(e);
    }
    if (out.empty()) return bad("nothing selected to copy");
    std::stable_sort(out.begin(), out.end(), [](const ClipEvent& a, const ClipEvent& b) {
      return a.measure != b.measure ? a.measure < b.measure : a.x < b.x;
    });
    return out;
  };
  const JsonValue& selection = req.has("events") ? req["events"] : req["event"];
  if (op == "copy") {
    auto clip = copyEvents(selection);
    if (!clip) return clip.error();
    return clipboardJson(*clip, page);
  }

  // --- editing operations -----------------------------------------------------------
  auto ed = editorLocked(page);
  if (!ed) return ed.error();
  CorrectionEditor& editor = **ed;
  CorrectionDraft draft = editor.begin("Clipboard");
  std::vector<std::string> created, deleted, warnings;
  std::set<std::pair<std::string, int>> affected;  // (measure, staff)

  // Existing event x in a staff-measure (minus the excluded ones).
  auto eventXs = [&](const std::string& measure, int staff, const std::set<SymbolId>& excluded) {
    std::vector<double> xs;
    for (const auto& n : notes.notes) {
      if (n.staff_index == staff && n.measure_id == measure && !excluded.contains(n.notehead)) xs.push_back(n.center.x);
    }
    for (const auto& r : rests.rests) {
      if (r.staff_index == staff && r.measure_id == measure && !excluded.contains(r.rest)) xs.push_back(r.center.x);
    }
    std::sort(xs.begin(), xs.end());
    return xs;
  };
  struct Anchor {
    std::string kind = "end";  // after | before | start | end | at (replace)
    double x = 0;
  };
  auto eventPlace = [&](const SymbolId& id, int& staff, std::string& measure, double& x) -> bool {
    if (const InterpretedNote* n = notes.find(id)) {
      staff = n->staff_index;
      measure = n->measure_id;
      x = n->center.x;
      return true;
    }
    if (const InterpretedRest* r = rests.findRest(id)) {
      staff = r->staff_index;
      measure = r->measure_id;
      x = r->center.x;
      return true;
    }
    return false;
  };

  // Pastes `clip` with its first measure / top staff at (destStaff,
  // destMeasure), the first measure's events placed by `anchor`; events
  // listed in `excluded` are being replaced (ignored for ordering).
  auto paste = [&](const std::vector<ClipEvent>& clip, int destStaff, const Measure& destMeasure, const Anchor& anchor,
                   const std::set<SymbolId>& excluded, std::optional<int> semitones) -> Status {
    const Staff* ds = staffOf(destStaff);
    if (!ds) return bad("unknown destination staff " + std::to_string(destStaff));
    if (std::find(destMeasure.staves.begin(), destMeasure.staves.end(), destStaff) == destMeasure.staves.end()) {
      return bad("measure " + destMeasure.id + " is not on staff " + std::to_string(destStaff + 1));
    }
    int m0 = clip.front().measure, r0 = clip.front().staff;
    for (const auto& e : clip) {
      m0 = std::min(m0, e.measure);
      r0 = std::min(r0, e.staff);
    }
    const int kd = staffInSystem(destStaff);
    // Destination of every event (staff, measure); refuse what does not fit.
    struct Target {
      int staff;
      const Measure* m;
    };
    std::vector<Target> targets;
    for (const auto& e : clip) {
      const int logical = destMeasure.logical_index + (e.measure - m0);
      const Measure* m = nullptr;
      for (const auto& mm : measures.measures) {
        if (mm.logical_index == logical) m = &mm;
      }
      if (!m) {
        return bad("the passage spans " + std::to_string(e.measure - m0 + 1) + " measures but measure " +
                   std::to_string(logical) + " does not exist on this page; choose an earlier destination or "
                   "copy fewer measures");
      }
      const auto staves = systemStaves(m->system_index);
      const int k = kd + (e.staff - r0);
      if (k >= static_cast<int>(staves.size())) {
        return bad("the passage spans " + std::to_string(e.staff - r0 + 1) + " staves but the destination system has " +
                   std::to_string(staves.size() - static_cast<std::size_t>(kd)) +
                   " staff(s) from the chosen staff; choose a higher staff");
      }
      const int staff = staves[static_cast<std::size_t>(k)];
      if (std::find(m->staves.begin(), m->staves.end(), staff) == m->staves.end()) {
        return bad("measure " + m->id + " is not on staff " + std::to_string(staff + 1));
      }
      targets.push_back({staff, m});
    }
    // Insertion gaps per target staff-measure.
    const auto destXs = eventXs(destMeasure.id, destStaff, excluded);
    const double left = destMeasure.left.right, right = destMeasure.right.left;
    double lo = left, hi = right;
    if (anchor.kind == "after") {
      lo = anchor.x;
      hi = right;
      for (double v : destXs) {
        if (v > anchor.x) {
          hi = v;
          break;
        }
      }
    } else if (anchor.kind == "before" || anchor.kind == "at") {
      hi = anchor.kind == "before" ? anchor.x : right;
      lo = left;
      for (double v : destXs) {
        if (v < anchor.x) lo = v;
        else if (anchor.kind == "at" && v > anchor.x) {
          hi = v;
          break;
        }
      }
    } else if (anchor.kind == "start") {
      lo = left;
      hi = destXs.empty() ? right : destXs.front();
    } else {
      lo = destXs.empty() ? left : destXs.back();
      hi = right;
    }
    const double refX = lo;
    // Slots: events (chords collapsed) per staff-measure, in clipboard order.
    std::map<std::pair<std::string, int>, std::vector<std::vector<std::size_t>>> groups;
    std::map<std::pair<std::string, int>, std::map<int, std::size_t>> chordSlot;
    std::vector<std::pair<std::string, int>> order;
    for (std::size_t i = 0; i < clip.size(); ++i) {
      const auto key = std::make_pair(targets[i].m->id, targets[i].staff);
      if (!groups.contains(key)) order.push_back(key);
      auto& slots = groups[key];
      if (clip[i].chord) {
        auto& cs = chordSlot[key];
        if (auto it = cs.find(*clip[i].chord); it != cs.end()) {
          slots[it->second].push_back(i);
          continue;
        }
        cs[*clip[i].chord] = slots.size();
      }
      slots.push_back({i});
    }
    int nextChord = 1;
    for (const auto& s : draft.graph().symbols()) {
      // Inserted (16.7) and manual (17, on any notehead) chord groups.
      for (const auto& [k, v] : s.attributes) {
        if (k == kEventChordAttr) nextChord = std::max(nextChord, static_cast<int>(std::lround(v)) + 1);
      }
    }
    std::map<int, int> chordMap;  // clipboard chord → new chord value
    for (const auto& key : order) {
      const auto& slots = groups[key];
      const Measure* m = measureById(key.first);
      const int staff = key.second;
      const bool firstMeasure = clip[slots.front().front()].measure == m0;
      double glo = m->left.right, ghi = m->right.left;
      const auto xs = eventXs(m->id, staff, excluded);
      if (firstMeasure && staff == destStaff && m->id == destMeasure.id) {
        glo = lo;
        ghi = hi;
      } else if (firstMeasure) {
        for (double v : xs) {
          if (v <= refX) glo = v;
        }
        for (double v : xs) {
          if (v > glo) {
            ghi = v;
            break;
          }
        }
      } else if (!xs.empty()) {
        ghi = xs.front();  // later measures: at their start
      }
      const Staff* st = staffOf(staff);
      // Step 17: several voices are placed by onset, so simultaneous events
      // of different voices share their position (and their onset).
      bool byOnset = true, voices = false;
      Rational span = Rational::integer(0);
      for (const auto& sl : slots) {
        const ClipEvent& e = clip[sl.front()];
        voices = voices || e.voice > 0;
        const auto len = clipLength(e);
        if (!e.onset || !len) {
          byOnset = false;
          continue;
        }
        if (const auto end = e.onset->plus(*len); end && span < *end) span = *end;
      }
      byOnset = byOnset && voices && span.num > 0;
      for (std::size_t si = 0; si < slots.size(); ++si) {
        double x = glo + (ghi - glo) * static_cast<double>(si + 1) / static_cast<double>(slots.size() + 1);
        if (byOnset) {
          x = glo + (ghi - glo) * (0.05 + 0.9 * clip[slots[si].front()].onset->value() / span.value());
        }
        for (std::size_t idx : slots[si]) {
          const ClipEvent& e = clip[idx];
          const MusicalContext* c = ctx.contextAt(static_cast<std::size_t>(page), staff, m->id, x);
          Attrs attrs;
          int position = 4;
          if (e.note) {
            int step = e.step, octave = e.octave, alter = e.alter;
            if (semitones && *semitones != 0) {
              const auto sp = shiftChromatic(step, octave, alter, *semitones, c ? c->fifths : std::nullopt);
              if (!sp) return bad("a transposed note leaves the MIDI range");
              step = sp->step;
              octave = sp->octave;
              alter = sp->alter;
            }
            if (!pitchSupported(step, octave, alter)) return bad("pitch " + pitchName(step, octave, alter) + " out of range");
            attrs = pitchOverrideAttributes(step, octave, alter, false);
            if (e.written && (!semitones || *semitones == 0)) attrs.emplace_back(std::string(kWrittenAccidentalAttr), *e.written);
            if (c && c->clef) position = positionOfPitch(*c->clef, step, octave).value_or(4);
            if (e.chord) {
              auto [it, fresh] = chordMap.try_emplace(*e.chord, nextChord);
              if (fresh) ++nextChord;
              attrs.emplace_back(std::string(kEventChordAttr), it->second);
            }
          } else if (e.full_measure && (!c || !c->meter)) {
            return bad("a full-measure rest needs a known time signature in measure " + m->id);
          }
          const auto da = durationOverrideAttributes(e.type, e.dots, e.tuplet, e.full_measure, false);
          attrs.insert(attrs.end(), da.begin(), da.end());
          if (e.voice > 0) attrs.emplace_back(std::string(kVoiceAttr), e.voice);
          MusicalSymbol s;
          s.type = SymbolType::kMusicalEvent;
          s.subtype = e.note ? "note" : "rest";
          s.page_index = static_cast<std::size_t>(page);
          s.staff_index = staff;
          const double y = st ? st->yForStep(position, x) : 0.0;
          const BoundingBox box{static_cast<int>(std::lround(x)), static_cast<int>(std::lround(y)), 0, 0};
          placeSymbol(s, box, CoordinateSpace::kProcessed, d.deskew.transform);
          s.bounds = box;
          s.center = Point{x, y};
          for (const auto& [k, v] : attrs) setSymbolAttribute(s, k, v);
          setSymbolAttribute(s, std::string(kEventMeasureAttr), m->logical_index);
          (void)bindToInsertedStaff(s, inserted, staff, x);  // stored by place on an inserted line
          s.user_edited = true;
          auto id = draft.add(std::move(s), true);
          if (!id) return id.error();
          created.push_back(id->str());
        }
      }
      affected.insert(key);
    }
    return okStatus();
  };

  // Destination of paste / duplicate from the request.
  auto destination = [&](const JsonValue& dst, const Measure*& m, int& staff, Anchor& a) -> Status {
    staff = dst["staff"].asInt(-1);
    m = measureById(dst["measure_id"].asString());
    if (!m) return bad("choose a destination measure");
    for (const char* k : {"after", "before"}) {
      if (!dst.has(k)) continue;
      const auto id = clipEventId(dst[k].asString());
      int s = -1;
      std::string mid;
      double x = 0;
      if (!id || !eventPlace(*id, s, mid, x)) return bad("unknown anchor event '" + dst[k].asString() + "'");
      if (s != staff || mid != m->id) return bad("the anchor event is not in the destination staff and measure");
      a.kind = k;
      a.x = x;
      return okStatus();
    }
    const std::string where = dst["position"].asString("end");
    if (where != "start" && where != "end") return bad("position must be start or end");
    a.kind = where;
    return okStatus();
  };

  std::string label;
  std::string clipboardOut;
  if (op == "cut") {
    auto clip = copyEvents(selection);
    if (!clip) return clip.error();
    clipboardOut = clipboardJson(*clip, page);  // created before anything is deleted
    for (const auto& v : selection.items()) {
      const auto id = clipEventId(v.asString());
      if (!id || !draft.graph().find(*id)) continue;
      if (auto st = draft.remove(*id); !st) return st.error();
      deleted.push_back(id->str());
    }
    label = "Cut " + std::to_string(deleted.size()) + " event(s)";
  } else if (op == "paste" || op == "duplicate") {
    std::vector<ClipEvent> clip;
    if (op == "paste") {
      auto c = parseClipboard(req["clipboard"]);
      if (!c) return c.error();
      clip = std::move(c).value();
    } else {
      auto c = copyEvents(selection);
      if (!c) return c.error();
      clip = std::move(c).value();
    }
    std::optional<int> semitones;
    if (req.has("at_pitch")) {
      // Paste at Pitch: the first copied note sounds at this pitch; the
      // passage is transposed by the same interval.
      const auto first = std::find_if(clip.begin(), clip.end(), [](const ClipEvent& e) { return e.note; });
      const std::string s = req["at_pitch"]["step"].asString();
      const auto st = s.size() == 1 ? parseStepLetter(s[0]) : std::nullopt;
      if (first == clip.end()) return bad("Paste at Pitch needs a copied note");
      if (!st || !req["at_pitch"]["octave"].isNumber()) return bad("at_pitch needs step and octave");
      const auto to = midiNote(*st, req["at_pitch"]["octave"].asInt(0), req["at_pitch"]["alter"].asInt(0));
      const auto from = midiNote(first->step, first->octave, first->alter);
      if (!to || !from) return bad("at_pitch out of range");
      semitones = *to - *from;
    }
    const std::string mode = req["mode"].asString("insert");
    if (mode != "insert" && mode != "replace") return bad("mode must be insert or replace");
    std::set<SymbolId> excluded;
    const Measure* m = nullptr;
    int staff = -1;
    Anchor a;
    if (mode == "replace") {
      // Replace exactly the listed destination events (nothing else).
      struct R {
        SymbolId id;
        int staff;
        std::string measure;
        double x;
        int logical;
      };
      std::vector<R> list;
      for (const auto& v : req["replace"].items()) {
        const auto id = clipEventId(v.asString());
        R r{};
        if (!id || !eventPlace(*id, r.staff, r.measure, r.x)) return bad("unknown event to replace '" + v.asString() + "'");
        r.id = *id;
        const Measure* rm = measureById(r.measure);
        r.logical = rm ? rm->logical_index : 0;
        list.push_back(r);
      }
      if (list.empty()) return bad("Paste Replace needs the destination events to replace");
      std::sort(list.begin(), list.end(),
                [](const R& p, const R& q) { return p.logical != q.logical ? p.logical < q.logical : p.x < q.x; });
      staff = list.front().staff;
      m = measureById(list.front().measure);
      if (!m) return bad("the first replaced event has no measure");
      a.kind = "at";
      a.x = list.front().x;
      for (const auto& r : list) {
        excluded.insert(r.id);
        if (auto st = draft.remove(r.id); !st) return st.error();
        deleted.push_back(r.id.str());
        affected.insert({r.measure, r.staff});
      }
    } else if (op == "duplicate" && !req.has("destination")) {
      // After the passage: the copy starts after the last selected event of
      // the top selected staff of the passage's last measure.
      int lastLogical = clip.back().measure;
      int r0 = clip.front().staff;
      for (const auto& e : clip) r0 = std::min(r0, e.staff);
      const Measure* lm = nullptr;
      for (const auto& mm : measures.measures) {
        if (mm.logical_index == lastLogical) lm = &mm;
      }
      if (!lm) return bad("the selected passage has no measure on this page");
      const auto staves = systemStaves(lm->system_index);
      if (r0 >= static_cast<int>(staves.size())) return bad("the selected staff is not in the system");
      m = lm;
      staff = staves[static_cast<std::size_t>(r0)];
      a.kind = "end";
      double lastX = -1;
      for (const auto& v : selection.items()) {
        const auto id = clipEventId(v.asString());
        int s = -1;
        std::string mid;
        double x = 0;
        if (id && eventPlace(*id, s, mid, x) && s == staff && mid == m->id && x > lastX) lastX = x;
      }
      if (lastX >= 0) {
        a.kind = "after";
        a.x = lastX;
      }
    } else {
      const JsonValue& dst = req.has("destination") ? req["destination"] : req;
      if (auto st = destination(dst, m, staff, a); !st) return st.error();
    }
    if (auto st = paste(clip, staff, *m, a, excluded, semitones); !st) return st.error();
    const std::string what = std::to_string(created.size()) + " event(s)";
    label = op == "duplicate" ? "Duplicate " + what
                              : (mode == "replace" ? "Paste (replace " + std::to_string(deleted.size()) + ") " + what
                                                   : (semitones ? "Paste at pitch " : "Paste ") + what);
  } else {
    return bad("unknown op '" + op + "'");
  }
  if (!req["label"].asString().empty()) label = req["label"].asString();

  const bool dry = req["validate_only"].asBool(false);
  if (!dry) {
    if (draft.empty()) return bad("nothing to change");
    draft.setLabel(label);
    auto c = editor.commit(std::move(draft));
    if (!c) return c.error();
    for (const auto& i : c->warnings) warnings.push_back(i.message);
    NAVASYNC_LOG(kInfo, "music-clipboard", "page " << (page + 1) << ": " << label);
  }

  // Diagnostics of the affected staff-measures (after the change). Nothing
  // is fixed automatically.
  JsonWriter diag(0);
  diag.beginArray();
  if (!dry) {
    if (auto after = durationsLocked(page)) {
      for (const auto& mr : after->second.measures) {
        if (!affected.contains({mr.measure_id, mr.staff_index})) continue;
        std::string note;
        if (mr.status == "incomplete") note = "incomplete measure";
        else if (mr.status == "overfilled") note = "potentially overfilled (possibly a polyphonic conflict)";
        else if (mr.status == "unknown_meter") note = "unknown time signature";
        else if (mr.status == "unresolved_events") note = "unresolved events";
        else if (mr.status == "not_sequential") note = "simultaneous events: potential polyphonic conflict";
        diag.beginObject().field("measure_id", mr.measure_id).field("staff_index", mr.staff_index);
        diag.field("measure_index", mr.logical_index).field("status", mr.status).field("message", note);
        diag.endObject();
      }
    }
  }
  diag.endArray();

  JsonWriter w(0);
  auto list = [&](const char* key, const std::vector<std::string>& v) {
    w.key(key).beginArray();
    for (const auto& s : v) w.value(s);
    w.endArray();
  };
  w.beginObject();
  w.field("format", "navasync.music_edit/1").field("op", op).field("label", label).field("validated_only", dry);
  list("created", created);
  list("changed", {});
  list("deleted", deleted);
  list("warnings", warnings);
  w.key("diagnostics").raw(diag.str());
  if (!clipboardOut.empty()) w.key("clipboard").raw(clipboardOut);
  w.endObject();
  return w.str();
}

}  // namespace navasync::capi
