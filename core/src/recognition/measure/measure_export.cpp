// Barline and measure exports and debug overlays (step 12). Everything is
// read from the symbol graph, so manual corrections are included.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

#include <opencv2/imgproc.hpp>

#include "navasync/io/json_writer.hpp"
#include "navasync/recognition/measure/measure.hpp"
#include "recognition/detail/overlay_utils.hpp"

namespace navasync {

namespace {

std::string pageId(std::size_t page) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "page_%03zu", page + 1);
  return buf;
}

std::string staffId(int staff) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "staff_%03d", staff + 1);
  return buf;
}

std::string systemId(int system) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "system_%03d", system + 1);
  return buf;
}

void writeRect(JsonWriter& w, std::string_view key, const cv::Rect& r) {
  w.key(key).beginObject().field("x", r.x).field("y", r.y).field("width", r.width).field("height", r.height).endObject();
}

void writeIds(JsonWriter& w, std::string_view key, const std::vector<SymbolId>& ids) {
  w.key(key).beginArray();
  for (const auto& id : ids) w.value(id.str());
  w.endArray();
}

void writeStrings(JsonWriter& w, std::string_view key, const std::vector<std::string>& v) {
  w.key(key).beginArray();
  for (const auto& s : v) w.value(s);
  w.endArray();
}

void writeBoundary(JsonWriter& w, std::string_view key, const MeasureBoundary& b) {
  w.key(key).beginObject();
  w.field("key", b.key);
  w.field("source", std::string(toString(b.source)));
  if (b.barlines.empty()) w.key("barline_id").null();
  else w.field("barline_id", b.barlines.front().str());
  writeIds(w, "barline_ids", b.barlines);
  w.field("type", b.source == BoundarySource::kInferred ? std::string("none") : std::string(toString(b.type)));
  w.key("staff_ids").beginArray();
  for (int s : b.staves) w.value(staffId(s));
  w.endArray();
  w.field("complete", b.complete);
  w.field("x_left", b.left, 1).field("x_right", b.right, 1);
  w.field("verified", b.verified);
  w.field("uncertainty", b.uncertainty, 3);
  writeStrings(w, "warnings", b.warnings);
  w.endObject();
}


}  // namespace

std::string recognizedBarlinesToJson(const SymbolGraph& g, std::size_t page, int indent) {
  JsonWriter w(indent);
  w.beginObject();
  w.field("format", "navasync.barlines/1");
  w.field("page_index", static_cast<std::uint64_t>(page));
  w.field("page_id", pageId(page));
  w.field("coordinate_space", "deskewed");
  w.field("original_coordinate_space", "imported_page");
  w.key("barlines").beginArray();
  for (const auto* b : g.ofType(SymbolType::kBarline)) {
    const auto [first, last] = barlineStaffRange(*b);
    const auto dots = barlineDots(g, *b);
    w.beginObject();
    w.field("id", b->id.str());
    w.field("type", b->subtype);
    w.field("status", std::string(toString(b->status)));
    w.field("page_id", pageId(b->page_index));
    w.key("staff_ids").beginArray();
    for (int s = first; s >= 0 && s <= last; ++s) w.value(staffId(s));
    w.endArray();
    w.field("first_staff", first).field("last_staff", last);
    writeRect(w, "bounds", b->bounds);
    writeRect(w, "original_bounds", b->original_bounds);
    w.key("lines").beginArray();
    for (const auto& l : barlineLines(*b)) {
      w.beginObject();
      w.field("x", l.x, 1).field("width", l.width, 1).field("top", l.top, 1).field("bottom", l.bottom, 1);
      w.field("heavy", l.heavy);
      w.endObject();
    }
    w.endArray();
    writeIds(w, "repeat_dots_left", dots.left);
    writeIds(w, "repeat_dots_right", dots.right);
    w.field("system_start", b->attribute("system_start", 0.0) != 0.0);
    w.field("connected", b->attribute("connected", 1.0) != 0.0);
    // Manual barlines carry no recognition score.
    if (b->origin == SymbolOrigin::kManual) w.key("score").null();
    else w.field("score", b->confidence, 3);
    w.key("alternatives").beginArray();
    for (const auto& a : b->alternatives) w.beginObject().field("type", a.label).field("score", a.confidence, 3).endObject();
    w.endArray();
    w.field("provenance", std::string(toString(b->origin)));
    w.field("user_edited", b->user_edited);
    w.field("verified", b->verified);
    writeStrings(w, "warnings", barlineWarnings(g, *b));
    w.endObject();
  }
  w.endArray();
  w.key("repeat_dots").beginArray();
  for (const auto* d : g.ofType(SymbolType::kRepeatDot)) {
    w.beginObject();
    w.field("id", d->id.str());
    w.field("staff_id", d->staff_index >= 0 ? staffId(d->staff_index) : std::string());
    writeRect(w, "bounds", d->bounds);
    writeRect(w, "original_bounds", d->original_bounds);
    w.field("staff_step", d->attribute("staff_step", 0.0), 2);
    std::string barline;
    for (const auto& r : g.relationships()) {
      if (r.kind == RelationshipKind::kRepeatDotBarline && r.from == d->id) barline = r.to.str();
    }
    if (barline.empty()) w.key("barline_id").null();
    else w.field("barline_id", barline);
    w.field("provenance", std::string(toString(d->origin)));
    w.field("verified", d->verified);
    w.endObject();
  }
  w.endArray();
  w.endObject();
  return w.str();
}

