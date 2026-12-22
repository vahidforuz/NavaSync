#include "navasync/correction/correction_persistence.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <tuple>

#include "navasync/correction/correction_json.hpp"
#include "navasync/correction/manual_symbols.hpp"
#include "navasync/io/json_reader.hpp"
#include "navasync/io/json_writer.hpp"
#include "navasync/recognition/recognition_input.hpp"

namespace navasync {

void writeSymbolJson(JsonWriter& w, const MusicalSymbol& s);

namespace {

bool sameSymbol(const MusicalSymbol& a, const MusicalSymbol& b) {
  return a.type == b.type && a.subtype == b.subtype && a.bounds == b.bounds && a.staff_index == b.staff_index &&
         a.verified == b.verified && a.user_edited == b.user_edited && a.origin == b.origin &&
         a.attributes == b.attributes;
}

struct RelLess {
  bool operator()(const SymbolRelationship& a, const SymbolRelationship& b) const {
    return std::tie(a.from, a.to, a.kind) < std::tie(b.from, b.to, b.kind);
  }
};
using RelSet = std::set<SymbolRelationship, RelLess>;

RelSet relationSet(const SymbolGraph& g) {
  RelSet out;
  for (const auto& r : g.relationships()) out.insert(r);
  return out;
}

}  // namespace

CorrectionSet exportCorrections(const CorrectionEditor& editor) {
  CorrectionSet set;
  const SymbolGraph& autoG = editor.automatic();
  const SymbolGraph& cur = editor.graph();
  for (const auto& s : cur.symbols()) {
    const MusicalSymbol* a = autoG.find(s.id);
    if (!a) set.added.push_back(s);
    else if (!sameSymbol(*a, s)) set.modified.push_back({*a, s});
  }
  for (const auto& a : autoG.symbols()) {
    if (!cur.find(a.id)) set.deleted.push_back(a);
  }
  const auto before = relationSet(autoG), after = relationSet(cur);
  for (const auto& r : after) {
    const auto it = before.find(r);
    // New, or an automatic relationship the user confirmed (re-created or
    // resolved from an ambiguous one): the manual version is recorded.
    if (it == before.end() || (r.manual && (!it->manual || it->ambiguous != r.ambiguous))) {
      set.relationships_added.push_back(r);
    }
  }
  for (const auto& r : before) {
    if (!after.contains(r)) set.relationships_removed.push_back(r);
  }
  // Automatic symbols the relationship changes refer to (unchanged ones;
  // modified and deleted ones are matched through their own entries).
  std::set<SymbolId> listed;
  for (const auto& m : set.modified) listed.insert(m.before.id);
  for (const auto& d : set.deleted) listed.insert(d.id);
  for (const auto* rels : {&set.relationships_added, &set.relationships_removed}) {
    for (const auto& r : *rels) {
      for (const SymbolId& id : {r.from, r.to}) {
        const MusicalSymbol* a = autoG.find(id);
        if (a && listed.insert(id).second) set.anchors.push_back(*a);
      }
    }
  }
  set.history = editor.earlierHistory();
  for (const auto& t : editor.history()) set.history.emplace_back(t.label, t.time_ms);
  return set;
}

// --- JSON ------------------------------------------------------------------------------

namespace {

void writeRelationships(JsonWriter& w, std::string_view key, const std::vector<SymbolRelationship>& rels) {
  w.key(key).beginArray();
  for (const auto& r : rels) {
    w.beginObject();
    w.field("from", r.from.str()).field("to", r.to.str()).field("kind", std::string(toString(r.kind)));
    w.field("confidence", r.confidence, 3).field("ambiguous", r.ambiguous).field("manual", r.manual);
    w.endObject();
  }
  w.endArray();
}

void writeSymbols(JsonWriter& w, std::string_view key, const std::vector<MusicalSymbol>& symbols) {
  w.key(key).beginArray();
  for (const auto& s : symbols) writeSymbolJson(w, s);
  w.endArray();
}

Result<cv::Rect> rectOf(const JsonValue& v) {
  if (!v.isObject()) return makeError(ErrorCode::kInvalidArgument, "a rectangle is missing");
  return cv::Rect(v["x"].asInt(), v["y"].asInt(), v["width"].asInt(), v["height"].asInt());
}

Point pointOf(const JsonValue& v) {
  const auto& xy = v.items();
  return xy.size() == 2 ? Point(xy[0].asNumber(), xy[1].asNumber()) : Point();
}

Result<MusicalSymbol> symbolOf(const JsonValue& v) {
  MusicalSymbol s;
  auto id = SymbolId::parse(v["id"].asString());
  if (!id) return makeError(ErrorCode::kInvalidArgument, "a stored symbol has an invalid id");
  s.id = *id;
  if (!parseSymbolType(v["type"].asString(), s.type) || s.type != id->type) {
    return makeError(ErrorCode::kInvalidArgument, "stored symbol " + id->str() + " has an invalid type");
  }
  s.subtype = v["subtype"].asString();
  const std::string status = v["status"].asString("recognized");
  s.status = status == "ambiguous"    ? RecognitionStatus::kAmbiguous
             : status == "unresolved" ? RecognitionStatus::kUnresolved
                                      : RecognitionStatus::kRecognized;
  s.page_index = static_cast<std::size_t>(std::max(0, v["page_index"].asInt()));
  s.staff_index = v["staff_index"].isNumber() ? v["staff_index"].asInt(-1) : -1;
  s.confidence = v["confidence"].asNumber(0.0);
  auto b = rectOf(v["bounds"]);
  if (!b) return b.error();
  s.bounds = *b;
  s.center = pointOf(v["center"]);
  auto ob = rectOf(v["original_bounds"]);
  if (!ob) return ob.error();
  s.original_bounds = *ob;
  s.original_center = pointOf(v["original_center"]);
  for (const auto& a : v["alternatives"].items()) {
    s.alternatives.push_back({a["label"].asString(), a["confidence"].asNumber()});
  }
  for (const auto& [k, x] : v["attributes"].members()) s.attributes.emplace_back(k, x.asNumber());
  s.user_edited = v["user_edited"].asBool(false);
  if (!parseSymbolOrigin(v["origin"].asString("automatic"), s.origin)) {
    return makeError(ErrorCode::kInvalidArgument, "stored symbol " + id->str() + " has an invalid origin");
  }
  s.verified = v["verified"].asBool(false);
  return s;
}

Status readSymbols(const JsonValue& v, std::vector<MusicalSymbol>& out) {
  for (const auto& x : v.items()) {
    auto s = symbolOf(x);
    if (!s) return s.error();
    out.push_back(std::move(*s));
  }
  return okStatus();
}

Status readRelationships(const JsonValue& v, std::vector<SymbolRelationship>& out) {
  for (const auto& x : v.items()) {
    auto from = SymbolId::parse(x["from"].asString());
    auto to = SymbolId::parse(x["to"].asString());
    SymbolRelationship r;
    if (!from || !to || !parseRelationshipKind(x["kind"].asString(), r.kind)) {
      return makeError(ErrorCode::kInvalidArgument, "a stored relationship is invalid");
    }
    r.from = *from;
    r.to = *to;
    r.confidence = x["confidence"].asNumber(1.0);
    r.ambiguous = x["ambiguous"].asBool(false);
    // Sets written before step 11 have no flag: every added relationship
    // was the user's.
    r.manual = x["manual"].asBool(true);
    out.push_back(r);
  }
  return okStatus();
}

}  // namespace

std::string correctionSetToJson(const CorrectionSet& set, int indent) {
  JsonWriter w(indent);
  w.beginObject();
  w.field("format", "navasync.correction_set/1");
  w.field("version", CorrectionSet::kVersion);
  w.field("coordinates", "Symbols keep processed (deskewed) and original-page geometry; "
                         "reconciliation matches them through the original page.");
  w.key("counts").beginObject();
  w.field("added", static_cast<std::uint64_t>(set.added.size()));
  w.field("modified", static_cast<std::uint64_t>(set.modified.size()));
  w.field("deleted", static_cast<std::uint64_t>(set.deleted.size()));
  w.field("relationships_added", static_cast<std::uint64_t>(set.relationships_added.size()));
  w.field("relationships_removed", static_cast<std::uint64_t>(set.relationships_removed.size()));
  w.endObject();
  w.field("empty", set.empty());
  writeSymbols(w, "added", set.added);
  w.key("modified").beginArray();
  for (const auto& m : set.modified) {
    w.beginObject();
    w.key("before");
    writeSymbolJson(w, m.before);
    w.key("after");
    writeSymbolJson(w, m.after);
    w.endObject();
  }
  w.endArray();
  writeSymbols(w, "deleted", set.deleted);
  writeSymbols(w, "anchors", set.anchors);
  writeRelationships(w, "relationships_added", set.relationships_added);
  writeRelationships(w, "relationships_removed", set.relationships_removed);
  w.key("history").beginArray();
  for (const auto& [label, t] : set.history) {
    w.beginObject().field("label", label).field("time_ms", static_cast<std::int64_t>(t)).endObject();
  }
  w.endArray();
  w.endObject();
  return w.str();
}

Result<CorrectionSet> parseCorrectionSet(std::string_view json) {
  auto parsed = parseJson(json);
  if (!parsed) return parsed.error();
  const JsonValue& v = *parsed;
  if (v["format"].asString() != "navasync.correction_set/1") {
    return makeError(ErrorCode::kInvalidArgument, "not a MaestroVision correction set");
  }
  const int version = v["version"].asInt(0);
  if (version < 1 || version > CorrectionSet::kVersion) {
    return makeError(ErrorCode::kUnsupportedFormat, "unsupported correction set version " + std::to_string(version));
  }
  CorrectionSet set;
  if (auto st = readSymbols(v["added"], set.added); !st) return st.error();
  for (const auto& m : v["modified"].items()) {
    auto before = symbolOf(m["before"]);
    if (!before) return before.error();
    auto after = symbolOf(m["after"]);
    if (!after) return after.error();
    set.modified.push_back({std::move(*before), std::move(*after)});
  }
  if (auto st = readSymbols(v["deleted"], set.deleted); !st) return st.error();
  if (auto st = readSymbols(v["anchors"], set.anchors); !st) return st.error();
  if (auto st = readRelationships(v["relationships_added"], set.relationships_added); !st) return st.error();
  if (auto st = readRelationships(v["relationships_removed"], set.relationships_removed); !st) return st.error();
  for (const auto& h : v["history"].items()) {
    set.history.emplace_back(h["label"].asString(), static_cast<std::int64_t>(h["time_ms"].asNumber()));
  }
  return set;
}

// --- reconciliation --------------------------------------------------------------------

namespace {

double iou(const cv::Rect& a, const cv::Rect& b) {
  const double i = (a & b).area();
  return i / std::max(1.0, static_cast<double>(a.area() + b.area()) - i);
}

/// Where a stored symbol lies on the current processed page: its original
/// centre mapped through the current transform, with its processed size.
cv::Rect remappedBox(const MusicalSymbol& s, const CoordinateTransform& t) {
  const Point c = t.toTarget(s.original_center);
  return cv::Rect(static_cast<int>(std::lround(c.x - s.bounds.width / 2.0)),
                  static_cast<int>(std::lround(c.y - s.bounds.height / 2.0)), s.bounds.width, s.bounds.height);
}

GraphIssue note(std::string code, std::string message, std::vector<SymbolId> ids) {
  return GraphIssue{GraphIssue::Severity::kWarning, std::move(code), std::move(message), std::move(ids)};
}

class Reconciler {
 public:
  Reconciler(CorrectionEditor& editor, const CorrectionSet& set)
      : editor_(editor), set_(set), draft_(editor.begin("Restore corrections")), ctx_(editor.context()) {
    page_ = cv::Rect(0, 0, ctx_.transform.target_size.width, ctx_.transform.target_size.height);
  }

