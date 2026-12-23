// Step 23: the pitch detection C ABI, used exactly like the Dart bindings
// (public header only). No microphone is needed: audio is submitted. The
// optional live test opens the microphone only with NAVASYNC_TEST_MICROPHONE=1.

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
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

struct Detector {
  ns_pitch_detector* h = ns_pitch_create();
  ~Detector() { ns_pitch_destroy(h); }
  std::vector<ns_pitch_frame> frames() {
    std::vector<ns_pitch_frame> out;
    ns_pitch_frame buf[256];
    for (;;) {
      const int n = ns_pitch_read_frames(h, buf, 256);
      if (n <= 0) break;
      out.insert(out.end(), buf, buf + n);
    }
    return out;
  }
  std::vector<ns_pitch_note_event> events() {
    std::vector<ns_pitch_note_event> out;
    ns_pitch_note_event buf[64];
    for (;;) {
      const int n = ns_pitch_read_events(h, buf, 64);
      if (n <= 0) break;
      out.insert(out.end(), buf, buf + n);
    }
    return out;
  }
  void submit(const std::vector<float>& s, size_t chunk = 480) {
    for (size_t i = 0; i < s.size(); i += chunk) {
      const auto n = static_cast<int32_t>(std::min(chunk, s.size() - i));
      ASSERT_EQ(ns_pitch_submit(h, s.data() + i, n, -1), NS_OK) << lastError();
    }
  }
};

}  // namespace

TEST(PitchCApi, AbiAndStructLayout) {
  EXPECT_EQ(ns_abi_version(), 15);  // 15: blank score creation, ns_session_pages (additive)
  // Mirrored by app/lib/src/pitch/native_pitch.dart (checked there too).
  EXPECT_EQ(sizeof(ns_pitch_config), 120u);
  EXPECT_EQ(sizeof(ns_pitch_frame), 128u);
  EXPECT_EQ(sizeof(ns_pitch_note_event), 104u);
  EXPECT_EQ(sizeof(ns_pitch_state), 152u);
}

