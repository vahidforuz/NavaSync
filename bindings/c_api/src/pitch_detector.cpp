// Step 23: C ABI of microphone pitch detection.
//
//   capture thread:  CaptureBackend::read ─▶ bounded block queue (no analysis)
//   analysis thread: block queue ─▶ PitchDetector ─▶ bounded result queues
//   caller (Dart):   polls frames, events, state and the waveform
//
// The capture thread never waits for the analysis: when the analysis falls
// behind, the oldest queued block is dropped and counted as an overrun.
// Results nobody polls are bounded the same way. Handles are registered so
// that stale or foreign pointers are rejected instead of dereferenced.

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

#include "last_error.hpp"
#include "practice_link.hpp"
#include "navasync/audio/audio_capture.hpp"
#include "navasync/audio/music_math.hpp"
#include "navasync/audio/pitch_detector.hpp"
#include "navasync/io/json_writer.hpp"
#include "navasync/navasync_c.h"

namespace na = navasync::audio;
using navasync::capi::setLastError;

namespace {
constexpr size_t kMaxFrames = 4096;      // ~40 s at the default hop
constexpr size_t kMaxEvents = 1024;
constexpr double kMaxQueuedSeconds = 2.0;  // capture → analysis

struct Block {
  std::vector<float> samples;
  int64_t timestamp_ns = -1;
};
}  // namespace

struct ns_pitch_detector {
  // Analysis state, results and configuration.
  std::mutex mutex;
  ns_pitch_config config{};
  std::string device_id;
  std::unique_ptr<na::PitchDetector> detector;
  int effective_rate = 48000;
  std::deque<na::PitchFrame> frames;
  std::deque<na::NoteEvent> events;
  int64_t dropped_results = 0;
  double last_level_db = -120.0, last_noise_floor_db = -120.0;

  // Capture. `control` serialises start/stop; `audio` guards the block queue.
  std::mutex control;
  std::mutex audio;
  std::condition_variable audio_ready;
  std::deque<Block> blocks;
  std::vector<Block> spare;
  size_t max_blocks = 16;
  std::unique_ptr<na::CaptureBackend> backend;
  std::thread capture_thread, analysis_thread;
  std::atomic<bool> quit{false};
  std::atomic<bool> listening{false};
  std::atomic<int> capture_status{NS_CAPTURE_IDLE};
  std::atomic<int64_t> overruns{0};
  std::atomic<double> capture_latency_ms{-1.0};
  std::string capture_error;  // guarded by `mutex`
  std::string input_path;     // guarded by `mutex`
  navasync::capi::PitchTap* tap = nullptr;  // step 24 practice session; guarded by `mutex`
};

