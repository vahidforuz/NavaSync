// Step 24: performance evaluation with injected, synthetic detections (no
// audio, no microphone). A "performance" lists the notes the musician plays
// (pitch, onset, offset, cents, confidence); the harness turns it into the
// detector's output as it would arrive live (frames every hop, note events
// after the release delay, the open note while sounding), drives the score
// clock like the metronome (count-in, running, pauses), and updates the
// evaluator every 10 ms.

#include <gtest/gtest.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

#include "navasync/audio/music_math.hpp"
#include "navasync/practice/performance_evaluator.hpp"

namespace na = navasync::audio;
namespace np = navasync::practice;

namespace {

constexpr double kHopMs = 10.667;

struct Played {
  int midi;
  double onset_ms;   // musical time (ms since the downbeat of the first evaluated measure)
  double offset_ms;
  double cents = 0.0;
  double confidence = 0.95;
  double vibrato_cents = 0.0;
  bool reattack = false;
  // Octave evidence of the frames (see PitchCandidate).
  double lower_conf = -1.0, upper_conf = -1.0;
};

/// 4/4 at `bpm`, notes given as (midi or −1 for a rest, duration in quarters).
struct Score {
  std::vector<np::ExpectedNote> notes;
  std::vector<np::TimelineMeasure> measures;
  double mpq = 500.0;
};

Score score(double bpm, const std::vector<std::pair<int, double>>& seq, double start_q = 0.0) {
  Score s;
  s.mpq = 60000.0 / bpm;
  double q = start_q;
  for (size_t k = 0; k < seq.size(); ++k) {
    np::ExpectedNote e;
    e.key = "0|n" + std::to_string(k);
    e.rest = seq[k].first < 0;
    e.midi = seq[k].first;
    e.onset_q = q;
    e.duration_q = seq[k].second;
    e.measure = static_cast<int>(std::floor(q / 4.0)) + 1;
    e.measure_index = e.measure - 1;
    s.notes.push_back(e);
    q += seq[k].second;
  }
  for (size_t k = 0; k + 1 < s.notes.size(); ++k) {
    auto& a = s.notes[k];
    const auto& b = s.notes[k + 1];
    a.tie_or_repeat_ambiguous = !a.rest && !b.rest && a.midi == b.midi;
  }
  const int first = static_cast<int>(std::floor(start_q / 4.0));
  const int last = static_cast<int>(std::ceil(q / 4.0));
  for (int m = first; m < std::max(last, first + 1); ++m) {
    s.measures.push_back({m + 1, 4.0 * m, 4.0, s.mpq, 1.0});
  }
  return s;
}

/// Every criterion graded: what the step 24 tests below were written for (the
/// default leaves durations out, see the PracticeCriteria tests).
np::PracticeConfig allCriteria() {
  np::PracticeConfig c;
  c.criteria = {true, true, true};
  return c;
}

struct Pause {
  double at_ms;      // musical time at which the clock pauses
  double length_ms;  // wall time paused
};

struct Session {
  np::PerformanceEvaluator ev;
  double now = 0.0;
};

/// Runs a guided session: a count-in of `count_in_ms` (clock at `start_q`,
/// not running), then the clock runs at the score tempo; `pauses` stop it.
/// `latency_ms` delays everything the detector reports (stream times are
/// physical; the delivery is late). Played times are musical (relative to
/// the downbeat of `start_q`).
np::PerformanceEvaluator run(const Score& s, const std::vector<Played>& played,
                             np::PracticeConfig cfg = allCriteria(), double start_q = 0.0, std::vector<Pause> pauses = {}, double count_in_ms = 1000.0,
                             double extra_ms = 1500.0, std::vector<std::pair<double, double>> loss = {}) {
  np::PerformanceEvaluator ev(s.notes, s.measures, cfg);
  double end_q = start_q;
  for (const auto& e : s.notes) end_q = std::max(end_q, e.onset_q + e.duration_q);
  // Musical ms → stream ms (count-in and pauses shift it).
  auto toStream = [&](double musical) {
    double t = count_in_ms + musical;
    for (const auto& p : pauses) {
      if (musical >= p.at_ms) t += p.length_ms;
    }
    return t;
  };
  double paused_total = 0.0;
  for (const auto& p : pauses) paused_total += p.length_ms;
  const double session_end = count_in_ms + (end_q - start_q) * s.mpq + paused_total + extra_ms;
  // Frames of all played notes, in stream time.
  std::vector<na::PitchFrame> frames;
  int64_t index = 0;
  for (double t = 0.0; t < session_end; t += kHopMs) {
    na::PitchFrame f;
    f.index = index++;
    f.timestamp_ms = t;
    f.status = na::FrameStatus::kSilence;
    f.level_db = -80.0;
    f.noise_floor_db = -85.0;
    for (const auto& p : played) {
      const double on = toStream(p.onset_ms), off = toStream(p.offset_ms);
      if (t >= on && t < off) {
        const double vib = p.vibrato_cents * std::sin(2.0 * 3.14159265 * 5.5 * (t - on) / 1000.0);
        f.voiced = true;
        f.status = p.confidence >= 0.8 ? na::FrameStatus::kStable : na::FrameStatus::kLowConfidence;
        f.voiced = p.confidence >= 0.8;
        f.frequency_hz = na::midiToFrequency(p.midi + (p.cents + vib) / 100.0);
        f.raw_frequency_hz = f.frequency_hz;
        f.midi = p.midi;
        f.confidence = p.confidence;
        f.level_db = -20.0;
        f.lower_octave_confidence = p.lower_conf;
        f.upper_octave_confidence = p.upper_conf;
      }
    }
    frames.push_back(f);
  }
  // Note events as the tracker reports them (only confident notes).
  struct Ev {
    na::NoteEvent n;
    double close_at, open_from;
  };
  std::vector<Ev> notes;
  int64_t id = 0;
  // The tracker numbers notes in time order.
  std::vector<Played> by_time = played;
  std::sort(by_time.begin(), by_time.end(), [](const Played& a, const Played& b) { return a.onset_ms < b.onset_ms; });
  for (const auto& p : by_time) {
    if (p.confidence < 0.5) continue;
    Ev e;
    e.n.id = ++id;
    e.n.midi = p.midi;
    e.n.octave = na::midiOctave(p.midi);
    e.n.note_name = na::midiNoteName(p.midi);
    e.n.onset_ms = toStream(p.onset_ms);
    e.n.offset_ms = toStream(p.offset_ms);
    e.n.duration_ms = e.n.offset_ms - e.n.onset_ms;
    e.n.average_frequency_hz = na::midiToFrequency(p.midi + p.cents / 100.0);
    e.n.average_confidence = p.confidence;
    e.n.average_cents = p.cents;
    e.n.frame_count = static_cast<int>(e.n.duration_ms / kHopMs);
    e.n.reattack = p.reattack;
    e.close_at = e.n.offset_ms + 75.0;  // release delay
    e.open_from = e.n.onset_ms + 50.0;  // minimum note length
    notes.push_back(e);
  }
  // The tracker hands over at a legato change: the old note completes when
  // the next one opens (if that is before its release would have ended it).
  {
    std::vector<Ev*> by_onset;
    for (auto& e : notes) by_onset.push_back(&e);
    std::sort(by_onset.begin(), by_onset.end(), [](const Ev* a, const Ev* b) { return a->n.onset_ms < b->n.onset_ms; });
    for (size_t k = 0; k + 1 < by_onset.size(); ++k) {
      by_onset[k]->close_at = std::min(by_onset[k]->close_at, std::max(by_onset[k + 1]->open_from, by_onset[k]->n.offset_ms));
    }
  }
  std::sort(notes.begin(), notes.end(), [](const Ev& a, const Ev& b) { return a.close_at < b.close_at; });
  size_t next_frame = 0, next_note = 0;
  for (double now = 0.0; now < session_end; now += 10.0) {
    // Clock sample (the metronome's audible position).
    double musical = now - count_in_ms;
    np::ClockState state = np::ClockState::kRunning;
    if (musical < 0) state = np::ClockState::kCountIn;
    for (const auto& p : pauses) {
      const double begin = count_in_ms + p.at_ms;
      double shift = 0.0;
      for (const auto& o : pauses) {
        if (o.at_ms < p.at_ms) shift += o.length_ms;
      }
      if (now >= begin + shift && now < begin + shift + p.length_ms) state = np::ClockState::kPaused;
    }
    for (const auto& p : pauses) {
      if (musical >= p.at_ms) musical -= std::min(p.length_ms, musical - p.at_ms);
    }
    const double q = start_q + std::max(0.0, musical) / s.mpq;
    ev.clock().add(now, std::min(q, end_q + 4.0), state);
    std::vector<na::PitchFrame> batch;
    while (next_frame < frames.size() && frames[next_frame].timestamp_ms + 21.0 <= now) batch.push_back(frames[next_frame++]);
    ev.addFrames(batch);
    std::vector<na::NoteEvent> done;
    while (next_note < notes.size() && notes[next_note].close_at <= now) done.push_back(notes[next_note++].n);
    ev.addNotes(done);
    std::optional<na::NoteEvent> open;
    for (const auto& e : notes) {
      if (now >= e.open_from && now < e.close_at && e.n.onset_ms <= now) {
        open = e.n;
        open->open = true;
        open->offset_ms = std::min(e.n.offset_ms, now);
      }
    }
    ev.setOpenNote(open);
    for (const auto& [a, b] : loss) {
      if (now >= a && now < a + 10.0) ev.markSignalLoss(a, b);  // reported when it begins
    }
    ev.update(now);
  }
  ev.finish(session_end);
  if (std::getenv("PRACTICE_DEBUG")) {
    for (const auto& r : ev.results()) {
      std::printf("%d pitch=%s timing=%s err=%.1f det=%lld dur=%s reason=%s\n", r.index, np::pitchVerdictKey(r.pitch),
                  np::timingVerdictKey(r.timing), r.timing_error_ms, static_cast<long long>(r.detected_id),
                  np::durationVerdictKey(r.duration), r.reason.c_str());
    }
    for (const auto& x : ev.extras()) std::printf("extra %lld midi %d q %.2f\n", static_cast<long long>(x.detected_id), x.midi, x.onset_q);
  }
  return ev;
}

/// Plays the score exactly (legato gap of 30 ms between notes).
std::vector<Played> perfect(const Score& s, double gap_ms = 30.0) {
  std::vector<Played> p;
  for (const auto& e : s.notes) {
    if (e.rest) continue;
    const double on = (e.onset_q - s.notes.front().onset_q) * s.mpq;
    p.push_back({e.midi, on, on + e.duration_q * s.mpq - gap_ms});
  }
  return p;
}

const np::NoteResult& result(const np::PerformanceEvaluator& ev, size_t i) { return ev.results().at(i); }

// C D E F | G A B C  quarters at 60 BPM
Score scale(double bpm = 60.0) {
  return score(bpm, {{60, 1}, {62, 1}, {64, 1}, {65, 1}, {67, 1}, {69, 1}, {71, 1}, {72, 1}});
}

}  // namespace

