#include <gtest/gtest.h>

#include <opencv2/imgproc.hpp>

#include "metrics.hpp"
#include "navasync/preprocessing/preprocessing.hpp"
#include "synthetic_score.hpp"

using namespace navasync;
using test::scoreMask;

namespace {

test::SyntheticScore smallScore(int thickness = 2, std::uint32_t seed = 3) {
  test::SyntheticScoreOptions o;
  o.width = 900;
  o.height = 700;
  o.staves = 3;
  o.first_staff_top = 120;
  o.thickness = thickness;
  o.margin_left = 60;
  o.margin_right = 60;
  o.seed = seed;
  return test::generateScore(o);
}

cv::Mat groundTruthInk(const test::SyntheticScore& s) { return s.staff_mask | s.symbol_mask; }

}  // namespace

// ---------------------------------------------------------------- grayscale

TEST(Grayscale, ConvertsBgrWithStandardWeights) {
  cv::Mat bgr(1, 3, CV_8UC3);
  bgr.at<cv::Vec3b>(0, 0) = {255, 0, 0};  // blue
  bgr.at<cv::Vec3b>(0, 1) = {0, 255, 0};  // green
  bgr.at<cv::Vec3b>(0, 2) = {0, 0, 255};  // red
  auto g = toGrayscale(bgr);
  ASSERT_TRUE(g.ok());
  EXPECT_EQ(g->type(), CV_8UC1);
  EXPECT_NEAR(g->at<unsigned char>(0, 0), 29, 1);
  EXPECT_NEAR(g->at<unsigned char>(0, 1), 150, 1);
  EXPECT_NEAR(g->at<unsigned char>(0, 2), 76, 1);
}

TEST(Grayscale, AcceptsGreyBgra16BitAndReturnsIndependentCopy) {
  cv::Mat grey(4, 4, CV_8UC1, cv::Scalar(77));
  auto g = toGrayscale(grey);
  ASSERT_TRUE(g.ok());
  g->setTo(0);
  EXPECT_EQ(grey.at<unsigned char>(0, 0), 77) << "input must not be aliased";

  cv::Mat bgra(2, 2, CV_8UC4, cv::Scalar(100, 100, 100, 255));
  EXPECT_EQ(toGrayscale(bgra)->at<unsigned char>(0, 0), 100);

  cv::Mat deep(2, 2, CV_16UC1, cv::Scalar(65535));
  EXPECT_EQ(toGrayscale(deep)->at<unsigned char>(1, 1), 255);
}

TEST(Grayscale, RejectsInvalidInput) {
  EXPECT_EQ(toGrayscale(cv::Mat()).error().code, ErrorCode::kInvalidArgument);
  EXPECT_EQ(toGrayscale(cv::Mat(3, 3, CV_32FC1)).error().code, ErrorCode::kInvalidArgument);
  EXPECT_EQ(toGrayscale(cv::Mat(3, 3, CV_8UC2)).error().code, ErrorCode::kInvalidArgument);
}

// ---------------------------------------------------------------- binarisation

TEST(Binarization, OtsuOnCleanScoreMatchesGroundTruth) {
  const auto s = smallScore();
  PreprocessingConfig cfg;
  cfg.binarization = BinarizationMethod::kOtsu;
  auto r = Preprocessor(cfg).run(s.image);
  ASSERT_TRUE(r.ok()) << r.error().describe();
  // A perfectly bilevel image is split at 0 (ink <= 0 < paper).
  EXPECT_GE(r->threshold, 0);
  EXPECT_LT(r->threshold, 255);
  const auto score = scoreMask(r->binary, groundTruthInk(s));
  EXPECT_GT(score.f1, 0.999);
  EXPECT_FALSE(r->blank_page);
  EXPECT_NEAR(r->ink_ratio, cv::countNonZero(groundTruthInk(s)) / static_cast<double>(s.image.total()), 1e-3);
}

