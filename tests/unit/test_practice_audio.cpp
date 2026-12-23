// Step 24: synthetic PCM performances through the real step 23 pitch
// detector and the performance evaluator (no microphone). Clean, harmonic,
// noisy, vibrato, quiet and loud tones, 44.1 / 48 kHz, several tempos,
// deliberate pitch / rhythm / duration errors, simulated latency, and the
// score-aware octave regression (no false acceptance).

#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "practice_sim.hpp"

namespace na = navasync::audio;
namespace np = navasync::practice;
namespace ps = navasync::test::practice;
namespace sa = navasync::test::audio;

namespace {

// "Ode"-like 2-bar melody plus a scale fragment: quarters, halves, eighths.
ps::SimScore melody(double bpm) {
  return ps::makeScore(bpm, {{64, 1}, {64, 1}, {65, 1}, {67, 1}, {67, 1}, {65, 1}, {64, 1}, {62, 1},
                             {60, 0.5}, {62, 0.5}, {64, 0.5}, {65, 0.5}, {67, 2}, {-1, 1}, {72, 1}});
}

struct Counts {
  int correct = 0, wrong = 0, octave = 0, missed = 0, uncertain = 0, on_time = 0, timed = 0, dur_ok = 0, dur = 0;
};

Counts count(const np::PerformanceEvaluator& ev) {
  Counts c;
  for (const auto& r : ev.results()) {
    if (ev.expected()[static_cast<size_t>(r.index)].rest) continue;
    c.correct += r.pitch == np::PitchVerdict::kCorrect;
    c.wrong += r.pitch == np::PitchVerdict::kWrongNote;
    c.octave += r.pitch == np::PitchVerdict::kOctaveError;
    c.missed += r.pitch == np::PitchVerdict::kMissed;
    c.uncertain += r.pitch == np::PitchVerdict::kUncertain;
    if (r.timing >= np::TimingVerdict::kOnTime && r.timing <= np::TimingVerdict::kVeryLate) {
      ++c.timed;
      c.on_time += r.timing == np::TimingVerdict::kOnTime;
    }
    if (r.duration >= np::DurationVerdict::kCorrect && r.duration <= np::DurationVerdict::kTooLong) {
      ++c.dur;
      c.dur_ok += r.duration == np::DurationVerdict::kCorrect;
    }
  }
  return c;
}

int notesOf(const ps::SimScore& s) {
  int n = 0;
  for (const auto& e : s.notes) n += !e.rest;
  return n;
}

}  // namespace

struct PerfectCase {
  const char* name;
  na::AlgorithmId algorithm;
  double rate;
  double bpm;
  int timbre;  // 0 sine, 1 harmonic
};

class PracticeAudioPerfect : public ::testing::TestWithParam<PerfectCase> {};

TEST_P(PracticeAudioPerfect, ExactPerformanceIsJudgedCorrect) {
  const auto c = GetParam();
  const auto s = melody(c.bpm);
  auto perf = ps::exactPerformance(s);
  for (auto& n : perf) n.weights = c.timbre == 0 ? std::vector<double>{1.0} : sa::sawWeights(8);
  ps::SimOptions o;
  o.rate = c.rate;
  o.algorithm = c.algorithm;
  const auto run = ps::simulate(s, perf, o);
  const auto k = count(run.evaluator);
  const int n = notesOf(s);
  EXPECT_EQ(k.correct, n) << c.name;
  EXPECT_EQ(k.on_time, k.timed) << c.name;
  EXPECT_EQ(k.timed, n) << c.name;
  EXPECT_EQ(k.dur_ok, k.dur) << c.name;
  // The repeated E and G (ties unknown) make two durations uncertain at most.
  EXPECT_GE(k.dur, n - 2) << c.name;
  const auto sum = run.evaluator.summary();
  EXPECT_EQ(sum.extra_notes, 0) << c.name;
  EXPECT_FALSE(sum.insufficient_data) << c.name;
  EXPECT_GE(sum.overall, 99.0) << c.name;
  for (const auto& r : run.evaluator.results()) {
    if (r.pitch == np::PitchVerdict::kCorrect) {
      EXPECT_LE(std::fabs(r.cents), 3.0) << c.name << " note " << r.index;
      EXPECT_LE(std::fabs(r.timing_error_ms), 40.0) << c.name << " note " << r.index;
    }
  }
}

