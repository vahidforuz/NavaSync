#pragma once

// Step 15: musical pitch and octave of the recognised noteheads.
//
// A derived interpretation, like measures (step 12), musical context
// (step 13) and the extended staff geometry (step 14): it is rebuilt from
// the corrected symbol graph whenever it is needed and never stored in the
// graph, so it cannot go stale. Inputs:
//
//   * staff assignment and staff-relative position: buildExtendedStaffGeometry()
//     (works with or without detected ledger lines: positions come from the
//     local staff geometry, ledger lines add evidence when present);
//   * clef and key in effect: MusicalContextResolutionResult::contextAt()
//     (step 13; clef changes, key changes, cancellations, cross-system and
//     cross-page inheritance are resolved there);
//   * local accidentals: accidental → notehead relationships (step 11);
//   * measures (accidental state resets): MeasureStructure (step 12);
//   * manual pitch overrides: notehead attributes (see kPitch* below), so
//     they are ordinary corrections (undo/redo, persistence, reconciliation).
//
// Positions: bottom staff line 0, first space 1, middle line 4, top line 8,
// first ledger line above 10, below -2. Durations are not computed (step 16).

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "navasync/common/result.hpp"
#include "navasync/models/staff.hpp"
#include "navasync/models/symbol.hpp"
#include "navasync/recognition/context/musical_context.hpp"
#include "navasync/recognition/duration/duration_model.hpp"
#include "navasync/recognition/ledger/ledger_lines.hpp"
#include "navasync/recognition/measure/measure.hpp"
#include "navasync/recognition/symbol_recognition.hpp"

namespace navasync {

// --- pitch arithmetic ----------------------------------------------------------------

/// Diatonic steps C=0, D=1, E=2, F=3, G=4, A=5, B=6.
char stepLetter(int step) noexcept;
/// 'A'..'G' (either case); nullopt otherwise.
std::optional<int> parseStepLetter(char letter) noexcept;

/// Diatonic index = 7 × octave + step (C4 = 28).
constexpr int diatonicIndex(int step, int octave) noexcept { return 7 * octave + step; }

/// Diatonic index of the bottom staff line for a clef ("treble" E4, "bass"
/// G2, "alto" F3, "tenor" D3); nullopt for unknown or unsupported clefs
/// (never substituted by treble).
std::optional<int> clefBottomLineIndex(std::string_view clef) noexcept;

/// Step and octave at a staff position under a clef (bottom-line index).
struct DiatonicPitch {
  int step = 0;
  int octave = 0;
};
DiatonicPitch pitchAtPosition(int bottom_line_index, int position) noexcept;

/// Alteration a key signature (fifths, -7..+7) gives to a step, in every octave.
int keyAlteration(int fifths, int step) noexcept;

/// Unbounded MIDI value 12 × (octave + 1) + pitch class + alteration.
int midiValue(int step, int octave, int alter) noexcept;
/// MIDI note number when within 0..127, nullopt otherwise (never clamped).
std::optional<int> midiNote(int step, int octave, int alter) noexcept;

/// "C4", "F#5", "Bb3", "C##4", "Dbb4"; "B?4" when the alteration is unknown.
std::string pitchName(int step, int octave, std::optional<int> alter);

// --- manual pitch overrides (notehead attributes) -------------------------------------

/// Overridden pitch of a notehead: step (0..6), octave and alteration (-2..2).
inline constexpr std::string_view kPitchStepAttr = "pitch_step";
inline constexpr std::string_view kPitchOctaveAttr = "pitch_octave";
inline constexpr std::string_view kPitchAlterAttr = "pitch_alter";
/// 1: the pitch was changed by the user (an explicit override).
inline constexpr std::string_view kPitchOverrideAttr = "pitch_override";
/// 1: the user confirmed the pitch (the stored pitch is kept even when the
/// automatic interpretation changes later).
inline constexpr std::string_view kPitchVerifiedAttr = "pitch_verified";

// --- interpreted notes ------------------------------------------------------------

enum class PitchStatus : int {
  kResolved = 0,   // step, octave and alteration determined
  kAmbiguous = 1,  // a best reading with alternatives (position, staff, key, accidental)
  kUnresolved = 2, // critical information missing (staff, clef)
};
std::string_view toString(PitchStatus s) noexcept;

/// Source of the alteration (and of the whole pitch for overrides).
enum class PitchSource : int {
  kManualOverride = 0,     // the user changed the pitch
  kVerified = 1,           // the user confirmed a pitch
  kLocalAccidental = 2,    // an accidental written on this notehead
  kMeasureAccidental = 3,  // an earlier accidental in the measure, same step and octave
  kKeySignature = 4,       // the key signature alters this step
  kNatural = 5,            // a known key that leaves this step unaltered
  kUnknown = 6,            // alteration not determined
};
std::string_view toString(PitchSource s) noexcept;

/// Evidence for the staff-relative position.
enum class PositionEvidence : int {
  kStaffLines = 0,     // inside the staff (or the adjacent spaces)
  kLedgerLines = 1,    // every needed ledger line observed (detected or manual)
  kStaffGeometry = 2,  // outside the staff, extrapolated from the staff geometry
  kNone = 3,           // no staff
};
std::string_view toString(PositionEvidence e) noexcept;

/// An alternative reading of a note.
struct PitchCandidate {
  int staff_index = -1;
  int position = 0;
  std::optional<std::string> clef;
  int step = 0;
  int octave = 0;
  std::optional<int> alter;
  std::optional<int> midi;
  std::string name;
  /// "position", "staff", "key_signature", "accidental", "simultaneous_accidental".
  std::string reason;
  double score = 0.0;  // 0..1, relative plausibility
};

struct InterpretedNote {
  std::string id;  // "note_" + notehead id (stable while the notehead exists)
  SymbolId notehead;
  std::size_t page_index = 0;
  int system_index = -1;
  int staff_index = -1;
  std::string measure_id;  // empty when the notehead has no measure
  int logical_measure_index = 0;
  BoundingBox bounds, original_bounds;
  Point center, original_center;