std::string recognizedMeasuresToJson(const MeasureStructure& ms, int indent) {
  JsonWriter w(indent);
  w.beginObject();
  w.field("format", "navasync.measures/1");
  w.field("page_index", static_cast<std::uint64_t>(ms.page_index));
  w.field("page_id", pageId(ms.page_index));
  w.field("first_logical_index", ms.first_logical_index);
  w.field("numbering_provisional", ms.numbering_provisional);
  w.field("measure_count", static_cast<std::uint64_t>(ms.measures.size()));
  w.key("systems").beginArray();
  for (const auto& s : ms.systems) {
    w.beginObject();
    w.field("system_id", systemId(s.system_index));
    w.key("staff_ids").beginArray();
    for (int st : s.staves) w.value(staffId(st));
    w.endArray();
    w.field("grouping_uncertain", s.grouping_uncertain);
    w.key("boundaries").beginArray();
    for (const auto& b : s.boundaries) {
      w.beginObject();
      w.field("key", b.key).field("source", std::string(toString(b.source)));
      writeIds(w, "barline_ids", b.barlines);
      w.field("complete", b.complete);
      w.field("x_left", b.left, 1).field("x_right", b.right, 1);
      w.endObject();
    }
    w.endArray();
    w.key("measure_ids").beginArray();
    for (auto k : s.measures) w.value(ms.measures[k].id);
    w.endArray();
    w.endObject();
  }
  w.endArray();
  w.key("measures").beginArray();
  for (const auto& m : ms.measures) {
    w.beginObject();
    w.field("id", m.id);
    w.field("logical_index", m.logical_index);
    if (m.displayed_number) w.field("displayed_number", *m.displayed_number);
    else w.key("displayed_number").null();
    w.field("page_id", pageId(m.page_index));
    w.field("system_id", systemId(m.system_index));
    w.key("staff_ids").beginArray();
    for (int s : m.staves) w.value(staffId(s));
    w.endArray();
    writeBoundary(w, "left_boundary", m.left);
    writeBoundary(w, "right_boundary", m.right);
    w.key("regions").beginArray();
    for (const auto& r : m.staff_measures) {
      w.beginObject();
      w.field("staff_id", staffId(r.staff_index));
      writeRect(w, "bounds", r.region);
      writeRect(w, "original_bounds", r.original_region);
      writeIds(w, "symbol_ids", r.symbols);
      w.endObject();
    }
    w.endArray();
    writeIds(w, "symbol_ids", m.symbols);
    std::vector<SymbolId> heads, rests, others;
    for (const auto& id : m.symbols) {
      (id.type == SymbolType::kNotehead ? heads : id.type == SymbolType::kRest ? rests : others).push_back(id);
    }
    writeIds(w, "notehead_ids", heads);
    writeIds(w, "rest_ids", rests);
    w.field("boundary_status", std::string(toString(m.status)));
    w.field("uncertainty", m.uncertainty, 3);
    w.field("verified", m.verified);
    w.field("possible_pickup", m.possible_pickup);
    w.field("empty", m.empty);
    // Rhythmic completeness is validated by a later stage.
    w.key("rhythm_complete").null();
    writeStrings(w, "warnings", m.warnings);
    w.endObject();
  }
  w.endArray();
  writeIds(w, "unassigned_symbol_ids", ms.unassigned);
  writeStrings(w, "warnings", ms.warnings);
  w.endObject();
  return w.str();
}

