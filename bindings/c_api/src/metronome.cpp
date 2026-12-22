#include "navasync/navasync_c.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <numeric>
#include <thread>
#include <unordered_set>
#include <vector>

#include "metronome_clock.hpp"
#if defined(__linux__)
#include <dlfcn.h>
#endif

namespace {
constexpr int sample_rate = 48000;
constexpr double pi = 3.14159265358979323846;
struct PulseSpec { int format; uint32_t rate; uint8_t channels; };
struct PulseBuffer { uint32_t maxlength, tlength, prebuf, minreq, fragsize; };
#if defined(__ANDROID__)
// Android: AAudio (API 26+), loaded at run time so that the engine keeps no
// link-time dependency on it and still loads (visual metronome) on API 24-25.
struct AudioOut {
  void* library = nullptr;
  void* stream = nullptr;
  using CreateBuilder = int32_t (*)(void**);
  using SetInt = void (*)(void*, int32_t);
  using OpenStream = int32_t (*)(void*, void**);
  using StreamCall = int32_t (*)(void*);
  using Write = int32_t (*)(void*, const void*, int32_t, int64_t);
  using Frames = int64_t (*)(void*);
  using Timestamp = int32_t (*)(void*, int32_t, int64_t*, int64_t*);
  CreateBuilder create_builder = nullptr;
  SetInt set_rate = nullptr, set_channels = nullptr, set_format = nullptr, set_performance = nullptr;
  OpenStream open_stream = nullptr;
  StreamCall delete_builder = nullptr, request_start = nullptr, close_stream = nullptr, get_rate = nullptr;
  Write write_frames = nullptr;
  Frames frames_written = nullptr, frames_read = nullptr;
  Timestamp timestamp = nullptr;
  template <typename F> bool load(F& f, const char* name) {
    f = reinterpret_cast<F>(dlsym(library, name));
    return f != nullptr;
  }
  bool open() {
    library = dlopen("libaaudio.so", RTLD_NOW | RTLD_LOCAL);
    if (!library) return false;
    const bool ok = load(create_builder, "AAudio_createStreamBuilder") &&
        load(set_rate, "AAudioStreamBuilder_setSampleRate") &&
        load(set_channels, "AAudioStreamBuilder_setChannelCount") &&
        load(set_format, "AAudioStreamBuilder_setFormat") &&
        load(set_performance, "AAudioStreamBuilder_setPerformanceMode") &&
        load(open_stream, "AAudioStreamBuilder_openStream") &&
        load(delete_builder, "AAudioStreamBuilder_delete") &&
        load(request_start, "AAudioStream_requestStart") &&
        load(close_stream, "AAudioStream_close") &&
        load(get_rate, "AAudioStream_getSampleRate") &&
        load(write_frames, "AAudioStream_write") &&
        load(frames_written, "AAudioStream_getFramesWritten") &&
        load(frames_read, "AAudioStream_getFramesRead") &&
        load(timestamp, "AAudioStream_getTimestamp");
    if (!ok) { close(); return false; }
    void* builder = nullptr;
    if (create_builder(&builder) != 0 || !builder) { close(); return false; }
    set_rate(builder, sample_rate);
    set_channels(builder, 1);
    set_format(builder, 1);          // AAUDIO_FORMAT_PCM_I16
    set_performance(builder, 12);    // AAUDIO_PERFORMANCE_MODE_LOW_LATENCY
    const int32_t opened = open_stream(builder, &stream);
    delete_builder(builder);
    if (opened != 0 || !stream || get_rate(stream) != sample_rate || request_start(stream) != 0) {
      close();
      return false;
    }
    return true;
  }
  bool write(const int16_t* pcm, int frames) {
    int done = 0;
    while (done < frames) {
      const int32_t n = write_frames(stream, pcm + done, frames - done, 1000000000LL);  // 1 s
      if (n <= 0) return false;
      done += n;
    }
    return true;
  }
  // Frames written but not yet heard.
  uint64_t latency_frames() {
    const int64_t written = frames_written(stream);
    int64_t position = 0, time_ns = 0;
    if (timestamp(stream, 1 /* CLOCK_MONOTONIC */, &position, &time_ns) == 0) {
      const int64_t now_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
          std::chrono::steady_clock::now().time_since_epoch()).count();
      const int64_t heard = position + (now_ns - time_ns) * sample_rate / 1000000000LL;
      return written > heard ? static_cast<uint64_t>(written - heard) : 0;
    }
    const int64_t read = frames_read(stream);
    return written > read ? static_cast<uint64_t>(written - read) : 0;
  }
  void close() {
    if (stream && close_stream) close_stream(stream);
    stream = nullptr;
    if (library) dlclose(library);
    library = nullptr;
  }
};
#elif defined(__linux__)
struct Pulse {
  void* library = nullptr;
  void* stream = nullptr;
  using New = void* (*)(const char*, const char*, int, const char*, const char*, const PulseSpec*, const void*, const PulseBuffer*, int*);
  using Write = int (*)(void*, const void*, size_t, int*);
  using Free = void (*)(void*);
  using Latency = uint64_t (*)(void*, int*);
  New create = nullptr;
  Write write = nullptr;
  Free free = nullptr;
  Latency latency = nullptr;
  bool open() {
    library = dlopen("libpulse-simple.so.0", RTLD_NOW | RTLD_LOCAL);
    if (!library) return false;
    create = reinterpret_cast<New>(dlsym(library, "pa_simple_new"));
    write = reinterpret_cast<Write>(dlsym(library, "pa_simple_write"));
    free = reinterpret_cast<Free>(dlsym(library, "pa_simple_free"));
    latency = reinterpret_cast<Latency>(dlsym(library, "pa_simple_get_latency"));
    if (!create || !write || !free || !latency) { close(); return false; }
    const PulseSpec spec{3, sample_rate, 1}; // PA_SAMPLE_S16LE
    const PulseBuffer buffer{UINT32_MAX, 4096, UINT32_MAX, UINT32_MAX, UINT32_MAX};
    int error = 0;
    stream = create(nullptr, "MaestroVision", 1, nullptr, "Metronome", &spec, nullptr, &buffer, &error);
    if (!stream) { close(); return false; }
    return true;
  }
  void close() {
    if (stream && free) free(stream);
    stream = nullptr;
    if (library) dlclose(library);
    library = nullptr;
  }
};
// Desktop Linux: PulseAudio (simple API), loaded at run time.
struct AudioOut {
  Pulse pulse;
  void* stream = nullptr;
  bool open() {
    if (!pulse.open()) return false;
    stream = pulse.stream;
    return true;
  }
  bool write(const int16_t* pcm, int frames) {
    int error = 0;
    return pulse.write(pulse.stream, pcm, sizeof(int16_t) * static_cast<size_t>(frames), &error) >= 0;
  }
  uint64_t latency_frames() {
    int error = 0;
    const uint64_t latency_us = pulse.latency(pulse.stream, &error);
    return error == 0 && latency_us != UINT64_MAX ? latency_us * sample_rate / 1000000 : 0;
  }
  void close() {
    pulse.close();
    stream = nullptr;
  }
};
#endif
struct Voice { int age, length, kind, sound; double gain; };
struct Event { uint64_t frame, serial; int beat, subdivision, counting; };
struct ClockPoint { uint64_t frame; double quarters, rate; };
}

