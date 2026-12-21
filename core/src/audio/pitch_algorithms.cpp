// YIN and McLeod (MPM) pitch estimators on a shared FFT correlation core.

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

#include "fft.hpp"
#include "navasync/audio/pitch_algorithm.hpp"

namespace navasync::audio {

namespace {

/// Vertex of the parabola through (−1, a), (0, b), (1, c): offset in −0.5..0.5
/// and the interpolated value.
std::pair<double, double> parabola(double a, double b, double c) {
  const double denom = a - 2.0 * b + c;
  if (std::fabs(denom) < 1e-12) return {0.0, b};
  double offset = 0.5 * (a - c) / denom;
  offset = std::clamp(offset, -0.5, 0.5);
  return {offset, b - 0.25 * (a - c) * offset};
}

/// Best value of `f` (minimum or maximum) within ±2 samples of `lag`, or −1
/// when that neighbourhood is outside [lo, hi].
double bestNear(const std::vector<double>& f, double lag, int lo, int hi, bool minimum) {
  const int c = static_cast<int>(std::lround(lag));
  if (c - 2 < lo || c + 2 > hi) return -1.0;
  double best = f[static_cast<size_t>(c)];
  for (int t = c - 2; t <= c + 2; ++t) {
    best = minimum ? std::min(best, f[static_cast<size_t>(t)]) : std::max(best, f[static_cast<size_t>(t)]);
  }
  return best;
}

struct LagRange {
  int min_lag;
  int max_lag;  // inclusive
};

LagRange lagRange(int frame_size, double sample_rate, double min_hz, double max_hz) {
  if (!(sample_rate > 0) || !(min_hz > 0) || !(max_hz > min_hz)) {
    throw std::invalid_argument("invalid sample rate or frequency range");
  }
  const int half = frame_size / 2;
  const int max_lag = static_cast<int>(std::ceil(sample_rate / min_hz)) + 1;
  const int min_lag = std::max(2, static_cast<int>(std::floor(sample_rate / max_hz)) - 1);
  if (max_lag >= half) {
    throw std::invalid_argument("the analysis window is too short for the lowest frequency");
  }
  if (min_lag + 2 >= max_lag) throw std::invalid_argument("the frequency range is too narrow");
  return {min_lag, max_lag};
}

// --- YIN ----------------------------------------------------------------------
//
// d(τ) = Σ_{j<W} (x_j − x_{j+τ})² = E0 + E(τ) − 2 c(τ), with W = N/2,
// computed with one FFT correlation and prefix sums of x². The cumulative
// mean normalised difference d'(τ) = d(τ)·τ / Σ_{k=1..τ} d(k) removes the
// bias towards τ = 0. The first dip below the absolute threshold is taken
// (then followed down to its local minimum), which favours the fundamental
// over its sub-harmonics; without such a dip the global minimum is
// reported with its (low) confidence. Confidence = 1 − d'(τ).
class Yin final : public PitchAlgorithm {
 public:
  Yin(int frame_size, double sample_rate, double min_hz, double max_hz)
      : frame_(frame_size), rate_(sample_rate), range_(lagRange(frame_size, sample_rate, min_hz, max_hz)),
        correlator_(static_cast<size_t>(frame_size)) {}

  AlgorithmId id() const noexcept override { return AlgorithmId::kYin; }

  PitchCandidate analyze(std::span<const float> frame) override {
    if (static_cast<int>(frame.size()) != frame_) throw std::invalid_argument("frame size mismatch");
    const int w = frame_ / 2;
    correlator_.halfWindowCorrelation(frame.data(), corr_);
    prefix_.assign(static_cast<size_t>(frame_) + 1, 0.0);
    for (int i = 0; i < frame_; ++i) prefix_[i + 1] = prefix_[i] + double(frame[i]) * double(frame[i]);
    const double e0 = prefix_[w];
    const int tmax = range_.max_lag;
    // Computed beyond the search range (up to twice it, within the half
    // window) for the octave-alternative evidence.
    const int text = std::min(w - 1, 2 * tmax + 3);
    cmnd_.assign(static_cast<size_t>(text) + 1, 1.0);
    double running = 0.0;
    for (int t = 1; t <= text; ++t) {
      const double et = prefix_[t + w] - prefix_[t];
      const double d = std::max(0.0, e0 + et - 2.0 * corr_[t]);
      running += d;
      cmnd_[t] = running > 1e-12 ? d * t / running : 1.0;
    }
    constexpr double kThreshold = 0.15;
    int best = -1;
    for (int t = range_.min_lag; t <= tmax; ++t) {
      if (cmnd_[t] < kThreshold) {
        while (t + 1 <= tmax && cmnd_[t + 1] < cmnd_[t]) ++t;
        best = t;
        break;
      }
    }
    if (best < 0) {
      best = range_.min_lag;
      for (int t = range_.min_lag + 1; t <= tmax; ++t) {
        if (cmnd_[t] < cmnd_[best]) best = t;
      }
    }
    // A minimum on the boundary is a period outside the searched range.
    if (best <= range_.min_lag || best >= tmax) return {0.0, std::clamp(1.0 - cmnd_[best], 0.0, 1.0) * 0.5};
    const auto [offset, value] = parabola(cmnd_[best - 1], cmnd_[best], cmnd_[best + 1]);
    const double lag = best + offset;
    PitchCandidate c{rate_ / lag, std::clamp(1.0 - std::max(0.0, value), 0.0, 1.0)};
    const auto conf = [](double d) { return d < 0.0 ? -1.0 : std::clamp(1.0 - d, 0.0, 1.0); };
    c.lower_octave_confidence = conf(bestNear(cmnd_, 2.0 * lag, 2, text, true));
    c.upper_octave_confidence = conf(bestNear(cmnd_, 0.5 * lag, 2, text, true));
    return c;
  }

