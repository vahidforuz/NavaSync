#include "navasync/correction/correction_json.hpp"

#include <cmath>
#include <map>
#include <optional>
#include <set>

#include "navasync/correction/manual_symbols.hpp"
#include "navasync/io/json_writer.hpp"
#include "navasync/recognition/symbol_recognition.hpp"

namespace navasync {

bool parseSymbolType(std::string_view name, SymbolType& type) {
  for (int t = 1; t <= static_cast<int>(SymbolType::kLedgerLine); ++t) {
    if (toString(static_cast<SymbolType>(t)) == name) {
      type = static_cast<SymbolType>(t);
      return true;
    }
  }
  return false;
}

bool parseRelationshipKind(std::string_view name, RelationshipKind& kind) {
  for (int k = 0; k <= static_cast<int>(RelationshipKind::kClefStaff); ++k) {
    if (toString(static_cast<RelationshipKind>(k)) == name) {
      kind = static_cast<RelationshipKind>(k);
      return true;
    }
  }
  return false;
}

namespace {

Error bad(const std::string& what) { return makeError(ErrorCode::kInvalidArgument, what); }

std::optional<BoundingBox> readBox(const JsonValue& v) {
  if (!v.isObject()) return std::nullopt;
  const double w = v["width"].asNumber(-1), h = v["height"].asNumber(-1);
  if (!v["x"].isNumber() || !v["y"].isNumber() || !(w > 0) || !(h > 0)) return std::nullopt;
  return BoundingBox(static_cast<int>(std::lround(v["x"].asNumber())), static_cast<int>(std::lround(v["y"].asNumber())),
                     std::max(1, static_cast<int>(std::lround(w))), std::max(1, static_cast<int>(std::lround(h))));
}

void setAttribute(MusicalSymbol& s, const std::string& key, double value) {
  for (auto& [k, v] : s.attributes) {
    if (k == key) {
      v = value;
      return;
    }
  }
  s.attributes.emplace_back(key, value);
}

/// Attribute keys given explicitly in a request (kept as given).
std::set<std::string> explicitKeys(const JsonValue& attrs) {
  std::set<std::string> keys;
  if (attrs.isObject()) {
    for (const auto& [k, v] : attrs.members()) keys.insert(k);
  }
  return keys;
}

/// Points stored as attributes (stem ends, beam ends: keys "*_x"/"*_y")
/// follow a moved or resized box; the beam slope is recomputed.
void remapPointAttributes(MusicalSymbol& s, const BoundingBox& from, const std::set<std::string>& keep) {
  const BoundingBox& to = s.bounds;
  auto mapX = [&](double x) { return from.width > 0 ? to.x + (x - from.x) * to.width / static_cast<double>(from.width) : to.x; };
  auto mapY = [&](double y) {
    return from.height > 0 ? to.y + (y - from.y) * to.height / static_cast<double>(from.height) : to.y;
  };
  for (auto& [k, v] : s.attributes) {
    if (keep.contains(k) || k.size() < 3) continue;
    const std::string_view tail(k.data() + k.size() - 2, 2);
    if (tail == "_x") v = mapX(v);
    else if (tail == "_y") v = mapY(v);
  }
  if (s.type == SymbolType::kBeam && !keep.contains("slope")) {
    const double dx = s.attribute("right_x") - s.attribute("left_x");
    if (std::abs(dx) > 0) setAttribute(s, "slope", (s.attribute("right_y") - s.attribute("left_y")) / dx);
  }
}

/// Reads "staff_index": absent or "auto" → nearest staff; null → none.
Status readStaff(const JsonValue* v, MusicalSymbol& s, const CorrectionContext& ctx, bool absent_is_auto) {
  if ((!v && absent_is_auto) || (v && v->isString() && v->asString() == "auto")) {
    s.staff_index = associateStaff(ctx.staves, s.center).staff_index;
  } else if (v && v->isNull()) {
    s.staff_index = -1;
  } else if (v && v->isNumber()) {
    s.staff_index = v->asInt(-1);
  } else if (v) {
    return bad("staff_index must be a number, null or \"auto\"");
  }
  return okStatus();
}

Status readAttributes(const JsonValue& v, MusicalSymbol& s) {
  if (v.isNull()) return okStatus();
  if (!v.isObject()) return bad("attributes must be an object of numbers");
  for (const auto& [k, x] : v.members()) {
    if (x.isNumber()) setAttribute(s, k, x.asNumber());
    else if (x.isBool()) setAttribute(s, k, x.asBool() ? 1.0 : 0.0);
    else return bad("attribute '" + k + "' must be a number");
  }
  return okStatus();
}

}  // namespace

Result<CommitResult> applyEditRequest(CorrectionEditor& editor, std::string_view request_json) {
  auto parsed = parseJson(request_json);
  if (!parsed) return parsed.error();
  const JsonValue& req = *parsed;
  if (!req.isObject()) return bad("the edit request must be a JSON object");
  const auto& ops = req["operations"];
  if (!ops.isArray() || ops.items().empty()) return bad("the edit request has no operations");
  const CorrectionContext& ctx = editor.context();
  CorrectionDraft draft = editor.begin(req["label"].asString("Correction"));
  std::vector<SymbolId> added;

  auto idOf = [&](const JsonValue& v, const char* what) -> Result<SymbolId> {
    const std::string text = v.asString();
    if (text.size() > 1 && text[0] == '$') {
      const int k = std::atoi(text.c_str() + 1);
      if (k < 0 || k >= static_cast<int>(added.size())) return bad(std::string("unknown placeholder ") + text);
      return added[static_cast<std::size_t>(k)];
    }
    auto id = SymbolId::parse(text);
    if (!id) return bad(std::string("missing or malformed ") + what + " id '" + text + "'");
    return *id;
  };
  auto spaceOf = [&](const JsonValue& op) -> Result<CoordinateSpace> {
    CoordinateSpace sp = CoordinateSpace::kProcessed;
    if (op.has("space") && !parseCoordinateSpace(op["space"].asString(), sp)) {
      return bad("space must be \"original\" or \"processed\"");
    }
    return sp;
  };

  for (const auto& op : ops.items()) {
    const std::string kind = op["op"].asString();
    if (kind == "add") {
      MusicalSymbol s;
      if (!parseSymbolType(op["type"].asString(), s.type)) return bad("unknown symbol type '" + op["type"].asString() + "'");
      s.subtype = op["subtype"].asString();
      const auto box = readBox(op["bounds"]);
      if (!box) return bad("add: bounds {x, y, width, height} with a positive size are required");
      auto sp = spaceOf(op);
      if (!sp) return sp.error();
      placeSymbol(s, *box, *sp, ctx.transform);
      if (auto st = readStaff(op.find("staff_index"), s, ctx, true); !st) return st.error();
      if (auto st = readAttributes(op["attributes"], s); !st) return st.error();
      deriveAttributes(s, ctx.staves, explicitKeys(op["attributes"]));
      s.verified = op["verified"].asBool(false);
      const bool detected = op["detected"].asBool(false);
      if (detected) s.confidence = op["confidence"].asNumber(0.0);
      auto id = draft.add(std::move(s), op["allow_duplicate"].asBool(false), detected);
      if (!id) return id.error();
      added.push_back(*id);
    } else if (kind == "update") {
      auto id = idOf(op["id"], "symbol");
      if (!id) return id.error();
      const MusicalSymbol* cur = draft.graph().find(*id);
      if (!cur) return bad("unknown symbol " + id->str());
      MusicalSymbol s = *cur;
      if (op.has("subtype")) s.subtype = op["subtype"].asString();
      bool moved = false;
      if (op.has("bounds")) {
        const auto box = readBox(op["bounds"]);
        if (!box) return bad("update: bounds need a positive size");
        auto sp = spaceOf(op);
        if (!sp) return sp.error();
        const BoundingBox before = s.bounds;
        placeSymbol(s, *box, *sp, ctx.transform);
        moved = true;
        remapPointAttributes(s, before, explicitKeys(op["attributes"]));
      }
      if (auto st = readStaff(op.find("staff_index"), s, ctx, false); !st) return st.error();
      if (auto st = readAttributes(op["attributes"], s); !st) return st.error();
      if (moved || op.has("staff_index") || op.has("subtype")) deriveAttributes(s, ctx.staves, explicitKeys(op["attributes"]));
      if (op.has("verified")) s.verified = op["verified"].asBool();
      if (auto st = draft.update(std::move(s)); !st) return st.error();
    } else if (kind == "reset") {
      auto id = idOf(op["id"], "symbol");
      if (!id) return id.error();
      if (auto st = draft.restore(*id); !st) return st.error();
    } else if (kind == "delete") {
      auto id = idOf(op["id"], "symbol");
      if (!id) return id.error();
      if (auto st = draft.remove(*id); !st) return st.error();
    } else if (kind == "relate") {
      auto from = idOf(op["from"], "from");
      if (!from) return from.error();
      auto to = idOf(op["to"], "to");
      if (!to) return to.error();
      SymbolRelationship r{*from, *to, RelationshipKind::kNoteheadStem, 1.0, false};
      if (op.has("kind")) {
        if (!parseRelationshipKind(op["kind"].asString(), r.kind)) return bad("unknown relationship kind");
      } else {
        const auto k = relationshipKindFor(from->type, to->type);
        if (!k) {
          return bad("a " + std::string(toString(from->type)) + " cannot be linked to a " +
                     std::string(toString(to->type)));
        }
        r.kind = *k;
      }
      if (auto st = draft.relate(r, op["replace"].asBool(false)); !st) return st.error();
    } else if (kind == "resolve") {
      // Keeps one of the ambiguous relationships of `from`: the other
      // ambiguous candidates of that kind are removed, the kept one becomes
      // unambiguous (created if missing).
      auto from = idOf(op["from"], "from");
      if (!from) return from.error();
      auto to = idOf(op["to"], "to");
      if (!to) return to.error();
      RelationshipKind rk{};
      if (op.has("kind")) {
        if (!parseRelationshipKind(op["kind"].asString(), rk)) return bad("unknown relationship kind");
      } else if (auto k = relationshipKindFor(from->type, to->type)) {
        rk = *k;
      } else {
        return bad("a " + std::string(toString(from->type)) + " cannot be linked to a " + std::string(toString(to->type)));
      }
      for (const auto& r : draft.graph().relationshipsOf(*from)) {
        if (r.from == *from && r.kind == rk && (r.ambiguous || r.to == *to)) {
          if (auto st = draft.unrelate(r.from, r.to, rk); !st) return st.error();
        }
      }
      if (auto st = draft.relate({*from, *to, rk, 1.0, false}); !st) return st.error();
    } else if (kind == "unrelate") {
      auto a = idOf(op.has("a") ? op["a"] : op["from"], "first");
      if (!a) return a.error();
      auto b = idOf(op.has("b") ? op["b"] : op["to"], "second");
      if (!b) return b.error();
      std::optional<RelationshipKind> k;
      if (op.has("kind")) {
        RelationshipKind rk{};
        if (!parseRelationshipKind(op["kind"].asString(), rk)) return bad("unknown relationship kind");
        k = rk;
      }
      if (auto st = draft.unrelate(*a, *b, k); !st) return st.error();
    } else {
      return bad("unknown operation '" + kind + "'");
    }
  }
  if (draft.empty()) return bad("nothing to change");
  return editor.commit(std::move(draft));
}

namespace {

void writeIds(JsonWriter& w, std::string_view key, const std::vector<SymbolId>& ids) {
  w.key(key).beginArray();
  for (const auto& id : ids) w.value(id.str());
  w.endArray();
}

void writeIssues(JsonWriter& w, const std::vector<GraphIssue>& issues) {
  w.beginArray();
  for (const auto& i : issues) {
    w.beginObject();
    w.field("severity", i.severity == GraphIssue::Severity::kError ? "error" : "warning");
    w.field("code", i.code);
    w.field("message", i.message);
    writeIds(w, "symbols", i.symbols);
    w.endObject();
  }
  w.endArray();
}

}  // namespace

std::string commitResultToJson(const CommitResult& r) {
  JsonWriter w(0);
  w.beginObject();
  w.field("format", "navasync.edit_result/1");
  w.field("label", r.label);
  writeIds(w, "added", r.added);
  writeIds(w, "changed", r.changed);
  writeIds(w, "removed", r.removed);
  w.key("warnings");
  writeIssues(w, r.warnings);
  w.endObject();
  return w.str();
}

std::string graphIssuesToJson(const std::vector<GraphIssue>& issues) {
  JsonWriter w(0);
  writeIssues(w, issues);
  return w.str();
}

std::string correctionStatusToJson(const CorrectionEditor& e) {
  JsonWriter w(2);
  w.beginObject();
  w.field("format", "navasync.corrections/1");
  w.field("page_index", static_cast<std::uint64_t>(e.context().page_index));
  w.field("can_undo", e.canUndo());
  w.field("undo_label", e.undoLabel());
  w.field("can_redo", e.canRedo());
  w.field("redo_label", e.redoLabel());
  w.key("history").beginArray();
  for (const auto& t : e.history()) {
    w.beginObject().field("label", t.label).field("time_ms", static_cast<std::int64_t>(t.time_ms));
    w.field("changes", static_cast<std::uint64_t>(t.changes.size())).endObject();
  }
  w.endArray();
  int manual = 0, modified = 0, verified = 0;
  for (const auto& s : e.graph().symbols()) {
    if (s.origin == SymbolOrigin::kManual) ++manual;
    else if (s.user_edited) ++modified;
    if (s.verified) ++verified;
  }
  int deleted = 0;
  for (const auto& s : e.automatic().symbols()) {
    if (!e.graph().find(s.id)) ++deleted;
  }
  w.key("summary").beginObject();
  w.field("manual", manual).field("modified", modified).field("verified", verified).field("deleted_automatic", deleted);
  w.endObject();
  w.key("issues");
  writeIssues(w, validateGraph(e.graph(), static_cast<int>(e.context().staves.staves.size())));
  w.endObject();
  return w.str();
}

std::string proposalToJson(const SymbolProposal& p) {
  JsonWriter w(0);
  w.beginObject();
  w.field("format", "navasync.proposal/1");
  w.field("method", p.method);
  w.field("message", p.message);
  w.field("detector_confidence", p.detector_confidence, 3);
  w.key("symbol");
  writeSymbolJson(w, p.symbol);
  w.key("staff_alternatives").beginArray();
  for (int s : p.staff.alternatives) w.value(s);
  w.endArray();
  writeIds(w, "duplicates", p.duplicates);
  w.key("links").beginArray();
  for (const auto& l : p.links) {
    w.beginObject();
    w.field("from", l.new_is_from ? std::string("$new") : l.other.str());
    w.field("to", l.new_is_from ? l.other.str() : std::string("$new"));
    w.field("kind", std::string(toString(l.kind)));
    w.field("reason", l.reason);
    w.endObject();
  }
  w.endArray();
  w.endObject();
  return w.str();
}

std::string linkSuggestionsToJson(const LinkSuggestions& sg) {
  JsonWriter w(0);
  w.beginObject();
  w.field("format", "navasync.link_suggestions/1");
  w.field("id", sg.id.str());
  w.field("staff_index", sg.staff.staff_index);
  w.key("staff_alternatives").beginArray();
  for (int a : sg.staff.alternatives) w.value(a);
  w.endArray();
  w.key("links").beginArray();
  for (const auto& l : sg.links) {
    w.beginObject();
    w.field("from", l.new_is_from ? sg.id.str() : l.other.str());
    w.field("to", l.new_is_from ? l.other.str() : sg.id.str());
    w.field("kind", std::string(toString(l.kind)));
    w.field("reason", l.reason);
    w.field("distance", l.distance, 3);
    w.endObject();
  }
  w.endArray();
  w.endObject();
  return w.str();
}

}  // namespace navasync