TEST(Binarization, BinaryConventionInkIs255) {
  cv::Mat img(50, 50, CV_8UC1, cv::Scalar(240));
  cv::rectangle(img, {10, 10}, {30, 30}, cv::Scalar(20), cv::FILLED);
  auto b = binarizeOtsu(img);
  ASSERT_TRUE(b.ok());
  EXPECT_EQ(b->at<unsigned char>(20, 20), 255);
  EXPECT_EQ(b->at<unsigned char>(2, 2), 0);
}

TEST(Binarization, AdaptiveMethodsHandleUnevenIllumination) {
  const auto s = smallScore();
  // Paper brightness falls from 250 on the left to 90 on the right; ink on the
  // right side is brighter than paper on the left, defeating a global threshold.
  const cv::Mat shaded = test::addIlluminationGradient(test::reduceContrast(s.image, 40, 255), 250, 90);
  const cv::Mat truth = groundTruthInk(s);

  PreprocessingConfig cfg;
  cfg.contrast = ContrastMethod::kNone;
  cfg.window_size = 31;
  for (auto method : {BinarizationMethod::kAdaptiveMean, BinarizationMethod::kAdaptiveGaussian,
                      BinarizationMethod::kSauvola}) {
    cfg.binarization = method;
    if (method == BinarizationMethod::kSauvola) cfg.sauvola_k = 0.1;
    auto r = Preprocessor(cfg).run(shaded);
    ASSERT_TRUE(r.ok()) << r.error().describe();
    EXPECT_LT(r->threshold, 0) << "local methods report no global threshold";
    EXPECT_GT(scoreMask(r->binary, truth).f1, 0.93) << toString(method);
  }
  cfg.binarization = BinarizationMethod::kOtsu;
  auto otsu = Preprocessor(cfg).run(shaded);
  ASSERT_TRUE(otsu.ok());
  EXPECT_LT(scoreMask(otsu->binary, truth).f1, 0.8) << "global threshold is expected to fail here";
}

TEST(Binarization, AutomaticWindowIsOddAndBounded) {
  EXPECT_EQ(automaticWindowSize({100, 100}), 15);
  EXPECT_EQ(automaticWindowSize({2480, 3508}) % 2, 1);
  EXPECT_EQ(automaticWindowSize({2480, 3508}), 63);
}

// ---------------------------------------------------------------- contrast

TEST(Contrast, LowContrastScoreIsRecovered) {
  const auto s = smallScore();
  const cv::Mat faint = test::reduceContrast(s.image, 120, 170);
  PreprocessingConfig cfg;
  auto r = Preprocessor(cfg).run(faint);
  ASSERT_TRUE(r.ok());
  double lo = 0, hi = 0;
  cv::minMaxLoc(r->normalized, &lo, &hi);
  EXPECT_EQ(lo, 0);
  EXPECT_EQ(hi, 255);
  EXPECT_GT(scoreMask(r->binary, groundTruthInk(s)).f1, 0.999);
}

TEST(Contrast, ClaheProducesUsableBinary) {
  const auto s = smallScore();
  const cv::Mat faint = test::reduceContrast(s.image, 120, 170);
  PreprocessingConfig cfg;
  cfg.contrast = ContrastMethod::kClahe;
  cfg.binarization = BinarizationMethod::kOtsu;
  auto r = Preprocessor(cfg).run(faint);
  ASSERT_TRUE(r.ok());
  EXPECT_GT(scoreMask(r->binary, groundTruthInk(s)).f1, 0.99);
}

TEST(Contrast, FlatHistogramIsNotStretched) {
  cv::Mat img(20, 20, CV_8UC1, cv::Scalar(128));
  img.at<unsigned char>(5, 5) = 140;
  PreprocessingConfig cfg;
  auto out = normalizeContrast(img, cfg);
  ASSERT_TRUE(out.ok());
  EXPECT_EQ(cv::norm(*out, img, cv::NORM_INF), 0);
}

// ---------------------------------------------------------------- noise