  ReconcileSummary run() {
    // Automatic symbols are matched one-to-one in the new result.
    for (const auto& d : set_.deleted) {
      if (auto id = match(d)) {
        if (draft_.remove(*id)) ++sum_.rejected;
      }
    }
    for (const auto& m : set_.modified) applyModified(m);
    for (const auto& a : set_.anchors) {
      if (auto id = match(a)) idMap_[a.id] = *id;
    }
    for (const auto& a : set_.added) applyAdded(a);
    for (const auto& r : set_.relationships_removed) {
      auto from = mapped(r.from), to = mapped(r.to);
      if (from && to && draft_.graph().hasRelationship(*from, *to, r.kind)) (void)draft_.unrelate(*from, *to, r.kind);
    }
    for (const auto& r : set_.relationships_added) {
      auto from = mapped(r.from), to = mapped(r.to);
      if (!from || !to) {
        sum_.review.push_back(note("review_relationship",
                                   "relationship " + r.from.str() + " → " + r.to.str() + " (" +
                                       std::string(toString(r.kind)) + ") could not be restored: " +
                                       (from ? r.to : r.from).str() + " was not found after reprocessing",
                                   {from.value_or(r.from), to.value_or(r.to)}));
        continue;
      }
      if (draft_.graph().hasRelationship(*from, *to, r.kind)) {
        // Already there; a user-confirmed relationship replaces the
        // automatic (or ambiguous) one so that it stays marked as manual.
        bool same = !r.manual;
        for (const auto& x : draft_.graph().relationshipsOf(*from)) {
          if (x.from == *from && x.to == *to && x.kind == r.kind && x.manual && x.ambiguous == r.ambiguous) same = true;
        }
        if (same) continue;
        (void)draft_.unrelate(*from, *to, r.kind);
      }
      SymbolRelationship rel = r;
      rel.from = *from;
      rel.to = *to;
      if (auto st = draft_.relate(rel, true); st) {
        ++sum_.relationships;
      } else {
        sum_.review.push_back(note("review_relationship",
                                   "relationship " + from->str() + " → " + to->str() + " could not be restored: " +
                                       st.error().message,
                                   {*from, *to}));
      }
    }
    editor_.commitBase(std::move(draft_));
    editor_.setReview(sum_.review);
    editor_.setEarlierHistory(set_.history);
    return sum_;
  }

