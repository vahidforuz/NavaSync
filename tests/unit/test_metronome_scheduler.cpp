// Isolated native scheduler check. The implementation is included so this test
// can render PCM offline without a live audio device or the OMR dependencies.
#include "../../bindings/c_api/src/metronome.cpp"

#include <cassert>
#include <cstdio>
#include <cstdlib>

static void measure(int bpm, int seconds) {
  ns_metronome m;
  m.config.bpm = bpm;
  m.config.numerator = 4;
  m.config.denominator = 4;
  m.config.subdivision = 0;
  m.config.mute = 1;
  m.config.visual_only = 1;
  m.next_frame = 0;
  int16_t pcm[256];
  const uint64_t total_frames = static_cast<uint64_t>(seconds) * sample_rate;
  const double interval = sample_rate * 60.0 / bpm;
  uint64_t count = 0, previous = 0;
  double max_interval_error = 0, max_drift = 0;
  while (m.written < total_frames) {
    const int frames = static_cast<int>(std::min<uint64_t>(256, total_frames - m.written));
    render(m, pcm, frames);
    for (const auto& event : m.events) {
      const double ideal = count * interval;
      max_drift = std::max(max_drift, std::abs(static_cast<double>(event.frame) - ideal));
      if (count) max_interval_error = std::max(max_interval_error,
          std::abs(static_cast<double>(event.frame - previous) - interval));
      previous = event.frame;
      ++count;
    }
    m.events.clear();
  }
  assert(count > 0 && max_drift <= 1.01 && max_interval_error <= 1.01);
  std::printf("%3d BPM, %d s: %llu beats; max interval error %.3f frames (%.4f ms); max drift %.3f frames (%.4f ms)\n",
      bpm, seconds, static_cast<unsigned long long>(count), max_interval_error,
      max_interval_error * 1000 / sample_rate, max_drift, max_drift * 1000 / sample_rate);
}

