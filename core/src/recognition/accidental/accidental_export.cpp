// Accidental debug overlay and JSON exports (step 11). Everything is read
// from the symbol graph, so manual corrections are included.

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include <opencv2/imgproc.hpp>

#include "navasync/io/json_writer.hpp"
#include "navasync/recognition/symbol_recognition.hpp"
#include "recognition/detail/overlay_utils.hpp"

namespace navasync {

namespace {

struct Link {
  const SymbolRelationship* rel;
  const MusicalSymbol* head;
};

std::vector<Link> linksOf(const SymbolGraph& g, const SymbolId& id) {
  std::vector<Link> out;
  for (const auto& r : g.relationships()) {
    if (r.kind != RelationshipKind::kAccidentalNotehead || r.from != id) continue;
    out.push_back({&r, g.find(r.to)});
  }
  return out;
}

std::string pageId(std::size_t page) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "page_%03zu", page + 1);
  return buf;
}

std::string staffId(int staff) {
  if (staff < 0) return {};
  char buf[32];
  std::snprintf(buf, sizeof(buf), "staff_%03d", staff + 1);
  return buf;
}

void writeRect(JsonWriter& w, std::string_view key, const cv::Rect& r) {
  w.key(key).beginObject().field("x", r.x).field("y", r.y).field("width", r.width).field("height", r.height).endObject();
}

double interlineOf(const MusicalSymbol& a, double fallback) {
  const double il = a.attribute("interline", 0.0);
  return il > 0 ? il : (fallback > 0 ? fallback : 20.0);
}

AccidentalType typeOf(const MusicalSymbol& a) {
  AccidentalType t = AccidentalType::kUnknown;
  (void)parseAccidentalType(a.subtype, t);
  return t;
}

}  // namespace

std::vector<std::string> accidentalWarnings(const SymbolGraph& graph, const MusicalSymbol& a) {
  std::vector<std::string> out;
  const auto links = linksOf(graph, a.id);
  const AccidentalContext ctx = accidentalContextOf(a);
  const AccidentalType type = typeOf(a);
  if (type == AccidentalType::kUnknown) out.push_back("class not determined");
  if (a.status == RecognitionStatus::kAmbiguous && !a.verified) {
    out.push_back(a.alternatives.empty() ? std::string("classification ambiguous")
                                         : "classification ambiguous with " + a.alternatives.front().label);
  }
  if (ctx == AccidentalContext::kKeySignature && !links.empty()) {
    out.push_back("marked as a potential key signature accidental but associated with a notehead");
  }
  if (ctx == AccidentalContext::kUnknown) out.push_back("may belong to a key signature: context undecided");
  if (ctx != AccidentalContext::kKeySignature && links.empty()) out.push_back("no associated notehead");
  bool ambiguous = links.size() > 1;
  for (const auto& l : links) ambiguous = ambiguous || l.rel->ambiguous;
  if (ambiguous) out.push_back("association ambiguous: several noteheads fit");
  if (a.attribute("key_signature_score") >= 0.45 && ctx == AccidentalContext::kLocal && !a.user_edited) {
    out.push_back("near the start of the staff: check it is not part of the key signature");
  }
  AccidentalRecognitionConfig loose;
  loose.max_association_gap = 6.0;
  loose.max_association_dy = 0.9;
  for (const auto& l : links) {
    if (!l.head) continue;
    if (accidentalHeadScore(type == AccidentalType::kUnknown ? AccidentalType::kSharp : type, a.bounds, l.head->bounds,
                            l.head->center, interlineOf(a, 0), loose) <= 0) {
      out.push_back("associated notehead " + l.head->id.str() + " is not to its right at the same height");
    }
  }
  return out;
}

// --- overlay ---------------------------------------------------------------------------

