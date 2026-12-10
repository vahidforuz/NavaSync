#include <gtest/gtest.h>

#include <opencv2/imgproc.hpp>

#include "metrics.hpp"
#include "navasync/staff/staff_detection.hpp"
#include "navasync/staff/staff_removal.hpp"
#include "synthetic_score.hpp"

using namespace navasync;
using test::SyntheticScore;

namespace {

test::SyntheticScoreOptions options(std::uint32_t seed = 23) {
  test::SyntheticScoreOptions o;
  o.width = 1400;
  o.height = 1800;
  o.staves = 6;
  o.spacing = 18;
  o.first_staff_top = 200;
  o.seed = seed;
  return o;
}

struct Removal {
  SyntheticScore score;
  cv::Mat ink;
  StaffDetectionResult staves;
  StaffRemovalResult result;
};

Removal runRemoval(const SyntheticScore& s, const StaffRemovalConfig& cfg = {}) {
  Removal r{s, s.staff_mask | s.symbol_mask, {}, {}};
  auto det = StaffDetector().detect(r.ink);
  EXPECT_TRUE(det.ok());
  r.staves = std::move(det).value();
  EXPECT_EQ(r.staves.staves.size(), s.staves.size());
  auto rem = StaffRemover(cfg).remove(r.ink, r.staves);
  EXPECT_TRUE(rem.ok()) << (rem.ok() ? "" : rem.error().describe());
  r.result = std::move(rem).value();
  return r;
}

/// In the default (conservative) mode a symbol touching a line from one side
/// keeps a short line stub, so a few percent of pure staff pixels remain by
/// design; trim_one_sided_contacts removes most of them.
constexpr double kMinStaffRemoval = 0.95;

/// Fraction of pure staff-line pixels (not shared with symbols) removed.
double staffRemovalRate(const Removal& r) {
  const cv::Mat staffOnly = r.score.staff_mask & ~r.score.symbol_mask;
  return test::coverage(r.result.staff_mask, staffOnly);
}

/// Fraction of symbol pixels (including those overlapping staff lines) kept.
double symbolRetention(const Removal& r, const std::vector<cv::Rect>& boxes) {
  cv::Mat truth = cv::Mat::zeros(r.ink.size(), CV_8UC1);
  for (const auto& b : boxes) {
    const cv::Rect roi = b & cv::Rect(0, 0, truth.cols, truth.rows);
    r.score.symbol_mask(roi).copyTo(truth(roi));
  }
  return test::coverage(r.result.staff_removed, truth);
}

}  // namespace

TEST(StaffRemoval, IsolatedStaffLinesAreRemovedCompletely) {
  auto o = options();
  o.with_symbols = false;
  o.with_clefs = false;
  o.with_title = false;
  const auto r = runRemoval(test::generateScore(o));
  EXPECT_GT(staffRemovalRate(r), 0.995);
  EXPECT_EQ(cv::countNonZero(r.result.staff_removed), 0) << "nothing but staff lines on this page";
  EXPECT_TRUE(r.result.performed);
}

TEST(StaffRemoval, PreservesFilledAndHollowNoteheads) {
  const auto r = runRemoval(test::generateScore(options()));
  ASSERT_FALSE(r.score.noteheads.empty());
  ASSERT_FALSE(r.score.hollow_noteheads.empty());
  EXPECT_GT(symbolRetention(r, r.score.noteheads), 0.99);
  EXPECT_GT(symbolRetention(r, r.score.hollow_noteheads), 0.97);
}

TEST(StaffRemoval, PreservesStemsAndBarlines) {
  const auto r = runRemoval(test::generateScore(options()));
  EXPECT_GT(symbolRetention(r, r.score.stems), 0.995);
  EXPECT_GT(symbolRetention(r, r.score.barlines), 0.995);
}

TEST(StaffRemoval, PreservesBeamsAndFlags) {
  const auto r = runRemoval(test::generateScore(options()));
  ASSERT_FALSE(r.score.beams.empty());
  EXPECT_GT(symbolRetention(r, r.score.beams), 0.99);
  EXPECT_GT(symbolRetention(r, r.score.flags), 0.97);
}

