// recognized_clefs.json: the clefs of the corrected graph and the step 9
// detection candidates with their features and rejection reasons.

#include <cstdio>

#include "navasync/io/json_writer.hpp"
#include "navasync/recognition/symbol_recognition.hpp"

namespace navasync {

namespace {

void rect(JsonWriter& w, const char* key, const cv::Rect& r) {
  w.key(key).beginObject().field("x", r.x).field("y", r.y).field("width", r.width).field("height", r.height).endObject();
}

std::string staffName(int staff) {
  char buf[24];
  std::snprintf(buf, sizeof buf, "staff_%03d", staff + 1);
  return buf;
}

}  // namespace

std::string recognizedClefsToJson(const SymbolRecognitionResult& r, int indent) {
  JsonWriter w(indent);
  w.beginObject();
  w.field("format", "navasync.clefs/1");
  w.field("page_index", static_cast<std::uint64_t>(r.page_index));
  w.field("coordinate_space", "deskewed");
  const auto clefs = r.graph.ofType(SymbolType::kClef);
  w.field("clef_count", static_cast<std::uint64_t>(clefs.size()));
  w.key("clefs").beginArray();
  for (const auto* c : clefs) {
    w.beginObject();
    w.field("id", c->id.str()).field("type", c->subtype);
    if (c->staff_index >= 0) w.field("staff_index", c->staff_index).field("staff_id", staffName(c->staff_index));
    else w.key("staff_index").null();
    rect(w, "bbox", c->bounds);
    rect(w, "original_bbox", c->original_bounds);
    w.field("confidence", c->confidence, 3).field("status", std::string(toString(c->status)));
    w.field("origin", c->origin == SymbolOrigin::kManual ? "manual" : "automatic");
    w.key("alternatives").beginArray();
    for (const auto& a : c->alternatives) w.beginObject().field("type", a.label).field("score", a.confidence, 3).endObject();
    w.endArray();
    w.endObject();
  }
  w.endArray();
  // Detection candidates (step 9 run; not updated by corrections).
  const auto& cands = r.clefs.candidates;
  w.field("candidate_count", static_cast<std::uint64_t>(cands.size()));
  w.key("candidates").beginArray();
  for (const auto& c : cands) {
    w.beginObject();
    rect(w, "bbox", c.bounds);
    w.field("staff_index", c.staff_index);
    w.field("height_interlines", c.height, 2).field("width_interlines", c.width, 2);
    w.field("left_bar", c.bar, 2).field("symmetry", c.symmetry, 2).field("dots", c.dots).field("holes", c.holes);
    w.key("scores").beginObject().field("g", c.score_g, 3).field("f", c.score_f, 3).field("c", c.score_c, 3).endObject();
    w.field("measured_step", c.measured_step, 2).field("accepted", c.accepted).field("rejection", c.rejection);
    w.endObject();
  }
  w.endArray();
  w.key("warnings").beginArray();
  for (const auto& s : r.clefs.warnings) w.value(s);
  w.endArray();
  w.endObject();
  return w.str();
}

}  // namespace navasync
