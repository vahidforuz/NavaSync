#include "navasync/audio/pitch_detector.hpp"

#include <limits>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <numeric>
#include <sstream>
#include <stdexcept>

#include "fft.hpp"
#include "navasync/audio/music_math.hpp"

namespace navasync::audio {

// --- names and configuration -------------------------------------------------

const char* algorithmKey(AlgorithmId id) noexcept {
  switch (id) {
    case AlgorithmId::kYin: return "yin";
    case AlgorithmId::kMpm: return "mpm";
  }
  return "unknown";
}

const char* frameStatusKey(FrameStatus s) noexcept {
  switch (s) {
    case FrameStatus::kSilence: return "silence";
    case FrameStatus::kNoise: return "noise";
    case FrameStatus::kLowConfidence: return "low_confidence";
    case FrameStatus::kUnstable: return "unstable";
    case FrameStatus::kStable: return "stable";
  }
  return "unknown";
}

int PitchConfig::effectiveWindow() const noexcept {
  if (window_size > 0) return window_size;
  if (!(sample_rate > 0) || !(min_frequency_hz > 0)) return 2048;
  // Two periods of the lowest frequency, plus the lag margin of the algorithms.
  const double needed = 2.0 * (sample_rate / min_frequency_hz + 3.0);
  return static_cast<int>(std::max<size_t>(1024, detail::nextPowerOfTwo(static_cast<size_t>(std::ceil(needed)))));
}

int PitchConfig::effectiveHop() const noexcept {
  if (hop_size > 0) return hop_size;
  return std::min(1024, std::max(64, effectiveWindow() / 4));
}

std::string PitchConfig::validate() const {
  std::ostringstream why;
  if (!(sample_rate >= 8000.0 && sample_rate <= 192000.0)) why << "sample rate must be 8000-192000 Hz; ";
  if (algorithm != AlgorithmId::kYin && algorithm != AlgorithmId::kMpm) why << "unknown algorithm; ";
  if (!(min_frequency_hz >= 20.0)) why << "minimum frequency must be at least 20 Hz; ";
  if (!(max_frequency_hz > min_frequency_hz * 2.0)) why << "maximum frequency must exceed twice the minimum; ";
  if (!(max_frequency_hz < sample_rate / 4.0)) why << "maximum frequency must stay below a quarter of the sample rate; ";
  if (!(reference_a4 >= 400.0 && reference_a4 <= 480.0)) why << "reference A4 must be 400-480 Hz; ";
  if (!(silence_threshold_db >= -120.0 && silence_threshold_db <= 0.0)) why << "silence threshold must be -120..0 dBFS; ";
  if (!(noise_margin_db >= 0.0 && noise_margin_db <= 40.0)) why << "noise margin must be 0..40 dB; ";
  if (!(confidence_threshold >= 0.0 && confidence_threshold <= 1.0)) why << "confidence threshold must be 0..1; ";
  if (!(stability_cents > 0.0 && stability_cents <= 100.0)) why << "stability must be 0..100 cents; ";
  if (stability_frames < 1 || stability_frames > 16) why << "stability frames must be 1..16; ";
  if (smoothing_frames < 1 || smoothing_frames > 9) why << "smoothing must be 1..9 frames; ";
  if (!(min_note_ms >= 0.0 && min_note_ms <= 2000.0)) why << "minimum note duration must be 0..2000 ms; ";
  if (!(release_ms >= 0.0 && release_ms <= 2000.0)) why << "release must be 0..2000 ms; ";
  if (!(reattack_db > 0.0 && reattack_db <= 60.0)) why << "re-attack threshold must be 0..60 dB; ";
  if (window_size != 0 && (window_size < 256 || window_size > 32768)) why << "window must be 256..32768 samples; ";
  if (hop_size != 0 && (hop_size < 16 || hop_size > effectiveWindow())) why << "hop must be 16..window samples; ";
  if (why.tellp() == 0 && sample_rate > 0 && min_frequency_hz > 0) {
    const int w = effectiveWindow();
    if (w < 2.0 * (sample_rate / min_frequency_hz + 3.0)) {
      why << "window of " << w << " samples is too short for " << min_frequency_hz << " Hz (needs "
          << static_cast<int>(std::ceil(2.0 * (sample_rate / min_frequency_hz + 3.0))) << "); ";
    }
  }
  std::string s = why.str();
  if (s.size() >= 2) s.resize(s.size() - 2);
  return s;
}

// --- note tracker ----------------------------------------------------------------

void NoteTracker::Accumulator::add(const PitchFrame& f, double fractional_midi) {
  if (frames == 0) start_ms = f.timestamp_ms;
  last_ms = f.timestamp_ms;
  ++frames;
  sum_midi += fractional_midi;
  sum_conf += f.confidence;
  const double c = 100.0 * (fractional_midi - midi);
  sum_cents += c;
  sum_cents2 += c * c;
  peak_db = std::max(peak_db, f.level_db);
}

void NoteTracker::Accumulator::merge(const Accumulator& o) {
  if (o.frames == 0) return;
  if (frames == 0) start_ms = o.start_ms;
  last_ms = std::max(last_ms, o.last_ms);
  frames += o.frames;
  sum_midi += o.sum_midi;
  sum_conf += o.sum_conf;
  // Cents are relative to the note; both accumulators share its MIDI value.
  sum_cents += o.sum_cents;
  sum_cents2 += o.sum_cents2;
  peak_db = std::max(peak_db, o.peak_db);
}

void NoteTracker::foldReattack() {
  if (reattack_ && active_) active_->merge(*reattack_);
  reattack_.reset();
}

NoteTracker::NoteTracker(const PitchConfig& config) : config_(config) {
  const double hop_ms = 1000.0 * config.effectiveHop() / config.sample_rate;
  min_frames_ = std::max(2, static_cast<int>(std::ceil(config.min_note_ms / hop_ms)));
  release_frames_ = std::max(1, static_cast<int>(std::ceil(config.release_ms / hop_ms)));
}

void NoteTracker::reset() {
  silent_gap_frames_ = 0;
  rearticulated_ = false;
  rearticulated_midi_ = -1;
  active_.reset();
  candidate_.reset();
  reattack_.reset();
  gap_frames_ = 0;
  recent_levels_.clear();
  next_id_ = 1;
  last_ms_ = 0.0;
}

NoteEvent NoteTracker::finish(const Accumulator& a, double offset_ms) const {
  NoteEvent e;
  e.midi = a.midi;
  e.octave = midiOctave(a.midi);
  e.note_name = midiNoteName(a.midi, config_.prefer_flats);
  e.onset_ms = a.start_ms;
  e.offset_ms = std::max(offset_ms, a.start_ms);
  e.duration_ms = e.offset_ms - e.onset_ms;
  const double n = std::max(1, a.frames);
  e.average_frequency_hz = midiToFrequency(a.sum_midi / n, config_.reference_a4);
  e.average_confidence = a.sum_conf / n;
  e.average_cents = a.sum_cents / n;
  e.pitch_stability_cents = std::sqrt(std::max(0.0, a.sum_cents2 / n - e.average_cents * e.average_cents));
  e.peak_level_db = a.peak_db;
  e.frame_count = a.frames;
  e.reattack = a.reattack;
  return e;
}

void NoteTracker::open(const Accumulator& a) {
  active_ = a;
  recent_levels_.clear();
}

void NoteTracker::push(const PitchFrame& f, std::vector<NoteEvent>& completed) {
  last_ms_ = f.timestamp_ms;
  if (!f.voiced || f.frequency_hz <= 0.0) {
    candidate_.reset();
    foldReattack();
    if (active_) {
      if (gap_frames_ == 0) {
        gap_start_ms_ = f.timestamp_ms;
        silent_gap_frames_ = 0;
      }
      // Actual silence (or the noise floor), not just an unreliable frame.
      if (f.status == FrameStatus::kSilence || f.status == FrameStatus::kNoise) ++silent_gap_frames_;
      if (++gap_frames_ >= release_frames_) {
        auto e = finish(*active_, gap_start_ms_);
        e.id = next_id_++;
        completed.push_back(std::move(e));
        active_.reset();
        gap_frames_ = 0;
      }
    }
    return;
  }
  const double fm = frequencyToMidi(f.frequency_hz, config_.reference_a4);
  const int nearest = static_cast<int>(std::lround(fm));
  // Re-articulation (step 24): a short silent gap inside a note (at least
  // two frames of silence or noise, shorter than the release) followed by
  // sound again is a new attack: the note ends at the gap and the sound
  // after it is a new candidate (flagged as a re-attack on the same pitch).
  if (active_ && gap_frames_ > 0 && silent_gap_frames_ >= 2) {
    auto e = finish(*active_, gap_start_ms_);
    e.id = next_id_++;
    completed.push_back(std::move(e));
    rearticulated_ = true;
    rearticulated_midi_ = active_->midi;
    active_.reset();
    recent_levels_.clear();
  }
  gap_frames_ = 0;
  silent_gap_frames_ = 0;
  if (active_) {
    // Hysteresis: a note keeps its pitch through vibrato up to ±70 cents.
    if (std::fabs(fm - active_->midi) <= 0.70) {
      candidate_.reset();
      // Repeated note (experimental): a sharp level rise after a dip within
      // this note (levels are only collected while the note sounds). Like
      // an onset, it must hold for the minimum note length: a level jump at
      // a legato change to a louder note is not a repetition.
      if (reattack_) {
        reattack_->add(f, fm);
        if (reattack_->frames >= min_frames_) {
          auto e = finish(*active_, reattack_->start_ms);
          e.id = next_id_++;
          completed.push_back(std::move(e));
          open(*reattack_);
          recent_levels_.push_back(f.level_db);
          reattack_.reset();
        }
        return;
      }
      const double valley = recent_levels_.empty()
                                ? f.level_db
                                : *std::min_element(recent_levels_.begin(), recent_levels_.end());
      recent_levels_.push_back(f.level_db);
      while (recent_levels_.size() > 12) recent_levels_.pop_front();
      if (active_->frames >= min_frames_ && f.level_db - valley >= config_.reattack_db) {
        reattack_ = Accumulator{};
        reattack_->midi = active_->midi;
        reattack_->reattack = true;
        reattack_->add(f, fm);
        return;
      }
      active_->add(f, fm);
      return;
    }
  }
  // A pitch change cancels a pending re-attack (it was the transition).
  foldReattack();
  if (!candidate_ || candidate_->midi != nearest) {
    candidate_ = Accumulator{};
    candidate_->midi = nearest;
    candidate_->reattack = rearticulated_ && rearticulated_midi_ == nearest;
  }
  candidate_->add(f, fm);
  if (candidate_->frames >= min_frames_) {
    if (active_) {
      auto e = finish(*active_, candidate_->start_ms);
      e.id = next_id_++;
      completed.push_back(std::move(e));
    }
    open(*candidate_);
    candidate_.reset();
    rearticulated_ = false;
  }
}

void NoteTracker::flush(double time_ms, std::vector<NoteEvent>& completed) {
  foldReattack();
  if (active_) {
    auto e = finish(*active_, gap_frames_ > 0 ? gap_start_ms_ : std::max(time_ms, active_->last_ms));
    e.id = next_id_++;
    completed.push_back(std::move(e));
  }
  active_.reset();
  candidate_.reset();
  gap_frames_ = 0;
}

std::optional<NoteEvent> NoteTracker::current() const {
  if (!active_) return std::nullopt;
  NoteEvent e = finish(*active_, last_ms_);
  e.id = next_id_;
  e.open = true;
  return e;
}

// --- detector ----------------------------------------------------------------------

namespace {
double toDb(double rms) { return rms > 1e-6 ? 20.0 * std::log10(rms) : -120.0; }

int64_t nowNs() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

double median(std::vector<double> v) {
  std::sort(v.begin(), v.end());
  const size_t n = v.size();
  return n % 2 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}
}  // namespace

PitchDetector::PitchDetector(const PitchConfig& config) : config_(config), tracker_(config) {
  if (auto why = config.validate(); !why.empty()) throw std::invalid_argument(why);
  window_ = config.effectiveWindow();
  hop_ = config.effectiveHop();
  algorithm_ = makePitchAlgorithm(config.algorithm, window_, config.sample_rate, config.min_frequency_hz,
                                  config.max_frequency_hz);
  ring_.assign(static_cast<size_t>(window_), 0.0f);
  frame_.assign(static_cast<size_t>(window_), 0.0f);
  // One-pole DC blocker with a ~10 Hz corner (keeps E1 = 41 Hz intact).
  dc_r_ = 1.0 - 2.0 * 3.14159265358979323846 * 10.0 / config.sample_rate;
  voiced_midi_.reserve(32);
  raw_midi_.reserve(32);
}

void PitchDetector::reset() {
  std::fill(ring_.begin(), ring_.end(), 0.0f);
  ring_pos_ = 0;
  filled_ = 0;
  since_last_ = 0;
  dc_x_ = dc_y_ = 0.0;
  anchored_ = false;
  noise_floor_db_ = -90.0;
  voiced_midi_.clear();
  raw_midi_.clear();
  octave_pending_ = 0;
  stats_ = {};
  frame_index_ = 0;
  tracker_.reset();
}

int64_t PitchDetector::monotonicNs(double stream_ms) const noexcept {
  if (!anchored_) return -1;
  const double sample = stream_ms * config_.sample_rate / 1000.0;
  return anchor_ns_ + static_cast<int64_t>((sample - static_cast<double>(anchor_index_)) * 1e9 / config_.sample_rate);
}

double PitchDetector::streamMsAt(int64_t monotonic_ns) const noexcept {
  if (!anchored_) return std::numeric_limits<double>::quiet_NaN();
  const double sample =
      static_cast<double>(anchor_index_) + static_cast<double>(monotonic_ns - anchor_ns_) * config_.sample_rate / 1e9;
  return 1000.0 * sample / config_.sample_rate;
}

double PitchDetector::elapsedMs() const noexcept { return 1000.0 * static_cast<double>(filled_) / config_.sample_rate; }

void PitchDetector::recentSamples(float* out, size_t count) const {
  if (!out) return;
  const size_t n = ring_.size();
  const size_t have = static_cast<size_t>(std::min<int64_t>(filled_, static_cast<int64_t>(n)));
  for (size_t i = 0; i < count; ++i) {
    // i-th of the newest `count`, oldest first.
    const size_t back = count - i;  // 1 = newest
    if (back > have) {
      out[i] = 0.0f;
      continue;
    }
    out[i] = ring_[(ring_pos_ + n - back) % n];
  }
}

void PitchDetector::process(std::span<const float> samples, int64_t timestamp_ns, std::vector<PitchFrame>& frames,
                            std::vector<NoteEvent>& events) {
  if (timestamp_ns >= 0) {
    // Keep the clock monotonic: a block never maps before the previous one.
    if (anchored_) {
      const int64_t predicted =
          anchor_ns_ + static_cast<int64_t>((filled_ - anchor_index_) * 1e9 / config_.sample_rate);
      timestamp_ns = std::max(timestamp_ns, predicted - 50'000'000);  // tolerate 50 ms of jitter
    }
    anchored_ = true;
    anchor_index_ = filled_;
    anchor_ns_ = timestamp_ns;
  }
  const size_t n = ring_.size();
  for (float s : samples) {
    double x = s;
    if (!std::isfinite(x)) {
      x = 0.0;
      ++stats_.invalid_samples;
    }
    // DC blocker: y[n] = x[n] − x[n−1] + R·y[n−1].
    const double y = x - dc_x_ + dc_r_ * dc_y_;
    dc_x_ = x;
    dc_y_ = y;
    ring_[ring_pos_] = static_cast<float>(y);
    ring_pos_ = (ring_pos_ + 1) % n;
    ++filled_;
    ++stats_.samples;
    if (filled_ >= window_ && ++since_last_ >= hop_) {
      since_last_ = 0;
      analyse(frames, events);
    }
  }
}

void PitchDetector::flush(std::vector<NoteEvent>& events) {
  const size_t before = events.size();
  tracker_.flush(1000.0 * (static_cast<double>(filled_) - window_ / 2.0) / config_.sample_rate, events);
  stats_.note_events += static_cast<int64_t>(events.size() - before);
}

void PitchDetector::analyse(std::vector<PitchFrame>& frames, std::vector<NoteEvent>& events) {
  const int64_t started = nowNs();
  const size_t n = ring_.size();
  for (size_t i = 0; i < n; ++i) frame_[i] = ring_[(ring_pos_ + i) % n];
  // Window mean (the DC blocker leaves a slow residue at onsets).
  const double mean = std::accumulate(frame_.begin(), frame_.end(), 0.0) / static_cast<double>(n);
  for (auto& v : frame_) v = static_cast<float>(v - mean);

  PitchFrame f;
  f.index = frame_index_++;
  f.algorithm = config_.algorithm;
  const int64_t centre = filled_ - window_ / 2;
  f.timestamp_ms = 1000.0 * static_cast<double>(centre) / config_.sample_rate;
  // Level of the newest hop (responsive to onsets and releases).
  double sumsq = 0.0, peak = 0.0;
  int clipped = 0;
  for (size_t i = n - static_cast<size_t>(hop_); i < n; ++i) {
    const double v = frame_[i];
    sumsq += v * v;
    peak = std::max(peak, std::fabs(v));
    // Clipping is judged on the raw input level, approximated by the
    // filtered sample (the DC blocker barely changes audio-band peaks).
    if (std::fabs(v) >= 0.985) ++clipped;
  }
  f.level_db = toDb(std::sqrt(sumsq / hop_));
  f.peak = std::min(1.0, peak);
  f.clipped = clipped >= 3;
  if (f.clipped) ++stats_.clipped_frames;

  double confidence = 0.0;
  if (f.level_db < config_.silence_threshold_db) {
    f.status = FrameStatus::kSilence;
  } else if (f.level_db < noise_floor_db_ + config_.noise_margin_db) {
    f.status = FrameStatus::kNoise;
  } else {
    const PitchCandidate c = algorithm_->analyze(frame_);
    confidence = c.confidence;
    f.confidence = c.confidence;
    f.raw_frequency_hz = c.frequency_hz;
    f.lower_octave_confidence = c.lower_octave_confidence;
    f.upper_octave_confidence = c.upper_octave_confidence;
    const bool in_range = c.frequency_hz >= config_.min_frequency_hz && c.frequency_hz <= config_.max_frequency_hz;
    f.status = in_range && c.confidence >= config_.confidence_threshold ? FrameStatus::kUnstable
                                                                        : FrameStatus::kLowConfidence;
  }

  if (f.status == FrameStatus::kUnstable) {
    double m = frequencyToMidi(f.raw_frequency_hz, config_.reference_a4);
    // Octave-jump suppression: a single frame an octave away from the
    // running pitch is folded back; a second one is accepted as a real leap.
    if (raw_midi_.size() >= 2) {
      const double ref = median(raw_midi_);
      const double d = m - ref;
      const double octaves = std::round(d / 12.0);
      if (octaves != 0.0 && std::fabs(octaves) <= 2.0 && std::fabs(d - 12.0 * octaves) < 0.6) {
        if (octave_pending_ == 0) {
          octave_pending_ = 1;
          m -= 12.0 * octaves;
          f.octave_corrected = true;
          ++stats_.octave_corrections;
        } else {
          octave_pending_ = 0;
          raw_midi_.clear();
          voiced_midi_.clear();
        }
      } else {
        octave_pending_ = 0;
      }
    }
    raw_midi_.push_back(m);
    const size_t keep = static_cast<size_t>(config_.smoothing_frames);
    if (raw_midi_.size() > keep) raw_midi_.erase(raw_midi_.begin(), raw_midi_.end() - static_cast<long>(keep));
    const double smoothed = keep > 1 ? median(raw_midi_) : m;
    voiced_midi_.push_back(smoothed);
    const size_t stab = static_cast<size_t>(config_.stability_frames);
    if (voiced_midi_.size() > std::max<size_t>(stab, 16)) voiced_midi_.erase(voiced_midi_.begin());
    f.frequency_hz = midiToFrequency(smoothed, config_.reference_a4);
    const NoteEstimate note = nearestNote(f.frequency_hz, config_.reference_a4, config_.prefer_flats);
    f.voiced = true;
    f.midi = note.midi;
    f.octave = note.octave;
    f.cents = note.cents;
    f.note_name = note.name;
    if (voiced_midi_.size() >= stab) {
      const auto first = voiced_midi_.end() - static_cast<long>(stab);
      const auto [lo, hi] = std::minmax_element(first, voiced_midi_.end());
      bool same_note = true;
      for (auto it = first; it != voiced_midi_.end(); ++it) same_note &= std::lround(*it) == note.midi;
      if (same_note && 100.0 * (*hi - *lo) <= config_.stability_cents) f.status = FrameStatus::kStable;
    }
  } else {
    raw_midi_.clear();
    voiced_midi_.clear();
    octave_pending_ = 0;
    // Noise floor: learnt from frames without clear periodicity only, so a
    // sustained note never raises it. Falls fast, rises slowly.
    if (f.status != FrameStatus::kLowConfidence || confidence < 0.5) {
      const double alpha = f.level_db < noise_floor_db_ ? 0.5 : 0.03;
      noise_floor_db_ += alpha * (std::max(f.level_db, -100.0) - noise_floor_db_);
    }
  }
  f.noise_floor_db = noise_floor_db_;

  switch (f.status) {
    case FrameStatus::kSilence: ++stats_.silence_frames; break;
    case FrameStatus::kNoise: ++stats_.noise_frames; break;
    case FrameStatus::kLowConfidence: ++stats_.low_confidence_frames; break;
    case FrameStatus::kStable: ++stats_.stable_frames; [[fallthrough]];
    case FrameStatus::kUnstable: ++stats_.voiced_frames; break;
  }
  ++stats_.frames;

  const size_t before = events.size();
  tracker_.push(f, events);
  stats_.note_events += static_cast<int64_t>(events.size() - before);

  const int64_t done = nowNs();
  f.processing_ms = static_cast<double>(done - started) / 1e6;
  stats_.total_processing_ms += f.processing_ms;
  stats_.max_processing_ms = std::max(stats_.max_processing_ms, f.processing_ms);
  if (anchored_) {
    const int64_t centre_ns =
        anchor_ns_ + static_cast<int64_t>(static_cast<double>(centre - anchor_index_) * 1e9 / config_.sample_rate);
    f.latency_ms = std::max(0.0, static_cast<double>(done - centre_ns) / 1e6);
  }
  frames.push_back(std::move(f));
}

}  // namespace navasync::audio