// --- configuration and clock -----------------------------------------------------------

TEST(PracticeConfig, DefaultsAreValidAndLimitsChecked) {
  np::PracticeConfig c;
  EXPECT_EQ(c.validate(), "");
  c.reference_a4 = 300;
  c.timing_tolerance_beats = 0;
  c.weight_pitch = c.weight_rhythm = c.weight_intonation = c.weight_duration = 0;
  const auto why = c.validate();
  EXPECT_NE(why.find("reference A4"), std::string::npos);
  EXPECT_NE(why.find("timing tolerance"), std::string::npos);
  EXPECT_NE(why.find("weight"), std::string::npos);
  const auto s = scale();
  EXPECT_THROW(np::PerformanceEvaluator(s.notes, s.measures, c), std::invalid_argument);
  auto unsorted = s.notes;
  std::swap(unsorted[0], unsorted[1]);
  EXPECT_THROW(np::PerformanceEvaluator(unsorted, s.measures, {}), std::invalid_argument);
  EXPECT_THROW(np::PerformanceEvaluator(s.notes, {}, {}), std::invalid_argument);  // Guided needs measures
}

TEST(PracticeClock, InterpolatesSkipsCountInAndPauses) {
  np::ScoreClock c;
  EXPECT_FALSE(c.quartersAt(0).has_value());
  c.add(0, 0, np::ClockState::kCountIn);
  c.add(1000, 0, np::ClockState::kRunning);
  for (int t = 1010; t <= 3000; t += 10) c.add(t, (t - 1000) / 500.0, np::ClockState::kRunning);
  c.add(3010, 4.0, np::ClockState::kPaused);
  c.add(5000, 4.0, np::ClockState::kPaused);
  c.add(5010, 4.0, np::ClockState::kRunning);
  c.add(6010, 6.0, np::ClockState::kRunning);
  EXPECT_FALSE(c.quartersAt(500).has_value());  // count-in
  EXPECT_NEAR(*c.quartersAt(2000), 2.0, 1e-9);
  EXPECT_FALSE(c.quartersAt(4000).has_value());  // paused
  EXPECT_NEAR(*c.quartersAt(5510), 5.0, 1e-9);
  EXPECT_NEAR(*c.quartersAt(6060), 6.1, 1e-9);   // extrapolated
  EXPECT_NEAR(*c.quartersAt(6510), 6.2, 1e-9);   // ... at most 100 ms ahead
  EXPECT_NEAR(*c.timeAt(2.0), 2000.0, 1e-6);
  EXPECT_NEAR(*c.timeAt(5.0), 5510.0, 1e-6);
  EXPECT_NEAR(*c.timeAt(8.0), 7010.0, 1e-6);
  EXPECT_FALSE(c.timeAt(-1.0).has_value());
}

// A clock source that catches up (several blocks rendered back to back) must
// not make the position jump when extrapolated: one absurd position would
// finalise every remaining note as missed.
TEST(PracticeClock, BurstsDoNotDistortExtrapolation) {
  np::ScoreClock c;
  c.add(0, 0, np::ClockState::kRunning);
  double t = 0.0, q = 0.0;
  for (int k = 0; k < 60; ++k) {  // 5.33 ms per block at 120 bpm
    t += 5.333;
    q += 5.333 / 500.0;
    c.add(t, q, np::ClockState::kRunning);
  }
  // Late wake-up: a stale sample, then two blocks within 20 µs.
  t += 40.0;
  q += 5.333 / 500.0;
  c.add(t, q, np::ClockState::kRunning);
  c.add(t + 0.01, q + 5.333 / 500.0, np::ClockState::kRunning);
  c.add(t + 0.02, q + 2 * 5.333 / 500.0, np::ClockState::kRunning);
  const double newest = q + 2 * 5.333 / 500.0;
  const auto ahead = c.quartersAt(t + 10.0);
  ASSERT_TRUE(ahead.has_value());
  EXPECT_GE(*ahead, newest);
  EXPECT_LT(*ahead, newest + 0.05);  // ~ 10 ms at a sane rate, not seconds
  const auto when = c.timeAt(newest + 0.5);
  ASSERT_TRUE(when.has_value());
  EXPECT_GT(*when, t + 100.0);  // half a beat ahead is still ~250 ms away
}

// --- pitch ----------------------------------------------------------------------------

TEST(PracticeEvaluation, PerfectPerformanceScoresHundred) {
  const auto s = scale();
  const auto ev = run(s, perfect(s));
  for (size_t i = 0; i < s.notes.size(); ++i) {
    const auto& r = result(ev, i);
    EXPECT_TRUE(r.final) << i;
    EXPECT_EQ(r.pitch, np::PitchVerdict::kCorrect) << i;
    EXPECT_EQ(r.timing, np::TimingVerdict::kOnTime) << i;
    EXPECT_EQ(r.intonation, np::IntonationVerdict::kExcellent) << i;
    EXPECT_EQ(r.duration, np::DurationVerdict::kCorrect) << i;
    EXPECT_NEAR(r.timing_error_ms, 0.0, 1.0);
  }
  const auto sum = ev.summary();
  EXPECT_FALSE(sum.insufficient_data);
  EXPECT_EQ(sum.correct, 8);
  EXPECT_EQ(sum.extra_notes, 0);
  EXPECT_NEAR(sum.overall, 100.0, 1e-9);
  EXPECT_NEAR(sum.coverage, 1.0, 1e-9);
  EXPECT_EQ(sum.weight_note, "");
}

