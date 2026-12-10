#include <gtest/gtest.h>

#include <cmath>

#include <opencv2/imgproc.hpp>

#include "navasync/preprocessing/preprocessing.hpp"
#include "navasync/staff/staff_detection.hpp"
#include "synthetic_score.hpp"

using namespace navasync;
using test::SyntheticScore;
using test::SyntheticScoreOptions;

namespace {

constexpr double kPi = 3.14159265358979323846;

SyntheticScoreOptions baseOptions() {
  SyntheticScoreOptions o;
  o.width = 1400;
  o.height = 1800;
  o.first_staff_top = 200;
  o.spacing = 18;
  o.staves = 6;
  o.seed = 17;
  return o;
}

cv::Mat inkOf(const SyntheticScore& s) { return s.staff_mask | s.symbol_mask; }

StaffDetectionResult detectOk(const cv::Mat& binary, const StaffDetectionConfig& cfg = {}) {
  auto r = StaffDetector(cfg).detect(binary);
  EXPECT_TRUE(r.ok()) << (r.ok() ? "" : r.error().describe());
  return r.ok() ? std::move(r).value() : StaffDetectionResult{};
}

const Staff* matchStaff(const StaffDetectionResult& r, const test::SyntheticStaff& truth) {
  for (const auto& s : r.staves) {
    if (std::abs(s.lines[0].yAt((truth.left + truth.right) / 2.0) - truth.lineCenter(0)) < truth.spacing / 2.0) return &s;
  }
  return nullptr;
}

/// Every truth staff is detected with accurate line positions and extents.
void expectMatchesTruth(const StaffDetectionResult& r, const SyntheticScore& s, double waviness = 0.0,
                        double tolY = 1.0) {
  ASSERT_EQ(r.staves.size(), s.staves.size());
  for (const auto& truth : s.staves) {
    const Staff* staff = matchStaff(r, truth);
    ASSERT_NE(staff, nullptr) << "staff at y=" << truth.top() << " not found";
    EXPECT_NEAR(staff->geometry.interline, truth.spacing, 0.5);
    EXPECT_NEAR(staff->geometry.line_thickness, truth.thickness, 1.0);
    EXPECT_NEAR(staff->geometry.left, truth.left, truth.spacing * 0.5);
    EXPECT_NEAR(staff->geometry.right, truth.right, truth.spacing * 0.5);
    for (int k = 0; k < 5; ++k) {
      for (int x = truth.left + 10; x < truth.right - 10; x += 97) {
        const double dy = waviness > 0 ? std::lround(waviness * std::sin(2 * kPi * x / 700.0)) : 0.0;
        EXPECT_NEAR(staff->lines[static_cast<std::size_t>(k)].yAt(x), truth.lineCenter(k) + dy, tolY)
            << "staff " << staff->index << " line " << k << " x " << x;
      }
    }
    EXPECT_GT(staff->confidence, 0.6);
  }
}

}  // namespace

// ---------------------------------------------------------------- statistics

TEST(RunLengthStatistics, RecoversThicknessAndInterline) {
  auto o = baseOptions();
  o.spacing = 21;
  o.thickness = 3;
  const auto s = test::generateScore(o);
  auto st = computeRunLengthStatistics(inkOf(s));
  ASSERT_TRUE(st.ok());
  EXPECT_EQ(st->line_thickness, 3);
  EXPECT_NEAR(st->interline, 21, 1);
}

TEST(RunLengthStatistics, FindsSeveralStaffSizes) {
  auto o = baseOptions();
  o.per_staff_spacing = {24, 24, 12, 12, 24, 24};
  auto st = computeRunLengthStatistics(inkOf(test::generateScore(o)));
  ASSERT_TRUE(st.ok());
  ASSERT_GE(st->interline_candidates.size(), 2u);
  EXPECT_NEAR(st->interline_candidates.front(), 12, 1);
  EXPECT_NEAR(st->interline_candidates.back(), 24, 1);
}

// ---------------------------------------------------------------- detection

TEST(StaffDetection, SingleStaff) {
  auto o = baseOptions();
  o.staves = 1;
  o.height = 500;
  const auto s = test::generateScore(o);
  const auto r = detectOk(inkOf(s));
  expectMatchesTruth(r, s);
  EXPECT_EQ(r.system_count, 1);
  EXPECT_GT(r.confidence, 0.6);
}

TEST(StaffDetection, MultipleStaves) {
  auto o = baseOptions();
  o.staves = 8;
  o.staff_distance = 190;
  const auto s = test::generateScore(o);
  const auto r = detectOk(inkOf(s));
  expectMatchesTruth(r, s);
  for (std::size_t i = 0; i < r.staves.size(); ++i) {
    EXPECT_EQ(r.staves[i].index, static_cast<int>(i));
    if (i > 0) {
      EXPECT_GT(r.staves[i].geometry.top, r.staves[i - 1].geometry.top);
    }
  }
  EXPECT_EQ(r.system_count, 8) << "independent staves are separate systems";
}

