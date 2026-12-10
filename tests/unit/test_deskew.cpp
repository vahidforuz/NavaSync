#include <gtest/gtest.h>

#include <cmath>

#include <opencv2/imgproc.hpp>

#include "deskewing/binary_ops.hpp"
#include "navasync/deskewing/deskew.hpp"
#include "synthetic_score.hpp"

using namespace navasync;

namespace {

cv::Mat toBinary(const cv::Mat& gray) {
  cv::Mat b;
  cv::threshold(gray, b, 127, 255, cv::THRESH_BINARY_INV);
  return b;
}

const test::SyntheticScore& uprightScore() {
  static const test::SyntheticScore s = [] {
    test::SyntheticScoreOptions o;
    o.width = 1400;
    o.height = 1800;
    o.staves = 7;
    o.first_staff_top = 200;
    o.spacing = 18;
    o.seed = 5;
    return test::generateScore(o);
  }();
  return s;
}

/// Rotates the synthetic page by `deg` (CCW) and binarises it like a scan.
cv::Mat skewedBinary(double deg) { return toBinary(test::rotateExpand(uprightScore().image, deg)); }

}  // namespace

// ---------------------------------------------------------------- transform

TEST(CoordinateTransform, IdentityAndInverse) {
  auto id = CoordinateTransform::identity({10, 20});
  EXPECT_TRUE(id.isIdentity());
  EXPECT_EQ(id.toTarget({3, 4}), cv::Point2d(3, 4));

  auto t = Deskewer::correctionTransform({400, 300}, 0, 3.0);
  EXPECT_FALSE(t.isIdentity());
  for (cv::Point2d p : {cv::Point2d(0, 0), cv::Point2d(399, 299), cv::Point2d(123.5, 77.25)}) {
    const cv::Point2d back = t.toSource(t.toTarget(p));
    EXPECT_NEAR(back.x, p.x, 1e-9);
    EXPECT_NEAR(back.y, p.y, 1e-9);
  }
}

TEST(CoordinateTransform, QuarterTurnsMapCornersExactly) {
  const cv::Size s(40, 30);
  // Content rotated 90 deg clockwise is corrected by a CCW turn: the top-right
  // corner becomes the top-left one.
  auto t90 = Deskewer::correctionTransform(s, 90, 0);
  EXPECT_EQ(t90.target_size, cv::Size(30, 40));
  EXPECT_EQ(t90.toTarget({39, 0}), cv::Point2d(0, 0));
  EXPECT_EQ(t90.toTarget({0, 0}), cv::Point2d(0, 39));
  auto t180 = Deskewer::correctionTransform(s, 180, 0);
  EXPECT_EQ(t180.toTarget({0, 0}), cv::Point2d(39, 29));
  auto t270 = Deskewer::correctionTransform(s, 270, 0);
  EXPECT_EQ(t270.toTarget({0, 29}), cv::Point2d(0, 0));
}

TEST(CoordinateTransform, CompositionMatchesSequentialApplication) {
  auto a = Deskewer::correctionTransform({200, 100}, 90, 0);
  auto b = Deskewer::correctionTransform(a.target_size, 0, -4.0);
  auto ab = a.then(b);
  const cv::Point2d p(17, 63);
  const cv::Point2d seq = b.toTarget(a.toTarget(p));
  EXPECT_NEAR(ab.toTarget(p).x, seq.x, 1e-9);
  EXPECT_NEAR(ab.toTarget(p).y, seq.y, 1e-9);
  EXPECT_EQ(ab.source_size, cv::Size(200, 100));
  EXPECT_EQ(ab.target_size, b.target_size);
}

TEST(CoordinateTransform, SkewCanvasContainsAllCorners) {
  for (double deg : {-9.0, -1.0, 0.5, 7.0}) {
    auto t = Deskewer::correctionTransform({800, 600}, 0, deg);
    for (cv::Point2d c : {cv::Point2d(0, 0), cv::Point2d(799, 0), cv::Point2d(0, 599), cv::Point2d(799, 599)}) {
      const cv::Point2d m = t.toTarget(c);
      EXPECT_GE(m.x, -1e-6);
      EXPECT_GE(m.y, -1e-6);
      EXPECT_LE(m.x, t.target_size.width - 1 + 1e-6);
      EXPECT_LE(m.y, t.target_size.height - 1 + 1e-6);
    }
  }
}

