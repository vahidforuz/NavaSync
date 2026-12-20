// navasync-pitch-benchmark (step 23.9): reproducible accuracy and cost
// measurements of the pitch detection algorithms on identical inputs.
//
//   navasync-pitch-benchmark [--out report.md] [--json report.json]
//                            [--write-wav DIR] [--dataset manifest.csv]
//                            [--soak-minutes N] [--quick]
//
// Synthetic datasets are generated from fixed seeds (no recordings are
// stored). --dataset evaluates annotated WAV files (CSV: wav,onset_ms,
// offset_ms,midi per reference note; paths relative to the manifest).
// --write-wav exports the synthetic melodies with their annotations, so other
// systems (e.g. Basic Pitch, tools/basic_pitch_eval.py) can be scored on the
// same audio. Every number in the report is measured by this run.

#include <sys/resource.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <functional>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <numeric>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "navasync/audio/music_math.hpp"
#include "navasync/audio/pitch_detector.hpp"
#include "synthetic_audio.hpp"

namespace na = navasync::audio;
namespace sa = navasync::test::audio;
namespace fs = std::filesystem;

namespace {

struct Clip {
  std::string name;
  double rate = 48000;
  std::vector<float> audio;
  std::vector<sa::RefNote> notes;  // reference notes (empty for silence / noise)
  /// Instantaneous reference frequency (modulated tones); empty = the
  /// equal-tempered pitch of the reference note.
  std::function<double(double t_ms)> ref_hz = {};
};

bool g_verbose = false;

struct Dataset {
  std::string name;
  std::string description;
  std::vector<Clip> clips;
  bool note_level = false;  // evaluate onsets and offsets
};

// --- generation ----------------------------------------------------------------

Clip steadyClip(const std::string& name, double rate, int midi, std::vector<float> audio) {
  Clip c{name, rate, std::move(audio), {}};
  c.notes.push_back({midi, 0.0, 1000.0 * c.audio.size() / rate});
  return c;
}

Dataset cleanSines(double rate, int step) {
  Dataset d{"sine-" + std::to_string(int(rate)), "Pure sines C2-C7, 1 s, -9 dBFS", {}, false};
  for (int m = 36; m <= 96; m += step) d.clips.push_back(steadyClip("m" + std::to_string(m), rate, m, sa::sine(sa::midiHz(m), 1.0, rate, 0.5)));
  return d;
}

Dataset harmonic(int step) {
  Dataset d{"harmonic", "Sawtooth-like tones (8 partials, 1/k) C2-C7, 48 kHz", {}, false};
  for (int m = 36; m <= 96; m += step) {
    d.clips.push_back(steadyClip("m" + std::to_string(m), 48000, m, sa::tone(sa::midiHz(m), 1.0, 48000, 0.5, sa::sawWeights(8))));
  }
  return d;
}

Dataset weakFundamental(int step) {
  Dataset d{"weak-fundamental", "Fundamental at 10 % of partials 2-6, E2-C6, 48 kHz", {}, false};
  for (int m = 40; m <= 84; m += step) {
    d.clips.push_back(steadyClip("m" + std::to_string(m), 48000, m,
                                 sa::tone(sa::midiHz(m), 1.0, 48000, 0.5, sa::weakFundamentalWeights(0.1, 6))));
  }
  return d;
}

Dataset noisy(double snr_db, int step) {
  std::ostringstream n;
  n << "noisy-snr" << int(snr_db);
  Dataset d{n.str(), "Harmonic tones (6 partials) + white noise, SNR " + std::to_string(int(snr_db)) + " dB, 48 kHz", {}, false};
  for (int m = 40; m <= 88; m += step) {
    auto t = sa::tone(sa::midiHz(m), 1.0, 48000, sa::dbToAmp(-20) * 1.5, sa::sawWeights(6));
    double sum = 0;
    for (float v : t) sum += double(v) * v;
    const double rms = std::sqrt(sum / t.size());
    sa::mixInto(t, sa::whiteNoise(1.0, 48000, rms * sa::dbToAmp(-snr_db), 1000 + m));
    d.clips.push_back(steadyClip("m" + std::to_string(m), 48000, m, std::move(t)));
  }
  return d;
}

Dataset vibrato() {
  Dataset d{"vibrato", "±30 cents vibrato at 5.5 Hz, 5 partials, A2-A5, 2 s", {}, false};
  for (int m = 45; m <= 81; m += 6) {
    const double f0 = sa::midiHz(m);
    auto hz = [f0](double t) { return f0 * std::exp2(30.0 * std::sin(2 * sa::kPi * 5.5 * t) / 1200.0); };
    auto a = sa::modulated(hz, 2.0, 48000, 0.4, sa::sawWeights(5));
    Clip c = steadyClip("m" + std::to_string(m), 48000, m, std::move(a));
    c.ref_hz = [hz](double t_ms) { return hz(t_ms / 1000.0); };
    d.clips.push_back(std::move(c));
  }
  return d;
}

Dataset negatives() {
  Dataset d{"negatives", "Silence, white noise (-40/-20/-6 dBFS), pink-ish rumble: no note expected", {}, false};
  d.clips.push_back({"silence", 48000, sa::silence(5.0, 48000), {}});
  for (double db : {-40.0, -20.0, -6.0}) {
    d.clips.push_back({"white" + std::to_string(int(db)), 48000, sa::whiteNoise(5.0, 48000, sa::dbToAmp(db), 7 + int(-db)), {}});
  }
  // Low-passed noise (one-pole), a crude room rumble.
  auto r = sa::whiteNoise(5.0, 48000, 0.2, 99);
  double y = 0;
  for (auto& v : r) v = static_cast<float>(y = 0.97 * y + 0.03 * v);
  d.clips.push_back({"rumble", 48000, std::move(r), {}});
  return d;
}

Dataset melodies(int count, uint32_t seed) {
  Dataset d{"melodies", "Random monophonic melodies, E2-E6, 120-600 ms notes, legato or detached, -30..-6 dBFS, "
                         "varied timbre, -60 dBFS background noise",
            {}, true};
  std::mt19937 gen(seed);
  std::uniform_int_distribution<int> midi(40, 88), dur(120, 600), gapKind(0, 1), timbre(0, 2);
  std::uniform_real_distribution<double> level(-30, -6);
  for (int k = 0; k < count; ++k) {
    Clip c{"melody" + std::to_string(k), 48000, sa::silence(0.3, 48000), {}};
    const bool legato = gapKind(gen) == 1;
    int prev = -1;
    for (int n = 0; n < 12; ++n) {
      int m = midi(gen);
      if (m == prev) m += 2;  // repeated pitches are scored separately
      prev = m;
      const double sec = dur(gen) / 1000.0;
      const int t = timbre(gen);
      const auto w = t == 0 ? sa::sawWeights(6) : t == 1 ? sa::weakFundamentalWeights(0.3, 5) : std::vector<double>{1, 0.5, 0.3};
      auto tone = sa::tone(sa::midiHz(m), sec, 48000, sa::dbToAmp(level(gen)) * 1.4, w);
      sa::fade(tone, 48000, legato ? 2 : 5);
      const double on = 1000.0 * c.audio.size() / 48000;
      sa::append(c.audio, tone);
      c.notes.push_back({m, on, on + sec * 1000});
      if (!legato) sa::append(c.audio, sa::silence(0.08, 48000));
    }
    sa::append(c.audio, sa::silence(0.3, 48000));
    sa::mixInto(c.audio, sa::whiteNoise(1000.0 * c.audio.size() / 48000 / 1000.0, 48000, sa::dbToAmp(-60), 500 + k));
    c.name += legato ? "-legato" : "-detached";
    d.clips.push_back(std::move(c));
  }
  return d;
}

Dataset repeated() {
  Dataset d{"repeated", "Same pitch repeated: 4 notes x 250 ms separated by 100 ms silence, and 4 re-attacks "
                         "(-20 dB dips, no silence)", {}, true};
  for (int m : {48, 60, 72}) {
    Clip sep{"sep-m" + std::to_string(m), 48000, sa::silence(0.2, 48000), {}};
    for (int k = 0; k < 4; ++k) {
      auto t = sa::tone(sa::midiHz(m), 0.25, 48000, 0.4, sa::sawWeights(5));
      sa::fade(t, 48000, 3);
      const double on = 1000.0 * sep.audio.size() / 48000;
      sa::append(sep.audio, t);
      sep.notes.push_back({m, on, on + 250});
      sa::append(sep.audio, sa::silence(0.1, 48000));
    }
    d.clips.push_back(std::move(sep));
    Clip re{"reattack-m" + std::to_string(m), 48000, sa::silence(0.2, 48000), {}};
    for (int k = 0; k < 4; ++k) {
      const double on = 1000.0 * re.audio.size() / 48000;
      sa::append(re.audio, sa::tone(sa::midiHz(m), 0.3, 48000, 0.4, sa::sawWeights(5)));
      sa::append(re.audio, sa::tone(sa::midiHz(m), 0.06, 48000, 0.04, sa::sawWeights(5)));
      re.notes.push_back({m, on, on + 360});
    }
    sa::append(re.audio, sa::silence(0.2, 48000));
    d.clips.push_back(std::move(re));
  }
  return d;
}

// --- WAV I/O -----------------------------------------------------------------------

void writeWav(const fs::path& p, const std::vector<float>& s, int rate) {
  std::ofstream f(p, std::ios::binary);
  auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
  auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
  const uint32_t bytes = static_cast<uint32_t>(s.size() * 2);
  f.write("RIFF", 4);
  u32(36 + bytes);
  f.write("WAVEfmt ", 8);
  u32(16);
  u16(1);
  u16(1);
  u32(static_cast<uint32_t>(rate));
  u32(static_cast<uint32_t>(rate * 2));
  u16(2);
  u16(16);
  f.write("data", 4);
  u32(bytes);
  for (float v : s) {
    const auto q = static_cast<int16_t>(std::lround(std::clamp(v, -1.0f, 1.0f) * 32767.0f));
    u16(static_cast<uint16_t>(q));
  }
}

bool readWav(const fs::path& p, std::vector<float>& out, double& rate, std::string& error) {
  std::ifstream f(p, std::ios::binary);
  if (!f) {
    error = "cannot open";
    return false;
  }
  std::vector<char> b((std::istreambuf_iterator<char>(f)), {});
  auto rd16 = [&](size_t o) { uint16_t v; std::memcpy(&v, &b[o], 2); return v; };
  auto rd32 = [&](size_t o) { uint32_t v; std::memcpy(&v, &b[o], 4); return v; };
  if (b.size() < 44 || std::memcmp(b.data(), "RIFF", 4) != 0 || std::memcmp(&b[8], "WAVE", 4) != 0) {
    error = "not a RIFF/WAVE file";
    return false;
  }
  int fmt = 0, channels = 0, bits = 0;
  size_t pos = 12;
  while (pos + 8 <= b.size()) {
    const uint32_t size = rd32(pos + 4);
    if (std::memcmp(&b[pos], "fmt ", 4) == 0) {
      fmt = rd16(pos + 8);
      channels = rd16(pos + 10);
      rate = rd32(pos + 12);
      bits = rd16(pos + 22);
    } else if (std::memcmp(&b[pos], "data", 4) == 0) {
      const size_t start = pos + 8, end = std::min(b.size(), start + size);
      const int bytes = bits / 8;
      if (channels < 1 || bytes < 1) break;
      for (size_t o = start; o + size_t(bytes * channels) <= end; o += size_t(bytes * channels)) {
        double sum = 0;
        for (int ch = 0; ch < channels; ++ch) {
          const size_t q = o + size_t(ch * bytes);
          if (fmt == 1 && bits == 16) sum += int16_t(rd16(q)) / 32768.0;
          else if (fmt == 1 && bits == 24) sum += (int32_t(rd32(q) << 8) >> 8) / 8388608.0 * (q + 3 <= end ? 1 : 0);
          else if (fmt == 3 && bits == 32) { float v; std::memcpy(&v, &b[q], 4); sum += v; }
          else { error = "unsupported WAV encoding"; return false; }
        }
        out.push_back(static_cast<float>(sum / channels));
      }
      return true;
    }
    pos += 8 + size + (size & 1);
  }
  error = "no data chunk";
  return false;
}

// --- evaluation -----------------------------------------------------------------------

struct Metrics {
  // frame level (steady parts of reference notes)
  int64_t eval_frames = 0, correct = 0, missed = 0, octave = 0, wrong = 0;
  std::vector<double> cents_err;  // |cents| of correct frames vs reference pitch
  std::vector<double> hz_err;
  // negatives (outside notes with margin / negative clips)
  int64_t neg_frames = 0, false_pos = 0;
  // notes
  int64_t ref_notes = 0, det_notes = 0, matched = 0;
  std::vector<double> onset_err, offset_err;
  // detection latency: audio time from reference onset until the first
  // correct voiced frame could be reported (window end + processing).
  std::vector<double> detect_latency;
  // cost
  double audio_ms = 0, cpu_ms = 0, wall_ms = 0, max_frame_ms = 0;
  int64_t frames = 0;
  double frame_ms_sum = 0;
  std::vector<double> frame_ms;  // per-frame processing time (wall clock)

