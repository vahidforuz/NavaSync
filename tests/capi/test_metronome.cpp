#include "navasync/navasync_c.h"
#include <gtest/gtest.h>
#include <chrono>
#include <thread>
#include <utility>
#include <vector>

TEST(MetronomeApi, VisualOnlyStartStopAndLiveConfiguration) {
  ns_metronome* m = ns_metronome_create();
  ASSERT_NE(m, nullptr);
  ns_metronome_config c{};
  c.bpm = 120;
  c.numerator = c.denominator = 4;
  c.visual_only = 1;
  c.volume = c.first_level = c.beat_level = c.sub_level = 1;
  c.progress_start = 60;
  c.progress_target = 120;
  c.progress_step = 5;
  c.progress_measures = 4;
  ASSERT_EQ(ns_metronome_configure(m, &c), NS_OK);
  for (int i = 0; i < 3; ++i) {
    ASSERT_EQ(ns_metronome_start(m), NS_OK);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    ns_metronome_state state{};
    ASSERT_EQ(ns_metronome_get_state(m, &state), NS_OK);
    EXPECT_EQ(state.running, 1);
    EXPECT_EQ(state.audio_error, 0);
    EXPECT_GT(state.serial, 0);
    c.bpm = 120 + i * 10;
    EXPECT_EQ(ns_metronome_configure(m, &c), NS_OK);
    ns_metronome_stop(m);
    EXPECT_EQ(ns_metronome_get_state(m, &state), NS_OK);
    EXPECT_EQ(state.running, 0);
  }
  c.bpm = 301;
  EXPECT_EQ(ns_metronome_configure(m, &c), NS_ERR_INVALID_ARGUMENT);
  ns_metronome_destroy(m);
}

// Score follow-along: the native clock is the authority for the cursor. In
// visual-only mode it runs from the steady clock; the musical position must
// advance at bpm x pulse quarter notes per minute per measure, keep its
// position across tempo changes and pauses, and stop at the end of the plan.
namespace {

struct FollowClock {
  ns_metronome* m = ns_metronome_create();
  ns_metronome_config c{};
  std::chrono::steady_clock::time_point t0;
  FollowClock(int bpm, const std::vector<ns_metronome_follow_measure>& plan, double start = 0) {
    c.bpm = bpm;
    c.numerator = c.denominator = 4;
    c.visual_only = 1;
    c.volume = c.first_level = c.beat_level = c.sub_level = 1;
    c.progress_start = 60;
    c.progress_target = 120;
    c.progress_step = 5;
    c.progress_measures = 4;
    EXPECT_EQ(ns_metronome_configure(m, &c), NS_OK);
    EXPECT_EQ(ns_metronome_set_follow_plan(m, plan.data(), static_cast<int32_t>(plan.size()), -1, -1), NS_OK);
    EXPECT_EQ(ns_metronome_set_follow_start(m, start), NS_OK);
    EXPECT_EQ(ns_metronome_start(m), NS_OK);
    t0 = std::chrono::steady_clock::now();
  }
  ~FollowClock() {
    ns_metronome_stop(m);
    ns_metronome_destroy(m);
  }
  ns_metronome_state state() {
    ns_metronome_state s{};
    EXPECT_EQ(ns_metronome_get_state(m, &s), NS_OK);
    return s;
  }
  double seconds() const {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  }
  /// Waits, then returns (elapsed seconds, musical position).
  std::pair<double, double> after(int ms) {
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    const double q = state().heard_quarters;
    return {seconds(), q};
  }
};

ns_metronome_follow_measure bar(double length, int numerator, int denominator, int compound = 0) {
  return {length, numerator, denominator, compound};
}

}  // namespace

TEST(MetronomeFollow, QuarterPulseRatesOfExamplesAAndC) {
  // Example A: 60 quarter-note BPM -> one quarter note per second.
  {
    FollowClock f(60, {bar(4, 4, 4), bar(4, 4, 4)});
    const auto [t, q] = f.after(600);
    EXPECT_NEAR(q, t * 1.0, 0.15);
  }
  // Example C: 120 quarter-note BPM -> two quarter notes per second.
  {
    FollowClock f(120, {bar(4, 4, 4), bar(4, 4, 4)});
    const auto [t, q] = f.after(600);
    EXPECT_NEAR(q, t * 2.0, 0.2);
  }
}

