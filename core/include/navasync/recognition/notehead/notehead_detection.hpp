#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "navasync/common/result.hpp"
#include "navasync/models/symbol.hpp"
#include "navasync/recognition/recognition_input.hpp"

namespace navasync {

/// Graphical class of a notehead. This is a shape classification only: the
/// duration is decided later (rhythm interpretation), not here.
enum class NoteheadType : int {
  kFilled = 0,  // black notehead (quarter and shorter)
  kHalf = 1,    // hollow head with stem evidence (half note shape)
  kWhole = 2,   // hollow head without stem, wide and untilted (whole note shape)
  kHollow = 3,  // hollow, half/whole undecided (see alternatives)
};
std::string_view toString(NoteheadType type) noexcept;

struct NoteheadDetectionConfig {
  /// Work on a copy of the page where staff-line stubs touching a solid
  /// symbol from one side are removed (heads in spaces touch both lines);
  /// see StaffRemovalConfig::trim_one_sided_contacts.
  bool trim_line_contacts = true;
  /// Diameter (interlines) of the elliptical opening that keeps solid
  /// notehead-sized blobs and erases thinner strokes (stems, ledger lines,
  /// flags, slurs, accidental strokes) and beams no thicker than this.
  double opening_size = 0.55;
  /// Hard limits on the notehead box (interlines).
  double min_width = 0.75;
  double max_width = 2.1;
  double min_height = 0.7;
  double max_height = 1.4;
  /// Width / height limits: noteheads are wider than tall (clef parts and
  /// round blobs are not) but not elongated like beam fragments.
  double min_aspect = 1.05;
  double max_aspect = 2.05;
  /// Blobs larger than this are clusters (chords, touching heads) and are
  /// split by template matching.
  double max_single_width = 1.9;
  double max_single_height = 1.3;
  /// Interior holes (interline²) filled to turn hollow heads into solid blobs.
  double min_hole_area = 0.03;
  double max_hole_area = 0.9;
  double max_hole_width = 1.4;
  double max_hole_height = 1.1;
  /// Closing (interlines) applied before the hole search so that rings
  /// broken by thin gaps still enclose their hole.
  double ring_closing = 0.2;
  /// A blob with ink over at least this fraction of its height directly
  /// left and right of it is part of a longer stroke (beam), not a head.
  double max_side_coverage = 0.45;
  /// Text rejection: a candidate with ink within this distance (interlines)
  /// on both sides at mid height (stems and ledger lines ignored) is a
  /// letter inside a word. 0 disables the check.
  double text_gap = 0.3;
  /// Shape limits: moment-ellipse fit, convexity, rectangle exclusion.
  double min_ellipse_fit = 0.8;
  double min_solidity = 0.82;
  double max_bbox_fill = 0.92;
  /// Hole fraction of the head area above which a head is hollow (and below
  /// which it is filled, with a linear transition).
  double filled_max_hole = 0.04;
  double hollow_min_hole = 0.12;
  /// A vertical stroke this many interlines beyond the head box at its left
  /// or right edge counts as stem evidence (half vs whole).
  double stem_evidence_length = 1.5;
  /// Filled heads always carry a stem in common notation; solid blobs
  /// without one (closed digits, dots, clef parts) are rejected. Disable for
  /// stemless notation.
  bool require_stem_for_filled = true;
  /// A hollow head without stem evidence must be a whole note, which is
  /// wider than this (width / height); narrower stemless hollow blobs are
  /// rejected (closed counters of digits such as "4", "6", "8", "0").
  double whole_min_aspect = 1.3;
  /// The hole of a hollow head is a roughly centred ellipse: minimum
  /// ellipse fit and maximum centroid offset (interlines) of the hole.
  double min_hole_fit = 0.6;
  double max_hole_offset = 0.12;
  /// Minimum template coverage when splitting clusters.
  double split_min_coverage = 0.86;
  /// A head matched inside a cluster is rejected when more than this
  /// fraction of its outline touches cluster ink not explained by other
  /// heads (it is part of a larger solid symbol).
  double max_cluster_contact = 0.3;
  /// Noteheads further than this (interlines) from every staff are ignored.
  double max_staff_distance = 4.5;
  /// Candidates below this confidence are rejected.
  double min_confidence = 0.35;
  /// Classification margin below which a head is reported as ambiguous.
  double ambiguity_margin = 0.2;
  /// Duplicate suppression: overlap (IoU) above which the weaker candidate
  /// is dropped.
  double duplicate_iou = 0.3;
  /// Relative tolerance of a head's width/height against the page's
  /// reference head size (median of confident filled heads; needs ≥ 3).
  /// Smaller blobs (digits, clef parts) are rejected; so are cue and grace
  /// notes (not supported yet). 0 disables the check.
  double size_tolerance = 0.15;
  /// Keep rejected candidates (with reasons) in the result for debugging.
  bool keep_rejected = true;