TEST(StaffRemoval, PreservesLedgerLines) {
  const auto r = runRemoval(test::generateScore(options()));
  ASSERT_FALSE(r.score.ledger_lines.empty());
  EXPECT_GT(symbolRetention(r, r.score.ledger_lines), 0.995);
}

TEST(StaffRemoval, PreservesRestsAndAccidentalsCrossingLines) {
  const auto r = runRemoval(test::generateScore(options()));
  ASSERT_FALSE(r.score.rests.empty());
  ASSERT_FALSE(r.score.accidentals.empty());
  EXPECT_GT(symbolRetention(r, r.score.rests), 0.98);
  EXPECT_GT(symbolRetention(r, r.score.accidentals), 0.98);
}

TEST(StaffRemoval, ProtectsIntersections) {
  const auto r = runRemoval(test::generateScore(options()));
  const cv::Mat intersections = r.score.staff_mask & r.score.symbol_mask;
  ASSERT_GT(cv::countNonZero(intersections), 0);
  EXPECT_GT(test::coverage(r.result.staff_removed, intersections), 0.97);
  EXPECT_GT(r.result.protected_pixels, 0u);
}

TEST(StaffRemoval, MultipleStavesAndGrandStaff) {
  auto o = options(41);
  o.staves = 8;
  o.grand_staff = true;
  const auto r = runRemoval(test::generateScore(o));
  EXPECT_GT(staffRemovalRate(r), kMinStaffRemoval);
  EXPECT_GT(test::coverage(r.result.staff_removed, r.score.symbol_mask), 0.985);
}

TEST(StaffRemoval, InterruptedLines) {
  auto o = options(7);
  o.gaps_per_line = 4;
  o.gap_length = 30;
  const auto r = runRemoval(test::generateScore(o));
  EXPECT_GT(staffRemovalRate(r), kMinStaffRemoval);
  EXPECT_GT(test::coverage(r.result.staff_removed, r.score.symbol_mask), 0.985);
}

class RemovalThickness : public ::testing::TestWithParam<int> {};

TEST_P(RemovalThickness, HandlesLineThickness) {
  auto o = options(11);
  o.thickness = GetParam();
  o.spacing = 22;
  o.staves = 5;
  const auto r = runRemoval(test::generateScore(o));
  EXPECT_GT(staffRemovalRate(r), kMinStaffRemoval);
  EXPECT_GT(test::coverage(r.result.staff_removed, r.score.symbol_mask), 0.98);
}

INSTANTIATE_TEST_SUITE_P(Thicknesses, RemovalThickness, ::testing::Values(1, 2, 3, 4));

TEST(StaffRemoval, VariableThicknessAlongALine) {
  auto o = options(13);
  auto s = test::generateScore(o);
  // Thicken random 40-px stretches of lines by one pixel (ink blots, scan noise).
  test::TestRng rng(3);
  for (const auto& st : s.staves) {
    for (int l = 0; l < 5; ++l) {
      for (int k = 0; k < 6; ++k) {
        const int x = rng.uniform(st.left, st.right - 41);
        const int y = st.line_top[static_cast<std::size_t>(l)] + (rng.uniform(0, 1) ? st.thickness : -1);
        s.staff_mask(cv::Rect(x, y, 40, 1)).setTo(255);
      }
    }
  }
  s.image.setTo(0, s.staff_mask);
  const auto r = runRemoval(s);
  EXPECT_GT(staffRemovalRate(r), kMinStaffRemoval);
  EXPECT_GT(test::coverage(r.result.staff_removed, r.score.symbol_mask), 0.985);
}

TEST(StaffRemoval, OptionalContactTrimmingRemovesStubsButKeepsSymbols) {
  StaffRemovalConfig cfg;
  cfg.trim_one_sided_contacts = true;
  const auto r = runRemoval(test::generateScore(options()), cfg);
  EXPECT_GT(staffRemovalRate(r), 0.98);
  EXPECT_GT(r.result.trimmed_contacts, 0u);
  EXPECT_GT(symbolRetention(r, r.score.noteheads), 0.98);
  EXPECT_GT(symbolRetention(r, r.score.stems), 0.995) << "narrow contacts (stem ends) are never trimmed";
  EXPECT_GT(test::coverage(r.result.staff_removed, r.score.symbol_mask), 0.98);
}

