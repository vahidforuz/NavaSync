#include <algorithm>
#include <map>

#include "navasync/io/json_writer.hpp"
#include "navasync/recognition/pitch/pitch.hpp"
#include "recognition/duration/duration_json.hpp"

namespace navasync {

namespace {

void header(JsonWriter& w, const char* format, std::size_t page) {
  w.field("format", format);
  w.field("page_index", static_cast<std::uint64_t>(page));
  w.field("coordinate_space", "deskewed");
  w.field("position_convention",
          "bottom staff line 0, top line 8, first ledger line above 10, first ledger line below -2");
  w.field("pitch_convention", "scientific pitch notation (C4 = MIDI 60); written pitch");
}

void optInt(JsonWriter& w, std::string_view key, const std::optional<int>& v) {
  w.key(key);
  if (v) w.value(*v);
  else w.null();
}

void optStr(JsonWriter& w, std::string_view key, const std::optional<std::string>& v) {
  w.key(key);
  if (v) w.value(*v);
  else w.null();
}

void strOrNull(JsonWriter& w, std::string_view key, const std::string& v) {
  w.key(key);
  if (v.empty()) w.null();
  else w.value(v);
}

void rect(JsonWriter& w, std::string_view key, const BoundingBox& r) {
  w.key(key).beginObject();
  w.field("x", r.x).field("y", r.y).field("width", r.width).field("height", r.height);
  w.endObject();
}

void point(JsonWriter& w, std::string_view key, const Point& p) {
  w.key(key).beginArray();
  w.value(p.x, 2).value(p.y, 2);
  w.endArray();
}

void strings(JsonWriter& w, std::string_view key, const std::vector<std::string>& v) {
  w.key(key).beginArray();
  for (const auto& s : v) w.value(s);
  w.endArray();
}

void pitchObject(JsonWriter& w, std::optional<int> step, std::optional<int> octave, std::optional<int> alter) {
  w.key("pitch");
  if (!step || !octave) {
    w.null();
    return;
  }
  w.beginObject();
  w.field("step", std::string(1, stepLetter(*step)));
  w.field("octave", *octave);
  optInt(w, "alter", alter);
  w.endObject();
}

void writeCandidate(JsonWriter& w, const PitchCandidate& c) {
  w.beginObject();
  w.field("reason", c.reason);
  w.field("staff_index", c.staff_index);
  w.field("staff_position", c.position);
  optStr(w, "clef", c.clef);
  pitchObject(w, c.step, c.octave, c.alter);
  w.field("display_name", c.name);
  optInt(w, "midi", c.midi);
  w.field("score", c.score, 3);
  w.endObject();
}

void writeNote(JsonWriter& w, const InterpretedNote& n) {
  w.beginObject();
  w.field("id", n.id);
  w.field("source_notehead_id", n.notehead.str());
  w.field("page_index", static_cast<std::uint64_t>(n.page_index));
  optInt(w, "system_index", n.system_index >= 0 ? std::optional<int>(n.system_index) : std::nullopt);
  optInt(w, "staff_index", n.staff_index >= 0 ? std::optional<int>(n.staff_index) : std::nullopt);
  w.field("staff_assignment", std::string(toString(n.staff_assignment)));
  strOrNull(w, "measure_id", n.measure_id);
  optInt(w, "logical_measure_index",
         n.logical_measure_index > 0 ? std::optional<int>(n.logical_measure_index) : std::nullopt);
  rect(w, "bounds", n.bounds);
  point(w, "center", n.center);
  rect(w, "original_bounds", n.original_bounds);
  point(w, "original_center", n.original_center);
  w.key("staff_position");
  if (n.staff_index < 0) {
    w.null();
  } else {
    w.beginObject();
    w.field("continuous", n.continuous_position, 3);
    w.field("quantized", n.position);
    w.field("residual", n.residual, 3);
    w.field("uncertainty", n.position_uncertainty, 3);
    w.field("evidence", std::string(toString(n.position_evidence)));
    w.key("ledger_lines").beginArray();
    for (const auto& l : n.ledger_lines) w.value(l.str());
    w.endArray();
    w.key("inferred_ledger_positions").beginArray();
    for (int p : n.inferred_ledger_positions) w.value(p);
    w.endArray();
    w.endObject();
  }
  strOrNull(w, "context_id", n.context_id);
  optStr(w, "clef", n.clef);
  strOrNull(w, "clef_source", n.clef_source);
  w.key("key_signature").beginObject();
  optInt(w, "fifths", n.fifths);
  strOrNull(w, "source", n.key_source);
  w.endObject();
  pitchObject(w, n.step, n.octave, n.alter);
  w.field("display_name", n.name);
  optInt(w, "midi", n.midi);
  w.field("midi_status", n.midi ? "valid" : (n.midi_out_of_range ? "out_of_range" : "unavailable"));
  w.key("duration");  // step 16 (null until durations are interpreted)
  if (n.duration) detail::writeDuration(w, *n.duration);
  else w.null();
  w.field("pitch_source", std::string(toString(n.source)));
  w.key("accidental");
  if (n.accidental) {
    w.beginObject();
    w.field("id", n.accidental->str());
    w.field("courtesy", n.courtesy_accidental);
    w.endObject();
  } else {
    w.null();
  }
  w.key("accidental_carried_from");
  if (n.carried_from) w.value("note_" + n.carried_from->str());
  else w.null();
  w.field("status", std::string(toString(n.status)));
  w.field("manual_override", n.manual_override);
  w.field("inserted", n.inserted);
  w.key("written_accidental");
  if (n.written_accidental) w.value(static_cast<std::int64_t>(*n.written_accidental));
  else w.null();
  w.field("manually_verified", n.verified);
  optStr(w, "automatic_display_name", n.automatic_name);
  w.field("confidence", n.confidence, 3);
  w.field("alternative_count", static_cast<std::uint64_t>(n.alternatives.size()));
  strings(w, "warnings", n.warnings);
  w.endObject();
}

}  // namespace

std::string interpretedNotesToJson(const PitchInterpretation& p, int indent) {
  JsonWriter w(indent);
  w.beginObject();
  header(w, "navasync.interpreted_notes/1", p.page_index);
  w.field("note_count", static_cast<std::uint64_t>(p.notes.size()));
  w.key("notes").beginArray();
  for (const auto& n : p.notes) writeNote(w, n);
  w.endArray();
  strings(w, "warnings", p.warnings);
  w.endObject();
  return w.str();
}

std::string pitchCandidatesToJson(const PitchInterpretation& p, int indent) {
  JsonWriter w(indent);
  w.beginObject();
  header(w, "navasync.pitch_candidates/1", p.page_index);
  w.key("notes").beginArray();
  for (const auto& n : p.notes) {
    if (n.status == PitchStatus::kResolved && n.alternatives.empty()) continue;
    w.beginObject();
    w.field("id", n.id);
    w.field("source_notehead_id", n.notehead.str());
    w.field("status", std::string(toString(n.status)));
    w.field("display_name", n.name);
    w.key("alternatives").beginArray();
    for (const auto& c : n.alternatives) writeCandidate(w, c);
    w.endArray();
    strings(w, "warnings", n.warnings);
    w.endObject();
  }
  w.endArray();
  w.endObject();
  return w.str();
}

std::string pitchReportToJson(const PitchInterpretation& p, int indent) {
  std::map<std::string, int> byStatus, bySource, byEvidence;
  for (const auto& n : p.notes) {
    ++byStatus[std::string(toString(n.status))];
    ++bySource[std::string(toString(n.source))];
    ++byEvidence[std::string(toString(n.position_evidence))];
  }
  JsonWriter w(indent);
  w.beginObject();
  header(w, "navasync.pitch_report/1", p.page_index);
  w.field("note_count", static_cast<std::uint64_t>(p.notes.size()));
  for (const auto& [key, m] : {std::pair{"by_status", &byStatus}, std::pair{"by_source", &bySource},
                               std::pair{"by_position_evidence", &byEvidence}}) {
    w.key(key).beginObject();
    for (const auto& [k, v] : *m) w.field(k, v);
    w.endObject();
  }
  int outOfRange = 0;
  for (const auto& n : p.notes) outOfRange += n.midi_out_of_range ? 1 : 0;
  w.field("midi_out_of_range", outOfRange);
  w.key("unresolved").beginArray();
  for (const auto& n : p.notes) {
    if (n.status == PitchStatus::kResolved) continue;
    w.beginObject();
    w.field("id", n.id).field("source_notehead_id", n.notehead.str());
    w.field("status", std::string(toString(n.status)));
    w.field("display_name", n.name);
    strings(w, "reasons", n.warnings);
    w.endObject();
  }
  w.endArray();
  w.key("manual").beginArray();
  for (const auto& n : p.notes) {
    if (!n.manual_override && !n.verified) continue;
    w.beginObject();
    w.field("id", n.id).field("source_notehead_id", n.notehead.str());
    w.field("display_name", n.name);
    w.field("manual_override", n.manual_override).field("manually_verified", n.verified);
    optStr(w, "automatic_display_name", n.automatic_name);
    w.endObject();
  }
  w.endArray();
  strings(w, "warnings", p.warnings);
  w.endObject();
  return w.str();
}

std::string interpretationReportToJson(const PitchInterpretation& p, const MusicalContextResolutionResult* context,
                                       int indent) {
  JsonWriter w(indent);
  w.beginObject();
  header(w, "navasync.interpretation_report/1", p.page_index);
  const bool timed = std::any_of(p.notes.begin(), p.notes.end(), [](const auto& n) { return n.duration.has_value(); });
  w.field("duration", timed ? "interpreted (step 16)" : "not interpreted");
  w.field("voices", "not reconstructed");
  // Contexts in effect for the notes of the page.
  std::map<std::string, const MusicalContext*> used;
  if (context) {
    for (const auto& c : context->contexts) used[c.id] = &c;
  }
  w.key("contexts").beginArray();
  std::map<std::string, bool> seen;
  for (const auto& n : p.notes) {
    if (n.context_id.empty() || seen[n.context_id]) continue;
    seen[n.context_id] = true;
    w.beginObject();
    w.field("id", n.context_id);
    w.field("staff_index", n.staff_index);
    optStr(w, "clef", n.clef);
    optInt(w, "fifths", n.fifths);
    if (auto it = used.find(n.context_id); it != used.end()) {
      w.field("measure_id", it->second->measure_id);
      w.field("status", std::string(toString(it->second->status)));
    }
    w.endObject();
  }
  w.endArray();
  // Notes per staff and measure, in reading order.
  w.key("measures").beginArray();
  std::map<std::pair<int, std::string>, std::vector<const InterpretedNote*>> groups;
  std::vector<std::pair<int, std::string>> order;
  for (const auto& n : p.notes) {
    const auto key = std::make_pair(n.staff_index, n.measure_id);
    if (!groups.contains(key)) order.push_back(key);
    groups[key].push_back(&n);
  }
  for (const auto& key : order) {
    const auto& notes = groups[key];
    w.beginObject();
    optInt(w, "staff_index", key.first >= 0 ? std::optional<int>(key.first) : std::nullopt);
    strOrNull(w, "measure_id", key.second);
    w.key("notes").beginArray();
    for (const auto* n : notes) {
      w.beginObject();
      w.field("id", n->id);
      w.field("display_name", n->name);
      optInt(w, "midi", n->midi);
      w.field("pitch_source", std::string(toString(n->source)));
      w.field("status", std::string(toString(n->status)));
      if (n->duration) {
        w.field("duration_label", n->duration->label());
        w.field("duration_status", std::string(toString(n->duration->status)));
      }
      w.endObject();
    }
    w.endArray();
    w.endObject();
  }
  w.endArray();
  w.key("counts").beginObject();
  w.field("resolved", p.count(PitchStatus::kResolved));
  w.field("ambiguous", p.count(PitchStatus::kAmbiguous));
  w.field("unresolved", p.count(PitchStatus::kUnresolved));
  w.endObject();
  strings(w, "warnings", p.warnings);
  w.endObject();
  return w.str();
}

}  // namespace navasync
