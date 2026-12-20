// Step 23: musical conversions, pitch algorithms, streaming detector and
// note events on synthetic audio (no microphone needed).

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <tuple>

#include "navasync/audio/music_math.hpp"
#include "navasync/audio/pitch_algorithm.hpp"
#include "navasync/audio/pitch_detector.hpp"
#include "navasync/recognition/pitch/pitch.hpp"
#include "synthetic_audio.hpp"

namespace na = navasync::audio;
namespace sa = navasync::test::audio;

namespace {

struct DetectionRun {
  std::vector<na::PitchFrame> frames;
  std::vector<na::NoteEvent> events;
};

DetectionRun detect(const std::vector<float>& audio, na::PitchConfig cfg, size_t chunk = 512, bool flush = true) {
  na::PitchDetector d(cfg);
  DetectionRun r;
  for (size_t i = 0; i < audio.size(); i += chunk) {
    const size_t n = std::min(chunk, audio.size() - i);
    d.process(std::span<const float>(audio.data() + i, n), -1, r.frames, r.events);
  }
  if (flush) d.flush(r.events);
  return r;
}

na::PitchConfig config(double rate, na::AlgorithmId alg = na::AlgorithmId::kYin) {
  na::PitchConfig c;
  c.sample_rate = rate;
  c.algorithm = alg;
  return c;
}

/// Frames whose window lies entirely inside [from_ms, to_ms] of the audio.
std::vector<na::PitchFrame> inside(const DetectionRun& r, const na::PitchDetector& d, double from_ms, double to_ms) {
  const double half = 1000.0 * d.window() / 2.0 / d.config().sample_rate;
  std::vector<na::PitchFrame> out;
  for (const auto& f : r.frames) {
    if (f.timestamp_ms - half >= from_ms && f.timestamp_ms + half <= to_ms) out.push_back(f);
  }
  return out;
}

struct Accuracy {
  int frames = 0, correct = 0, octave_errors = 0;
  std::vector<double> abs_cents;
  double rate() const { return frames ? double(correct) / frames : 0.0; }
  double medianCents() const {
    if (abs_cents.empty()) return 1e9;
    auto v = abs_cents;
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
  }
  double maxCents() const { return abs_cents.empty() ? 1e9 : *std::max_element(abs_cents.begin(), abs_cents.end()); }
};

/// Steady-state accuracy of a constant tone (frames fully inside the tone,
/// after `settle_ms`).
Accuracy steady(const std::vector<float>& audio, const na::PitchConfig& cfg, double hz, double settle_ms = 0) {
  DetectionRun r = detect(audio, cfg);
  na::PitchDetector probe(cfg);
  const double total = 1000.0 * audio.size() / cfg.sample_rate;
  Accuracy a;
  const int expected = static_cast<int>(std::lround(na::frequencyToMidi(hz, cfg.reference_a4)));
  for (const auto& f : inside(r, probe, settle_ms, total)) {
    ++a.frames;
    if (f.voiced && f.midi == expected) {
      ++a.correct;
      a.abs_cents.push_back(std::fabs(na::centsFrom(f.frequency_hz, expected, cfg.reference_a4) -
                                      na::centsFrom(hz, expected, cfg.reference_a4)));
    }
    if (f.voiced && std::abs(f.midi - expected) % 12 == 0 && f.midi != expected) ++a.octave_errors;
  }
  return a;
}

}  // namespace

// --- musical calculations --------------------------------------------------------

TEST(AudioMusicMath, ReferenceNotes) {
  EXPECT_DOUBLE_EQ(na::frequencyToMidi(440.0), 69.0);
  EXPECT_NEAR(na::frequencyToMidi(261.6256), 60.0, 1e-4);
  EXPECT_NEAR(na::midiToFrequency(60), 261.6256, 1e-3);
  EXPECT_NEAR(na::midiToFrequency(36), 65.4064, 1e-3);
  EXPECT_NEAR(na::midiToFrequency(84), 1046.502, 1e-3);
  EXPECT_TRUE(std::isnan(na::frequencyToMidi(0.0)));
  EXPECT_TRUE(std::isnan(na::frequencyToMidi(-5.0)));
  EXPECT_TRUE(std::isnan(na::frequencyToMidi(440.0, 0.0)));
}

