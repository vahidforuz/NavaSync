#include "navasync/correction/symbol_editor.hpp"
#include "navasync/correction/inserted_systems.hpp"
#include "navasync/recognition/context/signature_corrections.hpp"

#include "navasync/recognition/accidental/accidental_recognition.hpp"
#include "navasync/recognition/barline/barline_recognition.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <utility>

namespace navasync {

std::string_view toString(CoordinateSpace space) noexcept {
  return space == CoordinateSpace::kOriginal ? "original" : "processed";
}

bool parseCoordinateSpace(std::string_view text, CoordinateSpace& space) {
  if (text == "original") space = CoordinateSpace::kOriginal;
  else if (text == "processed" || text == "deskewed") space = CoordinateSpace::kProcessed;
  else return false;
  return true;
}

void placeSymbol(MusicalSymbol& s, const BoundingBox& box, CoordinateSpace space, const CoordinateTransform& t) {
  const Point c(box.x + box.width / 2.0, box.y + box.height / 2.0);
  if (space == CoordinateSpace::kProcessed) {
    s.bounds = box;
    s.center = c;
    s.original_bounds = mapRectToSource(t, box);
    s.original_center = t.toSource(c);
    return;
  }
  const Point pc = t.toTarget(c);
  s.bounds = BoundingBox(static_cast<int>(std::lround(pc.x - box.width / 2.0)),
                         static_cast<int>(std::lround(pc.y - box.height / 2.0)), box.width, box.height);
  s.center = pc;
  s.original_bounds = box;
  s.original_center = c;
}

StaffAssociation associateStaff(const StaffDetectionResult& staves, Point p, double max_distance) {
  StaffAssociation a;
  struct Cand {
    int index;
    double distance;  // interlines from the staff's vertical extent (0 inside)
  };
  std::vector<Cand> cands;
  for (const auto& staff : staves.staves) {
    const double il = staff.interlineAt(p.x);
    if (!(il > 0)) continue;
    // Staves covering the point's column are preferred: a staff that ends
    // left of the point only counts when it is the only one around.
    const double outside_x = std::max({0.0, staff.bounds.x - p.x, p.x - (staff.bounds.x + staff.bounds.width)});
    const double top = staff.yForStep(0, p.x), bottom = staff.yForStep(8, p.x);
    const double dy = p.y < top ? top - p.y : (p.y > bottom ? p.y - bottom : 0.0);
    const double d = dy / il + (outside_x > il ? 2.0 + outside_x / il : 0.0);
    if (d <= max_distance) cands.push_back({staff.index, d});
  }
  if (cands.empty()) return a;
  std::sort(cands.begin(), cands.end(), [](const Cand& x, const Cand& y) { return x.distance < y.distance; });
  a.staff_index = cands.front().index;
  for (std::size_t i = 1; i < cands.size(); ++i) {
    if (cands[i].distance <= cands.front().distance + 1.5) a.alternatives.push_back(cands[i].index);
  }
  for (const auto& staff : staves.staves) {
    if (staff.index == a.staff_index) a.staff_step = staff.stepAt(p.y, p.x);
  }
  return a;
}

std::vector<SymbolId> findDuplicates(const SymbolGraph& graph, SymbolType type, const BoundingBox& box,
                                     const std::optional<SymbolId>& ignore) {
  std::vector<std::pair<double, SymbolId>> hits;
  const Point c(box.x + box.width / 2.0, box.y + box.height / 2.0);
  for (const auto& s : graph.symbols()) {
    if (s.type != type || (ignore && s.id == *ignore)) continue;
    const double overlap = (s.bounds & box).area();
    const double smaller = std::max(1.0, static_cast<double>(std::min(s.bounds.area(), box.area())));
    const double side = std::max(1, std::min({s.bounds.width, s.bounds.height, box.width, box.height}));
    const double dist = std::hypot(s.center.x - c.x, s.center.y - c.y);
    if (overlap / smaller > 0.3 || dist < 0.5 * side) hits.emplace_back(dist, s.id);
  }
  std::sort(hits.begin(), hits.end());
  std::vector<SymbolId> ids;
  for (const auto& h : hits) ids.push_back(h.second);
  return ids;
}

std::optional<RelationshipKind> relationshipKindFor(SymbolType from, SymbolType to) {
  if (from == SymbolType::kAccidental && to == SymbolType::kNotehead) return RelationshipKind::kAccidentalNotehead;
  if (from == SymbolType::kRepeatDot && to == SymbolType::kBarline) return RelationshipKind::kRepeatDotBarline;
  if (from == SymbolType::kLedgerLine && to == SymbolType::kNotehead) return RelationshipKind::kLedgerLineNotehead;
  if (from == SymbolType::kAugmentationDot && to == SymbolType::kNotehead) return RelationshipKind::kAugmentationDotNotehead;
  if (from == SymbolType::kAugmentationDot && to == SymbolType::kRest) return RelationshipKind::kAugmentationDotRest;
  if (to != SymbolType::kStem) return std::nullopt;
  switch (from) {
    case SymbolType::kNotehead: return RelationshipKind::kNoteheadStem;
    case SymbolType::kBeam: return RelationshipKind::kBeamStem;
    case SymbolType::kFlag: return RelationshipKind::kFlagStem;
    default: return std::nullopt;
  }
}

namespace {

GraphIssue issue(GraphIssue::Severity sev, std::string code, std::string message, std::vector<SymbolId> ids) {
  return GraphIssue{sev, std::move(code), std::move(message), std::move(ids)};
}

constexpr auto kError = GraphIssue::Severity::kError;
constexpr auto kWarning = GraphIssue::Severity::kWarning;

bool isSymbolKind(SymbolType t) {
  return t == SymbolType::kNotehead || t == SymbolType::kStem || t == SymbolType::kBeam || t == SymbolType::kFlag ||
         t == SymbolType::kClef || t == SymbolType::kRest || t == SymbolType::kAccidental || t == SymbolType::kBarline ||
         t == SymbolType::kRepeatDot || t == SymbolType::kLedgerLine || t == SymbolType::kAugmentationDot ||
         t == SymbolType::kMusicalEvent || isSignatureCorrection(t);
}

/// Identity of an issue, to tell new errors from existing ones.
std::string issueKey(const GraphIssue& i) {
  std::string k = i.code;
  for (const auto& id : i.symbols) k += " " + id.str();
  return k;
}

/// Same recognised content (everything except id, provenance and verification).
bool sameContent(const MusicalSymbol& a, const MusicalSymbol& b) {
  return a.type == b.type && a.subtype == b.subtype && a.staff_index == b.staff_index && a.bounds == b.bounds &&
         a.center == b.center && a.original_bounds == b.original_bounds && a.original_center == b.original_center &&
         a.status == b.status && a.attributes == b.attributes;
}

std::int64_t nowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
      .count();
}

}  // namespace

