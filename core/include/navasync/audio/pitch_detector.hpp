#pragma once

// Streaming monophonic pitch detection (step 23.2–23.4, 23.7).
//
//   PCM blocks ─▶ DC blocker ─▶ sliding window (hop) ─▶ level / noise floor
//     ─▶ gate (silence, noise) ─▶ PitchAlgorithm ─▶ confidence and range
//     ─▶ octave-jump suppression ─▶ median smoothing ─▶ stability
//     ─▶ PitchFrame ─▶ NoteTracker ─▶ NoteEvent
//
// The detector is single-threaded and allocation-free in steady state; the
// capture and threading layer lives in the C ABI (bindings/c_api). It never
// reports a voiced frame unless the signal is above both the silence
// threshold and the tracked noise floor and the algorithm's confidence
// reaches the configured threshold.

#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "navasync/audio/pitch_algorithm.hpp"
#include "navasync/audio/pitch_types.hpp"

namespace navasync::audio {

/// Aggregates voiced frames into note events (experimental onset/offset).
class NoteTracker {
 public:
  explicit NoteTracker(const PitchConfig& config);
  void reset();
  /// Consumes one frame; completed notes are appended to `completed`.
  void push(const PitchFrame& frame, std::vector<NoteEvent>& completed);
  /// Closes a sounding note at `time_ms`.
  void flush(double time_ms, std::vector<NoteEvent>& completed);
  /// The note sounding now (open = true), if any.
  std::optional<NoteEvent> current() const;
  int64_t emitted() const noexcept { return next_id_ - 1; }

 private:
  struct Accumulator {
    int midi = 0;
    double start_ms = 0.0, last_ms = 0.0;
    int frames = 0;
    double sum_midi = 0.0, sum_conf = 0.0, sum_cents = 0.0, sum_cents2 = 0.0;
    double peak_db = -120.0;
    bool reattack = false;
    void add(const PitchFrame& f, double fractional_midi);
    void merge(const Accumulator& o);
  };
  NoteEvent finish(const Accumulator& a, double offset_ms) const;
  void open(const Accumulator& a);

  PitchConfig config_;
  int min_frames_ = 2, release_frames_ = 1;
  std::optional<Accumulator> active_;
  std::optional<Accumulator> candidate_;
  std::optional<Accumulator> reattack_;  // a level re-attack awaiting confirmation
  void foldReattack();
  int gap_frames_ = 0;
  int silent_gap_frames_ = 0;  ///< silence / noise frames in the current gap
  bool rearticulated_ = false; ///< the next candidate follows a silent gap in a note
  int rearticulated_midi_ = -1;
  double gap_start_ms_ = 0.0;
  double last_ms_ = 0.0;
  std::deque<double> recent_levels_;
  int64_t next_id_ = 1;
};

struct DetectorStats {
  int64_t samples = 0;
  int64_t frames = 0;
  int64_t voiced_frames = 0;
  int64_t stable_frames = 0;
  int64_t low_confidence_frames = 0;
  int64_t noise_frames = 0;
  int64_t silence_frames = 0;
  int64_t clipped_frames = 0;
  int64_t octave_corrections = 0;
  int64_t invalid_samples = 0;  ///< NaN / infinite input replaced by 0
  int64_t note_events = 0;
  double total_processing_ms = 0.0;
  double max_processing_ms = 0.0;
};

class PitchDetector {
 public:
  /// Throws std::invalid_argument when `config.validate()` fails.
  explicit PitchDetector(const PitchConfig& config);

  const PitchConfig& config() const noexcept { return config_; }
  int window() const noexcept { return window_; }
  int hop() const noexcept { return hop_; }

  /// Forgets all audio, history, notes and statistics; keeps the configuration.
  void reset();

  /// Appends samples (mono, nominally −1..1). `timestamp_ns` is the monotonic
  /// time at which the first sample was captured, or negative when unknown
  /// (then no end-to-end latency is estimated). Produced frames and
  /// completed notes are appended to the output vectors.
  void process(std::span<const float> samples, int64_t timestamp_ns, std::vector<PitchFrame>& frames,
               std::vector<NoteEvent>& events);

  /// Ends a sounding note (end of stream, stop of capture).
  void flush(std::vector<NoteEvent>& events);

  std::optional<NoteEvent> openNote() const { return tracker_.current(); }
  const DetectorStats& stats() const noexcept { return stats_; }
  /// Milliseconds of audio received since the last reset.
  double elapsedMs() const noexcept;
  /// Monotonic time (ns, the clock of `process`' timestamps) of a stream
  /// time in ms (frame and note times), from the newest anchor; −1 when no
  /// timestamp was ever supplied.
  int64_t monotonicNs(double stream_ms) const noexcept;
  /// Inverse of monotonicNs(): the stream time (ms) of a steady-clock instant;
  /// NaN when no anchor exists (samples submitted without timestamps).
  double streamMsAt(int64_t monotonic_ns) const noexcept;
  /// Copies the newest `count` processed samples (oldest first, zero padded).
  void recentSamples(float* out, size_t count) const;

 private:
  void analyse(std::vector<PitchFrame>& frames, std::vector<NoteEvent>& events);

  PitchConfig config_;
  int window_ = 0, hop_ = 0;
  std::unique_ptr<PitchAlgorithm> algorithm_;
  NoteTracker tracker_;
  // Sliding window (circular) and its linear copy.
  std::vector<float> ring_;
  size_t ring_pos_ = 0;
  int64_t filled_ = 0;
  int since_last_ = 0;
  std::vector<float> frame_;
  // DC blocker state.
  double dc_x_ = 0.0, dc_y_ = 0.0, dc_r_ = 0.999;
  // Time base: sample index ↔ monotonic clock.
  bool anchored_ = false;
  int64_t anchor_index_ = 0, anchor_ns_ = 0;
  // Analysis history.
  double noise_floor_db_ = -90.0;
  std::vector<double> voiced_midi_;  // smoothed, consecutive voiced frames
  std::vector<double> raw_midi_;     // raw (octave-checked), for the median
  int octave_pending_ = 0;
  DetectorStats stats_;
  int64_t frame_index_ = 0;
};

}  // namespace navasync::audio
