#pragma once

// Step 16.6: musical editing of the digital score.
//
// The authoritative score stays the corrected symbol graph of each page:
//   * recognised notes and rests are edited through their existing manual
//     overrides (pitch_* and duration_* attributes) and deleted through the
//     ordinary deletion records, so recognition reruns keep the edits;
//   * notes and rests the user inserts are SymbolType::kMusicalEvent
//     symbols ("E" ids, origin manual) with explicit pitch and duration
//     attributes. They have no image evidence: their box is empty and their
//     centre only orders them within their staff and measure (it is not a
//     rhythmic onset and not a position in the image).
// This header holds the pure musical computations; Session::musicEdit
// turns requests into one correction transaction (one undo step).

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "navasync/models/staff.hpp"
#include "navasync/models/symbol.hpp"
#include "navasync/recognition/context/musical_context.hpp"
#include "navasync/recognition/measure/measure.hpp"
#include "navasync/recognition/pitch/pitch.hpp"

namespace navasync {

/// Logical measure index of an inserted event when it was inserted (to
/// detect a measure change after barlines were re-recognised).
inline constexpr std::string_view kEventMeasureAttr = "event_measure_index";
/// Accidental the user asked to show on a note (-2..2; 0 = natural sign).
/// Absent: accidentals follow from the key and the measure.
inline constexpr std::string_view kWrittenAccidentalAttr = "written_accidental";

/// Step 16.7: inserted notes with the same value of this attribute (in one
/// staff-measure) form one chord (they have no stem to share).
inline constexpr std::string_view kEventChordAttr = "event_chord";

/// Chord key of an inserted note (kMusicalEvent with kEventChordAttr): a
/// synthetic id that never collides with a real stem id; nullopt otherwise.
std::optional<SymbolId> eventChordKey(const SymbolGraph& graph, const SymbolId& notehead);

struct SpelledPitch {
  int step = 0;
  int octave = 0;
  int alter = 0;
  bool operator==(const SpelledPitch&) const = default;
};

/// Step and octave `steps` diatonic steps away (octaves carried).
DiatonicPitch shiftDiatonic(int step, int octave, int steps) noexcept;

/// The pitch `semitones` away, spelled: a natural when there is one, else a
/// sharp or a flat — sharps in sharp keys, flats in flat keys, and with no
/// (or an unknown) key, sharps upwards and flats downwards. Nullopt outside
/// MIDI 0..127.
std::optional<SpelledPitch> shiftChromatic(int step, int octave, int alter, int semitones,
                                           std::optional<int> fifths) noexcept;

/// Alteration in effect for `step`/`octave` at `x` in a staff-measure: the
/// last earlier note of that step and octave in the measure, else the key
/// signature; nullopt when the key is unknown and no earlier note decides.
/// `exclude` (the edited note itself) is ignored.
std::optional<int> contextualAlteration(const PitchInterpretation& notes, int staff, std::string_view measure_id,
                                        double x, int step, int octave, std::optional<int> fifths,
                                        const SymbolId& exclude);

/// Staff position (bottom line 0, top line 8) of a pitch under a clef.
std::optional<int> positionOfPitch(std::string_view clef, int step, int octave) noexcept;

/// Pitch at a staff position under a clef; nullopt for unknown clefs.
std::optional<DiatonicPitch> pitchOfPosition(std::string_view clef, int position) noexcept;

/// True for pitches with a MIDI number 0..127 and an alteration -2..2.
bool pitchSupported(int step, int octave, int alter) noexcept;

/// Ordering x for an event inserted in a measure between its neighbours:
/// `xs` are the x of the staff's events in the measure (any order),
/// `anchor` the x of the event it goes after (or before, `before`), none:
/// at the end of the measure. Midpoints keep later insertions possible.
double insertionX(double measure_left, double measure_right, std::vector<double> xs, std::optional<double> anchor,
                  bool before);

/// Appends the inserted notes of a page (kMusicalEvent "note") as
/// interpreted notes (manual pitch, no position evidence) and applies the
/// requested written accidentals of every note; keeps reading order.
void appendInsertedNotes(const SymbolGraph& graph, const StaffDetectionResult& staves, std::size_t page_index,
                         const MeasureStructure& measures, const MusicalContextResolutionResult* context,
                         PitchInterpretation& notes);

}  // namespace navasync