struct ns_metronome {
  std::mutex mutex;
  ns_metronome_config config{};
  ns_metronome_state state{};
  std::atomic<bool> quit{false};
  std::thread worker;
  uint64_t written = 0;
  uint64_t serial = 0;
  double next_frame = 0;
  int unit = 0, sub = 0, measure = 0, count_remaining = 0;
  int practice_measures = 0;
  double practice_seconds = 0;
  uint64_t practice_frames = 0;
  uint64_t practice_start_frame = 0;
  std::vector<Voice> voices;
  std::vector<Event> events;
  std::vector<ClockPoint> clock_points;
  double quarters = 0;
  bool paused = false;
  std::vector<ns_metronome_follow_measure> follow_plan;
  std::vector<double> follow_starts;
  int follow_index = 0, follow_sub = 0, repeat_start = -1, repeat_end = -1;
  int follow_config_subdivision = 0;
  double next_follow_quarter = 0;
  bool follow_done = false;
  uint64_t follow_end_frame = 0;
  double follow_start_quarter = 0;
  int64_t start_ns = 0;
  // Step 24: (steady time, audible position, state) per worker iteration, for
  // performance evaluation. Guarded by `mutex`.
  std::vector<navasync::capi::MetronomeClockSample> clock_ring;
};

namespace {
int units_per_pulse(const ns_metronome_config& c) {
  return c.compound_pulse && c.denominator == 8 && c.numerator % 3 == 0 ? 3 : 1;
}
int subdivisions(const ns_metronome_config& c) { return c.subdivision + 1; }
double frames_per_sub(const ns_metronome_config& c) {
  return sample_rate * 60.0 / c.bpm / subdivisions(c);
}
bool valid(const ns_metronome_config& c) {
  if (c.bpm < 20 || c.bpm > 300 || c.numerator < 1 || c.numerator > 32 ||
      (c.denominator != 2 && c.denominator != 4 && c.denominator != 8 && c.denominator != 16) ||
      c.subdivision < 0 || c.subdivision > 3 || c.sound < 0 || c.sound > 3 ||
      c.volume < 0 || c.volume > 1 || c.first_level < 0 || c.first_level > 1 ||
      c.beat_level < 0 || c.beat_level > 1 || c.sub_level < 0 || c.sub_level > 1 ||
      c.count_in < 0 || c.count_in > 4 || c.practice_duration < 0 || c.practice_duration > 86400 ||
      c.progress_start < 20 || c.progress_start > 300 || c.progress_target < 20 || c.progress_target > 300 ||
      c.progress_step < 1 || c.progress_step > 100 || c.progress_measures < 1 || c.progress_measures > 999) return false;
  if (c.group_count < 0 || c.group_count > 16) return false;
  if (c.group_count) {
    int sum = 0;
    for (int i = 0; i < c.group_count; ++i) {
      if (c.groups[i] < 1) return false;
      sum += c.groups[i];
    }
    if (sum != c.numerator) return false;
  }
  return true;
}
// Short synthesized clicks, with an attack and decaying envelope. Mixing is limited below 0 dBFS.
double sample(Voice& v) {
  const double t = static_cast<double>(v.age) / sample_rate;
  const int sound = v.sound;
  const double decay = std::exp(-t * (sound == 1 ? 70 : 105));
  const double attack = std::min(1.0, v.age / 48.0);
  const double release = std::min(1.0, (v.length - v.age) / 192.0);
  const double freq = v.kind == 2 ? 680 : v.kind == 1 ? 1000 : v.kind == 3 ? 1200 : 1450;
  double wave = 0;
  switch (sound) {
    case 0: wave = std::sin(2 * pi * freq * t) * 0.7 + std::sin(2 * pi * freq * 2.4 * t) * 0.3; break;
    case 1: wave = std::sin(2 * pi * freq * t); break;
    case 2: wave = (std::sin(2 * pi * freq * t) + std::sin(2 * pi * freq * 1.51 * t)) * 0.5; break;
    default: wave = (v.age % 17 < 8 ? 1.0 : -1.0) * std::exp(-t * 45); break;
  }
  ++v.age;
  return wave * decay * attack * release * v.gain;
}
void tick(ns_metronome& m, const ns_metronome_config& c, uint64_t frame) {
  const int factor = units_per_pulse(c);
  const int beat = m.unit / factor;
  const int counting = m.count_remaining > 0 ? 1 : 0;
  int kind = m.sub ? 2 : beat == 0 ? 0 : 1;
  if (!m.sub && c.group_count && m.unit > 0) {
    int sum = 0;
    for (int i = 0; i < c.group_count - 1; ++i) {
      sum += c.groups[i];
      if (sum == m.unit) kind = 3;
    }
  }
  m.events.push_back({frame, ++m.serial, beat, m.sub, counting});
  if (m.events.size() > 4096) m.events.erase(m.events.begin(), m.events.begin() + 2048);
  const double level = kind == 0 ? c.first_level : kind == 3 ? c.first_level * 0.7 :
      kind == 1 ? c.beat_level : c.sub_level;
  if (!c.mute && !c.visual_only && level > 0 && c.volume > 0) {
    m.voices.push_back({0, static_cast<int>(sample_rate * 0.035), kind, c.sound, level * c.volume * 0.22});
  }
  ++m.sub;
  if (m.sub == subdivisions(c)) {
    m.sub = 0;
    m.unit += factor;
    if (m.unit >= c.numerator) {
      m.unit = 0;
      if (m.count_remaining > 0) {
        --m.count_remaining;
        if (m.count_remaining == 0) m.practice_start_frame = static_cast<uint64_t>(m.next_frame + frames_per_sub(c));
      }
      else {
        ++m.measure;
        ++m.practice_measures;
        if (c.progress_enabled && m.practice_measures % c.progress_measures == 0) {
          std::lock_guard lock(m.mutex);
          m.config.bpm = std::min(c.progress_target, m.config.bpm + c.progress_step);
        }
      }
    }
  }
}
double follow_pulse(const ns_metronome_follow_measure& measure) {
  return 4.0 / measure.denominator *
      (measure.compound_pulse && measure.denominator == 8 ? 3 : 1);
}
void follow_click(ns_metronome& m, const ns_metronome_config& c, uint64_t frame) {
  const auto& measure = m.follow_plan[static_cast<size_t>(m.follow_index)];
  const double local = m.next_follow_quarter - m.follow_starts[static_cast<size_t>(m.follow_index)];
  const int beat = static_cast<int>(std::floor((local + 1e-8) / follow_pulse(measure)));
  int kind = m.follow_sub ? 2 : beat == 0 ? 0 : 1;
  if (!m.follow_sub && c.group_count && measure.numerator ==
      std::accumulate(c.groups, c.groups + c.group_count, 0)) {
    int sum = 0;
    for (int i = 0; i < c.group_count - 1; ++i) {
      sum += c.groups[i];
      if (std::abs(local - sum * 4.0 / measure.denominator) < 1e-7) kind = 3;
    }
  }
  m.events.push_back({frame, ++m.serial, beat, m.follow_sub, 0});
  if (m.events.size() > 4096) m.events.erase(m.events.begin(), m.events.begin() + 2048);
  const double level = kind == 0 ? c.first_level : kind == 3 ? c.first_level * 0.7 :
      kind == 1 ? c.beat_level : c.sub_level;
  if (!c.mute && !c.visual_only && level > 0 && c.volume > 0)
    m.voices.push_back({0, static_cast<int>(sample_rate * 0.035), kind, c.sound, level * c.volume * 0.22});
  m.next_follow_quarter += follow_pulse(measure) / subdivisions(c);
  m.follow_sub = (m.follow_sub + 1) % subdivisions(c);
}
void render(ns_metronome& m, int16_t* pcm, int frames) {
  ns_metronome_config c;
  bool paused;
  {
    std::lock_guard lock(m.mutex);
    c = m.config;
    paused = m.paused;
  }
  if (!m.follow_plan.empty() && !m.follow_done &&
      c.subdivision != m.follow_config_subdivision) {
    const auto& fm = m.follow_plan[static_cast<size_t>(m.follow_index)];
    const double start = m.follow_starts[static_cast<size_t>(m.follow_index)];
    const double step = follow_pulse(fm) / subdivisions(c);
    const int index = std::max(0, static_cast<int>(std::ceil(
        (std::max(start, m.quarters) - start - 1e-9) / step)));
    m.next_follow_quarter = start + index * step;
    m.follow_sub = index % subdivisions(c);
    m.follow_config_subdivision = c.subdivision;
  }
  double rate = m.follow_done ? 0 : c.bpm * (m.follow_plan.empty() ?
      (4.0 / c.denominator) * units_per_pulse(c) :
      follow_pulse(m.follow_plan[static_cast<size_t>(m.follow_index)])) /
      (60.0 * sample_rate);
  m.clock_points.push_back({m.written, m.quarters,
      paused || m.count_remaining > 0 || m.written < m.practice_start_frame ? 0.0 : rate});
  if (m.clock_points.size() > 4096) m.clock_points.erase(m.clock_points.begin(), m.clock_points.begin() + 2048);
  for (int i = 0; i < frames; ++i) {
    const uint64_t frame = m.written + i;
    if (paused) {
      pcm[i] = 0;
      m.next_frame += 1;
      ++m.practice_start_frame;
      m.voices.clear();
      continue;
    }
    if (m.follow_plan.empty() || m.count_remaining > 0 || frame < m.practice_start_frame) {
      while (m.next_frame <= frame + 0.000001) {
        tick(m, c, frame);
        m.next_frame += frames_per_sub(c);
      }
    } else if (!m.follow_done) {
      while (m.quarters + 1e-9 >= m.follow_starts[static_cast<size_t>(m.follow_index)] +
          m.follow_plan[static_cast<size_t>(m.follow_index)].length_quarters) {
        const int next = m.follow_index + 1;
        ++m.practice_measures;
        if (c.progress_enabled && m.practice_measures % c.progress_measures == 0) {
          std::lock_guard lock(m.mutex);
          m.config.bpm = std::min(c.progress_target, m.config.bpm + c.progress_step);
          c.bpm = m.config.bpm;
        }
        if (m.repeat_start >= 0 && next == m.repeat_end) {
          const double boundary = next == static_cast<int>(m.follow_plan.size()) ?
              m.follow_starts.back() + m.follow_plan.back().length_quarters :
              m.follow_starts[static_cast<size_t>(next)];
          const double overshoot = m.quarters - boundary;
          m.follow_index = m.repeat_start;
          m.quarters = m.follow_starts[static_cast<size_t>(m.follow_index)] + overshoot;
          if (c.count_in > 0) {
            m.count_remaining = c.count_in;
            m.unit = m.sub = 0;
            m.next_frame = frame + 1;
            m.practice_start_frame = frame + 1;
          }
        } else if (next >= static_cast<int>(m.follow_plan.size())) {
          m.follow_done = true;
          m.follow_end_frame = frame;
          m.clock_points.push_back({frame, m.quarters, 0});
          break;
        } else {
          m.follow_index = next;
        }
        m.measure = m.follow_index;
        m.follow_sub = 0;
        m.next_follow_quarter = m.follow_starts[static_cast<size_t>(m.follow_index)];
        rate = m.count_remaining > 0 ? 0 :
            c.bpm * follow_pulse(m.follow_plan[static_cast<size_t>(m.follow_index)]) /
                (60.0 * sample_rate);
        m.clock_points.push_back({frame, m.quarters, rate});
      }
      if (!m.follow_done && m.count_remaining == 0) {
        const double end = m.follow_starts[static_cast<size_t>(m.follow_index)] +
            m.follow_plan[static_cast<size_t>(m.follow_index)].length_quarters;
        while (m.next_follow_quarter < end - 1e-9 &&
            m.quarters + 1e-9 >= m.next_follow_quarter) follow_click(m, c, frame);
      }
    }
    if (!m.follow_done && m.count_remaining == 0 && frame >= m.practice_start_frame) {
      if (frame == m.practice_start_frame) m.clock_points.push_back({frame, m.quarters, rate});
      m.quarters += rate;
      ++m.practice_frames;
    }
    double mixed = 0;
    for (auto& v : m.voices) mixed += sample(v);
    m.voices.erase(std::remove_if(m.voices.begin(), m.voices.end(), [](const Voice& v) { return v.age >= v.length; }), m.voices.end());
    pcm[i] = static_cast<int16_t>(std::clamp(mixed, -0.95, 0.95) * 32767);
  }
  m.written += frames;
  m.practice_seconds = static_cast<double>(m.practice_frames) / sample_rate;
}
double clock_at(const ns_metronome& m, uint64_t played) {
  for (auto it = m.clock_points.rbegin(); it != m.clock_points.rend(); ++it) {
    if (it->frame <= played) return it->quarters + it->rate * (played - it->frame);
  }
  return 0;
}
double clock_rate_at(const ns_metronome& m, uint64_t played) {
  for (auto it = m.clock_points.rbegin(); it != m.clock_points.rend(); ++it) {
    if (it->frame <= played) return it->rate;
  }
  return 0;
}
/// Records the audible clock at the current steady time (caller holds m.mutex).
void record_clock(ns_metronome& m, uint64_t played) {
  using S = navasync::capi::MetronomeClockState;
  S state = S::kRunning;
  if (m.paused) state = S::kPaused;
  else if (m.follow_done && played >= m.follow_end_frame) state = S::kStopped;
  else if (clock_rate_at(m, played) <= 0.0) state = S::kCountIn;  // count-in or not started yet
  m.clock_ring.push_back({navasync::capi::steadyNowNs(), m.state.heard_quarters, state});
  if (m.clock_ring.size() > 4096) m.clock_ring.erase(m.clock_ring.begin(), m.clock_ring.begin() + 2048);
}
std::mutex& metronome_registry_mutex() {
  static auto* mutex = new std::mutex();
  return *mutex;
}
std::unordered_set<const ns_metronome*>& metronome_registry() {
  static auto* set = new std::unordered_set<const ns_metronome*>();
  return *set;
}
void run(ns_metronome* m) {
#if defined(__linux__)  // desktop Linux and Android
  AudioOut pulse;
  auto silent_origin = std::chrono::steady_clock::now();
  // Output latency when the device was closed: the silent clock continues
  // from the position that was heard (no jump).
  uint64_t silent_lag = 0, last_latency = 0;
  int16_t pcm[256];
  while (!m->quit.load()) {
    bool visual_only;
    {
      std::lock_guard lock(m->mutex);
      // Muted: nothing to play, so no device either. The clock is paced by
      // the steady clock, exactly like Visual only. (Paced by a device that
      // plays silence, it ran up to 20 % slow while the device buffer
      // filled, and Follow Score and the evaluation followed that.)
      visual_only = m->config.visual_only != 0 || m->config.mute != 0;
    }
    if (visual_only && pulse.stream) {
      pulse.close();
      silent_lag = std::min(last_latency, m->written);
      silent_origin = std::chrono::steady_clock::now() -
          std::chrono::duration_cast<std::chrono::steady_clock::duration>(
              std::chrono::duration<double>(static_cast<double>(m->written - silent_lag) / sample_rate));
    }
    if (!visual_only && !pulse.stream && !pulse.open()) {
      std::lock_guard lock(m->mutex);
      m->state.audio_error = 1;
      m->state.running = 0;
      break;
    }
    render(*m, pcm, 256);
    uint64_t played = m->written;
    if (visual_only) {
      played = m->written > silent_lag ? m->written - silent_lag : 0;
      std::this_thread::sleep_until(silent_origin +
          std::chrono::duration_cast<std::chrono::steady_clock::duration>(
              std::chrono::duration<double>(static_cast<double>(played) / sample_rate)));
    } else {
      if (!pulse.write(pcm, 256)) {
        std::lock_guard lock(m->mutex);
        m->state.audio_error = 1;
        m->state.running = 0;
        break;
      }
      const uint64_t latency_frames = pulse.latency_frames();
      last_latency = latency_frames;
      silent_lag = 0;
      played = m->written > latency_frames ? m->written - latency_frames : 0;
    }
    std::lock_guard lock(m->mutex);
    m->state.bpm = m->config.bpm;
    m->state.measure = m->measure;
    m->state.elapsed_seconds = m->practice_seconds;
    m->state.heard_quarters = clock_at(*m, played);
    record_clock(*m, played);
    for (auto it = m->events.rbegin(); it != m->events.rend(); ++it) {
      if (it->frame <= played) {
        if (it->serial > m->state.serial) {
          m->state.serial = it->serial;
          m->state.beat = it->beat;
          m->state.subdivision = it->subdivision;
          m->state.counting_in = it->counting;
        }
        break;
      }
    }
    if (m->config.practice_duration > 0 && m->practice_seconds >= m->config.practice_duration && m->count_remaining == 0) {
      m->state.running = 0;
      break;
    }
    if (m->follow_done && played >= m->follow_end_frame) { m->state.running = 0; break; }
  }
  pulse.close();
#else
  // A visual-only metronome needs no device. Audio requires a platform backend.
  int16_t pcm[256];
  const auto origin = std::chrono::steady_clock::now();
  while (!m->quit.load()) {
    {
      std::lock_guard lock(m->mutex);
      if (!m->config.visual_only && !m->config.mute) {
        m->state.audio_error = 1;
        m->state.running = 0;
        break;
      }
    }
    render(*m, pcm, 256);
    std::this_thread::sleep_until(origin +
        std::chrono::duration_cast<std::chrono::steady_clock::duration>(
            std::chrono::duration<double>(static_cast<double>(m->written) / sample_rate)));
    std::lock_guard lock(m->mutex);
    m->state.bpm = m->config.bpm;
    m->state.measure = m->measure;
    m->state.elapsed_seconds = m->practice_seconds;
    m->state.heard_quarters = clock_at(*m, m->written);
    record_clock(*m, m->written);
    if (!m->events.empty()) {
      const auto& event = m->events.back();
      m->state.serial = event.serial;
      m->state.beat = event.beat;
      m->state.subdivision = event.subdivision;
      m->state.counting_in = event.counting;
    }
    if (m->config.practice_duration > 0 && m->practice_seconds >= m->config.practice_duration && m->count_remaining == 0) {
      m->state.running = 0;
      break;
    }
    if (m->follow_done && m->written >= m->follow_end_frame) { m->state.running = 0; break; }
  }
#endif
}
}

