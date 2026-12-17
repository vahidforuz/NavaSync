#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include <opencv2/imgproc.hpp>

#include "navasync/io/json_writer.hpp"
#include "navasync/recognition/duration/duration.hpp"
#include "recognition/detail/overlay_utils.hpp"
#include "recognition/duration/duration_json.hpp"

namespace navasync {

namespace detail {

void writeRational(JsonWriter& w, std::string_view key, const std::optional<Rational>& r) {
  w.key(key);
  if (!r) {
    w.null();
    return;
  }
  w.beginObject();
  w.field("numerator", r->num).field("denominator", r->den);
  w.endObject();
}

namespace {
void ids(JsonWriter& w, std::string_view key, const std::vector<SymbolId>& v) {
  w.key(key).beginArray();
  for (const auto& id : v) w.value(id.str());
  w.endArray();
}
}  // namespace

void writeDuration(JsonWriter& w, const NoteDuration& d) {
  w.beginObject();
  w.key("type");
  if (d.type) w.value(std::string(toString(*d.type)));
  else w.null();
  w.field("label", d.full_measure ? std::string("Full measure") : d.label());
  writeRational(w, "base", d.base);
  w.field("dots", d.dots);
  writeRational(w, "written", d.written);
  writeRational(w, "effective", d.effective);
  w.field("unit", "quarter_note");
  w.key("tuplet");
  if (d.tuplet) {
    w.beginObject();
    w.field("actual_notes", d.tuplet->actual).field("normal_notes", d.tuplet->normal);
    w.endObject();
  } else {
    w.null();
  }
  w.field("full_measure", d.full_measure);
  w.key("multi_measure_count");
  if (d.multi_measure_count) w.value(*d.multi_measure_count);
  else w.null();
  w.key("tie").null();  // no tie relationships are recognised
  w.field("status", std::string(toString(d.status)));
  w.field("source", std::string(toString(d.source)));
  w.field("manual_override", d.manual_override);
  w.field("manually_verified", d.verified);
  w.key("automatic_label");
  if (d.automatic_label) w.value(*d.automatic_label);
  else w.null();
  w.key("source_stem_id");
  if (d.stem) w.value(d.stem->str());
  else w.null();
  ids(w, "source_beam_ids", d.beams);
  ids(w, "source_flag_ids", d.flags);
  ids(w, "augmentation_dot_ids", d.dot_symbols);
  w.field("beam_levels", d.beam_levels).field("flag_levels", d.flag_levels);
  w.key("candidates").beginArray();
  for (const auto& c : d.candidates) {
    w.beginObject();
    w.key("type");
    if (c.type) w.value(std::string(toString(*c.type)));
    else w.null();
    w.field("dots", c.dots);
    w.field("label", durationLabel(c.type, c.dots));
    writeRational(w, "written", c.written);
    w.field("reason", c.reason);
    w.endObject();
  }
  w.endArray();
  w.key("warnings").beginArray();
  for (const auto& s : d.warnings) w.value(s);
  w.endArray();
  w.endObject();
}

}  // namespace detail

namespace {

void header(JsonWriter& w, const char* format, std::size_t page) {
  w.field("format", format);
  w.field("page_index", static_cast<std::uint64_t>(page));
  w.field("coordinate_space", "deskewed");
  w.field("duration_unit", "quarter_note (written duration; no tempo)");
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

void strOrNull(JsonWriter& w, std::string_view key, const std::string& v) {
  w.key(key);
  if (v.empty()) w.null();
  else w.value(v);
}

void optInt(JsonWriter& w, std::string_view key, int v) {
  w.key(key);
  if (v >= 0) w.value(v);
  else w.null();
}

void meter(JsonWriter& w, const std::optional<Meter>& m) {
  w.key("time_signature");
  if (!m) {
    w.null();
    return;
  }
  w.beginObject();
  w.field("numerator", m->numerator).field("denominator", m->denominator);
  detail::writeRational(w, "capacity", measureCapacity(m->numerator, m->denominator));
  w.endObject();
}

void writeRest(JsonWriter& w, const InterpretedRest& r) {
  w.beginObject();
  w.field("id", r.id);
  w.field("source_rest_id", r.rest.str());
  w.field("page_index", static_cast<std::uint64_t>(r.page_index));
  optInt(w, "system_index", r.system_index);
  optInt(w, "staff_index", r.staff_index);
  strOrNull(w, "measure_id", r.measure_id);
  w.key("logical_measure_index");
  if (r.logical_measure_index > 0) w.value(r.logical_measure_index);
  else w.null();
  rect(w, "bounds", r.bounds);
  point(w, "center", r.center);
  rect(w, "original_bounds", r.original_bounds);
  point(w, "original_center", r.original_center);
  w.field("rest_class", r.rest_class);
  strOrNull(w, "context_id", r.context_id);
  meter(w, r.meter);
  w.key("duration");
  detail::writeDuration(w, r.duration);
  w.field("confidence", r.confidence, 3);
  w.endObject();
}

bool uncertain(const NoteDuration& d) { return d.status != DurationStatus::kResolved || !d.candidates.empty(); }

}  // namespace

std::string interpretedRestsToJson(const DurationInterpretation& d, int indent) {
  JsonWriter w(indent);
  w.beginObject();
  header(w, "navasync.interpreted_rests/1", d.page_index);
  w.field("rest_count", static_cast<std::uint64_t>(d.rests.size()));
  w.key("rests").beginArray();
  for (const auto& r : d.rests) writeRest(w, r);
  w.endArray();
  w.key("warnings").beginArray();
  for (const auto& s : d.warnings) w.value(s);
  w.endArray();
  w.endObject();
  return w.str();
}

std::string durationCandidatesToJson(const PitchInterpretation& notes, const DurationInterpretation& d, int indent) {
  JsonWriter w(indent);
  w.beginObject();
  header(w, "navasync.duration_candidates/1", d.page_index);
  w.key("events").beginArray();
  auto one = [&](const std::string& id, const std::string& source, const char* kind, const NoteDuration& du) {
    w.beginObject();
    w.field("id", id).field("source_symbol_id", source).field("kind", kind);
    w.field("status", std::string(toString(du.status)));
    w.field("label", du.label());
    w.key("duration");
    detail::writeDuration(w, du);
    w.endObject();
  };
  for (const auto& n : notes.notes) {
    if (n.duration && uncertain(*n.duration)) one(n.id, n.notehead.str(), "note", *n.duration);
  }
  for (const auto& r : d.rests) {
    if (uncertain(r.duration)) one(r.id, r.rest.str(), "rest", r.duration);
  }
  w.endArray();
  w.endObject();
  return w.str();
}

std::string durationReportToJson(const PitchInterpretation& notes, const DurationInterpretation& d, int indent) {
  std::map<std::string, int> byStatus, byType, bySource, byDots, restsByType;
  int noteCount = 0;
  for (const auto& n : notes.notes) {
    if (!n.duration) continue;
    ++noteCount;
    ++byStatus[std::string(toString(n.duration->status))];
    ++byType[n.duration->type ? std::string(toString(*n.duration->type)) : "unknown"];
    ++bySource[std::string(toString(n.duration->source))];
    ++byDots[std::to_string(n.duration->dots)];
  }
  int fullMeasure = 0;
  for (const auto& r : d.rests) {
    ++byStatus[std::string(toString(r.duration.status))];
    ++restsByType[r.duration.full_measure ? "full_measure"
                                          : (r.duration.type ? std::string(toString(*r.duration.type)) : "unknown")];
    ++bySource[std::string(toString(r.duration.source))];
    fullMeasure += r.duration.full_measure ? 1 : 0;
  }
  std::map<std::string, int> measures;
  for (const auto& m : d.measures) ++measures[m.status];
  JsonWriter w(indent);
  w.beginObject();
  header(w, "navasync.duration_report/1", d.page_index);
  w.field("note_count", noteCount);
  w.field("rest_count", static_cast<std::uint64_t>(d.rests.size()));
  w.field("full_measure_rests", fullMeasure);
  for (const auto& [key, m] : {std::pair{"by_status", &byStatus}, std::pair{"notes_by_type", &byType},
                               std::pair{"rests_by_type", &restsByType}, std::pair{"by_source", &bySource},
                               std::pair{"notes_by_dots", &byDots}, std::pair{"measures_by_status", &measures}}) {
    w.key(key).beginObject();
    for (const auto& [k, v] : *m) w.field(k, v);
    w.endObject();
  }
  w.key("unresolved").beginArray();
  auto bad = [&](const std::string& id, const NoteDuration& du) {
    if (du.status != DurationStatus::kUnresolved && du.status != DurationStatus::kUnsupported) return;
    w.beginObject();
    w.field("id", id).field("status", std::string(toString(du.status)));
    w.key("reasons").beginArray();
    for (const auto& s : du.warnings) w.value(s);
    w.endArray();
    w.endObject();
  };
  for (const auto& n : notes.notes) {
    if (n.duration) bad(n.id, *n.duration);
  }
  for (const auto& r : d.rests) bad(r.id, r.duration);
  w.endArray();
  w.field("tuplets", "not recognised (manual tuplet ratios only)");
  w.field("ties", "not recognised");
  w.key("warnings").beginArray();
  for (const auto& s : d.warnings) w.value(s);
  w.endArray();
  w.endObject();
  return w.str();
}

std::string measureRhythmReportToJson(const DurationInterpretation& d, int indent) {
  JsonWriter w(indent);
  w.beginObject();
  header(w, "navasync.measure_rhythm_report/1", d.page_index);
  w.field("note", "per voice (step 17): each voice of a staff-measure is checked on its own; total is the latest voice end");
  w.key("measures").beginArray();
  for (const auto& m : d.measures) {
    w.beginObject();
    w.field("measure_id", m.measure_id).field("logical_index", m.logical_index);
    w.field("staff_index", m.staff_index).field("system_index", m.system_index);
    meter(w, m.meter);
    detail::writeRational(w, "capacity", m.capacity);
    w.field("notes", m.notes).field("rests", m.rests).field("events", m.events).field("unresolved", m.unresolved);
    w.field("simultaneous_events", m.simultaneous);
    detail::writeRational(w, "total", m.total);
    w.field("status", m.status);
    w.field("possible_pickup", m.possible_pickup);
    w.key("voices").beginArray();
    for (const auto& v : m.voices) {
      w.beginObject();
      w.field("voice", v.voice).field("events", v.events);
      detail::writeRational(w, "end", v.end);
      w.field("status", v.status);
      w.endObject();
    }
    w.endArray();
    w.key("warnings").beginArray();
    for (const auto& s : m.warnings) w.value(s);
    w.endArray();
    w.endObject();
  }
  w.endArray();
  w.endObject();
  return w.str();
}

std::string augmentationDotsToJson(const SymbolGraph& graph, std::size_t page_index,
                                   const AugmentationDotResult* detection, int indent) {
  JsonWriter w(indent);
  w.beginObject();
  header(w, "navasync.augmentation_dots/1", page_index);
  w.key("dots").beginArray();
  for (const auto* s : graph.ofType(SymbolType::kAugmentationDot)) {
    if (s->attribute("deleted", 0.0) != 0.0) continue;
    w.beginObject();
    w.field("id", s->id.str());
    optInt(w, "staff_index", s->staff_index);
    rect(w, "bounds", s->bounds);
    point(w, "center", s->center);
    rect(w, "original_bounds", s->original_bounds);
    w.field("order", static_cast<int>(s->attribute("order", 1.0)));
    w.field("status", std::string(toString(s->status)));
    w.field("origin", std::string(toString(s->origin)));
    w.field("verified", s->verified);
    w.field("confidence", s->confidence, 3);
    w.key("targets").beginArray();
    for (const auto& r : graph.relationships()) {
      if (r.from != s->id) continue;
      if (r.kind != RelationshipKind::kAugmentationDotNotehead && r.kind != RelationshipKind::kAugmentationDotRest) continue;
      w.beginObject();
      w.field("id", r.to.str()).field("kind", std::string(toString(r.kind)));
      w.field("ambiguous", r.ambiguous).field("manual", r.manual);
      w.endObject();
    }
    w.endArray();
    w.endObject();
  }
  w.endArray();
  w.key("rejected");
  if (detection) {
    w.beginArray();
    for (const auto& r : detection->rejected) {
      w.beginObject();
      rect(w, "bounds", r.bounds);
      w.field("reason", r.reason);
      w.endObject();
    }
    w.endArray();
  } else {
    w.null();
  }
  w.endObject();
  return w.str();
}

std::string musicalDataToJson(const StaffDetectionResult& staves, const MeasureStructure& measures,
                              const MusicalContextResolutionResult* context, const PitchInterpretation& notes,
                              const DurationInterpretation& d, int indent) {
  JsonWriter w(indent);
  w.beginObject();
  header(w, "navasync.musical_data/1", d.page_index);
  w.field("ordering",
          "graphical (left to right per staff and measure); voice, onset (quarters from the measure start) and chord "
          "from the step 17 reconstruction");
  w.key("systems").beginArray();
  // Systems in page order (inserted staff lines, step 16.9, at their place).
  std::vector<int> systems;
  for (const auto& sm : measures.systems) {
    if (std::find(systems.begin(), systems.end(), sm.system_index) == systems.end()) systems.push_back(sm.system_index);
  }
  {
    std::set<int> rest;
    for (const auto& st : staves.staves) rest.insert(st.system_index);
    for (int sys : rest) {
      if (std::find(systems.begin(), systems.end(), sys) == systems.end()) systems.push_back(sys);
    }
  }
  for (int sys : systems) {
    w.beginObject();
    w.field("system_index", sys);
    for (const auto& st : staves.staves) {
      if (st.system_index == sys && !st.inserted_system.empty()) {
        w.field("inserted_system", st.inserted_system);
        break;
      }
    }
    w.key("staves").beginArray();
    for (const auto& st : staves.staves) {
      if (st.system_index != sys) continue;
      w.beginObject();
      w.field("staff_index", st.index);
      w.key("measures").beginArray();
      for (const auto& m : measures.measures) {
        if (std::find(m.staves.begin(), m.staves.end(), st.index) == m.staves.end()) continue;
        w.beginObject();
        w.field("measure_id", m.id).field("logical_index", m.logical_index);
        w.field("possible_pickup", m.possible_pickup);
        const MusicalContext* c =
            context ? context->contextAt(d.page_index, st.index, m.id, m.left.right) : nullptr;
        w.key("clef");
        if (c && c->clef) w.value(*c->clef);
        else w.null();
        w.key("key_fifths");
        if (c && c->fifths) w.value(*c->fifths);
        else w.null();
        meter(w, c ? c->meter : std::nullopt);
        struct Ev {
          double x;
          const InterpretedNote* note;
          const InterpretedRest* rest;
        };
        std::vector<Ev> evs;
        for (const auto& n : notes.notes) {
          if (n.staff_index == st.index && n.measure_id == m.id) evs.push_back({n.center.x, &n, nullptr});
        }
        for (const auto& r : d.rests) {
          if (r.staff_index == st.index && r.measure_id == m.id) evs.push_back({r.center.x, nullptr, &r});
        }
        std::stable_sort(evs.begin(), evs.end(), [](const Ev& a, const Ev& b) { return a.x < b.x; });
        w.key("events").beginArray();
        int order = 0;
        for (const auto& e : evs) {
          w.beginObject();
          w.field("graphical_order", order++);
          w.field("x", e.x, 2);
          if (e.note) {
            const auto& n = *e.note;
            w.field("kind", "note").field("id", n.id).field("source_id", n.notehead.str());
            w.field("pitch_status", std::string(toString(n.status)));
            w.key("pitch");
            if (n.step && n.octave) {
              w.beginObject();
              w.field("step", std::string(1, stepLetter(*n.step))).field("octave", *n.octave);
              w.key("alter");
              if (n.alter) w.value(*n.alter);
              else w.null();
              w.endObject();
            } else {
              w.null();
            }
            w.key("midi");
            if (n.midi) w.value(*n.midi);
            else w.null();
            w.key("stem_id");
            if (n.duration && n.duration->stem) w.value(n.duration->stem->str());
            else w.null();
            w.key("duration");
            if (n.duration) detail::writeDuration(w, *n.duration);
            else w.null();
          } else {
            const auto& r = *e.rest;
            w.field("kind", "rest").field("id", r.id).field("source_id", r.rest.str());
            w.key("duration");
            detail::writeDuration(w, r.duration);
          }
          // Step 17: rhythmic event (chord, voice, onset in quarters).
          const RhythmicEvent* ev = d.eventOf(e.note ? std::string_view(e.note->id) : std::string_view(e.rest->id));
          if (ev) {
            w.field("voice", ev->voice);
            detail::writeRational(w, "onset", ev->onset);
            w.field("event_id", ev->id);
            w.key("chord_id");
            if (ev->isChord()) w.value(ev->id);
            else w.null();
            w.field("chord_size", static_cast<int>(ev->notes.size()));
            w.field("chord_source", ev->chord_source);
            w.field("chord_confidence", ev->chord_confidence, 2);
            w.field("voice_source", ev->voice_source);
            w.field("voice_confidence", ev->voice_confidence, 2);
            w.field("voice_ambiguous", ev->voice_ambiguous);
            w.field("stem_direction", ev->stem_direction);
            w.key("event_warnings").beginArray();
            for (const auto& x : ev->warnings) w.value(x);
            w.endArray();
          } else {
            w.key("voice").null();
            w.key("onset").null();
          }
          w.endObject();
        }
        w.endArray();
        w.endObject();
      }
      w.endArray();
      w.endObject();
    }
    w.endArray();
    w.endObject();
  }
  w.endArray();
  w.key("unmeasured_events").beginArray();
  for (const auto& n : notes.notes) {
    if (n.measure_id.empty()) w.value(n.id);
  }
  for (const auto& r : d.rests) {
    if (r.measure_id.empty()) w.value(r.id);
  }
  w.endArray();
  w.key("warnings").beginArray();
  for (const auto& s : notes.warnings) w.value(s);
  for (const auto& s : d.warnings) w.value(s);
  w.endArray();
  w.endObject();
  return w.str();
}

Result<cv::Mat> drawDurationOverlay(const OverlayBackground& background, const PitchInterpretation& notes,
                                    const DurationInterpretation& d, double interline) {
  auto canvas = detail::overlayCanvas(background);
  if (!canvas) return canvas.error();
  cv::Mat img = std::move(canvas).value();
  const double il = interline > 0 ? interline : 20.0;
  const double scale = detail::labelScale(il) * 0.9;
  const int t = std::max(1, static_cast<int>(il / 10));
  auto colorOf = [](const NoteDuration& du) {
    if (du.manual_override || du.verified) return cv::Scalar(200, 90, 0);
    switch (du.status) {
      case DurationStatus::kResolved: return cv::Scalar(0, 140, 0);
      case DurationStatus::kAmbiguous: return cv::Scalar(0, 140, 255);
      case DurationStatus::kUnresolved: return cv::Scalar(0, 0, 220);
      case DurationStatus::kUnsupported: return cv::Scalar(160, 0, 160);
    }
    return cv::Scalar(0, 0, 220);
  };
  auto text = [](const std::string& head, const NoteDuration& du) {
    std::string s = head + " " + (du.full_measure ? std::string("measure") : du.label());
    if (du.manual_override || du.verified) s += "*";
    if (du.status != DurationStatus::kResolved) s += "?";
    return s;
  };
  std::vector<cv::Rect> placed;
  auto place = [&](const BoundingBox& b, const std::string& label, const cv::Scalar& color) {
    cv::rectangle(img, b, color, t);
    int base = 0;
    const cv::Size size = cv::getTextSize(label, cv::FONT_HERSHEY_SIMPLEX, scale, 1, &base);
    const int gap = std::max(2, static_cast<int>(il / 6));
    const std::vector<cv::Point> spots{
        {b.x, b.y + b.height + gap + size.height},
        {b.x, b.y - gap},
        {b.x + b.width + gap, b.y + b.height / 2 + size.height / 2},
        {b.x, b.y + b.height + 2 * gap + 2 * size.height},
        {b.x, b.y - 2 * gap - size.height},
    };
    cv::Point at = spots.front();
    for (const auto& s : spots) {
      const cv::Rect r(s.x, s.y - size.height, size.width, size.height + base);
      if (std::none_of(placed.begin(), placed.end(), [&](const cv::Rect& o) { return (o & r).area() > 0; })) {
        at = s;
        break;
      }
    }
    placed.emplace_back(at.x, at.y - size.height, size.width, size.height + base);
    detail::drawLabel(img, label, at, color, scale);
  };
  for (const auto& n : notes.notes) {
    if (!n.duration) continue;
    const std::string pitch = n.status == PitchStatus::kUnresolved ? "?" : n.name;
    place(n.bounds, text(pitch, *n.duration), colorOf(*n.duration));
  }
  for (const auto& r : d.rests) place(r.bounds, text("rest", r.duration), colorOf(r.duration));
  return img;
}

}  // namespace navasync