TEST(MetronomeFollow, CompoundPulseAndMeterChange) {
  // 6/8 with a dotted-quarter pulse at 60: 1.5 quarter notes per second.
  FollowClock f(60, {bar(3, 6, 8, 1), bar(3, 6, 8, 1)});
  const auto [t, q] = f.after(600);
  EXPECT_NEAR(q, t * 1.5, 0.2);
  // 2/4 then 6/8 in eighths at 240: the eighth pulse is half a quarter, so
  // after the 2/4 bar (2 quarters at 4/s = 0.5 s) it runs at 2 quarters/s.
  FollowClock g(240, {bar(2, 2, 4), bar(3, 6, 8, 0), bar(3, 6, 8, 0)});
  const auto [t2, q2] = g.after(900);
  EXPECT_NEAR(q2, 2.0 + (t2 - 0.5) * 2.0, 0.25);
}

TEST(MetronomeFollow, StartOffsetTempoChangePauseResumeAndEnd) {
  FollowClock f(120, {bar(4, 4, 4), bar(4, 4, 4), bar(4, 4, 4)}, 2.0);  // from beat 3
  auto [t, q] = f.after(400);
  EXPECT_NEAR(q, 2.0 + t * 2.0, 0.2);
  // Tempo change: the position does not jump, later time runs at the new rate.
  const double before = f.state().heard_quarters;
  f.c.bpm = 240;
  ASSERT_EQ(ns_metronome_configure(f.m, &f.c), NS_OK);
  const double changed = f.state().heard_quarters;
  EXPECT_NEAR(changed, before, 0.1);
  std::this_thread::sleep_for(std::chrono::milliseconds(500));
  const double later = f.state().heard_quarters;
  EXPECT_NEAR(later - changed, 2.0, 0.3);  // 4 quarters/s for 0.5 s
  // Pause holds the position; resume continues from it.
  ns_metronome_pause(f.m);
  std::this_thread::sleep_for(std::chrono::milliseconds(150));
  const double held = f.state().heard_quarters;
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  EXPECT_NEAR(f.state().heard_quarters, held, 0.05);
  EXPECT_EQ(f.state().paused, 1);
  ns_metronome_resume(f.m);
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  EXPECT_GT(f.state().heard_quarters, held + 0.6);
  // The plan ends at 12 quarter notes: the clock stops by itself there.
  for (int i = 0; i < 100 && f.state().running; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
  const auto end = f.state();
  EXPECT_EQ(end.running, 0);
  EXPECT_NEAR(end.heard_quarters, 12.0, 0.05);
}

// Step 24 bug fix: a muted metronome needs no audio device and keeps exact
// time (paced by the steady clock). Paced by a device playing silence, its
// clock ran up to 20 % slow at the start (WSLg) and Follow Score and the
// performance evaluation followed that. Never opens a device here.
TEST(MetronomeApi, MutedKeepsExactTimeWithoutADevice) {
  ns_metronome* m = ns_metronome_create();
  ASSERT_NE(m, nullptr);
  ns_metronome_config c{};
  c.bpm = 240;
  c.numerator = 4;
  c.denominator = 4;
  c.mute = 1;
  c.visual_only = 0;
  c.volume = c.first_level = c.beat_level = c.sub_level = 1.0;
  c.progress_start = 60;
  c.progress_target = 120;
  c.progress_step = 5;
  c.progress_measures = 4;
  ASSERT_EQ(ns_metronome_configure(m, &c), NS_OK);
  ASSERT_EQ(ns_metronome_start(m), NS_OK);
  const auto t0 = std::chrono::steady_clock::now();
  std::this_thread::sleep_for(std::chrono::milliseconds(1500));
  ns_metronome_state s{};
  ASSERT_EQ(ns_metronome_get_state(m, &s), NS_OK);
  const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  EXPECT_EQ(s.running, 1);
  EXPECT_EQ(s.audio_error, 0);
  EXPECT_NEAR(s.heard_quarters, elapsed * 4.0, 0.25) << "4 quarters per second at 240 BPM";
  // Unmuting/muting never moves the clock backwards.
  c.visual_only = 1;
  ASSERT_EQ(ns_metronome_configure(m, &c), NS_OK);
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  ns_metronome_state s2{};
  ASSERT_EQ(ns_metronome_get_state(m, &s2), NS_OK);
  EXPECT_GE(s2.heard_quarters, s.heard_quarters);
  ns_metronome_stop(m);
  ns_metronome_destroy(m);
}
