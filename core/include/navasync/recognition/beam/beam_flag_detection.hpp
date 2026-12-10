#pragma once

// Beam and flag detection with stem associations (phase 2, step 8).

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "navasync/common/result.hpp"
#include "navasync/models/symbol.hpp"
#include "navasync/recognition/notehead/notehead_detection.hpp"
#include "navasync/recognition/recognition_input.hpp"
#include "navasync/recognition/stem/stem_detection.hpp"

namespace navasync {

/// Parameters of beam and flag detection. Lengths are in interlines.
struct BeamFlagDetectionConfig {
  // --- beams ---
  /// Minimum beam thickness; thinner strokes (staff and ledger lines, slurs,
  /// flags of most fonts) are removed by an opening of this diameter.
  double min_beam_thickness = 0.3;
  double max_beam_thickness = 0.85;
  /// Minimum length of a beam segment (partial beams are ≈ 1 interline).
  double min_beam_length = 0.7;
  /// Maximum length of a partial beam (hook) attached to a single stem.
  double max_hook_length = 1.8;
  /// Maximum |dy/dx| of a beam.
  double max_beam_slope = 0.6;
  /// Maximum relative variation of the thickness along a beam (std / mean);
  /// wedge-shaped blobs (filled flags, rests, clef parts) vary more.
  double max_thickness_variation = 0.3;
  /// Horizontal tolerance between a beam end and a stem.
  double stem_tolerance = 0.35;
  /// Maximum depth of a beam below the stem's free end (several levels).
  double max_beam_depth = 3.5;
  /// Collinear beam pieces separated by at most this gap are joined.
  double max_beam_gap = 0.6;

  // --- flags ---
  /// Flags are searched this far to the right of the stem.
  double flag_reach = 1.6;
  /// Maximum extent of a flag group along the stem.
  double max_flag_extent = 5.0;
  /// The first flag must touch the stem within this distance of its free end.
  double flag_start = 0.6;
  /// Minimum horizontal extent of a flag.
  double min_flag_width = 0.5;

  double min_confidence = 0.3;
  bool keep_rejected = true;

  [[nodiscard]] Status validate() const;
};

/// One straight beam segment (one level between its stems, or a partial
/// beam / hook on one stem).
struct Beam {
  SymbolId id;
  std::size_t page_index = 0;
  int staff_index = -1;
  BoundingBox bounds;
  Point center;
  /// Centre line end points (left, right).
  Point left, right;
  double slope = 0.0;      // dy/dx
  double thickness = 0.0;  // pixels
  /// Level counted from the stems' free ends (1 = outermost beam).
  int level = 1;
  /// Partial beam (hook) attached to one stem.
  bool partial = false;
  /// Index into BeamFlagDetectionResult::groups.
  int group = -1;
  RecognitionConfidence confidence = 0.0;
  RecognitionStatus status = RecognitionStatus::kRecognized;
  std::vector<SymbolId> stems;  // left to right
};

/// Beams of one level within a group.
struct BeamLevel {
  int level = 1;
  std::vector<SymbolId> beams;
};

/// Stems connected by beams (a beamed group).
struct BeamGroup {
  int index = 0;
  std::vector<SymbolId> stems;  // left to right
  std::vector<BeamLevel> levels;
  BoundingBox bounds;
};

/// A flag group on one stem (a single glyph for 1–4 flags).
struct Flag {
  SymbolId id;
  std::size_t page_index = 0;
  int staff_index = -1;
  BoundingBox bounds;
  Point center;
  SymbolId stem;
  /// Number of flags (1 = eighth, 2 = sixteenth, ... as a glyph property;
  /// durations are derived in a later phase).
  int count = 1;
  /// Direction of the stem the flag hangs on.
  StemDirection direction = StemDirection::kUnknown;
  RecognitionConfidence confidence = 0.0;
  RecognitionStatus status = RecognitionStatus::kRecognized;
  std::vector<AlternativeClassification> alternatives;
};

struct BeamStemAssociation {
  SymbolId beam;
  SymbolId stem;
  /// Level of the beam on this stem (1 = outermost).
  int level = 1;
  RecognitionConfidence confidence = 0.0;
  bool ambiguous = false;
};

struct FlagStemAssociation {
  SymbolId flag;
  SymbolId stem;
  RecognitionConfidence confidence = 0.0;
};

/// A thick straight segment examined as a beam.
struct BeamCandidate {
  BoundingBox bounds;
  Point left, right;
  double slope = 0.0;
  double thickness = 0.0;  // pixels
  double thickness_variation = 0.0;
  double length = 0.0;     // interlines
  int stems = 0;
  double score = 0.0;
  bool accepted = false;
  std::string rejection;
};

/// Flag search on one stem (stems with beams are not searched).
struct FlagCandidate {
  SymbolId stem;
  BoundingBox bounds;
  int count = 0;
  int count_from_extent = 0;
  double width = 0.0;  // interlines
  double score = 0.0;
  bool accepted = false;
  std::string rejection;
};

struct BeamFlagDetectionResult {
  std::vector<Beam> beams;
  std::vector<BeamGroup> groups;
  std::vector<Flag> flags;
  std::vector<BeamStemAssociation> beam_stems;
  std::vector<FlagStemAssociation> flag_stems;
  std::vector<BeamCandidate> beam_candidates;
  std::vector<FlagCandidate> flag_candidates;
  /// Median thickness (pixels) of accepted beams.
  double beam_thickness = 0.0;
  std::vector<std::string> warnings;
  double elapsed_ms = 0.0;
};

/// Beams: thick straight segments found by an opening of the staff-removed
/// page, split into levels, joined across small gaps, and attached to the
/// stems whose free ends they cross. Flags: ink on the right of a beamless
/// stem starting at its free end, counted along scan lines.
class BeamFlagDetector {
 public:
  explicit BeamFlagDetector(BeamFlagDetectionConfig config = {});
  [[nodiscard]] const BeamFlagDetectionConfig& config() const noexcept { return config_; }
  [[nodiscard]] Result<BeamFlagDetectionResult> detect(const RecognitionInput& input,
                                                       const NoteheadDetectionResult& noteheads,
                                                       const StemDetectionResult& stems) const;

 private:
  BeamFlagDetectionConfig config_;
};

}  // namespace navasync