 private:
  int frame_;
  double rate_;
  LagRange range_;
  detail::Correlator correlator_;
  std::vector<double> corr_, prefix_, cmnd_;
};

// --- MPM ----------------------------------------------------------------------
//
// Normalised square difference n(τ) = 2 r(τ) / m(τ), r the linear
// autocorrelation (FFT), m(τ) = Σ_{j<N−τ} x_j² + x_{j+τ}². Key maxima are the
// highest points between a positive-going and the next negative-going zero
// crossing; the first one reaching k × the highest key maximum is chosen
// (k = 0.90), which suppresses octave-down errors on harmonic-rich tones.
// Confidence ("clarity") = n at that maximum.
class Mpm final : public PitchAlgorithm {
 public:
  Mpm(int frame_size, double sample_rate, double min_hz, double max_hz)
      : frame_(frame_size), rate_(sample_rate), range_(lagRange(frame_size, sample_rate, min_hz, max_hz)),
        correlator_(static_cast<size_t>(frame_size)) {}

  AlgorithmId id() const noexcept override { return AlgorithmId::kMpm; }

  PitchCandidate analyze(std::span<const float> frame) override {
    if (static_cast<int>(frame.size()) != frame_) throw std::invalid_argument("frame size mismatch");
    correlator_.autocorrelation(frame.data(), r_);
    prefix_.assign(static_cast<size_t>(frame_) + 1, 0.0);
    for (int i = 0; i < frame_; ++i) prefix_[i + 1] = prefix_[i] + double(frame[i]) * double(frame[i]);
    const int tmax = range_.max_lag + 1;
    // Beyond the search range for the octave-alternative evidence; the
    // normalisation keeps long lags comparable while ≥ half the frame overlaps.
    const int text = std::min(frame_ / 2, 2 * tmax + 3);
    nsdf_.assign(static_cast<size_t>(std::max(tmax, text)) + 1, 0.0);
    const double total = prefix_[frame_];
    if (total <= 1e-12) return {};
    for (int t = 0; t <= std::max(tmax, text); ++t) {
      const double m = prefix_[frame_ - t] + (total - prefix_[t]);
      nsdf_[t] = m > 1e-12 ? 2.0 * r_[t] / m : 0.0;
    }
    // Key maxima.
    peaks_.clear();
    int t = 1;
    while (t < tmax && nsdf_[t] > 0.0) ++t;  // skip the lobe around τ = 0
    while (t < tmax) {
      while (t < tmax && nsdf_[t] <= 0.0) ++t;  // to the positive-going crossing
      if (t >= tmax) break;
      int best = t;
      while (t < tmax && nsdf_[t] > 0.0) {
        if (nsdf_[t] > nsdf_[best]) best = t;
        ++t;
      }
      if (best > 0 && best < tmax) {
        const auto [offset, value] = parabola(nsdf_[best - 1], nsdf_[best], nsdf_[best + 1]);
        if (best >= range_.min_lag && best <= range_.max_lag) peaks_.push_back({best + offset, value});
      }
    }
    if (peaks_.empty()) return {};
    double highest = 0.0;
    for (const auto& p : peaks_) highest = std::max(highest, p.value);
    constexpr double kCutoff = 0.90;
    for (const auto& p : peaks_) {
      if (p.value >= kCutoff * highest) {
        PitchCandidate c{rate_ / p.lag, std::clamp(p.value, 0.0, 1.0)};
        const auto conf = [](double v) { return v == -1.0 ? -1.0 : std::clamp(v, 0.0, 1.0); };
        c.lower_octave_confidence = conf(bestNear(nsdf_, 2.0 * p.lag, 1, text, false));
        c.upper_octave_confidence = conf(bestNear(nsdf_, 0.5 * p.lag, 1, text, false));
        return c;
      }
    }
    return {};
  }

 private:
  struct Peak { double lag, value; };
  int frame_;
  double rate_;
  LagRange range_;
  detail::Correlator correlator_;
  std::vector<double> r_, prefix_, nsdf_;
  std::vector<Peak> peaks_;
};

}  // namespace

std::unique_ptr<PitchAlgorithm> makePitchAlgorithm(AlgorithmId id, int frame_size, double sample_rate,
                                                   double min_hz, double max_hz) {
  if (frame_size < 64) throw std::invalid_argument("analysis window too short");
  switch (id) {
    case AlgorithmId::kYin: return std::make_unique<Yin>(frame_size, sample_rate, min_hz, max_hz);
    case AlgorithmId::kMpm: return std::make_unique<Mpm>(frame_size, sample_rate, min_hz, max_hz);
  }
  throw std::invalid_argument("unknown pitch algorithm");
}

std::vector<AlgorithmInfo> availableAlgorithms() {
  return {
      {AlgorithmId::kYin, "yin", "YIN",
       "Difference function with cumulative mean normalisation (de Cheveigne & Kawahara 2002). "
       "Monophonic, low cost, default.",
       true, false},
      {AlgorithmId::kMpm, "mpm", "McLeod (MPM)",
       "Normalised square difference with key-maximum picking (McLeod & Wyvill 2005). "
       "Monophonic, low cost.",
       true, false},
  };
}

}  // namespace navasync::audio