// ---------------------------------------------------------------- skew

TEST(Deskew, AlignedScoreIsLeftUntouched) {
  const cv::Mat bin = toBinary(uprightScore().image);
  auto r = Deskewer().run(bin);
  ASSERT_TRUE(r.ok()) << r.error().describe();
  EXPECT_EQ(r->orientation_deg, 0);
  EXPECT_LT(std::abs(r->skew_angle_deg), 0.05);
  EXPECT_GT(r->skew_confidence, 0.6);
  EXPECT_FALSE(r->skew_corrected);
  EXPECT_FALSE(r->orientation_corrected);
  EXPECT_TRUE(r->transform.isIdentity());
  EXPECT_TRUE(r->reliable) << (r->warnings.empty() ? "" : r->warnings.front());
  EXPECT_EQ(cv::norm(r->binary, bin, cv::NORM_INF), 0);
}

class SkewAngles : public ::testing::TestWithParam<double> {};

TEST_P(SkewAngles, EstimatesAndCorrectsSkew) {
  const double angle = GetParam();
  const cv::Mat bin = skewedBinary(angle);
  auto r = Deskewer().run(bin);
  ASSERT_TRUE(r.ok()) << r.error().describe();
  EXPECT_NEAR(r->skew_angle_deg, angle, 0.08) << "angle " << angle;
  EXPECT_EQ(r->orientation_deg, 0);
  EXPECT_TRUE(r->skew_corrected);
  EXPECT_GT(r->skew_confidence, 0.5);

  auto again = estimateSkew(r->binary);
  ASSERT_TRUE(again.ok());
  EXPECT_LT(std::abs(again->angle_deg), 0.06) << "residual after correction";
}

INSTANTIATE_TEST_SUITE_P(PositiveAndNegative, SkewAngles,
                         ::testing::Values(-8.0, -3.5, -1.0, -0.3, 0.4, 1.5, 4.0, 9.0));

TEST(Deskew, SmallSkewBelowThresholdIsNotCorrected) {
  DeskewConfig cfg;
  cfg.min_correction_deg = 0.5;
  auto r = Deskewer(cfg).run(skewedBinary(0.3));
  ASSERT_TRUE(r.ok());
  EXPECT_NEAR(r->skew_angle_deg, 0.3, 0.08);
  EXPECT_FALSE(r->skew_corrected);
}

TEST(Deskew, NoisyScan) {
  cv::Mat gray = test::rotateExpand(uprightScore().image, -2.5);
  gray = test::addGaussianNoise(test::reduceContrast(gray, 60, 220), 18, 3);
  gray = test::addSaltPepper(gray, 0.02, 9);
  cv::Mat bin;
  cv::threshold(gray, bin, 0, 255, cv::THRESH_BINARY_INV | cv::THRESH_OTSU);
  auto r = Deskewer().run(bin);
  ASSERT_TRUE(r.ok());
  EXPECT_NEAR(r->skew_angle_deg, -2.5, 0.1);
  EXPECT_EQ(r->orientation_deg, 0);
}

// ---------------------------------------------------------------- orientation

struct QuarterCase {
  cv::RotateFlags flag;
  int expected;
};

class QuarterTurns : public ::testing::TestWithParam<QuarterCase> {};

TEST_P(QuarterTurns, DetectsAndUndoesRotation) {
  const auto [flag, expected] = GetParam();
  const cv::Mat upright = toBinary(uprightScore().image);
  cv::Mat rotated;
  cv::rotate(upright, rotated, flag);
  auto r = Deskewer().run(rotated);
  ASSERT_TRUE(r.ok());
  EXPECT_EQ(r->orientation_deg, expected);
  EXPECT_TRUE(r->orientation_corrected);
  EXPECT_GT(r->orientation_confidence, 0.5);
  ASSERT_EQ(r->binary.size(), upright.size());
  EXPECT_EQ(cv::norm(r->binary, upright, cv::NORM_INF), 0) << "quarter turns must be lossless";
}

