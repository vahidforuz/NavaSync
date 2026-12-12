// Persistence of manual corrections and their protection when a page is
// processed again.
//
// Corrections are stored as a difference from the automatic result
// (CorrectionSet): symbols added by the user, automatic symbols modified or
// verified (with their automatic version, to find them again), automatic
// symbols deleted (rejected detections), relationships added and removed,
// and the automatic symbols those relationships refer to. Every symbol keeps
// its original-page coordinates, so the set survives a different deskew.
//
// After reprocessing, reconcileCorrections() applies a set to the new
// automatic result: detections are matched by type and original-page
// geometry (ids may differ), rejected detections are removed again,
// corrections are re-applied, manual symbols are re-added (an automatic
// detection now duplicating one is dropped: the user's version wins), and
// relationships are restored. Whatever cannot be restored reliably is kept
// where possible and reported for review.

#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "navasync/common/result.hpp"
#include "navasync/correction/symbol_editor.hpp"

namespace navasync {

struct CorrectionSet {
  static constexpr int kVersion = 1;

  struct Modified {
    MusicalSymbol before;  // automatic version (for matching)
    MusicalSymbol after;   // the user's version
  };
  std::vector<MusicalSymbol> added;
  std::vector<Modified> modified;
  std::vector<MusicalSymbol> deleted;
  /// Unchanged automatic symbols that changed relationships refer to.
  std::vector<MusicalSymbol> anchors;
  std::vector<SymbolRelationship> relationships_added;
  std::vector<SymbolRelationship> relationships_removed;
  /// Labels and times (ms since the epoch) of the transactions, oldest first.
  std::vector<std::pair<std::string, std::int64_t>> history;

  [[nodiscard]] bool empty() const noexcept {
    return added.empty() && modified.empty() && deleted.empty() && relationships_added.empty() &&
           relationships_removed.empty();
  }
};

/// The editor's corrections relative to its automatic result (history: the
/// earlier history followed by the editor's own transactions).
CorrectionSet exportCorrections(const CorrectionEditor& editor);

/// navasync.correction_set/1 (version 1).
std::string correctionSetToJson(const CorrectionSet& set, int indent = 0);
Result<CorrectionSet> parseCorrectionSet(std::string_view json);

struct ReconcileSummary {
  int added = 0;      // manual (or accepted) symbols restored
  int modified = 0;   // corrections re-applied to matched detections
  int kept = 0;       // corrected symbols whose detection was not found, kept
  int rejected = 0;   // rejected detections removed again
  int duplicates = 0; // automatic detections dropped in favour of manual ones
  int relationships = 0;
  std::vector<GraphIssue> review;
};

/// Applies `set` to a fresh editor (no transaction of its own) as its base;
/// sets the editor's review notes and earlier history.
ReconcileSummary reconcileCorrections(CorrectionEditor& editor, const CorrectionSet& set);

}  // namespace navasync