TEST(AudioMusicMath, TableOfStep23) {
  const std::vector<std::tuple<const char*, double, int>> table{
      {"C2", 65.41, 36},  {"C3", 130.81, 48}, {"C4", 261.63, 60}, {"D4", 293.66, 62},
      {"E4", 329.63, 64}, {"F4", 349.23, 65}, {"G4", 392.00, 67}, {"A4", 440.00, 69},
      {"B4", 493.88, 71}, {"C5", 523.25, 72}, {"C6", 1046.50, 84}};
  for (const auto& [name, hz, midi] : table) {
    const auto n = na::nearestNote(hz);
    ASSERT_TRUE(n.valid);
    EXPECT_EQ(n.midi, midi) << name;
    EXPECT_EQ(n.name, name);
    EXPECT_LT(std::fabs(n.cents), 1.0) << name;  // table values are rounded to 0.01 Hz
  }
}

TEST(AudioMusicMath, NamesOctavesAndSpelling) {
  EXPECT_EQ(na::midiNoteName(61), "C#4");
  EXPECT_EQ(na::midiNoteName(61, true), "Db4");
  EXPECT_EQ(na::midiNoteName(70, true), "Bb4");
  EXPECT_EQ(na::midiNoteName(59), "B3");  // octave changes at C, not A
  EXPECT_EQ(na::midiNoteName(0), "C-1");
  EXPECT_EQ(na::midiNoteName(127), "G9");
  EXPECT_EQ(na::midiOctave(-1), -2);
  EXPECT_EQ(na::midiPitchClass(-1), 11);
  for (int m = 0; m < 128; ++m) {
    EXPECT_NEAR(na::frequencyToMidi(na::midiToFrequency(m)), m, 1e-9);
    // Consistent with the OMR pitch model (C4 = 60).
    const int pc = na::midiPitchClass(m);
    const int steps[12] = {0, 0, 1, 1, 2, 3, 3, 4, 4, 5, 5, 6};
    const int alters[12] = {0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0};
    EXPECT_EQ(navasync::midiValue(steps[pc], na::midiOctave(m), alters[pc]), m);
  }
}

TEST(AudioMusicMath, CentsAndReference) {
  EXPECT_NEAR(na::centsFrom(440.0 * std::exp2(20.0 / 1200.0), 69), 20.0, 1e-9);
  EXPECT_NEAR(na::centsFrom(440.0 * std::exp2(-35.0 / 1200.0), 69), -35.0, 1e-9);
  // 442 Hz reference: 442 Hz is A4 exactly; 440 Hz is ~7.85 cents flat.
  EXPECT_NEAR(na::nearestNote(442.0, 442.0).cents, 0.0, 1e-9);
  EXPECT_NEAR(na::nearestNote(440.0, 442.0).cents, -7.85, 0.01);
  // Halfway between two notes rounds up (away from zero).
  const auto n = na::nearestNote(440.0 * std::exp2(50.0 / 1200.0));
  EXPECT_EQ(n.midi, 70);
  EXPECT_NEAR(n.cents, -50.0, 1e-6);
}

// --- configuration ---------------------------------------------------------------

TEST(AudioPitchConfig, DefaultsAndValidation) {
  na::PitchConfig c;
  EXPECT_EQ(c.validate(), "");
  EXPECT_EQ(c.effectiveWindow(), 2048);  // 2 × (48000 / 50 + 3) = 1926 → 2048
  EXPECT_EQ(c.effectiveHop(), 512);
  c.sample_rate = 44100;
  EXPECT_EQ(c.effectiveWindow(), 2048);
  c.min_frequency_hz = 35;  // low E1 needs a longer window
  EXPECT_EQ(c.effectiveWindow(), 4096);

  na::PitchConfig bad;
  bad.window_size = 1024;  // too short for 50 Hz at 48 kHz
  EXPECT_NE(bad.validate().find("too short"), std::string::npos);
  EXPECT_THROW(na::PitchDetector{bad}, std::invalid_argument);
  bad = {};
  bad.sample_rate = 1000;
  EXPECT_FALSE(bad.validate().empty());
  bad = {};
  bad.max_frequency_hz = 30000;
  EXPECT_FALSE(bad.validate().empty());
  bad = {};
  bad.confidence_threshold = 1.5;
  EXPECT_FALSE(bad.validate().empty());
  bad = {};
  bad.algorithm = static_cast<na::AlgorithmId>(7);
  EXPECT_FALSE(bad.validate().empty());
  EXPECT_THROW(na::makePitchAlgorithm(static_cast<na::AlgorithmId>(7), 2048, 48000, 50, 2000),
               std::invalid_argument);
}