extern "C" {
NS_API ns_metronome* ns_metronome_create() {
  try {
    auto* m = new ns_metronome;
    m->config.bpm = 100;
    m->config.numerator = m->config.denominator = 4;
    m->config.volume = 1;
    m->config.first_level = 1;
    m->config.beat_level = 0.75;
    m->config.sub_level = 0.45;
    m->config.progress_start = 60;
    m->config.progress_target = 120;
    m->config.progress_step = 5;
    m->config.progress_measures = 4;
    std::lock_guard lock(metronome_registry_mutex());
    metronome_registry().insert(m);
    return m;
  } catch (...) { return nullptr; }
}
NS_API void ns_metronome_destroy(ns_metronome* m) {
  if (!m) return;
  {
    // Unregistered first: a practice session reading the clock holds the
    // registry lock, so it finishes before the handle is released.
    std::lock_guard lock(metronome_registry_mutex());
    metronome_registry().erase(m);
  }
  ns_metronome_stop(m);
  delete m;
}
NS_API ns_status ns_metronome_configure(ns_metronome* m, const ns_metronome_config* c) {
  if (!m || !c || !valid(*c)) return NS_ERR_INVALID_ARGUMENT;
  std::lock_guard lock(m->mutex);
  m->config = *c;
  return NS_OK;
}
NS_API ns_status ns_metronome_start(ns_metronome* m) {
  if (!m) return NS_ERR_INVALID_ARGUMENT;
  ns_metronome_stop(m);
  {
    std::lock_guard lock(m->mutex);
    if (!valid(m->config)) return NS_ERR_INVALID_ARGUMENT;
    m->state = {};
    m->state.running = 1;
    if (m->config.progress_enabled) m->config.bpm = m->config.progress_start;
    m->state.bpm = m->config.bpm;
    m->written = m->serial = 0;
    m->next_frame = 0;
    m->unit = m->sub = m->measure = m->practice_measures = 0;
    m->count_remaining = m->config.count_in;
    m->practice_seconds = 0;
    m->practice_frames = 0;
    m->practice_start_frame = 0;
    m->quarters = 0;
    m->paused = false;
    m->clock_points.clear();
    m->clock_ring.clear();
    m->follow_index = m->follow_sub = 0;
    m->follow_config_subdivision = m->config.subdivision;
    m->quarters = m->follow_start_quarter;
    for (size_t i = 0; i < m->follow_plan.size(); ++i) {
      if (m->quarters < m->follow_starts[i] + m->follow_plan[i].length_quarters) {
        m->follow_index = static_cast<int>(i);
        break;
      }
    }
    m->next_follow_quarter = m->follow_plan.empty() ? 0 :
        m->follow_starts[static_cast<size_t>(m->follow_index)];
    if (!m->follow_plan.empty()) {
      const auto& fm = m->follow_plan[static_cast<size_t>(m->follow_index)];
      const double step = follow_pulse(fm) / subdivisions(m->config);
      while (m->next_follow_quarter + 1e-9 < m->quarters) {
        m->next_follow_quarter += step;
        m->follow_sub = (m->follow_sub + 1) % subdivisions(m->config);
      }
    }
    m->follow_done = false;
    m->follow_end_frame = 0;
    m->events.clear();
    m->voices.clear();
    m->quit = false;
  }
  try { m->worker = std::thread(run, m); }
  catch (...) { std::lock_guard lock(m->mutex); m->state.running = 0; return NS_ERR_INTERNAL; }
  return NS_OK;
}
NS_API void ns_metronome_stop(ns_metronome* m) {
  if (!m) return;
  m->quit = true;
  if (m->worker.joinable()) m->worker.join();
  std::lock_guard lock(m->mutex);
  m->state.running = 0;
  m->state.paused = 0;
}
NS_API void ns_metronome_pause(ns_metronome* m) {
  if (!m) return;
  std::lock_guard lock(m->mutex);
  if (m->state.running) { m->paused = true; m->state.paused = 1; }
}
NS_API void ns_metronome_resume(ns_metronome* m) {
  if (!m) return;
  std::lock_guard lock(m->mutex);
  m->paused = false;
  m->state.paused = 0;
}
NS_API ns_status ns_metronome_set_follow_plan(ns_metronome* m,
    const ns_metronome_follow_measure* measures, int32_t count,
    int32_t repeat_start, int32_t repeat_end) {
  if (!m || count < 0 || count > 10000 || (count && !measures)) return NS_ERR_INVALID_ARGUMENT;
  if ((repeat_start != -1 || repeat_end != -1) &&
      (repeat_start < 0 || repeat_end > count || repeat_end <= repeat_start)) return NS_ERR_INVALID_ARGUMENT;
  std::vector<ns_metronome_follow_measure> plan;
  std::vector<double> starts;
  double at = 0;
  for (int i = 0; i < count; ++i) {
    const auto& x = measures[i];
    if (!std::isfinite(x.length_quarters) || x.length_quarters <= 0 || x.numerator < 1 ||
        (x.denominator != 2 && x.denominator != 4 && x.denominator != 8 && x.denominator != 16) ||
        (x.compound_pulse && (x.denominator != 8 || x.numerator % 3 != 0))) return NS_ERR_INVALID_ARGUMENT;
    starts.push_back(at);
    at += x.length_quarters;
    plan.push_back(x);
  }
  std::lock_guard lock(m->mutex);
  if (m->state.running) return NS_ERR_STATE;
  m->follow_plan = std::move(plan);
  m->follow_starts = std::move(starts);
  m->repeat_start = repeat_start;
  m->repeat_end = repeat_end;
  m->follow_start_quarter = 0;
  return NS_OK;
}
NS_API ns_status ns_metronome_set_follow_start(ns_metronome* m, double quarter) {
  if (!m || !std::isfinite(quarter) || quarter < 0) return NS_ERR_INVALID_ARGUMENT;
  std::lock_guard lock(m->mutex);
  if (m->state.running || m->follow_plan.empty()) return NS_ERR_STATE;
  const double end = m->follow_starts.back() + m->follow_plan.back().length_quarters;
  if (quarter >= end) return NS_ERR_INVALID_ARGUMENT;
  m->follow_start_quarter = quarter;
  return NS_OK;
}
NS_API ns_status ns_metronome_get_state(ns_metronome* m, ns_metronome_state* state) {
  if (!m || !state) return NS_ERR_INVALID_ARGUMENT;
  std::lock_guard lock(m->mutex);
  *state = m->state;
  return NS_OK;
}
}

namespace navasync::capi {

int64_t steadyNowNs() noexcept {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

bool metronomeClockSince(ns_metronome* m, int64_t after_ns, std::vector<MetronomeClockSample>& out) {
  std::lock_guard registry(metronome_registry_mutex());
  if (!m || metronome_registry().count(m) == 0) return false;
  std::lock_guard lock(m->mutex);
  auto it = std::upper_bound(m->clock_ring.begin(), m->clock_ring.end(), after_ns,
                             [](int64_t t, const MetronomeClockSample& c) { return t < c.steady_ns; });
  out.insert(out.end(), it, m->clock_ring.end());
  if (!m->state.running) {
    const double q = m->clock_ring.empty() ? m->state.heard_quarters : m->clock_ring.back().heard_quarters;
    out.push_back({steadyNowNs(), q, MetronomeClockState::kStopped});
  }
  return true;
}

}  // namespace navasync::capi