namespace {

/// Unresolved or implausible accidental structure (warnings).
void accidentalIssues(const SymbolGraph& graph, const MusicalSymbol& s, std::vector<GraphIssue>& out) {
  AccidentalType type = AccidentalType::kUnknown;
  if (!parseAccidentalType(s.subtype, type) || type == AccidentalType::kUnknown) {
    out.push_back(issue(kWarning, "accidental_unclassified", "accidental " + s.id.str() + " has no class", {s.id}));
  }
  std::vector<const MusicalSymbol*> heads;
  for (const auto& r : graph.relationships()) {
    if (r.kind != RelationshipKind::kAccidentalNotehead || r.from != s.id) continue;
    if (const MusicalSymbol* h = graph.find(r.to)) heads.push_back(h);
  }
  const AccidentalContext context = accidentalContextOf(s);
  if (context == AccidentalContext::kKeySignature && !heads.empty()) {
    out.push_back(issue(kWarning, "key_signature_accidental_linked",
                        "accidental " + s.id.str() + " is marked as a potential key signature accidental but is "
                        "associated with a notehead",
                        {s.id}));
  }
  if (context != AccidentalContext::kKeySignature && heads.empty()) {
    out.push_back(issue(kWarning, "accidental_without_notehead",
                        "accidental " + s.id.str() + " is not associated with a notehead", {s.id}));
  }
  if (heads.size() > 1) {
    out.push_back(issue(kWarning, "accidental_on_several_noteheads",
                        "accidental " + s.id.str() + " is associated with " + std::to_string(heads.size()) +
                            " noteheads",
                        {s.id}));
  }
  // An association the geometry no longer supports (e.g. after a head or
  // the accidental moved, or the page was reprocessed).
  AccidentalRecognitionConfig loose;
  loose.max_association_gap = 6.0;
  loose.max_association_dy = 0.9;
  const double il = std::max(4.0, s.attribute("interline", 0.0) > 0 ? s.attribute("interline") : s.bounds.height / 2.6);
  for (const MusicalSymbol* h : heads) {
    const double score =
        accidentalHeadScore(type == AccidentalType::kUnknown ? AccidentalType::kSharp : type, s.bounds, h->bounds,
                            h->center, il, loose);
    if (score <= 0.0) {
      out.push_back(issue(kWarning, "accidental_association_implausible",
                          "accidental " + s.id.str() + " is associated with " + h->id.str() +
                              ", which is not to its right at the same height — check it",
                          {s.id, h->id}));
    }
  }
}

/// Unresolved or implausible barline structure (warnings).
void barlineIssues(const SymbolGraph& graph, const MusicalSymbol& s, int staff_count, std::vector<GraphIssue>& out) {
  BarlineType type = BarlineType::kUnknown;
  if (!parseBarlineType(s.subtype, type) || type == BarlineType::kUnknown) {
    out.push_back(issue(kWarning, "barline_unclassified", "barline " + s.id.str() + " has no type", {s.id}));
  }
  const auto [first, last] = barlineStaffRange(s);
  if (first < -1 || last >= staff_count || last < first || (s.staff_index >= 0 && (s.staff_index < first || s.staff_index > last))) {
    out.push_back(issue(kWarning, "barline_invalid_staves",
                        "barline " + s.id.str() + " refers to staves " + std::to_string(first) + "–" +
                            std::to_string(last) + ", which do not match its staff",
                        {s.id}));
  }
  const auto dots = barlineDots(graph, s);
  if (type != BarlineType::kUnknown) {
    if ((barlineHasDotsLeft(type) && dots.left.empty()) || (barlineHasDotsRight(type) && dots.right.empty())) {
      out.push_back(issue(kWarning, "repeat_barline_without_dots",
                          "repeat barline " + s.id.str() + " has no repeat dots on a side that needs them", {s.id}));
    }
    if ((!barlineHasDotsLeft(type) && !dots.left.empty()) || (!barlineHasDotsRight(type) && !dots.right.empty())) {
      out.push_back(issue(kWarning, "repeat_dots_on_plain_barline",
                          "barline " + s.id.str() + " (" + s.subtype + ") has repeat dots on a side its type has none",
                          {s.id}));
    }
  }
  for (const auto& o : graph.symbols()) {
    if (o.type != SymbolType::kStem) continue;
    const double inter = (o.bounds & s.bounds).area();
    if (inter > 0.5 * std::min(o.bounds.area(), s.bounds.area())) {
      out.push_back(issue(kWarning, "barline_stem_conflict",
                          "barline " + s.id.str() + " coincides with stem " + o.id.str() + ": one of them is wrong",
                          {s.id, o.id}));
    }
  }
}

}  // namespace

