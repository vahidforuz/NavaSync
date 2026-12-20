#pragma once

// Minimal iterative radix-2 complex FFT used by the pitch algorithms. It is
// private to the audio module (no third-party dependency); twiddle factors
// and the bit-reversal table are computed once per size.

#include <complex>
#include <cstddef>
#include <vector>

namespace navasync::audio::detail {

class Fft {
 public:
  explicit Fft(size_t size);  ///< size must be a power of two >= 2
  size_t size() const noexcept { return n_; }
  /// In-place transform; `inverse` applies the 1/N scaling.
  void transform(std::vector<std::complex<double>>& data, bool inverse) const;

 private:
  size_t n_;
  std::vector<std::complex<double>> twiddles_;
  std::vector<size_t> reversed_;
};

bool isPowerOfTwo(size_t n) noexcept;
size_t nextPowerOfTwo(size_t n) noexcept;

/// Correlations computed with one FFT size, reused frame after frame.
class Correlator {
 public:
  /// `frame_size`: number of samples per analysis frame.
  explicit Correlator(size_t frame_size);
  size_t frameSize() const noexcept { return frame_; }

  /// Linear autocorrelation r(τ) = Σ_{j=0}^{N-1-τ} x_j x_{j+τ}, τ = 0..N-1.
  void autocorrelation(const float* x, std::vector<double>& out);

  /// Cross-correlation of the first half with the frame, τ = 0..N/2:
  /// c(τ) = Σ_{j=0}^{W-1} x_j x_{j+τ}, W = N/2 (YIN's integration window).
  void halfWindowCorrelation(const float* x, std::vector<double>& out);

 private:
  size_t frame_;
  Fft wide_;    // 2N: linear autocorrelation without wrap-around
  Fft narrow_;  // N: half-window correlation never wraps
  std::vector<std::complex<double>> a_, b_;
};

}  // namespace navasync::audio::detail