TEST(AudioPitchConfig, AlgorithmsAreListed) {
  const auto algs = na::availableAlgorithms();
  ASSERT_EQ(algs.size(), 2u);
  EXPECT_EQ(algs[0].key, "yin");
  EXPECT_EQ(algs[1].key, "mpm");
  for (const auto& a : algs) EXPECT_EQ(a.key, na::algorithmKey(a.id));
}

// --- single-frame algorithm accuracy ------------------------------------------------

class AlgorithmFrames : public ::testing::TestWithParam<std::tuple<na::AlgorithmId, double>> {};

TEST_P(AlgorithmFrames, ChromaticSinesWithinFiveCents) {
  const auto [alg, rate] = GetParam();
  na::PitchConfig c = config(rate, alg);
  const int window = c.effectiveWindow();
  auto a = na::makePitchAlgorithm(alg, window, rate, c.min_frequency_hz, c.max_frequency_hz);
  for (int midi = 36; midi <= 96; ++midi) {  // C2 .. C7
    const double hz = sa::midiHz(midi);
    auto s = sa::sine(hz, 1.0, rate, 0.5);
    std::vector<float> frame(s.begin() + 1000, s.begin() + 1000 + window);
    const auto r = a->analyze(frame);
    ASSERT_GT(r.frequency_hz, 0) << midi;
    EXPECT_NEAR(1200.0 * std::log2(r.frequency_hz / hz), 0.0, 5.0) << "midi " << midi;
    EXPECT_GT(r.confidence, 0.9) << midi;
  }
}

INSTANTIATE_TEST_SUITE_P(Rates, AlgorithmFrames,
                         ::testing::Combine(::testing::Values(na::AlgorithmId::kYin, na::AlgorithmId::kMpm),
                                            ::testing::Values(44100.0, 48000.0)));

// --- streaming detector: clean, harmonic, weak fundamental ----------------------------

class DetectorSignals : public ::testing::TestWithParam<na::AlgorithmId> {};

TEST_P(DetectorSignals, Step23TableOfNotes) {
  for (double rate : {44100.0, 48000.0}) {
    for (double hz : {65.41, 130.81, 261.63, 293.66, 329.63, 349.23, 392.00, 440.00, 493.88, 523.25, 1046.50}) {
      const auto a = steady(sa::sine(hz, 1.0, rate), config(rate, GetParam()), hz);
      ASSERT_GT(a.frames, 50);
      EXPECT_GE(a.rate(), 0.99) << hz << " Hz @ " << rate;
      EXPECT_LT(a.maxCents(), 5.0) << hz << " Hz @ " << rate;
    }
  }
}

TEST_P(DetectorSignals, ChromaticHarmonicTones) {
  for (int midi = 36; midi <= 96; ++midi) {
    const double hz = sa::midiHz(midi);
    const auto a = steady(sa::tone(hz, 0.6, 48000, 0.5, sa::sawWeights(8)), config(48000, GetParam()), hz);
    EXPECT_GE(a.rate(), 0.99) << midi;
    EXPECT_EQ(a.octave_errors, 0) << midi;
    EXPECT_LT(a.medianCents(), 5.0) << midi;
  }
}

TEST_P(DetectorSignals, WeakFundamental) {
  // Fundamental at 10 % of the other partials: the period is unchanged, so
  // the note must not jump an octave up.
  for (int midi = 40; midi <= 84; midi += 4) {
    const double hz = sa::midiHz(midi);
    const auto a =
        steady(sa::tone(hz, 0.6, 48000, 0.5, sa::weakFundamentalWeights(0.1, 6)), config(48000, GetParam()), hz);
    EXPECT_GE(a.rate(), 0.95) << midi;
    EXPECT_EQ(a.octave_errors, 0) << midi;
  }
}

