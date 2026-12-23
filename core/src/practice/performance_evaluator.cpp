// Score-aware performance evaluation (step 24).
//
// Alignment (Guided): every expected note has a search window around its
// expected onset (± one beat, at most 900 ms, never narrower than the
// "significantly early/late" limit). The unfinished part of the performance
// (expected notes whose window has opened but that are not final, and the
// detected notes not yet consumed) is aligned with a monotonic dynamic
// programme: each expected note is matched to at most one detected note and
// vice versa, in order. Costs: timing distance relative to the window plus a
// pitch term (correct 0, octave 0.35, wrong 0.85); leaving an expected note
// unmatched costs 1.0 (missed); leaving a detected note unmatched costs
// 0.9 × its weight (extra; short or click-like detections are cheap). A wrong
// note at the right time is therefore an incorrect note, not a missed note
// plus an extra one. A note becomes final once its window has closed and its
// matched detection is complete; detections before a final match that were
// not matched are final extra notes.
//
// Criteria (step 24.5): with Timing disabled the window is twice as wide and
// distance only breaks ties, so an off-beat note is matched, not reported as
// missed plus extra; with Pitch disabled any pitch matches (the pitch is only
// a weak hint). With Duration disabled a note becomes final once its window
// has closed, also while it is still sounding: no release is awaited.
//
// Free (experimental): the same alignment without time; the expected notes
// after the last final one are a bounded look-ahead (8 notes) and the
// unplayed tail costs nothing, so the cursor follows the performance and
// recovers after wrong, missing or extra notes. A note becomes final when a
// later expected note has been matched.

#include "navasync/practice/performance_evaluator.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <numeric>
#include <sstream>
#include <stdexcept>

#include "navasync/audio/music_math.hpp"

