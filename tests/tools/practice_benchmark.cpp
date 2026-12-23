// Step 24.17: performance-evaluation benchmark on synthetic performances.
//
// Every take is rendered to PCM, analysed by the real step 23 detector in
// 10 ms capture blocks and evaluated by the real evaluator with a
// metronome-like clock (practice_sim.hpp). Nothing here uses a microphone or
// recordings: the figures are synthetic and are reported as such.
//
//   navasync-practice-benchmark [--takes N] [--long-minutes M] [--json FILE]
//
// Sections:
//   1. accuracy on exact performances (sweep of tempo, timbre, algorithm,
//      sample rate, noise);
//   2. classification of deliberate errors (wrong, octave, early/late,
//      short, missed, extra, sharp);
//   3. score-aware vs score-independent detection on the same takes: false
//      acceptance, false rejection, octave error rate, alignment accuracy;
//   4. latency: detector cost per block, evaluator cost per update, and
//      the time from the true acoustic onset to the first verdict;
//   5. a long session (default 30 minutes of music), streamed.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "practice_sim.hpp"

namespace na = navasync::audio;
namespace np = navasync::practice;
namespace ps = navasync::test::practice;
namespace sa = navasync::test::audio;

namespace {

double percentile(std::vector<double> v, double p) {
  if (v.empty()) return std::nan("");
  std::sort(v.begin(), v.end());
  return v[static_cast<size_t>(std::lround(p * static_cast<double>(v.size() - 1)))];
}

double rssMb() {
  std::ifstream in("/proc/self/status");
  std::string line;
  while (std::getline(in, line)) {
    if (line.rfind("VmRSS:", 0) == 0) return std::atof(line.c_str() + 6) / 1024.0;
  }
  return std::nan("");
}

struct Timbre {
  const char* name;
  std::vector<double> weights;
};

const std::vector<Timbre>& timbres() {
  static const std::vector<Timbre> t = {
      {"sine", {1.0}},
      {"saw", sa::sawWeights(8)},
      {"clarinet", {1, 0.02, 0.5, 0.02, 0.3, 0.02, 0.2}},
      {"weak-fundamental", sa::weakFundamentalWeights(0.1, 6)},
  };
  return t;
}

/// A random melody: a bounded random walk, mixed note values, some rests,
/// no two consecutive equal pitches (ties are not known to the evaluator).
ps::SimScore randomScore(std::mt19937& rng, double bpm, int notes) {
  std::vector<std::pair<int, double>> seq;
  std::uniform_int_distribution<int> step(-4, 4);
  std::uniform_int_distribution<int> dur(0, 9);
  int midi = 64;
  for (int k = 0; k < notes; ++k) {
    const int d = dur(rng);
    const double q = d < 3 ? 0.5 : d < 7 ? 1.0 : d < 9 ? 1.5 : 2.0;
    if (k > 0 && d == 9) seq.push_back({-1, 1.0});
    int next = midi;
    while (next == midi) next = std::clamp(midi + step(rng), 55, 81);
    midi = next;
    seq.push_back({midi, q});
  }
  return ps::makeScore(bpm, seq);
}

std::vector<ps::SimNote> performance(const ps::SimScore& s, const Timbre& t, double gap_ms = 40.0) {
  auto p = ps::exactPerformance(s, gap_ms);
  for (auto& n : p) n.weights = t.weights;
  return p;
}

struct Tally {
  int notes = 0, correct = 0, timed = 0, on_time = 0, dur = 0, dur_ok = 0, takes = 0;
  std::vector<double> overall;
  double pct(int a, int b) const { return b ? 100.0 * a / b : std::nan(""); }
};

void count(const np::PerformanceEvaluator& ev, Tally& t) {
  for (const auto& r : ev.results()) {
    if (ev.expected()[static_cast<size_t>(r.index)].rest) continue;
    ++t.notes;
    t.correct += r.pitch == np::PitchVerdict::kCorrect;
    if (r.timing >= np::TimingVerdict::kOnTime && r.timing <= np::TimingVerdict::kVeryLate) {
      ++t.timed;
      t.on_time += r.timing == np::TimingVerdict::kOnTime;
    }
    if (r.duration >= np::DurationVerdict::kCorrect && r.duration <= np::DurationVerdict::kTooLong) {
      ++t.dur;
      t.dur_ok += r.duration == np::DurationVerdict::kCorrect;
    }
  }
  ++t.takes;
  const auto sum = ev.summary();
  if (!sum.insufficient_data) t.overall.push_back(sum.overall);
}

struct Latency {
  std::vector<double> detect, update, feedback_detected, feedback_true;
  void add(const ps::SimRun& r, const ps::SimScore& s, const std::vector<ps::SimNote>& p) {
    detect.insert(detect.end(), r.detect_ms.begin(), r.detect_ms.end());
    update.insert(update.end(), r.update_ms.begin(), r.update_ms.end());
    feedback_detected.insert(feedback_detected.end(), r.feedback_ms.begin(), r.feedback_ms.end());
    // Exact performances only: played note k is expected note k (rests skipped).
    size_t k = 0;
    for (size_t i = 0; i < s.notes.size(); ++i) {
      if (s.notes[i].rest) continue;
      if (k >= p.size()) break;
      const double first = r.first_verdict_ms[i];
      if (!std::isnan(first)) feedback_true.push_back(first - (r.take_start_ms + p[k].onset_ms));
      ++k;
    }
  }
};

std::ostringstream json;

void jsonTally(const char* name, const Tally& t, bool comma = true) {
  json << "    \"" << name << "\": {\"takes\": " << t.takes << ", \"notes\": " << t.notes
       << ", \"pitch_correct_pct\": " << t.pct(t.correct, t.notes) << ", \"on_time_pct\": " << t.pct(t.on_time, t.timed)
       << ", \"duration_correct_pct\": " << t.pct(t.dur_ok, t.dur)
       << ", \"duration_measured\": " << t.dur << ", \"overall_min\": "
       << (t.overall.empty() ? std::nan("") : *std::min_element(t.overall.begin(), t.overall.end())) << "}"
       << (comma ? ",\n" : "\n");
}

void printTally(const char* name, const Tally& t) {
  std::printf("| %-28s | %5d | %6d | %7.2f %% | %7.2f %% | %7.2f %% (%d) | %6.1f |\n", name, t.takes, t.notes,
              t.pct(t.correct, t.notes), t.pct(t.on_time, t.timed), t.pct(t.dur_ok, t.dur), t.dur,
              t.overall.empty() ? std::nan("") : *std::min_element(t.overall.begin(), t.overall.end()));
}

}  // namespace