  [[nodiscard]] Status validate() const;
};

/// A detected notehead. Coordinates: deskewed page pixels.
struct Notehead {
  SymbolId id;
  std::size_t page_index = 0;
  int staff_index = -1;
  BoundingBox bounds;
  Point center;
  /// Continuous vertical position on the staff in half-interline steps
  /// (0 = top line, 8 = bottom line). A geometric measurement only; pitch is
  /// derived from it in a later phase together with clef and accidentals.
  double staff_step = 0.0;
  NoteheadType type = NoteheadType::kFilled;
  RecognitionConfidence confidence = 0.0;
  RecognitionStatus status = RecognitionStatus::kRecognized;
  std::vector<AlternativeClassification> alternatives;
  /// Fraction of the head area that is a hole (0 filled, ~0.2–0.4 hollow).
  double hole_ratio = 0.0;
  /// A stem-like vertical stroke touches the head (local evidence only; stem
  /// detection makes the definitive association).
  bool stem_evidence = false;
  /// The head was separated from a cluster of touching heads.
  bool from_cluster = false;
};

/// Every examined candidate (accepted or rejected), for debugging and tuning.
struct NoteheadCandidate {
  BoundingBox bounds;
  Point center;
  int staff_index = -1;
  double staff_step = 0.0;
  double width = 0.0;   // interlines
  double height = 0.0;  // interlines
  double ellipse_fit = 0.0;
  double solidity = 0.0;
  double bbox_fill = 0.0;
  double hole_ratio = 0.0;
  double hole_fit = 0.0;     // ellipse fit of the hole (1 = elliptical)
  double hole_offset = 0.0;  // hole centroid distance from the head centroid (interlines)
  bool stem_evidence = false;
  bool from_cluster = false;
  double score = 0.0;
  bool accepted = false;
  std::string rejection;  // empty when accepted
};

struct NoteheadDetectionResult {
  std::vector<Notehead> noteheads;  // ids N1.. in reading order
  std::vector<NoteheadCandidate> candidates;
  /// Reference head size of the page (interlines; 0 when unknown).
  double reference_width = 0.0;
  double reference_height = 0.0;
  std::size_t clusters_split = 0;
  std::size_t duplicates_removed = 0;
  std::vector<std::string> warnings;
  double elapsed_ms = 0.0;
};

/// Detects noteheads on the staff-removed page (with staff gaps healed) by
/// hole filling, elliptical opening, shape analysis and template-based
/// splitting of touching heads. All sizes are normalised by the local
/// interline, so different staff sizes and resolutions are handled alike.
class NoteheadDetector {
 public:
  explicit NoteheadDetector(NoteheadDetectionConfig config = {});
  [[nodiscard]] const NoteheadDetectionConfig& config() const noexcept { return config_; }
  [[nodiscard]] Result<NoteheadDetectionResult> detect(const RecognitionInput& input) const;

 private:
  NoteheadDetectionConfig config_;
};

}  // namespace navasync