  void merge(const Metrics& o) {
    eval_frames += o.eval_frames; correct += o.correct; missed += o.missed; octave += o.octave; wrong += o.wrong;
    cents_err.insert(cents_err.end(), o.cents_err.begin(), o.cents_err.end());
    hz_err.insert(hz_err.end(), o.hz_err.begin(), o.hz_err.end());
    neg_frames += o.neg_frames; false_pos += o.false_pos;
    ref_notes += o.ref_notes; det_notes += o.det_notes; matched += o.matched;
    onset_err.insert(onset_err.end(), o.onset_err.begin(), o.onset_err.end());
    offset_err.insert(offset_err.end(), o.offset_err.begin(), o.offset_err.end());
    detect_latency.insert(detect_latency.end(), o.detect_latency.begin(), o.detect_latency.end());
    audio_ms += o.audio_ms; cpu_ms += o.cpu_ms; wall_ms += o.wall_ms; frames += o.frames;
    frame_ms_sum += o.frame_ms_sum; max_frame_ms = std::max(max_frame_ms, o.max_frame_ms);
    frame_ms.insert(frame_ms.end(), o.frame_ms.begin(), o.frame_ms.end());
  }
};

double mean(const std::vector<double>& v) { return v.empty() ? NAN : std::accumulate(v.begin(), v.end(), 0.0) / v.size(); }
double quantile(std::vector<double> v, double q) {
  if (v.empty()) return NAN;
  std::sort(v.begin(), v.end());
  const double pos = q * (v.size() - 1);
  const size_t i = static_cast<size_t>(pos);
  return i + 1 < v.size() ? v[i] + (pos - i) * (v[i + 1] - v[i]) : v[i];
}

double cpuMs() { return 1000.0 * std::clock() / CLOCKS_PER_SEC; }

std::string fmt(double v, int p = 2) {
  if (std::isnan(v)) return "—";
  std::ostringstream o;
  o << std::fixed << std::setprecision(p) << v;
  return o.str();
}

Metrics evaluate(const Clip& clip, na::PitchConfig cfg, bool note_level) {
  cfg.sample_rate = clip.rate;
  na::PitchDetector d(cfg);
  std::vector<na::PitchFrame> frames;
  std::vector<na::NoteEvent> events;
  const double c0 = cpuMs();
  const auto w0 = std::chrono::steady_clock::now();
  const size_t block = static_cast<size_t>(clip.rate / 100);  // 10 ms capture blocks
  for (size_t i = 0; i < clip.audio.size(); i += block) {
    d.process(std::span<const float>(clip.audio.data() + i, std::min(block, clip.audio.size() - i)), -1, frames, events);
  }
  d.flush(events);
  Metrics m;
  m.cpu_ms = cpuMs() - c0;
  m.wall_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - w0).count();
  m.audio_ms = 1000.0 * clip.audio.size() / clip.rate;
  m.frames = static_cast<int64_t>(frames.size());
  for (const auto& f : frames) {
    m.frame_ms_sum += f.processing_ms;
    m.frame_ms.push_back(f.processing_ms);
    m.max_frame_ms = std::max(m.max_frame_ms, f.processing_ms);
  }
  const double half = 1000.0 * d.window() / 2.0 / clip.rate;
  const double hop_ms = 1000.0 * d.hop() / clip.rate;
  // Frame classification.
  for (const auto& f : frames) {
    const double from = f.timestamp_ms - half, to = f.timestamp_ms + half;
    const sa::RefNote* inside = nullptr;
    bool touches = false;
    for (const auto& n : clip.notes) {
      if (from >= n.onset_ms && to <= n.offset_ms) inside = &n;
      if (to > n.onset_ms - 60 && from < n.offset_ms + 60) touches = true;
    }
    if (inside) {
      ++m.eval_frames;
      if (!f.voiced) {
        ++m.missed;
      } else if (f.midi == inside->midi) {
        ++m.correct;
        const double ref = clip.ref_hz ? clip.ref_hz(f.timestamp_ms) : na::midiToFrequency(inside->midi, cfg.reference_a4);
        m.cents_err.push_back(std::fabs(1200.0 * std::log2(f.frequency_hz / ref)));
        m.hz_err.push_back(std::fabs(f.frequency_hz - ref));
      } else if ((f.midi - inside->midi) % 12 == 0) {
        ++m.octave;
      } else {
        ++m.wrong;
      }
    } else if (!touches) {
      ++m.neg_frames;
      m.false_pos += f.voiced;
    }
  }
  if (note_level) {
    m.ref_notes = static_cast<int64_t>(clip.notes.size());
    m.det_notes = static_cast<int64_t>(events.size());
    std::vector<bool> used(events.size(), false);
    for (const auto& n : clip.notes) {
      // Detection latency: first correct voiced frame after the onset; it is
      // available when its window ends (centre + half) plus processing.
      for (const auto& f : frames) {
        if (f.timestamp_ms + half < n.onset_ms) continue;
        if (f.timestamp_ms - half > n.offset_ms) break;
        if (f.voiced && f.midi == n.midi) {
          m.detect_latency.push_back(f.timestamp_ms + half - n.onset_ms + f.processing_ms);
          break;
        }
      }
      int best = -1;
      double best_err = 1e9;
      for (size_t k = 0; k < events.size(); ++k) {
        if (used[k] || events[k].midi != n.midi) continue;
        const double e = std::fabs(events[k].onset_ms - n.onset_ms);
        if (e <= 50.0 && e < best_err) {
          best = static_cast<int>(k);
          best_err = e;
        }
      }
      if (best >= 0) {
        used[size_t(best)] = true;
        ++m.matched;
        m.onset_err.push_back(events[size_t(best)].onset_ms - n.onset_ms);
        m.offset_err.push_back(events[size_t(best)].offset_ms - n.offset_ms);
      }
    }
  }
  (void)hop_ms;
  if (g_verbose && note_level) {
    for (const auto& e : events) {
      bool hit = false;
      for (const auto& n : clip.notes) hit |= e.midi == n.midi && std::fabs(e.onset_ms - n.onset_ms) <= 50.0;
      if (!hit) {
        std::cerr << "  " << clip.name << ": unmatched " << e.note_name << " " << fmt(e.onset_ms, 1) << "-" << fmt(e.offset_ms, 1)
                  << " ms (" << e.frame_count << " frames" << (e.reattack ? ", re-attack" : "") << ")\n";
      }
    }
  }
  return m;
}

