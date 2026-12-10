#include "navasync/preprocessing/preprocessing.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "navasync/common/logging.hpp"

namespace navasync {

std::string_view toString(ContrastMethod m) noexcept {
  switch (m) {
    case ContrastMethod::kNone: return "none";
    case ContrastMethod::kPercentileStretch: return "percentile";
    case ContrastMethod::kClahe: return "clahe";
  }
  return "unknown";
}

std::string_view toString(DenoiseMethod m) noexcept {
  switch (m) {
    case DenoiseMethod::kNone: return "none";
    case DenoiseMethod::kMedian: return "median";
    case DenoiseMethod::kGaussian: return "gaussian";
    case DenoiseMethod::kBilateral: return "bilateral";
  }
  return "unknown";
}

std::string_view toString(BinarizationMethod m) noexcept {
  switch (m) {
    case BinarizationMethod::kOtsu: return "otsu";
    case BinarizationMethod::kAdaptiveMean: return "adaptive-mean";
    case BinarizationMethod::kAdaptiveGaussian: return "adaptive-gaussian";
    case BinarizationMethod::kSauvola: return "sauvola";
  }
  return "unknown";
}

Status PreprocessingConfig::validate() const {
  auto bad = [](const std::string& m) { return Status(makeError(ErrorCode::kInvalidArgument, m)); };
  if (!(low_percentile >= 0 && low_percentile < high_percentile && high_percentile <= 100)) {
    return bad("percentiles must satisfy 0 <= low < high <= 100");
  }
  if (min_stretch_range < 0) return bad("min_stretch_range must be >= 0");
  if (clahe_clip_limit <= 0 || clahe_tile_grid < 1) return bad("invalid CLAHE parameters");
  if (median_kernel < 3 || median_kernel % 2 == 0) return bad("median_kernel must be odd and >= 3");
  if (gaussian_sigma <= 0) return bad("gaussian_sigma must be positive");
  if (bilateral_diameter < 1 || bilateral_sigma_color <= 0 || bilateral_sigma_space <= 0) {
    return bad("invalid bilateral parameters");
  }
  if (window_size != 0 && (window_size < 3 || window_size % 2 == 0)) {
    return bad("window_size must be 0 (auto) or odd and >= 3");
  }
  if (sauvola_k <= 0 || sauvola_k >= 1 || sauvola_r <= 0) return bad("invalid Sauvola parameters");
  if (despeckle_max_area < 0 || fill_holes_max_area < 0) return bad("clean-up areas must be >= 0");
  if (blank_page_min_range < 0) return bad("blank_page_min_range must be >= 0");
  return okStatus();
}

namespace {

Status requireGray8(const cv::Mat& m, const char* what) {
  if (m.empty()) return makeError(ErrorCode::kInvalidArgument, std::string(what) + ": empty image");
  if (m.type() != CV_8UC1) {
    return makeError(ErrorCode::kInvalidArgument, std::string(what) + ": expected an 8-bit single channel image");
  }
  return okStatus();
}

/// Grey level at the given percentile (0..100) of an 8-bit image.
int percentile(const cv::Mat& gray, double pct) {
  std::array<std::size_t, 256> hist{};
  for (int y = 0; y < gray.rows; ++y) {
    const auto* row = gray.ptr<unsigned char>(y);
    for (int x = 0; x < gray.cols; ++x) ++hist[row[x]];
  }
  const double target = pct / 100.0 * static_cast<double>(gray.total());
  double acc = 0;
  for (int v = 0; v < 256; ++v) {
    acc += static_cast<double>(hist[static_cast<std::size_t>(v)]);
    if (acc >= target && acc > 0) return v;
  }
  return 255;
}

}  // namespace

int automaticWindowSize(cv::Size size) noexcept {
  const int w = std::max(15, std::min(size.width, size.height) / 40);
  return w | 1;
}

Result<cv::Mat> toGrayscale(const cv::Mat& image) {
  if (image.empty()) return makeError(ErrorCode::kInvalidArgument, "grayscale: empty image");
  cv::Mat src8;
  switch (image.depth()) {
    case CV_8U: src8 = image; break;
    case CV_16U: image.convertTo(src8, CV_8U, 1.0 / 257.0); break;
    default: return makeError(ErrorCode::kInvalidArgument, "grayscale: only 8- and 16-bit images are supported");
  }
  cv::Mat gray;
  switch (src8.channels()) {
    case 1: gray = src8.clone(); break;
    case 3: cv::cvtColor(src8, gray, cv::COLOR_BGR2GRAY); break;
    case 4: cv::cvtColor(src8, gray, cv::COLOR_BGRA2GRAY); break;
    default:
      return makeError(ErrorCode::kInvalidArgument,
                       "grayscale: unsupported channel count " + std::to_string(src8.channels()));
  }
  return gray;
}

Result<cv::Mat> normalizeContrast(const cv::Mat& gray, const PreprocessingConfig& config) {
  if (auto st = requireGray8(gray, "contrast"); !st) return st.error();
  switch (config.contrast) {
    case ContrastMethod::kNone: return gray.clone();
    case ContrastMethod::kClahe: {
      cv::Mat out;
      cv::createCLAHE(config.clahe_clip_limit, cv::Size(config.clahe_tile_grid, config.clahe_tile_grid))->apply(gray, out);
      return out;
    }
    case ContrastMethod::kPercentileStretch: {
      const int lo = percentile(gray, config.low_percentile);
      const int hi = percentile(gray, config.high_percentile);
      if (hi - lo < config.min_stretch_range) {
        NAVASYNC_LOG(kDebug, "preprocess", "contrast stretch skipped (range " << hi - lo << ")");
        return gray.clone();
      }
      cv::Mat lut(1, 256, CV_8U);
      for (int v = 0; v < 256; ++v) {
        const double t = (v - lo) * 255.0 / (hi - lo);
        lut.at<unsigned char>(v) = cv::saturate_cast<unsigned char>(t);
      }
      cv::Mat out;
      cv::LUT(gray, lut, out);
      return out;
    }
  }
  return makeError(ErrorCode::kInvalidArgument, "contrast: unknown method");
}

Result<cv::Mat> reduceNoise(const cv::Mat& gray, const PreprocessingConfig& config) {
  if (auto st = requireGray8(gray, "denoise"); !st) return st.error();
  cv::Mat out;
  switch (config.denoise) {
    case DenoiseMethod::kNone: return gray.clone();
    case DenoiseMethod::kMedian: cv::medianBlur(gray, out, config.median_kernel); return out;
    case DenoiseMethod::kGaussian: cv::GaussianBlur(gray, out, cv::Size(0, 0), config.gaussian_sigma); return out;
    case DenoiseMethod::kBilateral:
      cv::bilateralFilter(gray, out, config.bilateral_diameter, config.bilateral_sigma_color,
                          config.bilateral_sigma_space);
      return out;
  }
  return makeError(ErrorCode::kInvalidArgument, "denoise: unknown method");
}

Result<cv::Mat> binarizeOtsu(const cv::Mat& gray, double* threshold) {
  if (auto st = requireGray8(gray, "otsu"); !st) return st.error();
  cv::Mat out;
  const double t = cv::threshold(gray, out, 0, 255, cv::THRESH_BINARY_INV | cv::THRESH_OTSU);
  if (threshold != nullptr) *threshold = t;
  return out;
}

Result<cv::Mat> binarizeAdaptive(const cv::Mat& gray, bool gaussian, int window, double c) {
  if (auto st = requireGray8(gray, "adaptive"); !st) return st.error();
  if (window == 0) window = automaticWindowSize(gray.size());
  if (window < 3 || window % 2 == 0) return makeError(ErrorCode::kInvalidArgument, "adaptive: window must be odd >= 3");
  cv::Mat out;
  cv::adaptiveThreshold(gray, out, 255, gaussian ? cv::ADAPTIVE_THRESH_GAUSSIAN_C : cv::ADAPTIVE_THRESH_MEAN_C,
                        cv::THRESH_BINARY_INV, window, c);
  return out;
}

Result<cv::Mat> binarizeSauvola(const cv::Mat& gray, int window, double k, double r) {
  if (auto st = requireGray8(gray, "sauvola"); !st) return st.error();
  if (window == 0) window = automaticWindowSize(gray.size());
  if (window < 3 || window % 2 == 0) return makeError(ErrorCode::kInvalidArgument, "sauvola: window must be odd >= 3");
  cv::Mat sum, sqsum;
  cv::integral(gray, sum, sqsum, CV_64F, CV_64F);
  const int half = window / 2;
  cv::Mat out(gray.size(), CV_8UC1);
  for (int y = 0; y < gray.rows; ++y) {
    const int y0 = std::max(0, y - half), y1 = std::min(gray.rows, y + half + 1);
    const auto* s0 = sum.ptr<double>(y0);
    const auto* s1 = sum.ptr<double>(y1);
    const auto* q0 = sqsum.ptr<double>(y0);
    const auto* q1 = sqsum.ptr<double>(y1);
    const auto* g = gray.ptr<unsigned char>(y);
    auto* o = out.ptr<unsigned char>(y);
    for (int x = 0; x < gray.cols; ++x) {
      const int x0 = std::max(0, x - half), x1 = std::min(gray.cols, x + half + 1);
      const double n = static_cast<double>((y1 - y0) * (x1 - x0));
      const double s = s1[x1] - s1[x0] - s0[x1] + s0[x0];
      const double q = q1[x1] - q1[x0] - q0[x1] + q0[x0];
      const double mean = s / n;
      const double sd = std::sqrt(std::max(0.0, q / n - mean * mean));
      const double t = mean * (1.0 + k * (sd / r - 1.0));
      o[x] = g[x] <= t ? 255 : 0;
    }
  }
  return out;
}

Result<cv::Mat> removeSmallComponents(const cv::Mat& binary, int max_area) {
  if (auto st = requireGray8(binary, "despeckle"); !st) return st.error();
  if (max_area <= 0) return binary.clone();
  cv::Mat labels, stats, centroids;
  const int n = cv::connectedComponentsWithStats(binary, labels, stats, centroids, 8, CV_32S);
  std::vector<unsigned char> keep(static_cast<std::size_t>(n), 0);
  for (int i = 1; i < n; ++i) keep[static_cast<std::size_t>(i)] = stats.at<int>(i, cv::CC_STAT_AREA) > max_area ? 255 : 0;
  cv::Mat out(binary.size(), CV_8UC1);
  for (int y = 0; y < binary.rows; ++y) {
    const int* l = labels.ptr<int>(y);
    auto* o = out.ptr<unsigned char>(y);
    for (int x = 0; x < binary.cols; ++x) o[x] = keep[static_cast<std::size_t>(l[x])];
  }
  return out;
}

Preprocessor::Preprocessor(PreprocessingConfig config) : config_(std::move(config)) {}

Result<PreprocessingResult> Preprocessor::run(const cv::Mat& image) const {
  if (auto st = config_.validate(); !st) return st.error();
  if (image.empty()) return makeError(ErrorCode::kInvalidArgument, "preprocess: empty image");

  PreprocessingResult result;
  auto gray = toGrayscale(image);
  if (!gray) return gray.error();
  result.gray = std::move(gray).value();
  if (config_.keep_intermediates) result.stages.push_back({"grayscale", result.gray});

  // Blank / featureless page: binarising pure noise would invent ink.
  const int range = percentile(result.gray, 99.9) - percentile(result.gray, 0.1);
  if (range < config_.blank_page_min_range) {
    result.blank_page = true;
    result.normalized = result.gray;
    result.denoised = result.gray;
    result.binary = cv::Mat::zeros(result.gray.size(), CV_8UC1);
    result.warnings.push_back("page has almost no contrast (grey range " + std::to_string(range) +
                              "); treated as blank");
    NAVASYNC_LOG(kWarning, "preprocess", result.warnings.back());
    if (config_.keep_intermediates) result.stages.push_back({"binary", result.binary});
    return result;
  }

  const PreprocessingConfig cfg = config_;
  double otsu = -1.0;
  ImagePipeline pipeline;
  pipeline.addStage("contrast", [&cfg](const cv::Mat& m) { return normalizeContrast(m, cfg); })
      .addStage("denoise", [&cfg](const cv::Mat& m) { return reduceNoise(m, cfg); })
      .addStage("binary_raw", [&cfg, &otsu](const cv::Mat& m) -> Result<cv::Mat> {
        switch (cfg.binarization) {
          case BinarizationMethod::kOtsu: return binarizeOtsu(m, &otsu);
          case BinarizationMethod::kAdaptiveMean: return binarizeAdaptive(m, false, cfg.window_size, cfg.adaptive_c);
          case BinarizationMethod::kAdaptiveGaussian: return binarizeAdaptive(m, true, cfg.window_size, cfg.adaptive_c);
          case BinarizationMethod::kSauvola: return binarizeSauvola(m, cfg.window_size, cfg.sauvola_k, cfg.sauvola_r);
        }
        return makeError(ErrorCode::kInvalidArgument, "unknown binarisation method");
      })
      .addStage("binary", [&cfg](const cv::Mat& m) -> Result<cv::Mat> {
        auto cleaned = removeSmallComponents(m, cfg.despeckle_max_area);
        if (!cleaned || cfg.fill_holes_max_area <= 0) return cleaned;
        cv::Mat inverted;
        cv::bitwise_not(*cleaned, inverted);
        auto filled = removeSmallComponents(inverted, cfg.fill_holes_max_area);
        if (!filled) return filled;
        cv::Mat out;
        cv::bitwise_not(*filled, out);
        return out;
      });

  auto outputs = pipeline.run(result.gray);
  if (!outputs) return outputs.error();
  auto& stages = *outputs;
  result.normalized = stages[0].image;
  result.denoised = stages[1].image;
  result.binary = stages[3].image;
  result.threshold = otsu;
  result.ink_ratio = static_cast<double>(cv::countNonZero(result.binary)) / static_cast<double>(result.binary.total());
  if (config_.keep_intermediates) {
    for (auto& s : stages) result.stages.push_back(std::move(s));
  }
  NAVASYNC_LOG(kDebug, "preprocess", "binarised with " << toString(config_.binarization) << " (threshold " << otsu
                                                       << "), ink ratio " << result.ink_ratio);
  return result;
}

}  // namespace navasync