TEST(Noise, DespeckleRemovesSaltAndPepper) {
  const auto s = smallScore();
  const cv::Mat noisy = test::addSaltPepper(s.image, 0.01, 7);
  const cv::Mat truth = groundTruthInk(s);

  PreprocessingConfig raw;
  raw.despeckle_max_area = 0;
  raw.fill_holes_max_area = 0;
  auto before = Preprocessor(raw).run(noisy);
  auto after = Preprocessor(PreprocessingConfig{}).run(noisy);
  ASSERT_TRUE(before.ok());
  ASSERT_TRUE(after.ok());
  const auto fpBefore = cv::countNonZero(before->binary & ~truth);
  const auto fpAfter = cv::countNonZero(after->binary & ~truth);
  const auto fnAfter = cv::countNonZero(~after->binary & truth);
  EXPECT_LT(fpAfter, fpBefore / 10) << "false ink pixels: " << fpBefore << " -> " << fpAfter;
  EXPECT_LT(fnAfter, cv::countNonZero(truth) / 100) << "holes must be refilled";
  EXPECT_GT(scoreMask(after->binary, truth).f1, 0.99);
}

TEST(Noise, GreyLevelFiltersReduceGaussianNoise) {
  const auto s = smallScore(3);
  const cv::Mat noisy = test::addGaussianNoise(test::reduceContrast(s.image, 60, 200), 30, 11);
  const cv::Mat truth = groundTruthInk(s);
  PreprocessingConfig cfg;
  cfg.despeckle_max_area = 0;
  cfg.fill_holes_max_area = 0;
  auto none = Preprocessor(cfg).run(noisy);
  ASSERT_TRUE(none.ok());
  const double f1None = scoreMask(none->binary, truth).f1;
  for (auto method : {DenoiseMethod::kMedian, DenoiseMethod::kGaussian, DenoiseMethod::kBilateral}) {
    cfg.denoise = method;
    auto r = Preprocessor(cfg).run(noisy);
    ASSERT_TRUE(r.ok());
    EXPECT_GT(scoreMask(r->binary, truth).f1, f1None) << toString(method);
  }
}

// ---------------------------------------------------------------- thin lines

TEST(ThinLines, OnePixelStaffLinesSurviveDefaultPipelines) {
  const auto s = smallScore(1);
  for (auto method : {BinarizationMethod::kOtsu, BinarizationMethod::kAdaptiveGaussian, BinarizationMethod::kSauvola}) {
    PreprocessingConfig cfg;
    cfg.binarization = method;
    auto r = Preprocessor(cfg).run(test::reduceContrast(s.image, 90, 230));
    ASSERT_TRUE(r.ok());
    EXPECT_GT(test::coverage(r->binary, s.staff_mask), 0.995) << toString(method);
  }
}

TEST(ThinLines, GaussianDenoiseKeepsThinLines) {
  const auto s = smallScore(1);
  PreprocessingConfig cfg;
  cfg.denoise = DenoiseMethod::kGaussian;
  cfg.gaussian_sigma = 0.6;
  auto r = Preprocessor(cfg).run(s.image);
  ASSERT_TRUE(r.ok());
  EXPECT_GT(test::coverage(r->binary, s.staff_mask), 0.99);
}

TEST(ThinLines, MedianFilterErasesOnePixelLinesDocumentedLimitation) {
  const auto s = smallScore(1);
  PreprocessingConfig cfg;
  cfg.denoise = DenoiseMethod::kMedian;
  auto r = Preprocessor(cfg).run(s.image);
  ASSERT_TRUE(r.ok());
  EXPECT_LT(test::coverage(r->binary, s.staff_mask), 0.5);
}

// ---------------------------------------------------------------- pipeline

