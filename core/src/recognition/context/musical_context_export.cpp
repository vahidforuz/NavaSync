#include "navasync/recognition/context/musical_context.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>

#include "navasync/io/json_writer.hpp"

namespace navasync {
namespace {

std::string pageId(std::size_t i) { char s[32]; std::snprintf(s, sizeof(s), "page_%03zu", i + 1); return s; }
std::string staffId(int i) { char s[32]; std::snprintf(s, sizeof(s), "staff_%03d", i + 1); return s; }
std::string systemId(int i) { char s[32]; std::snprintf(s, sizeof(s), "system_%03d", i + 1); return s; }

void strings(JsonWriter& w, std::string_view key, const std::vector<std::string>& values) {
  w.key(key).beginArray();
  for (const auto& value : values) w.value(value);
  w.endArray();
}

void optString(JsonWriter& w, std::string_view key, const std::string& value) {
  w.key(key);
  if (value.empty()) w.null();
  else w.value(value);
}

void optInt(JsonWriter& w, std::string_view key, std::optional<int> value) {
  w.key(key);
  if (value) w.value(*value);
  else w.null();
}

void optMeter(JsonWriter& w, std::optional<Meter> meter, std::optional<TimeSignatureDisplay> display) {
  w.key("time_signature");
  if (!meter && !display) { w.null(); return; }
  w.beginObject();
  optInt(w, "numerator", meter ? std::optional<int>(meter->numerator) : std::nullopt);
  optInt(w, "denominator", meter ? std::optional<int>(meter->denominator) : std::nullopt);
  w.key("display_type");
  if (display) w.value(toString(*display));
  else w.null();
  w.endObject();
}

void rect(JsonWriter& w, std::string_view name, const BoundingBox& box) {
  w.key(name).beginObject().field("x", box.x).field("y", box.y)
      .field("width", box.width).field("height", box.height).endObject();
}

BoundingBox originalBox(const MusicalContextPage& page, const BoundingBox& box) {
  if (!page.transform) return box;
  const auto& t = *page.transform;
  const std::array<cv::Point2d, 4> points{{{static_cast<double>(box.x), static_cast<double>(box.y)},
      {static_cast<double>(box.x + box.width), static_cast<double>(box.y)},
      {static_cast<double>(box.x), static_cast<double>(box.y + box.height)},
      {static_cast<double>(box.x + box.width), static_cast<double>(box.y + box.height)}}};
  double l = 1e30, r = -1e30, top = 1e30, bottom = -1e30;
  for (const auto& p : points) {
    const auto q = t.toSource(p);
    l = std::min(l, q.x); r = std::max(r, q.x);
    top = std::min(top, q.y); bottom = std::max(bottom, q.y);
  }
  return {static_cast<int>(std::floor(l)), static_cast<int>(std::floor(top)),
          static_cast<int>(std::ceil(r - l)), static_cast<int>(std::ceil(bottom - top))};
}

BoundingBox keyBox(const MusicalContextPage& page, const KeySignature& k) {
  if (k.region) return *k.region;
  BoundingBox box(static_cast<int>(k.x_left), 0, std::max(1, static_cast<int>(std::ceil(k.x_right - k.x_left))), 1);
  if (page.staves && k.staff_index >= 0 && static_cast<std::size_t>(k.staff_index) < page.staves->staves.size()) {
    const auto& staff = page.staves->staves[static_cast<std::size_t>(k.staff_index)];
    box.y = staff.bounds.y;
    box.height = staff.bounds.height;
  }
  if (page.recognition) {
    bool found = false;
    for (const auto& id : k.members) {
      if (const auto* s = page.recognition->graph.find(id)) {
        box = found ? box | s->bounds : s->bounds;
        found = true;
      }
    }
    for (const auto& id : k.cancellations) {
      if (const auto* s = page.recognition->graph.find(id)) {
        box = found ? box | s->bounds : s->bounds;
        found = true;
      }
    }
  }
  return box;
}

void keyValue(JsonWriter& w, std::optional<int> fifths) {
  w.key("key_signature");
  if (!fifths) { w.null(); return; }
  w.beginObject().field("fifths", *fifths);
  w.key("mode").null();
  w.key("alterations").beginObject();
  static constexpr std::array<const char*, 7> sharps{"F", "C", "G", "D", "A", "E", "B"};
  static constexpr std::array<const char*, 7> flats{"B", "E", "A", "D", "G", "C", "F"};
  const auto& order = *fifths >= 0 ? sharps : flats;
  for (int i = 0; i < std::abs(*fifths) && i < 7; ++i) w.field(order[static_cast<std::size_t>(i)], *fifths > 0 ? 1 : -1);
  w.endObject().endObject();
}

void correction(JsonWriter& w, const std::string& id, const std::vector<std::string>& replaces,
                std::optional<double> effective_x) {
  optString(w, "correction_id", id);
  strings(w, "replaces", replaces);
  w.key("effective_x");
  if (effective_x) w.value(*effective_x, 1);
  else w.null();
}

void deletedList(JsonWriter& w, const MusicalContextPage& page, const std::vector<DeletedSignature>& deleted) {
  w.key("deleted").beginArray();
  for (const auto& d : deleted) {
    w.beginObject().field("correction_id", d.correction_id).field("staff_id", staffId(d.staff_index));
    rect(w, "bounds", d.bounds);
    rect(w, "original_bounds", originalBox(page, d.bounds));
    strings(w, "replaces", d.replaces);
    w.endObject();
  }
  w.endArray();
}

const Measure* measureAt(const MusicalContextPage& page, int staff, double x) {
  if (!page.measures) return nullptr;
  for (const auto& m : page.measures->measures) {
    if (std::find(m.staves.begin(), m.staves.end(), staff) != m.staves.end() &&
        x >= m.left.left - 1 && x <= m.right.right + 1) return &m;
  }
  return nullptr;
}

}  // namespace

std::string recognizedKeySignaturesToJson(const MusicalContextPage& page, int indent) {
  JsonWriter w(indent);
  w.beginObject().field("format", "navasync.key_signatures/1");
  const std::size_t p = page.measures ? page.measures->page_index : 0;
  w.field("page_id", pageId(p)).key("signatures").beginArray();
  if (page.recognition) for (const auto& k : page.recognition->key_signatures.signatures) {
    w.beginObject().field("id", k.id).field("page_id", pageId(p));
    w.field("staff_id", staffId(k.staff_index)).field("system_id", systemId(k.system_index));
    const Measure* m = measureAt(page, k.staff_index, k.x_left);
    optString(w, "measure_id", m ? m->id : std::string());
    w.field("x_left", k.x_left, 1).field("x_right", k.x_right, 1);
    const auto bounds = keyBox(page, k);
    rect(w, "bounds", bounds);
    rect(w, "original_bounds", originalBox(page, bounds));
    optInt(w, "fifths", k.fifths);
    keyValue(w, k.fifths);
    w.field("status", toString(k.status)).field("role", toString(k.role));
    w.field("implicit", k.implicit).field("confirmed_zero", !k.implicit && k.status == KeySignatureStatus::kRecognized && k.fifths == 0);
    w.field("cancelled", k.cancelled).field("clef", k.clef).field("anchor", k.anchor);
    w.field("score", k.score, 3).field("user_confirmed", k.user_confirmed);
    w.field("provenance", k.provenance != "automatic" ? k.provenance : k.user_confirmed ? "verified" : "automatic");
    w.field("verified", k.user_confirmed);
    correction(w, k.correction_id, k.replaces, k.effective_x);
    w.key("members").beginArray();
    for (const auto& id : k.members) w.value(id.str());
    w.endArray().key("cancellations").beginArray();
    for (const auto& id : k.cancellations) w.value(id.str());
    w.endArray().key("alternatives").beginArray();
    for (const auto& [f, score] : k.alternatives) w.beginObject().field("fifths", f).field("score", score, 3).endObject();
    w.endArray();
    strings(w, "warnings", k.warnings);
    w.endObject();
  }
  w.endArray();
  if (page.recognition) deletedList(w, page, page.recognition->key_signatures.deleted);
  w.endObject();
  return w.str();
}

std::string recognizedTimeSignaturesToJson(const MusicalContextPage& page, int indent) {
  JsonWriter w(indent);
  w.beginObject().field("format", "navasync.time_signatures/1");
  const std::size_t p = page.measures ? page.measures->page_index : 0;
  w.field("page_id", pageId(p)).key("signatures").beginArray();
  if (page.recognition) {
    TimeSignatureResult times = page.recognition->time_signatures;
    if (page.measures) associateTimeSignatures(times, *page.measures);
    for (const auto& t : times.signatures) {
      w.beginObject().field("id", t.id).field("page_id", pageId(p));
      w.field("staff_id", staffId(t.staff_index)).field("system_id", systemId(t.system_index));
      optString(w, "measure_id", t.measure_id);
      w.field("measure_index", t.measure_index).field("x", t.bounds.x).field("width", t.bounds.width);
      rect(w, "bounds", t.bounds);
      rect(w, "original_bounds", originalBox(page, t.bounds));
      w.field("status", toString(t.status)).field("role", toString(t.role));
      optMeter(w, t.meter, t.display);
      w.field("score", t.score, 3);
      w.field("provenance", t.provenance).field("verified", t.user_confirmed);
      correction(w, t.correction_id, t.replaces, t.effective_x);
      w.key("entered_value");
      if (t.unsupported) w.beginObject().field("numerator", t.unsupported->numerator).field("denominator", t.unsupported->denominator).endObject();
      else w.null();
      w.key("digits").beginArray();
      for (const auto& d : t.digits) {
        w.beginObject().field("upper", d.upper).field("x", d.bounds.x).field("score", d.score, 3);
        optInt(w, "value", d.value);
        w.key("alternatives").beginArray();
        for (const auto& [n, score] : d.alternatives) w.beginObject().field("digit", n).field("score", score, 3).endObject();
        w.endArray().endObject();
      }
      w.endArray().key("alternatives").beginArray();
      for (const auto& [meter, score] : t.alternatives)
        w.beginObject().field("numerator", meter.numerator).field("denominator", meter.denominator).field("score", score, 3).endObject();
      w.endArray().key("conflicts").beginArray();
      for (const auto& id : t.conflicts) w.value(id.str());
      w.endArray();
      strings(w, "warnings", t.warnings);
      w.endObject();
    }
  }
  w.endArray();
  if (page.recognition) deletedList(w, page, page.recognition->time_signatures.deleted);
  w.endObject();
  return w.str();
}

std::string musicalContextToJson(const MusicalContextResolutionResult& result, int indent) {
  JsonWriter w(indent);
  w.beginObject().field("format", "navasync.musical_context/1");
  w.key("contexts").beginArray();
  for (const auto& c : result.contexts) {
    w.beginObject().field("id", c.id).field("page_id", pageId(c.page_index));
    w.field("system_id", systemId(c.system_index)).field("staff_id", staffId(c.staff_index));
    w.field("measure_id", c.measure_id).field("logical_measure_index", c.logical_measure_index);
    w.field("x", c.x, 1).field("context_status", toString(c.status));
    w.key("clef");
    if (c.clef) w.value(*c.clef);
    else w.null();
    keyValue(w, c.fifths);
    optMeter(w, c.meter, c.display);
    optString(w, "clef_source", c.clef_source);
    optString(w, "key_source", c.key_source);
    optString(w, "time_source", c.time_source);
    optString(w, "clef_provenance", c.clef_provenance);
    optString(w, "key_provenance", c.key_provenance);
    optString(w, "time_provenance", c.time_provenance);
    w.key("field_status").beginObject();
    w.field("clef", toString(c.clef_status)).field("key", toString(c.key_status)).field("time", toString(c.time_status));
    w.endObject();
    strings(w, "conflicts", c.conflicts);
    strings(w, "warnings", c.warnings);
    w.endObject();
  }
  w.endArray().key("changes").beginArray();
  for (const auto& ch : result.changes) {
    w.beginObject().field("context_id", ch.context_id).field("kind", ch.kind);
    w.field("occurrence_id", ch.occurrence_id).field("role", ch.role);
    w.field("graphical_x", ch.graphical_x, 1).field("effective_x", ch.effective_x, 1);
    w.field("applied", ch.applied);
    strings(w, "warnings", ch.warnings);
    w.endObject();
  }
  w.endArray();
  strings(w, "warnings", result.warnings);
  w.endObject();
  return w.str();
}

std::string signatureRecognitionReportToJson(const MusicalContextPage& page,
                                             const MusicalContextResolutionResult& result, int indent) {
  JsonWriter w(indent);
  w.beginObject().field("format", "navasync.signature_report/1");
  const std::size_t p = page.measures ? page.measures->page_index : 0;
  w.field("page_id", pageId(p));
  w.field("key_occurrences", static_cast<std::uint64_t>(page.recognition ? page.recognition->key_signatures.signatures.size() : 0));
  w.field("time_occurrences", static_cast<std::uint64_t>(page.recognition ? page.recognition->time_signatures.signatures.size() : 0));
  std::map<std::string, int> counts;
  for (const auto& c : result.contexts) if (c.page_index == p) ++counts[std::string(toString(c.status))];
  w.key("context_status_counts").beginObject();
  for (const auto& [name, count] : counts) w.field(name, count);
  w.endObject();
  if (page.recognition) {
    int manual = 0, verified = 0;
    for (const auto& k : page.recognition->key_signatures.signatures) {
      manual += k.provenance == "manual";
      verified += k.provenance == "verified";
    }
    for (const auto& t : page.recognition->time_signatures.signatures) {
      manual += t.provenance == "manual";
      verified += t.provenance == "verified";
    }
    w.key("corrections").beginObject().field("manual", manual).field("verified", verified);
    w.field("deleted", static_cast<std::uint64_t>(page.recognition->key_signatures.deleted.size() +
                                                  page.recognition->time_signatures.deleted.size()));
    w.endObject();
    strings(w, "key_warnings", page.recognition->key_signatures.warnings);
    strings(w, "time_warnings", page.recognition->time_signatures.warnings);
    w.key("rejected_time_candidates").beginArray();
    for (const auto& c : page.recognition->time_signatures.rejected)
      w.beginObject().field("staff_id", staffId(c.staff_index)).field("x", c.bounds.x).field("reason", c.rejection).endObject();
    w.endArray();
  }
  strings(w, "resolution_warnings", result.warnings);
  w.endObject();
  return w.str();
}

}  // namespace navasync
