#pragma once

// Manual correction of one page's recognition result.
//
// The editor keeps the automatic result (the baseline produced by the
// recognisers) and the corrected symbol graph. Every correction is a
// transaction: a list of primitive changes (a symbol added, changed or
// removed; a relationship added or removed). Each primitive stores the state
// before and after, so a transaction is undone by applying its changes in
// reverse order, which also restores relationships of deleted symbols.
//
// Coordinates: symbols live in the deskewed page ("processed") like all
// recognition results; geometry given in original-page coordinates is mapped
// through the page's deskew transform, and both coordinate sets are stored.

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "navasync/common/result.hpp"
#include "navasync/models/geometry.hpp"
#include "navasync/models/staff.hpp"
#include "navasync/models/symbol.hpp"

namespace navasync {

/// Ids of manually added symbols start above this index ("N100001", ...), so
/// they never collide with the recognisers' ids (assigned from 1 in reading
/// order and reassigned on every recognition run).
inline constexpr std::uint32_t kManualIdBase = 100000;

/// What the editor needs to know about the page besides its symbols.
struct CorrectionContext {
  std::size_t page_index = 0;
  /// Imported page → deskewed page.
  CoordinateTransform transform;
  StaffDetectionResult staves;
};

/// Which coordinates a geometry is given in.
enum class CoordinateSpace : int { kProcessed = 0, kOriginal = 1 };
std::string_view toString(CoordinateSpace space) noexcept;
bool parseCoordinateSpace(std::string_view text, CoordinateSpace& space);

/// Sets bounds/center and original_bounds/original_center of `symbol` from a
/// box given in `space`. A box on the original page keeps its size and is
/// centred on the mapped centre (deskew rotations are small, a few degrees).
void placeSymbol(MusicalSymbol& symbol, const BoundingBox& box, CoordinateSpace space,
                 const CoordinateTransform& transform);

/// Nearest staff of a point (deskewed coordinates; -1 when none within
/// `max_distance_interlines`) and the point's staff step on it.
struct StaffAssociation {
  int staff_index = -1;
  double staff_step = 0.0;
  /// Other staves almost as close (e.g. between the two staves of a piano
  /// system), nearest first.
  std::vector<int> alternatives;
};
StaffAssociation associateStaff(const StaffDetectionResult& staves, Point point,
                                double max_distance_interlines = 6.0);

/// Existing symbols of `type` that `box` (deskewed) probably duplicates:
/// overlapping by more than 30% of the smaller box, or with centres closer
/// than half the smaller box side. Ids nearest first.
std::vector<SymbolId> findDuplicates(const SymbolGraph& graph, SymbolType type, const BoundingBox& box,
                                     const std::optional<SymbolId>& ignore = std::nullopt);

/// Relationship kind implied by the types of its two ends
/// (notehead→stem, beam→stem, flag→stem); nullopt when incompatible.
std::optional<RelationshipKind> relationshipKindFor(SymbolType from, SymbolType to);

/// A problem in a symbol graph. Errors make a graph invalid (an edit that
/// introduces one is refused); warnings describe unresolved musical
/// structure the user may want to complete.
struct GraphIssue {
  enum class Severity : int { kWarning = 0, kError = 1 };
  Severity severity = Severity::kWarning;
  /// Stable code, e.g. "dangling_relationship", "notehead_without_stem".
  std::string code;
  std::string message;
  std::vector<SymbolId> symbols;
};
/// Checks ids, relationship ends, duplicates, kind compatibility, pages and
/// staff indices (errors), then unresolved structure (warnings): noteheads
/// that need a stem without one, stems without a notehead, flags without a
/// stem, beams with fewer stems than they join, symbols without a staff,
/// ambiguous relationships. Shared stems and cross-staff relationships are
/// legitimate and not reported.
std::vector<GraphIssue> validateGraph(const SymbolGraph& graph, int staff_count);

/// One primitive change. Symbol changes: `before` and/or `after` (add: after
/// only; delete: before only; update: both). Relationship changes:
/// `relationship` with `added` telling the direction.
struct GraphChange {
  std::optional<MusicalSymbol> before;
  std::optional<MusicalSymbol> after;
  std::optional<SymbolRelationship> relationship;
  bool added = false;
};

/// A committed correction.
struct CorrectionTransaction {
  std::string label;
  std::vector<GraphChange> changes;
  std::int64_t time_ms = 0;  // Unix time
};

class CorrectionEditor;

/// Changes being prepared on a working copy of the graph. Nothing is visible
/// to readers of the editor until CorrectionEditor::commit().
class CorrectionDraft {
 public:
  [[nodiscard]] const SymbolGraph& graph() const noexcept { return graph_; }
  [[nodiscard]] const std::string& label() const noexcept { return label_; }
  void setLabel(std::string label) { label_ = std::move(label); }

