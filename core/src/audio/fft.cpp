#include "fft.hpp"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace navasync::audio::detail {

bool isPowerOfTwo(size_t n) noexcept { return n >= 1 && (n & (n - 1)) == 0; }

size_t nextPowerOfTwo(size_t n) noexcept {
  size_t p = 1;
  while (p < n) p <<= 1;
  return p;
}

Fft::Fft(size_t size) : n_(size) {
  if (size < 2 || !isPowerOfTwo(size)) throw std::invalid_argument("FFT size must be a power of two");
  constexpr double kPi = 3.14159265358979323846;
  twiddles_.resize(n_ / 2);
  for (size_t k = 0; k < n_ / 2; ++k) {
    const double a = -2.0 * kPi * static_cast<double>(k) / static_cast<double>(n_);
    twiddles_[k] = {std::cos(a), std::sin(a)};
  }
  size_t bits = 0;
  while ((size_t{1} << bits) < n_) ++bits;
  reversed_.resize(n_);
  for (size_t i = 0; i < n_; ++i) {
    size_t r = 0;
    for (size_t b = 0; b < bits; ++b) r |= ((i >> b) & 1U) << (bits - 1 - b);
    reversed_[i] = r;
  }
}

void Fft::transform(std::vector<std::complex<double>>& data, bool inverse) const {
  if (data.size() != n_) throw std::invalid_argument("FFT buffer size mismatch");
  for (size_t i = 0; i < n_; ++i) {
    if (i < reversed_[i]) std::swap(data[i], data[reversed_[i]]);
  }
  for (size_t len = 2; len <= n_; len <<= 1) {
    const size_t half = len / 2;
    const size_t step = n_ / len;
    for (size_t start = 0; start < n_; start += len) {
      for (size_t k = 0; k < half; ++k) {
        std::complex<double> w = twiddles_[k * step];
        if (inverse) w = std::conj(w);
        const std::complex<double> u = data[start + k];
        const std::complex<double> v = data[start + k + half] * w;
        data[start + k] = u + v;
        data[start + k + half] = u - v;
      }
    }
  }
  if (inverse) {
    const double scale = 1.0 / static_cast<double>(n_);
    for (auto& z : data) z *= scale;
  }
}

Correlator::Correlator(size_t frame_size)
    : frame_(frame_size), wide_(nextPowerOfTwo(2 * frame_size)), narrow_(nextPowerOfTwo(frame_size)) {}

void Correlator::autocorrelation(const float* x, std::vector<double>& out) {
  const size_t n = wide_.size();
  a_.assign(n, {0.0, 0.0});
  for (size_t i = 0; i < frame_; ++i) a_[i] = {static_cast<double>(x[i]), 0.0};
  wide_.transform(a_, false);
  for (auto& z : a_) z = {std::norm(z), 0.0};
  wide_.transform(a_, true);
  out.resize(frame_);
  for (size_t t = 0; t < frame_; ++t) out[t] = a_[t].real();
}

void Correlator::halfWindowCorrelation(const float* x, std::vector<double>& out) {
  // c(τ) = Σ_j a_j x_{j+τ} with a = first W samples. With an FFT of size
  // M >= N, j + τ <= W - 1 + W = N - 1 < M: the circular correlation equals
  // the linear one for every τ in 0..W.
  const size_t m = narrow_.size();
  const size_t w = frame_ / 2;
  a_.assign(m, {0.0, 0.0});
  b_.assign(m, {0.0, 0.0});
  for (size_t i = 0; i < w; ++i) a_[i] = {static_cast<double>(x[i]), 0.0};
  for (size_t i = 0; i < frame_; ++i) b_[i] = {static_cast<double>(x[i]), 0.0};
  narrow_.transform(a_, false);
  narrow_.transform(b_, false);
  for (size_t k = 0; k < m; ++k) a_[k] = std::conj(a_[k]) * b_[k];
  narrow_.transform(a_, true);
  out.resize(w + 1);
  for (size_t t = 0; t <= w; ++t) out[t] = a_[t].real();
}

}  // namespace navasync::audio::detail