TEST(StaffDetection, PianoGrandStaffIsTwoStaves) {
  auto o = baseOptions();
  o.staves = 6;
  o.grand_staff = true;
  const auto s = test::generateScore(o);
  const auto r = detectOk(inkOf(s));
  expectMatchesTruth(r, s);
  ASSERT_EQ(r.staves.size(), 6u);
  EXPECT_EQ(r.system_count, 3);
  for (std::size_t i = 0; i < 6; ++i) EXPECT_EQ(r.staves[i].system_index, static_cast<int>(i / 2));
}

class StaffSpacing : public ::testing::TestWithParam<int> {};

TEST_P(StaffSpacing, DetectsDifferentStaffSizes) {
  auto o = baseOptions();
  o.spacing = GetParam();
  o.thickness = std::max(1, GetParam() / 10);
  o.staves = 4;
  o.staff_distance = 9 * GetParam() + 40;
  const auto s = test::generateScore(o);
  expectMatchesTruth(detectOk(inkOf(s)), s);
}

INSTANTIATE_TEST_SUITE_P(Spacings, StaffSpacing, ::testing::Values(10, 14, 20, 28, 40));

class LineThickness : public ::testing::TestWithParam<int> {};

TEST_P(LineThickness, DetectsDifferentLineThicknesses) {
  auto o = baseOptions();
  o.thickness = GetParam();
  o.spacing = 24;
  o.staves = 5;
  o.staff_distance = 260;
  const auto s = test::generateScore(o);
  expectMatchesTruth(detectOk(inkOf(s)), s);
}

INSTANTIATE_TEST_SUITE_P(Thicknesses, LineThickness, ::testing::Values(1, 2, 3, 4, 5));

TEST(StaffDetection, MixedStaffSizesOnOnePage) {
  auto o = baseOptions();
  o.staves = 5;
  o.per_staff_spacing = {22, 22, 13, 22, 22};
  o.staff_distance = 260;
  const auto s = test::generateScore(o);
  const auto r = detectOk(inkOf(s));
  expectMatchesTruth(r, s);
  EXPECT_NEAR(r.staves[2].geometry.interline, 13, 0.5);
}

TEST(StaffDetection, InterruptedStaffLines) {
  auto o = baseOptions();
  o.gaps_per_line = 4;
  o.gap_length = 2 * o.spacing;
  const auto s = test::generateScore(o);
  const auto r = detectOk(inkOf(s));
  expectMatchesTruth(r, s);
  for (const auto& staff : r.staves) {
    for (const auto& line : staff.lines) {
      EXPECT_LT(line.coverage, 1.0) << "gaps must be reported as unobserved";
      EXPECT_GT(line.coverage, 0.7);
    }
  }
}

TEST(StaffDetection, LongInterruptionAcrossAllLines) {
  auto o = baseOptions();
  o.staves = 2;
  o.height = 800;
  const auto s = test::generateScore(o);
  cv::Mat ink = inkOf(s);
  // Blank out a 6-interline vertical band crossing both staves entirely.
  ink(cv::Rect(700, 0, 6 * o.spacing, ink.rows)).setTo(0);
  const auto r = detectOk(ink);
  ASSERT_EQ(r.staves.size(), 2u) << "both halves belong to the same staff";
  EXPECT_NEAR(r.staves[0].geometry.left, s.staves[0].left, o.spacing);
  EXPECT_NEAR(r.staves[0].geometry.right, s.staves[0].right, o.spacing);
}

TEST(StaffDetection, SlightlyCurvedLines) {
  auto o = baseOptions();
  o.waviness = 2.0;
  const auto s = test::generateScore(o);
  expectMatchesTruth(detectOk(inkOf(s)), s, 2.0, 1.2);
}

TEST(StaffDetection, NoisyScore) {
  auto o = baseOptions();
  const auto s = test::generateScore(o);
  cv::Mat gray = test::addGaussianNoise(test::reduceContrast(s.image, 50, 215), 22, 4);
  gray = test::addSaltPepper(gray, 0.015, 6);
  auto pre = Preprocessor().run(gray);
  ASSERT_TRUE(pre.ok());
  expectMatchesTruth(detectOk(pre->binary), s, 0.0, 1.3);
}

TEST(StaffDetection, DistinguishesStaffLinesFromOtherHorizontalShapes) {
  auto o = baseOptions();
  o.staves = 1;
  o.height = 1400;
  const auto s = test::generateScore(o);
  cv::Mat ink = inkOf(s);
  // Decoys below the real staff.
  auto bar = [&](int y, int h) { ink(cv::Rect(150, y, 1100, h)).setTo(255); };
  bar(600, 2); bar(618, 2); bar(636, 2);                               // only three lines
  bar(760, 2); bar(778, 2); bar(800, 2); bar(830, 2); bar(842, 2);     // five irregular lines
  bar(950, 9); bar(968, 9); bar(986, 9); bar(1004, 9); bar(1022, 9);   // thick beams, regular
  for (int x = 200; x < 1200; x += 60) ink(cv::Rect(x, 1150, 36, 2)).setTo(255);  // ledger-like dashes
  for (int x = 200; x < 1200; x += 60) ink(cv::Rect(x, 1168, 36, 2)).setTo(255);
  for (int x = 200; x < 1200; x += 60) ink(cv::Rect(x, 1186, 36, 2)).setTo(255);
  for (int x = 200; x < 1200; x += 60) ink(cv::Rect(x, 1204, 36, 2)).setTo(255);
  for (int x = 200; x < 1200; x += 60) ink(cv::Rect(x, 1222, 36, 2)).setTo(255);
  const auto r = detectOk(ink);
  ASSERT_EQ(r.staves.size(), 1u);
  EXPECT_NEAR(r.staves[0].lines[0].yAt(700), s.staves[0].lineCenter(0), 1.0);
}