TEST(PracticeEvaluation, WrongNoteOctaveErrorAndNoCorrectionTowardsExpected) {
  const auto s = scale();
  auto p = perfect(s);
  p[2].midi = 65;  // E expected, F played: incorrect (never "corrected" to E)
  p[4].midi = 79;  // G4 expected, G5 played: octave error
  const auto ev = run(s, p);
  EXPECT_EQ(result(ev, 2).pitch, np::PitchVerdict::kWrongNote);
  EXPECT_EQ(result(ev, 2).detected_midi, 65);
  EXPECT_EQ(result(ev, 2).intonation, np::IntonationVerdict::kNotEvaluated);
  EXPECT_EQ(result(ev, 2).timing, np::TimingVerdict::kOnTime);  // its attack is still timed
  EXPECT_EQ(result(ev, 4).pitch, np::PitchVerdict::kOctaveError);
  EXPECT_FALSE(result(ev, 4).context_corrected);  // no acoustic evidence
  const auto sum = ev.summary();
  EXPECT_EQ(sum.wrong, 1);
  EXPECT_EQ(sum.octave_errors, 1);
  EXPECT_NEAR(sum.pitch.percent, 75.0, 1e-9);
  EXPECT_EQ(sum.extra_notes, 0);
  EXPECT_EQ(sum.missed, 0);
}

TEST(PracticeEvaluation, IntonationClassesAndVibrato) {
  const auto s = scale();
  auto p = perfect(s);
  p[0].cents = 4;     // excellent
  p[1].cents = -15;   // good
  p[2].cents = 28;    // needs improvement
  p[3].cents = -42;   // poor
  p[4].vibrato_cents = 30;  // ±30 cents vibrato around the right pitch: no penalty
  const auto ev = run(s, p);
  EXPECT_EQ(result(ev, 0).intonation, np::IntonationVerdict::kExcellent);
  EXPECT_EQ(result(ev, 1).intonation, np::IntonationVerdict::kGood);
  EXPECT_NEAR(result(ev, 1).cents, -15.0, 1.0);
  EXPECT_EQ(result(ev, 2).intonation, np::IntonationVerdict::kFair);
  EXPECT_EQ(result(ev, 3).intonation, np::IntonationVerdict::kPoor);
  EXPECT_EQ(result(ev, 3).pitch, np::PitchVerdict::kCorrect);
  EXPECT_LE(std::fabs(result(ev, 4).cents), 6.0);
  EXPECT_GT(result(ev, 4).cents_spread, 10.0);
  EXPECT_EQ(result(ev, 4).intonation, np::IntonationVerdict::kExcellent);
  const auto sum = ev.summary();
  EXPECT_EQ(sum.intonation.measured, 8);
  EXPECT_EQ(sum.intonation.good, 6);  // |cents| ≤ 20
}

// --- timing ---------------------------------------------------------------------------

TEST(PracticeEvaluation, EarlyLateAndSignificantlyOffAttacks) {
  const auto s = scale();  // 60 BPM: beat 1000 ms, tolerance clamp(150, 40, 140) = 140 ms
  auto p = perfect(s);
  auto shift = [&](size_t k, double ms) {
    p[k].onset_ms += ms;
    if (k > 0 && ms < 0) p[k - 1].offset_ms = std::min(p[k - 1].offset_ms, p[k].onset_ms - 20);
  };
  shift(1, -100);  // on time (within 140)
  shift(2, -250);  // early
  shift(3, 220);   // late
  shift(5, 500);   // significantly late (> 350)
  shift(7, -450);  // significantly early
  const auto ev = run(s, p);
  EXPECT_EQ(result(ev, 1).timing, np::TimingVerdict::kOnTime);
  EXPECT_EQ(result(ev, 2).timing, np::TimingVerdict::kEarly);
  EXPECT_NEAR(result(ev, 2).timing_error_ms, -250, 2);
  EXPECT_EQ(result(ev, 3).timing, np::TimingVerdict::kLate);
  EXPECT_EQ(result(ev, 5).timing, np::TimingVerdict::kVeryLate);
  EXPECT_EQ(result(ev, 7).timing, np::TimingVerdict::kVeryEarly);
  for (size_t i = 0; i < 8; ++i) EXPECT_EQ(result(ev, i).pitch, np::PitchVerdict::kCorrect) << i;
  EXPECT_NEAR(ev.summary().rhythm.percent, 100.0 * 4 / 8, 1e-9);
}

TEST(PracticeEvaluation, ToleranceAdaptsToTempo) {
  // The same 100 ms error: late at 180 BPM (beat 333 ms → tolerance 50 ms),
  // on time at 60 BPM (tolerance 140 ms).
  for (double bpm : {60.0, 180.0}) {
    const auto s = scale(bpm);
    auto p = perfect(s, 20);
    p[3].onset_ms += 100;
    const auto ev = run(s, p);
    EXPECT_EQ(result(ev, 3).timing, bpm == 60 ? np::TimingVerdict::kOnTime : np::TimingVerdict::kLate) << bpm;
  }
}

TEST(PracticeEvaluation, LatencyCompensationRemovesConstantDelay) {
  const auto s = scale();
  auto p = perfect(s);
  for (auto& n : p) {
    n.onset_ms += 180;  // the detection system reports everything 180 ms late
    n.offset_ms += 180;
  }
  const auto late = run(s, p);
  EXPECT_EQ(result(late, 4).timing, np::TimingVerdict::kLate);
  np::PracticeConfig c;
  c.latency_compensation_ms = 180;
  const auto ok = run(s, p, c);
  for (size_t i = 0; i < 8; ++i) EXPECT_EQ(result(ok, i).timing, np::TimingVerdict::kOnTime) << i;
}

// --- duration ---------------------------------------------------------------------------

TEST(PracticeEvaluation, ShortAndLongNotes) {
  const auto s = score(60, {{60, 2}, {62, 2}, {64, 2}, {-1, 2}});
  std::vector<Played> p = {
      {60, 0, 1950},      // correct (2000 ms)
      {62, 2000, 2900},   // too short (−55 %)
      {64, 4000, 7200},   // too long (+60 %, over the rest)
  };
  const auto ev = run(s, p);
  EXPECT_EQ(result(ev, 0).duration, np::DurationVerdict::kCorrect);
  EXPECT_EQ(result(ev, 1).duration, np::DurationVerdict::kTooShort);
  EXPECT_NEAR(result(ev, 1).duration_error, -0.55, 0.02);
  EXPECT_EQ(result(ev, 2).duration, np::DurationVerdict::kTooLong);
  EXPECT_EQ(ev.summary().extra_notes, 0);
  np::PracticeConfig off;
  off.criteria.duration = false;
  const auto ev2 = run(s, p, off);
  EXPECT_EQ(result(ev2, 1).duration, np::DurationVerdict::kNotEvaluated);
  EXPECT_FALSE(ev2.summary().duration.available);
}

// --- missed, extra, repeated -------------------------------------------------------------

