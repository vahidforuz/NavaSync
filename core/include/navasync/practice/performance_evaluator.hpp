#pragma once

// Alignment of detected notes with the expected score notes and their
// evaluation (pitch, octave, intonation, timing, duration), live and
// incremental: results are provisional until enough evidence is available,
// then final. Times are on the detector's stream clock (ms); the score
// clock maps them to musical positions (quarter notes).

#include <cstdint>
#include <deque>
#include <optional>
#include <span>
#include <vector>

#include "navasync/audio/pitch_types.hpp"
#include "navasync/practice/practice_types.hpp"

namespace navasync::practice {

/// State of the musical clock at a sample.
enum class ClockState : int { kStopped = 0, kCountIn = 1, kRunning = 2, kPaused = 3 };

/// Musical position over (detector) time, from clock samples: in Guided mode
/// the metronome's Follow Score clock (its audible position, sampled with a
/// monotonic timestamp and converted to the detector's stream time).
/// Positions between samples are interpolated; during count-in and pauses
/// the position does not advance and detections there are ignored.
class ScoreClock {
 public:
  void add(double t_ms, double quarters, ClockState state);
  void clear() { samples_.clear(); }
  bool empty() const noexcept { return samples_.empty(); }
  /// Position at `t_ms`; nullopt before the first running sample, or when
  /// the clock was not running (count-in, pause, stopped) at that time.
  std::optional<double> quartersAt(double t_ms) const;
  /// Earliest time at which the clock reached `q` while running; nullopt
  /// if not yet reached.
  std::optional<double> timeAt(double q) const;
  /// Latest position (also while paused); nullopt without a running sample.
  std::optional<double> latestQuarters() const;
  std::optional<double> latestTime() const;
  ClockState latestState() const;
  /// Whether the clock was running at `t_ms`.
  bool runningAt(double t_ms) const;
  /// Milliseconds per quarter note at score position `q`, measured from the
  /// clock itself over at least kTempoBaselineMs of running samples (follows
  /// tempo changes; robust to the jitter of individual sample times).
  /// nullopt when the clock has not run around `q`.
  std::optional<double> msPerQuarterAt(double q) const;
  static constexpr double kTempoBaselineMs = 300.0;

 private:
  /// Rate (quarters per ms) of the newest running stretch over at least
  /// kRateBaselineMs; nullopt when not running or too short.
  std::optional<double> recentRate() const;
  static constexpr double kRateBaselineMs = 50.0;
  /// quartersAt() holds the position beyond this horizon after the newest sample.
  static constexpr double kMaxExtrapolationMs = 100.0;

  struct Sample {
    double t_ms, q;
    ClockState state;
  };
  std::deque<Sample> samples_;
};

class PerformanceEvaluator {
 public:
  /// Throws std::invalid_argument for an invalid configuration or timeline
  /// (expected notes must be sorted by onset; measures by start).
  PerformanceEvaluator(std::vector<ExpectedNote> expected, std::vector<TimelineMeasure> measures,
                       PracticeConfig config);

  const PracticeConfig& config() const noexcept { return config_; }
  const std::vector<ExpectedNote>& expected() const noexcept { return expected_; }
  const std::vector<TimelineMeasure>& measures() const noexcept { return measures_; }
  ScoreClock& clock() noexcept { return clock_; }
  const ScoreClock& clock() const noexcept { return clock_; }

  /// Detector output (stream time). Frames are kept for intonation and for
  /// telling missed notes from unreliable detection.
  void addFrames(std::span<const audio::PitchFrame> frames);
  /// Completed note events.
  void addNotes(std::span<const audio::NoteEvent> notes);
  /// The note sounding now (provisional), or none.
  void setOpenNote(const std::optional<audio::NoteEvent>& note);
  /// The microphone signal was lost (interruption) from `from_ms` to `to_ms`.
  void markSignalLoss(double from_ms, double to_ms);

  /// Re-aligns the open part of the performance at stream time `now_ms` and
  /// finalises what can no longer change. Cheap: only the unfinished window.
  void update(double now_ms);
  /// End of the session: every pending result becomes final.
  void finish(double now_ms);

  const std::vector<NoteResult>& results() const noexcept { return results_; }
  const std::vector<ExtraNote>& extras() const noexcept { return extras_; }
  /// Increases with every change of a result or extra note.
  uint64_t revision() const noexcept { return revision_; }
  /// Index of the expected note to play now (Guided: at the clock position;
  /// Free: the next unmatched note); −1 when finished or not started.
  int currentIndex() const noexcept { return current_; }
  /// Last measured cost of one update (ms; wall clock).
  double lastUpdateMs() const noexcept { return last_update_ms_; }
  double maxUpdateMs() const noexcept { return max_update_ms_; }
  int64_t ignoredDetections() const noexcept { return ignored_; }

  PerformanceSummary summary() const;

  /// Octave-ambiguity resolution (step 24.4), exposed for tests and the
  /// benchmark: the MIDI note to use for `raw_midi` given the expected note
  /// and the note's frames. Only ±12 differences are ever changed, and only
  /// with acoustic evidence; anything else returns `raw_midi`.
  static int resolveWithContext(int raw_midi, int expected_midi, std::span<const audio::PitchFrame> frames);

 private:
  struct Detected {
    audio::NoteEvent note;
    double onset_ms = 0.0;   ///< compensated
    double offset_ms = 0.0;  ///< compensated
    double onset_q = 0.0;
    bool consumed = false;
    bool open = false;
    bool click = false;
  };
  struct Match {
    int expected = -1, detected = -1;
  };

  void ingest(const audio::NoteEvent& n, bool open);
  /// Musical position of a detection's (compensated) onset; nullopt when it
  /// is to be ignored (count-in noodling, pause).
  std::optional<double> onsetQuarters(double onset_ms, double offset_ms) const;
  /// Musical time a detection may still need to arrive (min note + release).
  double settleQ(double q) const;
  void align(double now_q, double now_ms);
  void alignFree(double now_ms);
  void evaluate(int i, int d, bool final, double now_ms);
  void finaliseMissed(int i);
  void finaliseExtra(int d);
  void setResult(int i, NoteResult r);
  double msPerQuarter(double q) const;
  double beatMs(double q) const;
  double toleranceMs(double q) const;
  double windowQ(int i) const;
  /// Weight of the attack distance (relative to the window) in the matching.
  double timingCostWeight() const noexcept;
  int measureAt(double q) const;
  bool isClick(const Detected& d) const;
  std::vector<audio::PitchFrame> framesBetween(double from_ms, double to_ms) const;
  double pitchCost(int i, const Detected& d) const;

  std::vector<ExpectedNote> expected_;
  std::vector<int> notes_;  ///< indices of expected notes that are not rests
  std::vector<TimelineMeasure> measures_;
  PracticeConfig config_;
  ScoreClock clock_;
  std::vector<NoteResult> results_;
  std::vector<ExtraNote> extras_;
  std::vector<Detected> detected_;  ///< closed notes in onset order (+ the open one at the end)
  std::optional<audio::NoteEvent> open_;
  std::deque<audio::PitchFrame> frames_;
  std::vector<std::pair<double, double>> signal_loss_;
  int64_t last_note_id_ = 0;
  size_t next_note_ = 0;    ///< position in notes_ of the first unfinalised note
  int current_ = -1;
  uint64_t revision_ = 0;
  int64_t ignored_ = 0;
  double last_update_ms_ = 0.0, max_update_ms_ = 0.0;
  double last_now_ms_ = 0.0;
};

}  // namespace navasync::practice