 private:
  /// Best one-to-one match of a stored automatic symbol in the new result.
  std::optional<SymbolId> match(const MusicalSymbol& stored) {
    const cv::Rect box = remappedBox(stored, ctx_.transform);
    const double side = std::max(1, std::min(box.width, box.height));
    const Point c(box.x + box.width / 2.0, box.y + box.height / 2.0);
    const MusicalSymbol* best = nullptr;
    double bestScore = 0.0;
    for (const auto& s : editor_.automatic().symbols()) {
      if (s.type != stored.type || used_.contains(s.id) || !draft_.graph().find(s.id)) continue;
      const double o = iou(s.bounds, box);
      const double d = std::hypot(s.center.x - c.x, s.center.y - c.y);
      const double score = std::max(o, d < 0.5 * side ? 0.5 - d / side : 0.0);
      if (score > 0.35 && score > bestScore) {
        bestScore = score;
        best = &s;
      }
    }
    if (!best) return std::nullopt;
    used_.insert(best->id);
    idMap_[stored.id] = best->id;
    return best->id;
  }

  std::optional<SymbolId> mapped(const SymbolId& id) const {
    if (auto it = idMap_.find(id); it != idMap_.end()) return it->second;
    return std::nullopt;
  }

  /// The user's version of a symbol placed on the current page; notes an
  /// unreliable remap.
  MusicalSymbol placed(const MusicalSymbol& stored) {
    MusicalSymbol s = stored;
    cv::Rect box = remappedBox(stored, ctx_.transform);
    const double il = interlineNear(ctx_.staves, Point(box.x + box.width / 2.0, box.y + box.height / 2.0), 20.0);
    if ((box & page_).area() < box.area()) {
      sum_.review.push_back(note("review_position",
                                 stored.id.str() + " falls outside the reprocessed page; it was moved inside — check it",
                                 {stored.id}));
      box.x = std::clamp(box.x, 0, std::max(0, page_.width - box.width));
      box.y = std::clamp(box.y, 0, std::max(0, page_.height - box.height));
    }
    const double moved = std::hypot(box.x - stored.bounds.x, box.y - stored.bounds.y);
    if (moved > 2.0 * il) {
      sum_.review.push_back(note("review_position",
                                 stored.id.str() + " moved by " + std::to_string(static_cast<int>(moved)) +
                                     " px on the processed page because the deskew changed — check its position",
                                 {stored.id}));
    }
    const BoundingBox old = s.bounds;
    placeSymbol(s, box, CoordinateSpace::kProcessed, ctx_.transform);
    remapPointAttributes(s, old);
    // The staff: the stored one if it still exists and is still the nearest
    // (or an alternative); otherwise the nearest one, for review.
    if (s.staff_index >= 0) {
      const auto a = associateStaff(ctx_.staves, s.center);
      const bool stillThere = s.staff_index < static_cast<int>(ctx_.staves.staves.size());
      const bool plausible = a.staff_index == s.staff_index ||
                             std::find(a.alternatives.begin(), a.alternatives.end(), s.staff_index) != a.alternatives.end();
      if (!stillThere || !plausible) {
        sum_.review.push_back(note("review_staff",
                                   stored.id.str() + ": staff " + std::to_string(s.staff_index) +
                                       " no longer fits after reprocessing; assigned to " +
                                       (a.staff_index < 0 ? std::string("no staff") : "staff " + std::to_string(a.staff_index)),
                                   {stored.id}));
        s.staff_index = a.staff_index;
      }
    }
    std::set<std::string> keep;
    for (const auto& [k, v] : s.attributes) {
      if (k.ends_with("_x") || k.ends_with("_y") || k == "slope" || k == "level" || k == "thickness_px") keep.insert(k);
    }
    deriveAttributes(s, ctx_.staves, keep);
    return s;
  }