long peakRssKb() {
  rusage u{};
  getrusage(RUSAGE_SELF, &u);
  return u.ru_maxrss;
}

std::string pct(double num, double den, int p = 2) { return den > 0 ? fmt(100.0 * num / den, p) + " %" : "—"; }

struct Row {
  std::string dataset, algorithm;
  Metrics m;
};

void writeJson(std::ostream& o, const std::vector<Row>& rows, const std::map<std::string, std::string>& env) {
  o << "{\n  \"format\": \"navasync.pitch_benchmark/1\",\n  \"environment\": {";
  bool first = true;
  for (const auto& [k, v] : env) {
    o << (first ? "\n" : ",\n") << "    \"" << k << "\": \"" << v << "\"";
    first = false;
  }
  o << "\n  },\n  \"results\": [";
  for (size_t i = 0; i < rows.size(); ++i) {
    const auto& r = rows[i];
    const auto& m = r.m;
    auto num = [](double v) { return std::isnan(v) ? std::string("null") : fmt(v, 4); };
    o << (i ? "," : "") << "\n    {\"dataset\": \"" << r.dataset << "\", \"algorithm\": \"" << r.algorithm << "\""
      << ", \"eval_frames\": " << m.eval_frames << ", \"correct\": " << m.correct << ", \"missed\": " << m.missed
      << ", \"octave_errors\": " << m.octave << ", \"other_errors\": " << m.wrong
      << ", \"mean_abs_cents\": " << num(mean(m.cents_err)) << ", \"median_abs_cents\": " << num(quantile(m.cents_err, .5))
      << ", \"p95_abs_cents\": " << num(quantile(m.cents_err, .95)) << ", \"mean_abs_hz\": " << num(mean(m.hz_err))
      << ", \"negative_frames\": " << m.neg_frames << ", \"false_positives\": " << m.false_pos
      << ", \"reference_notes\": " << m.ref_notes << ", \"detected_notes\": " << m.det_notes << ", \"matched_notes\": " << m.matched
      << ", \"median_onset_error_ms\": " << num(quantile(m.onset_err, .5))
      << ", \"median_abs_onset_error_ms\": " << num(quantile([&] { auto v = m.onset_err; for (auto& x : v) x = std::fabs(x); return v; }(), .5))
      << ", \"median_offset_error_ms\": " << num(quantile(m.offset_err, .5))
      << ", \"median_detection_latency_ms\": " << num(quantile(m.detect_latency, .5))
      << ", \"p95_detection_latency_ms\": " << num(quantile(m.detect_latency, .95))
      << ", \"audio_ms\": " << num(m.audio_ms) << ", \"cpu_ms\": " << num(m.cpu_ms)
      << ", \"mean_frame_ms\": " << num(m.frames ? m.frame_ms_sum / m.frames : NAN) << ", \"max_frame_ms\": " << num(m.max_frame_ms)
      << "}";
  }
  o << "\n  ]\n}\n";
}

}  // namespace

