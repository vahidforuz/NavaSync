#include <algorithm>
#include <map>

#include "navasync/io/json_writer.hpp"
#include "navasync/recognition/symbol_recognition.hpp"

namespace navasync {

namespace {

void writeRect(JsonWriter& w, std::string_view key, const cv::Rect& r) {
  w.key(key).beginObject().field("x", r.x).field("y", r.y).field("width", r.width).field("height", r.height).endObject();
}

void writePoint(JsonWriter& w, std::string_view key, const cv::Point2d& p) {
  w.key(key).beginArray().value(p.x, 2).value(p.y, 2).endArray();
}

void writeWarnings(JsonWriter& w, const std::vector<std::string>& warnings) {
  w.key("warnings").beginArray();
  for (const auto& s : warnings) w.value(s);
  w.endArray();
}

void writeHeader(JsonWriter& w, std::string_view format, const SymbolRecognitionResult& r) {
  w.field("format", format);
  w.field("page_index", static_cast<std::uint64_t>(r.page_index));
  w.field("coordinate_space", "deskewed");
  w.field("original_coordinate_space", "imported_page");
}

void writeSymbol(JsonWriter& w, const MusicalSymbol& s) {
  w.beginObject();
  w.field("id", s.id.str());
  w.field("type", std::string(toString(s.type)));
  w.field("subtype", s.subtype);
  w.field("status", std::string(toString(s.status)));
  w.field("page_index", static_cast<std::uint64_t>(s.page_index));
  if (s.staff_index >= 0) w.field("staff_index", s.staff_index);
  else w.key("staff_index").null();
  // Manual symbols have no recognition confidence.
  if (s.origin == SymbolOrigin::kManual) w.key("confidence").null();
  else w.field("confidence", s.confidence, 3);
  writeRect(w, "bounds", s.bounds);
  writePoint(w, "center", s.center);
  writeRect(w, "original_bounds", s.original_bounds);
  writePoint(w, "original_center", s.original_center);
  w.key("alternatives").beginArray();
  for (const auto& a : s.alternatives) {
    w.beginObject().field("label", a.label).field("confidence", a.confidence, 3).endObject();
  }
  w.endArray();
  w.key("attributes").beginObject();
  for (const auto& [k, v] : s.attributes) w.field(k, v, 4);
  w.endObject();
  w.field("user_edited", s.user_edited);
  w.field("origin", std::string(toString(s.origin)));
  w.field("verified", s.verified);
  w.endObject();
}

}  // namespace

void writeSymbolJson(JsonWriter& w, const MusicalSymbol& s) { writeSymbol(w, s); }

std::string recognizedSymbolsToJson(const SymbolRecognitionResult& r, int indent) {
  JsonWriter w(indent);
  w.beginObject();
  writeHeader(w, "navasync.symbols/1", r);
  w.field("symbol_count", static_cast<std::uint64_t>(r.graph.symbols().size()));
  w.key("symbols").beginArray();
  for (const auto& s : r.graph.symbols()) writeSymbol(w, s);
  w.endArray();
  w.endObject();
  return w.str();
}

std::string symbolRelationshipsToJson(const SymbolRecognitionResult& r, int indent) {
  JsonWriter w(indent);
  w.beginObject();
  writeHeader(w, "navasync.relationships/1", r);
  w.field("relationship_count", static_cast<std::uint64_t>(r.graph.relationships().size()));
  w.key("relationships").beginArray();
  for (const auto& rel : r.graph.relationships()) {
    w.beginObject();
    w.field("from", rel.from.str()).field("to", rel.to.str());
    w.field("kind", std::string(toString(rel.kind)));
    w.field("confidence", rel.confidence, 3);
    w.field("ambiguous", rel.ambiguous);
    w.field("manual", rel.manual);
    w.endObject();
  }
  w.endArray();
  w.endObject();
  return w.str();
}

std::string recognitionReportToJson(const SymbolRecognitionResult& r, int indent) {
  JsonWriter w(indent);
  w.beginObject();
  writeHeader(w, "navasync.recognition_report/1", r);
  w.field("performed", r.performed);
  w.field("elapsed_ms", r.elapsed_ms, 1);
  w.key("stages").beginArray();
  for (const auto& t : r.timings) w.beginObject().field("stage", t.stage).field("elapsed_ms", t.elapsed_ms, 1).endObject();
  w.endArray();

  // Counts and confidence statistics per type.
  struct Stats {
    std::size_t count = 0;
    double sum = 0, min = 1.0;
    std::map<std::string, std::size_t> subtypes, statuses;
  };
  std::map<std::string, Stats> perType;
  for (const auto& s : r.graph.symbols()) {
    Stats& st = perType[std::string(toString(s.type))];
    ++st.count;
    st.sum += s.confidence;
    st.min = std::min(st.min, s.confidence);
    ++st.subtypes[s.subtype];
    ++st.statuses[std::string(toString(s.status))];
  }
  w.key("symbols").beginObject();
  w.field("total", static_cast<std::uint64_t>(r.graph.symbols().size()));
  for (const auto& [type, st] : perType) {
    w.key(type).beginObject();
    w.field("count", static_cast<std::uint64_t>(st.count));
    w.field("mean_confidence", st.count ? st.sum / static_cast<double>(st.count) : 0.0, 3);
    w.field("min_confidence", st.count ? st.min : 0.0, 3);
    w.key("subtypes").beginObject();
    for (const auto& [k, v] : st.subtypes) w.field(k, static_cast<std::uint64_t>(v));
    w.endObject();
    w.key("statuses").beginObject();
    for (const auto& [k, v] : st.statuses) w.field(k, static_cast<std::uint64_t>(v));
    w.endObject();
    w.endObject();
  }
  w.endObject();

  std::map<std::string, std::size_t> relCounts;
  std::size_t ambiguousRel = 0;
  for (const auto& rel : r.graph.relationships()) {
    ++relCounts[std::string(toString(rel.kind))];
    if (rel.ambiguous) ++ambiguousRel;
  }
  w.key("relationships").beginObject();
  w.field("total", static_cast<std::uint64_t>(r.graph.relationships().size()));
  w.field("ambiguous", static_cast<std::uint64_t>(ambiguousRel));
  for (const auto& [k, v] : relCounts) w.field(k, static_cast<std::uint64_t>(v));
  w.endObject();

  // Stage details.
  w.key("noteheads").beginObject();
  {
    const auto& n = r.noteheads;
    std::map<std::string, std::size_t> reasons;
    for (const auto& c : n.candidates) {
      if (!c.accepted) ++reasons[c.rejection];
    }
    w.field("detected", static_cast<std::uint64_t>(n.noteheads.size()));
    w.field("clusters_split", static_cast<std::uint64_t>(n.clusters_split));
    w.field("duplicates_removed", static_cast<std::uint64_t>(n.duplicates_removed));
    w.field("reference_width_interlines", n.reference_width, 3);
    w.field("reference_height_interlines", n.reference_height, 3);
    w.key("rejected_candidates").beginObject();
    for (const auto& [k, v] : reasons) w.field(k, static_cast<std::uint64_t>(v));
    w.endObject();
    w.field("elapsed_ms", n.elapsed_ms, 1);
  }
  w.endObject();

  if (std::find(r.stages_run.begin(), r.stages_run.end(), RecognitionStage::kStems) != r.stages_run.end()) {
    const auto& s = r.stems;
    std::map<std::string, std::size_t> reasons, directions;
    for (const auto& c : s.candidates) {
      if (!c.accepted) ++reasons[c.rejection];
    }
    for (const auto& st : s.stems) ++directions[std::string(toString(st.direction))];
    std::size_t ambiguous = 0;
    for (const auto& a : s.associations) ambiguous += a.ambiguous ? 1 : 0;
    w.key("stems").beginObject();
    w.field("detected", static_cast<std::uint64_t>(s.stems.size()));
    w.key("directions").beginObject();
    for (const auto& [k, v] : directions) w.field(k, static_cast<std::uint64_t>(v));
    w.endObject();
    w.field("associations", static_cast<std::uint64_t>(s.associations.size()));
    w.field("ambiguous_associations", static_cast<std::uint64_t>(ambiguous));
    w.field("stemmed_noteheads", static_cast<std::uint64_t>(s.stemmed_noteheads));
    w.field("stemless_noteheads", static_cast<std::uint64_t>(s.stemless_noteheads));
    w.field("noteheads_retyped", static_cast<std::uint64_t>(r.noteheads_retyped));
    w.field("noteheads_removed_on_strokes", static_cast<std::uint64_t>(r.noteheads_on_strokes));
    w.field("median_width_px", s.median_width, 2);
    w.key("rejected_candidates").beginObject();
    for (const auto& [k, v] : reasons) w.field(k, static_cast<std::uint64_t>(v));
    w.endObject();
    w.field("elapsed_ms", s.elapsed_ms, 1);
    w.endObject();
  }

  if (std::find(r.stages_run.begin(), r.stages_run.end(), RecognitionStage::kBeamsFlags) != r.stages_run.end()) {
    const auto& b = r.beams_flags;
    std::map<std::string, std::size_t> beamReasons, flagReasons, levels, counts;
    for (const auto& c : b.beam_candidates) {
      if (!c.accepted) ++beamReasons[c.rejection];
    }
    for (const auto& c : b.flag_candidates) {
      if (!c.accepted) ++flagReasons[c.rejection];
    }
    std::size_t partial = 0;
    for (const auto& beam : b.beams) {
      ++levels[std::to_string(beam.level)];
      partial += beam.partial ? 1 : 0;
    }
    for (const auto& f : b.flags) ++counts[std::to_string(f.count)];
    w.key("beams_flags").beginObject();
    w.field("beams", static_cast<std::uint64_t>(b.beams.size()));
    w.field("partial_beams", static_cast<std::uint64_t>(partial));
    w.key("beam_levels").beginObject();
    for (const auto& [k, v] : levels) w.field(k, static_cast<std::uint64_t>(v));
    w.endObject();
    w.field("beam_thickness_px", b.beam_thickness, 2);
    w.key("groups").beginArray();
    for (const auto& g : b.groups) {
      w.beginObject();
      w.field("index", g.index);
      w.key("stems").beginArray();
      for (const auto& id : g.stems) w.value(id.str());
      w.endArray();
      w.key("levels").beginArray();
      for (const auto& l : g.levels) {
        w.beginObject().field("level", l.level).key("beams").beginArray();
        for (const auto& id : l.beams) w.value(id.str());
        w.endArray().endObject();
      }
      w.endArray();
      writeRect(w, "bounds", g.bounds);
      w.endObject();
    }
    w.endArray();
    w.field("flags", static_cast<std::uint64_t>(b.flags.size()));
    w.key("flag_counts").beginObject();
    for (const auto& [k, v] : counts) w.field(k, static_cast<std::uint64_t>(v));
    w.endObject();
    w.key("rejected_beam_candidates").beginObject();
    for (const auto& [k, v] : beamReasons) w.field(k, static_cast<std::uint64_t>(v));
    w.endObject();
    w.key("rejected_flag_candidates").beginObject();
    for (const auto& [k, v] : flagReasons) w.field(k, static_cast<std::uint64_t>(v));
    w.endObject();
    w.field("elapsed_ms", b.elapsed_ms, 1);
    w.endObject();
  }

  if (std::find(r.stages_run.begin(), r.stages_run.end(), RecognitionStage::kClefs) != r.stages_run.end()) {
    const auto& c = r.clefs;
    std::map<std::string, std::size_t> reasons, types;
    for (const auto& cand : c.candidates) {
      if (!cand.accepted) ++reasons[cand.rejection];
    }
    for (const auto& clef : c.clefs) ++types[std::string(toString(clef.type))];
    w.key("clefs").beginObject();
    w.field("detected", static_cast<std::uint64_t>(c.clefs.size()));
    w.key("types").beginObject();
    for (const auto& [k, v] : types) w.field(k, static_cast<std::uint64_t>(v));
    w.endObject();
    w.key("per_staff").beginArray();
    for (const auto& clef : c.clefs) {
      w.beginObject();
      w.field("id", clef.id.str()).field("staff_index", clef.staff_index);
      w.field("type", std::string(toString(clef.type))).field("shape", std::string(toString(clef.shape)));
      w.field("reference_step", clef.reference_step).field("reference_line", clef.reference_line);
      w.field("change", clef.change).field("small", clef.small);
      w.endObject();
    }
    w.endArray();
    w.field("noteheads_removed_inside_clefs", static_cast<std::uint64_t>(r.noteheads_removed));
    w.key("rejected_candidates").beginObject();
    for (const auto& [k, v] : reasons) w.field(k, static_cast<std::uint64_t>(v));
    w.endObject();
    w.field("elapsed_ms", c.elapsed_ms, 1);
    w.endObject();
  }

  if (std::find(r.stages_run.begin(), r.stages_run.end(), RecognitionStage::kRests) != r.stages_run.end()) {
    const auto& rs = r.rests;
    std::map<std::string, std::size_t> reasons, types;
    for (const auto& c : rs.candidates) {
      if (!c.accepted) ++reasons[c.rejection];
    }
    for (const auto& rest : rs.rests) ++types[std::string(toString(rest.type))];
    w.key("rests").beginObject();
    w.field("detected", static_cast<std::uint64_t>(rs.rests.size()));
    w.key("types").beginObject();
    for (const auto& [k, v] : types) w.field(k, static_cast<std::uint64_t>(v));
    w.endObject();
    w.key("rejected_candidates").beginObject();
    for (const auto& [k, v] : reasons) w.field(k, static_cast<std::uint64_t>(v));
    w.endObject();
    w.field("elapsed_ms", rs.elapsed_ms, 1);
    w.endObject();
  }

  if (std::find(r.stages_run.begin(), r.stages_run.end(), RecognitionStage::kAccidentals) != r.stages_run.end()) {
    const auto& ac = r.accidentals;
    std::map<std::string, std::size_t> reasons, types, contexts;
    for (const auto& c : ac.candidates) {
      if (!c.accepted) ++reasons[c.rejection];
    }
    for (const auto& a : ac.accidentals) {
      ++types[std::string(toString(a.type))];
      ++contexts[std::string(toString(a.context))];
    }
    w.key("accidentals").beginObject();
    w.field("detected", static_cast<std::uint64_t>(ac.accidentals.size()));
    w.key("types").beginObject();
    for (const auto& [k, v] : types) w.field(k, static_cast<std::uint64_t>(v));
    w.endObject();
    w.key("contexts").beginObject();
    for (const auto& [k, v] : contexts) w.field(k, static_cast<std::uint64_t>(v));
    w.endObject();
    w.field("notehead_associations", static_cast<std::uint64_t>(ac.associations.size()));
    w.field("noteheads_removed_inside_accidentals", static_cast<std::uint64_t>(r.noteheads_in_accidentals));
    w.key("rejected_candidates").beginObject();
    for (const auto& [k, v] : reasons) w.field(k, static_cast<std::uint64_t>(v));
    w.endObject();
    w.field("elapsed_ms", ac.elapsed_ms, 1);
    w.endObject();
  }

  writeWarnings(w, r.warnings);
  w.endObject();
  return w.str();
}

}  // namespace navasync
