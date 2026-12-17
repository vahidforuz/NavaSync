#pragma once

// Step 16: musical duration interpretation.
//
// Derived, like pitch (step 15), from the corrected symbol graph: notehead
// class (step 6), stem links (step 7), beams and flags per stem (step 8),
// rests (step 10), augmentation dots (this step), measures (step 12) and the
// effective time signature (step 13). Each note's duration is computed from
// its own stem; beams are counted per stem (distinct heights), never per
// group; a flag overlapping a beam is not counted twice. Pitch and duration
// are resolved independently: a note keeps its pitch when its duration is
// unresolved and vice versa.
//
// Manual duration corrections are notehead / rest attributes
// (duration_type, duration_dots, duration_tuplet_actual,
// duration_tuplet_normal, duration_full_measure, duration_override,
// duration_verified) carried by the generic correction set.

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "navasync/common/result.hpp"
#include "navasync/models/staff.hpp"
#include "navasync/models/symbol.hpp"
#include "navasync/recognition/context/musical_context.hpp"
#include "navasync/recognition/duration/duration_model.hpp"
#include "navasync/recognition/measure/measure.hpp"
#include "navasync/recognition/pitch/pitch.hpp"
#include "navasync/recognition/voice/voices.hpp"

namespace navasync {

inline constexpr std::string_view kDurationTypeAttr = "duration_type";        // NoteType value
inline constexpr std::string_view kDurationDotsAttr = "duration_dots";
inline constexpr std::string_view kDurationTupletActualAttr = "duration_tuplet_actual";
inline constexpr std::string_view kDurationTupletNormalAttr = "duration_tuplet_normal";
inline constexpr std::string_view kDurationFullMeasureAttr = "duration_full_measure";  // rests
/// Rests: number of measures of a multi-measure rest (>= 2; not detected automatically).
inline constexpr std::string_view kDurationMultiMeasureAttr = "duration_multi_measure";
inline constexpr std::string_view kDurationOverrideAttr = "duration_override";
inline constexpr std::string_view kDurationVerifiedAttr = "duration_verified";

/// Attributes of a manual duration: explicit override, or verification of
/// the given reading (`verified_only`).
std::vector<std::pair<std::string, double>> durationOverrideAttributes(NoteType type, int dots,
                                                                       std::optional<TupletRatio> tuplet,
                                                                       bool full_measure, bool verified_only,
                                                                       int multi_measure = 0);
/// Attribute keys of a manual duration (to remove it).
std::vector<std::string> durationOverrideKeys();

/// An interpreted rest (no pitch).
struct InterpretedRest {
  std::string id;  // "rest_" + rest id
  SymbolId rest;
  std::size_t page_index = 0;
  int system_index = -1;
  int staff_index = -1;
  std::string measure_id;
  int logical_measure_index = 0;
  BoundingBox bounds, original_bounds;
  Point center, original_center;
  std::string rest_class;  // step 10 subtype
  std::string context_id;
  std::optional<Meter> meter;
  NoteDuration duration;
  double confidence = 0.0;
};

/// Preliminary rhythm of one staff in one measure.
struct MeasureRhythm {
  std::string measure_id;
  int logical_index = 0;
  int staff_index = -1;
  int system_index = -1;
  std::optional<Meter> meter;
  std::optional<Rational> capacity;
  int notes = 0;
  int rests = 0;
  /// Rhythmic events: a chord on one stem is one event.
  int events = 0;
  int unresolved = 0;
  /// Events overlapping horizontally (voices / chords without a shared stem).
  bool simultaneous = false;
  /// Sum of the events' effective durations, only for a sequential reading.
  std::optional<Rational> total;
  /// complete | incomplete | overfilled | unknown_meter | unresolved_events |
  /// not_sequential | empty
  std::string status;
  bool possible_pickup = false;
  std::vector<std::string> warnings;
  /// Step 17: the voices of the staff-measure (one entry for a single
  /// voice). With several voices, `total` is the latest voice end and the
  /// status combines the voices (each checked on its own).
  std::vector<VoiceRhythm> voices;
};

struct DurationInterpretationConfig {
  /// Horizontal overlap (fraction of the narrower) making two events simultaneous.
  double simultaneous_overlap = 0.3;
  /// Step 17: chord and voice reconstruction.
  VoiceReconstructionConfig voices;
  /// Beams closer than this at a stem (interlines) are one rhythmic level.
  double beam_level_tolerance = 0.4;
  [[nodiscard]] Status validate() const;
};

struct DurationInterpretation {
  std::size_t page_index = 0;
  std::vector<InterpretedRest> rests;
  std::vector<MeasureRhythm> measures;
  std::vector<std::string> warnings;
  /// Step 17: rhythmic events (notes, chords, rests) with voice and onset,
  /// by staff, measure, voice and onset.
  std::vector<RhythmicEvent> events;

  [[nodiscard]] const InterpretedRest* findRest(const SymbolId& rest) const;
  /// The event holding a note ("note_..." id) or rest ("rest_..." id).
  [[nodiscard]] const RhythmicEvent* eventOf(std::string_view member_id) const;
  /// The event holding a notehead, inserted event or rest symbol.
  [[nodiscard]] const RhythmicEvent* eventOfSymbol(const SymbolId& id) const;
};

/// Interprets the durations of `notes` (filled in place: InterpretedNote::
/// duration) and of every rest of the page.
Result<DurationInterpretation> interpretDurations(const SymbolGraph& graph, const StaffDetectionResult& staves,
                                                  std::size_t page_index, const MeasureStructure& measures,
                                                  const MusicalContextResolutionResult* context,
                                                  PitchInterpretation& notes,
                                                  const DurationInterpretationConfig& config = {});

// --- exports (navasync.*/1) ---------------------------------------------------------------

std::string interpretedRestsToJson(const DurationInterpretation& d, int indent = 2);
/// Notes and rests whose duration is not resolved or has alternatives.
std::string durationCandidatesToJson(const PitchInterpretation& notes, const DurationInterpretation& d, int indent = 2);
std::string durationReportToJson(const PitchInterpretation& notes, const DurationInterpretation& d, int indent = 2);
std::string measureRhythmReportToJson(const DurationInterpretation& d, int indent = 2);
/// Augmentation dots of the graph with their notes; rejected candidates
/// when the detection result is given.
std::string augmentationDotsToJson(const SymbolGraph& graph, std::size_t page_index,
                                   const AugmentationDotResult* detection, int indent = 2);

/// Unified musical data of one page for step 16.5 (navasync.musical_data/1):
/// systems → staves → measures with the effective clef, key and time at the
/// measure start, and the notes and rests of each staff-measure in graphical
/// (x) order. Graphical order is not an onset; no voices or chords are
/// invented; unresolved events stay marked.
std::string musicalDataToJson(const StaffDetectionResult& staves, const MeasureStructure& measures,
                              const MusicalContextResolutionResult* context, const PitchInterpretation& notes,
                              const DurationInterpretation& d, int indent = 2);

/// 16_duration_interpretation.png: "F#4 · dotted quarter" / "rest · half"
/// labels coloured by duration status (resolved green, ambiguous orange,
/// unresolved red, unsupported purple, manual blue "*").
Result<cv::Mat> drawDurationOverlay(const OverlayBackground& background, const PitchInterpretation& notes,
                                    const DurationInterpretation& d, double interline);

}  // namespace navasync