Result<cv::Mat> drawAccidentalOverlay(const OverlayBackground& background, const SymbolRecognitionResult& result) {
  auto canvas = detail::overlayCanvas(background);
  if (!canvas) return canvas;
  cv::Mat out = std::move(canvas).value();
  const SymbolGraph& g = result.graph;
  const double d = result.interline > 0 ? result.interline : 20.0;
  // Rejected candidates (automatic run only) in light grey.
  for (const auto& c : result.accidentals.candidates) {
    if (!c.accepted && c.score >= 0.25) cv::rectangle(out, c.bounds, cv::Scalar(190, 190, 190), 1);
  }
  for (const auto* a : g.ofType(SymbolType::kAccidental)) {
    const AccidentalContext ctx = accidentalContextOf(*a);
    const AccidentalAssociation st = accidentalAssociationStatus(g, *a);
    cv::Scalar color = ctx == AccidentalContext::kKeySignature ? cv::Scalar(160, 40, 160)  // purple
                       : ctx == AccidentalContext::kUnknown    ? cv::Scalar(0, 160, 230)   // amber
                                                               : cv::Scalar(200, 110, 0);  // blue
    if (st == AccidentalAssociation::kUnassociated) color = cv::Scalar(0, 0, 210);  // red
    if (a->origin == SymbolOrigin::kManual || a->user_edited) color = cv::Scalar(40, 140, 40);  // green
    const int t = a->status == RecognitionStatus::kRecognized ? 2 : 1;
    cv::rectangle(out, a->bounds, color, t);
    if (a->status != RecognitionStatus::kRecognized) {
      cv::drawMarker(out, cv::Point2d(a->center), color, cv::MARKER_TILTED_CROSS, std::max(4, static_cast<int>(d / 3)), 1);
    }
    for (const auto& l : linksOf(g, a->id)) {
      if (!l.head) continue;
      const cv::Point2d from(a->bounds.br().x, a->attribute("reference_y", a->center.y));
      const cv::Point2d to(l.head->bounds.x, l.head->center.y);
      const cv::Scalar lc = l.rel->manual ? cv::Scalar(40, 140, 40) : l.rel->ambiguous ? cv::Scalar(0, 160, 230)
                                                                                        : cv::Scalar(200, 110, 0);
      if (l.rel->ambiguous) {
        const double len = cv::norm(to - from);
        const int dashes = std::max(1, static_cast<int>(len / 6));
        for (int k = 0; k < dashes; k += 2) {
          cv::line(out, from + (to - from) * (k / static_cast<double>(dashes)),
                   from + (to - from) * (std::min(k + 1, dashes) / static_cast<double>(dashes)), lc, 1, cv::LINE_AA);
        }
      } else {
        cv::line(out, from, to, lc, l.rel->manual ? 2 : 1, cv::LINE_AA);
      }
      cv::circle(out, to, 2, lc, cv::FILLED);
    }
    std::string label = a->id.str() + " " + a->subtype;
    if (a->origin != SymbolOrigin::kManual) label += " " + detail::confidenceText(a->confidence);
    if (ctx == AccidentalContext::kKeySignature) label += " key";
    if (a->attribute("courtesy") > 0.5) label += " ()";
    detail::drawLabel(out, label, cv::Point(a->bounds.x, a->bounds.y - 3), color, detail::labelScale(d));
  }
  return out;
}

// --- JSON ----------------------------------------------------------------------------------