TEST(PracticeEvaluation, MissedAndExtraNotes) {
  const auto s = score(60, {{60, 1}, {62, 1}, {64, 1}, {-1, 1}, {67, 1}, {69, 1}});
  auto p = perfect(s);
  p.erase(p.begin() + 1);              // D missed (silence)
  p.push_back({71, 3050, 3700});       // extra B over the rest
  p[2].offset_ms = 4400;               // G shortened ...
  p.push_back({76, 4500, 4800});       // ... and an extra E5 between G and A
  std::sort(p.begin(), p.end(), [](const Played& a, const Played& b) { return a.onset_ms < b.onset_ms; });
  p[1].offset_ms = 2950;  // keep the E apart from the extra
  const auto ev = run(s, p);
  EXPECT_EQ(result(ev, 1).pitch, np::PitchVerdict::kMissed);
  EXPECT_EQ(result(ev, 1).timing, np::TimingVerdict::kNotEvaluated);
  EXPECT_EQ(result(ev, 0).pitch, np::PitchVerdict::kCorrect);
  EXPECT_EQ(result(ev, 2).pitch, np::PitchVerdict::kCorrect);
  EXPECT_EQ(result(ev, 4).pitch, np::PitchVerdict::kCorrect);
  EXPECT_EQ(result(ev, 5).pitch, np::PitchVerdict::kCorrect);
  ASSERT_EQ(ev.extras().size(), 2u);
  EXPECT_EQ(ev.extras()[0].midi, 71);
  EXPECT_TRUE(ev.extras()[0].during_rest);
  EXPECT_EQ(ev.extras()[0].measure, 1);
  EXPECT_EQ(ev.extras()[1].midi, 76);
  EXPECT_FALSE(ev.extras()[1].during_rest);
  const auto sum = ev.summary();
  EXPECT_EQ(sum.missed, 1);
  EXPECT_EQ(sum.extra_notes, 2);
  EXPECT_GT(sum.extra_penalty, 0.0);
  EXPECT_LE(sum.extra_penalty, 15.0);
}

TEST(PracticeEvaluation, OneDetectionNeverSatisfiesTwoNotes) {
  // C C C C (repeated quarters, ties unknown): one long note held for all four.
  const auto s = score(60, {{60, 1}, {60, 1}, {60, 1}, {60, 1}, {62, 1}});
  std::vector<Played> p = {{60, 0, 3970}, {62, 4000, 4950}};
  const auto ev = run(s, p);
  EXPECT_EQ(result(ev, 0).pitch, np::PitchVerdict::kCorrect);
  for (size_t i = 1; i < 4; ++i) {
    // Tie or repetition is not distinguishable: uncertain, never a second match.
    EXPECT_EQ(result(ev, i).pitch, np::PitchVerdict::kUncertain) << i;
    EXPECT_EQ(result(ev, i).detected_id, -1) << i;
  }
  EXPECT_EQ(result(ev, 0).duration, np::DurationVerdict::kUncertain);
  EXPECT_EQ(result(ev, 4).pitch, np::PitchVerdict::kCorrect);
}

TEST(PracticeEvaluation, RepeatedAttacksMatchEachNote) {
  const auto s = score(60, {{60, 1}, {60, 1}, {60, 1}, {62, 1}});
  std::vector<Played> p = {{60, 0, 900}, {60, 1000, 1900, 0, 0.95, 0, true}, {60, 2000, 2900, 0, 0.95, 0, true},
                           {62, 3000, 3900}};
  const auto ev = run(s, p);
  for (size_t i = 0; i < 4; ++i) {
    EXPECT_EQ(result(ev, i).pitch, np::PitchVerdict::kCorrect) << i;
    EXPECT_EQ(result(ev, i).timing, np::TimingVerdict::kOnTime) << i;
  }
  EXPECT_NE(result(ev, 0).detected_id, result(ev, 1).detected_id);
  EXPECT_NE(result(ev, 1).detected_id, result(ev, 2).detected_id);
}

TEST(PracticeEvaluation, SilenceGivesMissedNotesAndNoScoreLie) {
  const auto s = scale();
  const auto ev = run(s, {});
  for (size_t i = 0; i < 8; ++i) EXPECT_EQ(result(ev, i).pitch, np::PitchVerdict::kMissed) << i;
  const auto sum = ev.summary();
  EXPECT_EQ(sum.missed, 8);
  EXPECT_FALSE(sum.insufficient_data);  // silence is a (bad) measured performance
  EXPECT_NEAR(sum.pitch.percent, 0.0, 1e-9);
  EXPECT_FALSE(sum.rhythm.available);   // no attacks to time: unavailable, not zero
  EXPECT_FALSE(sum.intonation.available);
  EXPECT_NE(sum.weight_note.find("rhythm unavailable"), std::string::npos);
  EXPECT_NEAR(sum.overall, 0.0, 1e-9);
}

TEST(PracticeEvaluation, LowConfidenceSoundIsUncertainNotMissed) {
  const auto s = scale();
  auto p = perfect(s);
  p[3].confidence = 0.4;  // something sounds, but without a reliable pitch
  const auto ev = run(s, p);
  EXPECT_EQ(result(ev, 3).pitch, np::PitchVerdict::kUncertain);
  EXPECT_EQ(result(ev, 3).reason, "sound detected but no reliable pitch");
  EXPECT_EQ(ev.summary().uncertain, 1);
  EXPECT_EQ(ev.summary().missed, 0);
}

TEST(PracticeEvaluation, MicrophoneInterruptionIsUncertain) {
  const auto s = scale();
  auto p = perfect(s);
  p.erase(p.begin() + 5, p.begin() + 7);  // A and B lost
  // Loss in stream time: count-in 1000 + 5000..7000.
  const auto ev = run(s, p, {}, 0.0, {}, 1000.0, 1500.0, {{5950.0, 8000.0}});
  EXPECT_EQ(result(ev, 5).pitch, np::PitchVerdict::kUncertain);
  EXPECT_EQ(result(ev, 5).reason, "microphone signal lost");
  EXPECT_EQ(result(ev, 6).pitch, np::PitchVerdict::kUncertain);
}

// --- score reliability, partial scores -------------------------------------------------

TEST(PracticeEvaluation, UnreliableScoreNotesAreNeverPenalised) {
  auto s = scale();
  s.notes[2].evaluable = false;
  s.notes[2].exclusion = "pitch unknown (OMR)";
  s.notes[5].evaluable = false;
  s.notes[5].midi = -1;
  s.notes[5].exclusion = "pitch unknown (OMR)";
  auto p = perfect(s);
  p[2].midi = 66;  // whatever is played there is not judged
  p[5].midi = 70;
  const auto ev = run(s, p);
  EXPECT_EQ(result(ev, 2).pitch, np::PitchVerdict::kNotEvaluated);
  EXPECT_EQ(result(ev, 2).reason, "pitch unknown (OMR)");
  EXPECT_EQ(result(ev, 5).pitch, np::PitchVerdict::kNotEvaluated);
  const auto sum = ev.summary();
  EXPECT_EQ(sum.extra_notes, 0);  // the played notes were absorbed, not extra
  EXPECT_EQ(sum.excluded, 2);
  EXPECT_NEAR(sum.pitch.percent, 100.0, 1e-9);
  EXPECT_NEAR(sum.coverage, 6.0 / 8.0, 1e-9);
}

TEST(PracticeEvaluation, PartialRangeStartsAtTheSelectedMeasure) {
  // Measures 2-3 only (q 4..12): the clock starts at q = 4 after the count-in.
  const auto full = score(90, {{60, 1}, {62, 1}, {64, 1}, {65, 1}, {67, 2}, {69, 2}, {71, 2}, {72, 2}});
  Score s = full;
  s.notes.erase(s.notes.begin(), s.notes.begin() + 4);
  s.measures.erase(s.measures.begin());
  const auto p = perfect(s);
  const auto ev = run(s, p, {}, 4.0);
  for (size_t i = 0; i < s.notes.size(); ++i) {
    EXPECT_EQ(result(ev, i).pitch, np::PitchVerdict::kCorrect) << i;
    EXPECT_EQ(result(ev, i).timing, np::TimingVerdict::kOnTime) << i;
  }
  EXPECT_EQ(ev.summary().measures.front().number, 2);
}

TEST(PracticeEvaluation, InsufficientDataInsteadOfAMisleadingScore) {
  auto s = score(60, {{60, 1}, {62, 1}, {64, 1}, {65, 1}, {67, 1}, {69, 1}});
  for (size_t i = 1; i < s.notes.size(); ++i) {
    s.notes[i].evaluable = false;
    s.notes[i].exclusion = "unverified OMR";
  }
  const auto ev = run(s, perfect(s));
  const auto sum = ev.summary();
  EXPECT_TRUE(sum.insufficient_data);
  EXPECT_EQ(sum.overall, 0.0);
  EXPECT_EQ(sum.evaluated_notes, 1);
}