  void applyModified(const CorrectionSet::Modified& m) {
    if (auto id = match(m.before)) {
      MusicalSymbol s = placed(m.after);
      const MusicalSymbol* cur = draft_.graph().find(*id);
      s.id = *id;
      s.confidence = cur->confidence;
      s.alternatives = cur->alternatives;
      s.origin = cur->origin;
      if (draft_.update(s)) ++sum_.modified;
      // update() sets user_edited only for real changes: keep the stored flag.
      if (MusicalSymbol x = *draft_.graph().find(*id); x.user_edited != m.after.user_edited) {
        x.user_edited = m.after.user_edited;
        (void)draft_.update(x);
      }
      if (iou(remappedBox(m.before, ctx_.transform), cur->bounds) < 0.5) {
        sum_.review.push_back(note("review_match",
                                   m.after.id.str() + " (corrected) matched the new detection " + id->str() +
                                       " only loosely — check it",
                                   {*id}));
      }
      return;
    }
    // The detection is gone: keep the user's version (it was corrected or
    // verified), flagged for review.
    MusicalSymbol s = placed(m.after);
    auto id = draft_.add(s, true, /*detected=*/true);
    if (!id) return;
    idMap_[m.after.id] = *id;
    ++sum_.kept;
    sum_.review.push_back(note("review_missing",
                               m.after.id.str() + " (corrected) is no longer detected after reprocessing; your version "
                               "is kept as " + id->str() + " — check it",
                               {*id}));
  }

