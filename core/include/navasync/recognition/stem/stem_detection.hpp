#pragma once

// Stem detection and notehead association (phase 2, step 7).

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "navasync/common/result.hpp"
#include "navasync/models/symbol.hpp"
#include "navasync/recognition/notehead/notehead_detection.hpp"
#include "navasync/recognition/recognition_input.hpp"

namespace navasync {

/// Direction of a stem as seen from its noteheads.
enum class StemDirection : int {
  kUp = 0,       // heads at the bottom end
  kDown = 1,     // heads at the top end
  kUnknown = 2,  // heads at both ends or none decisive
};
std::string_view toString(StemDirection direction) noexcept;

/// Parameters of stem detection. Lengths are in interlines unless noted.
struct StemDetectionConfig {
  /// Maximum stem thickness; thicker vertical strokes (barlines of double
  /// bars, clef bodies) are not stems.
  double max_width = 0.3;
  /// Minimum length of the visible thin vertical segment (between the head
  /// and beams/flags).
  double min_segment = 1.0;
  /// Minimum stem length from the head end (centre of the end head) to the
  /// free end.
  double min_length = 1.8;
  /// Maximum stem length.
  double max_length = 12.0;
  /// Vertical interruptions bridged inside a stem (scan gaps, ledger lines).
  double max_gap = 0.35;
  /// Maximum inclination |dx/dy| (0.12 ≈ 7°).
  double max_slant = 0.12;
  /// Maximum horizontal gap between a stem and the box of an attached head.
  double head_contact = 0.15;
  /// Maximum distance between the end of a stem and the centre of the head
  /// that terminates it.
  double head_end_distance = 0.6;
  /// Ends within this distance of the top and bottom staff lines make a
  /// head-less candidate a barline.
  double barline_tolerance = 0.4;
  /// Stems wider than this factor times the page's median stem width (and
  /// at least 2.5 px wider) are rejected.
  double width_tolerance = 1.8;
  /// Minimum stem confidence.
  double min_confidence = 0.3;
  /// Hollow heads ("hollow"/"whole") attached to a stem become half notes.
  bool retype_stemmed_hollow_heads = true;
  /// Keep rejected candidates in the result.
  bool keep_rejected = true;

  [[nodiscard]] Status validate() const;
};

/// A notehead ↔ stem relation. Several stems competing for one head are all
/// kept and marked ambiguous.
struct NoteheadStemAssociation {
  SymbolId notehead;
  SymbolId stem;
  RecognitionConfidence confidence = 0.0;
  bool ambiguous = false;
  /// Side of the head the stem is on: +1 right, -1 left.
  int side = 0;
  /// The head terminates the stem (as opposed to sitting along it in a chord).
  bool at_end = false;
};

struct Stem {
  SymbolId id;
  std::size_t page_index = 0;
  int staff_index = -1;
  BoundingBox bounds;
  Point center;
  /// Centre line ends: at the centre of the terminating head and at the free
  /// end (tip, under beams or at flags).
  Point head_end;
  Point free_end;
  StemDirection direction = StemDirection::kUnknown;
  double length = 0.0;      // interlines, head_end → free_end
  double width = 0.0;       // pixels (mean)
  double slant = 0.0;       // dx/dy
  /// Number of interruptions bridged.
  int gaps = 0;
  RecognitionConfidence confidence = 0.0;
  RecognitionStatus status = RecognitionStatus::kRecognized;
  /// Attached noteheads, from the head end outwards.
  std::vector<SymbolId> noteheads;
};

/// A thin vertical segment examined as a possible stem.
struct StemCandidate {
  BoundingBox bounds;
  double top = 0.0, bottom = 0.0;  // traced extent (rows)
  double x_at_top = 0.0, x_at_bottom = 0.0;
  double width = 0.0;  // pixels
  double slant = 0.0;
  double length = 0.0;  // interlines
  int staff_index = -1;
  int heads = 0;  // attached noteheads
  double score = 0.0;
  bool accepted = false;
  std::string rejection;
};

struct StemDetectionResult {
  std::vector<Stem> stems;
  std::vector<StemCandidate> candidates;
  std::vector<NoteheadStemAssociation> associations;
  /// Noteheads with an accepted stem / without any.
  std::size_t stemmed_noteheads = 0;
  std::size_t stemless_noteheads = 0;
  /// Median stem width (pixels) of accepted stems.
  double median_width = 0.0;
  std::vector<std::string> warnings;
  double elapsed_ms = 0.0;
};

/// Finds stems as thin vertical strokes on the staff-removed page, traces
/// them through beams, ledger lines and small interruptions, and associates
/// them with the detected noteheads. Vertical strokes without a notehead at
/// one end (barlines, accidentals, clef strokes, letters) are rejected.
class StemDetector {
 public:
  explicit StemDetector(StemDetectionConfig config = {});
  [[nodiscard]] const StemDetectionConfig& config() const noexcept { return config_; }
  [[nodiscard]] Result<StemDetectionResult> detect(const RecognitionInput& input,
                                                   const NoteheadDetectionResult& noteheads) const;

 private:
  StemDetectionConfig config_;
};

/// Uses stem associations to refine notehead classification: a hollow head
/// ("hollow" or "whole") with a stem is a half note. Returns the number of
/// changed heads.
std::size_t applyStemEvidence(NoteheadDetectionResult& noteheads, const StemDetectionResult& stems);

}  // namespace navasync