  /// Adds a manual symbol: a new id is allocated (origin manual,
  /// user_edited, no confidence). The type must be a symbol kind; `bounds`,
  /// `center` and the original coordinates must be set (see placeSymbol).
  /// Refuses probable duplicates (findDuplicates) unless `allow_duplicate`.
  /// With `detected`, the symbol comes from re-running a recogniser and was
  /// accepted by the user (or is a corrected detection carried over): it
  /// keeps origin automatic, its confidence, user_edited and verified (it
  /// still gets a new id above kManualIdBase).
  /// `preferred`: keep this id when it is free (restoring a stored symbol
  /// that has no image evidence to be matched again, e.g. an inserted
  /// musical event); otherwise a new id is allocated.
  Result<SymbolId> add(MusicalSymbol symbol, bool allow_duplicate = false, bool detected = false,
                       std::optional<SymbolId> preferred = std::nullopt);
  /// Replaces the symbol with the same id (type and id cannot change; to
  /// change the type, delete and add). Marks it user_edited.
  Status update(MusicalSymbol symbol);
  /// Removes a symbol and, first, every relationship that refers to it.
  Status remove(const SymbolId& id);
  /// Adds a relationship. The kind must match the ends' types. With
  /// `replace`, relationships of the same kind from `from` (a flag or beam
  /// already on another stem, a notehead on another stem) are removed first.
  Status relate(const SymbolRelationship& relationship, bool replace = false);
  /// Restores the automatic version of a symbol: its recognised geometry,
  /// class and staff (also after deletion, with its automatic relationships
  /// to symbols that still exist). Fails for manual symbols.
  Status restore(const SymbolId& id);
  /// Removes relationships between the two symbols (either direction; only
  /// of `kind` when given). Fails when there is none.
  Status unrelate(const SymbolId& a, const SymbolId& b, std::optional<RelationshipKind> kind = std::nullopt);

  [[nodiscard]] bool empty() const noexcept { return changes_.empty(); }

 private:
  friend class CorrectionEditor;
  CorrectionDraft(CorrectionEditor& editor, std::string label);

  void record(GraphChange change);

  CorrectionEditor* editor_;
  std::string label_;
  SymbolGraph graph_;
  std::vector<GraphChange> changes_;
};

/// Summary of a committed transaction.
struct CommitResult {
  std::string label;
  std::vector<SymbolId> added;
  std::vector<SymbolId> changed;
  std::vector<SymbolId> removed;
  std::vector<GraphIssue> warnings;  // remaining warnings of the touched symbols
};

class CorrectionEditor {
 public:
  CorrectionEditor(SymbolGraph automatic, CorrectionContext context);

  /// The recognisers' result (never modified).
  [[nodiscard]] const SymbolGraph& automatic() const noexcept { return automatic_; }
  /// The corrected graph.
  [[nodiscard]] const SymbolGraph& graph() const noexcept { return graph_; }
  [[nodiscard]] const CorrectionContext& context() const noexcept { return context_; }

  [[nodiscard]] CorrectionDraft begin(std::string label);
  /// Applies the draft if it does not introduce a validation error; an
  /// empty draft is refused. Clears the redo history.
  Result<CommitResult> commit(CorrectionDraft&& draft);

  [[nodiscard]] bool canUndo() const noexcept { return !undo_.empty(); }
  [[nodiscard]] bool canRedo() const noexcept { return !redo_.empty(); }
  [[nodiscard]] std::string undoLabel() const { return undo_.empty() ? std::string() : undo_.back().label; }
  [[nodiscard]] std::string redoLabel() const { return redo_.empty() ? std::string() : redo_.back().label; }
  /// Reverts the last transaction; returns its label.
  Result<std::string> undo();
  /// Re-applies the last undone transaction; returns its label.
  Result<std::string> redo();
  /// Committed transactions still applied, oldest first.
  [[nodiscard]] const std::vector<CorrectionTransaction>& history() const noexcept { return undo_; }

  /// Applies a draft as the editor's starting point (reconciliation of
  /// corrections carried over from an earlier recognition result or a
  /// project): not undoable and not subject to validation refusal.
  void commitBase(CorrectionDraft&& draft);

  /// Notes of the last reconciliation for the user to review (severity
  /// warning; code "review_*").
  [[nodiscard]] const std::vector<GraphIssue>& review() const noexcept { return review_; }
  void setReview(std::vector<GraphIssue> review) { review_ = std::move(review); }
  /// Transactions made before the corrections were carried over (labels and
  /// times; informational, not undoable).
  [[nodiscard]] const std::vector<std::pair<std::string, std::int64_t>>& earlierHistory() const noexcept {
    return earlier_history_;
  }
  void setEarlierHistory(std::vector<std::pair<std::string, std::int64_t>> h) { earlier_history_ = std::move(h); }

  /// Restores the automatic version of a symbol (helper of reset requests).
  [[nodiscard]] const MusicalSymbol* automaticSymbol(const SymbolId& id) const { return automatic_.find(id); }

 private:
  friend class CorrectionDraft;
  SymbolId allocateId(SymbolType type, std::optional<SymbolId> preferred = std::nullopt);
  static void applyForward(SymbolGraph& graph, const GraphChange& change);
  static void applyBackward(SymbolGraph& graph, const GraphChange& change);

  SymbolGraph automatic_;
  SymbolGraph graph_;
  CorrectionContext context_;
  std::vector<CorrectionTransaction> undo_;
  std::vector<CorrectionTransaction> redo_;
  std::vector<GraphIssue> review_;
  std::vector<std::pair<std::string, std::int64_t>> earlier_history_;
  /// Last manual index per symbol type (never reused, also after undo).
  std::uint32_t next_manual_[16] = {};
};

}  // namespace navasync