// --- session behaviour ------------------------------------------------------------------

TEST(PracticeEvaluation, PauseAndResumeKeepTheTimeline) {
  const auto s = scale();
  auto p = perfect(s);
  // Pause 3 s after the 4th beat ends; a note played during the pause is ignored.
  const auto ev = run(s, p, {}, 0.0, {{4000.0, 3000.0}});
  for (size_t i = 0; i < 8; ++i) {
    EXPECT_EQ(result(ev, i).pitch, np::PitchVerdict::kCorrect) << i;
    EXPECT_EQ(result(ev, i).timing, np::TimingVerdict::kOnTime) << i;
  }
  EXPECT_EQ(ev.summary().extra_notes, 0);
}

TEST(PracticeEvaluation, NotesDuringCountInAreIgnoredButAnEarlyFirstNoteCounts) {
  const auto s = scale();
  auto p = perfect(s);
  p.insert(p.begin(), Played{55, -800, -500});  // noodling during the count-in
  p[1].onset_ms = -60;                         // first note slightly early
  const auto ev = run(s, p);
  EXPECT_EQ(result(ev, 0).pitch, np::PitchVerdict::kCorrect);
  EXPECT_EQ(result(ev, 0).timing, np::TimingVerdict::kOnTime);
  EXPECT_NEAR(result(ev, 0).timing_error_ms, -60, 2);
  EXPECT_EQ(ev.summary().extra_notes, 0);
  EXPECT_GE(ev.ignoredDetections(), 1);
}

TEST(PracticeEvaluation, MetronomeClicksAreNotExtraNotes) {
  const auto s = score(60, {{60, 2}, {-1, 2}, {64, 2}, {-1, 2}});
  std::vector<Played> p = {{60, 0, 1950}, {84, 2005, 2060}, {84, 3002, 3055}, {64, 4000, 5950}, {84, 7003, 7060}};
  const auto ev = run(s, p);
  EXPECT_EQ(ev.summary().extra_notes, 0);
  EXPECT_EQ(ev.summary().ignored_clicks, 3);
  np::PracticeConfig c;
  c.reject_metronome_clicks = false;
  EXPECT_EQ(run(s, p, c).summary().extra_notes, 3);
}

TEST(PracticeEvaluation, ProvisionalResultsBecomeFinal) {
  const auto s = scale();
  auto p = perfect(s);
  np::PerformanceEvaluator ev(s.notes, s.measures, {});
  // Only the first note, half way: provisional correct, not final.
  for (double now = 0; now <= 1450; now += 10) {
    ev.clock().add(now, std::max(0.0, (now - 1000) / 500.0), now < 1000 ? np::ClockState::kCountIn : np::ClockState::kRunning);
    if (now >= 1050) {
      na::NoteEvent n;
      n.id = 1;
      n.midi = 60;
      n.onset_ms = 1000;
      n.offset_ms = now;
      n.average_confidence = 0.95;
      n.average_frequency_hz = 261.63;
      n.open = true;
      ev.setOpenNote(n);
    }
    ev.update(now);
  }
  EXPECT_EQ(result(ev, 0).pitch, np::PitchVerdict::kCorrect);
  EXPECT_FALSE(result(ev, 0).final);
  EXPECT_EQ(ev.currentIndex(), 0);
  EXPECT_EQ(result(ev, 1).pitch, np::PitchVerdict::kPending);
  const uint64_t rev = ev.revision();
  ev.update(1450);
  EXPECT_EQ(ev.revision(), rev);  // nothing new: no churn
}

TEST(PracticeEvaluation, ScoringWeightsAndBounds) {
  const auto s = scale();
  auto p = perfect(s);
  p[0].midi = 61;          // 7/8 pitch
  p[1].onset_ms += 300;    // 1 late (of 8 attacks)
  p[2].cents = 30;         // intonation: 6/7 correct-pitch notes in tune (C# excluded)
  const auto ev = run(s, p);
  const auto sum = ev.summary();
  EXPECT_NEAR(sum.pitch.percent, 87.5, 1e-9);
  EXPECT_NEAR(sum.rhythm.percent, 87.5, 1e-9);
  EXPECT_NEAR(sum.intonation.percent, 100.0 * 6 / 7, 1e-9);
  // Intonation is reported but has no weight by default.
  const double expected = (40 * sum.pitch.percent + 30 * sum.rhythm.percent + 10 * sum.duration.percent) / 80;
  EXPECT_NEAR(sum.overall, expected, 1e-9);
  EXPECT_TRUE(sum.intonation.available);
  EXPECT_EQ(sum.intonation.effective_weight, 0.0);
  EXPECT_EQ(sum.weight_note, "");
  auto weighted = allCriteria();
  weighted.weight_intonation = 20;
  const auto sum3 = run(s, p, weighted).summary();
  EXPECT_NEAR(sum3.overall, 0.4 * sum3.pitch.percent + 0.3 * sum3.rhythm.percent + 0.2 * sum3.intonation.percent +
                                0.1 * sum3.duration.percent, 1e-9);
  EXPECT_GE(sum.overall, 0.0);
  EXPECT_LE(sum.overall, 100.0);
  // Many extra notes: the bounded penalty applies, the score stays ≥ 0.
  auto noisy = perfect(s);
  for (int k = 0; k < 8; ++k) noisy.push_back({90, 1000.0 * k + 500, 1000.0 * k + 700});
  for (auto& n : noisy) n.offset_ms = std::min(n.offset_ms, n.onset_ms + 450);
  const auto sum2 = run(s, noisy).summary();
  EXPECT_EQ(sum2.extra_notes, 8);
  EXPECT_NEAR(sum2.extra_penalty, 15.0, 1e-9);
  EXPECT_GE(sum2.overall, 0.0);
}

// --- score-aware detection --------------------------------------------------------------

namespace {
std::vector<na::PitchFrame> evidence(double conf, double lower, double upper, int n = 10) {
  std::vector<na::PitchFrame> v(static_cast<size_t>(n));
  for (auto& f : v) {
    f.voiced = true;
    f.confidence = conf;
    f.lower_octave_confidence = lower;
    f.upper_octave_confidence = upper;
  }
  return v;
}
}  // namespace

TEST(PracticeScoreAware, OnlyOctavesWithAcousticEvidence) {
  using E = np::PerformanceEvaluator;
  // Reported octave high; the residual at the reported period is several
  // times the one at the doubled period (odd harmonics of the lower note): resolved.
  EXPECT_EQ(E::resolveWithContext(72, 60, evidence(0.993, 0.999, 0.0)), 60);
  // A clean high note or noise: equal residuals at both periods: kept.
  EXPECT_EQ(E::resolveWithContext(72, 60, evidence(1.0, 0.9995, 0.0)), 72);
  EXPECT_EQ(E::resolveWithContext(72, 60, evidence(0.99, 0.99, 0.0)), 72);
  EXPECT_EQ(E::resolveWithContext(72, 60, evidence(0.90, 0.95, 0.0)), 72);  // lower period not periodic enough
  // Reported octave low (sub-harmonic), the higher period almost as periodic: resolved.
  EXPECT_EQ(E::resolveWithContext(48, 60, evidence(0.95, 0.96, 0.90)), 60);
  // A real low note (its odd harmonics break the higher period): kept.
  EXPECT_EQ(E::resolveWithContext(48, 60, evidence(0.95, 0.96, 0.40)), 48);
  // Never another pitch class, whatever the evidence.
  EXPECT_EQ(E::resolveWithContext(65, 67, evidence(0.86, 0.99, 0.99)), 65);
  EXPECT_EQ(E::resolveWithContext(61, 60, evidence(0.86, 0.99, 0.99)), 61);
  EXPECT_EQ(E::resolveWithContext(84, 60, evidence(0.86, 0.99, 0.99)), 84);  // two octaves
  // Too little evidence (fewer than 3 usable frames) or unknown: kept.
  EXPECT_EQ(E::resolveWithContext(72, 60, evidence(0.86, 0.97, 0.3, 2)), 72);
  EXPECT_EQ(E::resolveWithContext(72, 60, evidence(0.86, -1, -1)), 72);
}

