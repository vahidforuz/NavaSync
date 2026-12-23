#pragma once

// Step 24: end-to-end simulation of a Guided practice session without a
// microphone. A performance is rendered to PCM (synthetic_audio.hpp), fed to
// the real step 23 PitchDetector in capture-sized blocks, and its frames,
// completed notes and open note are passed to the PerformanceEvaluator
// together with a metronome-like score clock (count-in, then a constant
// tempo), exactly as the C API does live. Used by the integration tests and
// the practice benchmark.

#include <algorithm>
#include <chrono>
#include <map>
#include <set>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "navasync/audio/pitch_detector.hpp"
#include "navasync/practice/performance_evaluator.hpp"
#include "synthetic_audio.hpp"

namespace navasync::test::practice {

namespace na = navasync::audio;
namespace np = navasync::practice;
namespace sa = navasync::test::audio;

/// An expected score: notes (MIDI or −1 for a rest, duration in quarters)
/// in `beats_per_measure`/4 at `bpm`.
struct SimScore {
  std::vector<np::ExpectedNote> notes;
  std::vector<np::TimelineMeasure> measures;
  double mpq = 500.0;
  double end_q = 0.0;
};

inline SimScore makeScore(double bpm, const std::vector<std::pair<int, double>>& seq, int beats_per_measure = 4) {
  SimScore s;
  s.mpq = 60000.0 / bpm;
  double q = 0.0;
  for (size_t k = 0; k < seq.size(); ++k) {
    np::ExpectedNote e;
    e.key = "0|e" + std::to_string(k);
    e.rest = seq[k].first < 0;
    e.midi = seq[k].first;
    e.onset_q = q;
    e.duration_q = seq[k].second;
    e.measure = static_cast<int>(std::floor(q / beats_per_measure + 1e-9)) + 1;
    e.measure_index = e.measure - 1;
    s.notes.push_back(e);
    q += seq[k].second;
  }
  for (size_t k = 0; k + 1 < s.notes.size(); ++k) {
    s.notes[k].tie_or_repeat_ambiguous =
        !s.notes[k].rest && !s.notes[k + 1].rest && s.notes[k].midi == s.notes[k + 1].midi;
  }
  s.end_q = q;
  const int measures = static_cast<int>(std::ceil(q / beats_per_measure - 1e-9));
  for (int m = 0; m < std::max(1, measures); ++m) {
    s.measures.push_back({m + 1, 1.0 * beats_per_measure * m, 1.0 * beats_per_measure, s.mpq, 1.0});
  }
  return s;
}

/// One played note, in musical ms from the first downbeat.
struct SimNote {
  int midi = 60;
  double onset_ms = 0.0;
  double duration_ms = 400.0;
  double cents = 0.0;
  double amp = 0.35;
  std::vector<double> weights = sa::sawWeights(6);
  double vibrato_cents = 0.0;
};

/// The exact performance of a score (notes end `gap_ms` before the next onset).
inline std::vector<SimNote> exactPerformance(const SimScore& s, double gap_ms = 40.0) {
  std::vector<SimNote> p;
  for (const auto& e : s.notes) {
    if (e.rest) continue;
    SimNote n;
    n.midi = e.midi;
    n.onset_ms = e.onset_q * s.mpq;
    n.duration_ms = e.duration_q * s.mpq - gap_ms;
    p.push_back(n);
  }
  return p;
}

struct SimOptions {
  double rate = 48000.0;
  na::AlgorithmId algorithm = na::AlgorithmId::kYin;
  double count_in_ms = 1000.0;
  double noise_rms = 0.0;        ///< white noise added to the whole take
  double latency_ms = 0.0;       ///< audio arrives this much late (uncompensated system latency)
  double tail_ms = 1500.0;
  size_t block = 480;            ///< capture block in samples
  /// All three criteria graded unless a test chooses otherwise.
  np::PracticeConfig config = [] {
    np::PracticeConfig c;
    c.criteria = {true, true, true};
    return c;
  }();
  /// Added to config.latency_compensation_ms: the detector's onset bias,
  /// as the app configures it (see detectorOnsetBiasMs).
  bool compensate_detector_bias = true;
};

/// Measured median onset delay of the note tracker (step 23 benchmark,
/// melodies): the app subtracts it from detected times.
inline double detectorOnsetBiasMs(na::AlgorithmId a) { return a == na::AlgorithmId::kMpm ? 8.0 : 20.0; }

inline std::vector<float> render(const std::vector<SimNote>& notes, double start_ms, double total_ms, double rate) {
  std::vector<float> audio(static_cast<size_t>(total_ms / 1000.0 * rate), 0.0f);
  for (const auto& n : notes) {
    const double f0 = sa::midiHz(n.midi + n.cents / 100.0);
    std::vector<float> t;
    if (n.vibrato_cents > 0.0) {
      const double vib = n.vibrato_cents;
      t = sa::modulated([f0, vib](double x) { return f0 * std::exp2(vib * std::sin(2 * sa::kPi * 5.5 * x) / 1200.0); },
                        n.duration_ms / 1000.0, rate, n.amp, n.weights);
    } else {
      t = sa::tone(f0, n.duration_ms / 1000.0, rate, n.amp, n.weights);
    }
    sa::fade(t, rate, 4.0);
    const size_t at = static_cast<size_t>((start_ms + n.onset_ms) / 1000.0 * rate);
    for (size_t i = 0; i < t.size() && at + i < audio.size(); ++i) audio[at + i] += t[i];
  }
  return audio;
}

struct SimRun {
  np::PerformanceEvaluator evaluator;
  double max_update_ms = 0.0;
  std::vector<double> update_ms;    ///< evaluator cost per update
  std::vector<double> detect_ms;    ///< detector cost per capture block
  std::vector<double> feedback_ms;  ///< detected onset (stream) → first pitch verdict (stream time of the update)
  std::vector<double> first_verdict_ms;  ///< per expected note: stream time of its first pitch verdict (NaN none)
  double take_start_ms = 0.0;            ///< stream time of musical time 0 (count-in + latency)
};

inline SimRun simulate(const SimScore& s, const std::vector<SimNote>& performance, SimOptions o) {
  np::PracticeConfig cfg = o.config;
  if (o.compensate_detector_bias) cfg.latency_compensation_ms += detectorOnsetBiasMs(o.algorithm);
  SimRun run{np::PerformanceEvaluator(s.notes, s.measures, cfg), 0.0, {}, {}, {}, {}, 0.0};
  run.first_verdict_ms.assign(s.notes.size(), std::nan(""));
  run.take_start_ms = o.count_in_ms + o.latency_ms;
  std::map<int64_t, double> onset_by_id;
  std::set<int> verdict_seen;
  na::PitchConfig pc;
  pc.sample_rate = o.rate;
  pc.algorithm = o.algorithm;
  na::PitchDetector detector(pc);
  const double total_ms = o.count_in_ms + o.latency_ms + s.end_q * s.mpq + o.tail_ms;
  auto audio = render(performance, o.count_in_ms + o.latency_ms, total_ms, o.rate);
  if (o.noise_rms > 0.0) sa::mixInto(audio, sa::whiteNoise(total_ms / 1000.0, o.rate, o.noise_rms, 4242));
  std::vector<na::PitchFrame> frames;
  std::vector<na::NoteEvent> events;
  for (size_t i = 0; i < audio.size(); i += o.block) {
    const size_t n = std::min(o.block, audio.size() - i);
    frames.clear();
    events.clear();
    const auto t_detect = std::chrono::steady_clock::now();
    detector.process(std::span<const float>(audio.data() + i, n), -1, frames, events);
    run.detect_ms.push_back(
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t_detect).count());
    for (const auto& e : events) onset_by_id.emplace(e.id, e.onset_ms);
    if (auto open = detector.openNote()) onset_by_id.emplace(open->id, open->onset_ms);
    const double now = 1000.0 * static_cast<double>(i + n) / o.rate;
    // The metronome clock: count-in, then the score tempo.
    const double musical = now - o.count_in_ms;
    run.evaluator.clock().add(now, std::max(0.0, musical) / s.mpq,
                              musical < 0 ? np::ClockState::kCountIn : np::ClockState::kRunning);
    run.evaluator.addFrames(frames);
    run.evaluator.addNotes(events);
    run.evaluator.setOpenNote(detector.openNote());
    run.evaluator.update(now);
    run.update_ms.push_back(run.evaluator.lastUpdateMs());
    for (const auto& r : run.evaluator.results()) {
      auto& first = run.first_verdict_ms[static_cast<size_t>(r.index)];
      if (std::isnan(first) && r.pitch != np::PitchVerdict::kPending) first = now;
      if (r.detected_id < 0 || r.pitch == np::PitchVerdict::kPending || verdict_seen.count(r.index)) continue;
      verdict_seen.insert(r.index);
      if (auto it = onset_by_id.find(r.detected_id); it != onset_by_id.end()) run.feedback_ms.push_back(now - it->second);
    }
  }
  events.clear();
  detector.flush(events);
  run.evaluator.addNotes(events);
  run.evaluator.setOpenNote(std::nullopt);
  run.evaluator.finish(total_ms);
  run.max_update_ms = run.evaluator.maxUpdateMs();
  if (std::getenv("PRACTICE_DEBUG")) {
    for (const auto& r : run.evaluator.results()) {
      const auto& e = run.evaluator.expected()[static_cast<size_t>(r.index)];
      std::printf("%2d exp %3d q%5.2f pitch=%-9s det=%3d id=%lld timing=%-8s err=%6.1f dur=%s (%.0f/%.0f) cents=%.1f %s\n",
                  r.index, e.midi, e.onset_q, np::pitchVerdictKey(r.pitch), r.detected_midi,
                  static_cast<long long>(r.detected_id), np::timingVerdictKey(r.timing), r.timing_error_ms,
                  np::durationVerdictKey(r.duration), r.detected_duration_ms, r.expected_duration_ms, r.cents,
                  r.reason.c_str());
    }
    for (const auto& x : run.evaluator.extras()) {
      std::printf("   extra id=%lld midi %d q %.2f dur %.0f\n", static_cast<long long>(x.detected_id), x.midi, x.onset_q,
                  x.duration_ms);
    }
  }
  return run;
}

}  // namespace navasync::test::practice
