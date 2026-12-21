#pragma once

// Data model of microphone pitch detection (step 23): configuration,
// frame-level estimates and aggregated note events. Frame estimates and note
// events are deliberately separate types: future score-aware detection,
// alignment and performance evaluation consume note events, while the tuner
// and diagnostics consume frames.

#include <cstdint>
#include <string>

namespace navasync::audio {

/// Pitch detection algorithms. The numeric values are part of the C ABI.
enum class AlgorithmId : int {
  kYin = 0,  ///< de Cheveigné & Kawahara (2002), FFT difference function
  kMpm = 1,  ///< McLeod & Wyvill (2005), normalised square difference
};

/// Classification of one analysis frame. Values are part of the C ABI.
enum class FrameStatus : int {
  kSilence = 0,        ///< level below the silence threshold
  kNoise = 1,          ///< audible, but not above the tracked noise floor
  kLowConfidence = 2,  ///< signal present, periodicity too weak or out of range
  kUnstable = 3,       ///< voiced, but the pitch is still moving
  kStable = 4,         ///< voiced and steady
};

const char* algorithmKey(AlgorithmId id) noexcept;     ///< "yin", "mpm"
const char* frameStatusKey(FrameStatus s) noexcept;    ///< "silence", ...

struct PitchConfig {
  double sample_rate = 48000.0;
  AlgorithmId algorithm = AlgorithmId::kYin;
  /// Analysis window in samples; 0 = smallest power of two holding two
  /// periods of `min_frequency_hz` (at least 1024).
  int window_size = 0;
  /// Hop between analyses in samples; 0 = window / 4 (at most 1024).
  int hop_size = 0;
  double min_frequency_hz = 50.0;
  double max_frequency_hz = 2100.0;
  double reference_a4 = 440.0;
  /// Frames quieter than this (RMS, dBFS) are silence.
  double silence_threshold_db = -60.0;
  /// A frame must exceed the tracked noise floor by this margin.
  double noise_margin_db = 8.0;
  /// Minimum algorithm confidence (0..1) for a voiced frame.
  double confidence_threshold = 0.80;
  /// Voiced frames within this spread (cents) over `stability_frames` are stable.
  double stability_cents = 25.0;
  int stability_frames = 3;
  /// Median smoothing length in voiced frames (1 = none; odd, <= 9).
  int smoothing_frames = 3;
  bool prefer_flats = false;
  /// Note events: minimum duration of a note and of the gap that ends it.
  double min_note_ms = 45.0;
  double release_ms = 70.0;
  /// Note events: a level rise of this many dB within a note starts a
  /// repeated note (experimental).
  double reattack_db = 9.0;

  /// Empty when valid, otherwise the reason.
  std::string validate() const;
  int effectiveWindow() const noexcept;
  int effectiveHop() const noexcept;
};

/// Frame-level pitch estimate.
struct PitchFrame {
  int64_t index = 0;             ///< frame counter since reset
  double timestamp_ms = 0.0;     ///< centre of the analysis window, ms since the stream start
  FrameStatus status = FrameStatus::kSilence;
  bool voiced = false;           ///< a note is reported (status unstable or stable)
  double frequency_hz = 0.0;     ///< smoothed frequency, 0 when unvoiced
  double raw_frequency_hz = 0.0; ///< algorithm output before smoothing (0 when not analysed)
  int midi = -1;                 ///< nearest MIDI note, -1 when unvoiced
  int octave = 0;
  double cents = 0.0;            ///< deviation from the nearest note
  std::string note_name;         ///< "A4"; empty when unvoiced
  double confidence = 0.0;       ///< 0..1 (algorithm periodicity measure)
  double level_db = -120.0;      ///< RMS of the newest hop, dBFS
  double peak = 0.0;             ///< absolute peak of the newest hop (0..1)
  double noise_floor_db = -120.0;
  bool clipped = false;
  bool octave_corrected = false; ///< a one-frame octave jump was suppressed
  double processing_ms = 0.0;    ///< time spent analysing this frame
  double latency_ms = -1.0;      ///< estimated capture-to-result latency; -1 unknown
  AlgorithmId algorithm = AlgorithmId::kYin;
  /// Octave-ambiguity evidence of the raw estimate (PitchCandidate): the
  /// periodicity one octave lower / higher, −1 unknown or not analysed.
  double lower_octave_confidence = -1.0;
  double upper_octave_confidence = -1.0;
};

/// A note aggregated from consecutive voiced frames (experimental onset
/// and offset detection).
struct NoteEvent {
  int64_t id = 0;              ///< unique and increasing within a detector
  int midi = 0;
  int octave = 0;
  std::string note_name;
  double onset_ms = 0.0;
  double offset_ms = 0.0;
  double duration_ms = 0.0;
  double average_frequency_hz = 0.0;
  double average_confidence = 0.0;
  double average_cents = 0.0;
  double pitch_stability_cents = 0.0;  ///< standard deviation of the frames' cents
  double peak_level_db = -120.0;
  int frame_count = 0;
  bool reattack = false;       ///< started by a level re-attack on the same pitch
  bool open = false;           ///< still sounding (offset is provisional)
};

}  // namespace navasync::audio