std::vector<GraphIssue> validateGraph(const SymbolGraph& graph, int staff_count) {
  std::vector<GraphIssue> out;
  std::map<SymbolId, const MusicalSymbol*> byId;
  for (const auto& s : graph.symbols()) {
    if (!s.id.valid() || s.id.type != s.type) {
      out.push_back(issue(kError, "invalid_id", "symbol " + s.id.str() + " has an invalid identifier", {s.id}));
      continue;
    }
    if (!byId.emplace(s.id, &s).second) {
      out.push_back(issue(kError, "duplicate_id", "identifier " + s.id.str() + " is used twice", {s.id}));
    }
    if (s.staff_index >= staff_count || s.staff_index < -1) {
      out.push_back(issue(kError, "invalid_staff",
                          s.id.str() + " refers to staff " + std::to_string(s.staff_index) + ", which does not exist",
                          {s.id}));
    }
  }
  std::set<std::tuple<SymbolId, SymbolId, int>> seen;
  std::map<SymbolId, int> stemsOf;      // notehead/beam/flag → number of stems
  std::map<SymbolId, int> headsOfStem;  // stem → noteheads
  for (const auto& r : graph.relationships()) {
    const auto a = byId.find(r.from), b = byId.find(r.to);
    const std::string desc = r.from.str() + " → " + r.to.str();
    if (a == byId.end() || b == byId.end()) {
      out.push_back(issue(kError, "dangling_relationship", "relationship " + desc + " refers to a missing symbol",
                          {r.from, r.to}));
      continue;
    }
    if (!seen.emplace(r.from, r.to, static_cast<int>(r.kind)).second) {
      out.push_back(issue(kError, "duplicate_relationship", "relationship " + desc + " exists twice", {r.from, r.to}));
    }
    if (relationshipKindFor(a->second->type, b->second->type) != r.kind) {
      out.push_back(issue(kError, "incompatible_relationship",
                          "a " + std::string(toString(r.kind)) + " relationship cannot join " +
                              std::string(toString(a->second->type)) + " " + r.from.str() + " and " +
                              std::string(toString(b->second->type)) + " " + r.to.str(),
                          {r.from, r.to}));
    }
    if (a->second->page_index != b->second->page_index) {
      out.push_back(issue(kError, "cross_page_relationship", "relationship " + desc + " joins two pages",
                          {r.from, r.to}));
    }
    ++stemsOf[r.from];
    if (r.kind == RelationshipKind::kNoteheadStem) ++headsOfStem[r.to];
    if (r.ambiguous) {
      out.push_back(issue(kWarning, "ambiguous_relationship",
                          "relationship " + desc + " is ambiguous (another candidate scored nearly as well)",
                          {r.from, r.to}));
    }
  }
  // Unresolved structure (warnings).
  std::map<SymbolId, std::vector<SymbolId>> accidentalsOf;
  for (const auto& r : graph.relationships()) {
    if (r.kind == RelationshipKind::kAccidentalNotehead && !r.ambiguous && byId.contains(r.from) && byId.contains(r.to)) {
      accidentalsOf[r.to].push_back(r.from);
    }
  }
  for (const auto& [head, accs] : accidentalsOf) {
    if (accs.size() > 1) {
      std::vector<SymbolId> ids{head};
      ids.insert(ids.end(), accs.begin(), accs.end());
      out.push_back(issue(kWarning, "notehead_with_several_accidentals",
                          "notehead " + head.str() + " is altered by " + std::to_string(accs.size()) + " accidentals",
                          ids));
    }
  }
  for (const auto& s : graph.symbols()) {
    const int stems = stemsOf.count(s.id) ? stemsOf[s.id] : 0;
    switch (s.type) {
      case SymbolType::kNotehead:
        if ((s.subtype == "filled" || s.subtype == "half") && stems == 0) {
          out.push_back(issue(kWarning, "notehead_without_stem",
                              "notehead " + s.id.str() + " (" + s.subtype + ") has no stem", {s.id}));
        }
        break;
      case SymbolType::kStem:
        if (!headsOfStem.count(s.id)) {
          out.push_back(issue(kWarning, "stem_without_notehead", "stem " + s.id.str() + " has no notehead", {s.id}));
        }
        break;
      case SymbolType::kFlag:
        if (stems == 0) {
          out.push_back(issue(kWarning, "flag_without_stem", "flag " + s.id.str() + " is not attached to a stem",
                              {s.id}));
        } else if (stems > 1) {
          out.push_back(issue(kWarning, "flag_on_several_stems",
                              "flag " + s.id.str() + " is attached to " + std::to_string(stems) + " stems", {s.id}));
        }
        break;
      case SymbolType::kBeam: {
        const int need = s.subtype == "partial" ? 1 : 2;
        if (stems < need) {
          out.push_back(issue(kWarning, "beam_unattached",
                              "beam " + s.id.str() + " joins " + std::to_string(stems) + " stem(s), expected at least " +
                                  std::to_string(need),
                              {s.id}));
        }
        break;
      }
      case SymbolType::kAccidental: accidentalIssues(graph, s, out); break;
      case SymbolType::kBarline: barlineIssues(graph, s, staff_count, out); break;
      case SymbolType::kKeySignature:
      case SymbolType::kTimeSignature: {
        const auto check = checkSignatureCorrection(s);
        if (!check.error.empty()) out.push_back(issue(kError, "invalid_signature", check.error, {s.id}));
        if (!check.warning.empty()) out.push_back(issue(kWarning, "unsupported_signature", check.warning, {s.id}));
        // Two kept corrections of one place that disagree.
        if (s.attribute("deleted", 0) == 0) {
          for (const auto& o : graph.symbols()) {
            if (o.type != s.type || !(s.id < o.id) || o.staff_index != s.staff_index || o.attribute("deleted", 0) != 0) continue;
            const bool overlap = std::max(s.bounds.x, o.bounds.x) <= std::min(s.bounds.x + s.bounds.width, o.bounds.x + o.bounds.width);
            const bool same = s.subtype == o.subtype && s.attribute("fifths", 99) == o.attribute("fifths", 99) &&
                              s.attribute("numerator", 0) == o.attribute("numerator", 0) &&
                              s.attribute("denominator", 0) == o.attribute("denominator", 0) &&
                              s.attribute("unknown", 0) == o.attribute("unknown", 0);
            if (overlap && !same) {
              out.push_back(issue(kWarning, "conflicting_signatures",
                                  s.id.str() + " and " + o.id.str() + (s.verified && o.verified ? " (both verified)" : "") +
                                      " correct the same place with different values",
                                  {s.id, o.id}));
            }
          }
        }
        break;
      }
      case SymbolType::kRepeatDot:
        if (stems == 0) {
          out.push_back(issue(kWarning, "repeat_dot_unattached",
                              "repeat dot " + s.id.str() + " is not associated with a barline", {s.id}));
        }
        break;
      case SymbolType::kAugmentationDot:
        if (stems == 0) {
          out.push_back(issue(kWarning, "augmentation_dot_unattached",
                              "augmentation dot " + s.id.str() + " is not associated with a note or rest", {s.id}));
        }
        break;
      case SymbolType::kLedgerLine:
        // Many-to-many: a ledger line supports every notehead of a chord.
        if (stems == 0) {
          out.push_back(issue(kWarning, "ledger_line_without_notehead",
                              "ledger line " + s.id.str() + " is not associated with a notehead", {s.id}));
        }
        break;
      default: break;
    }
    // Inserted staff lines (16.9) and the events stored on them have no
    // detected staff by design: their staves are derived when read.
    if (s.staff_index < 0 && isSymbolKind(s.type) && !isInsertedSystemSymbol(s) && !isBoundToInsertedSystem(s)) {
      out.push_back(issue(kWarning, "symbol_without_staff", s.id.str() + " is not associated with a staff", {s.id}));
    }
  }
  return out;
}