TEST(PracticeScoreAware, KeepsRawDetectionAndCanBeDisabled) {
  const auto s = scale();
  auto p = perfect(s);
  p[4].midi = 79;  // detected G5 for G4 with ambiguous evidence
  p[4].confidence = 0.993;
  p[4].lower_conf = 0.999;
  p[4].upper_conf = 0.0;
  const auto ev = run(s, p);
  EXPECT_EQ(result(ev, 4).pitch, np::PitchVerdict::kCorrect);
  EXPECT_TRUE(result(ev, 4).context_corrected);
  EXPECT_EQ(result(ev, 4).raw_midi, 79);
  EXPECT_EQ(result(ev, 4).detected_midi, 67);
  EXPECT_EQ(ev.summary().context_corrections, 1);
  np::PracticeConfig c;
  c.score_aware = false;
  const auto ev2 = run(s, p, c);
  EXPECT_EQ(result(ev2, 4).pitch, np::PitchVerdict::kOctaveError);
  EXPECT_FALSE(result(ev2, 4).context_corrected);
}

// --- free practice (experimental) -------------------------------------------------------

namespace {
np::PerformanceEvaluator runFree(const Score& s, const std::vector<int>& played_midi, double ioi_ms = 700) {
  np::PracticeConfig c;
  c.mode = np::PracticeMode::kFree;
  np::PerformanceEvaluator ev(s.notes, s.measures, c);
  double t = 0;
  int64_t id = 0;
  for (int m : played_midi) {
    // Variable tempo and pauses: the evaluator must not care.
    const double dur = ioi_ms * (0.6 + 0.1 * (id % 5));
    na::NoteEvent n;
    n.id = ++id;
    n.midi = m;
    n.onset_ms = t;
    n.offset_ms = t + dur;
    n.average_confidence = 0.95;
    n.average_frequency_hz = na::midiToFrequency(m);
    std::vector<na::PitchFrame> frames;
    for (double f = t; f < t + dur; f += kHopMs) {
      na::PitchFrame pf;
      pf.timestamp_ms = f;
      pf.voiced = true;
      pf.status = na::FrameStatus::kStable;
      pf.frequency_hz = n.average_frequency_hz;
      pf.midi = m;
      pf.confidence = 0.95;
      frames.push_back(pf);
    }
    ev.addFrames(frames);
    ev.addNotes(std::vector<na::NoteEvent>{n});
    t += dur + (id % 3 == 0 ? 1500 : 100);
    ev.update(t);
  }
  ev.finish(t + 1000);
  return ev;
}
}  // namespace

TEST(PracticeFree, FollowsThePerformanceAndRecovers) {
  const auto s = scale();
  {
    const auto ev = runFree(s, {60, 62, 64, 65, 67, 69, 71, 72});
    for (size_t i = 0; i < 8; ++i) {
      EXPECT_EQ(result(ev, i).pitch, np::PitchVerdict::kCorrect) << i;
      EXPECT_EQ(result(ev, i).timing, np::TimingVerdict::kNotEvaluated) << i;  // no absolute rhythm
      EXPECT_EQ(result(ev, i).duration, np::DurationVerdict::kNotEvaluated) << i;
    }
    const auto sum = ev.summary();
    EXPECT_FALSE(sum.rhythm.available);
    EXPECT_NEAR(sum.overall, 100.0, 1e-9);
  }
  {
    // Wrong note (F# for F), a skipped note (A), an extra note (D5) – then back on track.
    const auto ev = runFree(s, {60, 62, 64, 66, 67, 74, 71, 72});
    EXPECT_EQ(result(ev, 3).pitch, np::PitchVerdict::kWrongNote);
    EXPECT_EQ(result(ev, 4).pitch, np::PitchVerdict::kCorrect);
    EXPECT_EQ(result(ev, 6).pitch, np::PitchVerdict::kCorrect);
    EXPECT_EQ(result(ev, 7).pitch, np::PitchVerdict::kCorrect);
    // A replaced by D5: one wrong note (A position), no drift afterwards.
    EXPECT_EQ(result(ev, 5).pitch, np::PitchVerdict::kWrongNote);
  }
  {
    const auto ev = runFree(s, {60, 62, 64, 65, 67, 71, 72});  // A skipped
    EXPECT_EQ(result(ev, 5).pitch, np::PitchVerdict::kMissed);
    EXPECT_EQ(result(ev, 6).pitch, np::PitchVerdict::kCorrect);
    EXPECT_EQ(result(ev, 7).pitch, np::PitchVerdict::kCorrect);
  }
  {
    const auto ev = runFree(s, {60, 62, 62, 64, 65, 67, 69, 71, 72});  // an extra D
    for (size_t i = 0; i < 8; ++i) EXPECT_EQ(result(ev, i).pitch, np::PitchVerdict::kCorrect) << i;
    EXPECT_EQ(ev.summary().extra_notes, 1);
  }
}

// --- Step 24 bug fix: one clock, no freeze, nothing silently dropped ----------------------

TEST(PracticeClock, MeasuresTheTempoItPlaysAndFollowsChanges) {
  np::ScoreClock clock;
  // 500 ms per quarter for 8 quarters, then 400 ms per quarter; samples every
  // ~5 ms with scheduling jitter (as the metronome worker records them).
  double t = 0.0, q = 0.0;
  for (int k = 0; q < 16.0; ++k) {
    const double jitter = (k % 7 - 3) * 0.4;
    clock.add(t + jitter, q, np::ClockState::kRunning);
    t += 5.0;
    q += 5.0 / (q < 8.0 ? 500.0 : 400.0);
  }
  ASSERT_TRUE(clock.msPerQuarterAt(2.0).has_value());
  EXPECT_NEAR(*clock.msPerQuarterAt(2.0), 500.0, 5.0);
  EXPECT_NEAR(*clock.msPerQuarterAt(12.0), 400.0, 4.0);
  EXPECT_NEAR(*clock.msPerQuarterAt(40.0), 400.0, 4.0) << "ahead of the clock: the newest tempo";
  np::ScoreClock idle;
  idle.add(0.0, 0.0, np::ClockState::kCountIn);
  EXPECT_FALSE(idle.msPerQuarterAt(0.0).has_value());
}

TEST(PracticeEvaluation, TheTempoPlayedIsFollowedNotThePlannedOne) {
  // The plan was built at 60 BPM; the metronome plays 90 BPM (a BPM change
  // made for the session): timing and durations follow the clock.
  auto s = scale(90.0);
  auto plan = s;
  for (auto& m : plan.measures) m.ms_per_quarter = 1000.0;
  // run() drives the clock and the performance with s.mpq (90 BPM) but the
  // evaluator receives the 60 BPM plan.
  Score mixed = plan;
  mixed.mpq = s.mpq;
  const auto ev = run(mixed, perfect(s));
  for (size_t i = 0; i < 8; ++i) {
    EXPECT_EQ(result(ev, i).pitch, np::PitchVerdict::kCorrect) << i;
    EXPECT_EQ(result(ev, i).timing, np::TimingVerdict::kOnTime) << i;
    EXPECT_NEAR(result(ev, i).expected_duration_ms, 666.7, 15.0) << i;
    EXPECT_EQ(result(ev, i).duration, np::DurationVerdict::kCorrect) << i << " " << result(ev, i).duration_error;
  }
}

