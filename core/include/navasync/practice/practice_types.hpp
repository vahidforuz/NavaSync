#pragma once

// Step 24: score-aware performance evaluation. Plain data shared by the score
// clock, the alignment / evaluation engine, the scoring and the C ABI. No
// audio capture and no score interpretation here: the expected notes come
// from the digital score timeline (built by the app from the Follow Score
// timeline), detections from the step 23 pitch detector.

#include <cstdint>
#include <string>
#include <vector>

namespace navasync::practice {

/// Guided: the musician follows the metronome / Follow Score clock; the
/// cursor advances with musical time. Free (experimental): the cursor
/// advances with the performance; no absolute rhythm evaluation.
enum class PracticeMode : int { kGuided = 0, kFree = 1 };

/// One expected event of the selected staff / voice (notes and rests).
struct ExpectedNote {
  std::string key;           ///< stable id of the score symbol ("page|symbol")
  int measure = 0;           ///< measure number as shown in the score
  int measure_index = 0;     ///< ordinal of the measure in the timeline
  bool rest = false;
  int midi = -1;             ///< sounding MIDI note; −1 unknown
  double onset_q = 0.0;      ///< score position, quarter notes from the score start
  double duration_q = 0.0;   ///< effective duration, quarter notes
  /// False: the note is part of the timeline but not evaluated (unknown
  /// pitch or duration, unverified OMR in Strict mode, chord, ...): nothing
  /// played there is penalised, and it is reported with `exclusion`.
  bool evaluable = true;
  std::string exclusion;
  /// The next expected note has the same pitch without a rest in between,
  /// and the score model has no tie information: tie or repetition cannot
  /// be told apart, so a missing re-attack is uncertain, not missed.
  bool tie_or_repeat_ambiguous = false;
  bool duration_estimated = false;  ///< duration estimated by the timeline (Flexible)
};

/// Musical time of a measure of the session (Guided mode tempo map).
struct TimelineMeasure {
  int number = 0;               ///< as shown in the score
  double start_q = 0.0;
  double length_q = 0.0;
  double ms_per_quarter = 0.0;  ///< at the session tempo
  double beat_q = 1.0;          ///< metronome pulse in quarter notes (local beat)
};

/// What is graded (step 24.5). The flags are independent; at least one must be
/// set. A disabled criterion is never judged: it has no verdicts, no errors,
/// no weight, and nothing waits for it. The score model is unaffected:
/// expected pitches, onsets and durations still drive the clock and matching.
struct EvaluationCriteria {
  bool pitch = true;
  bool timing = true;     ///< note onsets (Guided only)
  bool duration = false;  ///< held length (Guided only)
  bool any() const noexcept { return pitch || timing || duration; }
};

struct PracticeConfig {
  PracticeMode mode = PracticeMode::kGuided;
  EvaluationCriteria criteria;
  double reference_a4 = 440.0;
  // Timing (Guided): tolerance = clamp(fraction × local beat, min, max).
  double timing_tolerance_beats = 0.15;
  double timing_tolerance_min_ms = 40.0;
  double timing_tolerance_max_ms = 140.0;
  double significant_timing_factor = 2.5;  ///< beyond factor × tolerance: significantly early/late
  /// Search window for a note's attack: ± this many beats, at most max_ms.
  double search_window_beats = 1.0;
  double search_window_max_ms = 900.0;
  // Intonation classes (absolute mean deviation, cents).
  double intonation_excellent_cents = 10.0;
  double intonation_good_cents = 20.0;
  double intonation_fair_cents = 35.0;
  /// "In tune" for the intonation accuracy metric.
  double intonation_tolerance_cents = 20.0;
  // Duration: |detected − expected| ≤ max(fraction × expected, min_ms).
  double duration_tolerance = 0.20;
  double duration_tolerance_min_ms = 70.0;
  /// Detected notes below this average confidence are uncertain.
  double min_confidence = 0.80;
  /// Total compensation subtracted from detected times (ms): the detector's
  /// measured onset bias plus the user's calibration.
  double latency_compensation_ms = 0.0;
  /// Use the expected note to resolve octave ambiguities with acoustic
  /// evidence (never to change a note's pitch class).
  bool score_aware = true;
  /// Short detections at metronome click positions are not extra notes.
  bool reject_metronome_clicks = true;
  // Scoring: relative weights, normalised over the enabled criteria.
  // Intonation is not a criterion of its own: it is reported with Pitch and
  // counts in the overall score only when given a weight.
  double weight_pitch = 40.0, weight_rhythm = 30.0, weight_intonation = 0.0, weight_duration = 10.0;
  double extra_penalty_scale = 50.0;  ///< points per extra note relative to played notes (see scoring)
  double extra_penalty_max = 15.0;
  int min_evaluated_notes = 4;
  double min_coverage = 0.5;
  /// Number of measured notes a metric needs to be available.
  int min_metric_notes = 3;