namespace {

std::mutex& registryMutex() {
  static auto* m = new std::mutex();
  return *m;
}
std::unordered_set<const ns_pitch_detector*>& registry() {
  static auto* s = new std::unordered_set<const ns_pitch_detector*>();
  return *s;
}
bool live(const ns_pitch_detector* d) noexcept {
  if (!d) return false;
  std::lock_guard lock(registryMutex());
  return registry().count(d) != 0;
}

// One microphone session per process (step 24): a second detector cannot
// start listening while another one is.
std::mutex& microphoneMutex() {
  static auto* m = new std::mutex();
  return *m;
}
const ns_pitch_detector*& microphoneOwner() {
  static const ns_pitch_detector* owner = nullptr;
  return owner;
}

ns_status fail(ns_status code, const std::string& message) {
  setLastError(message);
  return code;
}
ns_status ok() {
  setLastError("");
  return NS_OK;
}

template <typename F>
ns_status guarded(F&& body) noexcept {
  try {
    return body();
  } catch (const std::bad_alloc&) {
    return fail(NS_ERR_PROCESSING, "out of memory");
  } catch (const std::invalid_argument& e) {
    return fail(NS_ERR_INVALID_ARGUMENT, e.what());
  } catch (const std::exception& e) {
    return fail(NS_ERR_INTERNAL, std::string("internal error: ") + e.what());
  } catch (...) {
    return fail(NS_ERR_INTERNAL, "internal error: unknown exception");
  }
}

char* dup(const std::string& s) {
  char* out = static_cast<char*>(std::malloc(s.size() + 1));
  if (!out) return nullptr;
  std::memcpy(out, s.data(), s.size());
  out[s.size()] = '\0';
  return out;
}

void copyName(char (&dst)[8], const std::string& name) {
  std::memset(dst, 0, sizeof(dst));
  std::memcpy(dst, name.data(), std::min(name.size(), sizeof(dst) - 1));
}

ns_pitch_config defaults() {
  const na::PitchConfig d;
  ns_pitch_config c{};
  c.algorithm = NS_PITCH_YIN;
  c.sample_rate = 48000;
  c.window_size = 0;
  c.hop_size = 0;
  c.capture_block = 480;  // 10 ms at 48 kHz
  c.smoothing_frames = d.smoothing_frames;
  c.stability_frames = d.stability_frames;
  c.prefer_flats = 0;
  c.unprocessed_input = 1;
  c.min_frequency_hz = d.min_frequency_hz;
  c.max_frequency_hz = d.max_frequency_hz;
  c.reference_a4 = d.reference_a4;
  c.silence_threshold_db = d.silence_threshold_db;
  c.noise_margin_db = d.noise_margin_db;
  c.confidence_threshold = d.confidence_threshold;
  c.stability_cents = d.stability_cents;
  c.min_note_ms = d.min_note_ms;
  c.release_ms = d.release_ms;
  c.reattack_db = d.reattack_db;
  return c;
}

na::PitchConfig toCore(const ns_pitch_config& c, int rate) {
  na::PitchConfig p;
  p.sample_rate = rate;
  p.algorithm = static_cast<na::AlgorithmId>(c.algorithm);
  p.window_size = c.window_size;
  p.hop_size = c.hop_size;
  p.min_frequency_hz = c.min_frequency_hz;
  p.max_frequency_hz = c.max_frequency_hz;
  p.reference_a4 = c.reference_a4;
  p.silence_threshold_db = c.silence_threshold_db;
  p.noise_margin_db = c.noise_margin_db;
  p.confidence_threshold = c.confidence_threshold;
  p.stability_cents = c.stability_cents;
  p.stability_frames = c.stability_frames;
  p.smoothing_frames = c.smoothing_frames;
  p.prefer_flats = c.prefer_flats != 0;
  p.min_note_ms = c.min_note_ms;
  p.release_ms = c.release_ms;
  p.reattack_db = c.reattack_db;
  return p;
}

std::string validate(const ns_pitch_config& c) {
  if (c.algorithm != NS_PITCH_YIN && c.algorithm != NS_PITCH_MPM) return "unknown algorithm";
  if (c.sample_rate < 8000 || c.sample_rate > 192000) return "sample rate must be 8000-192000 Hz";
  if (c.capture_block < 64 || c.capture_block > 8192) return "capture block must be 64-8192 frames";
  return toCore(c, c.sample_rate).validate();
}

void fill(const na::PitchFrame& f, ns_pitch_frame& o) {
  o = {};
  o.index = f.index;
  o.timestamp_ms = f.timestamp_ms;
  o.frequency_hz = f.frequency_hz;
  o.raw_frequency_hz = f.raw_frequency_hz;
  o.cents = f.cents;
  o.confidence = f.confidence;
  o.level_db = f.level_db;
  o.peak = f.peak;
  o.noise_floor_db = f.noise_floor_db;
  o.processing_ms = f.processing_ms;
  o.latency_ms = f.latency_ms;
  o.status = static_cast<int32_t>(f.status);
  o.voiced = f.voiced ? 1 : 0;
  o.midi = f.midi;
  o.octave = f.octave;
  o.clipped = f.clipped ? 1 : 0;
  o.octave_corrected = f.octave_corrected ? 1 : 0;
  o.algorithm = static_cast<int32_t>(f.algorithm);
  copyName(o.note_name, f.note_name);
}

void fill(const na::NoteEvent& e, ns_pitch_note_event& o) {
  o = {};
  o.id = e.id;
  o.onset_ms = e.onset_ms;
  o.offset_ms = e.offset_ms;
  o.duration_ms = e.duration_ms;
  o.average_frequency_hz = e.average_frequency_hz;
  o.average_confidence = e.average_confidence;
  o.average_cents = e.average_cents;
  o.stability_cents = e.pitch_stability_cents;
  o.peak_level_db = e.peak_level_db;
  o.midi = e.midi;
  o.octave = e.octave;
  o.frame_count = e.frame_count;
  o.reattack = e.reattack ? 1 : 0;
  o.open = e.open ? 1 : 0;
  copyName(o.note_name, e.note_name);
}

/// Rebuilds the analysis for `rate` (caller holds d->mutex).
void rebuild(ns_pitch_detector* d, int rate) {
  d->detector = std::make_unique<na::PitchDetector>(toCore(d->config, rate));
  d->effective_rate = rate;
  d->frames.clear();
  d->events.clear();
  d->dropped_results = 0;
}

/// Hands results to an attached practice session, then appends them to the
/// bounded queues (caller holds d->mutex).
void publish(ns_pitch_detector* d, std::vector<na::PitchFrame>& frames, std::vector<na::NoteEvent>& events) {
  if (d->tap && d->detector) d->tap->onPitchResults(*d->detector, frames, events);
  for (auto& f : frames) {
    d->last_level_db = f.level_db;
    d->last_noise_floor_db = f.noise_floor_db;
    d->frames.push_back(std::move(f));
  }
  for (auto& e : events) d->events.push_back(std::move(e));
  while (d->frames.size() > kMaxFrames) {
    d->frames.pop_front();
    ++d->dropped_results;
  }
  while (d->events.size() > kMaxEvents) {
    d->events.pop_front();
    ++d->dropped_results;
  }
  frames.clear();
  events.clear();
}

void captureLoop(ns_pitch_detector* d, int block_frames) {
  std::vector<float> buffer(static_cast<size_t>(block_frames));
  while (!d->quit.load()) {
    int64_t ts = -1;
    std::string error;
    const int n = d->backend->read(buffer.data(), block_frames, ts, error);
    if (n < 0) {
      {
        std::lock_guard lock(d->mutex);
        d->capture_error = error;
      }
      d->capture_status.store(NS_CAPTURE_INTERRUPTED);
      break;
    }
    if (n == 0) continue;
    d->capture_latency_ms.store(d->backend->latencyMs());
    {
      std::lock_guard lock(d->audio);
      Block b;
      if (!d->spare.empty()) {
        b = std::move(d->spare.back());
        d->spare.pop_back();
      }
      b.samples.assign(buffer.begin(), buffer.begin() + n);
      b.timestamp_ns = ts;
      d->blocks.push_back(std::move(b));
      while (d->blocks.size() > d->max_blocks) {
        d->spare.push_back(std::move(d->blocks.front()));
        d->blocks.pop_front();
        d->overruns.fetch_add(1);
      }
    }
    d->audio_ready.notify_one();
  }
  d->audio_ready.notify_one();
}

void analysisLoop(ns_pitch_detector* d) {
  std::vector<na::PitchFrame> frames;
  std::vector<na::NoteEvent> events;
  for (;;) {
    Block b;
    {
      std::unique_lock lock(d->audio);
      d->audio_ready.wait_for(lock, std::chrono::milliseconds(100), [&] {
        return !d->blocks.empty() || d->quit.load() || d->capture_status.load() == NS_CAPTURE_INTERRUPTED;
      });
      if (d->blocks.empty()) {
        if (d->quit.load() || d->capture_status.load() == NS_CAPTURE_INTERRUPTED) break;
        continue;
      }
      b = std::move(d->blocks.front());
      d->blocks.pop_front();
    }
    try {
      std::lock_guard lock(d->mutex);
      if (d->detector) {
        d->detector->process(b.samples, b.timestamp_ns, frames, events);
        publish(d, frames, events);
      }
    } catch (...) {
      // A failing analysis must not take the process down; stop listening.
      std::lock_guard lock(d->mutex);
      d->capture_error = "the pitch analysis failed";
      d->capture_status.store(NS_CAPTURE_ERROR);
      d->quit.store(true);
    }
    std::lock_guard lock(d->audio);
    d->spare.push_back(std::move(b));
  }
  // End of listening: close a sounding note.
  try {
    std::lock_guard lock(d->mutex);
    if (d->detector) {
      d->detector->flush(events);
      publish(d, frames, events);
    }
  } catch (...) {
  }
}

void stopCapture(ns_pitch_detector* d) {
  std::lock_guard control(d->control);
  d->quit.store(true);
  d->audio_ready.notify_all();
  if (d->capture_thread.joinable()) d->capture_thread.join();
  if (d->analysis_thread.joinable()) d->analysis_thread.join();
  if (d->backend) {
    d->backend->close();
    d->backend.reset();
  }
  {
    std::lock_guard lock(d->audio);
    d->blocks.clear();
    d->spare.clear();
  }
  d->listening.store(false);
  {
    std::lock_guard mic(microphoneMutex());
    if (microphoneOwner() == d) microphoneOwner() = nullptr;
  }
  const int status = d->capture_status.load();
  if (status == NS_CAPTURE_RUNNING) d->capture_status.store(NS_CAPTURE_IDLE);
}

}  // namespace