namespace navasync::practice {

namespace {

constexpr double kInf = std::numeric_limits<double>::infinity();
constexpr double kAttackSkipMs = 40.0;   // intonation ignores the attack transient
constexpr double kFrameMemoryMs = 120'000.0;
constexpr size_t kMaxActive = 48;
constexpr int kFreeLookahead = 8;
constexpr double kUntimedWindowFactor = 2.0;  // Timing not graded: wider search window
constexpr double kUntimedCostWeight = 0.4;    // ... in which pitch decides before distance
constexpr double kPitchHintCost = 0.1;        // Pitch not graded: tie-break only

double nowMs() {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

double trimmedMean(std::vector<double> v, double trim, double* spread) {
  std::sort(v.begin(), v.end());
  const size_t cut = static_cast<size_t>(std::floor(v.size() * trim));
  const auto first = v.begin() + static_cast<long>(cut), last = v.end() - static_cast<long>(cut);
  const double n = static_cast<double>(last - first);
  const double mean = std::accumulate(first, last, 0.0) / n;
  double var = 0.0;
  for (auto it = first; it != last; ++it) var += (*it - mean) * (*it - mean);
  if (spread) *spread = std::sqrt(var / n);
  return mean;
}

double median(std::vector<double> v) {
  if (v.empty()) return 0.0;
  std::sort(v.begin(), v.end());
  const size_t n = v.size();
  return n % 2 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}

}  // namespace

// --- configuration ------------------------------------------------------------------

std::string PracticeConfig::validate() const {
  std::ostringstream why;
  if (!criteria.any()) {
    why << "at least one evaluation criterion (pitch, timing, duration) must be enabled; ";
  } else if (mode == PracticeMode::kFree && !criteria.pitch) {
    why << "Free mode evaluates pitch only: the pitch criterion must be enabled; ";
  }
  if (!(reference_a4 >= 400.0 && reference_a4 <= 480.0)) why << "reference A4 must be 400-480 Hz; ";
  if (!(timing_tolerance_beats > 0.0 && timing_tolerance_beats <= 1.0)) why << "timing tolerance must be 0-1 beat; ";
  if (!(timing_tolerance_min_ms >= 0.0 && timing_tolerance_max_ms >= timing_tolerance_min_ms &&
        timing_tolerance_max_ms <= 1000.0)) {
    why << "timing tolerance limits must satisfy 0 <= min <= max <= 1000 ms; ";
  }
  if (!(significant_timing_factor >= 1.0 && significant_timing_factor <= 10.0)) why << "significant timing factor must be 1-10; ";
  if (!(search_window_beats > 0.0 && search_window_beats <= 4.0)) why << "search window must be 0-4 beats; ";
  if (!(search_window_max_ms >= 50.0 && search_window_max_ms <= 5000.0)) why << "search window limit must be 50-5000 ms; ";
  if (!(intonation_excellent_cents > 0.0 && intonation_good_cents >= intonation_excellent_cents &&
        intonation_fair_cents >= intonation_good_cents && intonation_fair_cents <= 50.0)) {
    why << "intonation classes must satisfy 0 < excellent <= good <= fair <= 50 cents; ";
  }
  if (!(intonation_tolerance_cents > 0.0 && intonation_tolerance_cents <= 50.0)) why << "intonation tolerance must be 0-50 cents; ";
  if (!(duration_tolerance > 0.0 && duration_tolerance <= 1.0)) why << "duration tolerance must be 0-100 %; ";
  if (!(duration_tolerance_min_ms >= 0.0 && duration_tolerance_min_ms <= 1000.0)) why << "duration tolerance minimum must be 0-1000 ms; ";
  if (!(min_confidence >= 0.0 && min_confidence <= 1.0)) why << "minimum confidence must be 0-1; ";
  if (!(std::fabs(latency_compensation_ms) <= 1000.0)) why << "latency compensation must be within ±1000 ms; ";
  for (double w : {weight_pitch, weight_rhythm, weight_intonation, weight_duration}) {
    if (!(w >= 0.0 && w <= 100.0)) {
      why << "weights must be 0-100; ";
      break;
    }
  }
  if (criteria.any() && (criteria.pitch ? weight_pitch + weight_intonation : 0.0) + (criteria.timing ? weight_rhythm : 0.0) +
                                (criteria.duration ? weight_duration : 0.0) <= 0.0) {
    why << "at least one enabled criterion must have a positive weight; ";
  }
  if (!(extra_penalty_scale >= 0.0 && extra_penalty_max >= 0.0 && extra_penalty_max <= 100.0)) why << "extra-note penalty must be 0-100; ";
  if (min_evaluated_notes < 1 || min_metric_notes < 1) why << "minimum note counts must be >= 1; ";
  if (!(min_coverage >= 0.0 && min_coverage <= 1.0)) why << "minimum coverage must be 0-1; ";
  std::string s = why.str();
  if (s.size() >= 2) s.resize(s.size() - 2);
  return s;
}

const char* pitchVerdictKey(PitchVerdict v) noexcept {
  switch (v) {
    case PitchVerdict::kPending: return "pending";
    case PitchVerdict::kCorrect: return "correct";
    case PitchVerdict::kWrongNote: return "wrong";
    case PitchVerdict::kOctaveError: return "octave";
    case PitchVerdict::kMissed: return "missed";
    case PitchVerdict::kUncertain: return "uncertain";
    case PitchVerdict::kNotEvaluated: return "not_evaluated";
    case PitchVerdict::kPlayed: return "played";
  }
  return "pending";
}
const char* timingVerdictKey(TimingVerdict v) noexcept {
  switch (v) {
    case TimingVerdict::kPending: return "pending";
    case TimingVerdict::kOnTime: return "on_time";
    case TimingVerdict::kEarly: return "early";
    case TimingVerdict::kLate: return "late";
    case TimingVerdict::kVeryEarly: return "very_early";
    case TimingVerdict::kVeryLate: return "very_late";
    case TimingVerdict::kUncertain: return "uncertain";
    case TimingVerdict::kNotEvaluated: return "not_evaluated";
  }
  return "pending";
}
const char* intonationVerdictKey(IntonationVerdict v) noexcept {
  switch (v) {
    case IntonationVerdict::kPending: return "pending";
    case IntonationVerdict::kExcellent: return "excellent";
    case IntonationVerdict::kGood: return "good";
    case IntonationVerdict::kFair: return "needs_improvement";
    case IntonationVerdict::kPoor: return "poor";
    case IntonationVerdict::kUncertain: return "uncertain";
    case IntonationVerdict::kNotEvaluated: return "not_evaluated";
  }
  return "pending";
}
const char* durationVerdictKey(DurationVerdict v) noexcept {
  switch (v) {
    case DurationVerdict::kPending: return "pending";
    case DurationVerdict::kCorrect: return "correct";
    case DurationVerdict::kTooShort: return "too_short";
    case DurationVerdict::kTooLong: return "too_long";
    case DurationVerdict::kUncertain: return "uncertain";
    case DurationVerdict::kNotEvaluated: return "not_evaluated";
  }
  return "pending";
}

// --- score clock --------------------------------------------------------------------

void ScoreClock::add(double t_ms, double quarters, ClockState state) {
  if (!samples_.empty() && t_ms < samples_.back().t_ms) return;  // monotonic only
  // Collinear running samples are merged (constant tempo keeps the list short).
  if (samples_.size() >= 2) {
    const Sample& b = samples_.back();
    const Sample& a = samples_[samples_.size() - 2];
    if (a.state == state && b.state == state && b.t_ms > a.t_ms && t_ms > b.t_ms) {
      const double r1 = (b.q - a.q) / (b.t_ms - a.t_ms);
      const double r2 = (quarters - b.q) / (t_ms - b.t_ms);
      if (std::fabs(r1 - r2) <= 1e-9 + 2e-3 * std::fabs(r1) && t_ms - a.t_ms < 2000.0) {
        samples_.back() = {t_ms, quarters, state};
        return;
      }
    }
  }
  samples_.push_back({t_ms, quarters, state});
}

std::optional<double> ScoreClock::quartersAt(double t_ms) const {
  if (samples_.empty() || t_ms < samples_.front().t_ms) return std::nullopt;
  auto it = std::upper_bound(samples_.begin(), samples_.end(), t_ms,
                             [](double t, const Sample& s) { return t < s.t_ms; });
  const Sample& a = *(it - 1);
  if (a.state != ClockState::kRunning) return std::nullopt;
  if (it != samples_.end()) {
    const Sample& b = *it;
    if (b.t_ms <= a.t_ms) return a.q;
    return a.q + (b.q - a.q) * (t_ms - a.t_ms) / (b.t_ms - a.t_ms);
  }
  // After the newest sample: extrapolate, briefly, at the recent rate.
  const auto rate = recentRate();
  if (!rate) return a.q;
  return a.q + *rate * std::min(t_ms - a.t_ms, kMaxExtrapolationMs);
}

std::optional<double> ScoreClock::recentRate() const {
  // Over at least kRateBaselineMs of the newest running stretch: a clock
  // that catches up renders several blocks at once, and two samples
  // microseconds apart would give an absurd rate.
  if (samples_.empty() || samples_.back().state != ClockState::kRunning) return std::nullopt;
  const Sample& y = samples_.back();
  for (size_t k = samples_.size() - 1; k > 0; --k) {
    const Sample& x = samples_[k - 1];
    if (x.state != ClockState::kRunning) break;
    if (y.t_ms - x.t_ms >= kRateBaselineMs) return y.q > x.q ? (y.q - x.q) / (y.t_ms - x.t_ms) : 0.0;
  }
  return std::nullopt;
}

std::optional<double> ScoreClock::timeAt(double q) const {
  // Positions never decrease within a session: binary search on q.
  auto it = std::lower_bound(samples_.begin(), samples_.end(), q,
                             [](const Sample& s, double v) { return s.q < v; });
  // The first running segment [k−1, k] that contains q.
  for (; it != samples_.end(); ++it) {
    if (it == samples_.begin()) {
      if (it->state == ClockState::kRunning && it->q >= q - 1e-12 && it->q <= q + 1e-12) return it->t_ms;
      // Shortly before the first sample (the clock started there without a
      // sample at exactly q): back along the first running segment.
      const auto next = it + 1;
      if (it->state == ClockState::kRunning && q < it->q && it->q - q <= 1.0 && next != samples_.end() &&
          next->state == ClockState::kRunning && next->q > it->q) {
        return it->t_ms - (it->q - q) * (next->t_ms - it->t_ms) / (next->q - it->q);
      }
      continue;
    }
    const Sample& a = *(it - 1);
    const Sample& b = *it;
    if (b.q < q) continue;
    if (a.state == ClockState::kRunning && a.q <= q) {
      if (b.q <= a.q) return a.t_ms;
      return a.t_ms + (b.t_ms - a.t_ms) * (q - a.q) / (b.q - a.q);
    }
    // The clock started (after the count-in or a pause) between a and b:
    // back from b along its running segment, never before a.
    const auto c = it + 1;
    if (a.state != ClockState::kRunning && b.state == ClockState::kRunning && a.q <= q + 1e-12 && q <= b.q &&
        c != samples_.end() && c->state == ClockState::kRunning && c->q > b.q) {
      return std::max(a.t_ms, b.t_ms - (b.q - q) * (c->t_ms - b.t_ms) / (c->q - b.q));
    }
    if (b.q > q + 1e-9) break;  // q fell in a non-running stretch
  }
  if (!samples_.empty() && samples_.back().state == ClockState::kRunning && q >= samples_.back().q) {
    const auto rate = recentRate();
    if (rate && *rate > 0.0) return samples_.back().t_ms + (q - samples_.back().q) / *rate;
  }
  return std::nullopt;
}

std::optional<double> ScoreClock::msPerQuarterAt(double q) const {
  if (samples_.size() < 2) return std::nullopt;
  auto running = [&](size_t i) { return samples_[i].state == ClockState::kRunning; };
  // The first sample at or after q (the newest one when q is ahead).
  size_t k = static_cast<size_t>(std::lower_bound(samples_.begin(), samples_.end(), q,
                                                  [](const Sample& s, double v) { return s.q < v; }) -
                                 samples_.begin());
  if (k >= samples_.size()) k = samples_.size() - 1;
  // Count-in and pause samples share positions with the running ones: use
  // the first running sample from there (else the last one before).
  size_t f = k;
  while (f + 1 < samples_.size() && !running(f)) ++f;
  if (running(f)) {
    k = f;
  } else {
    while (k > 0 && !running(k)) --k;
  }
  if (!running(k)) return std::nullopt;
  size_t lo = k, hi = k;
  // Grow a window of running samples around k, alternately on each side.
  while (samples_[hi].t_ms - samples_[lo].t_ms < kTempoBaselineMs) {
    const bool left = lo > 0 && running(lo - 1);
    const bool right = hi + 1 < samples_.size() && running(hi + 1);
    if (!left && !right) break;
    if (left) --lo;
    if (right && samples_[hi].t_ms - samples_[lo].t_ms < kTempoBaselineMs) ++hi;
  }
  const double dt = samples_[hi].t_ms - samples_[lo].t_ms, dq = samples_[hi].q - samples_[lo].q;
  if (dt < kTempoBaselineMs / 3.0 || dq <= 1e-9) return std::nullopt;
  return dt / dq;
}

std::optional<double> ScoreClock::latestQuarters() const {
  for (auto it = samples_.rbegin(); it != samples_.rend(); ++it) {
    if (it->state == ClockState::kRunning || it->state == ClockState::kPaused) return it->q;
  }
  return std::nullopt;
}

std::optional<double> ScoreClock::latestTime() const {
  if (samples_.empty()) return std::nullopt;
  return samples_.back().t_ms;
}

ClockState ScoreClock::latestState() const { return samples_.empty() ? ClockState::kStopped : samples_.back().state; }

bool ScoreClock::runningAt(double t_ms) const { return quartersAt(t_ms).has_value(); }

// --- evaluator ----------------------------------------------------------------------

PerformanceEvaluator::PerformanceEvaluator(std::vector<ExpectedNote> expected, std::vector<TimelineMeasure> measures,
                                           PracticeConfig config)
    : expected_(std::move(expected)), measures_(std::move(measures)), config_(std::move(config)) {
  if (auto why = config_.validate(); !why.empty()) throw std::invalid_argument(why);
  for (size_t i = 1; i < expected_.size(); ++i) {
    if (expected_[i].onset_q < expected_[i - 1].onset_q - 1e-9) {
      throw std::invalid_argument("expected notes must be sorted by onset");
    }
  }
  for (size_t i = 1; i < measures_.size(); ++i) {
    if (measures_[i].start_q < measures_[i - 1].start_q) throw std::invalid_argument("measures must be sorted");
  }
  for (const auto& m : measures_) {
    if (!(m.length_q >= 0.0) || !(m.ms_per_quarter >= 0.0) || !(m.beat_q > 0.0)) {
      throw std::invalid_argument("invalid measure timing");
    }
  }
  if (config_.mode == PracticeMode::kGuided) {
    for (const auto& m : measures_) {
      if (!(m.ms_per_quarter > 0.0)) throw std::invalid_argument("Guided practice needs a tempo for every measure");
    }
    if (measures_.empty() && !expected_.empty()) throw std::invalid_argument("Guided practice needs the measure plan");
  }
  results_.resize(expected_.size());
  for (size_t i = 0; i < expected_.size(); ++i) {
    const auto& e = expected_[i];
    auto& r = results_[i];
    r.index = static_cast<int>(i);
    if (e.midi >= 0) r.expected_hz = audio::midiToFrequency(e.midi, config_.reference_a4);
    if (config_.mode == PracticeMode::kGuided) r.expected_duration_ms = e.duration_q * msPerQuarter(e.onset_q);
    if (e.rest) {
      r.final = true;
      r.pitch = PitchVerdict::kNotEvaluated;
      r.timing = TimingVerdict::kNotEvaluated;
      r.intonation = IntonationVerdict::kNotEvaluated;
      r.duration = DurationVerdict::kNotEvaluated;
      r.reason = "rest";
    } else {
      notes_.push_back(static_cast<int>(i));
    }
  }
}

double PerformanceEvaluator::msPerQuarter(double q) const {
  // Guided: the tempo actually played by the score clock (a BPM change during
  // the session is followed); the session plan until the clock has run.
  if (config_.mode == PracticeMode::kGuided) {
    if (const auto live = clock_.msPerQuarterAt(q); live && *live >= 20.0 && *live <= 6000.0) return *live;
  }
  if (measures_.empty()) return 500.0;
  const TimelineMeasure* best = &measures_.front();
  for (const auto& m : measures_) {
    if (m.start_q <= q + 1e-9) best = &m;
    else break;
  }
  return best->ms_per_quarter > 0.0 ? best->ms_per_quarter : 500.0;
}

double PerformanceEvaluator::beatMs(double q) const {
  double beat_q = 1.0;
  for (const auto& m : measures_) {
    if (m.start_q <= q + 1e-9) beat_q = m.beat_q;
    else break;
  }
  return beat_q * msPerQuarter(q);
}

double PerformanceEvaluator::toleranceMs(double q) const {
  return std::clamp(config_.timing_tolerance_beats * beatMs(q), config_.timing_tolerance_min_ms,
                    config_.timing_tolerance_max_ms);
}

double PerformanceEvaluator::windowQ(int i) const {
  const double q = expected_[static_cast<size_t>(i)].onset_q;
  const double mpq = msPerQuarter(q);
  const double ms = std::max(std::min(config_.search_window_beats * beatMs(q), config_.search_window_max_ms),
                             config_.significant_timing_factor * toleranceMs(q) * 1.2);
  return (config_.criteria.timing ? ms : kUntimedWindowFactor * ms) / mpq;
}

double PerformanceEvaluator::timingCostWeight() const noexcept {
  // Without Pitch too (duration only), distance is the only evidence left.
  return !config_.criteria.timing && config_.criteria.pitch ? kUntimedCostWeight : 1.0;
}

int PerformanceEvaluator::measureAt(double q) const {
  int number = 0;
  for (const auto& m : measures_) {
    if (m.start_q <= q + 1e-9) number = m.number;
    else break;
  }
  if (!measures_.empty()) {
    const auto& last = measures_.back();
    if (q >= last.start_q + last.length_q + 1e-9) return 0;
  }
  return number;
}

bool PerformanceEvaluator::isClick(const Detected& d) const {
  if (!config_.reject_metronome_clicks || config_.mode != PracticeMode::kGuided) return false;
  const double dur = d.offset_ms - d.onset_ms;
  if (d.open || dur > 100.0) return false;
  for (const auto& m : measures_) {
    if (d.onset_q < m.start_q - m.beat_q || d.onset_q > m.start_q + m.length_q + m.beat_q) continue;
    const double k = std::round((d.onset_q - m.start_q) / m.beat_q);
    const double off_ms = std::fabs(d.onset_q - (m.start_q + k * m.beat_q)) * m.ms_per_quarter;
    if (off_ms <= 40.0) return true;
  }
  return false;
}

void PerformanceEvaluator::addFrames(std::span<const audio::PitchFrame> frames) {
  for (const auto& f : frames) frames_.push_back(f);
  if (!frames_.empty()) {
    const double newest = frames_.back().timestamp_ms;
    while (!frames_.empty() && frames_.front().timestamp_ms < newest - kFrameMemoryMs) frames_.pop_front();
  }
}

void PerformanceEvaluator::addNotes(std::span<const audio::NoteEvent> notes) {
  for (const auto& n : notes) {
    if (n.id <= last_note_id_) continue;  // each note once
    last_note_id_ = n.id;
    ingest(n, false);
  }
}

void PerformanceEvaluator::setOpenNote(const std::optional<audio::NoteEvent>& note) {
  open_ = note;
  if (open_ && open_->id <= last_note_id_) open_.reset();  // already completed
}

void PerformanceEvaluator::markSignalLoss(double from_ms, double to_ms) {
  if (!(to_ms > from_ms)) return;
  // Growing or overlapping intervals (a continuing stall) are merged.
  if (!signal_loss_.empty() && from_ms <= signal_loss_.back().second + 1.0) {
    signal_loss_.back().first = std::min(signal_loss_.back().first, from_ms);
    signal_loss_.back().second = std::max(signal_loss_.back().second, to_ms);
    return;
  }
  signal_loss_.push_back({from_ms, to_ms});
}

void PerformanceEvaluator::ingest(const audio::NoteEvent& n, bool open) {
  Detected d;
  d.note = n;
  d.open = open;
  d.onset_ms = n.onset_ms - config_.latency_compensation_ms;
  d.offset_ms = n.offset_ms - config_.latency_compensation_ms;
  if (config_.mode == PracticeMode::kGuided) {
    const auto q = onsetQuarters(d.onset_ms, d.offset_ms);
    if (!q) {
      ++ignored_;
      return;
    }
    d.onset_q = *q;
  }
  d.click = isClick(d);
  detected_.push_back(std::move(d));
}

std::optional<double> PerformanceEvaluator::onsetQuarters(double onset_ms, double offset_ms) const {
  if (const auto q = clock_.quartersAt(onset_ms)) return q;
  // Started before the clock ran (count-in) or during a pause: a note that
  // is still sounding when the clock (re)starts counts from there when its
  // attack was shortly before (an early first note); otherwise ignored.
  if (!clock_.quartersAt(offset_ms)) return std::nullopt;
  double t0 = offset_ms;
  for (double step = 64.0; step >= 1.0; step /= 2.0) {
    while (t0 - step > onset_ms && clock_.quartersAt(t0 - step)) t0 -= step;
  }
  const double q0 = *clock_.quartersAt(t0);
  if (t0 - onset_ms > 1.2 * beatMs(q0)) return std::nullopt;
  return q0 - (t0 - onset_ms) / msPerQuarter(q0);
}

double PerformanceEvaluator::settleQ(double q) const { return 150.0 / msPerQuarter(q); }

std::vector<audio::PitchFrame> PerformanceEvaluator::framesBetween(double from_ms, double to_ms) const {
  std::vector<audio::PitchFrame> out;
  // Frames are in stream time, detections are compensated: undo that here.
  const double a = from_ms + config_.latency_compensation_ms, b = to_ms + config_.latency_compensation_ms;
  for (const auto& f : frames_) {
    if (f.timestamp_ms < a) continue;
    if (f.timestamp_ms > b) break;
    out.push_back(f);
  }
  return out;
}

int PerformanceEvaluator::resolveWithContext(int raw_midi, int expected_midi, std::span<const audio::PitchFrame> frames) {
  if (raw_midi < 0 || expected_midi < 0) return raw_midi;
  const int diff = raw_midi - expected_midi;
  if (diff != 12 && diff != -12) return raw_midi;  // only octave ambiguities, never another pitch class
  // Residual aperiodicity (1 − periodicity) at the reported period and at
  // the alternative one, per frame.
  std::vector<double> primary, other, alt;
  for (const auto& f : frames) {
    if (!f.voiced || f.octave_corrected) continue;
    const double o = diff > 0 ? f.lower_octave_confidence : f.upper_octave_confidence;
    if (o < 0.0) continue;
    primary.push_back(1.0 - f.confidence);
    other.push_back(1.0 - o);
    alt.push_back(o);
  }
  if (primary.size() < 3) return raw_midi;
  const double p = median(primary), q = median(other), a = median(alt);
  if (diff > 0) {
    // Reported an octave above the expected note. Every periodic sound is
    // also periodic at twice its period, so equal residuals (a clean higher
    // note, or noise, which adds to both) prove nothing. Only a residual at
    // the reported period clearly larger than at the doubled one shows energy
    // at the odd harmonics of the lower note, i.e. the lower fundamental.
    if (a >= 0.98 && p >= 0.0015 && p >= 3.0 * q + 0.0005) return expected_midi;
  } else {
    // Reported an octave below: the expected (higher) period must be nearly
    // as periodic as the reported one (a sub-harmonic choice); a real low
    // note's odd harmonics make it far less periodic there.
    if (a >= 0.80 && q <= 2.0 * p + 0.02) return expected_midi;
  }
  return raw_midi;
}

double PerformanceEvaluator::pitchCost(int i, const Detected& d) const {
  const auto& e = expected_[static_cast<size_t>(i)];
  double c;
  if (e.midi < 0 || !e.evaluable) {
    c = 0.3;
  } else if (!config_.criteria.pitch) {
    c = d.note.midi == e.midi ? 0.0 : kPitchHintCost;
  } else {
    const int diff = std::abs(d.note.midi - e.midi);
    c = diff == 0 ? 0.0 : diff % 12 == 0 ? 0.35 : 0.85;
  }
  if (d.note.average_confidence < config_.min_confidence) c += 0.2;
  return c;
}

void PerformanceEvaluator::setResult(int i, NoteResult r) {
  auto& old = results_[static_cast<size_t>(i)];
  const bool changed = old.final != r.final || old.pitch != r.pitch || old.timing != r.timing ||
                       old.intonation != r.intonation || old.duration != r.duration ||
                       old.detected_id != r.detected_id || old.detected_midi != r.detected_midi ||
                       std::fabs(old.cents - r.cents) > 0.5 || std::fabs(old.timing_error_ms - r.timing_error_ms) > 1.0 ||
                       std::fabs(old.detected_duration_ms - r.detected_duration_ms) > 20.0;
  if (!changed) return;
  r.revision = ++revision_;
  old = std::move(r);
}

void PerformanceEvaluator::evaluate(int i, int di, bool final, double now_ms) {
  const auto& e = expected_[static_cast<size_t>(i)];
  const Detected& d = detected_[static_cast<size_t>(di)];
  NoteResult r = results_[static_cast<size_t>(i)];
  r.final = final;
  // At the tempo actually played (it may have changed since the start).
  if (config_.mode == PracticeMode::kGuided) r.expected_duration_ms = e.duration_q * msPerQuarter(e.onset_q);
  r.detected_id = d.note.id;
  r.raw_midi = d.note.midi;
  r.confidence = d.note.average_confidence;
  r.reason.clear();
  const double end_ms = d.open ? now_ms : d.offset_ms;
  const auto note_frames = framesBetween(d.onset_ms, end_ms);
  int midi = d.note.midi;
  if (config_.criteria.pitch && config_.score_aware && e.evaluable) midi = resolveWithContext(midi, e.midi, note_frames);
  r.detected_midi = midi;
  r.context_corrected = midi != d.note.midi;
  r.detected_hz = d.note.average_frequency_hz * (r.context_corrected ? std::exp2((midi - d.note.midi) / 12.0) : 1.0);
  const bool guided = config_.mode == PracticeMode::kGuided;

  // Pitch.
  if (!e.evaluable || e.midi < 0) {
    r.pitch = PitchVerdict::kNotEvaluated;
    r.reason = e.exclusion.empty() ? "not evaluated" : e.exclusion;
  } else if (d.note.average_confidence < config_.min_confidence) {
    r.pitch = PitchVerdict::kUncertain;
    r.reason = "low detection confidence";
  } else if (!config_.criteria.pitch) {
    r.pitch = PitchVerdict::kPlayed;
  } else if (midi == e.midi) {
    r.pitch = PitchVerdict::kCorrect;
  } else if ((midi - e.midi) % 12 == 0) {
    r.pitch = PitchVerdict::kOctaveError;
  } else {
    r.pitch = PitchVerdict::kWrongNote;
  }

  // Timing (Guided only, when enabled).
  if (!guided || !config_.criteria.timing || r.pitch == PitchVerdict::kNotEvaluated) {
    r.timing = TimingVerdict::kNotEvaluated;
  } else {
    r.timing_error_ms = (d.onset_q - e.onset_q) * msPerQuarter(e.onset_q);
    const double tol = toleranceMs(e.onset_q);
    const double err = r.timing_error_ms;
    if (r.pitch == PitchVerdict::kUncertain) r.timing = TimingVerdict::kUncertain;
    else if (std::fabs(err) <= tol) r.timing = TimingVerdict::kOnTime;
    else if (err < -config_.significant_timing_factor * tol) r.timing = TimingVerdict::kVeryEarly;
    else if (err < 0) r.timing = TimingVerdict::kEarly;
    else if (err > config_.significant_timing_factor * tol) r.timing = TimingVerdict::kVeryLate;
    else r.timing = TimingVerdict::kLate;
  }

  // Intonation: correct pitch only, mean over the stable part of the note
  // (vibrato averages out; the spread is reported, not penalised).
  r.intonation_frames = 0;
  if (r.pitch != PitchVerdict::kCorrect) {
    r.intonation = IntonationVerdict::kNotEvaluated;
    r.cents = 0.0;
    r.cents_spread = 0.0;
  } else {
    const double shift = std::exp2((midi - d.note.midi) / 12.0);
    std::vector<double> cents;
    for (const auto& f : note_frames) {
      if (!f.voiced || f.frequency_hz <= 0.0) continue;
      if (f.timestamp_ms < d.note.onset_ms + kAttackSkipMs) continue;
      const double c = 1200.0 * std::log2(f.frequency_hz * shift / r.expected_hz);
      if (std::fabs(c) > 70.0) continue;  // transition into a neighbouring note
      cents.push_back(c);
    }
    r.intonation_frames = static_cast<int>(cents.size());
    if (cents.size() < 3) {
      r.intonation = final || !d.open ? IntonationVerdict::kUncertain : IntonationVerdict::kPending;
      r.cents = cents.empty() ? 0.0 : trimmedMean(cents, 0.0, &r.cents_spread);
    } else {
      r.cents = trimmedMean(cents, 0.1, &r.cents_spread);
      const double a = std::fabs(r.cents);
      r.intonation = a <= config_.intonation_excellent_cents ? IntonationVerdict::kExcellent
                     : a <= config_.intonation_good_cents    ? IntonationVerdict::kGood
                     : a <= config_.intonation_fair_cents    ? IntonationVerdict::kFair
                                                             : IntonationVerdict::kPoor;
    }
  }

  // Duration (Guided only, when enabled and the offset is meaningful).
  // Not measured when disabled: the result does not change with the release.
  r.detected_duration_ms = config_.criteria.duration ? end_ms - d.onset_ms : 0.0;
  r.duration_error = 0.0;
  if (!guided || !config_.criteria.duration || r.pitch == PitchVerdict::kNotEvaluated ||
      r.pitch == PitchVerdict::kWrongNote) {
    r.duration = DurationVerdict::kNotEvaluated;
  } else if (r.pitch == PitchVerdict::kUncertain || e.duration_estimated) {
    r.duration = DurationVerdict::kUncertain;
    if (r.reason.empty()) r.reason = "duration estimated by the timeline";
  } else {
    const bool ambiguous_next = e.tie_or_repeat_ambiguous;
    const double exp_ms = r.expected_duration_ms;
    const double tol = std::max(config_.duration_tolerance * exp_ms, config_.duration_tolerance_min_ms);
    r.duration_error = exp_ms > 0.0 ? (r.detected_duration_ms - exp_ms) / exp_ms : 0.0;
    if (d.open) {
      // Still sounding: only "too long" can already be known.
      r.duration = r.detected_duration_ms > exp_ms + tol ? (ambiguous_next ? DurationVerdict::kUncertain
                                                                           : DurationVerdict::kTooLong)
                                                         : DurationVerdict::kPending;
      if (final && r.duration == DurationVerdict::kPending) r.duration = DurationVerdict::kUncertain;
    } else if (ambiguous_next && r.detected_duration_ms > exp_ms + tol) {
      r.duration = DurationVerdict::kUncertain;
      r.reason = "tie or repeated note: not distinguishable";
    } else if (r.detected_duration_ms < exp_ms - tol) {
      r.duration = DurationVerdict::kTooShort;
    } else if (r.detected_duration_ms > exp_ms + tol) {
      r.duration = DurationVerdict::kTooLong;
    } else {
      r.duration = DurationVerdict::kCorrect;
    }
  }

  // Alignment confidence: timing closeness × pitch agreement × detector confidence.
  double closeness = 1.0;
  if (guided) closeness = std::max(0.0, 1.0 - std::fabs(d.onset_q - e.onset_q) / windowQ(i));
  const double agreement = r.pitch == PitchVerdict::kCorrect || r.pitch == PitchVerdict::kPlayed ? 1.0
                           : r.pitch == PitchVerdict::kOctaveError ? 0.7
                           : r.pitch == PitchVerdict::kWrongNote   ? 0.5
                                                                   : 0.6;
  r.alignment_confidence = std::clamp(closeness * agreement * d.note.average_confidence, 0.0, 1.0);
  setResult(i, std::move(r));
}

void PerformanceEvaluator::finaliseMissed(int i) {
  const auto& e = expected_[static_cast<size_t>(i)];
  NoteResult r = results_[static_cast<size_t>(i)];
  r.final = true;
  r.detected_id = -1;
  r.raw_midi = r.detected_midi = -1;
  r.context_corrected = false;
  r.timing = TimingVerdict::kNotEvaluated;
  r.intonation = IntonationVerdict::kNotEvaluated;
  r.duration = DurationVerdict::kNotEvaluated;
  r.cents = r.cents_spread = r.timing_error_ms = r.detected_duration_ms = r.duration_error = 0.0;
  r.alignment_confidence = 0.0;
  r.reason.clear();
  if (!e.evaluable || e.midi < 0) {
    r.pitch = PitchVerdict::kNotEvaluated;
    r.reason = e.exclusion.empty() ? "not evaluated" : e.exclusion;
    setResult(i, std::move(r));
    return;
  }
  r.pitch = PitchVerdict::kMissed;
  // A tie or a repetition after an identical note: a sustained previous note
  // is not a missed note.
  for (int k = i - 1; k >= 0; --k) {
    const auto& p = expected_[static_cast<size_t>(k)];
    if (p.rest) break;
    if (p.tie_or_repeat_ambiguous && p.midi == e.midi) {
      const auto& pr = results_[static_cast<size_t>(k)];
      if (pr.detected_id >= 0 && (pr.pitch == PitchVerdict::kCorrect || pr.pitch == PitchVerdict::kPlayed)) {
        r.pitch = PitchVerdict::kUncertain;
        r.reason = "tie or repeated note: not distinguishable";
      }
    }
    break;
  }
  if (r.pitch == PitchVerdict::kMissed) {
    std::optional<double> from, to;
    if (config_.mode == PracticeMode::kGuided) {
      from = clock_.timeAt(e.onset_q);
      to = clock_.timeAt(e.onset_q + std::max(e.duration_q, 0.25));
      // The last note can end exactly where the clock stopped (end of the
      // range): its end is then the latest evaluated time.
      if (from && !to) to = std::max(*from, last_now_ms_);
    }
    if (from && to) {
      for (const auto& [a, b] : signal_loss_) {
        if (a < *to && b > *from) {
          r.pitch = PitchVerdict::kUncertain;
          r.reason = "microphone signal lost";
        }
      }
      if (r.pitch == PitchVerdict::kMissed) {
        // Sound without a reliable note there: unreliable detection, not a
        // missed note.
        int total = 0, sound = 0;
        for (const auto& f : framesBetween(*from - config_.latency_compensation_ms, *to - config_.latency_compensation_ms)) {
          ++total;
          if (f.status == audio::FrameStatus::kLowConfidence ||
              (f.voiced && f.level_db > f.noise_floor_db + 6.0)) {
            ++sound;
          }
        }
        if (total > 0 && sound * 10 >= total * 4) {
          r.pitch = PitchVerdict::kUncertain;
          r.reason = "sound detected but no reliable pitch";
        }
      }
    }
  }
  setResult(i, std::move(r));
}

void PerformanceEvaluator::finaliseExtra(int di) {
  auto& d = detected_[static_cast<size_t>(di)];
  d.consumed = true;
  if (d.click) {
    ++ignored_;
    return;
  }
  // Audio that arrived only after its time had been declared lost (a capture
  // stall): its notes were already judged uncertain; it is not an extra note.
  for (const auto& [a, b] : signal_loss_) {
    if (d.onset_ms >= a && d.onset_ms <= b) return;
  }
  ExtraNote x;
  x.detected_id = d.note.id;
  x.midi = d.note.midi;
  x.onset_q = d.onset_q;
  x.onset_ms = d.onset_ms;
  x.duration_ms = d.offset_ms - d.onset_ms;
  x.confidence = d.note.average_confidence;
  x.final = true;
  if (config_.mode == PracticeMode::kGuided) {
    x.measure = measureAt(d.onset_q);
    for (const auto& e : expected_) {
      if (e.rest && d.onset_q >= e.onset_q - 1e-9 && d.onset_q < e.onset_q + e.duration_q) x.during_rest = true;
    }
  }
  extras_.push_back(x);
  ++revision_;
}

void PerformanceEvaluator::update(double now_ms) {
  const double started = nowMs();
  last_now_ms_ = std::max(last_now_ms_, now_ms);
  // The open note is re-read every update (its offset moves).
  if (config_.mode == PracticeMode::kFree) {
    alignFree(now_ms);
  } else {
    const auto now_q = clock_.quartersAt(now_ms);
    const auto latest = clock_.latestQuarters();
    if (now_q || latest) align(now_q ? *now_q : *latest, now_ms);
  }
  last_update_ms_ = nowMs() - started;
  max_update_ms_ = std::max(max_update_ms_, last_update_ms_);
}

void PerformanceEvaluator::align(double now_q, double now_ms) {
  // Active detections: unconsumed closed notes, then the open one.
  std::vector<int> det;
  for (size_t k = 0; k < detected_.size(); ++k) {
    if (!detected_[k].consumed) det.push_back(static_cast<int>(k));
  }
  int open_index = -1;
  if (open_) {
    Detected d;
    d.note = *open_;
    d.open = true;
    d.onset_ms = open_->onset_ms - config_.latency_compensation_ms;
    d.offset_ms = now_ms;
    if (const auto q = onsetQuarters(d.onset_ms, now_ms)) {
      d.onset_q = *q;
      detected_.push_back(d);
      open_index = static_cast<int>(detected_.size() - 1);
      det.push_back(open_index);
    }
  }
  // Earliest position a still unfinished expected note can be matched at.
  const double earliest = next_note_ < notes_.size()
                              ? expected_[static_cast<size_t>(notes_[next_note_])].onset_q - windowQ(notes_[next_note_])
                              : kInf;
  {
    std::vector<int> keep;
    for (int k : det) {
      const auto& d = detected_[static_cast<size_t>(k)];
      if (d.onset_q < earliest && !d.open) finaliseExtra(k);
      else keep.push_back(k);
    }
    det.swap(keep);
  }
  // Active expected notes: window opened, not final.
  std::vector<int> act;
  for (size_t p = next_note_; p < notes_.size() && act.size() < kMaxActive; ++p) {
    const int i = notes_[p];
    if (expected_[static_cast<size_t>(i)].onset_q - windowQ(i) > now_q) break;
    act.push_back(i);
  }
  if (det.size() > kMaxActive) det.resize(kMaxActive);
  const size_t n = act.size(), m = det.size();
  std::vector<Match> path;
  if (n > 0) {
    // Monotonic alignment: dp[a][b] = cost of the first a expected and b detected.
    std::vector<double> dp((n + 1) * (m + 1), kInf);
    std::vector<uint8_t> from((n + 1) * (m + 1), 0);
    auto at = [m](size_t a, size_t b) { return a * (m + 1) + b; };
    auto skipDetected = [&](size_t b) {
      const auto& d = detected_[static_cast<size_t>(det[b])];
      if (d.click) return 0.15;
      const double dur = (d.open ? now_ms : d.offset_ms) - d.onset_ms;
      return 0.9 * std::clamp(dur / 150.0, 0.3, 1.0);
    };
    dp[at(0, 0)] = 0.0;
    for (size_t a = 0; a <= n; ++a) {
      for (size_t b = 0; b <= m; ++b) {
        const double here = dp[at(a, b)];
        if (here == kInf) continue;
        if (a < n && here + 1.0 < dp[at(a + 1, b)]) {
          dp[at(a + 1, b)] = here + 1.0;
          from[at(a + 1, b)] = 1;
        }
        if (b < m && here + skipDetected(b) < dp[at(a, b + 1)]) {
          dp[at(a, b + 1)] = here + skipDetected(b);
          from[at(a, b + 1)] = 2;
        }
        if (a < n && b < m) {
          const int i = act[a];
          const auto& d = detected_[static_cast<size_t>(det[b])];
          const double dq = std::fabs(d.onset_q - expected_[static_cast<size_t>(i)].onset_q);
          const double w = windowQ(i);
          if (dq <= w) {
            double c = here + timingCostWeight() * dq / w + pitchCost(i, d);
            // A different pitch far outside the timing limit is not this
            // note played badly but a missed note and an extra one (only
            // when both are graded).
            const auto& e = expected_[static_cast<size_t>(i)];
            if (config_.criteria.pitch && config_.criteria.timing && e.midi >= 0 && e.evaluable && std::abs(d.note.midi - e.midi) % 12 != 0 &&
                dq * msPerQuarter(e.onset_q) > config_.significant_timing_factor * toleranceMs(e.onset_q)) {
              c += 0.6;
            }
            if (c < dp[at(a + 1, b + 1)]) {
              dp[at(a + 1, b + 1)] = c;
              from[at(a + 1, b + 1)] = 3;
            }
          }
        }
      }
    }
    size_t a = n, b = m;
    while (a > 0 || b > 0) {
      const uint8_t f = from[at(a, b)];
      if (f == 3) {
        path.push_back({act[a - 1], det[b - 1]});
        --a;
        --b;
      } else if (f == 1) {
        path.push_back({act[a - 1], -1});
        --a;
      } else {
        path.push_back({-1, det[b - 1]});
        --b;
      }
    }
    std::reverse(path.begin(), path.end());
  }
  // Finalise in order while possible; provisional results for the rest.
  bool finalising = true;
  std::vector<int> unmatched_before;  // detections skipped before the current point
  for (const auto& mt : path) {
    if (mt.expected < 0) {
      if (!detected_[static_cast<size_t>(mt.detected)].open) unmatched_before.push_back(mt.detected);
      continue;
    }
    const int i = mt.expected;
    const auto& e = expected_[static_cast<size_t>(i)];
    const double end_q = e.onset_q + windowQ(i) + settleQ(e.onset_q);
    bool done = finalising && now_q >= end_q;
    if (done && mt.detected >= 0 && config_.criteria.duration) {
      const auto& d = detected_[static_cast<size_t>(mt.detected)];
      // Wait for the note's end unless it is already far too long. Only
      // when durations are graded: nothing else depends on the release.
      const double limit_q = e.onset_q + e.duration_q * (1.0 + config_.duration_tolerance) + windowQ(i);
      if (d.open && now_q < limit_q) done = false;
    }
    if (done) {
      for (int k : unmatched_before) finaliseExtra(k);
      unmatched_before.clear();
      if (mt.detected >= 0) {
        evaluate(i, mt.detected, true, now_ms);
        auto& d = detected_[static_cast<size_t>(mt.detected)];
        d.consumed = true;
        if (d.open) {
          // Keep the open note matched: when it completes it must not come
          // back as a new detection.
          last_note_id_ = std::max(last_note_id_, d.note.id);
          open_.reset();
        }
      } else {
        finaliseMissed(i);
      }
      ++next_note_;
    } else {
      finalising = false;
      if (mt.detected >= 0) {
        evaluate(i, mt.detected, false, now_ms);
      } else {
        NoteResult r = results_[static_cast<size_t>(i)];
        r = NoteResult{};
        r.index = i;
        r.expected_hz = results_[static_cast<size_t>(i)].expected_hz;
        r.expected_duration_ms = results_[static_cast<size_t>(i)].expected_duration_ms;
        setResult(i, std::move(r));
      }
    }
  }
  // Expected notes whose window closed without entering the alignment
  // (nothing active at all) are missed.
  while (next_note_ < notes_.size()) {
    const int i = notes_[next_note_];
    const auto& e = expected_[static_cast<size_t>(i)];
    if (now_q < e.onset_q + windowQ(i) + settleQ(e.onset_q)) break;
    if (std::find(act.begin(), act.end(), i) != act.end()) break;
    finaliseMissed(i);
    ++next_note_;
  }
  // Remove the temporary open entry (it is re-created next update).
  if (open_index >= 0 && !detected_[static_cast<size_t>(open_index)].consumed) {
    detected_.erase(detected_.begin() + open_index);
  } else if (open_index >= 0) {
    // Consumed open note: keep it consumed, with the final offset unknown.
  }
  // Current expected note: the one sounding at the clock position, else the next.
  current_ = -1;
  for (int i : notes_) {
    const auto& e = expected_[static_cast<size_t>(i)];
    if (now_q < e.onset_q + e.duration_q) {
      current_ = i;
      break;
    }
  }
  // Drop old frames no unfinished note needs.
  if (next_note_ < notes_.size() && !frames_.empty()) {
    if (const auto t = clock_.timeAt(expected_[static_cast<size_t>(notes_[next_note_])].onset_q)) {
      while (!frames_.empty() && frames_.front().timestamp_ms < *t - 10'000.0) frames_.pop_front();
    }
  }
}

void PerformanceEvaluator::alignFree(double now_ms) {
  std::vector<int> det;
  for (size_t k = 0; k < detected_.size(); ++k) {
    if (!detected_[k].consumed) det.push_back(static_cast<int>(k));
  }
  int open_index = -1;
  if (open_) {
    Detected d;
    d.note = *open_;
    d.open = true;
    d.onset_ms = open_->onset_ms - config_.latency_compensation_ms;
    d.offset_ms = now_ms;
    detected_.push_back(d);
    open_index = static_cast<int>(detected_.size() - 1);
    det.push_back(open_index);
  }
  std::vector<int> act;
  for (size_t p = next_note_; p < notes_.size() && act.size() < static_cast<size_t>(kFreeLookahead); ++p) {
    act.push_back(notes_[p]);
  }
  if (det.size() > kMaxActive) det.resize(kMaxActive);
  const size_t n = act.size(), m = det.size();
  std::vector<Match> path;
  if (n > 0 && m > 0) {
    std::vector<double> dp((n + 1) * (m + 1), kInf);
    std::vector<uint8_t> from((n + 1) * (m + 1), 0);
    auto at = [m](size_t a, size_t b) { return a * (m + 1) + b; };
    auto skipDetected = [&](size_t b) {
      const auto& d = detected_[static_cast<size_t>(det[b])];
      const double dur = (d.open ? now_ms : d.offset_ms) - d.onset_ms;
      return 0.7 * std::clamp(dur / 150.0, 0.3, 1.0);
    };
    dp[at(0, 0)] = 0.0;
    for (size_t a = 0; a <= n; ++a) {
      for (size_t b = 0; b <= m; ++b) {
        const double here = dp[at(a, b)];
        if (here == kInf) continue;
        // Skipping an expected note costs only before a later match; the
        // unplayed tail is free (handled by taking the best final column).
        if (a < n && here + 0.8 < dp[at(a + 1, b)]) {
          dp[at(a + 1, b)] = here + 0.8;
          from[at(a + 1, b)] = 1;
        }
        if (b < m && here + skipDetected(b) < dp[at(a, b + 1)]) {
          dp[at(a, b + 1)] = here + skipDetected(b);
          from[at(a, b + 1)] = 2;
        }
        if (a < n && b < m) {
          const double c = here + pitchCost(act[a], detected_[static_cast<size_t>(det[b])]);
          if (c < dp[at(a + 1, b + 1)]) {
            dp[at(a + 1, b + 1)] = c;
            from[at(a + 1, b + 1)] = 3;
          }
        }
      }
    }
    // All detections must be explained; the expected tail may stay unplayed.
    size_t best_a = 0;
    for (size_t a = 0; a <= n; ++a) {
      if (dp[at(a, m)] < dp[at(best_a, m)] - 1e-12) best_a = a;
    }
    size_t a = best_a, b = m;
    while (a > 0 || b > 0) {
      const uint8_t f = from[at(a, b)];
      if (f == 3) {
        path.push_back({act[a - 1], det[b - 1]});
        --a;
        --b;
      } else if (f == 1) {
        path.push_back({act[a - 1], -1});
        --a;
      } else {
        path.push_back({-1, det[b - 1]});
        --b;
      }
    }
    std::reverse(path.begin(), path.end());
  }
  // The last matched expected note in the path; everything before the
  // previous match is settled.
  int last_match_pos = -1, prev_match_pos = -1;
  for (size_t k = 0; k < path.size(); ++k) {
    if (path[k].expected >= 0 && path[k].detected >= 0) {
      prev_match_pos = last_match_pos;
      last_match_pos = static_cast<int>(k);
    }
  }
  std::vector<int> unmatched_before;
  for (size_t k = 0; k < path.size(); ++k) {
    const auto& mt = path[k];
    if (mt.expected < 0) {
      if (!detected_[static_cast<size_t>(mt.detected)].open) unmatched_before.push_back(mt.detected);
      continue;
    }
    const bool settled = static_cast<int>(k) <= prev_match_pos ||
                         (static_cast<int>(k) < last_match_pos && mt.detected < 0);
    const bool closed = mt.detected < 0 || !detected_[static_cast<size_t>(mt.detected)].open;
    if (settled && closed) {
      for (int x : unmatched_before) finaliseExtra(x);
      unmatched_before.clear();
      if (mt.detected >= 0) {
        evaluate(mt.expected, mt.detected, true, now_ms);
        detected_[static_cast<size_t>(mt.detected)].consumed = true;
      } else {
        finaliseMissed(mt.expected);
      }
      ++next_note_;
    } else if (mt.detected >= 0) {
      evaluate(mt.expected, mt.detected, false, now_ms);
    }
  }
  if (open_index >= 0) detected_.erase(detected_.begin() + open_index);
  // Current: the first expected note after the last match.
  current_ = -1;
  int after = -1;
  for (const auto& mt : path) {
    if (mt.expected >= 0 && mt.detected >= 0) after = mt.expected;
  }
  for (size_t p = next_note_; p < notes_.size(); ++p) {
    if (notes_[p] > after) {
      current_ = notes_[p];
      break;
    }
  }
  if (after < 0 && next_note_ < notes_.size()) current_ = notes_[next_note_];
}

void PerformanceEvaluator::finish(double now_ms) {
  update(now_ms);
  if (config_.mode == PracticeMode::kGuided) {
    // Everything still pending: matches become final, the rest missed.
    const auto q = clock_.latestQuarters();
    const double now_q = q ? *q : 0.0;
    // A note still sounding when the session ends (typically the last one,
    // held): it is judged like during the session (pitch, timing), with an
    // unknown end (duration uncertain), never discarded as missed.
    if (open_) {
      Detected d;
      d.note = *open_;
      d.open = true;
      d.onset_ms = open_->onset_ms - config_.latency_compensation_ms;
      d.offset_ms = now_ms;
      if (const auto oq = onsetQuarters(d.onset_ms, now_ms)) {
        d.onset_q = *oq;
        detected_.push_back(d);
      }
      last_note_id_ = std::max(last_note_id_, open_->id);
      open_.reset();
    }
    std::vector<int> det;
    for (size_t k = 0; k < detected_.size(); ++k) {
      if (!detected_[k].consumed) det.push_back(static_cast<int>(k));
    }
    std::vector<bool> used(detected_.size(), false);
    for (; next_note_ < notes_.size(); ++next_note_) {
      const int i = notes_[next_note_];
      const auto& r = results_[static_cast<size_t>(i)];
      const auto& e = expected_[static_cast<size_t>(i)];
      int match = -1;
      for (int k : det) {
        if (detected_[static_cast<size_t>(k)].note.id == r.detected_id && !used[static_cast<size_t>(k)]) match = k;
      }
      if (match >= 0) {
        used[static_cast<size_t>(match)] = true;
        evaluate(i, match, true, now_ms);
        detected_[static_cast<size_t>(match)].consumed = true;
      } else if (e.onset_q <= now_q + 1e-9) {
        finaliseMissed(i);
      } else {
        // Never reached (session stopped early): not evaluated.
        NoteResult x = results_[static_cast<size_t>(i)];
        x.final = true;
        x.pitch = PitchVerdict::kNotEvaluated;
        x.timing = TimingVerdict::kNotEvaluated;
        x.intonation = IntonationVerdict::kNotEvaluated;
        x.duration = DurationVerdict::kNotEvaluated;
        x.reason = "not reached";
        setResult(i, std::move(x));
      }
    }
    for (int k : det) {
      if (!detected_[static_cast<size_t>(k)].consumed) finaliseExtra(k);
    }
  } else {
    std::vector<bool> settled(expected_.size(), false);
    for (; next_note_ < notes_.size(); ++next_note_) {
      const int i = notes_[next_note_];
      const auto& r = results_[static_cast<size_t>(i)];
      int match = -1;
      for (size_t k = 0; k < detected_.size(); ++k) {
        if (!detected_[k].consumed && detected_[k].note.id == r.detected_id) match = static_cast<int>(k);
      }
      if (match >= 0) {
        evaluate(i, match, true, now_ms);
        detected_[static_cast<size_t>(match)].consumed = true;
      } else {
        // Free practice ended before this note: not reached.
        NoteResult x = results_[static_cast<size_t>(i)];
        x.final = true;
        x.pitch = PitchVerdict::kNotEvaluated;
        x.timing = TimingVerdict::kNotEvaluated;
        x.intonation = IntonationVerdict::kNotEvaluated;
        x.duration = DurationVerdict::kNotEvaluated;
        x.reason = "not reached";
        setResult(i, std::move(x));
      }
    }
    for (size_t k = 0; k < detected_.size(); ++k) {
      if (!detected_[k].consumed) finaliseExtra(static_cast<int>(k));
    }
  }
  open_.reset();
  current_ = -1;
}

// --- scoring --------------------------------------------------------------------------

PerformanceSummary PerformanceEvaluator::summary() const {
  PerformanceSummary s;
  s.criteria = config_.criteria;
  std::vector<MeasureSummary> per;
  auto measureOf = [&](int number) -> MeasureSummary& {
    for (auto& m : per) {
      if (m.number == number) return m;
    }
    per.push_back({});
    per.back().number = number;
    return per.back();
  };
  for (const auto& m : measures_) measureOf(m.number);
  std::vector<double> timing, cents;
  for (int i : notes_) {
    const auto& e = expected_[static_cast<size_t>(i)];
    const auto& r = results_[static_cast<size_t>(i)];
    auto& ms = measureOf(e.measure);
    ++s.expected_notes;
    ++ms.expected;
    if (!r.final) {
      ++s.pending;
      continue;
    }
    switch (r.pitch) {
      case PitchVerdict::kCorrect: ++s.correct; ++ms.correct; break;
      case PitchVerdict::kWrongNote: ++s.wrong; ++ms.wrong; break;
      case PitchVerdict::kOctaveError: ++s.octave_errors; ++ms.octave; break;
      case PitchVerdict::kMissed: ++s.missed; ++ms.missed; break;
      case PitchVerdict::kUncertain: ++s.uncertain; ++ms.uncertain; break;
      case PitchVerdict::kNotEvaluated: ++s.excluded; ++ms.excluded; break;
      case PitchVerdict::kPlayed: ++s.played; ++ms.played; break;
      case PitchVerdict::kPending: ++s.pending; break;
    }
    if (r.context_corrected) ++s.context_corrections;
    switch (r.timing) {
      case TimingVerdict::kOnTime: ++s.on_time; break;
      case TimingVerdict::kEarly: ++s.early; ++ms.early; break;
      case TimingVerdict::kVeryEarly: ++s.very_early; ++ms.early; break;
      case TimingVerdict::kLate: ++s.late; ++ms.late; break;
      case TimingVerdict::kVeryLate: ++s.very_late; ++ms.late; break;
      default: break;
    }
    if (r.timing != TimingVerdict::kNotEvaluated && r.timing != TimingVerdict::kUncertain &&
        r.timing != TimingVerdict::kPending) {
      timing.push_back(r.timing_error_ms);
    }
    if (r.intonation == IntonationVerdict::kFair || r.intonation == IntonationVerdict::kPoor) ++ms.intonation_problems;
    if (r.intonation >= IntonationVerdict::kExcellent && r.intonation <= IntonationVerdict::kPoor) cents.push_back(r.cents);
    if (r.duration == DurationVerdict::kTooShort) ++ms.short_notes;
    if (r.duration == DurationVerdict::kTooLong) ++ms.long_notes;
  }
  for (const auto& x : extras_) {
    ++s.extra_notes;
    if (x.measure > 0) ++measureOf(x.measure).extras;
  }
  s.ignored_clicks = 0;
  for (const auto& d : detected_) s.ignored_clicks += d.consumed && d.click;
  for (auto& m : per) m.evaluated = m.correct + m.wrong + m.octave + m.missed + m.played;
  std::sort(per.begin(), per.end(), [](const auto& a, const auto& b) { return a.number < b.number; });
  per.erase(std::remove_if(per.begin(), per.end(), [](const auto& m) { return m.number <= 0 && m.expected == 0 && m.extras == 0; }),
            per.end());
  s.measures = std::move(per);
  s.evaluated_notes = s.correct + s.wrong + s.octave_errors + s.missed + s.played;
  s.coverage = s.expected_notes > 0 ? static_cast<double>(s.evaluated_notes) / s.expected_notes : 0.0;

  const int min_n = config_.min_metric_notes;
  const bool guided = config_.mode == PracticeMode::kGuided;
  const auto& on = config_.criteria;
  // A missed note counts once, against the first enabled criterion: normally
  // Pitch; without it an attack that never came is not on time, and in a
  // duration-only session the note was not held.
  const bool timing_counts_missed = !on.pitch;
  const bool duration_counts_missed = !on.pitch && !on.timing;
  // Disabled criteria have no weight. A metric without weight (intonation by
  // default) is reported but does not change the overall score.
  auto metric = [&](int good, int measured, double weight, bool enabled) {
    Metric m;
    m.enabled = enabled;
    if (!enabled) return m;
    m.weight = weight;
    m.measured = measured;
    m.good = good;
    m.available = measured >= min_n;
    m.percent = measured > 0 ? 100.0 * good / measured : 0.0;
    return m;
  };
  s.pitch = metric(s.correct, s.evaluated_notes, config_.weight_pitch, on.pitch);
  {
    // Attacks that were played (any pitch) and timed.
    int good = 0, measured = timing_counts_missed ? s.missed : 0;
    for (int i : notes_) {
      const auto& r = results_[static_cast<size_t>(i)];
      if (!r.final) continue;
      if (r.timing >= TimingVerdict::kOnTime && r.timing <= TimingVerdict::kVeryLate) {
        ++measured;
        good += r.timing == TimingVerdict::kOnTime;
      }
    }
    s.rhythm = metric(good, measured, config_.weight_rhythm, guided && on.timing);
  }
  {
    int good = 0, measured = 0;
    for (int i : notes_) {
      const auto& r = results_[static_cast<size_t>(i)];
      if (!r.final) continue;
      if (r.intonation >= IntonationVerdict::kExcellent && r.intonation <= IntonationVerdict::kPoor) {
        ++measured;
        good += std::fabs(r.cents) <= config_.intonation_tolerance_cents;
      }
    }
    s.intonation = metric(good, measured, config_.weight_intonation, on.pitch);
  }
  {
    int good = 0, measured = duration_counts_missed ? s.missed : 0;
    for (int i : notes_) {
      const auto& r = results_[static_cast<size_t>(i)];
      if (!r.final) continue;
      if (r.duration >= DurationVerdict::kCorrect && r.duration <= DurationVerdict::kTooLong) {
        ++measured;
        good += r.duration == DurationVerdict::kCorrect;
      }
    }
    s.duration = metric(good, measured, config_.weight_duration, guided && on.duration);
  }
  s.mean_timing_error_ms = timing.empty() ? 0.0 : std::accumulate(timing.begin(), timing.end(), 0.0) / timing.size();
  s.mean_cents = cents.empty() ? 0.0 : std::accumulate(cents.begin(), cents.end(), 0.0) / cents.size();

  // Overall: weighted mean of the available metrics; the weights of the
  // unavailable ones are redistributed proportionally (reported). Disabled
  // criteria have no weight, so this is the normalised mean of the enabled.
  double total = 0.0, available = 0.0;
  std::ostringstream note;
  for (Metric* m : {&s.pitch, &s.rhythm, &s.intonation, &s.duration}) {
    total += m->weight;
    if (m->available) available += m->weight;
  }
  if (available > 0.0) {
    double sum = 0.0;
    for (Metric* m : {&s.pitch, &s.rhythm, &s.intonation, &s.duration}) {
      m->effective_weight = m->available ? 100.0 * m->weight / available : 0.0;
      sum += m->effective_weight * m->percent / 100.0;
    }
    const int played = s.correct + s.wrong + s.octave_errors + s.played;
    // An extra note is an unexpected pitch or attack, not a duration error.
    if (on.pitch || on.timing) s.extra_penalty = std::min(config_.extra_penalty_max,
                               config_.extra_penalty_scale * s.extra_notes / std::max(1, played + s.extra_notes));
    s.overall = std::clamp(sum - s.extra_penalty, 0.0, 100.0);
    if (available < total - 1e-9) {
      note << "Weights redistributed: ";
      bool first = true;
      const char* names[] = {"pitch", "rhythm", "intonation", "duration"};
      int k = 0;
      for (Metric* m : {&s.pitch, &s.rhythm, &s.intonation, &s.duration}) {
        if (m->weight > 0.0) {
          note << (first ? "" : ", ") << names[k] << " "
               << (m->available ? std::to_string(static_cast<int>(std::lround(m->effective_weight))) + "%"
                                : std::string("unavailable"));
          first = false;
        }
        ++k;
      }
    }
  }
  s.weight_note = note.str();
  const Metric& primary = on.pitch ? s.pitch : on.timing ? s.rhythm : s.duration;
  s.insufficient_data = available <= 0.0 || !primary.available || s.evaluated_notes < config_.min_evaluated_notes ||
                        s.coverage < config_.min_coverage;
  if (s.insufficient_data) s.overall = 0.0;
  return s;
}

}  // namespace navasync::practice
