// Step 24: C ABI of real-time performance evaluation.
//
//   step 23 analysis thread ─▶ PitchTap::onPitchResults (detector mutex held)
//        └▶ practice mutex: frames / notes / open note + metronome clock
//           samples ─▶ PerformanceEvaluator::update
//   caller (Dart): polls state, changed results, extras, summary
//
// The session never opens the microphone and never stores audio. Times are
// converted to one session clock: steady-clock ms since ns_practice_start
// when the detector's samples carry timestamps (live capture, also across a
// capture restart after an interruption), else the detector's stream time.

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "last_error.hpp"
#include "navasync/io/json_writer.hpp"
#include "navasync/navasync_c.h"
#include "navasync/practice/performance_evaluator.hpp"
#include "practice_link.hpp"

namespace na = navasync::audio;
namespace np = navasync::practice;
using navasync::capi::setLastError;

struct ns_practice : navasync::capi::PitchTap {
  std::mutex mutex;
  ns_practice_config config{};
  std::vector<np::ExpectedNote> expected;
  std::vector<np::TimelineMeasure> measures;
  ns_pitch_detector* detector = nullptr;
  ns_metronome* metronome = nullptr;
  bool attached = false;
  std::unique_ptr<np::PerformanceEvaluator> evaluator;
  bool active = false;

  // Session clock.
  int64_t origin_ns = 0;
  const na::PitchDetector* generation = nullptr;  ///< detector instance of the current capture
  bool anchored = false;
  int64_t id_offset = 0, max_id = 0;
  double last_ms = 0.0;    ///< evaluation time (session ms)
  double audio_ms = 0.0;   ///< session time covered by analysed audio
  double lag_ms = 0.0;     ///< smoothed delivery lag of the analysed audio
  bool lag_known = false;
  int64_t last_clock_ns = 0;
  std::vector<navasync::capi::MetronomeClockSample> clock_buffer;
  std::vector<na::PitchFrame> frame_buffer;
  std::vector<na::NoteEvent> note_buffer;

  // Statistics.
  int64_t frames = 0, notes = 0, updates = 0;
  std::vector<double> update_ms;  // ring of the latest updates
  size_t update_next = 0;
  std::unordered_map<int64_t, double> onset_by_id;   // session id → raw onset (session ms)
  std::unordered_set<int> verdict_seen;              // expected indices with a first verdict
  std::vector<double> feedback_ms;

  void onPitchResults(const na::PitchDetector& d, const std::vector<na::PitchFrame>& f,
                      const std::vector<na::NoteEvent>& e) override;
  void onPitchDetectorGone() override {
    // Called with the detector's mutex held; the practice mutex is next in order.
    std::lock_guard lock(mutex);
    attached = false;
    detector = nullptr;
  }
  void evaluate(double now_ms);  // practice mutex held
  void pullClock();              // practice mutex held: newest metronome samples

  /// With a real-time score clock (a metronome), the evaluation follows the
  /// session clock, never only the arrival of audio: the musical position
  /// keeps advancing when the microphone delivers late or nothing at all.
  /// Audio still expected (normal delivery lag) is waited for; beyond that
  /// grace the time is marked as signal loss, so notes there are judged
  /// uncertain rather than missed. Practice mutex held.
  double liveTime() {
    const double now = static_cast<double>(navasync::capi::steadyNowNs() - origin_ns) / 1e6;
    const double grace = std::clamp(1.5 * (lag_known ? lag_ms : 0.0) + 150.0, kMinGraceMs, kMaxGraceMs);
    const double t = now - grace;
    if (t > audio_ms && evaluator) evaluator->markSignalLoss(audio_ms, t);
    return std::max(last_ms, t);
  }
  static constexpr double kMinGraceMs = 250.0;
  static constexpr double kMaxGraceMs = 1500.0;
};