TEST(Pipeline, ExposesIntermediatesAndPreservesInput) {
  const auto s = smallScore();
  cv::Mat color;
  cv::cvtColor(s.image, color, cv::COLOR_GRAY2BGR);
  const cv::Mat before = color.clone();
  auto r = Preprocessor().run(color);
  ASSERT_TRUE(r.ok());
  EXPECT_EQ(cv::norm(color, before, cv::NORM_INF), 0) << "input must be untouched";
  std::vector<std::string> names;
  for (const auto& st : r->stages) names.push_back(st.name);
  EXPECT_EQ(names, (std::vector<std::string>{"grayscale", "contrast", "denoise", "binary_raw", "binary"}));
  for (const auto& st : r->stages) EXPECT_EQ(st.image.size(), color.size()) << st.name;

  PreprocessingConfig lean;
  lean.keep_intermediates = false;
  auto r2 = Preprocessor(lean).run(color);
  ASSERT_TRUE(r2.ok());
  EXPECT_TRUE(r2->stages.empty());
  EXPECT_EQ(cv::norm(r2->binary, r->binary, cv::NORM_INF), 0);
}

TEST(Pipeline, GenericPipelineReportsFailingStage) {
  ImagePipeline p;
  p.addStage("invert", [](const cv::Mat& m) -> Result<cv::Mat> { return cv::Mat(255 - m); })
      .addStage("fail", [](const cv::Mat&) -> Result<cv::Mat> { return makeError(ErrorCode::kProcessingFailed, "nope"); });
  auto r = p.run(cv::Mat(2, 2, CV_8UC1, cv::Scalar(0)));
  ASSERT_FALSE(r.ok());
  EXPECT_EQ(r.error().code, ErrorCode::kProcessingFailed);
  EXPECT_NE(r.error().message.find("stage 'fail'"), std::string::npos);
  EXPECT_EQ(p.stageNames(), (std::vector<std::string>{"invert", "fail"}));
}

TEST(Pipeline, OpenCvExceptionsBecomeErrors) {
  ImagePipeline p;
  p.addStage("boom", [](const cv::Mat& m) -> Result<cv::Mat> {
    cv::Mat out;
    cv::cvtColor(m, out, cv::COLOR_BGR2GRAY);  // throws on 1-channel input
    return out;
  });
  auto r = p.run(cv::Mat(2, 2, CV_8UC1, cv::Scalar(0)));
  ASSERT_FALSE(r.ok());
  EXPECT_EQ(r.error().code, ErrorCode::kProcessingFailed);
}

// ---------------------------------------------------------------- invalid input

TEST(PreprocessingErrors, EmptyAndUnsupportedImages) {
  Preprocessor p;
  EXPECT_EQ(p.run(cv::Mat()).error().code, ErrorCode::kInvalidArgument);
  EXPECT_EQ(p.run(cv::Mat(10, 10, CV_32FC3)).error().code, ErrorCode::kInvalidArgument);
  EXPECT_EQ(binarizeOtsu(cv::Mat(4, 4, CV_8UC3)).error().code, ErrorCode::kInvalidArgument);
  EXPECT_EQ(removeSmallComponents(cv::Mat(), 3).error().code, ErrorCode::kInvalidArgument);
}

TEST(PreprocessingErrors, InvalidConfiguration) {
  PreprocessingConfig cfg;
  cfg.median_kernel = 4;
  EXPECT_FALSE(cfg.validate().ok());
  cfg = {};
  cfg.window_size = 10;
  EXPECT_FALSE(cfg.validate().ok());
  cfg = {};
  cfg.low_percentile = 60;
  cfg.high_percentile = 40;
  EXPECT_FALSE(cfg.validate().ok());
  cfg = {};
  cfg.sauvola_k = 1.5;
  auto r = Preprocessor(cfg).run(cv::Mat(10, 10, CV_8UC1, cv::Scalar(0)));
  ASSERT_FALSE(r.ok());
  EXPECT_EQ(r.error().code, ErrorCode::kInvalidArgument);
}

TEST(PreprocessingErrors, BlankPageYieldsEmptyBinaryAndWarning) {
  const cv::Mat blank = test::addGaussianNoise(cv::Mat(200, 300, CV_8UC1, cv::Scalar(235)), 2.0, 5);
  auto r = Preprocessor().run(blank);
  ASSERT_TRUE(r.ok());
  EXPECT_TRUE(r->blank_page);
  EXPECT_EQ(cv::countNonZero(r->binary), 0);
  ASSERT_FALSE(r->warnings.empty());
}