TEST_P(DetectorSignals, AmplitudesAndSilenceThreshold) {
  for (double db : {-50.0, -30.0, -12.0, -3.0}) {
    // RMS of a sine is peak / √2: peak = rms·√2.
    const auto a = steady(sa::sine(440, 0.8, 48000, sa::dbToAmp(db) * std::sqrt(2.0)), config(48000, GetParam()), 440);
    EXPECT_GE(a.rate(), 0.99) << db << " dBFS";
  }
  DetectionRun quiet = detect(sa::sine(440, 0.8, 48000, sa::dbToAmp(-70) * std::sqrt(2.0)), config(48000, GetParam()));
  for (const auto& f : quiet.frames) {
    EXPECT_FALSE(f.voiced);
    EXPECT_EQ(f.status, na::FrameStatus::kSilence);
  }
}

TEST_P(DetectorSignals, SharpAndFlat) {
  for (double cents : {-40.0, -20.0, -5.0, 5.0, 20.0, 40.0}) {
    const double hz = 440.0 * std::exp2(cents / 1200.0);
    DetectionRun r = detect(sa::sine(hz, 0.8, 48000), config(48000, GetParam()));
    int n = 0;
    for (const auto& f : r.frames) {
      if (f.status != na::FrameStatus::kStable) continue;
      ++n;
      EXPECT_EQ(f.midi, 69);
      EXPECT_NEAR(f.cents, cents, 2.0);
    }
    EXPECT_GT(n, 50) << cents;
  }
}

TEST_P(DetectorSignals, SilenceIsNeverVoiced) {
  DetectionRun r = detect(sa::silence(2.0, 48000), config(48000, GetParam()));
  ASSERT_FALSE(r.frames.empty());
  for (const auto& f : r.frames) {
    EXPECT_EQ(f.status, na::FrameStatus::kSilence);
    EXPECT_FALSE(f.voiced);
    EXPECT_EQ(f.midi, -1);
    EXPECT_TRUE(f.note_name.empty());
  }
  EXPECT_TRUE(r.events.empty());
}

TEST_P(DetectorSignals, WhiteNoiseIsNotANote) {
  for (double db : {-40.0, -20.0, -6.0}) {
    DetectionRun r = detect(sa::whiteNoise(3.0, 48000, sa::dbToAmp(db)), config(48000, GetParam()));
    const auto voiced = std::count_if(r.frames.begin(), r.frames.end(), [](auto& f) { return f.voiced; });
    EXPECT_LE(voiced, static_cast<long>(r.frames.size() / 100)) << db;  // at most 1 %
    EXPECT_TRUE(r.events.empty()) << db;
  }
}

TEST_P(DetectorSignals, ToneOverBackgroundNoise) {
  // Steady noise first (the floor adapts), then a tone 20 dB above it.
  auto audio = sa::whiteNoise(1.0, 48000, sa::dbToAmp(-45));
  auto toned = sa::sine(392.0, 1.5, 48000, sa::dbToAmp(-25) * std::sqrt(2.0));
  sa::mixInto(toned, sa::whiteNoise(1.5, 48000, sa::dbToAmp(-45), 99));
  sa::append(audio, toned);
  DetectionRun r = detect(audio, config(48000, GetParam()));
  na::PitchDetector probe(config(48000, GetParam()));
  int noise_voiced = 0;
  for (const auto& f : inside(r, probe, 0, 1000)) noise_voiced += f.voiced;
  EXPECT_LE(noise_voiced, 1);
  const auto tone_frames = inside(r, probe, 1100, 2500);
  const auto good = std::count_if(tone_frames.begin(), tone_frames.end(), [](auto& f) { return f.voiced && f.midi == 67; });
  EXPECT_GE(good, static_cast<long>(tone_frames.size() * 0.98));
}

TEST_P(DetectorSignals, ClippedToneKeepsItsPitch) {
  auto s = sa::sine(220.0, 1.0, 48000, 3.0);
  sa::clip(s, 1.0f);
  DetectionRun r = detect(s, config(48000, GetParam()));
  int clipped = 0, good = 0;
  for (const auto& f : r.frames) {
    clipped += f.clipped;
    good += f.voiced && f.midi == 57;
  }
  EXPECT_GT(clipped, static_cast<int>(r.frames.size() / 2));
  EXPECT_GE(good, static_cast<int>(r.frames.size() * 0.95));
}