std::string recognizedAccidentalsToJson(const SymbolRecognitionResult& r, int indent) {
  const SymbolGraph& g = r.graph;
  JsonWriter w(indent);
  w.beginObject();
  w.field("format", "navasync.accidentals/1");
  w.field("page_index", static_cast<std::uint64_t>(r.page_index));
  w.field("page_id", pageId(r.page_index));
  w.field("coordinate_space", "deskewed");
  w.field("original_coordinate_space", "imported_page");
  const auto accs = g.ofType(SymbolType::kAccidental);
  w.field("accidental_count", static_cast<std::uint64_t>(accs.size()));
  w.key("accidentals").beginArray();
  for (const auto* a : accs) {
    const auto links = linksOf(g, a->id);
    const AccidentalType type = typeOf(*a);
    w.beginObject();
    w.field("id", a->id.str());
    w.field("type", a->subtype);
    w.field("semitones", semitoneAlteration(type));
    w.field("page_id", pageId(a->page_index));
    if (a->staff_index >= 0) {
      w.field("staff_index", a->staff_index).field("staff_id", staffId(a->staff_index));
    } else {
      w.key("staff_index").null();
      w.key("staff_id").null();
    }
    // The single (unambiguous) notehead, if any; every link is listed in
    // "noteheads".
    const SymbolRelationship* single = links.size() == 1 && !links[0].rel->ambiguous ? links[0].rel : nullptr;
    if (single) w.field("notehead_id", single->to.str());
    else w.key("notehead_id").null();
    w.key("noteheads").beginArray();
    for (const auto& l : links) {
      w.beginObject().field("id", l.rel->to.str()).field("confidence", l.rel->confidence, 3);
      w.field("ambiguous", l.rel->ambiguous).field("manual", l.rel->manual).endObject();
    }
    w.endArray();
    writeRect(w, "bbox", a->bounds);
    w.key("center").beginArray().value(a->center.x, 2).value(a->center.y, 2).endArray();
    writeRect(w, "original_bbox", a->original_bounds);
    w.key("original_center").beginArray().value(a->original_center.x, 2).value(a->original_center.y, 2).endArray();
    if (a->origin == SymbolOrigin::kManual) w.key("classification_score").null();
    else w.field("classification_score", a->confidence, 3);
    w.field("status", std::string(toString(a->status)));
    w.key("alternatives").beginArray();
    for (const auto& alt : a->alternatives) {
      w.beginObject().field("type", alt.label).field("score", alt.confidence, 3).endObject();
    }
    w.endArray();
    w.field("association_status", std::string(toString(accidentalAssociationStatus(g, *a))));
    w.field("context", std::string(toString(accidentalContextOf(*a))));
    w.field("key_signature_score", a->attribute("key_signature_score"), 3);
    w.field("courtesy", a->attribute("courtesy") > 0.5);
    w.field("parenthesized", a->attribute("parenthesized") > 0.5);
    w.field("staff_step", a->attribute("staff_step"), 2);
    w.field("source", std::string(toString(a->origin)));
    w.field("user_edited", a->user_edited);
    w.field("manually_verified", a->verified);
    w.key("warnings").beginArray();
    for (const auto& x : accidentalWarnings(g, *a)) w.value(x);
    w.endArray();
    w.endObject();
  }
  w.endArray();
  w.endObject();
  return w.str();
}

std::string accidentalAssociationsToJson(const SymbolRecognitionResult& r, int indent) {
  const SymbolGraph& g = r.graph;
  JsonWriter w(indent);
  w.beginObject();
  w.field("format", "navasync.accidental_associations/1");
  w.field("page_index", static_cast<std::uint64_t>(r.page_index));
  w.field("page_id", pageId(r.page_index));
  std::size_t n = 0;
  for (const auto& rel : g.relationships()) n += rel.kind == RelationshipKind::kAccidentalNotehead ? 1 : 0;
  w.field("association_count", static_cast<std::uint64_t>(n));
  w.key("associations").beginArray();
  for (const auto& rel : g.relationships()) {
    if (rel.kind != RelationshipKind::kAccidentalNotehead) continue;
    const MusicalSymbol* a = g.find(rel.from);
    const MusicalSymbol* h = g.find(rel.to);
    w.beginObject();
    w.field("accidental_id", rel.from.str()).field("notehead_id", rel.to.str());
    if (a) w.field("accidental_type", a->subtype);
    w.field("confidence", rel.confidence, 3).field("ambiguous", rel.ambiguous);
    w.field("source", rel.manual ? "manual" : "automatic");
    if (a && h) {
      const double il = interlineOf(*a, r.interline);
      const double gap = (h->bounds.x - (a->bounds.x + a->bounds.width)) / il;
      const double dy = std::abs(a->attribute("reference_y", a->center.y) - h->center.y) / il;
      w.field("gap_interlines", gap, 3).field("dy_interlines", dy, 3);
      if (a->staff_index >= 0) w.field("accidental_staff_index", a->staff_index);
      if (h->staff_index >= 0) w.field("notehead_staff_index", h->staff_index);
    }
    w.endObject();
  }
  w.endArray();
  w.key("unassociated").beginArray();
  for (const auto* a : g.ofType(SymbolType::kAccidental)) {
    const auto st = accidentalAssociationStatus(g, *a);
    if (st == AccidentalAssociation::kUnassociated || st == AccidentalAssociation::kKeySignature) {
      w.beginObject().field("accidental_id", a->id.str()).field("status", std::string(toString(st))).endObject();
    }
  }
  w.endArray();
  w.endObject();
  return w.str();
}