std::string symbolMeasureAssociationsToJson(const MeasureStructure& ms, int indent) {
  JsonWriter w(indent);
  w.beginObject();
  w.field("format", "navasync.symbol_measures/1");
  w.field("page_index", static_cast<std::uint64_t>(ms.page_index));
  w.field("page_id", pageId(ms.page_index));
  w.key("associations").beginArray();
  for (const auto& a : ms.associations) {
    w.beginObject();
    w.field("symbol_id", a.symbol.str());
    w.field("type", std::string(toString(a.symbol.type)));
    w.field("measure_id", a.measure_id);
    w.field("logical_index", a.logical_index);
    w.field("staff_id", a.staff_index >= 0 ? staffId(a.staff_index) : std::string());
    w.field("method", a.method);
    w.field("ambiguous", a.ambiguous);
    writeStrings(w, "candidate_measure_ids", a.candidates);
    w.field("crosses_boundary", a.crosses_boundary);
    w.endObject();
  }
  w.endArray();
  writeIds(w, "unassigned_symbol_ids", ms.unassigned);
  w.endObject();
  return w.str();
}

std::string barlineReportToJson(const SymbolGraph& g, const BarlineDetectionResult* det, const MeasureStructure& ms,
                                double elapsed_ms, int indent) {
  JsonWriter w(indent);
  w.beginObject();
  w.field("format", "navasync.barline_report/1");
  w.field("page_index", static_cast<std::uint64_t>(ms.page_index));
  w.field("page_id", pageId(ms.page_index));
  std::map<std::string, std::size_t> types, provenance, statuses;
  std::size_t verified = 0, spanning = 0, interrupted = 0;
  for (const auto* b : g.ofType(SymbolType::kBarline)) {
    ++types[b->subtype];
    ++provenance[b->origin == SymbolOrigin::kManual ? "manual" : b->user_edited ? "corrected" : "automatic"];
    ++statuses[std::string(toString(b->status))];
    verified += b->verified ? 1 : 0;
    const auto [first, last] = barlineStaffRange(*b);
    if (last > first) {
      ++spanning;
      if (b->attribute("connected", 1.0) == 0.0) ++interrupted;
    }
  }
  w.key("barlines").beginObject();
  w.field("total", static_cast<std::uint64_t>(g.count(SymbolType::kBarline)));
  w.key("types").beginObject();
  for (const auto& [k, v] : types) w.field(k, static_cast<std::uint64_t>(v));
  w.endObject();
  w.key("provenance").beginObject();
  for (const auto& [k, v] : provenance) w.field(k, static_cast<std::uint64_t>(v));
  w.endObject();
  w.key("statuses").beginObject();
  for (const auto& [k, v] : statuses) w.field(k, static_cast<std::uint64_t>(v));
  w.endObject();
  w.field("verified", static_cast<std::uint64_t>(verified));
  w.field("spanning_several_staves", static_cast<std::uint64_t>(spanning));
  w.field("interrupted_between_staves", static_cast<std::uint64_t>(interrupted));
  w.endObject();
  w.field("repeat_dots", static_cast<std::uint64_t>(g.count(SymbolType::kRepeatDot)));
  if (det) {
    std::map<std::string, std::size_t> reasons;
    std::size_t accepted = 0;
    for (const auto& c : det->candidates) {
      if (c.accepted) ++accepted;
      else ++reasons[c.rejection];
    }
    w.key("detection").beginObject();
    w.field("candidates", static_cast<std::uint64_t>(det->candidates.size()));
    w.field("accepted_lines", static_cast<std::uint64_t>(accepted));
    w.field("thin_line_width_px", det->thin_width, 2);
    w.key("rejected_candidates").beginObject();
    for (const auto& [k, v] : reasons) w.field(k, static_cast<std::uint64_t>(v));
    w.endObject();
    std::map<std::string, std::size_t> dotReasons;
    for (const auto& [box, why] : det->rejected_dots) {
      ++dotReasons[why.rfind("augmentation dot", 0) == 0 ? "augmentation dot of a notehead" : why];
    }
    w.key("rejected_dots").beginObject();
    for (const auto& [k, v] : dotReasons) w.field(k, static_cast<std::uint64_t>(v));
    w.endObject();
    w.field("elapsed_ms", det->elapsed_ms, 1);
    writeStrings(w, "warnings", det->warnings);
    w.endObject();
  }
  std::map<std::string, std::size_t> mstatus;
  std::size_t pickup = 0, empty = 0, inferredB = 0, partialB = 0, uncertainSystems = 0;
  for (const auto& m : ms.measures) {
    ++mstatus[std::string(toString(m.status))];
    pickup += m.possible_pickup ? 1 : 0;
    empty += m.empty ? 1 : 0;
  }
  for (const auto& s : ms.systems) {
    uncertainSystems += s.grouping_uncertain ? 1 : 0;
    for (const auto& b : s.boundaries) {
      inferredB += b.source == BoundarySource::kInferred ? 1 : 0;
      partialB += b.complete ? 0 : 1;
    }
  }
  std::size_t ambiguousAssoc = 0, crossing = 0, manualAssoc = 0;
  for (const auto& a : ms.associations) {
    ambiguousAssoc += a.ambiguous ? 1 : 0;
    crossing += a.crosses_boundary ? 1 : 0;
    manualAssoc += a.method == "manual" ? 1 : 0;
  }
  w.key("measures").beginObject();
  w.field("total", static_cast<std::uint64_t>(ms.measures.size()));
  w.field("first_logical_index", ms.first_logical_index);
  w.field("numbering_provisional", ms.numbering_provisional);
  w.key("boundary_status").beginObject();
  for (const auto& [k, v] : mstatus) w.field(k, static_cast<std::uint64_t>(v));
  w.endObject();
  w.field("inferred_boundaries", static_cast<std::uint64_t>(inferredB));
  w.field("partial_boundaries", static_cast<std::uint64_t>(partialB));
  w.field("possible_pickups", static_cast<std::uint64_t>(pickup));
  w.field("empty", static_cast<std::uint64_t>(empty));
  w.field("systems", static_cast<std::uint64_t>(ms.systems.size()));
  w.field("systems_with_uncertain_grouping", static_cast<std::uint64_t>(uncertainSystems));
  w.endObject();
  w.key("associations").beginObject();
  w.field("total", static_cast<std::uint64_t>(ms.associations.size()));
  w.field("ambiguous", static_cast<std::uint64_t>(ambiguousAssoc));
  w.field("crossing_a_boundary", static_cast<std::uint64_t>(crossing));
  w.field("manual", static_cast<std::uint64_t>(manualAssoc));
  w.field("unassigned", static_cast<std::uint64_t>(ms.unassigned.size()));
  w.endObject();
  w.field("elapsed_ms", elapsed_ms, 1);
  writeStrings(w, "warnings", ms.warnings);
  w.endObject();
  return w.str();
}

