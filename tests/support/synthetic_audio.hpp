#pragma once

// Deterministic synthetic audio for pitch detection tests and benchmarks
// (step 23.8). No recordings are stored: every signal is generated from a
// formula and a fixed random seed.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <random>
#include <vector>

namespace navasync::test::audio {

inline constexpr double kPi = 3.14159265358979323846;

inline double midiHz(double midi, double a4 = 440.0) { return a4 * std::exp2((midi - 69.0) / 12.0); }

/// Harmonic tone: amplitude `amp` for the sum, partial k has relative
/// weight `weights[k-1]` (normalised so the peak stays near `amp`).
inline std::vector<float> tone(double hz, double seconds, double rate, double amp = 0.5,
                               std::vector<double> weights = {1.0}, double phase = 0.0) {
  const size_t n = static_cast<size_t>(seconds * rate);
  std::vector<float> out(n);
  double norm = 0.0;
  for (double w : weights) norm += std::fabs(w);
  if (norm <= 0) norm = 1;
  for (size_t i = 0; i < n; ++i) {
    const double t = static_cast<double>(i) / rate;
    double v = 0.0;
    for (size_t k = 0; k < weights.size(); ++k) {
      v += weights[k] * std::sin(2 * kPi * hz * static_cast<double>(k + 1) * t + phase * static_cast<double>(k + 1));
    }
    out[i] = static_cast<float>(amp * v / norm);
  }
  return out;
}

inline std::vector<float> sine(double hz, double seconds, double rate, double amp = 0.5) {
  return tone(hz, seconds, rate, amp);
}

/// Sawtooth-like spectrum (1/k), `partials` harmonics.
inline std::vector<double> sawWeights(int partials) {
  std::vector<double> w;
  for (int k = 1; k <= partials; ++k) w.push_back(1.0 / k);
  return w;
}

/// Weak fundamental: partial 1 at `fundamental`, partials 2..n at 1.
inline std::vector<double> weakFundamentalWeights(double fundamental = 0.1, int partials = 6) {
  std::vector<double> w{fundamental};
  for (int k = 2; k <= partials; ++k) w.push_back(1.0);
  return w;
}

/// Tone whose frequency follows `hz_at(t)` (phase-continuous).
template <typename F>
std::vector<float> modulated(F hz_at, double seconds, double rate, double amp = 0.5,
                             std::vector<double> weights = {1.0}) {
  const size_t n = static_cast<size_t>(seconds * rate);
  std::vector<float> out(n);
  double phase = 0.0, norm = 0.0;
  for (double w : weights) norm += std::fabs(w);
  for (size_t i = 0; i < n; ++i) {
    double v = 0.0;
    for (size_t k = 0; k < weights.size(); ++k) v += weights[k] * std::sin(phase * static_cast<double>(k + 1));
    out[i] = static_cast<float>(amp * v / norm);
    phase += 2 * kPi * hz_at(static_cast<double>(i) / rate) / rate;
  }
  return out;
}

inline std::vector<float> silence(double seconds, double rate) {
  return std::vector<float>(static_cast<size_t>(seconds * rate), 0.0f);
}

/// Gaussian white noise with the given RMS amplitude (fixed seed).
inline std::vector<float> whiteNoise(double seconds, double rate, double rms, uint32_t seed = 12345) {
  std::mt19937 gen(seed);
  std::normal_distribution<double> dist(0.0, rms);
  std::vector<float> out(static_cast<size_t>(seconds * rate));
  for (auto& v : out) v = static_cast<float>(dist(gen));
  return out;
}

inline void mixInto(std::vector<float>& a, const std::vector<float>& b) {
  for (size_t i = 0; i < a.size() && i < b.size(); ++i) a[i] += b[i];
}

inline void append(std::vector<float>& a, const std::vector<float>& b) { a.insert(a.end(), b.begin(), b.end()); }

/// Short linear fades (avoids broadband clicks at note boundaries).
inline void fade(std::vector<float>& s, double rate, double ms = 5.0) {
  const size_t n = std::min(s.size() / 2, static_cast<size_t>(ms * rate / 1000.0));
  for (size_t i = 0; i < n; ++i) {
    const float g = static_cast<float>(i) / static_cast<float>(n);
    s[i] *= g;
    s[s.size() - 1 - i] *= g;
  }
}

/// Hard clipping at ±limit.
inline void clip(std::vector<float>& s, float limit = 1.0f) {
  for (auto& v : s) v = std::clamp(v, -limit, limit);
}

inline double dbToAmp(double db) { return std::pow(10.0, db / 20.0); }

/// One annotated reference note of a synthetic sequence.
struct RefNote {
  int midi;
  double onset_ms;
  double offset_ms;
};

}  // namespace navasync::test::audio
