#pragma once

// Common interface of monophonic pitch detection algorithms. The streaming
// detector (pitch_detector.hpp) owns framing, levels, gating, smoothing and
// note events; an algorithm only estimates the fundamental of one frame, so
// new methods (pYIN, a lightweight model, ...) plug in without touching the
// detector, the C ABI or the user interface.

#include <memory>
#include <span>
#include <string>
#include <vector>

#include "navasync/audio/pitch_types.hpp"

namespace navasync::audio {

/// Estimate of one frame.
struct PitchCandidate {
  double frequency_hz = 0.0;  ///< 0 when no period was found in range
  double confidence = 0.0;    ///< 0..1, the algorithm's periodicity measure
  /// Periodicity measure (same scale as `confidence`) at twice the chosen
  /// period (one octave lower) and at half of it (one octave higher); −1
  /// when that period is outside the analysable range. Evidence for
  /// octave-ambiguity checks (step 24.4); never used to change the estimate.
  double lower_octave_confidence = -1.0;
  double upper_octave_confidence = -1.0;
};

class PitchAlgorithm {
 public:
  virtual ~PitchAlgorithm() = default;
  virtual AlgorithmId id() const noexcept = 0;
  /// `frame` holds exactly the frame size given at construction, DC removed.
  virtual PitchCandidate analyze(std::span<const float> frame) = 0;
};

/// Creates an algorithm for frames of `frame_size` samples at `sample_rate`,
/// searching periods of `min_hz`..`max_hz`. Throws std::invalid_argument for
/// an unknown id or an impossible range (the C ABI layer catches it).
std::unique_ptr<PitchAlgorithm> makePitchAlgorithm(AlgorithmId id, int frame_size, double sample_rate,
                                                   double min_hz, double max_hz);

/// Description of an algorithm for selection and diagnostics.
struct AlgorithmInfo {
  AlgorithmId id;
  std::string key;          ///< "yin"
  std::string name;         ///< "YIN"
  std::string description;
  bool realtime = true;
  bool polyphonic = false;
};
std::vector<AlgorithmInfo> availableAlgorithms();

}  // namespace navasync::audio
