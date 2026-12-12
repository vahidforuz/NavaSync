#pragma once

// Accidental recognition, notehead association and preliminary key
// signature context (phase 3, step 11).
//
// Accidentals are found among the components of the page left over by the
// earlier recognisers, on a "repaired" staff-free image (staff-line pixels
// restored where a glyph touches the line from one side, which staff
// removal takes away from sharp bars and flat bowls). Each candidate is
// classified from scale-free structural features (vertical strokes and their
// extents, enclosed holes, ink distribution, symmetry) combined with
// template matching against procedurally drawn prototypes. Local accidentals
// are then associated with the notehead they alter; accidentals near the
// start of a staff that form a key-signature-like group are only marked as
// potential key signature accidentals (full key signature interpretation is
// a later step).

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "navasync/common/result.hpp"
#include "navasync/models/symbol.hpp"
#include "navasync/recognition/clef/clef_recognition.hpp"
#include "navasync/recognition/notehead/notehead_detection.hpp"
#include "navasync/recognition/recognition_input.hpp"
#include "navasync/recognition/stem/stem_detection.hpp"

namespace navasync {

/// Kind of accidental. Values are serialised; never renumber.
enum class AccidentalType : int {
  kUnknown = 0,
  kSharp = 1,
  kFlat = 2,
  kNatural = 3,
  kDoubleSharp = 4,
  kDoubleFlat = 5,
};
/// "sharp", "flat", "natural", "double_sharp", "double_flat", "unknown".
std::string_view toString(AccidentalType type) noexcept;
bool parseAccidentalType(std::string_view name, AccidentalType& type);
/// Pitch alteration in semitones (+1, -1, 0, +2, -2; 0 for unknown).
int semitoneAlteration(AccidentalType type) noexcept;
/// The five recognised classes, in enum order.
inline constexpr std::array<AccidentalType, 5> kAccidentalClasses{
    AccidentalType::kSharp, AccidentalType::kFlat, AccidentalType::kNatural, AccidentalType::kDoubleSharp,
    AccidentalType::kDoubleFlat};

/// Preliminary musical role of an accidental. Stored as the numeric symbol
/// attribute "context"; never renumber.
enum class AccidentalContext : int {
  kLocal = 0,         // alters one notehead
  kKeySignature = 1,  // probably part of a key signature (not associated with notes)
  kUnknown = 2,
};
/// "local_accidental", "key_signature", "unknown".
std::string_view toString(AccidentalContext context) noexcept;
bool parseAccidentalContext(std::string_view name, AccidentalContext& context);

/// Association state of an accidental with a notehead, derived from the
/// symbol graph (see accidentalAssociationStatus()).
enum class AccidentalAssociation : int {
  kUnassociated = 0,
  kAssociated = 1,
  kAmbiguous = 2,     // several candidate noteheads kept for review
  kKeySignature = 3,  // potential key signature accidental: no notehead expected
  kManual = 4,        // association created by a user
};
/// "unassociated", "associated", "ambiguous", "key_signature", "manually_associated".
std::string_view toString(AccidentalAssociation status) noexcept;

/// Parameters of accidental recognition (lengths in interlines).
struct AccidentalRecognitionConfig {
  /// Plausible glyph sizes (the extremes over the five classes).
  double min_height = 0.6;
  double max_height = 4.0;
  double min_width = 0.3;
  double max_width = 2.4;
  /// Accidentals lie within this distance of a staff (outside its lines).
  double max_staff_distance = 4.0;
  /// Minimum class score to accept a candidate.
  double min_confidence = 0.45;
  /// Best and second-best class closer than this: ambiguous (both kept).
  double ambiguity_margin = 0.12;
  /// Weight of template matching against structural features (0..1).
  double template_weight = 0.35;
  /// Notehead association: horizontal gap from the accidental's right edge
  /// to the head's left edge (chords with stacked accidental columns reach
  /// further), and vertical tolerance of the reference point.
  double max_association_gap = 3.2;
  double max_association_dy = 0.45;
  /// Second-best notehead scoring at least this fraction of the best:
  /// association kept as ambiguous.
  double association_ambiguity = 0.8;
  /// Key signature context: accidentals starting within this distance after
  /// the clef (or the staff start), spaced at most `key_signature_spacing`.
  double key_signature_reach = 2.5;
  double key_signature_spacing = 1.8;
  /// Look for parentheses around accidentals (courtesy accidentals).
  bool detect_parentheses = true;
  bool keep_rejected = true;