TEST(PracticeEvaluation, ContinuingStallIsOneLossAndLateAudioIsNoExtraNote) {
  const auto s = scale();
  np::PerformanceEvaluator ev(s.notes, s.measures, {});
  // Clock running from t = 0 at 1000 ms per quarter.
  for (double t = 0.0; t <= 10'000.0; t += 10.0) {
    ev.clock().add(t, t / 1000.0, np::ClockState::kRunning);
    // No audio after 2500 ms: the live session reports a growing loss.
    if (t > 2750.0) ev.markSignalLoss(2500.0, t - 250.0);
    ev.update(t);
  }
  // Audio of the lost stretch arrives late (a note at 4000 ms): ignored.
  na::NoteEvent late;
  late.id = 1;
  late.midi = 65;
  late.onset_ms = 4000.0;
  late.offset_ms = 4800.0;
  late.duration_ms = 800.0;
  late.average_confidence = 0.95;
  ev.addNotes(std::vector<na::NoteEvent>{late});
  ev.finish(10'000.0);
  EXPECT_EQ(result(ev, 0).pitch, np::PitchVerdict::kMissed);
  EXPECT_EQ(result(ev, 1).pitch, np::PitchVerdict::kMissed);
  for (size_t i = 3; i < 8; ++i) {
    EXPECT_EQ(result(ev, i).pitch, np::PitchVerdict::kUncertain) << i;
    EXPECT_EQ(result(ev, i).reason, "microphone signal lost") << i;
  }
  EXPECT_TRUE(ev.extras().empty());
  const auto summary = ev.summary();
  EXPECT_EQ(summary.expected_notes, 8);
  EXPECT_EQ(summary.missed + summary.uncertain, 8) << "every note is reported";
}

TEST(PracticeEvaluation, ANoteStillSoundingAtTheEndIsJudgedNotMissed) {
  const auto s = scale();
  auto p = perfect(s);
  p.back().offset_ms += 5000.0;  // the last note is held past the end of the session
  const auto ev = run(s, p, allCriteria(), 0.0, {}, 1000.0, 150.0);
  EXPECT_EQ(result(ev, 7).pitch, np::PitchVerdict::kCorrect);
  EXPECT_EQ(result(ev, 7).timing, np::TimingVerdict::kOnTime);
  EXPECT_TRUE(result(ev, 7).final);
  EXPECT_NE(result(ev, 7).duration, np::DurationVerdict::kPending);
  EXPECT_TRUE(ev.extras().empty());
}

// --- Step 24.5: selectable criteria ---------------------------------------------------------

namespace {

np::PracticeConfig criteria(bool pitch, bool timing, bool duration) {
  np::PracticeConfig c;
  c.criteria = {pitch, timing, duration};
  return c;
}

/// Overall score of the enabled metrics (weights 40 / 30 / 10, normalised).
double weightedMean(const np::PerformanceSummary& s) {
  double sum = 0.0, w = 0.0;
  if (s.criteria.pitch) sum += 40 * s.pitch.percent, w += 40;
  if (s.criteria.timing) sum += 30 * s.rhythm.percent, w += 30;
  if (s.criteria.duration) sum += 10 * s.duration.percent, w += 10;
  return sum / w;
}

/// Live session at 60 BPM (count-in 1 s) in which one note (MIDI 60) starts on
/// the first beat and is never released; results after `until_ms`.
np::PerformanceEvaluator holdFirstNote(const Score& s, np::PracticeConfig cfg, double until_ms) {
  np::PerformanceEvaluator ev(s.notes, s.measures, cfg);
  for (double now = 0; now <= until_ms; now += 10) {
    ev.clock().add(now, std::max(0.0, (now - 1000) / s.mpq), now < 1000 ? np::ClockState::kCountIn : np::ClockState::kRunning);
    if (now >= 1050) {
      na::NoteEvent n;
      n.id = 1;
      n.midi = 60;
      n.onset_ms = 1000;
      n.offset_ms = now;
      n.average_confidence = 0.95;
      n.average_frequency_hz = 261.63;
      n.open = true;
      ev.setOpenNote(n);
    }
    ev.update(now);
  }
  return ev;
}

}  // namespace

TEST(PracticeCriteria, DefaultsArePitchAndTimingAndNoneIsInvalid) {
  const np::PracticeConfig c;
  EXPECT_TRUE(c.criteria.pitch);
  EXPECT_TRUE(c.criteria.timing);
  EXPECT_FALSE(c.criteria.duration);
  EXPECT_NE(criteria(false, false, false).validate().find("criterion"), std::string::npos);
  auto free = criteria(false, true, true);
  free.mode = np::PracticeMode::kFree;
  EXPECT_NE(free.validate().find("Free mode"), std::string::npos);
  auto weightless = criteria(false, true, false);
  weightless.weight_rhythm = 0;
  EXPECT_NE(weightless.validate().find("weight"), std::string::npos);
  const auto s = scale();
  EXPECT_THROW(np::PerformanceEvaluator(s.notes, s.measures, criteria(false, false, false)), std::invalid_argument);
}

TEST(PracticeCriteria, EveryCombinationJudgesOnlyWhatIsEnabled) {
  const auto s = scale();
  auto p = perfect(s);
  p[0].midi = 61;                      // wrong pitch
  p[1].onset_ms += 160;                // late (tolerance 140), length within tolerance
  p[2].offset_ms = p[2].onset_ms + 400;  // too short
  for (int mask = 1; mask < 8; ++mask) {
    const bool pitch = mask & 1, timing = mask & 2, duration = mask & 4;
    SCOPED_TRACE("pitch " + std::to_string(pitch) + " timing " + std::to_string(timing) + " duration " + std::to_string(duration));
    const auto cfg = criteria(pitch, timing, duration);
    ASSERT_EQ(cfg.validate(), "");
    const auto ev = run(s, p, cfg);
    for (size_t i = 0; i < 8; ++i) {
      const auto& r = result(ev, i);
      EXPECT_TRUE(r.final) << i;
      EXPECT_GE(r.detected_id, 0) << i;
      EXPECT_EQ(r.pitch, !pitch ? np::PitchVerdict::kPlayed : i == 0 ? np::PitchVerdict::kWrongNote : np::PitchVerdict::kCorrect) << i;
      EXPECT_EQ(r.timing, !timing ? np::TimingVerdict::kNotEvaluated : i == 1 ? np::TimingVerdict::kLate : np::TimingVerdict::kOnTime) << i;
      // A wrong note's length is not judged while pitch is graded.
      EXPECT_EQ(r.duration, !duration || (pitch && i == 0) ? np::DurationVerdict::kNotEvaluated
                            : i == 2                       ? np::DurationVerdict::kTooShort
                                                           : np::DurationVerdict::kCorrect) << i;
      if (!pitch) { EXPECT_EQ(r.intonation, np::IntonationVerdict::kNotEvaluated) << i; }
      if (!timing) { EXPECT_EQ(r.timing_error_ms, 0.0) << i; }
      if (!duration) { EXPECT_EQ(r.detected_duration_ms, 0.0) << i; }
    }
    const auto sum = ev.summary();
    EXPECT_FALSE(sum.insufficient_data);
    EXPECT_EQ(sum.extra_notes, 0);
    EXPECT_EQ(sum.missed, 0);
    EXPECT_EQ(sum.pitch.enabled, pitch);
    EXPECT_EQ(sum.intonation.enabled, pitch);
    EXPECT_EQ(sum.rhythm.enabled, timing);
    EXPECT_EQ(sum.duration.enabled, duration);
    EXPECT_EQ(sum.pitch.available, pitch);
    EXPECT_EQ(sum.rhythm.available, timing);
    EXPECT_EQ(sum.duration.available, duration);
    if (pitch) { EXPECT_NEAR(sum.pitch.percent, 87.5, 1e-9); }
    if (timing) { EXPECT_NEAR(sum.rhythm.percent, 87.5, 1e-9); }
    if (duration) { EXPECT_NEAR(sum.duration.percent, pitch ? 100.0 * 6 / 7 : 87.5, 1e-9); }
    EXPECT_NEAR(sum.overall, weightedMean(sum), 1e-9);
    EXPECT_NEAR(sum.pitch.effective_weight + sum.rhythm.effective_weight + sum.duration.effective_weight, 100.0, 1e-9);
    EXPECT_EQ(sum.weight_note, "") << "a disabled criterion is not an unavailable one";
    EXPECT_EQ(sum.wrong, pitch ? 1 : 0);
    EXPECT_EQ(sum.late, timing ? 1 : 0);
    EXPECT_EQ(sum.measures[0].short_notes, duration ? 1 : 0);
  }
}

TEST(PracticeCriteria, ShortAndLongNotesArePerfectWithoutDuration) {
  const auto s = score(60, {{60, 2}, {62, 2}, {64, 2}, {65, 2}, {67, 2}, {-1, 2}});
  std::vector<Played> p = {{60, 0, 300}, {62, 2000, 2200}, {64, 4000, 4250}, {65, 6000, 7950}, {67, 8000, 11800}};
  const auto sum = run(s, p, {}).summary();
  EXPECT_EQ(sum.correct, 5);
  EXPECT_EQ(sum.on_time, 5);
  EXPECT_EQ(sum.extra_notes, 0);
  EXPECT_NEAR(sum.overall, 100.0, 1e-9);
}

TEST(PracticeCriteria, WithoutDurationAResultIsFinalBeforeTheRelease) {
  // A whole note held on: judged at once, final when its window has closed.
  const auto s = score(60, {{60, 4}, {62, 1}, {64, 1}, {65, 1}, {67, 1}});
  const auto early = holdFirstNote(s, {}, 1100);
  EXPECT_EQ(result(early, 0).pitch, np::PitchVerdict::kCorrect) << "feedback while the note starts";
  EXPECT_EQ(result(early, 0).timing, np::TimingVerdict::kOnTime);
  const auto off = holdFirstNote(s, {}, 2500);
  EXPECT_TRUE(result(off, 0).final);
  EXPECT_EQ(result(off, 0).pitch, np::PitchVerdict::kCorrect);
  EXPECT_EQ(result(off, 0).duration, np::DurationVerdict::kNotEvaluated);
  EXPECT_FALSE(result(holdFirstNote(s, allCriteria(), 2500), 0).final) << "graded durations need the release";
}

TEST(PracticeCriteria, ASustainedNoteNeitherBlocksNorCountsTwice) {
  // C (half) held across the bar line through D and E, then F G A follow.
  const auto s = score(60, {{67, 2}, {60, 2}, {62, 1}, {64, 1}, {65, 1}, {67, 1}, {69, 1}});
  std::vector<Played> p = {{67, 0, 1950}, {60, 2000, 5950}, {65, 6000, 6950}, {67, 7000, 7950}, {69, 8000, 8950}};
  const auto ev = run(s, p, {});
  for (size_t i : {0u, 1u, 4u, 5u, 6u}) {
    EXPECT_EQ(result(ev, i).pitch, np::PitchVerdict::kCorrect) << i;
    EXPECT_EQ(result(ev, i).timing, np::TimingVerdict::kOnTime) << i;
  }
  for (size_t i : {2u, 3u}) EXPECT_EQ(result(ev, i).detected_id, -1) << i;  // never matched to the held C
  EXPECT_TRUE(ev.extras().empty());
  // The cursor and the finalisation go on while a note is never released.
  const auto held = holdFirstNote(scale(), {}, 6500);
  EXPECT_EQ(held.currentIndex(), 5);
  for (size_t i = 0; i < 4; ++i) EXPECT_TRUE(result(held, i).final) << i;
  EXPECT_TRUE(held.extras().empty());
}

TEST(PracticeCriteria, TiedAndRepeatedNotesWithoutDuration) {
  const auto s = score(60, {{62, 3}, {60, 1}, {60, 2}, {64, 1}, {64, 1}, {65, 1}});
  // C tied over the bar line (one attack), E E re-attacked.
  std::vector<Played> p = {{62, 0, 2950}, {60, 3000, 5950}, {64, 6000, 6900}, {64, 7000, 7900, 0, 0.95, 0, true}, {65, 8000, 8900}};
  for (bool pitch : {true, false}) {
    const auto ev = run(s, p, criteria(pitch, true, false));
    EXPECT_EQ(result(ev, 1).timing, np::TimingVerdict::kOnTime);
    EXPECT_EQ(result(ev, 2).pitch, np::PitchVerdict::kUncertain) << "tie or repetition: never missed";
    EXPECT_EQ(result(ev, 3).timing, np::TimingVerdict::kOnTime);
    EXPECT_EQ(result(ev, 4).timing, np::TimingVerdict::kOnTime);
    EXPECT_NE(result(ev, 3).detected_id, result(ev, 4).detected_id);
    EXPECT_TRUE(ev.extras().empty());
    EXPECT_NEAR(ev.summary().overall, 100.0, 1e-9);
  }
}

TEST(PracticeCriteria, OffBeatNotesAreCorrectWithoutTiming) {
  const auto s = scale();  // search window with Timing: 900 ms
  auto p = perfect(s);
  for (auto& n : p) n.onset_ms += 1200, n.offset_ms += 1200;
  const auto sum = run(s, p, criteria(true, false, false)).summary();
  EXPECT_EQ(sum.correct, 8);
  EXPECT_EQ(sum.missed, 0);
  EXPECT_EQ(sum.extra_notes, 0);
  EXPECT_EQ(sum.early + sum.late + sum.very_early + sum.very_late, 0);
  EXPECT_NEAR(sum.overall, 100.0, 1e-9);
}

TEST(PracticeCriteria, WrongPitchesAreOnTimeWithoutPitch) {
  const auto s = scale();
  auto p = perfect(s);
  for (auto& n : p) n.midi = 50;
  for (size_t k = 1; k < p.size(); ++k) p[k].reattack = true;
  const auto ev = run(s, p, criteria(false, true, false));
  const auto sum = ev.summary();
  EXPECT_EQ(sum.played, 8);
  EXPECT_EQ(sum.wrong + sum.octave_errors + sum.missed + sum.extra_notes, 0);
  EXPECT_FALSE(result(ev, 0).context_corrected);
  EXPECT_NEAR(sum.overall, 100.0, 1e-9);
}

TEST(PracticeCriteria, MissedAndExtraNotesInEveryCombination) {
  const auto s = scale();
  auto p = perfect(s);
  p.erase(p.begin() + 3);                 // F missed
  p.push_back({90, 3400 + 4000, 3700 + 4000});  // extra in the last beat ...
  p[6].offset_ms = 7000 + 300;            // ... after a shortened C
  for (int mask = 1; mask < 8; ++mask) {
    SCOPED_TRACE(mask);
    const auto sum = run(s, p, criteria(mask & 1, mask & 2, mask & 4)).summary();
    EXPECT_EQ(sum.missed, 1);
    EXPECT_EQ(sum.extra_notes, 1);
    // The missed note counts once, against the first enabled criterion.
    const auto& first = mask & 1 ? sum.pitch : mask & 2 ? sum.rhythm : sum.duration;
    EXPECT_EQ(first.measured, 8);
    EXPECT_EQ(sum.extra_penalty > 0.0, (mask & 3) != 0);
    EXPECT_NEAR(sum.overall, weightedMean(sum) - sum.extra_penalty, 1e-9);
  }
  // Silence is zero for whatever is graded, never a perfect score.
  for (int mask = 1; mask < 8; ++mask) {
    const auto sum = run(s, {}, criteria(mask & 1, mask & 2, mask & 4)).summary();
    EXPECT_FALSE(sum.insufficient_data) << mask;
    EXPECT_NEAR(sum.overall, 0.0, 1e-9) << mask;
  }
}

TEST(PracticeCriteria, ExcludedNotesStayExcluded) {
  auto s = scale();
  s.notes[2].evaluable = false;
  s.notes[2].exclusion = "chord (polyphony is not evaluated)";
  for (int mask = 1; mask < 8; ++mask) {
    const auto ev = run(s, perfect(s), criteria(mask & 1, mask & 2, mask & 4));
    EXPECT_EQ(result(ev, 2).pitch, np::PitchVerdict::kNotEvaluated) << mask;
    EXPECT_EQ(ev.summary().excluded, 1) << mask;
    EXPECT_NEAR(ev.summary().overall, 100.0, 1e-9) << mask;
  }
}