INSTANTIATE_TEST_SUITE_P(Rotations, QuarterTurns,
                         ::testing::Values(QuarterCase{cv::ROTATE_90_CLOCKWISE, 90}, QuarterCase{cv::ROTATE_180, 180},
                                           QuarterCase{cv::ROTATE_90_COUNTERCLOCKWISE, 270}));

TEST(Deskew, QuarterTurnCombinedWithSkew) {
  cv::Mat rotated;
  cv::rotate(skewedBinary(2.0), rotated, cv::ROTATE_90_CLOCKWISE);
  auto r = Deskewer().run(rotated);
  ASSERT_TRUE(r.ok());
  EXPECT_EQ(r->orientation_deg, 90);
  EXPECT_NEAR(r->skew_angle_deg, 2.0, 0.08);
  auto again = estimateSkew(r->binary);
  EXPECT_LT(std::abs(again->angle_deg), 0.06);
}

TEST(Deskew, GrandStaffPageStaysUpright) {
  test::SyntheticScoreOptions o;
  o.width = 1400;
  o.height = 1800;
  o.staves = 6;
  o.grand_staff = true;
  o.spacing = 18;
  o.first_staff_top = 180;
  o.seed = 8;
  auto r = Deskewer().run(toBinary(test::generateScore(o).image));
  ASSERT_TRUE(r.ok());
  EXPECT_EQ(r->orientation_deg, 0);
}

TEST(Deskew, OrientationDetectionCanBeDisabled) {
  cv::Mat rotated;
  cv::rotate(toBinary(uprightScore().image), rotated, cv::ROTATE_180);
  DeskewConfig cfg;
  cfg.detect_orientation = false;
  auto r = Deskewer(cfg).run(rotated);
  ASSERT_TRUE(r.ok());
  EXPECT_EQ(r->orientation_deg, 0);
  EXPECT_FALSE(r->orientation_corrected);
}

// ---------------------------------------------------------------- no staff lines

TEST(Deskew, BlankPageWarnsAndDoesNothing) {
  const cv::Mat blank = cv::Mat::zeros(600, 500, CV_8UC1);
  auto r = Deskewer().run(blank);
  ASSERT_TRUE(r.ok());
  EXPECT_FALSE(r->reliable);
  EXPECT_FALSE(r->warnings.empty());
  EXPECT_TRUE(r->transform.isIdentity());
  EXPECT_EQ(r->skew_confidence, 0.0);
}

TEST(Deskew, BlobsWithoutLinesWarnAndDoNothing) {
  cv::Mat img = cv::Mat::zeros(900, 700, CV_8UC1);
  test::TestRng rng(4);
  for (int i = 0; i < 120; ++i) {
    cv::circle(img, {rng.uniform(20, 680), rng.uniform(20, 880)}, rng.uniform(4, 18), 255, cv::FILLED);
  }
  auto r = Deskewer().run(img);
  ASSERT_TRUE(r.ok());
  EXPECT_FALSE(r->reliable);
  EXPECT_FALSE(r->warnings.empty());
  EXPECT_FALSE(r->skew_corrected);
  EXPECT_FALSE(r->orientation_corrected);
}

// ---------------------------------------------------------------- geometry fidelity

