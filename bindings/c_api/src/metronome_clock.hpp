#pragma once

// Step 24: the metronome's clock samples for performance evaluation (internal;
// see practice_link.hpp). Kept free of audio dependencies: metronome.cpp is
// also compiled into a standalone scheduler test.

#include <cstdint>
#include <vector>

#include "navasync/navasync_c.h"

namespace navasync::capi {

enum class MetronomeClockState : int { kStopped = 0, kCountIn = 1, kRunning = 2, kPaused = 3 };

struct MetronomeClockSample {
  int64_t steady_ns = 0;        ///< std::chrono::steady_clock time of the sample
  double heard_quarters = 0.0;  ///< audible score position at that time
  MetronomeClockState state = MetronomeClockState::kStopped;
};

/// Appends the samples newer than `after_ns` (and, when the metronome is not
/// running, one stopped sample at the current time). False when the handle
/// is not a live metronome.
bool metronomeClockSince(ns_metronome* metronome, int64_t after_ns, std::vector<MetronomeClockSample>& out);

int64_t steadyNowNs() noexcept;

}  // namespace navasync::capi