// --- draft ---------------------------------------------------------------------

CorrectionDraft::CorrectionDraft(CorrectionEditor& editor, std::string label)
    : editor_(&editor), label_(std::move(label)), graph_(editor.graph_) {}

void CorrectionDraft::record(GraphChange change) {
  CorrectionEditor::applyForward(graph_, change);
  changes_.push_back(std::move(change));
}

Result<SymbolId> CorrectionDraft::add(MusicalSymbol s, bool allow_duplicate, bool detected,
                                      std::optional<SymbolId> preferred) {
  if (!isSymbolKind(s.type)) return makeError(ErrorCode::kInvalidArgument, "unsupported symbol type for addition");
  // Events inserted in the digital score have no image evidence (empty box).
  if (s.type != SymbolType::kMusicalEvent && (s.bounds.width <= 0 || s.bounds.height <= 0)) {
    return makeError(ErrorCode::kInvalidArgument, "the symbol needs a non-empty bounding box");
  }
  const int staves = static_cast<int>(editor_->context_.staves.staves.size());
  if (s.staff_index < -1 || s.staff_index >= staves) {
    return makeError(ErrorCode::kInvalidArgument, "staff " + std::to_string(s.staff_index) + " does not exist");
  }
  if (!allow_duplicate) {
    const auto dups = findDuplicates(graph_, s.type, s.bounds);
    if (!dups.empty()) {
      std::string list;
      for (const auto& d : dups) list += (list.empty() ? "" : ", ") + d.str();
      return makeError(ErrorCode::kInvalidArgument,
                       "duplicate: the new " + std::string(toString(s.type)) + " overlaps " + list);
    }
  }
  if (preferred && (preferred->type != s.type || graph_.find(*preferred))) preferred.reset();
  s.id = editor_->allocateId(s.type, preferred);
  s.page_index = editor_->context_.page_index;
  if (detected) {
    s.origin = SymbolOrigin::kAutomatic;
    s.confidence = std::clamp(s.confidence, 0.0, 1.0);
  } else {
    s.origin = SymbolOrigin::kManual;
    s.user_edited = true;
    s.confidence = 0.0;  // no recognition confidence for manual symbols
    s.alternatives.clear();
  }
  record(GraphChange{std::nullopt, s, std::nullopt, false});
  return s.id;
}