TEST_P(DetectorSignals, VibratoStaysOneNote) {
  // A4 with ±30 cents vibrato at 5.5 Hz.
  auto s = sa::modulated([](double t) { return 440.0 * std::exp2(30.0 * std::sin(2 * sa::kPi * 5.5 * t) / 1200.0); },
                         2.0, 48000, 0.5, sa::sawWeights(5));
  sa::fade(s, 48000);
  DetectionRun r = detect(s, config(48000, GetParam()));
  int voiced = 0, a4 = 0;
  for (const auto& f : r.frames) {
    voiced += f.voiced;
    a4 += f.voiced && f.midi == 69;
  }
  EXPECT_GE(a4, static_cast<int>(voiced * 0.99));
  ASSERT_EQ(r.events.size(), 1u);
  EXPECT_EQ(r.events[0].midi, 69);
  EXPECT_GT(r.events[0].pitch_stability_cents, 10.0);  // the vibrato is visible as spread
  EXPECT_LT(r.events[0].pitch_stability_cents, 30.0);
}

TEST_P(DetectorSignals, GlideIsTracked) {
  // A3 → A4 in 2 s, exponential (constant cents per second).
  auto s = sa::modulated([](double t) { return 220.0 * std::exp2(t / 2.0); }, 2.0, 48000, 0.5, sa::sawWeights(4));
  na::PitchConfig c = config(48000, GetParam());
  DetectionRun r = detect(s, c);
  na::PitchDetector probe(c);
  int checked = 0, close = 0;
  for (const auto& f : inside(r, probe, 0, 2000)) {
    if (!f.voiced) continue;
    ++checked;
    const double expected = 220.0 * std::exp2(f.timestamp_ms / 1000.0 / 2.0);
    // Median smoothing delays the estimate by about one hop.
    close += std::fabs(1200.0 * std::log2(f.frequency_hz / expected)) < 25.0;
  }
  EXPECT_GT(checked, 150);
  EXPECT_GE(close, static_cast<int>(checked * 0.95));
}

INSTANTIATE_TEST_SUITE_P(Algorithms, DetectorSignals,
                         ::testing::Values(na::AlgorithmId::kYin, na::AlgorithmId::kMpm),
                         [](const auto& param_info) { return std::string(na::algorithmKey(param_info.param)); });

// --- buffer sizes, sample rates and the low register --------------------------------

TEST(AudioPitchDetector, ChunkSizeDoesNotChangeResults) {
  const auto s = sa::tone(311.13, 1.0, 48000, 0.4, sa::sawWeights(6));
  const DetectionRun reference = detect(s, config(48000), 4096);
  for (size_t chunk : {1u, 64u, 256u, 480u, 1024u, 8192u}) {
    const DetectionRun r = detect(s, config(48000), chunk);
    ASSERT_EQ(r.frames.size(), reference.frames.size()) << chunk;
    for (size_t i = 0; i < r.frames.size(); ++i) {
      EXPECT_EQ(r.frames[i].midi, reference.frames[i].midi);
      EXPECT_DOUBLE_EQ(r.frames[i].frequency_hz, reference.frames[i].frequency_hz);
      EXPECT_DOUBLE_EQ(r.frames[i].timestamp_ms, reference.frames[i].timestamp_ms);
    }
  }
}

TEST(AudioPitchDetector, ConfigurableWindowAndHop) {
  for (int hop : {128, 256, 512, 1024}) {
    na::PitchConfig c = config(48000);
    c.hop_size = hop;
    c.window_size = 4096;
    const auto a = steady(sa::sine(196.0, 1.0, 48000), c, 196.0);
    EXPECT_GE(a.rate(), 0.99) << hop;
    na::PitchDetector d(c);
    EXPECT_EQ(d.hop(), hop);
    EXPECT_EQ(d.window(), 4096);
  }
  for (double rate : {16000.0, 22050.0, 32000.0, 96000.0}) {
    na::PitchConfig c = config(rate);
    c.max_frequency_hz = std::min(2100.0, rate / 4.0 - 1);
    const auto a = steady(sa::sine(330.0, 1.0, rate), c, 330.0);
    EXPECT_GE(a.rate(), 0.99) << rate;
    EXPECT_LT(a.maxCents(), 5.0) << rate;
  }
}