TEST(Deskew, CoordinateMappingTracksContent) {
  // Distinct markers at known positions on the upright page.
  cv::Mat page = uprightScore().image.clone();
  const std::vector<cv::Point> markers{{60, 60}, {1330, 90}, {700, 1750}, {80, 1700}};
  for (auto m : markers) cv::circle(page, m, 6, 0, cv::FILLED);

  const double angle = 3.0;
  const cv::Mat skewed = test::rotateExpand(page, angle);
  // Matrix used by rotateExpand (same construction as in the test support).
  const cv::Point2f c((page.cols - 1) / 2.0f, (page.rows - 1) / 2.0f);
  cv::Mat m = cv::getRotationMatrix2D(c, angle, 1.0);
  m.at<double>(0, 2) += skewed.cols / 2.0 - c.x;
  m.at<double>(1, 2) += skewed.rows / 2.0 - c.y;

  auto r = Deskewer().run(toBinary(skewed));
  ASSERT_TRUE(r.ok());
  for (auto mk : markers) {
    const cv::Point2d inSkewed(m.at<double>(0, 0) * mk.x + m.at<double>(0, 1) * mk.y + m.at<double>(0, 2),
                               m.at<double>(1, 0) * mk.x + m.at<double>(1, 1) * mk.y + m.at<double>(1, 2));
    const cv::Point2d out = r->transform.toTarget(inSkewed);
    // The marker must be found at the mapped position of the output image.
    const cv::Rect win(static_cast<int>(out.x) - 3, static_cast<int>(out.y) - 3, 7, 7);
    ASSERT_TRUE((win & cv::Rect(0, 0, r->binary.cols, r->binary.rows)) == win);
    EXPECT_EQ(cv::countNonZero(r->binary(win)), 49) << "marker at " << mk;
    const cv::Point2d back = r->transform.toSource(out);
    EXPECT_NEAR(back.x, inSkewed.x, 1e-6);
    EXPECT_NEAR(back.y, inSkewed.y, 1e-6);
  }
}

TEST(Deskew, RotationPreservesAllContent) {
  // Ink reaching the very corners of the page must survive correction.
  cv::Mat bin = skewedBinary(6.0);
  bin(cv::Rect(0, 0, 12, 12)).setTo(255);
  bin(cv::Rect(bin.cols - 12, bin.rows - 12, 12, 12)).setTo(255);
  auto r = Deskewer().run(bin);
  ASSERT_TRUE(r.ok());
  ASSERT_TRUE(r->skew_corrected);
  const double before = cv::countNonZero(bin);
  const double after = cv::countNonZero(r->binary);
  EXPECT_NEAR(after / before, 1.0, 0.03);
  for (cv::Point2d corner : {cv::Point2d(5, 5), cv::Point2d(bin.cols - 6, bin.rows - 6)}) {
    const cv::Point2d p = r->transform.toTarget(corner);
    ASSERT_GE(p.x, 0);
    ASSERT_GE(p.y, 0);
    ASSERT_LT(p.x, r->binary.cols);
    ASSERT_LT(p.y, r->binary.rows);
    EXPECT_EQ(r->binary.at<unsigned char>(cv::Point(static_cast<int>(std::lround(p.x)), static_cast<int>(std::lround(p.y)))), 255);
  }
}

TEST(Deskew, OnePixelStaffLinesStayContinuous) {
  // Three staves of 1-pixel, 8-connected lines skewed by ~2.2 degrees.
  cv::Mat bin = cv::Mat::zeros(800, 1100, CV_8UC1);
  const double slope = std::tan(2.2 * 3.14159265358979 / 180.0);
  for (int staff = 0; staff < 3; ++staff) {
    for (int l = 0; l < 5; ++l) {
      const int y0 = 200 + staff * 180 + l * 16;
      cv::line(bin, {60, y0}, {1040, y0 - static_cast<int>(std::lround(980 * slope))}, 255, 1, cv::LINE_8);
    }
  }
  auto r = Deskewer().run(bin);
  ASSERT_TRUE(r.ok());
  ASSERT_TRUE(r->skew_corrected);
  EXPECT_NEAR(r->skew_angle_deg, 2.2, 0.08);
  cv::Mat labels, stats, centroids;
  const int n = cv::connectedComponentsWithStats(r->binary, labels, stats, centroids, 8);
  int longComponents = 0;
  for (int i = 1; i < n; ++i) longComponents += stats.at<int>(i, cv::CC_STAT_WIDTH) > 950;
  EXPECT_EQ(longComponents, 15) << "every line must remain one unbroken component";
}