Status CorrectionDraft::update(MusicalSymbol s) {
  const MusicalSymbol* old = graph_.find(s.id);
  if (!old) return makeError(ErrorCode::kInvalidArgument, "unknown symbol " + s.id.str());
  if (s.type != old->type) {
    return makeError(ErrorCode::kInvalidArgument, "the type of " + s.id.str() + " cannot change; delete and add instead");
  }
  // Events inserted in the digital score have no image evidence (empty box).
  if (s.type != SymbolType::kMusicalEvent && (s.bounds.width <= 0 || s.bounds.height <= 0)) {
    return makeError(ErrorCode::kInvalidArgument, "the symbol needs a non-empty bounding box");
  }
  const int staves = static_cast<int>(editor_->context_.staves.staves.size());
  if (s.staff_index < -1 || s.staff_index >= staves) {
    return makeError(ErrorCode::kInvalidArgument, "staff " + std::to_string(s.staff_index) + " does not exist");
  }
  s.origin = old->origin;
  s.page_index = old->page_index;
  // Verification alone is not a modification of the recognised content.
  s.user_edited = old->user_edited || !sameContent(*old, s);
  if (s.origin == SymbolOrigin::kManual) s.confidence = 0.0;
  if (sameContent(*old, s) && s.user_edited == old->user_edited && s.verified == old->verified) {
    return okStatus();  // nothing changes
  }
  record(GraphChange{*old, s, std::nullopt, false});
  return okStatus();
}