TEST(AudioPitchDetector, LowRegisterNeedsALongerWindow) {
  // E1 (41.2 Hz, bass guitar) and B0 (30.9 Hz) lie below the default 50 Hz
  // minimum. With a lower minimum the automatic window doubles to 4096
  // samples (85 ms at 48 kHz) and they are found.
  for (auto alg : {na::AlgorithmId::kYin, na::AlgorithmId::kMpm}) {
    na::PitchConfig low = config(48000, alg);
    low.min_frequency_hz = 28.0;
    EXPECT_EQ(low.effectiveWindow(), 4096);
    for (double hz : {30.87, 41.20, 55.0}) {
      const auto a = steady(sa::tone(hz, 1.5, 48000, 0.5, sa::sawWeights(6)), low, hz);
      EXPECT_GE(a.rate(), 0.98) << hz << " " << na::algorithmKey(alg);
      EXPECT_LT(a.medianCents(), 5.0) << hz;
    }
  }
}

// --- robustness ----------------------------------------------------------------------

TEST(AudioPitchDetector, EmptyAndInvalidInput) {
  na::PitchDetector d(config(48000));
  std::vector<na::PitchFrame> frames;
  std::vector<na::NoteEvent> events;
  d.process({}, -1, frames, events);
  EXPECT_TRUE(frames.empty());
  std::vector<float> bad(4096, std::numeric_limits<float>::quiet_NaN());
  bad[10] = std::numeric_limits<float>::infinity();
  d.process(bad, -1, frames, events);
  EXPECT_EQ(d.stats().invalid_samples, 4096);
  for (const auto& f : frames) EXPECT_FALSE(f.voiced);
  d.flush(events);
  EXPECT_TRUE(events.empty());
  d.reset();
  EXPECT_EQ(d.stats().samples, 0);
  EXPECT_EQ(d.elapsedMs(), 0.0);
}

TEST(AudioPitchDetector, TimestampsAreMonotonic) {
  na::PitchDetector d(config(48000));
  std::vector<na::PitchFrame> frames;
  std::vector<na::NoteEvent> events;
  const auto s = sa::sine(440, 2.0, 48000);
  int64_t ns = 1'000'000'000;
  for (size_t i = 0; i < s.size(); i += 480) {
    // Jittery and occasionally backwards capture clock.
    const int64_t jitter = (i / 480) % 7 == 3 ? -4'000'000 : 1'000'000;
    d.process(std::span<const float>(s.data() + i, std::min<size_t>(480, s.size() - i)), ns + jitter, frames, events);
    ns += 10'000'000;
  }
  for (size_t i = 1; i < frames.size(); ++i) {
    EXPECT_GT(frames[i].timestamp_ms, frames[i - 1].timestamp_ms);
    EXPECT_EQ(frames[i].index, frames[i - 1].index + 1);
  }
  for (const auto& f : frames) EXPECT_GE(f.latency_ms, 0.0);  // estimated (synthetic clock)
}

TEST(AudioPitchDetector, OctaveJumpOfOneFrameIsSuppressed) {
  // 300 ms of A3, a 12 ms burst of A4 (shorter than a hop), A3 again.
  auto s = sa::tone(220, 0.3, 48000, 0.5, sa::sawWeights(4));
  sa::append(s, sa::tone(440, 0.012, 48000, 0.5, sa::sawWeights(4)));
  sa::append(s, sa::tone(220, 0.3, 48000, 0.5, sa::sawWeights(4)));
  DetectionRun r = detect(s, config(48000));
  for (const auto& f : r.frames) {
    if (f.voiced) {
      EXPECT_EQ(f.midi, 57) << f.timestamp_ms;
    }
  }
  // A real octave leap is accepted after one frame.
  auto leap = sa::tone(220, 0.4, 48000, 0.5, sa::sawWeights(4));
  sa::append(leap, sa::tone(440, 0.4, 48000, 0.5, sa::sawWeights(4)));
  DetectionRun l = detect(leap, config(48000));
  ASSERT_FALSE(l.frames.empty());
  EXPECT_EQ(l.frames.back().midi, 69);
  ASSERT_EQ(l.events.size(), 2u);
  EXPECT_EQ(l.events[0].midi, 57);
  EXPECT_EQ(l.events[1].midi, 69);
}