// --- overlays ---------------------------------------------------------------------

namespace {

void dashedLine(cv::Mat& img, cv::Point2d a, cv::Point2d b, const cv::Scalar& c, int t, double dash) {
  const double len = cv::norm(b - a);
  const int n = std::max(1, static_cast<int>(len / dash));
  for (int k = 0; k < n; k += 2) {
    cv::line(img, a + (b - a) * (k / static_cast<double>(n)), a + (b - a) * (std::min(k + 1, n) / static_cast<double>(n)),
             c, t, cv::LINE_AA);
  }
}

cv::Scalar barlineColor(const MusicalSymbol& b) {
  if (b.origin == SymbolOrigin::kManual || b.user_edited) return {40, 140, 40};  // green
  if (b.status != RecognitionStatus::kRecognized) return {0, 140, 240};        // orange
  return {170, 80, 0};                                                          // blue
}

}  // namespace

Result<cv::Mat> drawBarlineOverlay(const OverlayBackground& background, const SymbolRecognitionResult& result) {
  auto canvas = detail::overlayCanvas(background);
  if (!canvas) return canvas;
  cv::Mat out = std::move(canvas).value();
  const SymbolGraph& g = result.graph;
  const double d = result.interline > 0 ? result.interline : 20.0;
  for (const auto& c : result.barlines.candidates) {
    if (!c.accepted) cv::rectangle(out, c.bounds, cv::Scalar(185, 185, 185), 1);
  }
  for (const auto* b : g.ofType(SymbolType::kBarline)) {
    const cv::Scalar color = barlineColor(*b);
    for (const auto& l : barlineLines(*b)) {
      const int t = std::max(1, static_cast<int>(std::lround(l.width)));
      cv::line(out, cv::Point2d(l.x, l.top), cv::Point2d(l.x, l.bottom), color, t, cv::LINE_8);
    }
    cv::Rect box = b->bounds;
    box.x -= 2;
    box.width += 4;
    if (b->status == RecognitionStatus::kRecognized) cv::rectangle(out, box, color, 1);
    else {
      dashedLine(out, box.tl(), cv::Point(box.br().x, box.y), color, 1, 4);
      dashedLine(out, cv::Point(box.x, box.br().y), box.br(), color, 1, 4);
      dashedLine(out, box.tl(), cv::Point(box.x, box.br().y), color, 1, 4);
      dashedLine(out, cv::Point(box.br().x, box.y), box.br(), color, 1, 4);
    }
    std::string label = b->id.str() + " " + b->subtype;
    if (b->origin != SymbolOrigin::kManual) label += " " + detail::confidenceText(b->confidence);
    detail::drawLabel(out, label, cv::Point(b->bounds.x, b->bounds.y - 4), color, detail::labelScale(d));
  }
  for (const auto* dt : g.ofType(SymbolType::kRepeatDot)) {
    const cv::Scalar color(160, 0, 160);
    cv::circle(out, cv::Point2d(dt->center), std::max(3, dt->bounds.width / 2 + 2), color, 2, cv::LINE_AA);
    for (const auto& r : g.relationships()) {
      if (r.kind != RelationshipKind::kRepeatDotBarline || r.from != dt->id) continue;
      if (const auto* b = g.find(r.to)) {
        cv::line(out, cv::Point2d(dt->center), cv::Point2d(b->center.x, dt->center.y), color, 1, cv::LINE_AA);
      }
    }
  }
  return out;
}

