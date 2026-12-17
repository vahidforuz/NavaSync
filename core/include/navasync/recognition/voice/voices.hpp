#pragma once

// Step 17: chords, voices and the rhythmic timeline of each staff-measure.
//
// Derived (like pitch and duration) from the corrected symbol graph, never
// stored as a second model. Per staff and measure, the interpreted notes
// and rests are grouped into rhythmic events:
//   * a chord is the noteheads of one firm stem (several heads on one stem,
//     displaced seconds included), a manual chord group (kEventChordAttr on
//     noteheads or inserted events) or stemless heads (whole notes,
//     breves) of the same duration that are vertically aligned. Horizontal
//     proximity alone never makes a chord: stemmed heads on different stems
//     are separate events (other voices or sequential notes);
//   * each event gets a voice. Evidence: manual voice attributes first,
//     then stem direction (up: voice 1, down: voice 2) in measures with
//     simultaneous events, beam groups (one voice per group), pitch of
//     stemless events against the simultaneous ones, rest height, and
//     simultaneous events in one voice moved to further voices (3, 4, ...;
//     the model has no maximum). Uncertain assignments keep their notes and
//     are marked ambiguous with a lower confidence;
//   * onsets are exact rationals (quarter notes from the measure start):
//     each voice accumulates its own durations; a voice's first event is
//     aligned with a simultaneous event of an earlier voice, else starts
//     the measure. Disagreements with the horizontal alignment are
//     reported, not repaired.
// Rhythmic completeness is checked per voice; chord members count once.
//
// Manual corrections are attributes carried by the generic correction set:
// kVoiceAttr (voice number on a notehead, rest or inserted event),
// kEventChordAttr (chord group) and kChordSeparateAttr (a notehead taken out
// of its stem's chord).

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "navasync/models/staff.hpp"
#include "navasync/models/symbol.hpp"
#include "navasync/recognition/duration/duration_model.hpp"

namespace navasync {

struct PitchInterpretation;
struct DurationInterpretation;
struct InterpretedNote;

/// Manual voice of a notehead, rest or inserted event (1, 2, ...).
inline constexpr std::string_view kVoiceAttr = "voice";
/// 1: the notehead is its own event, not part of its stem's chord.
inline constexpr std::string_view kChordSeparateAttr = "chord_separate";
/// Largest voice number accepted from a request (the model has no limit).
inline constexpr int kMaxVoiceNumber = 16;

/// One rhythmic event of a staff-measure: a note, a chord or a rest.
struct RhythmicEvent {
  /// Stable while its lowest member exists: "ev_" + member id.
  std::string id;
  std::size_t page_index = 0;
  int system_index = -1;
  int staff_index = -1;
  std::string measure_id;
  /// Notes ("note_..." ids of InterpretedNote), lowest pitch first.
  std::vector<std::string> notes;
  std::vector<SymbolId> noteheads;  // same order
  /// The rest ("rest_..." id), when this is a rest event.
  std::optional<std::string> rest;
  std::optional<SymbolId> rest_symbol;

  /// "" (single note or rest), "stem", "manual" or "alignment".
  std::string chord_source;
  double chord_confidence = 1.0;

  int voice = 1;
  /// "single" (one voice), "stem", "beam", "pitch", "rest_position",
  /// "overlap" (moved to a further voice), "manual".
  std::string voice_source = "single";
  double voice_confidence = 1.0;
  bool voice_ambiguous = false;
  /// Stem direction: +1 up, -1 down, 0 none (rests, whole notes).
  int stem_direction = 0;

  /// Onset from the measure start, in quarter notes (nullopt: an earlier
  /// event of the voice has no duration).
  std::optional<Rational> onset;
  std::optional<Rational> duration;
  double x = 0, left = 0, right = 0;
  std::vector<std::string> warnings;

  [[nodiscard]] bool isChord() const { return notes.size() >= 2; }
  [[nodiscard]] bool isRest() const { return rest.has_value(); }
};

/// Rhythm of one voice of a staff-measure.
struct VoiceRhythm {
  int voice = 1;
  int events = 0;
  /// End of the voice's last event (onset + duration).
  std::optional<Rational> end;
  /// complete | incomplete | overfilled | unknown_meter | unresolved_events
  std::string status;
};

struct VoiceReconstructionConfig {
  /// Horizontal overlap (fraction of the narrower) making two events simultaneous.
  double simultaneous_overlap = 0.3;
  /// Overlap of stemless heads forming a chord.
  double stemless_chord_overlap = 0.5;
};

/// Groups the interpreted notes and rests of `d`'s page into events, assigns
/// voices and onsets (d.events) and refines d.measures of staff-measures
/// with several voices or with chords found here (others keep their
/// sequential reading). `heads_of_stem`: firm notehead-stem links.
void reconstructVoices(const SymbolGraph& graph, const StaffDetectionResult& staves, const PitchInterpretation& notes,
                       DurationInterpretation& d, const std::map<SymbolId, std::vector<SymbolId>>& heads_of_stem,
                       const VoiceReconstructionConfig& config = {});

/// Manual voice of a symbol (kVoiceAttr >= 1), if any.
std::optional<int> manualVoice(const MusicalSymbol& s);

/// Chord key of a note: its manual chord group (kEventChordAttr), else its
/// firm stem unless separated (kChordSeparateAttr); nullopt for a note that
/// is its own event (stemless heads are grouped by alignment separately).
std::optional<SymbolId> chordKeyOf(const SymbolGraph& graph, const InterpretedNote& n,
                                   const std::map<SymbolId, std::vector<SymbolId>>& heads_of_stem);

/// "complete", "incomplete", ... of one voice ending at `end`.
std::string voiceStatus(const std::optional<Rational>& end, const std::optional<Rational>& capacity, bool unresolved);

}  // namespace navasync