TEST(AudioPitchDetector, StatusesAreDistinguished) {
  // silence → tone → noise
  auto s = sa::silence(0.5, 48000);
  sa::append(s, sa::sine(440, 0.5, 48000));
  sa::append(s, sa::whiteNoise(0.5, 48000, 0.1));
  DetectionRun r = detect(s, config(48000));
  na::PitchDetector probe(config(48000));
  std::map<na::FrameStatus, int> first, middle, last;
  for (const auto& f : inside(r, probe, 0, 500)) ++first[f.status];
  for (const auto& f : inside(r, probe, 500, 1000)) ++middle[f.status];
  for (const auto& f : inside(r, probe, 1000, 1500)) ++last[f.status];
  EXPECT_EQ(first.size(), 1u);
  EXPECT_GT(first[na::FrameStatus::kSilence], 0);
  EXPECT_GT(middle[na::FrameStatus::kStable], 0);
  EXPECT_EQ(middle[na::FrameStatus::kSilence] + middle[na::FrameStatus::kNoise] +
                middle[na::FrameStatus::kLowConfidence], 0);
  EXPECT_EQ(last[na::FrameStatus::kStable] + last[na::FrameStatus::kUnstable], 0);
}

TEST(AudioPitchDetector, ContinuousProcessingFiveMinutes) {
  // Five minutes of alternating notes, noise and silence through one
  // detector: no growth of the per-frame cost, no stuck state.
  na::PitchDetector d(config(48000));
  std::vector<na::PitchFrame> frames;
  std::vector<na::NoteEvent> events;
  const std::vector<float> blocks[3] = {sa::tone(261.63, 1.0, 48000, 0.4, sa::sawWeights(5)),
                                        sa::whiteNoise(1.0, 48000, 0.01), sa::silence(1.0, 48000)};
  int64_t voiced = 0;
  for (int second = 0; second < 300; ++second) {
    const auto& b = blocks[second % 3];
    for (size_t i = 0; i < b.size(); i += 512) {
      d.process(std::span<const float>(b.data() + i, std::min<size_t>(512, b.size() - i)), -1, frames, events);
    }
    for (const auto& f : frames) voiced += f.voiced;
    frames.clear();  // the caller drains frames, as the C API does
  }
  d.flush(events);
  EXPECT_EQ(d.stats().samples, 300 * 48000);
  EXPECT_EQ(events.size(), 100u);  // one note per tone second
  for (const auto& e : events) EXPECT_EQ(e.midi, 60);
  EXPECT_GT(voiced, 0);
  // Real-time budget: the mean cost per frame stays far below the hop period
  // (10.7 ms). The maximum is wall-clock and includes OS preemption under a
  // loaded parallel test run, so it is reported by the benchmark, not asserted.
  // Timing is only meaningful in an optimised build (Debug + sanitizers run
  // the same code roughly ten times slower).
#if defined(NDEBUG) && !defined(__SANITIZE_ADDRESS__)
  const double hop_ms = 1000.0 * d.hop() / 48000.0;
  EXPECT_LT(d.stats().total_processing_ms / static_cast<double>(d.stats().frames), hop_ms / 4);
#endif
}

// --- note events --------------------------------------------------------------------

TEST(AudioNoteEvents, OnsetOffsetAndDuration) {
  // 300 ms silence, 500 ms A4, 400 ms silence.
  auto s = sa::silence(0.3, 48000);
  auto note = sa::tone(440, 0.5, 48000, 0.5, sa::sawWeights(4));
  sa::fade(note, 48000, 3);
  sa::append(s, note);
  sa::append(s, sa::silence(0.4, 48000));
  for (auto alg : {na::AlgorithmId::kYin, na::AlgorithmId::kMpm}) {
    DetectionRun r = detect(s, config(48000, alg));
    ASSERT_EQ(r.events.size(), 1u) << na::algorithmKey(alg);
    const auto& e = r.events[0];
    EXPECT_EQ(e.midi, 69);
    EXPECT_EQ(e.note_name, "A4");
    EXPECT_NEAR(e.onset_ms, 300.0, 30.0);
    EXPECT_NEAR(e.offset_ms, 800.0, 30.0);
    EXPECT_NEAR(e.duration_ms, 500.0, 50.0);
    EXPECT_NEAR(e.average_frequency_hz, 440.0, 1.0);
    EXPECT_GT(e.average_confidence, 0.9);
    EXPECT_LT(e.pitch_stability_cents, 3.0);
    EXPECT_FALSE(e.open);
    EXPECT_EQ(e.id, 1);
  }
}