Result<cv::Mat> drawMeasureOverlay(const OverlayBackground& background, const SymbolGraph& graph,
                                   const MeasureStructure& ms, double interline) {
  auto canvas = detail::overlayCanvas(background);
  if (!canvas) return canvas;
  cv::Mat out = std::move(canvas).value();
  const double d = interline > 0 ? interline : 20.0;
  const cv::Scalar tints[2] = {cv::Scalar(255, 225, 200), cv::Scalar(205, 240, 205)};
  cv::Mat tint = out.clone();
  for (std::size_t k = 0; k < ms.measures.size(); ++k) {
    for (const auto& r : ms.measures[k].staff_measures) {
      const cv::Rect box = r.region & cv::Rect(0, 0, out.cols, out.rows);
      if (box.area() > 0) cv::rectangle(tint, box, tints[k % 2], cv::FILLED);
    }
  }
  cv::addWeighted(tint, 0.45, out, 0.55, 0, out);
  for (const auto& m : ms.measures) {
    for (const auto* b : {&m.left, &m.right}) {
      const cv::Scalar color = b->source == BoundarySource::kInferred ? cv::Scalar(0, 140, 240)
                               : !b->complete                         ? cv::Scalar(0, 0, 210)
                                                                      : cv::Scalar(170, 80, 0);
      for (const auto& r : m.staff_measures) {
        const double x = b == &m.left ? r.region.x : r.region.x + r.region.width;
        if (b->source == BoundarySource::kInferred) {
          dashedLine(out, cv::Point2d(x, r.region.y), cv::Point2d(x, r.region.br().y), color, 2, 6);
        } else {
          const bool onStaff = std::find(b->staves.begin(), b->staves.end(), r.staff_index) != b->staves.end();
          if (!onStaff) dashedLine(out, cv::Point2d(x, r.region.y), cv::Point2d(x, r.region.br().y), color, 2, 3);
        }
      }
    }
    if (!m.staff_measures.empty()) {
      const auto& r = m.staff_measures.front();
      std::string label = std::to_string(m.logical_index);
      if (m.possible_pickup) label += " (pickup?)";
      if (m.status != BoundaryStatus::kResolved) label += " " + std::string(toString(m.status));
      const cv::Scalar color = m.status == BoundaryStatus::kResolved ? cv::Scalar(120, 40, 0) : cv::Scalar(0, 0, 200);
      detail::drawLabel(out, label, cv::Point(r.region.x + 3, r.region.y + static_cast<int>(0.8 * d)), color,
                        detail::labelScale(d) * 1.3);
    }
  }
  (void)graph;
  return out;
}

}  // namespace navasync