  // Staff-relative position.
  double continuous_position = 0.0;
  int position = 0;
  double residual = 0.0;
  double position_uncertainty = 0.0;  // 0..1
  PositionEvidence position_evidence = PositionEvidence::kNone;
  std::vector<SymbolId> ledger_lines;
  std::vector<int> inferred_ledger_positions;
  StaffAssignmentStatus staff_assignment = StaffAssignmentStatus::kUnassigned;

  // Context in effect (step 13).
  std::string context_id;
  std::optional<std::string> clef;
  std::string clef_source;
  std::optional<int> fifths;
  std::string key_source;

  // Pitch.
  std::optional<int> step;
  std::optional<int> octave;
  std::optional<int> alter;
  std::optional<int> midi;
  bool midi_out_of_range = false;
  std::string name;  // "Bb4", "B?4" or "unknown"
  PitchSource source = PitchSource::kUnknown;
  std::optional<SymbolId> accidental;            // written on this notehead
  bool courtesy_accidental = false;
  std::optional<SymbolId> carried_from;          // note whose accidental applies (measure state)

  /// Step 16: written duration (null until durations are interpreted;
  /// independent of the pitch status).
  std::optional<NoteDuration> duration;

  // Manual correction.
  bool manual_override = false;
  bool verified = false;
  /// Step 16.6: inserted by the user in the digital score (no notehead in
  /// the image; `notehead` is the "E" event id).
  bool inserted = false;
  /// Step 16.6: accidental the user asked to show (-2..2, 0 = natural sign).
  std::optional<int> written_accidental;
  /// The automatic reading when an override or verification replaces it.
  std::optional<std::string> automatic_name;

  double confidence = 0.0;
  PitchStatus status = PitchStatus::kUnresolved;
  std::vector<PitchCandidate> alternatives;
  /// Explanations (why a pitch is ambiguous or unresolved, conflicts).
  std::vector<std::string> warnings;
};

struct PitchInterpretationConfig {
  /// |residual| above this keeps the neighbouring position as an alternative.
  double ambiguous_residual = 0.3;
  /// Ledger line detection ran on the page: a missing ledger line is then a
  /// warning (otherwise positions outside the staff are simply measured
  /// from the staff geometry).
  bool ledger_evidence_expected = false;
  /// Two noteheads overlapping by this fraction of the narrower width are
  /// simultaneous (their accidentals do not order each other).
  double simultaneous_overlap = 0.3;

  [[nodiscard]] Status validate() const;
};

struct PitchInterpretation {
  std::size_t page_index = 0;
  std::vector<InterpretedNote> notes;  // reading order (staff, x)
  std::vector<std::string> warnings;

  [[nodiscard]] const InterpretedNote* find(const SymbolId& notehead) const;
  [[nodiscard]] const InterpretedNote* find(std::string_view note_id) const;
  [[nodiscard]] int count(PitchStatus status) const;
};

/// Interprets every notehead of a page. `context` is the resolved musical
/// context (document-wide or of this page; nullptr: no context, every
/// pitch unresolved). Reads only.
Result<PitchInterpretation> interpretPitches(const SymbolGraph& graph, const StaffDetectionResult& staves,
                                             const CoordinateTransform& transform, std::size_t page_index,
                                             const MeasureStructure& measures,
                                             const MusicalContextResolutionResult* context,
                                             const PitchInterpretationConfig& config = {});

/// Attributes of a manual pitch override (for an "update" edit operation).
/// `verified_only`: a confirmation of the given pitch rather than a change.
std::vector<std::pair<std::string, double>> pitchOverrideAttributes(int step, int octave, int alter,
                                                                    bool verified_only);

// --- exports -----------------------------------------------------------------------

/// navasync.interpreted_notes/1
std::string interpretedNotesToJson(const PitchInterpretation& p, int indent = 2);
/// navasync.pitch_candidates/1: alternatives of every ambiguous or unresolved note.
std::string pitchCandidatesToJson(const PitchInterpretation& p, int indent = 2);
/// navasync.pitch_report/1: counts by status, source and evidence; unresolved
/// notes with reasons; manual overrides.
std::string pitchReportToJson(const PitchInterpretation& p, int indent = 2);
/// navasync.interpretation_report/1: per staff and measure the notes in
/// order with the context in effect; duration explicitly unresolved.
std::string interpretationReportToJson(const PitchInterpretation& p, const MusicalContextResolutionResult* context,
                                       int indent = 2);

/// 15_pitch_interpretation.png: the pitch name next to every notehead,
/// coloured by status (resolved green, ambiguous orange, unresolved red,
/// manual blue, marked "*"); labels are placed to avoid overlaps.
Result<cv::Mat> drawPitchOverlay(const OverlayBackground& background, const PitchInterpretation& pitches,
                                 double interline);

}  // namespace navasync