INSTANTIATE_TEST_SUITE_P(
    Synthetic, PracticeAudioPerfect,
    ::testing::Values(PerfectCase{"yin_48k_90_sine", na::AlgorithmId::kYin, 48000, 90, 0},
                      PerfectCase{"yin_48k_90_harm", na::AlgorithmId::kYin, 48000, 90, 1},
                      PerfectCase{"mpm_48k_90_harm", na::AlgorithmId::kMpm, 48000, 90, 1},
                      PerfectCase{"yin_44k_90_harm", na::AlgorithmId::kYin, 44100, 90, 1},
                      PerfectCase{"mpm_44k_60_sine", na::AlgorithmId::kMpm, 44100, 60, 0},
                      PerfectCase{"yin_48k_60_harm", na::AlgorithmId::kYin, 48000, 60, 1},
                      PerfectCase{"yin_48k_120_harm", na::AlgorithmId::kYin, 48000, 120, 1},
                      PerfectCase{"mpm_48k_150_harm", na::AlgorithmId::kMpm, 48000, 150, 1}),
    [](const auto& param_info) { return std::string(param_info.param.name); });

TEST(PracticeAudio, NoiseVibratoAndLevels) {
  const auto s = melody(90);
  // White noise at about 20 dB SNR.
  {
    ps::SimOptions o;
    o.noise_rms = 0.35 * 0.5 * 0.1;
    const auto k = count(ps::simulate(s, ps::exactPerformance(s), o).evaluator);
    EXPECT_GE(k.correct, notesOf(s) - 1);
  }
  // ±25 cents vibrato: right notes, intonation not penalised.
  {
    auto perf = ps::exactPerformance(s);
    for (auto& n : perf) n.vibrato_cents = 25;
    const auto run = ps::simulate(s, perf, {});
    EXPECT_EQ(count(run.evaluator).correct, notesOf(s));
    for (const auto& r : run.evaluator.results()) {
      if (r.pitch != np::PitchVerdict::kCorrect || r.intonation == np::IntonationVerdict::kUncertain) continue;
      EXPECT_TRUE(r.intonation == np::IntonationVerdict::kExcellent || r.intonation == np::IntonationVerdict::kGood)
          << "note " << r.index << " cents " << r.cents;
    }
  }
  // Quiet (−30 dBFS) and loud (−6 dBFS) playing.
  for (double db : {-30.0, -6.0}) {
    auto perf = ps::exactPerformance(s);
    for (auto& n : perf) n.amp = sa::dbToAmp(db) * 1.4;
    EXPECT_EQ(count(ps::simulate(s, perf, {}).evaluator).correct, notesOf(s)) << db;
  }
}

TEST(PracticeAudio, DeliberateErrorsAreReported) {
  const auto s = ps::makeScore(80, {{60, 1}, {62, 1}, {64, 1}, {65, 1}, {67, 2}, {69, 2}, {71, 1}, {72, 1}, {74, 1}, {76, 1}});
  const double beat = 750.0;
  auto p = ps::exactPerformance(s);
  p[1].midi = 63;                  // wrong note (D# for D)
  p[2].midi = 76;                  // octave error (E5 for E4)
  p[3].cents = 32;                 // sharp: needs improvement
  p[4].onset_ms += 260;            // late G
  p[4].duration_ms -= 260;
  p[5].duration_ms = 0.45 * 2 * beat;   // A much too short
  p[6].onset_ms -= 230;            // early B
  p[6].duration_ms += 230;
  p[5].duration_ms = std::min(p[5].duration_ms, p[6].onset_ms - p[5].onset_ms - 40);
  p.erase(p.begin() + 8);          // D5 missed
  ps::SimNote extra;               // an extra note in the silence after the shortened A
  extra.midi = 79;
  extra.onset_ms = 6 * beat + 0.45 * 2 * beat + 100;
  extra.duration_ms = 150;
  p.push_back(extra);
  const auto run = ps::simulate(s, p, {});
  const auto& r = run.evaluator.results();
  EXPECT_EQ(r[0].pitch, np::PitchVerdict::kCorrect);
  EXPECT_EQ(r[1].pitch, np::PitchVerdict::kWrongNote);
  EXPECT_EQ(r[1].detected_midi, 63);
  EXPECT_EQ(r[2].pitch, np::PitchVerdict::kOctaveError);
  EXPECT_EQ(r[3].pitch, np::PitchVerdict::kCorrect);
  EXPECT_EQ(r[3].intonation, np::IntonationVerdict::kFair);
  EXPECT_NEAR(r[3].cents, 32, 4);
  EXPECT_EQ(r[4].timing, np::TimingVerdict::kLate);
  EXPECT_NEAR(r[4].timing_error_ms, 260, 40);
  EXPECT_EQ(r[5].duration, np::DurationVerdict::kTooShort);
  EXPECT_EQ(r[6].timing, np::TimingVerdict::kEarly);
  EXPECT_NEAR(r[6].timing_error_ms, -230, 40);
  EXPECT_EQ(r[8].pitch, np::PitchVerdict::kMissed);
  EXPECT_EQ(r[9].pitch, np::PitchVerdict::kCorrect);
  ASSERT_EQ(run.evaluator.extras().size(), 1u);
  EXPECT_EQ(run.evaluator.extras()[0].midi, 79);
}

