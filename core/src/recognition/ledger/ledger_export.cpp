#include <map>
#include <set>

#include "navasync/io/json_writer.hpp"
#include "navasync/recognition/ledger/ledger_lines.hpp"

namespace navasync {

namespace {

void rect(JsonWriter& w, std::string_view key, const BoundingBox& r) {
  w.key(key).beginObject();
  w.field("x", r.x).field("y", r.y).field("width", r.width).field("height", r.height);
  w.endObject();
}

void point(JsonWriter& w, std::string_view key, const Point& p) {
  w.key(key).beginArray().value(p.x, 2).value(p.y, 2).endArray();
}

void ids(JsonWriter& w, std::string_view key, const std::vector<SymbolId>& list) {
  w.key(key).beginArray();
  for (const auto& id : list) w.value(id.str());
  w.endArray();
}

void strings(JsonWriter& w, std::string_view key, const std::vector<std::string>& list) {
  w.key(key).beginArray();
  for (const auto& s : list) w.value(s);
  w.endArray();
}

void staffOrNull(JsonWriter& w, std::string_view key, int index) {
  w.key(key);
  if (index >= 0) w.value(index);
  else w.null();
}

void header(JsonWriter& w, const char* format, std::size_t page) {
  w.field("format", format);
  w.field("page_index", static_cast<std::uint64_t>(page));
  w.field("coordinate_space", "deskewed");
  w.field("position_convention",
          "bottom staff line 0, top line 8, first ledger line above 10, first ledger line below -2");
}

void writeLedger(JsonWriter& w, const LedgerLineGeometry& l) {
  w.beginObject();
  w.field("id", l.id.str());
  w.field("page_index", static_cast<std::uint64_t>(l.page_index));
  w.field("page_id", "P" + std::to_string(l.page_index + 1));
  staffOrNull(w, "system_index", l.system_index);
  staffOrNull(w, "staff_index", l.staff_index);
  w.field("side", l.position >= 10 ? "above" : (l.position <= -2 ? "below" : "unknown"));
  w.field("position", l.position);
  w.field("position_continuous", l.continuous_position, 3);
  w.field("residual", l.residual, 3);
  rect(w, "bounds", l.bounds);
  point(w, "left", l.left);
  point(w, "right", l.right);
  rect(w, "original_bounds", l.original_bounds);
  point(w, "original_left", l.original_left);
  point(w, "original_right", l.original_right);
  ids(w, "noteheads", l.noteheads);
  w.key("confidence");
  if (l.evidence == LedgerEvidence::kManual) w.null();
  else w.value(l.confidence, 3);
  w.field("status", std::string(toString(l.status)));
  w.field("provenance", l.evidence == LedgerEvidence::kManual ? "manual" : "automatic");
  w.field("evidence", std::string(toString(l.evidence)));
  w.field("user_edited", l.user_edited);
  w.field("verified", l.verified);
  w.field("verification", l.verified ? "verified" : "unverified");
  strings(w, "warnings", l.warnings);
  w.endObject();
}

}  // namespace

std::string recognizedLedgerLinesToJson(const ExtendedStaffGeometry& g, int indent) {
  JsonWriter w(indent);
  w.beginObject();
  header(w, "navasync.ledger_lines/1", g.page_index);
  w.field("ledger_line_count", static_cast<std::uint64_t>(g.ledger_lines.size()));
  w.key("ledger_lines").beginArray();
  for (const auto& l : g.ledger_lines) writeLedger(w, l);
  w.endArray();
  w.endObject();
  return w.str();
}

std::string ledgerLineAssociationsToJson(const SymbolGraph& graph, const ExtendedStaffGeometry& g, int indent) {
  JsonWriter w(indent);
  w.beginObject();
  header(w, "navasync.ledger_line_associations/1", g.page_index);
  w.key("associations").beginArray();
  for (const auto& r : graph.relationships()) {
    if (r.kind != RelationshipKind::kLedgerLineNotehead) continue;
    w.beginObject();
    w.field("ledger_line", r.from.str()).field("notehead", r.to.str());
    const auto* l = g.ledgerLine(r.from);
    const auto* n = g.notehead(r.to);
    if (l) w.field("ledger_position", l->position);
    if (n) w.field("notehead_position", n->position);
    bool required = false;
    if (n) {
      for (const auto& rl : n->required_ledgers) required = required || (rl.ledger && *rl.ledger == r.from);
    }
    w.field("required", required);
    w.field("confidence", r.confidence, 3);
    w.field("provenance", r.manual ? "manual" : "automatic");
    w.field("ambiguous", r.ambiguous);
    w.endObject();
  }
  w.endArray();
  w.key("noteheads").beginArray();
  for (const auto& n : g.noteheads) {
    if (n.required_ledgers.empty() && n.ledger_lines.empty()) continue;
    w.beginObject();
    w.field("notehead", n.notehead.str());
    staffOrNull(w, "staff_index", n.staff_index);
    w.field("position", n.position);
    ids(w, "ledger_lines", n.ledger_lines);
    w.key("required_ledgers").beginArray();
    for (const auto& rl : n.required_ledgers) {
      w.beginObject();
      w.field("position", rl.position);
      w.field("evidence", std::string(toString(rl.evidence)));
      w.field("physically_observed", rl.evidence != LedgerEvidence::kInferred);
      w.key("ledger_line");
      if (rl.ledger) w.value(rl.ledger->str());
      else w.null();
      w.endObject();
    }
    w.endArray();
    w.endObject();
  }
  w.endArray();
  w.endObject();
  return w.str();
}

std::string extendedStaffGeometryToJson(const ExtendedStaffGeometry& g, int indent) {
  JsonWriter w(indent);
  w.beginObject();
  header(w, "navasync.extended_staff_geometry/1", g.page_index);
  w.key("staves").beginArray();
  for (const auto& s : g.staves) {
    w.beginObject();
    w.field("staff_index", s.staff_index).field("system_index", s.system_index);
    w.field("interline", s.interline, 3).field("line_thickness", s.line_thickness, 3);
    w.field("min_position", s.min_position).field("max_position", s.max_position);
    w.key("observed_ledger_positions").beginArray();
    for (int p : s.observed_ledger_positions) w.value(p);
    w.endArray();
    w.key("inferred_ledger_positions").beginArray();
    for (int p : s.inferred_ledger_positions) w.value(p);
    w.endArray();
    w.field("notehead_count", s.notehead_count).field("ambiguous_noteheads", s.ambiguous_noteheads);
    w.endObject();
  }
  w.endArray();
  w.key("noteheads").beginArray();
  for (const auto& n : g.noteheads) {
    w.beginObject();
    w.field("notehead", n.notehead.str());
    staffOrNull(w, "system_index", n.system_index);
    staffOrNull(w, "staff_index", n.staff_index);
    w.field("staff_assignment", std::string(toString(n.assignment)));
    point(w, "center", n.center);
    point(w, "original_center", n.original_center);
    w.field("position_continuous", n.continuous_position, 3);
    w.field("position", n.position);
    w.field("residual", n.residual, 3);
    w.field("uncertainty", n.uncertainty, 3);
    w.field("reference", n.reference);
    w.key("reference_ledger");
    if (n.reference_ledger) w.value(n.reference_ledger->str());
    else w.null();
    w.key("required_ledgers").beginArray();
    for (const auto& rl : n.required_ledgers) {
      w.beginObject();
      w.field("position", rl.position);
      w.field("y", rl.y, 2);
      w.field("evidence", std::string(toString(rl.evidence)));
      w.key("ledger_line");
      if (rl.ledger) w.value(rl.ledger->str());
      else w.null();
      w.endObject();
    }
    w.endArray();
    ids(w, "ledger_lines", n.ledger_lines);
    strings(w, "warnings", n.warnings);
    w.endObject();
  }
  w.endArray();
  strings(w, "warnings", g.warnings);
  w.endObject();
  return w.str();
}

std::string staffAssignmentReportToJson(const ExtendedStaffGeometry& g, int indent) {
  JsonWriter w(indent);
  w.beginObject();
  header(w, "navasync.staff_assignment/1", g.page_index);
  std::map<std::string, int> counts;
  for (const auto& n : g.noteheads) ++counts[std::string(toString(n.assignment))];
  w.key("counts").beginObject();
  for (const auto& [k, v] : counts) w.field(k, v);
  w.endObject();
  w.key("noteheads").beginArray();
  for (const auto& n : g.noteheads) {
    w.beginObject();
    w.field("notehead", n.notehead.str());
    staffOrNull(w, "staff_index", n.staff_index);
    staffOrNull(w, "recognized_staff_index", n.graph_staff_index);
    staffOrNull(w, "system_index", n.system_index);
    w.field("status", std::string(toString(n.assignment)));
    w.key("candidates").beginArray();
    for (const auto& c : n.candidates) {
      w.beginObject();
      w.field("staff_index", c.staff_index);
      w.field("score", c.score, 3);
      w.field("position", c.position);
      w.field("position_continuous", c.continuous_position, 3);
      w.field("ledgers_required", c.ledgers_required).field("ledgers_found", c.ledgers_found);
      w.field("stem_support", c.stem_support);
      w.endObject();
    }
    w.endArray();
    w.endObject();
  }
  w.endArray();
  w.endObject();
  return w.str();
}

std::string ledgerLineReportToJson(const ExtendedStaffGeometry& g, const LedgerLineDetectionResult* d, int indent) {
  JsonWriter w(indent);
  w.beginObject();
  header(w, "navasync.ledger_line_report/1", g.page_index);
  std::map<std::string, int> evidence, status, positions;
  int verified = 0, unassociated = 0, warned = 0;
  for (const auto& l : g.ledger_lines) {
    ++evidence[std::string(toString(l.evidence))];
    ++status[std::string(toString(l.status))];
    ++positions[std::to_string(l.position)];
    verified += l.verified ? 1 : 0;
    unassociated += l.noteheads.empty() ? 1 : 0;
    warned += l.warnings.empty() ? 0 : 1;
  }
  w.field("ledger_line_count", static_cast<std::uint64_t>(g.ledger_lines.size()));
  w.key("by_evidence").beginObject();
  for (const auto& [k, v] : evidence) w.field(k, v);
  w.endObject();
  w.key("by_status").beginObject();
  for (const auto& [k, v] : status) w.field(k, v);
  w.endObject();
  w.key("by_position").beginObject();
  for (const auto& [k, v] : positions) w.field(k, v);
  w.endObject();
  w.field("verified", verified).field("without_notehead", unassociated).field("with_warnings", warned);
  int needing = 0, inferredOnly = 0, inferredPositions = 0, ambiguous = 0;
  for (const auto& n : g.noteheads) {
    if (!n.required_ledgers.empty()) ++needing;
    int inf = 0;
    for (const auto& rl : n.required_ledgers) inf += rl.evidence == LedgerEvidence::kInferred ? 1 : 0;
    inferredPositions += inf;
    if (inf > 0) ++inferredOnly;
    if (n.assignment == StaffAssignmentStatus::kAmbiguous) ++ambiguous;
  }
  w.key("noteheads").beginObject();
  w.field("total", static_cast<std::uint64_t>(g.noteheads.size()));
  w.field("outside_staff_needing_ledgers", needing);
  w.field("with_missing_ledger_evidence", inferredOnly);
  w.field("inferred_ledger_positions", inferredPositions);
  w.field("ambiguous_staff_assignment", ambiguous);
  w.endObject();
  w.key("detection");
  if (!d) {
    w.null();
  } else {
    w.beginObject();
    w.field("elapsed_ms", d->elapsed_ms, 1);
    w.field("candidates", static_cast<std::uint64_t>(d->candidates.size()));
    w.field("detected", static_cast<std::uint64_t>(d->ledger_lines.size()));
    std::map<std::string, int> reasons;
    for (const auto& c : d->candidates) {
      if (!c.accepted) ++reasons[c.rejection];
    }
    w.key("rejections").beginObject();
    for (const auto& [k, v] : reasons) w.field(k, v);
    w.endObject();
    w.key("staff_reassignments").beginArray();
    for (const auto& r : d->reassignments) {
      w.beginObject().field("notehead", r.notehead.str()).field("from", r.from_staff).field("to", r.to_staff).endObject();
    }
    w.endArray();
    w.key("rejected_candidates").beginArray();
    for (const auto& c : d->candidates) {
      if (c.accepted) continue;
      w.beginObject();
      rect(w, "bounds", c.bounds);
      w.field("staff_index", c.staff_index).field("position", c.position);
      w.field("position_continuous", c.continuous_position, 3);
      w.field("thickness", c.thickness, 2).field("length", c.length, 3).field("slope", c.slope, 4);
      w.field("rejection", c.rejection);
      w.endObject();
    }
    w.endArray();
    strings(w, "warnings", d->warnings);
    w.endObject();
  }
  strings(w, "warnings", g.warnings);
  w.endObject();
  return w.str();
}

}  // namespace navasync