int main() {
  for (int bpm : {40, 60, 120, 180, 240, 137}) measure(bpm, 600);
  ns_metronome m;
  m.config.bpm = 100;
  m.config.numerator = 6;
  m.config.denominator = 8;
  m.config.compound_pulse = 1;
  m.config.subdivision = 2; // triplets of dotted-quarter beats
  m.config.mute = m.config.visual_only = 1;
  int16_t pcm[256];
  for (int i = 0; i < 400; ++i) render(m, pcm, 256);
  assert(m.events.size() >= 7);
  assert(m.events[0].beat == 0 && m.events[3].beat == 1 && m.events[6].beat == 0);
  const auto first = m.events[0].frame;
  const auto next = m.events[3].frame;
  assert(next - first == 28800); // dotted-quarter pulse at 100 BPM
  m.config.bpm = 150;
  const auto old_serial = m.serial;
  for (int i = 0; i < 400; ++i) render(m, pcm, 256);
  assert(m.serial > old_serial);
  for (size_t i = 1; i < m.events.size(); ++i) assert(m.events[i].frame > m.events[i - 1].frame);
  m.config.numerator = 7;
  m.config.denominator = 8;
  m.config.compound_pulse = 0;
  m.config.subdivision = 0;
  m.config.group_count = 3;
  m.config.groups[0] = 2; m.config.groups[1] = 2; m.config.groups[2] = 3;
  m.config.progress_start = 60;
  m.config.progress_target = 120;
  m.config.progress_step = 5;
  m.config.progress_measures = 4;
  assert(valid(m.config));
  ns_metronome grouped;
  grouped.config = m.config;
  grouped.config.mute = 0;
  grouped.config.visual_only = 0;
  grouped.config.volume = grouped.config.first_level = grouped.config.beat_level = grouped.config.sub_level = 1;
  for (int i = 0; i < 7; ++i) {
    tick(grouped, grouped.config, static_cast<uint64_t>(i) * 24000);
    assert(grouped.voices.back().kind == (i == 0 ? 0 : (i == 2 || i == 4) ? 3 : 1));
  }
  ns_metronome count_in;
  count_in.config = m.config;
  count_in.config.numerator = count_in.config.denominator = 4;
  count_in.config.group_count = 0;
  count_in.config.bpm = 120;
  count_in.config.count_in = 1;
  count_in.count_remaining = 1;
  for (int i = 0; i < 563; ++i) render(count_in, pcm, 256);
  assert(count_in.events.size() >= 6);
  for (int i = 0; i < 4; ++i) assert(count_in.events[i].counting == 1);
  assert(count_in.events[4].counting == 0);
  assert(count_in.practice_seconds > 0.9 && count_in.practice_seconds < 1.1);
  ns_metronome progressive;
  progressive.config = count_in.config;
  progressive.config.count_in = 0;
  progressive.config.bpm = 60;
  progressive.config.progress_enabled = 1;
  progressive.config.progress_target = 70;
  progressive.config.progress_measures = 1;
  for (int i = 0; i < 1688; ++i) render(progressive, pcm, 256);
  assert(progressive.config.bpm == 70);
  for (int sound = 0; sound < 4; ++sound) {
    ns_metronome mix;
    mix.config = count_in.config;
    mix.config.bpm = 300;
    mix.config.subdivision = 3;
    mix.config.sound = sound;
    mix.config.mute = mix.config.visual_only = 0;
    mix.config.volume = mix.config.first_level = mix.config.beat_level = mix.config.sub_level = 1;
    int peak = 0;
    for (int block = 0; block < 188; ++block) {
      render(mix, pcm, 256);
      for (int16_t v : pcm) peak = std::max(peak, std::abs(static_cast<int>(v)));
    }
    assert(peak < 30000);
  }
  ns_metronome follow;
  follow.config = count_in.config;
  follow.config.count_in = 0;
  follow.config.bpm = 60;
  follow.config.subdivision = 0;
  follow.config.mute = follow.config.visual_only = 1;
  const ns_metronome_follow_measure plan[] = {{4, 4, 4, 0}, {3, 6, 8, 1}};
  assert(ns_metronome_set_follow_plan(&follow, plan, 2, -1, -1) == NS_OK);
  for (int i = 0; i < 751; ++i) render(follow, pcm, 256);
  assert(follow.events.size() >= 5);
  assert(follow.events[0].frame == 0);
  assert(follow.events[1].frame == 48000);
  assert(follow.events[4].frame == 192000);
  assert(follow.events[4].beat == 0);
  const auto prior = follow.quarters;
  follow.paused = true;
  for (int i = 0; i < 188; ++i) render(follow, pcm, 256);
  assert(follow.quarters == prior);
  follow.paused = false;
  for (int i = 0; i < 300; ++i) render(follow, pcm, 256);
  assert(follow.quarters > prior && follow.quarters < 7);
  assert(follow.events[5].frame - follow.events[4].frame == 72000 + 188 * 256);
  ns_metronome repeating;
  repeating.config = follow.config;
  assert(ns_metronome_set_follow_plan(&repeating, plan, 2, 0, 2) == NS_OK);
  for (int i = 0; i < 1600; ++i) render(repeating, pcm, 256);
  assert(!repeating.follow_done && repeating.quarters < 7);
  assert(repeating.events.size() >= 9);
  std::puts("Score follow: meter change, pause/resume, and measure repeat passed");
  ns_metronome repeat_count;
  repeat_count.config = count_in.config;
  repeat_count.config.count_in = 1;
  repeat_count.config.bpm = 120;
  repeat_count.config.mute = repeat_count.config.visual_only = 1;
  repeat_count.count_remaining = 1;
  assert(ns_metronome_set_follow_plan(&repeat_count, plan, 1, 0, 1) == NS_OK);
  for (int i = 0; i < 1219; ++i) render(repeat_count, pcm, 256);
  assert(repeat_count.events.size() >= 13);
  for (int i = 0; i < 4; ++i) {
    assert(repeat_count.events[i].counting == 1);
    assert(repeat_count.events[i + 8].counting == 1);
  }
  assert(repeat_count.events[12].counting == 0);
  assert(repeat_count.practice_seconds > 2.4 && repeat_count.practice_seconds < 2.6);
  ns_metronome follow_progress;
  follow_progress.config = follow.config;
  follow_progress.config.bpm = 60;
  follow_progress.config.progress_enabled = 1;
  follow_progress.config.progress_start = 60;
  follow_progress.config.progress_target = 70;
  follow_progress.config.progress_step = 5;
  follow_progress.config.progress_measures = 1;
  std::vector<ns_metronome_follow_measure> progress_plan(3, {4, 4, 4, 0});
  assert(ns_metronome_set_follow_plan(&follow_progress, progress_plan.data(), 3, -1, -1) == NS_OK);
  for (int i = 0; i < 1900; ++i) render(follow_progress, pcm, 256);
  assert(follow_progress.practice_measures == 2 && follow_progress.config.bpm == 70);
  ns_metronome live_sub;
  live_sub.config = follow.config;
  live_sub.config.bpm = 120;
  assert(ns_metronome_set_follow_plan(&live_sub, plan, 1, -1, -1) == NS_OK);
  for (int i = 0; i < 50; ++i) render(live_sub, pcm, 256);
  live_sub.config.subdivision = 3;
  for (int i = 0; i < 200; ++i) render(live_sub, pcm, 256);
  live_sub.config.subdivision = 0;
  for (int i = 0; i < 150; ++i) render(live_sub, pcm, 256);
  for (size_t i = 1; i < live_sub.events.size(); ++i)
    assert(live_sub.events[i].frame > live_sub.events[i - 1].frame);
  assert(live_sub.events.back().beat >= 1);
  ns_metronome long_follow;
  long_follow.config = follow.config;
  long_follow.config.bpm = 137;
  std::vector<ns_metronome_follow_measure> long_plan(400, {4, 4, 4, 0});
  assert(ns_metronome_set_follow_plan(&long_follow, long_plan.data(),
      static_cast<int32_t>(long_plan.size()), -1, -1) == NS_OK);
  const uint64_t long_frames = static_cast<uint64_t>(600) * sample_rate;
  while (long_follow.written < long_frames) {
    const int block = static_cast<int>(std::min<uint64_t>(256, long_frames - long_follow.written));
    render(long_follow, pcm, block);
  }
  double follow_drift = 0;
  const double ideal_interval = sample_rate * 60.0 / 137;
  for (size_t i = 0; i < long_follow.events.size(); ++i) {
    follow_drift = std::max(follow_drift,
        std::abs(static_cast<double>(long_follow.events[i].frame) - i * ideal_interval));
  }
  assert(long_follow.events.size() == 1370 && follow_drift <= 1.01);
  std::printf("Score follow 137 BPM, 600 s: %zu beats; max software clock drift %.3f frames (%.4f ms)\n",
      long_follow.events.size(), follow_drift, follow_drift * 1000 / sample_rate);
  std::puts("Compound meter, triplets, live tempo change, and 2+2+3 grouping: passed");
}