Status CorrectionDraft::restore(const SymbolId& id) {
  const MusicalSymbol* automatic = editor_->automatic_.find(id);
  if (!automatic) {
    return makeError(ErrorCode::kInvalidArgument, id.str() + " has no automatic version (it was added manually)");
  }
  if (const MusicalSymbol* current = graph_.find(id)) {
    if (sameContent(*current, *automatic) && !current->user_edited && !current->verified) return okStatus();
    record(GraphChange{*current, *automatic, std::nullopt, false});
    return okStatus();
  }
  record(GraphChange{std::nullopt, *automatic, std::nullopt, false});
  for (const auto& r : editor_->automatic_.relationshipsOf(id)) {
    if (graph_.find(r.from) && graph_.find(r.to) && !graph_.hasRelationship(r.from, r.to, r.kind)) {
      record(GraphChange{std::nullopt, std::nullopt, r, true});
    }
  }
  return okStatus();
}

Status CorrectionDraft::remove(const SymbolId& id) {
  const MusicalSymbol* s = graph_.find(id);
  if (!s) return makeError(ErrorCode::kInvalidArgument, "unknown symbol " + id.str());
  const MusicalSymbol copy = *s;
  for (const auto& r : graph_.relationshipsOf(id)) record(GraphChange{std::nullopt, std::nullopt, r, false});
  record(GraphChange{copy, std::nullopt, std::nullopt, false});
  return okStatus();
}