std::string accidentalReportToJson(const SymbolRecognitionResult& r, int indent) {
  const SymbolGraph& g = r.graph;
  const auto& ar = r.accidentals;
  JsonWriter w(indent);
  w.beginObject();
  w.field("format", "navasync.accidental_report/1");
  w.field("page_index", static_cast<std::uint64_t>(r.page_index));
  w.field("page_id", pageId(r.page_index));
  w.field("stage_run",
          std::find(r.stages_run.begin(), r.stages_run.end(), RecognitionStage::kAccidentals) != r.stages_run.end());
  std::map<std::string, std::size_t> types, contexts, statuses, sources, reasons;
  std::size_t verified = 0, courtesy = 0, ambiguousClass = 0;
  double scoreSum = 0, scoreMin = 1;
  std::size_t scored = 0;
  for (const auto* a : g.ofType(SymbolType::kAccidental)) {
    ++types[a->subtype];
    ++contexts[std::string(toString(accidentalContextOf(*a)))];
    ++statuses[std::string(toString(accidentalAssociationStatus(g, *a)))];
    ++sources[a->origin == SymbolOrigin::kManual ? "manual" : a->user_edited ? "automatic_modified" : "automatic"];
    verified += a->verified ? 1 : 0;
    courtesy += a->attribute("courtesy") > 0.5 ? 1 : 0;
    ambiguousClass += a->status == RecognitionStatus::kAmbiguous ? 1 : 0;
    if (a->origin != SymbolOrigin::kManual) {
      scoreSum += a->confidence;
      scoreMin = std::min(scoreMin, a->confidence);
      ++scored;
    }
  }
  for (const auto& c : ar.candidates) {
    if (!c.accepted) ++reasons[c.rejection];
  }
  auto counts = [&](std::string_view key, const std::map<std::string, std::size_t>& m) {
    w.key(key).beginObject();
    for (const auto& [k, v] : m) w.field(k, static_cast<std::uint64_t>(v));
    w.endObject();
  };
  w.field("accidentals", static_cast<std::uint64_t>(g.count(SymbolType::kAccidental)));
  counts("types", types);
  counts("contexts", contexts);
  counts("association_statuses", statuses);
  counts("sources", sources);
  w.field("verified", static_cast<std::uint64_t>(verified));
  w.field("courtesy", static_cast<std::uint64_t>(courtesy));
  w.field("ambiguous_classifications", static_cast<std::uint64_t>(ambiguousClass));
  w.key("classification_score").beginObject();
  if (scored > 0) w.field("mean", scoreSum / scored, 3).field("min", scoreMin, 3);
  w.field("automatic_symbols", static_cast<std::uint64_t>(scored));
  w.endObject();
  w.key("automatic_run").beginObject();
  w.field("detected", static_cast<std::uint64_t>(ar.accidentals.size()));
  w.field("candidates", static_cast<std::uint64_t>(ar.candidates.size()));
  w.field("associations", static_cast<std::uint64_t>(ar.associations.size()));
  w.field("noteheads_removed_inside_accidentals", static_cast<std::uint64_t>(r.noteheads_in_accidentals));
  counts("rejected_candidates", reasons);
  w.field("elapsed_ms", ar.elapsed_ms, 1);
  w.endObject();
  w.key("issues").beginArray();
  for (const auto* a : g.ofType(SymbolType::kAccidental)) {
    for (const auto& x : accidentalWarnings(g, *a)) w.beginObject().field("id", a->id.str()).field("warning", x).endObject();
  }
  w.endArray();
  w.key("warnings").beginArray();
  for (const auto& x : ar.warnings) w.value(x);
  w.endArray();
  w.endObject();
  return w.str();
}

}  // namespace navasync