TEST(AudioNoteEvents, RapidTransitionsAndScale) {
  // C major scale, 150 ms per note, legato (no gaps).
  const int scale[] = {60, 62, 64, 65, 67, 69, 71, 72};
  std::vector<float> s;
  for (int m : scale) {
    auto t = sa::tone(sa::midiHz(m), 0.15, 48000, 0.4, sa::sawWeights(5));
    sa::append(s, t);
  }
  sa::append(s, sa::silence(0.3, 48000));
  for (auto alg : {na::AlgorithmId::kYin, na::AlgorithmId::kMpm}) {
    DetectionRun r = detect(s, config(48000, alg));
    ASSERT_EQ(r.events.size(), 8u) << na::algorithmKey(alg);
    for (size_t i = 0; i < 8; ++i) {
      EXPECT_EQ(r.events[i].midi, scale[i]);
      // Legato: the window holds both notes during a change, so an onset
      // may lag by up to about one window (42.7 ms) plus a hop.
      EXPECT_NEAR(r.events[i].onset_ms, 150.0 * i, 50.0) << i;
      EXPECT_GT(r.events[i].id, i == 0 ? 0 : r.events[i - 1].id);
    }
  }
}

TEST(AudioNoteEvents, RepeatedNotesSeparatedBySilence) {
  std::vector<float> s;
  for (int k = 0; k < 4; ++k) {
    auto t = sa::tone(330, 0.25, 48000, 0.4, sa::sawWeights(4));
    sa::fade(t, 48000, 3);
    sa::append(s, t);
    sa::append(s, sa::silence(0.12, 48000));
  }
  DetectionRun r = detect(s, config(48000));
  ASSERT_EQ(r.events.size(), 4u);
  for (const auto& e : r.events) {
    EXPECT_EQ(e.midi, 64);
    EXPECT_NEAR(e.duration_ms, 250.0, 50.0);
  }
}

TEST(AudioNoteEvents, RepeatedNotesByReattackExperimental) {
  // Same pitch twice; between them the level drops 20 dB (no silence).
  auto s = sa::tone(330, 0.4, 48000, 0.5, sa::sawWeights(4));
  sa::append(s, sa::tone(330, 0.08, 48000, 0.05, sa::sawWeights(4)));
  sa::append(s, sa::tone(330, 0.4, 48000, 0.5, sa::sawWeights(4)));
  DetectionRun r = detect(s, config(48000));
  ASSERT_EQ(r.events.size(), 2u);
  EXPECT_FALSE(r.events[0].reattack);
  EXPECT_TRUE(r.events[1].reattack);
}

TEST(AudioNoteEvents, InterruptionSplitsANote) {
  auto s = sa::tone(440, 0.4, 48000, 0.5);
  sa::append(s, sa::silence(0.2, 48000));  // e.g. a dropped audio stream
  sa::append(s, sa::tone(440, 0.4, 48000, 0.5));
  DetectionRun r = detect(s, config(48000));
  ASSERT_EQ(r.events.size(), 2u);
  EXPECT_LT(r.events[0].offset_ms, r.events[1].onset_ms);
}

TEST(AudioNoteEvents, OpenNoteAndFlush) {
  na::PitchDetector d(config(48000));
  std::vector<na::PitchFrame> frames;
  std::vector<na::NoteEvent> events;
  const auto s = sa::sine(440, 0.5, 48000);
  d.process(s, -1, frames, events);
  EXPECT_TRUE(events.empty());
  const auto open = d.openNote();
  ASSERT_TRUE(open.has_value());
  EXPECT_TRUE(open->open);
  EXPECT_EQ(open->midi, 69);
  d.flush(events);
  ASSERT_EQ(events.size(), 1u);
  EXPECT_FALSE(events[0].open);
  EXPECT_EQ(events[0].id, open->id);
  EXPECT_FALSE(d.openNote().has_value());
}
