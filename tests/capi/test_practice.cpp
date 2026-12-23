// Step 24: C ABI of performance evaluation. A practice session listens to a
// pitch detector fed with synthetic PCM (ns_pitch_submit; no microphone) and
// follows either submitted clock samples or a real visual-only metronome
// running a Follow Score plan.

#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <string>
#include <thread>
#include <vector>

#include "navasync/navasync_c.h"
#include "synthetic_audio.hpp"

namespace sa = navasync::test::audio;

namespace {

std::string lastError() {
  char* e = ns_last_error();
  std::string s = e ? e : "";
  ns_string_free(e);
  return s;
}

std::string takeString(char* s) {
  std::string out = s ? s : "";
  ns_string_free(s);
  return out;
}

constexpr int kPitchCorrect = 1, kPitchWrong = 2, kPitchMissed = 4, kPitchUncertain = 5;
constexpr int kTimingOnTime = 1;

/// Quarter notes (MIDI) in 4/4, `mpq` ms per quarter.
struct Score {
  std::vector<ns_practice_expected_note> notes;
  std::vector<ns_practice_measure> measures;
  Score(const std::vector<int>& midi, double mpq) {
    for (size_t k = 0; k < midi.size(); ++k) {
      ns_practice_expected_note n{};
      std::snprintf(n.key, sizeof(n.key), "0|n%zu", k);
      n.measure = static_cast<int32_t>(k / 4) + 1;
      n.measure_index = n.measure - 1;
      n.midi = midi[k];
      n.evaluable = 1;
      n.onset_quarters = static_cast<double>(k);
      n.duration_quarters = 1.0;
      notes.push_back(n);
    }
    for (size_t m = 0; m * 4 < midi.size(); ++m) {
      measures.push_back({static_cast<int32_t>(m) + 1, 4.0 * static_cast<double>(m), 4.0, mpq, 1.0});
    }
  }
};

/// Renders the notes (quarter `mpq` apart, 40 ms gaps) after `lead_ms` of silence.
std::vector<float> render(const std::vector<int>& midi, double mpq, double lead_ms, double tail_ms, double rate = 48000) {
  std::vector<float> out(static_cast<size_t>((lead_ms / 1000.0) * rate), 0.0f);
  for (int m : midi) {
    auto t = sa::tone(sa::midiHz(m), (mpq - 40) / 1000.0, rate, 0.3, sa::sawWeights(6));
    sa::fade(t, rate, 4.0);
    sa::append(out, t);
    sa::append(out, std::vector<float>(static_cast<size_t>(0.040 * rate), 0.0f));
  }
  sa::append(out, std::vector<float>(static_cast<size_t>(tail_ms / 1000.0 * rate), 0.0f));
  return out;
}

struct Session {
  ns_pitch_detector* detector = ns_pitch_create();
  ns_practice* practice = ns_practice_create();
  ~Session() {
    ns_practice_destroy(practice);
    ns_pitch_destroy(detector);
  }
  std::vector<ns_practice_note_result> results(uint64_t after = 0) {
    std::vector<ns_practice_note_result> out(512);
    const int n = ns_practice_read_results(practice, after, out.data(), static_cast<int32_t>(out.size()));
    EXPECT_GE(n, 0) << lastError();
    out.resize(static_cast<size_t>(std::max(0, n)));
    return out;
  }
  ns_practice_state state() {
    ns_practice_state s{};
    EXPECT_EQ(ns_practice_get_state(practice, &s), NS_OK) << lastError();
    return s;
  }
  /// Submits audio in 10 ms blocks (stream time) with a submitted clock:
  /// count-in for `count_in_ms`, then `mpq` ms per quarter.
  void play(const std::vector<float>& audio, double count_in_ms, double mpq, double rate = 48000) {
    const size_t block = static_cast<size_t>(rate / 100);
    for (size_t i = 0; i < audio.size(); i += block) {
      const size_t n = std::min(block, audio.size() - i);
      const double t = 1000.0 * static_cast<double>(i + n) / rate;
      const double musical = t - count_in_ms;
      ASSERT_EQ(ns_practice_submit_clock(practice, t, std::max(0.0, musical) / mpq, musical < 0 ? 1 : 2), NS_OK)
          << lastError();
      ASSERT_EQ(ns_pitch_submit(detector, audio.data() + i, static_cast<int32_t>(n), -1), NS_OK) << lastError();
    }
    ASSERT_EQ(ns_pitch_finish(detector), NS_OK) << lastError();
  }
};

}  // namespace