Status CorrectionDraft::relate(const SymbolRelationship& r, bool replace) {
  const MusicalSymbol* a = graph_.find(r.from);
  const MusicalSymbol* b = graph_.find(r.to);
  if (!a || !b) {
    return makeError(ErrorCode::kInvalidArgument, "unknown symbol " + (a ? r.to : r.from).str());
  }
  if (relationshipKindFor(a->type, b->type) != r.kind) {
    return makeError(ErrorCode::kInvalidArgument, "a " + std::string(toString(a->type)) + " cannot be linked to a " +
                                                      std::string(toString(b->type)) + " that way");
  }
  if (a->page_index != b->page_index) {
    return makeError(ErrorCode::kInvalidArgument, "symbols of different pages cannot be linked");
  }
  if (graph_.hasRelationship(r.from, r.to, r.kind)) {
    return makeError(ErrorCode::kInvalidArgument, r.from.str() + " and " + r.to.str() + " are already linked");
  }
  // Existing relationships the new one conflicts with.
  std::vector<SymbolRelationship> conflicts;
  // Relationships the new one supersedes without asking: the ambiguous
  // alternatives of an accidental are resolved by the user's choice.
  std::vector<SymbolRelationship> superseded;
  for (const auto& x : graph_.relationships()) {
    if (x.kind != r.kind) continue;
    if (r.kind == RelationshipKind::kAccidentalNotehead) {
      // An accidental alters one notehead; a notehead has one accidental.
      if (x.from == r.from && x.ambiguous) {
        superseded.push_back(x);
      } else if (x.from == r.from || (x.to == r.to && !x.ambiguous)) {
        conflicts.push_back(x);
      }
      continue;
    }
    if (r.kind == RelationshipKind::kRepeatDotBarline && x.from == r.from) {
      conflicts.push_back(x);  // a repeat dot belongs to one barline
    } else if (r.kind == RelationshipKind::kFlagStem && (x.from == r.from || x.to == r.to)) {
      conflicts.push_back(x);  // a flag has one stem; a stem one flag symbol
    } else if (r.kind == RelationshipKind::kNoteheadStem && x.from == r.from && replace) {
      conflicts.push_back(x);  // a notehead moved to another stem
    } else if (r.kind == RelationshipKind::kBeamStem && x.to == r.to && x.from != r.from && replace) {
      // The stem joined another beam at the same level.
      const MusicalSymbol* other = graph_.find(x.from);
      if (other && other->attribute("level", 1) == a->attribute("level", 1)) conflicts.push_back(x);
    }
  }
  if (!conflicts.empty() && !replace) {
    return makeError(ErrorCode::kInvalidArgument, "conflict: " + conflicts.front().from.str() + " is already linked to " +
                                                      conflicts.front().to.str() + " (replace it?)");
  }
  for (const auto& x : conflicts) record(GraphChange{std::nullopt, std::nullopt, x, false});
  for (const auto& x : superseded) record(GraphChange{std::nullopt, std::nullopt, x, false});
  record(GraphChange{std::nullopt, std::nullopt, r, true});
  return okStatus();
}

Status CorrectionDraft::unrelate(const SymbolId& a, const SymbolId& b, std::optional<RelationshipKind> kind) {
  std::vector<SymbolRelationship> found;
  for (const auto& x : graph_.relationships()) {
    const bool ends = (x.from == a && x.to == b) || (x.from == b && x.to == a);
    if (ends && (!kind || x.kind == *kind)) found.push_back(x);
  }
  if (found.empty()) {
    return makeError(ErrorCode::kInvalidArgument, a.str() + " and " + b.str() + " are not linked");
  }
  for (const auto& x : found) record(GraphChange{std::nullopt, std::nullopt, x, false});
  return okStatus();
}

// --- editor --------------------------------------------------------------------

CorrectionEditor::CorrectionEditor(SymbolGraph automatic, CorrectionContext context)
    : automatic_(std::move(automatic)), graph_(automatic_), context_(std::move(context)) {}

CorrectionDraft CorrectionEditor::begin(std::string label) { return CorrectionDraft(*this, std::move(label)); }