extern "C" {

NS_API void ns_pitch_default_config(ns_pitch_config* out) {
  if (out) *out = defaults();
}

NS_API ns_pitch_detector* ns_pitch_create(void) {
  try {
    auto d = std::make_unique<ns_pitch_detector>();
    d->config = defaults();
    d->detector = std::make_unique<na::PitchDetector>(toCore(d->config, d->config.sample_rate));
    d->effective_rate = d->config.sample_rate;
    std::lock_guard lock(registryMutex());
    registry().insert(d.get());
    return d.release();
  } catch (...) {
    setLastError("cannot create the pitch detector");
    return nullptr;
  }
}

NS_API void ns_pitch_destroy(ns_pitch_detector* d) {
  {
    std::lock_guard lock(registryMutex());
    if (!d || registry().erase(d) == 0) return;
  }
  try {
    stopCapture(d);
  } catch (...) {
  }
  {
    std::lock_guard lock(d->mutex);
    if (d->tap) d->tap->onPitchDetectorGone();
    d->tap = nullptr;
  }
  {
    std::lock_guard mic(microphoneMutex());
    if (microphoneOwner() == d) microphoneOwner() = nullptr;
  }
  delete d;
}

NS_API ns_status ns_pitch_configure(ns_pitch_detector* d, const ns_pitch_config* config) {
  return guarded([&] {
    if (!live(d)) return fail(NS_ERR_INVALID_ARGUMENT, "null or invalid pitch detector");
    if (!config) return fail(NS_ERR_INVALID_ARGUMENT, "null configuration");
    if (auto why = validate(*config); !why.empty()) return fail(NS_ERR_INVALID_ARGUMENT, why);
    std::lock_guard lock(d->mutex);
    if (d->tap) return fail(NS_ERR_STATE, "the detector cannot be reconfigured during a performance evaluation");
    // While listening the analysis keeps the device's actual rate.
    const int rate = d->listening.load() ? d->effective_rate : config->sample_rate;
    const ns_pitch_config previous = d->config;
    d->config = *config;
    try {
      rebuild(d, rate);
    } catch (...) {
      d->config = previous;
      throw;
    }
    return ok();
  });
}

NS_API ns_status ns_pitch_get_config(ns_pitch_detector* d, ns_pitch_config* out) {
  return guarded([&] {
    if (!live(d) || !out) return fail(NS_ERR_INVALID_ARGUMENT, "null or invalid pitch detector");
    std::lock_guard lock(d->mutex);
    *out = d->config;
    return ok();
  });
}

NS_API ns_status ns_pitch_set_input_device(ns_pitch_detector* d, const char* device_id) {
  return guarded([&] {
    if (!live(d)) return fail(NS_ERR_INVALID_ARGUMENT, "null or invalid pitch detector");
    std::lock_guard lock(d->mutex);
    d->device_id = device_id ? device_id : "";
    return ok();
  });
}

NS_API int32_t ns_pitch_capture_supported(void) { return na::platformCaptureSupported() ? 1 : 0; }

NS_API char* ns_pitch_input_devices_json(void) {
  try {
    navasync::JsonWriter w(0);
    w.beginObject().field("backend", na::platformCaptureName()).key("devices").beginArray();
    for (const auto& dev : na::listInputDevices()) {
      w.beginObject().field("id", dev.id).field("name", dev.name).field("default", dev.is_default).endObject();
    }
    w.endArray().endObject();
    return dup(w.str());
  } catch (...) {
    return dup("{\"backend\":\"none\",\"devices\":[]}");
  }
}

NS_API char* ns_pitch_algorithms_json(void) {
  try {
    navasync::JsonWriter w(0);
    w.beginArray();
    for (const auto& a : na::availableAlgorithms()) {
      w.beginObject()
          .field("id", static_cast<int>(a.id))
          .field("key", a.key)
          .field("name", a.name)
          .field("description", a.description)
          .field("realtime", a.realtime)
          .field("polyphonic", a.polyphonic)
          .endObject();
    }
    w.endArray();
    return dup(w.str());
  } catch (...) {
    return dup("[]");
  }
}

NS_API ns_status ns_pitch_start(ns_pitch_detector* d) {
  return guarded([&] {
    if (!live(d)) return fail(NS_ERR_INVALID_ARGUMENT, "null or invalid pitch detector");
    std::lock_guard control(d->control);
    if (d->listening.load() && d->capture_status.load() == NS_CAPTURE_RUNNING) {
      return fail(NS_ERR_STATE, "already listening");
    }
    {
      // Exclusive microphone: the owner must be this detector, or none, or one
      // that is no longer listening (interrupted, stopped). The owner pointer is
      // valid while it is set: stop and destroy clear it before releasing it.
      std::lock_guard mic(microphoneMutex());
      const ns_pitch_detector* owner = microphoneOwner();
      if (owner && owner != d && owner->listening.load() && owner->capture_status.load() == NS_CAPTURE_RUNNING) {
        return fail(NS_ERR_STATE, "the microphone is already in use by another MaestroVision session");
      }
      microphoneOwner() = d;
    }
    // Threads of an interrupted run have finished or are finishing; collect them.
    d->listening.store(false);
    d->quit.store(true);
    d->audio_ready.notify_all();
    if (d->capture_thread.joinable()) d->capture_thread.join();
    if (d->analysis_thread.joinable()) d->analysis_thread.join();
    if (d->backend) d->backend->close();
    d->backend = na::makePlatformCaptureBackend();
    if (!d->backend) {
      d->capture_status.store(NS_CAPTURE_UNSUPPORTED);
      return fail(NS_ERR_UNSUPPORTED, std::string("microphone capture is not available on this platform in this build"));
    }
    na::CaptureConfig cc;
    ns_pitch_config config;
    {
      std::lock_guard lock(d->mutex);
      config = d->config;
      cc.device_id = d->device_id;
    }
    cc.sample_rate = config.sample_rate;
    cc.block_frames = config.capture_block;
    cc.unprocessed = config.unprocessed_input != 0;
    std::string error;
    if (!d->backend->open(cc, error)) {
      d->backend.reset();
      d->capture_status.store(NS_CAPTURE_ERROR);
      std::lock_guard lock(d->mutex);
      d->capture_error = error;
      return fail(NS_ERR_IO, error);
    }
    const int rate = d->backend->sampleRate() > 0 ? d->backend->sampleRate() : config.sample_rate;
    {
      std::lock_guard lock(d->mutex);
      try {
        rebuild(d, rate);
      } catch (const std::exception& e) {
        d->backend->close();
        d->backend.reset();
        d->capture_status.store(NS_CAPTURE_ERROR);
        return fail(NS_ERR_INVALID_ARGUMENT,
                    std::string("the configuration does not suit the device's sample rate: ") + e.what());
      }
      d->capture_error.clear();
      d->input_path = d->backend->inputPath();
    }
    d->max_blocks = std::max<size_t>(
        4, static_cast<size_t>(kMaxQueuedSeconds * rate / std::max(1, config.capture_block)));
    {
      std::lock_guard lock(d->audio);
      d->blocks.clear();
    }
    d->overruns.store(0);
    d->quit.store(false);
    d->capture_status.store(NS_CAPTURE_RUNNING);
    d->listening.store(true);
    d->analysis_thread = std::thread(analysisLoop, d);
    d->capture_thread = std::thread(captureLoop, d, config.capture_block);
    return ok();
  });
}

NS_API void ns_pitch_stop(ns_pitch_detector* d) {
  if (!live(d)) return;
  try {
    stopCapture(d);
  } catch (...) {
  }
}

NS_API ns_status ns_pitch_reset(ns_pitch_detector* d) {
  return guarded([&] {
    if (!live(d)) return fail(NS_ERR_INVALID_ARGUMENT, "null or invalid pitch detector");
    std::lock_guard lock(d->mutex);
    if (d->tap) return fail(NS_ERR_STATE, "the detector cannot be reset during a performance evaluation");
    if (d->detector) d->detector->reset();
    d->frames.clear();
    d->events.clear();
    d->dropped_results = 0;
    d->overruns.store(0);
    d->last_level_db = d->last_noise_floor_db = -120.0;
    return ok();
  });
}

NS_API ns_status ns_pitch_submit(ns_pitch_detector* d, const float* samples, int32_t count, int64_t timestamp_ns) {
  return guarded([&] {
    if (!live(d)) return fail(NS_ERR_INVALID_ARGUMENT, "null or invalid pitch detector");
    if (count < 0 || (count > 0 && !samples)) return fail(NS_ERR_INVALID_ARGUMENT, "invalid sample buffer");
    if (d->listening.load()) return fail(NS_ERR_STATE, "samples cannot be submitted while listening");
    std::vector<na::PitchFrame> frames;
    std::vector<na::NoteEvent> events;
    std::lock_guard lock(d->mutex);
    d->detector->process(std::span<const float>(samples, static_cast<size_t>(count)), timestamp_ns, frames, events);
    publish(d, frames, events);
    return ok();
  });
}

NS_API ns_status ns_pitch_finish(ns_pitch_detector* d) {
  return guarded([&] {
    if (!live(d)) return fail(NS_ERR_INVALID_ARGUMENT, "null or invalid pitch detector");
    if (d->listening.load()) return fail(NS_ERR_STATE, "stop listening first");
    std::vector<na::PitchFrame> frames;
    std::vector<na::NoteEvent> events;
    std::lock_guard lock(d->mutex);
    d->detector->flush(events);
    publish(d, frames, events);
    return ok();
  });
}

NS_API int32_t ns_pitch_read_frames(ns_pitch_detector* d, ns_pitch_frame* out, int32_t capacity) {
  if (!live(d) || !out || capacity < 0) return -1;
  try {
    std::lock_guard lock(d->mutex);
    int32_t n = 0;
    while (n < capacity && !d->frames.empty()) {
      fill(d->frames.front(), out[n++]);
      d->frames.pop_front();
    }
    return n;
  } catch (...) {
    return -1;
  }
}

NS_API int32_t ns_pitch_read_events(ns_pitch_detector* d, ns_pitch_note_event* out, int32_t capacity) {
  if (!live(d) || !out || capacity < 0) return -1;
  try {
    std::lock_guard lock(d->mutex);
    int32_t n = 0;
    while (n < capacity && !d->events.empty()) {
      fill(d->events.front(), out[n++]);
      d->events.pop_front();
    }
    return n;
  } catch (...) {
    return -1;
  }
}

NS_API int32_t ns_pitch_current_note(ns_pitch_detector* d, ns_pitch_note_event* out) {
  if (!live(d) || !out) return -1;
  try {
    std::lock_guard lock(d->mutex);
    const auto note = d->detector ? d->detector->openNote() : std::nullopt;
    if (!note) return 0;
    fill(*note, *out);
    return 1;
  } catch (...) {
    return -1;
  }
}

NS_API int32_t ns_pitch_read_waveform(ns_pitch_detector* d, float* out, int32_t count) {
  if (!live(d) || !out || count < 0) return -1;
  try {
    std::lock_guard lock(d->mutex);
    if (!d->detector) return -1;
    d->detector->recentSamples(out, static_cast<size_t>(count));
    return count;
  } catch (...) {
    return -1;
  }
}

NS_API ns_status ns_pitch_get_state(ns_pitch_detector* d, ns_pitch_state* out) {
  return guarded([&] {
    if (!live(d) || !out) return fail(NS_ERR_INVALID_ARGUMENT, "null or invalid pitch detector");
    std::lock_guard lock(d->mutex);
    *out = {};
    out->listening = d->listening.load() && d->capture_status.load() == NS_CAPTURE_RUNNING ? 1 : 0;
    out->capture_status = d->capture_status.load();
    out->algorithm = d->config.algorithm;
    out->sample_rate = d->effective_rate;
    out->capture_latency_ms = d->listening.load() ? d->capture_latency_ms.load() : -1.0;
    out->overruns = d->overruns.load();
    out->dropped_results = d->dropped_results;
    out->level_db = d->last_level_db;
    out->noise_floor_db = d->last_noise_floor_db;
    if (d->detector) {
      const auto& s = d->detector->stats();
      out->window_size = d->detector->window();
      out->hop_size = d->detector->hop();
      out->frames = s.frames;
      out->voiced_frames = s.voiced_frames;
      out->stable_frames = s.stable_frames;
      out->note_events = s.note_events;
      out->octave_corrections = s.octave_corrections;
      out->invalid_samples = s.invalid_samples;
      out->clipped_frames = s.clipped_frames;
      out->elapsed_ms = d->detector->elapsedMs();
      out->average_processing_ms = s.frames ? s.total_processing_ms / static_cast<double>(s.frames) : 0.0;
      out->max_processing_ms = s.max_processing_ms;
      out->cpu_load = out->elapsed_ms > 0 ? s.total_processing_ms / out->elapsed_ms : 0.0;
    }
    return ok();
  });
}

NS_API char* ns_pitch_diagnostics_json(ns_pitch_detector* d) {
  if (!live(d)) {
    setLastError("null or invalid pitch detector");
    return nullptr;
  }
  try {
    ns_pitch_state st{};
    ns_pitch_get_state(d, &st);
    std::lock_guard lock(d->mutex);
    const auto& c = d->config;
    navasync::JsonWriter w(2);
    w.beginObject();
    w.field("format", "navasync.pitch_diagnostics/1");
    w.key("capture").beginObject();
    w.field("backend", na::platformCaptureName());
    w.field("supported", na::platformCaptureSupported());
    w.field("status", st.capture_status);
    w.field("device", d->device_id.empty() ? std::string("default") : d->device_id);
    w.field("input_path", d->input_path);
    w.field("requested_sample_rate", c.sample_rate);
    w.field("block_frames", c.capture_block);
    w.field("latency_ms", st.capture_latency_ms, 2);
    w.field("overruns", st.overruns);
    w.field("error", d->capture_error);
    w.endObject();
    w.key("analysis").beginObject();
    w.field("algorithm", na::algorithmKey(static_cast<na::AlgorithmId>(c.algorithm)));
    w.field("sample_rate", st.sample_rate);
    w.field("window", st.window_size);
    w.field("hop", st.hop_size);
    w.field("min_frequency_hz", c.min_frequency_hz, 2);
    w.field("max_frequency_hz", c.max_frequency_hz, 2);
    w.field("reference_a4", c.reference_a4, 2);
    w.field("silence_threshold_db", c.silence_threshold_db, 1);
    w.field("noise_margin_db", c.noise_margin_db, 1);
    w.field("confidence_threshold", c.confidence_threshold, 3);
    w.field("smoothing_frames", c.smoothing_frames);
    w.field("stability_cents", c.stability_cents, 1);
    w.endObject();
    w.key("statistics").beginObject();
    w.field("elapsed_ms", st.elapsed_ms, 1);
    w.field("frames", st.frames);
    w.field("voiced_frames", st.voiced_frames);
    w.field("stable_frames", st.stable_frames);
    w.field("note_events", st.note_events);
    w.field("octave_corrections", st.octave_corrections);
    w.field("clipped_frames", st.clipped_frames);
    w.field("invalid_samples", st.invalid_samples);
    w.field("dropped_results", st.dropped_results);
    w.field("average_processing_ms", st.average_processing_ms, 4);
    w.field("max_processing_ms", st.max_processing_ms, 4);
    w.field("cpu_load", st.cpu_load, 5);
    w.endObject();
    w.endObject();
    return dup(w.str());
  } catch (...) {
    setLastError("cannot write the diagnostics");
    return nullptr;
  }
}

NS_API ns_status ns_pitch_describe_frequency(double frequency_hz, double reference_a4, int32_t prefer_flats,
                                             ns_pitch_frame* out) {
  return guarded([&] {
    if (!out) return fail(NS_ERR_INVALID_ARGUMENT, "null output");
    if (!(reference_a4 >= 400.0 && reference_a4 <= 480.0)) {
      return fail(NS_ERR_INVALID_ARGUMENT, "reference A4 must be 400-480 Hz");
    }
    *out = {};
    out->midi = -1;
    const auto n = na::nearestNote(frequency_hz, reference_a4, prefer_flats != 0);
    if (!n.valid) return ok();
    out->frequency_hz = frequency_hz;
    out->voiced = 1;
    out->midi = n.midi;
    out->octave = n.octave;
    out->cents = n.cents;
    copyName(out->note_name, n.name);
    return ok();
  });
}

}  // extern "C"

namespace navasync::capi {

bool pitchAttachTap(ns_pitch_detector* d, PitchTap* tap, std::string& error) {
  if (!live(d)) {
    error = "null or invalid pitch detector";
    return false;
  }
  std::lock_guard lock(d->mutex);
  if (d->tap && d->tap != tap) {
    error = "the pitch detector is already used by another performance evaluation";
    return false;
  }
  d->tap = tap;
  return true;
}

void pitchDetachTap(ns_pitch_detector* d, PitchTap* tap) {
  if (!live(d)) return;
  std::lock_guard lock(d->mutex);
  if (d->tap == tap) d->tap = nullptr;
}

}  // namespace navasync::capi