int main(int argc, char** argv) {
  int takes = 12;
  double long_minutes = 30.0;
  std::string json_path;
  for (int i = 1; i < argc; ++i) {
    if (!std::strcmp(argv[i], "--takes") && i + 1 < argc) takes = std::atoi(argv[++i]);
    else if (!std::strcmp(argv[i], "--long-minutes") && i + 1 < argc) long_minutes = std::atof(argv[++i]);
    else if (!std::strcmp(argv[i], "--json") && i + 1 < argc) json_path = argv[++i];
    else {
      std::fprintf(stderr, "usage: %s [--takes N] [--long-minutes M] [--json FILE]\n", argv[0]);
      return 2;
    }
  }
  const auto wall0 = std::chrono::steady_clock::now();
  std::mt19937 rng(2024);
  Latency lat;
  json << "{\n  \"format\": \"navasync.practice_benchmark/1\",\n  \"synthetic\": true,\n";

  // --- 1. exact performances ------------------------------------------------------------
  std::printf("## 1. Exact performances (synthetic)\n\n");
  std::printf("| condition                    | takes | notes  | pitch ok  | on time   | duration ok       | min overall |\n");
  std::printf("|---|---|---|---|---|---|---|\n");
  json << "  \"exact\": {\n";
  Tally all;
  const double tempos[] = {60, 90, 120, 160};
  const struct {
    const char* name;
    na::AlgorithmId alg;
    double rate;
  } engines[] = {{"yin 48k", na::AlgorithmId::kYin, 48000}, {"mpm 48k", na::AlgorithmId::kMpm, 48000},
                 {"yin 44.1k", na::AlgorithmId::kYin, 44100}};
  for (const auto& eng : engines) {
    for (const auto& tb : timbres()) {
      Tally t;
      for (int k = 0; k < takes; ++k) {
        const double bpm = tempos[static_cast<size_t>(k) % 4];
        const auto s = randomScore(rng, bpm, 16);
        const auto p = performance(s, tb);
        ps::SimOptions o;
        o.rate = eng.rate;
        o.algorithm = eng.alg;
        const auto r = ps::simulate(s, p, o);
        count(r.evaluator, t);
        count(r.evaluator, all);
        lat.add(r, s, p);
      }
      const std::string name = std::string(eng.name) + ", " + tb.name;
      printTally(name.c_str(), t);
      jsonTally(name.c_str(), t);
    }
  }
  for (double snr : {30.0, 20.0}) {
    Tally t;
    for (int k = 0; k < takes; ++k) {
      const auto s = randomScore(rng, tempos[static_cast<size_t>(k) % 4], 16);
      const auto p = performance(s, timbres()[1]);
      ps::SimOptions o;
      o.noise_rms = 0.35 * 0.5 * std::pow(10.0, -snr / 20.0);  // ~ saw RMS at amp 0.35
      const auto r = ps::simulate(s, p, o);
      count(r.evaluator, t);
      lat.add(r, s, p);
    }
    const std::string name = "yin 48k, saw, " + std::to_string(static_cast<int>(snr)) + " dB SNR";
    printTally(name.c_str(), t);
    jsonTally(name.c_str(), t);
  }
  {
    Tally t;
    for (int k = 0; k < takes; ++k) {
      const auto s = randomScore(rng, tempos[static_cast<size_t>(k) % 4], 16);
      auto p = performance(s, timbres()[1]);
      for (auto& n : p) n.vibrato_cents = 30;
      const auto r = ps::simulate(s, p, {});
      count(r.evaluator, t);
    }
    printTally("yin 48k, saw, ±30 c vibrato", t);
    jsonTally("yin 48k, saw, vibrato 30 cents", t);
  }
  printTally("all clean conditions", all);
  jsonTally("all clean conditions", all, false);
  json << "  },\n";

  // --- 2. deliberate errors -----------------------------------------------------------
  std::printf("\n## 2. Deliberate errors (yin 48k, saw, 90-120 bpm)\n\n");
  std::map<std::string, std::pair<int, int>> detect;  // kind → (recognised, injected)
  int clean_notes = 0, clean_ok = 0, extras_injected = 0, extras_found = 0;
  for (int k = 0; k < takes * 4; ++k) {
    const double bpm = k % 2 ? 90 : 120;
    const double mpq = 60000.0 / bpm;
    const auto s = randomScore(rng, bpm, 16);
    auto p = performance(s, timbres()[1]);
    std::vector<std::string> kind(p.size(), "none");
    std::uniform_int_distribution<int> pick(0, 15);
    std::vector<bool> drop(p.size(), false);
    // At most one error every other note, so neighbours stay clean.
    for (size_t i = 1; i + 1 < p.size(); i += 2) {
      const int e = pick(rng);
      if (e > 7) continue;
      const double tol = std::clamp(0.15 * mpq, 40.0, 140.0);
      switch (e) {
        case 0: p[i].midi += (pick(rng) % 2 ? 1 : -2); kind[i] = "wrong note"; break;
        case 1: p[i].midi += 12; kind[i] = "octave"; break;
        case 2: p[i].onset_ms += 2.0 * tol; p[i].duration_ms -= 2.0 * tol; kind[i] = "late"; break;
        case 3:
          // Monophonic: the previous note must end before the early attack.
          if (p[i - 1].duration_ms > 2.0 * tol + 120) {
            p[i - 1].duration_ms -= 2.0 * tol;
            p[i].onset_ms -= 2.0 * tol;
            p[i].duration_ms += 2.0 * tol;
            kind[i] = "early";
          }
          break;
        case 4:
          if (p[i].duration_ms > 300) { p[i].duration_ms *= 0.45; kind[i] = "too short"; }
          break;
        case 5: drop[i] = true; kind[i] = "missed"; break;
        case 6: p[i].cents = 40; kind[i] = "sharp (poor)"; break;
        case 7: {
          // An extra note in the gap after a long note: shorten it first.
          if (p[i].duration_ms > 600) {
            ps::SimNote x = p[i];
            p[i].duration_ms *= 0.45;
            x.onset_ms = p[i].onset_ms + p[i].duration_ms + 60;
            x.duration_ms = 160;
            x.midi = p[i].midi + 5;
            p.push_back(x);
            ++extras_injected;
            kind[i] = "shortened for extra";
          }
          break;
        }
        default: break;
      }
    }
    std::vector<ps::SimNote> played;
    std::vector<std::string> kinds;
    for (size_t i = 0; i < p.size(); ++i) {
      if (i < drop.size() && drop[i]) continue;
      played.push_back(p[i]);
    }
    std::sort(played.begin(), played.end(), [](const auto& a, const auto& b) { return a.onset_ms < b.onset_ms; });
    const auto r = ps::simulate(s, played, {});
    size_t note = 0;
    for (size_t i = 0; i < s.notes.size(); ++i) {
      if (s.notes[i].rest) continue;
      const auto& res = r.evaluator.results()[i];
      const std::string& kd = kind[note++];
      bool ok = false;
      if (kd == "none" || kd == "shortened for extra") {
        ++clean_notes;
        clean_ok += res.pitch == np::PitchVerdict::kCorrect && res.timing == np::TimingVerdict::kOnTime;
        continue;
      }
      if (kd == "wrong note") ok = res.pitch == np::PitchVerdict::kWrongNote;
      else if (kd == "octave") ok = res.pitch == np::PitchVerdict::kOctaveError;
      else if (kd == "late") ok = res.timing == np::TimingVerdict::kLate || res.timing == np::TimingVerdict::kVeryLate;
      else if (kd == "early") ok = res.timing == np::TimingVerdict::kEarly || res.timing == np::TimingVerdict::kVeryEarly;
      else if (kd == "too short") ok = res.duration == np::DurationVerdict::kTooShort;
      else if (kd == "missed") ok = res.pitch == np::PitchVerdict::kMissed;
      else if (kd == "sharp (poor)") ok = res.intonation == np::IntonationVerdict::kPoor;
      detect[kd].second += 1;
      detect[kd].first += ok;
    }
    extras_found += static_cast<int>(r.evaluator.extras().size());
  }
  std::printf("| injected error | recognised | injected | rate |\n|---|---|---|---|\n");
  json << "  \"errors\": {\n";
  for (const auto& [k, v] : detect) {
    std::printf("| %s | %d | %d | %.1f %% |\n", k.c_str(), v.first, v.second, 100.0 * v.first / std::max(1, v.second));
    json << "    \"" << k << "\": {\"recognised\": " << v.first << ", \"injected\": " << v.second << "},\n";
  }
  std::printf("| extra note | %d reported | %d injected | |\n", extras_found, extras_injected);
  std::printf("| untouched notes judged correct and on time | %d | %d | %.1f %% |\n", clean_ok, clean_notes,
              100.0 * clean_ok / std::max(1, clean_notes));
  json << "    \"extra\": {\"reported\": " << extras_found << ", \"injected\": " << extras_injected << "},\n";
  json << "    \"untouched\": {\"correct_on_time\": " << clean_ok << ", \"notes\": " << clean_notes << "}\n  },\n";

  // --- 3. score-aware vs independent -------------------------------------------------
  std::printf("\n## 3. Score-aware vs score-independent detection (same takes)\n\n");
  struct Cmp {
    int right = 0, wrong = 0, accepted_wrong = 0, rejected_right = 0, octave_on_right = 0, aligned = 0, played = 0;
  };
  const Timbre ambiguous{"ambiguous (weak odd partials)", {0.05, 1, 0.04, 0.6, 0.03, 0.4, 0.02, 0.2}};
  json << "  \"score_aware\": {\n";
  std::printf("| timbre | mode | false acceptance | false rejection | octave errors | alignment |\n|---|---|---|---|---|---|\n");
  bool first_row = true;
  for (const Timbre& tb : {timbres()[1], timbres()[2], timbres()[3], ambiguous}) {
    Cmp cmp[2];
    for (int k = 0; k < takes; ++k) {
      const auto s = randomScore(rng, k % 2 ? 90 : 120, 16);
      auto p = performance(s, tb);
      std::vector<int> intent(p.size(), 0);  // 0 right, 1 wrong (±1..2), 2 real octave
      for (size_t i = 0; i < p.size(); ++i) {
        if (i % 4 == 1) { p[i].midi += i % 8 == 1 ? 1 : -2; intent[i] = 1; }
        if (i % 8 == 3) { p[i].midi += 12; intent[i] = 2; }
      }
      for (int aware = 0; aware < 2; ++aware) {
        ps::SimOptions o;
        o.config.score_aware = aware == 1;
        const auto r = ps::simulate(s, p, o);
        auto& c = cmp[aware];
        size_t note = 0;
        for (size_t i = 0; i < s.notes.size(); ++i) {
          if (s.notes[i].rest) continue;
          const auto& res = r.evaluator.results()[i];
          const int in = intent[note];
          ++c.played;
          // Alignment: the note is matched to its own detection, on time.
          c.aligned += res.detected_id >= 0 && std::fabs(res.timing_error_ms) < 60.0;
          if (in == 0) {
            ++c.right;
            c.rejected_right += res.pitch != np::PitchVerdict::kCorrect;
            c.octave_on_right += res.pitch == np::PitchVerdict::kOctaveError;
          } else {
            ++c.wrong;
            c.accepted_wrong += res.pitch == np::PitchVerdict::kCorrect;
          }
          ++note;
        }
      }
    }
    for (int aware = 0; aware < 2; ++aware) {
      const auto& c = cmp[aware];
      std::printf("| %s | %s | %.2f %% (%d/%d) | %.2f %% (%d/%d) | %.2f %% | %.2f %% |\n", tb.name,
                  aware ? "score-aware" : "independent", 100.0 * c.accepted_wrong / std::max(1, c.wrong),
                  c.accepted_wrong, c.wrong, 100.0 * c.rejected_right / std::max(1, c.right), c.rejected_right,
                  c.right, 100.0 * c.octave_on_right / std::max(1, c.right), 100.0 * c.aligned / std::max(1, c.played));
      json << (first_row ? "" : ",\n") << "    \"" << tb.name << (aware ? " / score-aware" : " / independent")
           << "\": {\"false_acceptance\": " << c.accepted_wrong << ", \"wrong_played\": " << c.wrong
           << ", \"false_rejection\": " << c.rejected_right << ", \"right_played\": " << c.right
           << ", \"octave_errors\": " << c.octave_on_right << ", \"aligned\": " << c.aligned
           << ", \"notes\": " << c.played << "}";
      first_row = false;
    }
  }
  json << "\n  },\n";

  // --- 4. latency ---------------------------------------------------------------------
  std::printf("\n## 4. Latency (all takes of section 1)\n\n");
  std::printf("| measure | p50 | p95 | p99 | max | samples |\n|---|---|---|---|---|---|\n");
  json << "  \"latency_ms\": {\n";
  auto row = [&](const char* name, const std::vector<double>& v, bool comma) {
    std::printf("| %s | %.3f | %.3f | %.3f | %.3f | %zu |\n", name, percentile(v, 0.5), percentile(v, 0.95),
                percentile(v, 0.99), v.empty() ? std::nan("") : *std::max_element(v.begin(), v.end()), v.size());
    json << "    \"" << name << "\": {\"p50\": " << percentile(v, 0.5) << ", \"p95\": " << percentile(v, 0.95)
         << ", \"p99\": " << percentile(v, 0.99) << ", \"n\": " << v.size() << "}" << (comma ? ",\n" : "\n");
  };
  row("detector cost per 10 ms block", lat.detect, true);
  row("evaluator cost per update", lat.update, true);
  row("detected onset to first verdict (stream)", lat.feedback_detected, true);
  row("true onset to first verdict (stream)", lat.feedback_true, false);
  json << "  },\n";

  // --- 5. long session ----------------------------------------------------------------
  std::printf("\n## 5. Long session: %.0f minutes of music, streamed\n\n", long_minutes);
  {
    const double bpm = 120, mpq = 500;
    const int count = static_cast<int>(long_minutes * 60000.0 / mpq);
    std::vector<std::pair<int, double>> seq;
    std::mt19937 r2(7);
    std::uniform_int_distribution<int> step(1, 5);
    int midi = 64;
    for (int k = 0; k < count; ++k) {
      midi = 57 + (midi - 57 + step(r2)) % 20;
      seq.push_back({midi, 1.0});
    }
    const auto s = ps::makeScore(bpm, seq);
    np::PracticeConfig cfg;
    cfg.criteria.duration = true;  // as the other sections: everything is measured
    cfg.latency_compensation_ms = ps::detectorOnsetBiasMs(na::AlgorithmId::kYin);
    np::PerformanceEvaluator ev(s.notes, s.measures, cfg);
    na::PitchConfig pc;
    na::PitchDetector det(pc);
    const double rate = pc.sample_rate;
    const double count_in = 1000;
    const double total_ms = count_in + count * mpq + 1500;
    std::vector<float> block(480);
    std::vector<na::PitchFrame> frames;
    std::vector<na::NoteEvent> events;
    std::vector<double> upd;
    upd.reserve(static_cast<size_t>(total_ms / 10) + 16);
    const double rss0 = rssMb();
    double rss_1min = std::nan("");
    const auto t0 = std::chrono::steady_clock::now();
    const double w = 2 * sa::kPi;
    const auto weights = sa::sawWeights(6);
    size_t sample = 0;
    for (double t = 0; t < total_ms; t += 10.0) {
      for (size_t i = 0; i < block.size(); ++i, ++sample) {
        const double ts = 1000.0 * static_cast<double>(sample) / rate - count_in;
        float v = 0.0f;
        if (ts >= 0 && ts < count * mpq) {
          const int k = static_cast<int>(ts / mpq);
          const double local = ts - k * mpq;
          if (local < mpq - 40) {
            const double f = sa::midiHz(seq[static_cast<size_t>(k)].first);
            const double env = std::min({1.0, local / 4.0, (mpq - 40 - local) / 4.0});
            double x = 0;
            for (size_t h = 0; h < weights.size(); ++h) x += weights[h] * std::sin(w * f * (h + 1) * local / 1000.0);
            v = static_cast<float>(0.3 * env * x);
          }
        }
        block[i] = v;
      }
      frames.clear();
      events.clear();
      det.process(block, -1, frames, events);
      const double now = 1000.0 * static_cast<double>(sample) / rate;
      const double musical = now - count_in;
      ev.clock().add(now, std::max(0.0, musical) / mpq, musical < 0 ? np::ClockState::kCountIn : np::ClockState::kRunning);
      ev.addFrames(frames);
      ev.addNotes(events);
      ev.setOpenNote(det.openNote());
      ev.update(now);
      upd.push_back(ev.lastUpdateMs());
      if (std::isnan(rss_1min) && now > 60000) rss_1min = rssMb();
    }
    events.clear();
    det.flush(events);
    ev.addNotes(events);
    ev.setOpenNote(std::nullopt);
    ev.finish(total_ms);
    const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    const auto sum = ev.summary();
    const double rss1 = rssMb();
    std::printf("| notes | pitch correct | on time | overall | update p95 / max (ms) | RSS start / 1 min / end (MB) | wall time |\n");
    std::printf("|---|---|---|---|---|---|---|\n");
    std::printf("| %d | %.2f %% | %d | %.2f | %.3f / %.3f | %.1f / %.1f / %.1f | %.1f s (%.0fx real time) |\n",
                sum.expected_notes, 100.0 * sum.correct / std::max(1, sum.expected_notes), sum.on_time, sum.overall,
                percentile(upd, 0.95), *std::max_element(upd.begin(), upd.end()), rss0, rss_1min, rss1, wall,
                total_ms / 1000.0 / wall);
    json << "  \"long_session\": {\"minutes\": " << long_minutes << ", \"notes\": " << sum.expected_notes
         << ", \"correct\": " << sum.correct << ", \"on_time\": " << sum.on_time << ", \"overall\": " << sum.overall
         << ", \"update_p95_ms\": " << percentile(upd, 0.95)
         << ", \"update_max_ms\": " << *std::max_element(upd.begin(), upd.end()) << ", \"rss_start_mb\": " << rss0
         << ", \"rss_1min_mb\": " << rss_1min << ", \"rss_end_mb\": " << rss1 << ", \"wall_s\": " << wall << "},\n";
  }
  const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - wall0).count();
  json << "  \"takes_per_condition\": " << takes << ",\n  \"wall_seconds\": " << wall << "\n}\n";
  std::printf("\nTotal wall time %.1f s\n", wall);
  if (!json_path.empty()) {
    std::ofstream out(json_path);
    std::string text = json.str();
    // JSON has no NaN.
    for (size_t at; (at = text.find("nan")) != std::string::npos;) text.replace(at, 3, "null");
    out << text;
  }
  return 0;
}
