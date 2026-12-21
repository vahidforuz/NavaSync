#pragma once

// Step 24: internal links between the C API modules used by performance
// evaluation (not part of the public ABI).
//
//  * A pitch detector can carry one tap: the step 23 analysis thread hands
//    every batch of frames and completed notes to it (with the detector's
//    mutex held) before publishing them to the caller's queues. This is how
//    a practice session listens: there is no second capture or detector.
//  * The metronome keeps a short ring of clock samples (steady-clock time,
//    audible score position, state) written by its worker.
//
// Lock order: pitch detector mutex → practice mutex → metronome registry →
// metronome mutex.

#include <cstdint>
#include <string>
#include <vector>

#include "navasync/audio/pitch_detector.hpp"
#include "metronome_clock.hpp"
#include "navasync/navasync_c.h"

namespace navasync::capi {

class PitchTap {
 public:
  virtual ~PitchTap() = default;
  /// New results of `detector` (called with the detector's mutex held, from
  /// the analysis thread or from ns_pitch_submit / ns_pitch_finish).
  virtual void onPitchResults(const audio::PitchDetector& detector, const std::vector<audio::PitchFrame>& frames,
                              const std::vector<audio::NoteEvent>& events) = 0;
  /// The detector is being destroyed (its mutex held); the tap is detached.
  virtual void onPitchDetectorGone() = 0;
};

/// Attaches `tap` to a live detector; false (with `error`) when the handle is
/// invalid or another tap is attached.
bool pitchAttachTap(ns_pitch_detector* detector, PitchTap* tap, std::string& error);
/// Detaches `tap` if it is attached to a live detector.
void pitchDetachTap(ns_pitch_detector* detector, PitchTap* tap);

}  // namespace navasync::capi