TEST(StaffRemoval, OutputsPartitionTheInputAndInputIsUntouched) {
  const auto s = test::generateScore(options());
  const cv::Mat ink = s.staff_mask | s.symbol_mask;
  const cv::Mat before = ink.clone();
  auto det = StaffDetector().detect(ink);
  ASSERT_TRUE(det.ok());
  auto rem = StaffRemover().remove(ink, *det);
  ASSERT_TRUE(rem.ok());
  EXPECT_EQ(cv::norm(ink, before, cv::NORM_INF), 0);
  EXPECT_EQ(cv::countNonZero(rem->staff_removed & rem->staff_mask), 0);
  EXPECT_EQ(cv::norm(rem->staff_removed | rem->staff_mask, ink, cv::NORM_INF), 0);
  EXPECT_EQ(det->staves.size(), s.staves.size()) << "geometry is reused, not altered";
}

TEST(StaffRemoval, CanBeDisabled) {
  const auto s = test::generateScore(options());
  const cv::Mat ink = s.staff_mask | s.symbol_mask;
  auto det = StaffDetector().detect(ink);
  StaffRemovalConfig cfg;
  cfg.enabled = false;
  auto rem = StaffRemover(cfg).remove(ink, *det);
  ASSERT_TRUE(rem.ok());
  EXPECT_FALSE(rem->performed);
  EXPECT_EQ(cv::norm(rem->staff_removed, ink, cv::NORM_INF), 0);
  EXPECT_EQ(cv::countNonZero(rem->staff_mask), 0);
}

TEST(StaffRemoval, ThinObliqueStrokesCrossingLinesAreReconstructed) {
  test::SyntheticScoreOptions o = options();
  o.staves = 1;
  o.height = 500;
  o.with_symbols = false;
  o.with_clefs = false;
  o.with_title = false;
  auto s = test::generateScore(o);
  // A 1-pixel slur-like diagonal through all five lines.
  cv::line(s.symbol_mask, {400, s.staves[0].top() - 20}, {520, s.staves[0].bottom() + 20}, 255, 1, cv::LINE_8);
  s.image.setTo(0, s.symbol_mask);
  const auto r = runRemoval(s);
  EXPECT_GT(r.result.reconstructed_runs, 0u);
  EXPECT_GT(test::coverage(r.result.staff_removed, s.symbol_mask), 0.97);
  cv::Mat labels;
  EXPECT_EQ(cv::connectedComponents(r.result.staff_removed, labels, 8) - 1, 1) << "the stroke stays in one piece";
}

TEST(StaffRemoval, ComparisonImage) {
  const auto r = runRemoval(test::generateScore(options()));
  auto img = drawRemovalComparison(r.ink, r.result);
  ASSERT_TRUE(img.ok());
  EXPECT_EQ(img->type(), CV_8UC3);
  const auto& st = r.score.staves[0];
  bool foundRed = false;
  for (int x = st.left + 5; x < st.right && !foundRed; ++x) {
    foundRed = img->at<cv::Vec3b>(st.line_top[2], x) == cv::Vec3b(40, 40, 230);
  }
  EXPECT_TRUE(foundRed);
}

TEST(StaffRemovalErrors, InvalidInput) {
  StaffDetectionResult none;
  EXPECT_EQ(StaffRemover().remove(cv::Mat(), none).error().code, ErrorCode::kInvalidArgument);
  EXPECT_EQ(StaffRemover().remove(cv::Mat(5, 5, CV_8UC3), none).error().code, ErrorCode::kInvalidArgument);
  StaffDetectionResult other;
  other.image_size = {7, 7};
  EXPECT_EQ(StaffRemover().remove(cv::Mat::zeros(5, 5, CV_8UC1), other).error().code, ErrorCode::kInvalidArgument);
  StaffRemovalConfig cfg;
  cfg.run_factor = 0.5;
  EXPECT_EQ(StaffRemover(cfg).remove(cv::Mat::zeros(5, 5, CV_8UC1), none).error().code, ErrorCode::kInvalidArgument);
  auto empty = StaffRemover().remove(cv::Mat::zeros(5, 5, CV_8UC1), none);
  ASSERT_TRUE(empty.ok());
  EXPECT_FALSE(empty->warnings.empty());
}