  void applyAdded(const MusicalSymbol& stored) {
    MusicalSymbol s = placed(stored);
    // An automatic detection now in the user's place: the user's version
    // wins (its relationships are restored below).
    for (const auto& d : findDuplicates(draft_.graph(), s.type, s.bounds)) {
      const MusicalSymbol* x = draft_.graph().find(d);
      if (!x || x->origin != SymbolOrigin::kAutomatic || x->user_edited || x->verified || !editor_.automatic().find(d)) continue;
      if (used_.contains(d)) continue;
      if (draft_.remove(d)) ++sum_.duplicates;
    }
    // Inserted musical events have no detection to match: they keep their id.
    auto id = draft_.add(s, true, stored.origin == SymbolOrigin::kAutomatic,
                         stored.type == SymbolType::kMusicalEvent ? std::optional<SymbolId>(stored.id) : std::nullopt);
    if (!id) {
      sum_.review.push_back(note("review_missing", stored.id.str() + " could not be restored: " + id.error().message,
                                 {stored.id}));
      return;
    }
    idMap_[stored.id] = *id;
    ++sum_.added;
  }

  CorrectionEditor& editor_;
  const CorrectionSet& set_;
  CorrectionDraft draft_;
  const CorrectionContext& ctx_;
  cv::Rect page_;
  std::set<SymbolId> used_;
  std::map<SymbolId, SymbolId> idMap_;
  ReconcileSummary sum_;
};

}  // namespace

ReconcileSummary reconcileCorrections(CorrectionEditor& editor, const CorrectionSet& set) {
  return Reconciler(editor, set).run();
}

}  // namespace navasync