namespace {

std::mutex& registryMutex() {
  static auto* m = new std::mutex();
  return *m;
}
std::unordered_set<const ns_practice*>& registry() {
  static auto* s = new std::unordered_set<const ns_practice*>();
  return *s;
}
bool live(const ns_practice* p) noexcept {
  if (!p) return false;
  std::lock_guard lock(registryMutex());
  return registry().count(p) != 0;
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

template <size_t N>
void copyText(char (&dst)[N], const std::string& text) {
  std::memset(dst, 0, N);
  std::memcpy(dst, text.data(), std::min(text.size(), N - 1));
}

template <size_t N>
std::string fromText(const char (&src)[N]) {
  return std::string(src, strnlen(src, N));
}

ns_practice_config toC(const np::PracticeConfig& c) {
  ns_practice_config o{};
  o.mode = static_cast<int32_t>(c.mode);
  o.score_aware = c.score_aware;
  o.reject_metronome_clicks = c.reject_metronome_clicks;
  o.evaluate_pitch = c.criteria.pitch;
  o.evaluate_timing = c.criteria.timing;
  o.evaluate_duration = c.criteria.duration;
  o.reference_a4 = c.reference_a4;
  o.timing_tolerance_beats = c.timing_tolerance_beats;
  o.timing_tolerance_min_ms = c.timing_tolerance_min_ms;
  o.timing_tolerance_max_ms = c.timing_tolerance_max_ms;
  o.significant_timing_factor = c.significant_timing_factor;
  o.search_window_beats = c.search_window_beats;
  o.search_window_max_ms = c.search_window_max_ms;
  o.intonation_excellent_cents = c.intonation_excellent_cents;
  o.intonation_good_cents = c.intonation_good_cents;
  o.intonation_fair_cents = c.intonation_fair_cents;
  o.duration_tolerance = c.duration_tolerance;
  o.duration_tolerance_min_ms = c.duration_tolerance_min_ms;
  o.min_confidence = c.min_confidence;
  o.latency_compensation_ms = c.latency_compensation_ms;
  o.weight_pitch = c.weight_pitch;
  o.weight_rhythm = c.weight_rhythm;
  o.weight_intonation = c.weight_intonation;
  o.weight_duration = c.weight_duration;
  o.extra_penalty_scale = c.extra_penalty_scale;
  o.extra_penalty_max = c.extra_penalty_max;
  o.min_evaluated_notes = c.min_evaluated_notes;
  o.min_metric_notes = c.min_metric_notes;
  o.min_coverage = c.min_coverage;
  return o;
}

np::PracticeConfig toCore(const ns_practice_config& o) {
  np::PracticeConfig c;
  if (o.mode != 0 && o.mode != 1) throw std::invalid_argument("mode must be 0 (guided) or 1 (free)");
  c.mode = static_cast<np::PracticeMode>(o.mode);
  c.score_aware = o.score_aware != 0;
  c.reject_metronome_clicks = o.reject_metronome_clicks != 0;
  c.criteria.pitch = o.evaluate_pitch != 0;
  c.criteria.timing = o.evaluate_timing != 0;
  c.criteria.duration = o.evaluate_duration != 0;
  c.reference_a4 = o.reference_a4;
  c.timing_tolerance_beats = o.timing_tolerance_beats;
  c.timing_tolerance_min_ms = o.timing_tolerance_min_ms;
  c.timing_tolerance_max_ms = o.timing_tolerance_max_ms;
  c.significant_timing_factor = o.significant_timing_factor;
  c.search_window_beats = o.search_window_beats;
  c.search_window_max_ms = o.search_window_max_ms;
  c.intonation_excellent_cents = o.intonation_excellent_cents;
  c.intonation_good_cents = o.intonation_good_cents;
  c.intonation_fair_cents = o.intonation_fair_cents;
  c.intonation_tolerance_cents = o.intonation_good_cents;
  c.duration_tolerance = o.duration_tolerance;
  c.duration_tolerance_min_ms = o.duration_tolerance_min_ms;
  c.min_confidence = o.min_confidence;
  c.latency_compensation_ms = o.latency_compensation_ms;
  c.weight_pitch = o.weight_pitch;
  c.weight_rhythm = o.weight_rhythm;
  c.weight_intonation = o.weight_intonation;
  c.weight_duration = o.weight_duration;
  c.extra_penalty_scale = o.extra_penalty_scale;
  c.extra_penalty_max = o.extra_penalty_max;
  c.min_evaluated_notes = o.min_evaluated_notes;
  c.min_metric_notes = o.min_metric_notes;
  c.min_coverage = o.min_coverage;
  if (auto why = c.validate(); !why.empty()) throw std::invalid_argument(why);
  return c;
}

np::ClockState toClock(int32_t s) {
  switch (s) {
    case 1: return np::ClockState::kCountIn;
    case 2: return np::ClockState::kRunning;
    case 3: return np::ClockState::kPaused;
    default: return np::ClockState::kStopped;
  }
}

double percentile(std::vector<double> v, double p) {
  if (v.empty()) return 0.0;
  std::sort(v.begin(), v.end());
  return v[static_cast<size_t>(std::lround(p * static_cast<double>(v.size() - 1)))];
}

}  // namespace

void ns_practice::evaluate(double now_ms) {
  if (!evaluator) return;
  evaluator->update(now_ms);
  ++updates;
  const double cost = evaluator->lastUpdateMs();
  if (update_ms.size() < 2048) {
    update_ms.push_back(cost);
  } else {
    update_ms[update_next] = cost;
    update_next = (update_next + 1) % update_ms.size();
  }
  // Feedback latency: from the detected onset to its first verdict.
  for (const auto& r : evaluator->results()) {
    if (r.detected_id < 0 || r.pitch == np::PitchVerdict::kPending || verdict_seen.count(r.index)) continue;
    verdict_seen.insert(r.index);
    auto it = onset_by_id.find(r.detected_id);
    if (it != onset_by_id.end() && feedback_ms.size() < 100000) feedback_ms.push_back(std::max(0.0, now_ms - it->second));
  }
}

void ns_practice::pullClock() {
  if (!metronome || !evaluator) return;
  clock_buffer.clear();
  if (navasync::capi::metronomeClockSince(metronome, last_clock_ns, clock_buffer)) {
    for (const auto& c : clock_buffer) {
      if (c.steady_ns < origin_ns) continue;
      evaluator->clock().add(static_cast<double>(c.steady_ns - origin_ns) / 1e6, c.heard_quarters,
                             toClock(static_cast<int32_t>(c.state)));
      if (c.state != navasync::capi::MetronomeClockState::kStopped) last_clock_ns = std::max(last_clock_ns, c.steady_ns);
    }
  }
}

void ns_practice::onPitchResults(const na::PitchDetector& d, const std::vector<na::PitchFrame>& f,
                                 const std::vector<na::NoteEvent>& e) {
  std::lock_guard lock(mutex);
  if (!active || !evaluator) return;
  // A new detector instance: the capture was (re)started; its stream time
  // and note ids restart.
  if (&d != generation) {
    const bool first = generation == nullptr;
    generation = &d;
    id_offset = max_id;
    const double before = last_ms;
    anchored = !std::isnan(d.streamMsAt(origin_ns));
    if (!first && anchored) {
      // The gap is bridged by the session clock; mark it as signal loss.
      const double resumed = (static_cast<double>(d.monotonicNs(0.0)) - static_cast<double>(origin_ns)) / 1e6;
      evaluator->markSignalLoss(before, std::max(before, resumed));
    }
  }
  // The anchor appears with the first timestamped block.
  if (!anchored) anchored = !std::isnan(d.streamMsAt(origin_ns));
  auto toSession = [&](double stream_ms) {
    if (!anchored) return stream_ms;
    const int64_t ns = d.monotonicNs(stream_ms);
    return ns < 0 ? stream_ms : static_cast<double>(ns - origin_ns) / 1e6;
  };
  auto mapNote = [&](na::NoteEvent n) {
    n.onset_ms = toSession(n.onset_ms);
    n.offset_ms = toSession(n.offset_ms);
    n.id += id_offset;
    max_id = std::max(max_id, n.id);
    onset_by_id.emplace(n.id, n.onset_ms);
    return n;
  };
  frame_buffer.assign(f.begin(), f.end());
  for (auto& x : frame_buffer) x.timestamp_ms = toSession(x.timestamp_ms);
  note_buffer.clear();
  for (const auto& n : e) note_buffer.push_back(mapNote(n));
  frames += static_cast<int64_t>(frame_buffer.size());
  notes += static_cast<int64_t>(note_buffer.size());

  if (anchored) pullClock();
  evaluator->addFrames(frame_buffer);
  evaluator->addNotes(note_buffer);
  auto open = d.openNote();
  if (open) open = mapNote(*open);
  evaluator->setOpenNote(open);
  const double covered = toSession(d.elapsedMs());
  audio_ms = std::max(audio_ms, covered);
  if (anchored && metronome) {
    const double lag = static_cast<double>(navasync::capi::steadyNowNs() - origin_ns) / 1e6 - covered;
    lag_ms = lag_known ? 0.9 * lag_ms + 0.1 * std::max(0.0, lag) : std::max(0.0, lag);
    lag_known = true;
  }
  last_ms = std::max(last_ms, audio_ms);
  evaluate(last_ms);
}

extern "C" {

NS_API void ns_practice_default_config(ns_practice_config* out) {
  if (out) *out = toC(np::PracticeConfig{});
}

NS_API ns_practice* ns_practice_create(void) {
  try {
    auto p = std::make_unique<ns_practice>();
    p->config = toC(np::PracticeConfig{});
    std::lock_guard lock(registryMutex());
    registry().insert(p.get());
    return p.release();
  } catch (...) {
    setLastError("cannot create the practice session");
    return nullptr;
  }
}

NS_API void ns_practice_detach(ns_practice* p) {
  if (!live(p)) return;
  ns_pitch_detector* d = nullptr;
  {
    std::lock_guard lock(p->mutex);
    d = p->attached ? p->detector : nullptr;
  }
  // Detector mutex before the practice mutex (the analysis thread's order).
  if (d) navasync::capi::pitchDetachTap(d, p);
  std::lock_guard lock(p->mutex);
  if (p->evaluator && p->active) p->evaluator->finish(p->last_ms);
  p->active = false;
  p->attached = false;
  p->detector = nullptr;
  p->metronome = nullptr;
}

NS_API void ns_practice_destroy(ns_practice* p) {
  {
    std::lock_guard lock(registryMutex());
    if (!p || registry().count(p) == 0) return;
  }
  ns_practice_detach(p);
  {
    std::lock_guard lock(registryMutex());
    registry().erase(p);
  }
  delete p;
}

NS_API ns_status ns_practice_set_score(ns_practice* p, const ns_practice_expected_note* notes, int32_t note_count,
                                       const ns_practice_measure* measures, int32_t measure_count) {
  return guarded([&] {
    if (!live(p)) return fail(NS_ERR_INVALID_ARGUMENT, "null or invalid practice session");
    if (note_count < 0 || measure_count < 0 || (note_count > 0 && !notes) || (measure_count > 0 && !measures)) {
      return fail(NS_ERR_INVALID_ARGUMENT, "invalid score arrays");
    }
    std::vector<np::ExpectedNote> e;
    e.reserve(static_cast<size_t>(note_count));
    for (int32_t i = 0; i < note_count; ++i) {
      const auto& n = notes[i];
      np::ExpectedNote x;
      x.key = fromText(n.key);
      x.exclusion = fromText(n.exclusion);
      x.measure = n.measure;
      x.measure_index = n.measure_index;
      x.rest = n.rest != 0;
      x.midi = n.midi;
      x.evaluable = n.evaluable != 0;
      x.tie_or_repeat_ambiguous = n.tie_or_repeat_ambiguous != 0;
      x.duration_estimated = n.duration_estimated != 0;
      x.onset_q = n.onset_quarters;
      x.duration_q = n.duration_quarters;
      e.push_back(std::move(x));
    }
    std::vector<np::TimelineMeasure> m;
    for (int32_t i = 0; i < measure_count; ++i) {
      const auto& x = measures[i];
      m.push_back({x.number, x.start_quarters, x.length_quarters, x.ms_per_quarter, x.beat_quarters});
    }
    std::lock_guard lock(p->mutex);
    if (p->active) return fail(NS_ERR_STATE, "the score cannot change during an evaluation; stop it first");
    // Validates the timeline (throws std::invalid_argument).
    np::PerformanceEvaluator check(e, m, toCore(p->config));
    p->expected = std::move(e);
    p->measures = std::move(m);
    p->evaluator.reset();
    return ok();
  });
}

NS_API ns_status ns_practice_configure(ns_practice* p, const ns_practice_config* config) {
  return guarded([&] {
    if (!live(p)) return fail(NS_ERR_INVALID_ARGUMENT, "null or invalid practice session");
    if (!config) return fail(NS_ERR_INVALID_ARGUMENT, "null configuration");
    toCore(*config);  // validates
    std::lock_guard lock(p->mutex);
    if (p->active) return fail(NS_ERR_STATE, "the configuration cannot change during an evaluation");
    p->config = *config;
    return ok();
  });
}

NS_API ns_status ns_practice_get_config(ns_practice* p, ns_practice_config* out) {
  if (!live(p) || !out) return fail(NS_ERR_INVALID_ARGUMENT, "null or invalid practice session");
  std::lock_guard lock(p->mutex);
  *out = p->config;
  return ok();
}

NS_API ns_status ns_practice_attach(ns_practice* p, ns_pitch_detector* d, ns_metronome* m) {
  return guarded([&] {
    if (!live(p)) return fail(NS_ERR_INVALID_ARGUMENT, "null or invalid practice session");
    if (!d) return fail(NS_ERR_INVALID_ARGUMENT, "a pitch detector is required");
    {
      std::lock_guard lock(p->mutex);
      if (p->active) return fail(NS_ERR_STATE, "stop the evaluation first");
    }
    ns_practice_detach(p);
    std::string error;
    if (!navasync::capi::pitchAttachTap(d, p, error)) return fail(NS_ERR_STATE, error);
    std::lock_guard lock(p->mutex);
    p->detector = d;
    p->metronome = m;
    p->attached = true;
    return ok();
  });
}

NS_API ns_status ns_practice_start(ns_practice* p) {
  return guarded([&] {
    if (!live(p)) return fail(NS_ERR_INVALID_ARGUMENT, "null or invalid practice session");
    std::lock_guard lock(p->mutex);
    if (!p->attached) return fail(NS_ERR_STATE, "attach a pitch detector first");
    if (p->expected.empty()) return fail(NS_ERR_STATE, "no expected notes");
    p->evaluator = std::make_unique<np::PerformanceEvaluator>(p->expected, p->measures, toCore(p->config));
    p->origin_ns = navasync::capi::steadyNowNs();
    p->generation = nullptr;
    p->anchored = false;
    p->id_offset = p->max_id = 0;
    p->last_ms = p->audio_ms = p->lag_ms = 0.0;
    p->lag_known = false;
    p->last_clock_ns = p->origin_ns;
    p->frames = p->notes = p->updates = 0;
    p->update_ms.clear();
    p->update_next = 0;
    p->onset_by_id.clear();
    p->verdict_seen.clear();
    p->feedback_ms.clear();
    p->active = true;
    return ok();
  });
}

NS_API ns_status ns_practice_stop(ns_practice* p) {
  return guarded([&] {
    if (!live(p)) return fail(NS_ERR_INVALID_ARGUMENT, "null or invalid practice session");
    std::lock_guard lock(p->mutex);
    if (p->evaluator && p->active) p->evaluator->finish(p->last_ms);
    p->active = false;
    return ok();
  });
}

NS_API ns_status ns_practice_submit_clock(ns_practice* p, double time_ms, double quarters, int32_t clock_state) {
  return guarded([&] {
    if (!live(p)) return fail(NS_ERR_INVALID_ARGUMENT, "null or invalid practice session");
    if (!std::isfinite(time_ms) || !std::isfinite(quarters) || clock_state < 0 || clock_state > 3) {
      return fail(NS_ERR_INVALID_ARGUMENT, "invalid clock sample");
    }
    std::lock_guard lock(p->mutex);
    if (!p->active || !p->evaluator) return fail(NS_ERR_STATE, "no evaluation in progress");
    p->evaluator->clock().add(time_ms, quarters, toClock(clock_state));
    return ok();
  });
}

NS_API ns_status ns_practice_update(ns_practice* p) {
  return guarded([&] {
    if (!live(p)) return fail(NS_ERR_INVALID_ARGUMENT, "null or invalid practice session");
    std::lock_guard lock(p->mutex);
    if (!p->active || !p->evaluator) return fail(NS_ERR_STATE, "no evaluation in progress");
    if (p->metronome) {
      // Real-time score clock: advance on the session clock (see liveTime).
      p->last_ms = p->liveTime();
      p->pullClock();
    }
    p->evaluate(p->last_ms);
    return ok();
  });
}

NS_API ns_status ns_practice_get_state(ns_practice* p, ns_practice_state* out) {
  return guarded([&] {
    if (!live(p) || !out) return fail(NS_ERR_INVALID_ARGUMENT, "null or invalid practice session");
    std::lock_guard lock(p->mutex);
    ns_practice_state s{};
    s.active = p->active;
    s.attached = p->attached;
    s.expected_notes = static_cast<int32_t>(p->expected.size());
    s.current_index = -1;
    s.position_quarters = std::numeric_limits<double>::quiet_NaN();
    s.now_ms = p->last_ms;
    s.frames = p->frames;
    s.notes = p->notes;
    s.updates = p->updates;
    if (p->evaluator) {
      const auto& ev = *p->evaluator;
      s.clock_state = static_cast<int32_t>(ev.clock().latestState());
      s.current_index = ev.currentIndex();
      s.result_count = static_cast<int32_t>(ev.results().size());
      s.extra_count = static_cast<int32_t>(ev.extras().size());
      s.ignored_detections = static_cast<int32_t>(ev.ignoredDetections());
      s.revision = ev.revision();
      if (auto q = ev.clock().quartersAt(p->last_ms)) s.position_quarters = *q;
      else if (auto lq = ev.clock().latestQuarters()) s.position_quarters = *lq;
      s.update_ms_last = ev.lastUpdateMs();
      s.update_ms_max = ev.maxUpdateMs();
      s.update_ms_p95 = percentile(p->update_ms, 0.95);
      s.feedback_latency_ms_p50 = percentile(p->feedback_ms, 0.5);
      s.feedback_latency_ms_p95 = percentile(p->feedback_ms, 0.95);
    }
    *out = s;
    return ok();
  });
}

NS_API int32_t ns_practice_read_results(ns_practice* p, uint64_t after_revision, ns_practice_note_result* out,
                                        int32_t capacity) {
  if (!live(p) || capacity < 0 || (capacity > 0 && !out)) {
    setLastError("null or invalid practice session or buffer");
    return -1;
  }
  try {
    std::lock_guard lock(p->mutex);
    if (!p->evaluator) return 0;
    int32_t n = 0;
    for (const auto& r : p->evaluator->results()) {
      if (n >= capacity) break;
      if (r.revision <= after_revision) continue;
      auto& o = out[n++];
      o = {};
      o.index = r.index;
      o.final = r.final;
      o.pitch = static_cast<int32_t>(r.pitch);
      o.timing = static_cast<int32_t>(r.timing);
      o.intonation = static_cast<int32_t>(r.intonation);
      o.duration = static_cast<int32_t>(r.duration);
      o.raw_midi = r.raw_midi;
      o.detected_midi = r.detected_midi;
      o.context_corrected = r.context_corrected;
      o.intonation_frames = r.intonation_frames;
      o.detected_id = r.detected_id;
      o.expected_hz = r.expected_hz;
      o.detected_hz = r.detected_hz;
      o.cents = r.cents;
      o.cents_spread = r.cents_spread;
      o.confidence = r.confidence;
      o.timing_error_ms = r.timing_error_ms;
      o.expected_duration_ms = r.expected_duration_ms;
      o.detected_duration_ms = r.detected_duration_ms;
      o.duration_error = r.duration_error;
      o.alignment_confidence = r.alignment_confidence;
      o.revision = r.revision;
      copyText(o.reason, r.reason);
    }
    setLastError("");
    return n;
  } catch (...) {
    setLastError("cannot read the results");
    return -1;
  }
}

NS_API int32_t ns_practice_read_extras(ns_practice* p, ns_practice_extra_note* out, int32_t capacity) {
  if (!live(p) || capacity < 0 || (capacity > 0 && !out)) {
    setLastError("null or invalid practice session or buffer");
    return -1;
  }
  std::lock_guard lock(p->mutex);
  if (!p->evaluator) return 0;
  int32_t n = 0;
  for (const auto& x : p->evaluator->extras()) {
    if (n >= capacity) break;
    auto& o = out[n++];
    o = {};
    o.detected_id = x.detected_id;
    o.midi = x.midi;
    o.measure = x.measure;
    o.during_rest = x.during_rest;
    o.final = x.final;
    o.onset_quarters = x.onset_q;
    o.onset_ms = x.onset_ms;
    o.duration_ms = x.duration_ms;
    o.confidence = x.confidence;
  }
  return n;
}

NS_API char* ns_practice_summary_json(ns_practice* p) {
  if (!live(p)) {
    setLastError("null or invalid practice session");
    return nullptr;
  }
  try {
    std::lock_guard lock(p->mutex);
    navasync::JsonWriter w(0);
    w.beginObject();
    w.field("format", "navasync.performance_summary/1");
    if (!p->evaluator) {
      w.field("available", false);
      w.endObject();
      return dup(w.str());
    }
    const auto s = p->evaluator->summary();
    w.field("available", true);
    w.key("criteria").beginObject();
    w.field("pitch", s.criteria.pitch);
    w.field("timing", s.criteria.timing);
    w.field("duration", s.criteria.duration);
    w.endObject();
    w.field("expected_notes", s.expected_notes);
    w.field("evaluated_notes", s.evaluated_notes);
    w.field("pending", s.pending);
    w.field("correct", s.correct);
    w.field("played", s.played);
    w.field("wrong", s.wrong);
    w.field("octave_errors", s.octave_errors);
    w.field("missed", s.missed);
    w.field("uncertain", s.uncertain);
    w.field("excluded", s.excluded);
    w.field("extra_notes", s.extra_notes);
    w.field("ignored_clicks", s.ignored_clicks);
    w.field("on_time", s.on_time);
    w.field("early", s.early);
    w.field("late", s.late);
    w.field("very_early", s.very_early);
    w.field("very_late", s.very_late);
    w.field("context_corrections", s.context_corrections);
    w.field("coverage", s.coverage, 4);
    w.field("insufficient_data", s.insufficient_data);
    w.field("overall", s.overall, 2);
    w.field("extra_penalty", s.extra_penalty, 2);
    w.field("mean_timing_error_ms", s.mean_timing_error_ms, 1);
    w.field("mean_cents", s.mean_cents, 1);
    w.field("weight_note", s.weight_note);
    auto metric = [&](const char* name, const np::Metric& m) {
      w.key(name).beginObject();
      w.field("enabled", m.enabled);
      w.field("available", m.available);
      w.field("percent", m.percent, 2);
      w.field("measured", m.measured);
      w.field("good", m.good);
      w.field("weight", m.weight, 2);
      w.field("effective_weight", m.effective_weight, 2);
      w.endObject();
    };
    w.key("metrics").beginObject();
    metric("pitch", s.pitch);
    metric("rhythm", s.rhythm);
    metric("intonation", s.intonation);
    metric("duration", s.duration);
    w.endObject();
    w.key("measures").beginArray();
    for (const auto& m : s.measures) {
      w.beginObject();
      w.field("number", m.number);
      w.field("expected", m.expected);
      w.field("evaluated", m.evaluated);
      w.field("correct", m.correct);
      w.field("played", m.played);
      w.field("wrong", m.wrong);
      w.field("octave", m.octave);
      w.field("missed", m.missed);
      w.field("uncertain", m.uncertain);
      w.field("excluded", m.excluded);
      w.field("early", m.early);
      w.field("late", m.late);
      w.field("intonation_problems", m.intonation_problems);
      w.field("short_notes", m.short_notes);
      w.field("long_notes", m.long_notes);
      w.field("extras", m.extras);
      w.endObject();
    }
    w.endArray();
    w.endObject();
    setLastError("");
    return dup(w.str());
  } catch (...) {
    setLastError("cannot build the summary");
    return nullptr;
  }
}

NS_API char* ns_practice_verdict_keys_json(void) {
  try {
    navasync::JsonWriter w(0);
    w.beginObject();
    auto list = [&](const char* name, int count, const char* (*key)(int)) {
      w.key(name).beginArray();
      for (int i = 0; i < count; ++i) w.value(key(i));
      w.endArray();
    };
    list("pitch", 8, [](int i) { return np::pitchVerdictKey(static_cast<np::PitchVerdict>(i)); });
    list("timing", 8, [](int i) { return np::timingVerdictKey(static_cast<np::TimingVerdict>(i)); });
    list("intonation", 7, [](int i) { return np::intonationVerdictKey(static_cast<np::IntonationVerdict>(i)); });
    list("duration", 6, [](int i) { return np::durationVerdictKey(static_cast<np::DurationVerdict>(i)); });
    w.endObject();
    return dup(w.str());
  } catch (...) {
    return nullptr;
  }
}

}  // extern "C"