TEST(StaffDetection, ImagesWithoutStaves) {
  // Blank page.
  auto blank = detectOk(cv::Mat::zeros(600, 800, CV_8UC1));
  EXPECT_TRUE(blank.staves.empty());
  EXPECT_FALSE(blank.warnings.empty());
  EXPECT_EQ(blank.confidence, 0.0);

  // Text-only page.
  cv::Mat text = cv::Mat::zeros(1000, 900, CV_8UC1);
  for (int i = 0; i < 20; ++i) {
    cv::putText(text, "The quick brown fox jumps over the lazy dog", {40, 60 + 45 * i}, cv::FONT_HERSHEY_SIMPLEX,
                0.9, 255, 2);
  }
  EXPECT_TRUE(detectOk(text).staves.empty());

  // Random blobs.
  cv::Mat blobs = cv::Mat::zeros(900, 900, CV_8UC1);
  test::TestRng rng(9);
  for (int i = 0; i < 200; ++i) cv::circle(blobs, {rng.uniform(0, 899), rng.uniform(0, 899)}, rng.uniform(2, 15), 255, cv::FILLED);
  EXPECT_TRUE(detectOk(blobs).staves.empty());
}

// ---------------------------------------------------------------- models

TEST(StaffModel, StepsMapToLinesSpacesAndLedgerPositions) {
  auto o = baseOptions();
  o.staves = 1;
  o.height = 500;
  const auto s = test::generateScore(o);
  const auto r = detectOk(inkOf(s));
  ASSERT_EQ(r.staves.size(), 1u);
  const Staff& staff = r.staves[0];
  const auto& truth = s.staves[0];
  const double x = 700;
  EXPECT_NEAR(staff.yForStep(0, x), truth.lineCenter(0), 1.0);
  EXPECT_NEAR(staff.yForStep(8, x), truth.lineCenter(4), 1.0);
  EXPECT_NEAR(staff.yForStep(3, x), (truth.lineCenter(1) + truth.lineCenter(2)) / 2, 1.0);
  EXPECT_NEAR(staff.yForStep(-2, x), truth.lineCenter(0) - truth.spacing, 1.0);  // first ledger line above
  EXPECT_NEAR(staff.yForStep(10, x), truth.lineCenter(4) + truth.spacing, 1.0);  // first ledger line below
  for (int step = -6; step <= 14; ++step) EXPECT_NEAR(staff.stepAt(staff.yForStep(step, x), x), step, 1e-6);
  EXPECT_NEAR(staff.interlineAt(x), truth.spacing, 0.5);
}

TEST(StaffModel, LineInterpolationIsClampedAtEnds) {
  StaffLine line;
  line.points = {{10, 100}, {20, 102}, {30, 101}};
  EXPECT_DOUBLE_EQ(line.yAt(0), 100);
  EXPECT_DOUBLE_EQ(line.yAt(15), 101);
  EXPECT_DOUBLE_EQ(line.yAt(99), 101);
}

// ---------------------------------------------------------------- overlay & errors

TEST(StaffOverlay, DrawsDetectedLines) {
  auto o = baseOptions();
  o.staves = 2;
  o.height = 700;
  const auto s = test::generateScore(o);
  const cv::Mat ink = inkOf(s);
  const auto r = detectOk(ink);
  auto overlay = drawStaffOverlay(ink, r, true);
  ASSERT_TRUE(overlay.ok());
  EXPECT_EQ(overlay->type(), CV_8UC3);
  EXPECT_EQ(overlay->size(), ink.size());
  const cv::Vec3b px = overlay->at<cv::Vec3b>(static_cast<int>(std::lround(s.staves[0].lineCenter(2))), 700);
  EXPECT_FALSE(px[0] == px[1] && px[1] == px[2]) << "staff lines are drawn in colour";
  EXPECT_FALSE(drawStaffOverlay(cv::Mat(), r, true).ok());
}

TEST(StaffDetectionErrors, InvalidInput) {
  EXPECT_EQ(StaffDetector().detect(cv::Mat()).error().code, ErrorCode::kInvalidArgument);
  EXPECT_EQ(StaffDetector().detect(cv::Mat(10, 10, CV_8UC3)).error().code, ErrorCode::kInvalidArgument);
  StaffDetectionConfig cfg;
  cfg.min_row_fill = 0;
  EXPECT_EQ(StaffDetector(cfg).detect(cv::Mat::zeros(10, 10, CV_8UC1)).error().code, ErrorCode::kInvalidArgument);
}