TEST(PitchCApi, DefaultsAndValidation) {
  ns_pitch_config c;
  ns_pitch_default_config(&c);
  EXPECT_EQ(c.algorithm, NS_PITCH_YIN);
  EXPECT_EQ(c.sample_rate, 48000);
  EXPECT_DOUBLE_EQ(c.reference_a4, 440.0);
  Detector d;
  ASSERT_NE(d.h, nullptr);
  EXPECT_EQ(ns_pitch_configure(d.h, &c), NS_OK);
  ns_pitch_config bad = c;
  bad.algorithm = 9;
  EXPECT_EQ(ns_pitch_configure(d.h, &bad), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(lastError(), "unknown algorithm");
  bad = c;
  bad.window_size = 512;
  EXPECT_EQ(ns_pitch_configure(d.h, &bad), NS_ERR_INVALID_ARGUMENT);
  EXPECT_NE(lastError().find("too short"), std::string::npos);
  bad = c;
  bad.capture_block = 10;
  EXPECT_EQ(ns_pitch_configure(d.h, &bad), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(ns_pitch_configure(d.h, nullptr), NS_ERR_INVALID_ARGUMENT);
  // The previous configuration is kept after a rejection.
  ns_pitch_config now;
  ASSERT_EQ(ns_pitch_get_config(d.h, &now), NS_OK);
  EXPECT_EQ(std::memcmp(&now, &c, sizeof c), 0);
}

TEST(PitchCApi, InvalidHandlesAreRejected) {
  ns_pitch_frame f;
  ns_pitch_note_event e;
  ns_pitch_state st;
  float w[4];
  auto* fake = reinterpret_cast<ns_pitch_detector*>(static_cast<uintptr_t>(0x1234));
  for (ns_pitch_detector* h : {static_cast<ns_pitch_detector*>(nullptr), fake}) {
    EXPECT_EQ(ns_pitch_configure(h, nullptr), NS_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(ns_pitch_submit(h, w, 4, -1), NS_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(ns_pitch_read_frames(h, &f, 1), -1);
    EXPECT_EQ(ns_pitch_read_events(h, &e, 1), -1);
    EXPECT_EQ(ns_pitch_current_note(h, &e), -1);
    EXPECT_EQ(ns_pitch_read_waveform(h, w, 4), -1);
    EXPECT_EQ(ns_pitch_get_state(h, &st), NS_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(ns_pitch_start(h), NS_ERR_INVALID_ARGUMENT);
    EXPECT_EQ(ns_pitch_diagnostics_json(h), nullptr);
    ns_pitch_stop(h);
    ns_pitch_destroy(h);  // no-op
  }
  ns_pitch_detector* gone = ns_pitch_create();
  ns_pitch_destroy(gone);
  EXPECT_EQ(ns_pitch_get_state(gone, &st), NS_ERR_INVALID_ARGUMENT);
  ns_pitch_destroy(gone);  // second destroy is a no-op
  Detector d;
  EXPECT_EQ(ns_pitch_submit(d.h, nullptr, 10, -1), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(ns_pitch_submit(d.h, w, -1, -1), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(ns_pitch_submit(d.h, nullptr, 0, -1), NS_OK);  // empty buffer
  EXPECT_EQ(ns_pitch_read_frames(d.h, nullptr, 1), -1);
}

TEST(PitchCApi, DetectsSubmittedNotesWithBothAlgorithms) {
  for (int alg : {NS_PITCH_YIN, NS_PITCH_MPM}) {
    Detector d;
    ns_pitch_config c;
    ns_pitch_default_config(&c);
    c.algorithm = alg;
    ASSERT_EQ(ns_pitch_configure(d.h, &c), NS_OK);
    auto s = sa::silence(0.2, 48000);
    auto tone = sa::tone(440.0, 0.6, 48000, 0.5, sa::sawWeights(5));
    sa::fade(tone, 48000, 3);
    sa::append(s, tone);
    sa::append(s, sa::silence(0.3, 48000));
    d.submit(s);
    ASSERT_EQ(ns_pitch_finish(d.h), NS_OK);
    const auto frames = d.frames();
    ASSERT_GT(frames.size(), 80u);
    int stable = 0;
    for (const auto& f : frames) {
      EXPECT_EQ(f.algorithm, alg);
      if (f.status == NS_PITCH_STABLE) {
        ++stable;
        EXPECT_EQ(f.midi, 69);
        EXPECT_STREQ(f.note_name, "A4");
        EXPECT_EQ(f.octave, 4);
        EXPECT_NEAR(f.cents, 0.0, 2.0);
        EXPECT_NEAR(f.frequency_hz, 440.0, 1.0);
        EXPECT_GT(f.confidence, 0.9);
        EXPECT_EQ(f.voiced, 1);
      }
      if (f.status == NS_PITCH_SILENCE) {
        EXPECT_EQ(f.voiced, 0);
        EXPECT_EQ(f.midi, -1);
        EXPECT_STREQ(f.note_name, "");
      }
    }
    EXPECT_GT(stable, 40);
    const auto events = d.events();
    ASSERT_EQ(events.size(), 1u);
    EXPECT_STREQ(events[0].note_name, "A4");
    EXPECT_EQ(events[0].midi, 69);
    EXPECT_NEAR(events[0].onset_ms, 200.0, 30.0);
    EXPECT_NEAR(events[0].duration_ms, 600.0, 50.0);
    EXPECT_EQ(events[0].open, 0);
    ns_pitch_state st;
    ASSERT_EQ(ns_pitch_get_state(d.h, &st), NS_OK);
    EXPECT_EQ(st.listening, 0);
    EXPECT_EQ(st.capture_status, NS_CAPTURE_IDLE);
    EXPECT_EQ(st.frames, static_cast<int64_t>(frames.size()));
    EXPECT_EQ(st.note_events, 1);
    EXPECT_EQ(st.window_size, 2048);
    EXPECT_EQ(st.hop_size, 512);
    EXPECT_NEAR(st.elapsed_ms, 1100.0, 1.0);
    EXPECT_GT(st.cpu_load, 0.0);
  }
}

TEST(PitchCApi, CurrentNoteWaveformResetAndDiagnostics) {
  Detector d;
  d.submit(sa::sine(261.63, 0.5, 48000));
  ns_pitch_note_event e;
  ASSERT_EQ(ns_pitch_current_note(d.h, &e), 1);
  EXPECT_EQ(e.open, 1);
  EXPECT_STREQ(e.note_name, "C4");
  std::vector<float> wave(1024);
  ASSERT_EQ(ns_pitch_read_waveform(d.h, wave.data(), 1024), 1024);
  float peak = 0;
  for (float v : wave) peak = std::max(peak, std::fabs(v));
  EXPECT_NEAR(peak, 0.5f, 0.05f);
  char* json = ns_pitch_diagnostics_json(d.h);
  ASSERT_NE(json, nullptr);
  const std::string diag = json;
  ns_string_free(json);
  EXPECT_NE(diag.find("\"navasync.pitch_diagnostics/1\""), std::string::npos);
  EXPECT_NE(diag.find("\"algorithm\": \"yin\""), std::string::npos);
  ASSERT_EQ(ns_pitch_reset(d.h), NS_OK);
  EXPECT_EQ(ns_pitch_current_note(d.h, &e), 0);
  EXPECT_TRUE(d.frames().empty());
  ns_pitch_state st;
  ASSERT_EQ(ns_pitch_get_state(d.h, &st), NS_OK);
  EXPECT_EQ(st.frames, 0);
  EXPECT_EQ(st.elapsed_ms, 0.0);
}

TEST(PitchCApi, ResultQueuesAreBounded) {
  Detector d;
  // 60 s of audio, nobody polls: at most 4096 frames are kept.
  const auto tone = sa::sine(330.0, 1.0, 48000);
  for (int i = 0; i < 60; ++i) ASSERT_EQ(ns_pitch_submit(d.h, tone.data(), static_cast<int32_t>(tone.size()), -1), NS_OK);
  ns_pitch_state st;
  ASSERT_EQ(ns_pitch_get_state(d.h, &st), NS_OK);
  const auto frames = d.frames();
  EXPECT_EQ(frames.size(), 4096u);
  EXPECT_EQ(st.dropped_results + static_cast<int64_t>(frames.size()), st.frames);
  // The newest results are the ones kept.
  EXPECT_EQ(frames.back().index, st.frames - 1);
}

TEST(PitchCApi, ConcurrentPollingIsSafe) {
  Detector d;
  std::atomic<bool> done{false};
  std::atomic<int64_t> read{0};
  std::thread poller([&] {
    ns_pitch_frame buf[64];
    ns_pitch_note_event ev;
    ns_pitch_state st;
    std::vector<float> wave(512);
    int64_t last = -1;
    while (!done.load()) {
      const int n = ns_pitch_read_frames(d.h, buf, 64);
      ASSERT_GE(n, 0);
      for (int i = 0; i < n; ++i) {
        // In order with none lost (the queue never fills). A reconfiguration
        // starts a new session whose indices restart at 0.
        if (buf[i].index != 0) {
          EXPECT_EQ(buf[i].index, last + 1);
        }
        last = buf[i].index;
      }
      read += n;
      ASSERT_GE(ns_pitch_current_note(d.h, &ev), 0);
      ASSERT_EQ(ns_pitch_get_state(d.h, &st), NS_OK);
      ASSERT_EQ(ns_pitch_read_waveform(d.h, wave.data(), 512), 512);
      char* j = ns_pitch_diagnostics_json(d.h);
      ns_string_free(j);
    }
    read += std::max(0, ns_pitch_read_frames(d.h, buf, 64));
  });
  std::vector<float> s;
  for (int m : {60, 64, 67, 72, 67, 64, 60}) sa::append(s, sa::tone(sa::midiHz(m), 0.3, 48000, 0.4, sa::sawWeights(4)));
  for (int rep = 0; rep < 5; ++rep) {
    for (size_t i = 0; i < s.size(); i += 256) {
      ASSERT_EQ(ns_pitch_submit(d.h, s.data() + i, static_cast<int32_t>(std::min<size_t>(256, s.size() - i)), -1), NS_OK);
    }
    // Live reconfiguration from this thread while the other one polls.
    ns_pitch_config c;
    ns_pitch_default_config(&c);
    c.algorithm = rep % 2 ? NS_PITCH_YIN : NS_PITCH_MPM;
    ASSERT_EQ(ns_pitch_configure(d.h, &c), NS_OK);
  }
  // A reconfiguration clears the queues, so feed one more pass after the last
  // one and let the poller drain it before stopping.
  const int64_t before = read.load();
  for (size_t i = 0; i < s.size(); i += 256) {
    ASSERT_EQ(ns_pitch_submit(d.h, s.data() + i, static_cast<int32_t>(std::min<size_t>(256, s.size() - i)), -1), NS_OK);
  }
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  while (read.load() == before && std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  done = true;
  poller.join();
  EXPECT_GT(read.load(), before);
}

TEST(PitchCApi, CreateDestroyCycles) {
  for (int i = 0; i < 200; ++i) {
    ns_pitch_detector* h = ns_pitch_create();
    ASSERT_NE(h, nullptr);
    const auto s = sa::sine(440.0, 0.05, 48000);
    ASSERT_EQ(ns_pitch_submit(h, s.data(), static_cast<int32_t>(s.size()), -1), NS_OK);
    ns_pitch_stop(h);  // not listening: no-op
    ns_pitch_destroy(h);
  }
}

TEST(PitchCApi, CatalogueAndMusicalDescription) {
  char* algs = ns_pitch_algorithms_json();
  ASSERT_NE(algs, nullptr);
  const std::string a = algs;
  ns_string_free(algs);
  EXPECT_NE(a.find("\"key\":\"yin\""), std::string::npos);
  EXPECT_NE(a.find("\"key\":\"mpm\""), std::string::npos);
  char* devs = ns_pitch_input_devices_json();
  ASSERT_NE(devs, nullptr);
  const std::string dv = devs;
  ns_string_free(devs);
  EXPECT_EQ(dv.rfind("{\"backend\":", 0), 0u);
  EXPECT_NE(dv.find("\"devices\":["), std::string::npos);

  ns_pitch_frame f;
  ASSERT_EQ(ns_pitch_describe_frequency(466.16, 440.0, 1, &f), NS_OK);
  EXPECT_STREQ(f.note_name, "Bb4");
  EXPECT_EQ(f.midi, 70);
  ASSERT_EQ(ns_pitch_describe_frequency(466.16, 440.0, 0, &f), NS_OK);
  EXPECT_STREQ(f.note_name, "A#4");
  ASSERT_EQ(ns_pitch_describe_frequency(0.0, 440.0, 0, &f), NS_OK);
  EXPECT_EQ(f.voiced, 0);
  EXPECT_EQ(f.midi, -1);
  EXPECT_EQ(ns_pitch_describe_frequency(440.0, 10.0, 0, &f), NS_ERR_INVALID_ARGUMENT);
}

TEST(PitchCApi, StopWithoutStartAndRestartAfterFailure) {
  Detector d;
  ns_pitch_stop(d.h);
  ns_pitch_stop(d.h);
  // An unknown input device fails to open (where capture exists) and leaves
  // the handle usable; nothing is captured.
  if (ns_pitch_capture_supported()) {
    ASSERT_EQ(ns_pitch_set_input_device(d.h, "navasync-test-no-such-device"), NS_OK);
    const ns_status s = ns_pitch_start(d.h);
    if (s == NS_OK) {
      // Some servers fall back to the default source: release it at once.
      ns_pitch_stop(d.h);
    } else {
      EXPECT_EQ(s, NS_ERR_IO);
      ns_pitch_state st;
      ASSERT_EQ(ns_pitch_get_state(d.h, &st), NS_OK);
      EXPECT_EQ(st.listening, 0);
      EXPECT_EQ(st.capture_status, NS_CAPTURE_ERROR);
    }
  } else {
    EXPECT_EQ(ns_pitch_start(d.h), NS_ERR_UNSUPPORTED);
  }
  const auto s = sa::sine(440.0, 0.3, 48000);
  EXPECT_EQ(ns_pitch_submit(d.h, s.data(), static_cast<int32_t>(s.size()), -1), NS_OK);
}

TEST(PitchCApi, LiveMicrophoneOptIn) {
  const char* opt = std::getenv("NAVASYNC_TEST_MICROPHONE");
  if (!opt || std::string(opt) != "1") GTEST_SKIP() << "set NAVASYNC_TEST_MICROPHONE=1 to open the microphone";
  Detector d;
  for (int cycle = 0; cycle < 3; ++cycle) {
    ASSERT_EQ(ns_pitch_start(d.h), NS_OK) << lastError();
    EXPECT_EQ(ns_pitch_start(d.h), NS_ERR_STATE);
    float w[4] = {};
    EXPECT_EQ(ns_pitch_submit(d.h, w, 4, -1), NS_ERR_STATE);
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    ns_pitch_state st;
    ASSERT_EQ(ns_pitch_get_state(d.h, &st), NS_OK);
    EXPECT_EQ(st.listening, 1);
    EXPECT_GT(st.frames, 50);
    EXPECT_EQ(st.overruns, 0);
    ns_pitch_stop(d.h);
    ASSERT_EQ(ns_pitch_get_state(d.h, &st), NS_OK);
    EXPECT_EQ(st.listening, 0);
    EXPECT_EQ(st.capture_status, NS_CAPTURE_IDLE);
    const auto frames = d.frames();
    EXPECT_FALSE(frames.empty());
    for (const auto& f : frames) EXPECT_GE(f.latency_ms, 0.0);
  }
}
