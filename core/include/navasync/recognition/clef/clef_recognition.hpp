#pragma once

// Clef recognition and staff association (phase 2, step 9).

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

/// Glyph family of a clef: G (spiral), F (ball and two dots), C (two bars
/// and two arcs).
enum class ClefShape : int { kG = 0, kF = 1, kC = 2 };
std::string_view toString(ClefShape shape) noexcept;

/// Recognised clef types. Shapes on other lines (French violin, baritone,
/// soprano, mezzo-soprano, sub-bass) are kept as kUnknown with their name as
/// an alternative.
enum class ClefType : int { kUnknown = 0, kTreble = 1, kBass = 2, kAlto = 3, kTenor = 4 };
std::string_view toString(ClefType type) noexcept;

/// Name of a clef family on a staff step (even steps = lines): "treble",
/// "french_violin", "bass", "baritone_f", "subbass", "alto", "tenor",
/// "soprano", "mezzo_soprano", "baritone_c", or "" when none is defined.
std::string clefName(ClefShape shape, int reference_step);

/// Parameters of clef recognition (lengths in interlines).
struct ClefRecognitionConfig {
  /// Minimum height of the largest part of a clef (clef changes are drawn at
  /// ≈ 0.75 size).
  double min_part_height = 2.2;
  /// Pieces closer than this horizontally are grouped (C-clef bars).
  double group_gap = 0.45;
  /// Dots of an F clef are searched this far right of its body.
  double dot_reach = 0.9;
  /// Minimum shape score for a clef.
  double min_confidence = 0.45;
  /// Best and second shape scores closer than this → ambiguous.
  double ambiguity_margin = 0.15;
  /// The reference point must lie within this distance of a line (in steps).
  double max_line_offset = 0.75;
  bool keep_rejected = true;

  [[nodiscard]] Status validate() const;
};

struct Clef {
  SymbolId id;
  std::size_t page_index = 0;
  int staff_index = -1;
  BoundingBox bounds;
  Point center;
  ClefShape shape = ClefShape::kG;
  ClefType type = ClefType::kUnknown;
  /// Staff step of the reference line (G: the line the spiral wraps, F: the
  /// line between the dots, C: the line at the centre). 6 = second line from
  /// the bottom, 4 = middle line, 2 = fourth line.
  int reference_step = 0;
  /// Reference line numbered 1..5 from the bottom (0 when outside the staff).
  int reference_line = 0;
  /// Measured (continuous) step of the reference point.
  double measured_step = 0.0;
  /// y of the reference line at the clef's centre (deskewed page).
  double reference_y = 0.0;
  /// Drawn smaller than a full clef (typical of clef changes).
  bool small = false;
  /// Not the first clef of its staff (a clef change).
  bool change = false;
  RecognitionConfidence confidence = 0.0;
  RecognitionStatus status = RecognitionStatus::kRecognized;
  std::vector<AlternativeClassification> alternatives;
};

struct ClefCandidate {
  BoundingBox bounds;
  int staff_index = -1;
  double height = 0.0;  // interlines
  double width = 0.0;
  double bar = 0.0;       // thick left bar coverage (C)
  double symmetry = 0.0;  // top/bottom mirror overlap (C)
  int dots = 0;           // small dots right of the body (F)
  int holes = 0;
  double score_g = 0.0, score_f = 0.0, score_c = 0.0;
  double measured_step = 0.0;
  bool accepted = false;
  std::string rejection;
};

struct ClefRecognitionResult {
  std::vector<Clef> clefs;
  std::vector<ClefCandidate> candidates;
  /// Noteheads lying inside a recognised clef (clef parts mistaken for
  /// heads); the recogniser removes them.
  std::vector<SymbolId> noteheads_inside;
  std::vector<std::string> warnings;
  double elapsed_ms = 0.0;
};

/// Finds clefs from large components of the staff-free page near the staves
/// (pieces grouped: C-clef bars, F-clef dots), scores the G, F and C shapes
/// from scale-free features (height, holes, a thick left bar, vertical
/// symmetry, dots) and derives the reference line from the spiral (G), the
/// dots (F) or the axis of symmetry (C).
class ClefRecognizer {
 public:
  explicit ClefRecognizer(ClefRecognitionConfig config = {});
  [[nodiscard]] const ClefRecognitionConfig& config() const noexcept { return config_; }
  /// Noteheads and stems (may be empty) exclude notes, whose head + stem
  /// components are as tall as clefs.
  [[nodiscard]] Result<ClefRecognitionResult> recognize(const RecognitionInput& input,
                                                        const NoteheadDetectionResult& noteheads,
                                                        const StemDetectionResult& stems = {}) const;

 private:
  ClefRecognitionConfig config_;
};

}  // namespace navasync