  [[nodiscard]] Status validate() const;
};

/// A recognised accidental.
struct Accidental {
  SymbolId id;
  std::size_t page_index = 0;
  int staff_index = -1;
  BoundingBox bounds;
  Point center;
  AccidentalType type = AccidentalType::kUnknown;
  /// Point whose height gives the altered pitch: the centre for sharps,
  /// naturals and double sharps, the bowl for flats.
  Point reference;
  /// Continuous staff step of the reference point.
  double staff_step = 0.0;
  RecognitionConfidence confidence = 0.0;
  RecognitionStatus status = RecognitionStatus::kRecognized;
  std::vector<AlternativeClassification> alternatives;
  AccidentalContext context = AccidentalContext::kLocal;
  /// Evidence for key signature membership (0..1).
  double key_signature_score = 0.0;
  /// Enclosed in parentheses (a courtesy accidental).
  bool parenthesized = false;
  bool courtesy = false;
  /// Interpretation warnings ("touches a notehead", ...).
  std::vector<std::string> warnings;
};

/// Every examined candidate (accepted or rejected), for debugging and tuning.
struct AccidentalCandidate {
  BoundingBox bounds;
  int staff_index = -1;
  double width = 0.0, height = 0.0;  // interlines
  int strokes = 0;                   // long vertical strokes
  int holes = 0;
  /// Combined, structural and template scores per class (kAccidentalClasses order).
  std::array<double, 5> scores{};
  std::array<double, 5> structural{};
  std::array<double, 5> templates{};
  double score = 0.0;
  AccidentalType best = AccidentalType::kUnknown;
  /// "repaired" (staff pixels restored) or "staff_removed".
  std::string source;
  bool accepted = false;
  std::string rejection;
};

struct AccidentalNoteheadAssociation {
  SymbolId accidental;
  SymbolId notehead;
  RecognitionConfidence confidence = 0.0;
  bool ambiguous = false;
  double gap = 0.0;  // interlines, accidental right edge → head left edge
  double dy = 0.0;   // interlines, reference point → head centre
};

struct AccidentalRecognitionResult {
  std::vector<Accidental> accidentals;
  std::vector<AccidentalCandidate> candidates;
  std::vector<AccidentalNoteheadAssociation> associations;
  /// Noteheads lying inside a recognised accidental (a flat's bowl or a
  /// natural's centre taken for a head); the pipeline removes them.
  std::vector<SymbolId> noteheads_inside;
  std::vector<std::string> warnings;
  double elapsed_ms = 0.0;
};

/// Measured features of one isolated glyph (a binary mask, ink = 255) and
/// its class scores; exposed for localized recognition and tests.
struct AccidentalClassification {
  AccidentalType type = AccidentalType::kUnknown;
  double score = 0.0;
  std::array<double, 5> scores{};
  std::array<double, 5> structural{};
  std::array<double, 5> templates{};
  int strokes = 0;
  int holes = 0;
  /// Reference point relative to the mask's top-left corner.
  Point reference;
  /// Part of the mask that was classified (mask coordinates): the ink's
  /// bounding box.
  cv::Rect core;
};
AccidentalClassification classifyAccidentalGlyph(const cv::Mat& mask, double interline, double template_weight = 0.35);

/// Finds accidentals among the ink not explained by the earlier recognisers.
class AccidentalRecognizer {
 public:
  explicit AccidentalRecognizer(AccidentalRecognitionConfig config = {});
  [[nodiscard]] const AccidentalRecognitionConfig& config() const noexcept { return config_; }
  /// `noteheads`, `stems` and `clefs` come from the earlier stages (may be
  /// empty); `occupied` holds boxes of other recognised symbols (beams,
  /// flags, rests) whose ink is ignored.
  [[nodiscard]] Result<AccidentalRecognitionResult> recognize(const RecognitionInput& input,
                                                              const NoteheadDetectionResult& noteheads,
                                                              const StemDetectionResult& stems,
                                                              const ClefRecognitionResult& clefs,
                                                              const std::vector<BoundingBox>& occupied = {}) const;

 private:
  AccidentalRecognitionConfig config_;
};

// --- graph-level helpers (used by the pipeline, correction and exports) -----------

/// Reference point of an accidental symbol of the given class and box.
Point accidentalReferencePoint(AccidentalType type, const BoundingBox& box);

/// Score of `accidental` (class `type`, box, reference) altering `head`:
/// 0 when implausible (head not to the right, too far, or at another
/// height). `gap`/`dy` receive the measurements (interlines).
double accidentalHeadScore(AccidentalType type, const BoundingBox& accidental, const BoundingBox& head,
                           Point head_center, double interline, const AccidentalRecognitionConfig& config,
                           double* gap = nullptr, double* dy = nullptr);

/// Association state of an accidental symbol in a graph.
AccidentalAssociation accidentalAssociationStatus(const SymbolGraph& graph, const MusicalSymbol& accidental);
/// Context recorded on an accidental symbol (attribute "context").
AccidentalContext accidentalContextOf(const MusicalSymbol& accidental);

}  // namespace navasync