TEST(Deskew, GreyAndColourAreWarpedConsistently) {
  const cv::Mat gray = test::rotateExpand(uprightScore().image, -2.0);
  cv::Mat color;
  cv::cvtColor(gray, color, cv::COLOR_GRAY2BGR);
  const cv::Mat before = gray.clone();
  auto r = Deskewer().run(toBinary(gray), gray, color);
  ASSERT_TRUE(r.ok());
  EXPECT_EQ(r->gray.size(), r->binary.size());
  EXPECT_EQ(r->color.size(), r->binary.size());
  EXPECT_EQ(r->gray.at<unsigned char>(0, 0), 255) << "new canvas areas are white paper";
  EXPECT_EQ(cv::norm(gray, before, cv::NORM_INF), 0) << "inputs are not modified";
  cv::Mat diff;
  cv::absdiff(r->gray < 128, r->binary, diff);
  EXPECT_LT(cv::countNonZero(diff), r->binary.total() / 200);
}

// ---------------------------------------------------------------- gap bridging

TEST(GapBridging, ClosesStraightAndSteppedBreaks) {
  cv::Mat b = cv::Mat::zeros(10, 12, CV_8UC1);
  b(cv::Rect(0, 2, 5, 1)).setTo(255);   // row 2, x 0..4
  b(cv::Rect(6, 2, 6, 1)).setTo(255);   // straight gap at x = 5
  b(cv::Rect(0, 7, 3, 1)).setTo(255);   // row 7, x 0..2
  b(cv::Rect(4, 6, 8, 1)).setTo(255);   // stepped gap at x = 3 (row 6)
  const cv::Mat out = detail::bridgeSinglePixelGaps(b);
  EXPECT_EQ(out.at<unsigned char>(2, 5), 255);
  EXPECT_TRUE(out.at<unsigned char>(7, 3) == 255 || out.at<unsigned char>(6, 3) == 255);
  const int added = cv::countNonZero(out) - cv::countNonZero(b);
  EXPECT_GE(added, 2);
  EXPECT_LE(added, 3) << "only break pixels may be added";
  cv::Mat labels;
  EXPECT_EQ(cv::connectedComponents(out, labels, 8) - 1, 2) << "each line is one component";
}

TEST(GapBridging, KeepsParallelStrokesApart) {
  cv::Mat h = cv::Mat::zeros(9, 20, CV_8UC1);
  h.row(3).setTo(255);
  h.row(5).setTo(255);  // channel at row 4
  EXPECT_EQ(cv::countNonZero(detail::bridgeSinglePixelGaps(h).row(4)(cv::Rect(1, 0, 18, 1))), 0);
  cv::Mat v = cv::Mat::zeros(20, 9, CV_8UC1);
  v.col(3).setTo(255);
  v.col(5).setTo(255);  // channel at column 4
  EXPECT_EQ(cv::countNonZero(detail::bridgeSinglePixelGaps(v).col(4)(cv::Rect(0, 1, 1, 18))), 0);
}

// ---------------------------------------------------------------- errors

TEST(DeskewErrors, InvalidInputAndConfig) {
  EXPECT_EQ(Deskewer().run(cv::Mat()).error().code, ErrorCode::kInvalidArgument);
  EXPECT_EQ(Deskewer().run(cv::Mat(10, 10, CV_8UC3)).error().code, ErrorCode::kInvalidArgument);
  EXPECT_EQ(Deskewer().run(cv::Mat(10, 10, CV_8UC1), cv::Mat(5, 5, CV_8UC1)).error().code,
            ErrorCode::kInvalidArgument);
  DeskewConfig cfg;
  cfg.max_skew_deg = 0;
  EXPECT_FALSE(cfg.validate().ok());
  EXPECT_EQ(Deskewer(cfg).run(cv::Mat(10, 10, CV_8UC1)).error().code, ErrorCode::kInvalidArgument);
  EXPECT_EQ(Deskewer::warp(cv::Mat(10, 10, CV_8UC1), CoordinateTransform::identity({5, 5}), true).error().code,
            ErrorCode::kInvalidArgument);
}
