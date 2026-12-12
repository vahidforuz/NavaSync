// Localised re-recognition: the existing recognisers run again on a region
// of the page (with surrounding context), and their detections are returned
// as candidates for the user to accept or reject. Nothing is changed here.

#pragma once

#include <optional>
#include <string>
#include <vector>

#include "navasync/common/result.hpp"
#include "navasync/correction/symbol_editor.hpp"
#include "navasync/recognition/recognition_input.hpp"
#include "navasync/recognition/symbol_recognition.hpp"

namespace navasync {

struct RegionCandidate {
  /// The detection (candidate id from the window run, deskewed coordinates,
  /// recogniser confidence).
  MusicalSymbol symbol;
  /// Existing symbol it probably duplicates.
  std::optional<SymbolId> duplicate_of;
  /// The duplicate is verified (or the candidate otherwise must not replace
  /// it): it can only be rejected.
  bool is_protected = false;
  /// No current duplicate, but it matches a detection the user deleted
  /// (rejected): offered, not accepted by default.
  bool previously_rejected = false;
};

/// End of a candidate relationship: a candidate (index) or an existing
/// symbol (a candidate's duplicate).
struct RegionEnd {
  std::optional<std::size_t> candidate;
  SymbolId existing;
};

struct RegionRelationship {
  RegionEnd from;
  RegionEnd to;
  RelationshipKind kind = RelationshipKind::kNoteheadStem;
};

struct RegionRecognition {
  cv::Rect region;
  std::vector<RecognitionStage> stages;
  std::vector<RegionCandidate> candidates;
  /// Relationships found by the recognisers between candidates, or between
  /// a candidate and the existing symbol another candidate duplicates.
  std::vector<RegionRelationship> relationships;
};

/// Runs every recognition stage on `region` (deskewed) enlarged by
/// `context_interlines` staff spaces of context, and returns the detections
/// of the requested `stages` whose centre lies in the region (beams and flags
/// count as one stage). Verified symbols are never offered for replacement.
/// `rejected` (optional) holds detections the user deleted.
Result<RegionRecognition> recognizeRegion(const RecognitionInput& input, const RecognitionConfig& config,
                                          const SymbolGraph& current, const cv::Rect& region,
                                          const std::vector<RecognitionStage>& stages, double context_interlines = 3.0,
                                          const SymbolGraph* rejected = nullptr);

/// navasync.region_candidates/1 (compact): candidates "c0", "c1", ... with
/// their symbol, duplicate and protection; relationships between "cK" or
/// existing ids.
std::string regionRecognitionToJson(const RegionRecognition& r);

}  // namespace navasync
