#pragma once

// JSON interface of manual correction (used by the C ABI).
//
// Edit request (`navasync.edit/1`): one atomic, undoable transaction.
//
//   {"label": "Add notehead",
//    "operations": [
//      {"op": "add", "type": "notehead", "subtype": "filled",
//       "bounds": {"x":..,"y":..,"width":..,"height":..}, "space": "original"|"processed",
//       "staff_index": 2 | null (none) | "auto" (default: nearest staff),
//       "attributes": {...}, "allow_duplicate": false, "verified": false},
//      {"op": "update", "id": "N12", "subtype"?, "bounds"?, "space"?, "staff_index"?,
//       "attributes"? (merged), "verified"?},
//      {"op": "reset", "id": "N12"},            // back to the automatic version
//      {"op": "delete", "id": "N12"},
//      {"op": "relate", "from": "N12", "to": "S4", "kind"?, "replace"?},
//      {"op": "unrelate", "a": "N12", "b": "S4", "kind"?}]}
//
// Ids "$0", "$1", ... refer to the symbols added by earlier "add" operations
// of the same request, so a symbol and its relationships form one
// transaction.

#include <string>
#include <string_view>
#include <vector>

#include "navasync/common/result.hpp"
#include "navasync/correction/local_recognition.hpp"
#include "navasync/correction/symbol_editor.hpp"
#include "navasync/io/json_reader.hpp"

namespace navasync {

/// Parses a symbol type name ("notehead", ...).
bool parseSymbolType(std::string_view name, SymbolType& type);
/// Parses a relationship kind name ("notehead_stem", ...).
bool parseRelationshipKind(std::string_view name, RelationshipKind& kind);

/// Applies an edit request as one transaction (nothing changes on failure).
Result<CommitResult> applyEditRequest(CorrectionEditor& editor, std::string_view request_json);

/// `navasync.edit_result/1`: label, added/changed/removed ids, warnings.
std::string commitResultToJson(const CommitResult& result);
/// `navasync.corrections/1`: undo/redo state, history, provenance counts and
/// the validation issues of the corrected graph.
std::string correctionStatusToJson(const CorrectionEditor& editor);
/// `navasync.proposal/1`: a proposed symbol with method, message, staff
/// association (with alternatives) and probable duplicates.
std::string proposalToJson(const SymbolProposal& proposal);

/// navasync.link_suggestions/1 (compact).
struct LinkSuggestions;
std::string linkSuggestionsToJson(const LinkSuggestions& suggestions);
/// Validation issues as a JSON array.
std::string graphIssuesToJson(const std::vector<GraphIssue>& issues);

}  // namespace navasync