TEST(PracticeCApi, AbiAndValidation) {
  EXPECT_EQ(ns_abi_version(), 16);
  // Mirrored by app/lib/src/practice/native_practice.dart (layoutOk).
  EXPECT_EQ(sizeof(ns_practice_expected_note), 176u);
  EXPECT_EQ(sizeof(ns_practice_measure), 40u);
  EXPECT_EQ(sizeof(ns_practice_config), 200u);
  EXPECT_EQ(sizeof(ns_practice_note_result), 232u);
  EXPECT_EQ(sizeof(ns_practice_extra_note), 56u);
  EXPECT_EQ(sizeof(ns_practice_state), 120u);
  ns_practice_config c{};
  ns_practice_default_config(&c);
  EXPECT_EQ(c.mode, 0);
  EXPECT_DOUBLE_EQ(c.reference_a4, 440.0);
  EXPECT_DOUBLE_EQ(c.weight_pitch + c.weight_rhythm + c.weight_intonation + c.weight_duration, 80.0);
  EXPECT_DOUBLE_EQ(c.weight_intonation, 0.0);
  const auto keys = takeString(ns_practice_verdict_keys_json());
  EXPECT_NE(keys.find("\"octave\""), std::string::npos) << keys;
  EXPECT_NE(keys.find("\"very_late\""), std::string::npos) << keys;

  // Invalid handles are rejected, never dereferenced.
  auto* bogus = reinterpret_cast<ns_practice*>(&c);
  EXPECT_EQ(ns_practice_start(nullptr), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(ns_practice_start(bogus), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(ns_practice_read_results(bogus, 0, nullptr, 0), -1);
  EXPECT_EQ(ns_practice_summary_json(bogus), nullptr);
  ns_practice_destroy(bogus);

  Session s;
  ns_practice_config bad = c;
  bad.timing_tolerance_min_ms = 500;
  bad.timing_tolerance_max_ms = 100;
  EXPECT_EQ(ns_practice_configure(s.practice, &bad), NS_ERR_INVALID_ARGUMENT);
  bad = c;
  bad.mode = 7;
  EXPECT_EQ(ns_practice_configure(s.practice, &bad), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(ns_practice_start(s.practice), NS_ERR_STATE);  // not attached
  ASSERT_EQ(ns_practice_attach(s.practice, s.detector, nullptr), NS_OK) << lastError();
  EXPECT_EQ(ns_practice_start(s.practice), NS_ERR_STATE);  // no score

  Score unsorted({60, 62, 64}, 500);
  std::swap(unsorted.notes[0].onset_quarters, unsorted.notes[2].onset_quarters);
  EXPECT_EQ(ns_practice_set_score(s.practice, unsorted.notes.data(), 3, unsorted.measures.data(), 1),
            NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(ns_practice_set_score(s.practice, nullptr, 3, nullptr, 0), NS_ERR_INVALID_ARGUMENT);

  // One session per detector.
  ns_practice* other = ns_practice_create();
  EXPECT_EQ(ns_practice_attach(other, s.detector, nullptr), NS_ERR_STATE);
  ns_practice_destroy(other);
}

TEST(PracticeCApi, EvaluatesASubmittedPerformance) {
  const std::vector<int> melody = {60, 62, 64, 65, 67, 69, 71, 72};
  const double mpq = 500;
  Session s;
  Score score(melody, mpq);
  ASSERT_EQ(ns_practice_set_score(s.practice, score.notes.data(), 8, score.measures.data(), 2), NS_OK) << lastError();
  ns_practice_config c{};
  ns_practice_default_config(&c);
  c.latency_compensation_ms = 20;  // the detector's onset bias (YIN)
  ASSERT_EQ(ns_practice_configure(s.practice, &c), NS_OK);
  ASSERT_EQ(ns_practice_attach(s.practice, s.detector, nullptr), NS_OK);
  ASSERT_EQ(ns_practice_start(s.practice), NS_OK);

  // The attached detector is locked against reconfiguration and reset.
  ns_pitch_config pc{};
  ns_pitch_default_config(&pc);
  EXPECT_EQ(ns_pitch_configure(s.detector, &pc), NS_ERR_STATE);
  EXPECT_EQ(ns_pitch_reset(s.detector), NS_ERR_STATE);
  // So is the score and the configuration.
  EXPECT_EQ(ns_practice_set_score(s.practice, score.notes.data(), 8, score.measures.data(), 2), NS_ERR_STATE);
  EXPECT_EQ(ns_practice_configure(s.practice, &c), NS_ERR_STATE);

  // The second-to-last note is played wrong (A for B).
  auto played = melody;
  played[6] = 69;
  s.play(render(played, mpq, 1000, 1200), 1000, mpq);
  ASSERT_EQ(ns_practice_stop(s.practice), NS_OK);

  const auto r = s.results();
  ASSERT_EQ(r.size(), 8u);
  for (const auto& x : r) {
    EXPECT_TRUE(x.final) << x.index;
    if (x.index == 6) {
      EXPECT_EQ(x.pitch, kPitchWrong);
      EXPECT_EQ(x.detected_midi, 69);
      continue;
    }
    EXPECT_EQ(x.pitch, kPitchCorrect) << x.index << " " << x.reason;
    EXPECT_EQ(x.timing, kTimingOnTime) << x.index << " err " << x.timing_error_ms;
    EXPECT_NEAR(x.expected_hz, sa::midiHz(melody[static_cast<size_t>(x.index)]), 0.01);
    EXPECT_LT(std::fabs(x.cents), 3.0);
  }
  // Only changes after a revision are returned.
  uint64_t latest = 0;
  for (const auto& x : r) latest = std::max(latest, x.revision);
  EXPECT_TRUE(s.results(latest).empty());

  const auto st = s.state();
  EXPECT_FALSE(st.active);
  EXPECT_TRUE(st.attached);
  EXPECT_EQ(st.expected_notes, 8);
  EXPECT_GT(st.frames, 300);
  EXPECT_GE(st.notes, 8);
  EXPECT_GT(st.updates, 300);
  EXPECT_LT(st.update_ms_p95, 20.0);
  EXPECT_GT(st.feedback_latency_ms_p50, 0.0);
  EXPECT_LT(st.feedback_latency_ms_p95, 1000.0);

  const auto summary = takeString(ns_practice_summary_json(s.practice));
  EXPECT_NE(summary.find("\"correct\":7"), std::string::npos) << summary;
  EXPECT_NE(summary.find("\"wrong\":1"), std::string::npos) << summary;
  EXPECT_NE(summary.find("\"insufficient_data\":false"), std::string::npos) << summary;

  // After stopping, the detector is free to be reconfigured once detached.
  ns_practice_detach(s.practice);
  EXPECT_EQ(ns_pitch_configure(s.detector, &pc), NS_OK) << lastError();
  EXPECT_FALSE(s.state().attached);
}

TEST(PracticeCApi, EvaluationCriteria) {
  ns_practice_config d{};
  ns_practice_default_config(&d);
  EXPECT_EQ(d.evaluate_pitch, 1);
  EXPECT_EQ(d.evaluate_timing, 1);
  EXPECT_EQ(d.evaluate_duration, 0);
  EXPECT_NE(takeString(ns_practice_verdict_keys_json()).find("\"not_evaluated\",\"played\""), std::string::npos);

  const std::vector<int> melody = {60, 62, 64, 65, 67, 69, 71, 72};
  auto played = melody;
  played[6] = 69;  // wrong pitch, on time
  const auto audio = render(played, 500, 1000, 1200);
  for (int mask = 0; mask < 8; ++mask) {
    SCOPED_TRACE(mask);
    Session s;
    Score score(melody, 500);
    ASSERT_EQ(ns_practice_set_score(s.practice, score.notes.data(), 8, score.measures.data(), 2), NS_OK);
    auto c = d;
    c.latency_compensation_ms = 20;
    c.evaluate_pitch = (mask & 1) != 0;
    c.evaluate_timing = (mask & 2) != 0;
    c.evaluate_duration = (mask & 4) != 0;
    if (mask == 0) {
      EXPECT_EQ(ns_practice_configure(s.practice, &c), NS_ERR_INVALID_ARGUMENT);
      EXPECT_NE(lastError().find("criterion"), std::string::npos);
      continue;
    }
    ASSERT_EQ(ns_practice_configure(s.practice, &c), NS_OK) << lastError();
    ns_practice_config back{};
    ASSERT_EQ(ns_practice_get_config(s.practice, &back), NS_OK);
    EXPECT_EQ(back.evaluate_pitch, c.evaluate_pitch);
    EXPECT_EQ(back.evaluate_timing, c.evaluate_timing);
    EXPECT_EQ(back.evaluate_duration, c.evaluate_duration);
    ASSERT_EQ(ns_practice_attach(s.practice, s.detector, nullptr), NS_OK);
    ASSERT_EQ(ns_practice_start(s.practice), NS_OK);
    s.play(audio, 1000, 500);
    ASSERT_EQ(ns_practice_stop(s.practice), NS_OK);
    for (const auto& r : s.results()) {
      EXPECT_EQ(r.pitch, !(mask & 1) ? 7 : r.index == 6 ? kPitchWrong : kPitchCorrect) << r.index;
      EXPECT_EQ(r.timing, mask & 2 ? kTimingOnTime : 7) << r.index;
      if (!(mask & 4)) { EXPECT_EQ(r.duration, 5) << r.index; }
    }
    const auto json = takeString(ns_practice_summary_json(s.practice));
    if (!(mask & 1)) { EXPECT_NE(json.find("\"overall\":100"), std::string::npos) << json; }
    EXPECT_NE(json.find(std::string("\"criteria\":{\"pitch\":") + (mask & 1 ? "true" : "false")), std::string::npos) << json;
  }
}

TEST(PracticeCApi, SilenceIsMissedAndRestartDiscardsResults) {
  const std::vector<int> melody = {64, 66, 68, 69, 71};
  Session s;
  Score score(melody, 400);
  ASSERT_EQ(ns_practice_set_score(s.practice, score.notes.data(), 5, score.measures.data(), 2), NS_OK);
  ASSERT_EQ(ns_practice_attach(s.practice, s.detector, nullptr), NS_OK);
  ASSERT_EQ(ns_practice_start(s.practice), NS_OK);
  s.play(std::vector<float>(48000 * 3, 0.0f), 300, 400);
  ASSERT_EQ(ns_practice_stop(s.practice), NS_OK);
  for (const auto& x : s.results()) EXPECT_EQ(x.pitch, kPitchMissed) << x.index;
  EXPECT_NE(takeString(ns_practice_summary_json(s.practice)).find("\"overall\":0"), std::string::npos);
  // A restart begins a fresh evaluation.
  ASSERT_EQ(ns_practice_start(s.practice), NS_OK);
  for (const auto& x : s.results()) EXPECT_EQ(x.pitch, 0) << "pending";
  ASSERT_EQ(ns_practice_stop(s.practice), NS_OK);
}

TEST(PracticeCApi, DestroyingAttachedHandlesIsSafe) {
  auto* d = ns_pitch_create();
  auto* p = ns_practice_create();
  Score score({60, 62}, 500);
  ASSERT_EQ(ns_practice_set_score(p, score.notes.data(), 2, score.measures.data(), 1), NS_OK);
  ASSERT_EQ(ns_practice_attach(p, d, nullptr), NS_OK);
  ASSERT_EQ(ns_practice_start(p), NS_OK);
  ns_pitch_destroy(d);  // the session is detached, not left dangling
  ns_practice_state st{};
  ASSERT_EQ(ns_practice_get_state(p, &st), NS_OK);
  EXPECT_FALSE(st.attached);
  EXPECT_EQ(ns_practice_stop(p), NS_OK);
  ns_practice_destroy(p);

  // And the other way round: a destroyed session releases its detector.
  d = ns_pitch_create();
  p = ns_practice_create();
  ASSERT_EQ(ns_practice_attach(p, d, nullptr), NS_OK);
  ns_practice_destroy(p);
  ns_pitch_config pc{};
  ns_pitch_default_config(&pc);
  EXPECT_EQ(ns_pitch_configure(d, &pc), NS_OK);
  const std::vector<float> silence(4800, 0.0f);
  EXPECT_EQ(ns_pitch_submit(d, silence.data(), 4800, -1), NS_OK);
  ns_pitch_destroy(d);
}

// The live path: a visual-only metronome running a Follow Score plan is the
// clock, the detector receives timestamped blocks paced in real time (as the
// capture thread delivers them). No microphone is opened.
TEST(PracticeCApi, FollowsARealMetronomeClock) {
  const std::vector<int> melody = {67, 69, 71, 72, 74, 72, 71, 69};
  const int bpm = 150;
  const double mpq = 60000.0 / bpm;
  Session s;
  Score score(melody, mpq);
  ASSERT_EQ(ns_practice_set_score(s.practice, score.notes.data(), 8, score.measures.data(), 2), NS_OK);
  ns_practice_config c{};
  ns_practice_default_config(&c);
  c.latency_compensation_ms = 20;
  ASSERT_EQ(ns_practice_configure(s.practice, &c), NS_OK);

  ns_metronome* m = ns_metronome_create();
  ns_metronome_config mc{};
  mc.bpm = bpm;
  mc.numerator = mc.denominator = 4;
  mc.visual_only = 1;
  mc.count_in = 1;  // one bar of count-in
  mc.volume = mc.first_level = mc.beat_level = mc.sub_level = 1;
  mc.progress_start = 60;
  mc.progress_target = 120;
  mc.progress_step = 5;
  mc.progress_measures = 4;
  ASSERT_EQ(ns_metronome_configure(m, &mc), NS_OK);
  const std::vector<ns_metronome_follow_measure> plan = {{4.0, 4, 4, 0}, {4.0, 4, 4, 0}};
  ASSERT_EQ(ns_metronome_set_follow_plan(m, plan.data(), 2, -1, -1), NS_OK);
  ASSERT_EQ(ns_metronome_set_follow_start(m, 0), NS_OK);
  ASSERT_EQ(ns_practice_attach(s.practice, s.detector, m), NS_OK);
  ASSERT_EQ(ns_practice_start(s.practice), NS_OK);

  const double rate = 48000;
  const double count_in_ms = 4 * mpq;
  const auto audio = render(melody, mpq, count_in_ms, 900, rate);
  ASSERT_EQ(ns_metronome_start(m), NS_OK);
  // The musician starts with the first click actually produced: the worker
  // thread may start late on a loaded machine, and its clock is the authority.
  ns_metronome_state ms{};
  for (int k = 0; k < 5000 && ms.serial == 0; ++k) {
    ASSERT_EQ(ns_metronome_get_state(m, &ms), NS_OK);
    if (ms.serial == 0) std::this_thread::sleep_for(std::chrono::microseconds(500));
  }
  ASSERT_GT(ms.serial, 0u);
  const auto t0 = std::chrono::steady_clock::now();
  const int64_t t0_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(t0.time_since_epoch()).count();
  const size_t block = 480;
  double max_lag_q = 0, max_lead_q = 0, max_behind_ms = 0;
  for (size_t i = 0; i < audio.size(); i += block) {
    const size_t n = std::min(block, audio.size() - i);
    // A block is delivered once its last sample has been "captured".
    std::this_thread::sleep_until(t0 + std::chrono::microseconds(static_cast<int64_t>((i + n) * 1e6 / rate)));
    const int64_t ts = t0_ns + static_cast<int64_t>(static_cast<double>(i) * 1e9 / rate);
    ASSERT_EQ(ns_pitch_submit(s.detector, audio.data() + i, static_cast<int32_t>(n), ts), NS_OK) << lastError();
    {
      ns_metronome_state now_state{};
      ns_metronome_get_state(m, &now_state);
      const double t = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
      const double ideal = std::max(0.0, (t - count_in_ms) / mpq);
      if (now_state.running && t > count_in_ms && t < count_in_ms + 8 * mpq) {
        max_lag_q = std::max(max_lag_q, ideal - now_state.heard_quarters);
        max_lead_q = std::max(max_lead_q, now_state.heard_quarters - ideal);
      }
      const double behind = t - 1000.0 * static_cast<double>(i + n) / rate;
      max_behind_ms = std::max(max_behind_ms, behind);
    }
    if (i == block * 50) {
      ns_practice_state st = s.state();
      EXPECT_EQ(st.clock_state, 1) << "count-in";
    }
  }
  ASSERT_EQ(ns_pitch_finish(s.detector), NS_OK);
  ASSERT_EQ(ns_practice_stop(s.practice), NS_OK);
  ns_metronome_stop(m);

  const auto r = s.results();
  ASSERT_EQ(r.size(), 8u);
  int correct = 0, on_time = 0;
  for (const auto& x : r) {
    correct += x.pitch == kPitchCorrect;
    on_time += x.timing == kTimingOnTime;
    // Loose: the test thread and the metronome worker are scheduled by the OS
    // (exact timing is covered by the deterministic tests).
    EXPECT_LT(std::fabs(x.timing_error_ms), 120.0) << x.index;
    if (x.pitch != kPitchCorrect) {
      ADD_FAILURE() << "note " << x.index << " pitch " << x.pitch << " timing " << x.timing << " err "
                    << x.timing_error_ms << " det " << x.detected_midi << " id " << x.detected_id << " " << x.reason;
    }
  }
  EXPECT_EQ(correct, 8);
  EXPECT_GE(on_time, 6);
  if (correct != 8) {
    const auto st = s.state();
    ADD_FAILURE() << "notes " << st.notes << " frames " << st.frames << " ignored " << st.ignored_detections
                  << " clock " << st.clock_state << " q " << st.position_quarters << " now " << st.now_ms
                  << " extras " << st.extra_count << " | metronome lag " << max_lag_q << " q, lead " << max_lead_q
                  << " q; test thread behind " << max_behind_ms << " ms";
  }
  // The metronome can go away while the session still holds it.
  ns_metronome_destroy(m);
  EXPECT_EQ(ns_practice_update(s.practice), NS_ERR_STATE);  // stopped
  EXPECT_TRUE(s.state().attached);
}

// Step 24 bug fix: with a real metronome the evaluation follows the session
// clock. A microphone that delivers nothing must not freeze the cursor or
// the verdicts: the session advances, every note is reported (uncertain,
// "microphone signal lost": the audio, not the musician, is unknown).
TEST(PracticeCApi, LiveClockAdvancesWithoutAnyAudio) {
  const std::vector<int> melody = {67, 69, 71, 72, 74, 72, 71, 69};
  const int bpm = 240;
  const double mpq = 60000.0 / bpm;
  Session s;
  Score score(melody, mpq);
  ASSERT_EQ(ns_practice_set_score(s.practice, score.notes.data(), 8, score.measures.data(), 2), NS_OK);
  ns_metronome* m = ns_metronome_create();
  ns_metronome_config mc{};
  mc.bpm = bpm;
  mc.numerator = mc.denominator = 4;
  mc.visual_only = 1;
  mc.volume = mc.first_level = mc.beat_level = mc.sub_level = 1;
  mc.progress_start = 60;
  mc.progress_target = 120;
  mc.progress_step = 5;
  mc.progress_measures = 4;
  ASSERT_EQ(ns_metronome_configure(m, &mc), NS_OK);
  const std::vector<ns_metronome_follow_measure> plan = {{4.0, 4, 4, 0}, {4.0, 4, 4, 0}};
  ASSERT_EQ(ns_metronome_set_follow_plan(m, plan.data(), 2, -1, -1), NS_OK);
  ASSERT_EQ(ns_metronome_set_follow_start(m, 0), NS_OK);
  ASSERT_EQ(ns_practice_attach(s.practice, s.detector, m), NS_OK);
  ASSERT_EQ(ns_practice_start(s.practice), NS_OK);
  ASSERT_EQ(ns_metronome_start(m), NS_OK);
  // The app polls every 25 ms; no audio is ever submitted.
  int seen_max_index = -1;
  bool advanced_mid_way = false;
  const auto t0 = std::chrono::steady_clock::now();
  while (std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(static_cast<int>(8 * mpq + 1200))) {
    ASSERT_EQ(ns_practice_update(s.practice), NS_OK) << lastError();
    const auto st = s.state();
    seen_max_index = std::max(seen_max_index, st.current_index);
    if (st.current_index >= 4 && st.result_count > 0) advanced_mid_way = true;
    std::this_thread::sleep_for(std::chrono::milliseconds(25));
  }
  ASSERT_EQ(ns_practice_stop(s.practice), NS_OK);
  ns_metronome_stop(m);
  EXPECT_TRUE(advanced_mid_way) << "the evaluation advanced without audio";
  EXPECT_GE(seen_max_index, 7);
  const auto r = s.results();
  ASSERT_EQ(r.size(), 8u);
  for (const auto& x : r) {
    EXPECT_TRUE(x.final) << x.index;
    EXPECT_EQ(x.pitch, kPitchUncertain) << x.index << " " << x.reason;
    EXPECT_STREQ(x.reason, "microphone signal lost") << x.index;
  }
  const auto summary = takeString(ns_practice_summary_json(s.practice));
  EXPECT_NE(summary.find("\"uncertain\":8"), std::string::npos) << summary;
  ns_practice_detach(s.practice);
  ns_metronome_destroy(m);
}