int main(int argc, char** argv) {
  std::string out_md, out_json, wav_dir, manifest;
  double soak_minutes = 30;
  bool quick = false;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if (a == "--out") out_md = next();
    else if (a == "--json") out_json = next();
    else if (a == "--write-wav") wav_dir = next();
    else if (a == "--dataset") manifest = next();
    else if (a == "--soak-minutes") soak_minutes = std::stod(next());
    else if (a == "--quick") quick = true;
    else if (a == "--verbose") g_verbose = true;
    else {
      std::cerr << "usage: navasync-pitch-benchmark [--out report.md] [--json report.json] [--write-wav DIR]\n"
                   "                                [--dataset manifest.csv] [--soak-minutes N] [--quick]\n";
      return 2;
    }
  }
  const int step = quick ? 6 : 1;
  std::vector<Dataset> sets{cleanSines(44100, step), cleanSines(48000, step), harmonic(step), weakFundamental(quick ? 8 : 2),
                            noisy(20, quick ? 8 : 2), noisy(10, quick ? 8 : 2), vibrato(), negatives(),
                            melodies(quick ? 4 : 24, 2312), repeated()};

  if (!manifest.empty()) {
    // Annotated recordings: wav,onset_ms,offset_ms,midi
    Dataset rec{"recordings", "Annotated recordings from " + manifest, {}, true};
    std::ifstream f(manifest);
    std::map<std::string, Clip> clips;
    std::string line;
    const fs::path base = fs::path(manifest).parent_path();
    while (std::getline(f, line)) {
      if (line.empty() || line[0] == '#' || line.rfind("wav,", 0) == 0) continue;
      std::stringstream ss(line);
      std::string wav, on, off, midi;
      std::getline(ss, wav, ',');
      std::getline(ss, on, ',');
      std::getline(ss, off, ',');
      std::getline(ss, midi, ',');
      auto& c = clips[wav];
      if (c.name.empty()) {
        c.name = wav;
        std::string err;
        if (!readWav(base / wav, c.audio, c.rate, err)) {
          std::cerr << wav << ": " << err << "\n";
          return 1;
        }
      }
      c.notes.push_back({std::stoi(midi), std::stod(on), std::stod(off)});
    }
    for (auto& [k, c] : clips) rec.clips.push_back(std::move(c));
    sets.push_back(std::move(rec));
  }

  if (!wav_dir.empty()) {
    fs::create_directories(wav_dir);
    std::ofstream ann(fs::path(wav_dir) / "annotations.csv");
    ann << "wav,onset_ms,offset_ms,midi\n";
    for (const auto& ds : sets) {
      if (ds.name != "melodies" && ds.name != "repeated" && ds.name != "harmonic") continue;
      for (const auto& c : ds.clips) {
        const std::string file = ds.name + "-" + c.name + ".wav";
        writeWav(fs::path(wav_dir) / file, c.audio, int(c.rate));
        for (const auto& n : c.notes) ann << file << "," << fmt(n.onset_ms, 3) << "," << fmt(n.offset_ms, 3) << "," << n.midi << "\n";
      }
    }
    std::cout << "wrote WAV files and annotations.csv to " << wav_dir << "\n";
  }

  std::vector<Row> rows;
  for (auto alg : {na::AlgorithmId::kYin, na::AlgorithmId::kMpm}) {
    Metrics all;
    for (const auto& ds : sets) {
      Metrics m;
      for (const auto& c : ds.clips) {
        na::PitchConfig cfg;
        cfg.algorithm = alg;
        m.merge(evaluate(c, cfg, ds.note_level));
      }
      rows.push_back({ds.name, na::algorithmKey(alg), m});
      std::cerr << na::algorithmKey(alg) << " " << ds.name << " done\n";
    }
  }

  // Continuous operation: one detector, mixed content, faster than real time.
  struct Soak { std::string alg; double minutes, wall_s, cpu_s; int64_t frames, voiced; double p99_frame_ms, max_frame_ms; long rss_before, rss_after; };
  std::vector<Soak> soaks;
  for (auto alg : {na::AlgorithmId::kYin, na::AlgorithmId::kMpm}) {
    na::PitchConfig cfg;
    cfg.algorithm = alg;
    na::PitchDetector d(cfg);
    std::vector<na::PitchFrame> frames;
    std::vector<na::NoteEvent> events;
    const std::vector<float> blocks[4] = {sa::tone(196.0, 2.0, 48000, 0.3, sa::sawWeights(6)), sa::whiteNoise(1.0, 48000, 0.02, 5),
                                          sa::silence(1.0, 48000), sa::tone(659.25, 1.0, 48000, 0.2, sa::sawWeights(3))};
    const long rss0 = peakRssKb();
    const double c0 = cpuMs();
    const auto w0 = std::chrono::steady_clock::now();
    int64_t total_frames = 0, voiced = 0;
    double audio_s = 0;
    std::vector<double> frame_ms;
    for (int k = 0; audio_s < soak_minutes * 60; ++k) {
      const auto& b = blocks[k % 4];
      for (size_t i = 0; i < b.size(); i += 480) {
        d.process(std::span<const float>(b.data() + i, std::min<size_t>(480, b.size() - i)), -1, frames, events);
      }
      audio_s += b.size() / 48000.0;
      total_frames += static_cast<int64_t>(frames.size());
      for (const auto& f : frames) {
        voiced += f.voiced;
        frame_ms.push_back(f.processing_ms);
      }
      frames.clear();
      events.clear();
    }
    soaks.push_back({na::algorithmKey(alg), audio_s / 60,
                     std::chrono::duration<double>(std::chrono::steady_clock::now() - w0).count(), (cpuMs() - c0) / 1000,
                     total_frames, voiced, quantile(frame_ms, .99), d.stats().max_processing_ms, rss0, peakRssKb()});
    std::cerr << "soak " << na::algorithmKey(alg) << " done\n";
  }

  std::map<std::string, std::string> env;
  {
    std::ifstream cpu("/proc/cpuinfo");
    std::string l;
    while (std::getline(cpu, l)) {
      if (l.rfind("model name", 0) == 0) {
        env["cpu"] = l.substr(l.find(':') + 2);
        break;
      }
    }
    env["hardware_threads"] = std::to_string(std::thread::hardware_concurrency());
#if defined(__VERSION__)
    env["compiler"] = __VERSION__;
#endif
#if defined(NDEBUG)
    env["build"] = "optimised (NDEBUG)";
#else
    env["build"] = "debug";
#endif
    const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    char buf[32];
    std::strftime(buf, sizeof buf, "%Y-%m-%d %H:%M UTC", std::gmtime(&now));
    env["date"] = buf;
    na::PitchConfig c;
    env["window"] = std::to_string(c.effectiveWindow()) + " samples @ 48 kHz (" + fmt(1000.0 * c.effectiveWindow() / 48000, 1) + " ms)";
    env["hop"] = std::to_string(c.effectiveHop()) + " samples (" + fmt(1000.0 * c.effectiveHop() / 48000, 1) + " ms)";
    env["range"] = fmt(c.min_frequency_hz, 0) + "-" + fmt(c.max_frequency_hz, 0) + " Hz";
    env["confidence_threshold"] = fmt(c.confidence_threshold, 2);
    env["capture_block"] = "480 samples (10 ms), submitted offline";
    env["peak_rss_kb"] = std::to_string(peakRssKb());
  }

  std::ostringstream md;
  md << "# Pitch detection benchmark (generated)\n\n";
  md << "Generated by `navasync-pitch-benchmark`" << (quick ? " --quick" : "") << ". Every value below was measured by "
        "this run on synthetic audio generated from fixed seeds; nothing is estimated. Desktop measurements do not "
        "predict mobile performance.\n\n";
  md << "## Environment\n\n";
  for (const auto& [k, v] : env) md << "- **" << k << "**: " << v << "\n";
  md << "\n## Datasets\n\n";
  for (const auto& ds : sets) {
    double sec = 0;
    for (const auto& c : ds.clips) sec += c.audio.size() / c.rate;
    md << "- `" << ds.name << "` — " << ds.description << " (" << ds.clips.size() << " clips, " << fmt(sec, 1) << " s)\n";
  }
  md << "\n## Method\n\n"
        "- Frame accuracy counts only frames whose analysis window lies entirely inside a reference note (attack and "
        "release transitions excluded). *Correct*: voiced with the reference MIDI note. *Missed*: not voiced. *Octave*: "
        "voiced a whole number of octaves away. Cents and Hz errors are measured on correct frames against the "
        "reference equal-tempered pitch (A4 = 440 Hz).\n"
        "- False positives: voiced frames whose window is at least 60 ms away from every reference note (negative "
        "clips, pauses).\n"
        "- Notes: a detected note event matches a reference note with the same MIDI note and an onset within 50 ms "
        "(one-to-one). Onset/offset errors are detected minus reference (positive = late).\n"
        "- Detection latency: audio time from the reference onset until the first correct voiced frame is complete "
        "(window end) plus its processing time. It excludes capture buffering, scheduling and display; those are part "
        "of the end-to-end latency, which is only measurable on a device.\n"
        "- Cost: process CPU time over audio duration (single thread, offline, 10 ms blocks); per-frame processing "
        "time as reported by the detector (wall clock, so the maximum includes OS preemption; the P99 is the "
        "representative worst case). Run it on an otherwise idle machine.\n\n";

  md << "## Frame-level accuracy\n\n| Dataset | Algorithm | Frames | Correct | Missed | Octave err. | Other err. | "
        "Mean abs cents | Median abs cents | P95 abs cents | Mean abs Hz | False positives |\n"
        "|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|\n";
  for (const auto& r : rows) {
    const auto& m = r.m;
    md << "| " << r.dataset << " | " << r.algorithm << " | " << m.eval_frames << " | " << pct(m.correct, m.eval_frames)
       << " | " << pct(m.missed, m.eval_frames) << " | " << pct(m.octave, m.eval_frames) << " | " << pct(m.wrong, m.eval_frames)
       << " | " << fmt(mean(m.cents_err)) << " | " << fmt(quantile(m.cents_err, .5)) << " | " << fmt(quantile(m.cents_err, .95))
       << " | " << fmt(mean(m.hz_err), 3) << " | " << (m.neg_frames ? pct(m.false_pos, m.neg_frames, 3) + " of " + std::to_string(m.neg_frames) : "—")
       << " |\n";
  }
  md << "\n## Note events (experimental)\n\n| Dataset | Algorithm | Reference | Detected | Matched (recall) | Precision | "
        "Median onset err. | Median abs onset err. | P95 abs onset err. | Median offset err. | Median detection latency | "
        "P95 detection latency |\n|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|\n";
  for (const auto& r : rows) {
    const auto& m = r.m;
    if (!m.ref_notes) continue;
    std::vector<double> abs_on = m.onset_err;
    for (auto& x : abs_on) x = std::fabs(x);
    md << "| " << r.dataset << " | " << r.algorithm << " | " << m.ref_notes << " | " << m.det_notes << " | " << m.matched
       << " (" << pct(m.matched, m.ref_notes, 1) << ") | " << pct(m.matched, m.det_notes, 1) << " | "
       << fmt(quantile(m.onset_err, .5), 1) << " ms | " << fmt(quantile(abs_on, .5), 1) << " ms | " << fmt(quantile(abs_on, .95), 1)
       << " ms | " << fmt(quantile(m.offset_err, .5), 1) << " ms | " << fmt(quantile(m.detect_latency, .5), 1) << " ms | "
       << fmt(quantile(m.detect_latency, .95), 1) << " ms |\n";
  }
  md << "\n## Processing cost (this machine)\n\n| Algorithm | Audio | CPU time | Real-time factor | Mean frame | P99 frame | "
        "Max frame |\n|---|---:|---:|---:|---:|---:|---:|\n";
  for (const char* alg : {"yin", "mpm"}) {
    Metrics t;
    for (const auto& r : rows) if (r.algorithm == alg) t.merge(r.m);
    md << "| " << alg << " | " << fmt(t.audio_ms / 1000, 1) << " s | " << fmt(t.cpu_ms / 1000, 2) << " s | "
       << fmt(t.cpu_ms / t.audio_ms, 4) << " | " << fmt(t.frame_ms_sum / std::max<int64_t>(1, t.frames), 4) << " ms | "
       << fmt(quantile(t.frame_ms, .99), 3) << " ms | " << fmt(t.max_frame_ms, 3) << " ms |\n";
  }
  md << "\n## Continuous operation\n\n| Algorithm | Audio processed | Wall time | CPU time | Frames | Voiced | P99 frame | "
        "Max frame | Peak RSS before → after |\n|---|---:|---:|---:|---:|---:|---:|---:|---:|\n";
  for (const auto& s : soaks) {
    md << "| " << s.alg << " | " << fmt(s.minutes, 1) << " min | " << fmt(s.wall_s, 1) << " s | " << fmt(s.cpu_s, 1) << " s | "
       << s.frames << " | " << s.voiced << " | " << fmt(s.p99_frame_ms, 3) << " ms | " << fmt(s.max_frame_ms, 3) << " ms | " << s.rss_before << " → " << s.rss_after
       << " KiB |\n";
  }
  md << "\nThe continuous run feeds one detector offline (faster than real time); it shows that state and memory do "
        "not grow, not that a device can capture for that long.\n";

  std::cout << md.str();
  if (!out_md.empty()) std::ofstream(out_md) << md.str();
  if (!out_json.empty()) {
    std::ofstream j(out_json);
    writeJson(j, rows, env);
  }
  return 0;
}
