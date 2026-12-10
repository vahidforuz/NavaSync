#pragma once

#include <string>
#include <vector>

#include <opencv2/core/mat.hpp>

#include "navasync/common/result.hpp"
#include "navasync/preprocessing/pipeline.hpp"

namespace navasync {

enum class ContrastMethod : int {
  kNone = 0,
  /// Linear stretch between two grey-level percentiles (robust min/max).
  kPercentileStretch = 1,
  /// Contrast Limited Adaptive Histogram Equalisation (uneven illumination).
  kClahe = 2,
};

enum class DenoiseMethod : int {
  kNone = 0,
  /// Median filter. Effective on salt-and-pepper noise but a 3x3 median
  /// erases 1-pixel-thick staff lines — only use on high resolution scans.
  kMedian = 1,
  /// Small Gaussian blur; preserves thin lines when sigma <= ~0.8.
  kGaussian = 2,
  /// Edge-preserving bilateral filter.
  kBilateral = 3,
};

enum class BinarizationMethod : int {
  /// Global threshold chosen by Otsu's method.
  kOtsu = 0,
  /// Local mean of a blockSize x blockSize window minus C.
  kAdaptiveMean = 1,
  /// Gaussian-weighted local mean minus C.
  kAdaptiveGaussian = 2,
  /// Sauvola local threshold T = m * (1 + k * (s / R - 1)).
  kSauvola = 3,
};

std::string_view toString(ContrastMethod m) noexcept;
std::string_view toString(DenoiseMethod m) noexcept;
std::string_view toString(BinarizationMethod m) noexcept;

/// All preprocessing parameters. Defaults target 150–600 dpi score scans.
struct PreprocessingConfig {
  // Contrast normalisation.
  ContrastMethod contrast = ContrastMethod::kPercentileStretch;
  double low_percentile = 0.5;    // grey level mapped to black
  double high_percentile = 99.0;  // grey level mapped to white
  double min_stretch_range = 32;  // skip stretching flatter histograms
  double clahe_clip_limit = 2.0;
  int clahe_tile_grid = 8;

  // Grey-level noise reduction.
  DenoiseMethod denoise = DenoiseMethod::kNone;
  int median_kernel = 3;          // odd, >= 3
  double gaussian_sigma = 0.7;
  int bilateral_diameter = 5;
  double bilateral_sigma_color = 30;
  double bilateral_sigma_space = 5;

  // Binarisation.
  BinarizationMethod binarization = BinarizationMethod::kOtsu;
  /// Window for adaptive/Sauvola methods; 0 = automatic (~1/40 of the
  /// shorter image side, at least 15 px, always odd).
  int window_size = 0;
  double adaptive_c = 10.0;
  double sauvola_k = 0.2;
  double sauvola_r = 128.0;

  // Binary clean-up (8-connected components).
  /// Remove isolated ink specks with at most this many pixels (0 = off).
  int despeckle_max_area = 4;
  /// Fill isolated paper holes inside ink with at most this many pixels (0 = off).
  int fill_holes_max_area = 4;

  /// A page whose grey range (0.1–99.9 percentile) is below this is treated
  /// as blank: the binary image is empty and a warning is emitted.
  double blank_page_min_range = 24;

  /// Keep every intermediate image in PreprocessingResult::stages.
  bool keep_intermediates = true;

  [[nodiscard]] Status validate() const;
};

/// Output of the preprocessing pipeline. The input image is never modified.
///
/// Binary convention used by every later stage: CV_8UC1, ink (foreground) =
/// 255, paper (background) = 0.
struct PreprocessingResult {
  cv::Mat gray;        // grey conversion of the input
  cv::Mat normalized;  // after contrast normalisation
  cv::Mat denoised;    // after grey-level noise reduction
  cv::Mat binary;      // final binary image (ink = 255)
  /// Global threshold (Otsu); negative for local methods.
  double threshold = -1.0;
  /// Fraction of ink pixels in `binary`.
  double ink_ratio = 0.0;
  bool blank_page = false;
  std::vector<std::string> warnings;
  /// Ordered intermediate results (if keep_intermediates).
  std::vector<PipelineStageOutput> stages;
};

/// Reusable preprocessing pipeline:
/// grey → contrast normalisation → denoise → binarise → despeckle/fill holes.
class Preprocessor {
 public:
  explicit Preprocessor(PreprocessingConfig config = {});
  [[nodiscard]] const PreprocessingConfig& config() const noexcept { return config_; }

  /// Accepts 8- or 16-bit images with 1, 3 (BGR) or 4 (BGRA) channels.
  [[nodiscard]] Result<PreprocessingResult> run(const cv::Mat& image) const;

 private:
  PreprocessingConfig config_;
};

// ---- individual operations (reusable building blocks) ----------------------

/// Convert to 8-bit single channel (BGR/BGRA weights per ITU-R BT.601).
Result<cv::Mat> toGrayscale(const cv::Mat& image);
Result<cv::Mat> normalizeContrast(const cv::Mat& gray, const PreprocessingConfig& config);
Result<cv::Mat> reduceNoise(const cv::Mat& gray, const PreprocessingConfig& config);
/// Global Otsu binarisation; `threshold` receives the chosen grey level.
Result<cv::Mat> binarizeOtsu(const cv::Mat& gray, double* threshold = nullptr);
Result<cv::Mat> binarizeAdaptive(const cv::Mat& gray, bool gaussian, int window, double c);
Result<cv::Mat> binarizeSauvola(const cv::Mat& gray, int window, double k, double r);
/// Remove 8-connected components of value 255 with area <= max_area.
Result<cv::Mat> removeSmallComponents(const cv::Mat& binary, int max_area);
/// Automatic local window for an image size (odd, >= 15).
int automaticWindowSize(cv::Size size) noexcept;

}  // namespace navasync