SymbolId CorrectionEditor::allocateId(SymbolType type, std::optional<SymbolId> preferred) {
  const auto t = static_cast<std::size_t>(type) % 16;
  if (preferred) {
    next_manual_[t] = std::max(next_manual_[t], preferred->index);
    return *preferred;
  }
  std::uint32_t next = std::max(next_manual_[t], kManualIdBase);
  for (const auto& s : graph_.symbols()) {
    if (s.type == type && s.id.index > next) next = s.id.index;
  }
  next_manual_[t] = next + 1;
  return SymbolId{type, next + 1};
}

void CorrectionEditor::applyForward(SymbolGraph& g, const GraphChange& c) {
  if (c.relationship) {
    if (c.added) g.relate(*c.relationship);
    else g.unrelate(*c.relationship);
    return;
  }
  if (c.before && c.after) g.replace(*c.after);
  else if (c.after) g.add(*c.after);
  else if (c.before) g.erase(c.before->id);
}

void CorrectionEditor::applyBackward(SymbolGraph& g, const GraphChange& c) {
  if (c.relationship) {
    if (c.added) g.unrelate(*c.relationship);
    else g.relate(*c.relationship);
    return;
  }
  if (c.before && c.after) g.replace(*c.before);
  else if (c.after) g.erase(c.after->id);
  else if (c.before) g.add(*c.before);
}

Result<CommitResult> CorrectionEditor::commit(CorrectionDraft&& draft) {
  if (draft.editor_ != this) return makeError(ErrorCode::kInvalidArgument, "draft of another editor");
  if (draft.changes_.empty()) return makeError(ErrorCode::kInvalidArgument, "nothing to change");
  const int staves = static_cast<int>(context_.staves.staves.size());
  std::set<std::string> before;
  for (const auto& i : validateGraph(graph_, staves)) {
    if (i.severity == kError) before.insert(issueKey(i));
  }
  for (const auto& i : validateGraph(draft.graph_, staves)) {
    if (i.severity == kError && !before.count(issueKey(i))) {
      return makeError(ErrorCode::kInvalidArgument, "refused: " + i.message);
    }
  }
  CommitResult result;
  result.label = draft.label_;
  std::set<SymbolId> touched;
  for (const auto& c : draft.changes_) {
    if (c.relationship) {
      touched.insert(c.relationship->from);
      touched.insert(c.relationship->to);
      continue;
    }
    if (c.before && c.after) result.changed.push_back(c.after->id);
    else if (c.after) result.added.push_back(c.after->id);
    else if (c.before) result.removed.push_back(c.before->id);
    touched.insert(c.after ? c.after->id : c.before->id);
  }
  graph_ = std::move(draft.graph_);
  undo_.push_back(CorrectionTransaction{std::move(draft.label_), std::move(draft.changes_), nowMs()});
  redo_.clear();
  for (auto& i : validateGraph(graph_, staves)) {
    if (i.severity != kWarning) continue;
    if (std::any_of(i.symbols.begin(), i.symbols.end(), [&](const SymbolId& id) { return touched.count(id) > 0; })) {
      result.warnings.push_back(std::move(i));
    }
  }
  return result;
}

void CorrectionEditor::commitBase(CorrectionDraft&& draft) {
  if (draft.editor_ != this || draft.changes_.empty()) return;
  graph_ = std::move(draft.graph_);
}

Result<std::string> CorrectionEditor::undo() {
  if (undo_.empty()) return makeError(ErrorCode::kInvalidArgument, "nothing to undo");
  CorrectionTransaction t = std::move(undo_.back());
  undo_.pop_back();
  for (auto it = t.changes.rbegin(); it != t.changes.rend(); ++it) applyBackward(graph_, *it);
  std::string label = t.label;
  redo_.push_back(std::move(t));
  return label;
}

Result<std::string> CorrectionEditor::redo() {
  if (redo_.empty()) return makeError(ErrorCode::kInvalidArgument, "nothing to redo");
  CorrectionTransaction t = std::move(redo_.back());
  redo_.pop_back();
  for (const auto& c : t.changes) applyForward(graph_, c);
  std::string label = t.label;
  undo_.push_back(std::move(t));
  return label;
}

}  // namespace navasync