// The default criteria on real detector output: held or clipped notes are
// judged by pitch and onset only, and one tone is one note.
TEST(PracticeAudio, DefaultCriteriaIgnoreDurations) {
  const auto s = ps::makeScore(80, {{60, 1}, {62, 1}, {64, 2}, {-1, 2}, {65, 2}, {67, 2}, {69, 1}, {71, 1}});
  auto p = ps::exactPerformance(s);
  p[0].duration_ms = 250;
  p[2].duration_ms += 1200;  // held over the rest
  p[3].duration_ms = 300;
  ps::SimOptions o;
  o.config = {};
  const auto run = ps::simulate(s, p, o);
  const auto sum = run.evaluator.summary();
  EXPECT_EQ(sum.correct, 7);
  EXPECT_EQ(sum.on_time, 7);
  EXPECT_EQ(sum.extra_notes, 0);
  EXPECT_NEAR(sum.overall, 100.0, 1e-9);
  EXPECT_FALSE(sum.duration.enabled);
}

TEST(PracticeAudio, SystemLatencyNeedsCalibration) {
  const auto s = melody(100);
  ps::SimOptions o;
  o.latency_ms = 150;  // e.g. Bluetooth output: everything sounds 150 ms late
  const auto k = count(ps::simulate(s, ps::exactPerformance(s), o).evaluator);
  EXPECT_EQ(k.correct, notesOf(s));
  EXPECT_LE(k.on_time, 1);  // all late without calibration
  o.config.latency_compensation_ms = 150;  // calibrated
  const auto k2 = count(ps::simulate(s, ps::exactPerformance(s), o).evaluator);
  EXPECT_EQ(k2.on_time, notesOf(s));
}

TEST(PracticeAudio, ScoreAwareOctaveResolutionWithoutFalseAcceptance) {
  // A timbre with a very weak fundamental and odd harmonics: the detector
  // reports most notes an octave high. Score context with acoustic evidence
  // should recover some of them...
  const std::vector<double> ambiguous = {0.05, 1, 0.04, 0.6, 0.03, 0.4, 0.02, 0.2};
  const auto s = ps::makeScore(90, {{57, 1}, {59, 1}, {60, 1}, {62, 1}, {64, 1}, {65, 1}, {67, 1}, {69, 1}});
  auto perf = ps::exactPerformance(s);
  for (auto& n : perf) n.weights = ambiguous;
  ps::SimOptions independent;
  independent.config.score_aware = false;
  const auto a = count(ps::simulate(s, perf, independent).evaluator);
  const auto b = count(ps::simulate(s, perf, {}).evaluator);
  EXPECT_GE(a.octave, 6);         // the raw detector's octave errors
  EXPECT_GT(b.correct, a.correct);
  EXPECT_LT(b.octave, a.octave);
  // ... but a musician who really plays an octave higher (clean harmonic
  // tones), or wrong notes near the expected ones, must never be accepted.
  for (const auto& w : {sa::sawWeights(6), std::vector<double>{1.0}, std::vector<double>{1, 0.02, 0.5, 0.02, 0.3}}) {
    auto high = ps::exactPerformance(s);
    for (auto& n : high) {
      n.midi += 12;
      n.weights = w;
    }
    const auto k = count(ps::simulate(s, high, {}).evaluator);
    EXPECT_EQ(k.correct, 0);
    EXPECT_EQ(k.octave, notesOf(s));
    auto near = ps::exactPerformance(s);
    for (size_t i = 0; i < near.size(); ++i) {
      near[i].midi += i % 2 ? 1 : -2;
      near[i].weights = w;
    }
    const auto k2 = count(ps::simulate(s, near, {}).evaluator);
    EXPECT_EQ(k2.correct, 0);
    EXPECT_EQ(k2.wrong, notesOf(s));
  }
}

TEST(PracticeAudio, EvaluationCostStaysWithinBudget) {
  // A 64-measure session: the evaluator's own update cost (excluding
  // detection) must stay far below the 20 ms target at the 95th percentile.
  std::vector<std::pair<int, double>> seq;
  for (int k = 0; k < 256; ++k) seq.push_back({60 + (k * 5) % 17, k % 3 == 0 ? 0.5 : 1.0});
  const auto s = ps::makeScore(140, seq);
  const auto run = ps::simulate(s, ps::exactPerformance(s, 30), {});
  auto v = run.update_ms;
  std::sort(v.begin(), v.end());
  const double p95 = v[static_cast<size_t>(0.95 * (v.size() - 1))];
  EXPECT_GE(count(run.evaluator).correct, notesOf(s) - 2);
#if defined(NDEBUG) && !defined(__SANITIZE_ADDRESS__)
  EXPECT_LT(p95, 2.0);
#endif
  EXPECT_LT(p95, 20.0);
}