  /// Empty when valid, otherwise the reasons.
  std::string validate() const;
};

enum class PitchVerdict : int {
  kPending = 0,
  kCorrect,
  kWrongNote,
  kOctaveError,
  kMissed,
  kUncertain,     ///< sound present but no reliable pitch, signal lost, tie ambiguity
  kNotEvaluated,  ///< excluded from evaluation (score information unreliable)
  kPlayed,        ///< played, pitch not graded (Pitch criterion disabled)
};

enum class TimingVerdict : int {
  kPending = 0,
  kOnTime,
  kEarly,
  kLate,
  kVeryEarly,
  kVeryLate,
  kUncertain,
  kNotEvaluated,  ///< criterion disabled, missed note, excluded note, or Free mode
};

enum class IntonationVerdict : int {
  kPending = 0,
  kExcellent,
  kGood,
  kFair,          ///< "needs improvement"
  kPoor,
  kUncertain,     ///< too few stable frames
  kNotEvaluated,  ///< Pitch criterion disabled, wrong pitch, missed, excluded
};

enum class DurationVerdict : int {
  kPending = 0,
  kCorrect,
  kTooShort,
  kTooLong,
  kUncertain,     ///< offset not reliable (tie/repeat ambiguity, open note, low confidence)
  kNotEvaluated,  ///< disabled, missed, excluded, Free mode
};

const char* pitchVerdictKey(PitchVerdict v) noexcept;
const char* timingVerdictKey(TimingVerdict v) noexcept;
const char* intonationVerdictKey(IntonationVerdict v) noexcept;
const char* durationVerdictKey(DurationVerdict v) noexcept;

/// Evaluation of one expected note. Provisional until `final`.
struct NoteResult {
  int index = 0;  ///< into the expected notes
  bool final = false;
  PitchVerdict pitch = PitchVerdict::kPending;
  TimingVerdict timing = TimingVerdict::kPending;
  IntonationVerdict intonation = IntonationVerdict::kPending;
  DurationVerdict duration = DurationVerdict::kPending;
  int64_t detected_id = -1;     ///< matched detected note (detector note id), −1 none
  int raw_midi = -1;            ///< score-independent detection
  int detected_midi = -1;       ///< after score-aware resolution (== raw unless corrected)
  bool context_corrected = false;
  double expected_hz = 0.0;
  double detected_hz = 0.0;     ///< robust mean of the note's stable frames
  double cents = 0.0;           ///< detected vs expected sounding pitch (correct pitch only)
  double cents_spread = 0.0;    ///< standard deviation of the frames (vibrato, instability)
  int intonation_frames = 0;
  double confidence = 0.0;      ///< detector confidence of the matched note
  double timing_error_ms = 0.0; ///< detected − expected onset (compensated)
  double expected_duration_ms = 0.0;
  double detected_duration_ms = 0.0;
  double duration_error = 0.0;  ///< (detected − expected) / expected
  double alignment_confidence = 0.0;  ///< 0..1
  std::string reason;           ///< short explanation for uncertain / excluded results
  uint64_t revision = 0;        ///< evaluator revision of the last change
};

/// A detected note that matches no expected note.
struct ExtraNote {
  int64_t detected_id = -1;
  int midi = -1;
  double onset_q = 0.0;
  double onset_ms = 0.0;        ///< detector stream time
  double duration_ms = 0.0;
  double confidence = 0.0;
  int measure = 0;              ///< measure number where it started (0 outside)
  bool during_rest = false;     ///< over an expected rest
  bool final = false;
};

/// A scoring metric; unavailable metrics are never counted as zero.
struct Metric {
  bool enabled = true;     ///< its criterion is selected (and exists in this mode)
  bool available = false;
  double percent = 0.0;
  int measured = 0;   ///< notes in the denominator
  int good = 0;       ///< notes in the numerator
  double weight = 0.0;          ///< configured weight
  double effective_weight = 0.0;///< after redistribution (0 when unavailable)
};

struct MeasureSummary {
  int number = 0;
  int expected = 0, evaluated = 0, correct = 0, wrong = 0, octave = 0, missed = 0, uncertain = 0, excluded = 0;
  int played = 0;  ///< played, pitch not graded
  int early = 0, late = 0, intonation_problems = 0, short_notes = 0, long_notes = 0, extras = 0;
};

struct PerformanceSummary {
  EvaluationCriteria criteria;  ///< graded in this session
  int expected_notes = 0;   ///< notes (not rests) in the evaluated range
  int evaluated_notes = 0;  ///< judged: played or missed (not uncertain, not excluded)
  int pending = 0;
  int correct = 0, wrong = 0, octave_errors = 0, missed = 0, uncertain = 0, excluded = 0;
  int played = 0;           ///< played, pitch not graded (Pitch criterion disabled)
  int extra_notes = 0, ignored_clicks = 0;
  int early = 0, late = 0, very_early = 0, very_late = 0, on_time = 0;
  int context_corrections = 0;
  Metric pitch, rhythm, intonation, duration;
  double coverage = 0.0;          ///< evaluated / expected
  bool insufficient_data = true;
  double overall = 0.0;           ///< valid only when !insufficient_data
  double extra_penalty = 0.0;
  double mean_timing_error_ms = 0.0;   ///< signed, over played notes
  double mean_cents = 0.0;             ///< signed, over correct notes with intonation
  std::string weight_note;        ///< explains redistributed weights
  std::vector<MeasureSummary> measures;
};

}  // namespace navasync::practice
