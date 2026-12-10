#include <gtest/gtest.h>

#include <cmath>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "fixtures.hpp"
#include "navasync/deskewing/deskew.hpp"
#include "navasync/document/document.hpp"
#include "navasync/preprocessing/preprocessing.hpp"
#include "synthetic_score.hpp"

using namespace navasync;

namespace {

test::SyntheticScore score() {
  test::SyntheticScoreOptions o;
  o.width = 1300;
  o.height = 1700;
  o.staves = 7;
  o.spacing = 18;
  o.first_staff_top = 200;
  o.seed = 31;
  return test::generateScore(o);
}

Result<DeskewResult> importPreprocessDeskew(const std::filesystem::path& path) {
  auto pages = DocumentImporter().importAllPages(path);
  if (!pages) return pages.error();
  const cv::Mat& image = pages->front().image;
  auto pre = Preprocessor().run(image);
  if (!pre) return pre.error();
  return Deskewer().run(pre->binary, pre->gray, image.channels() == 3 ? image : cv::Mat());
}

}  // namespace

TEST(ImportPreprocessDeskew, SkewedPngScan) {
  const auto s = score();
  test::TempDir dir;
  const auto path = dir.file("skewed.png");
  ASSERT_TRUE(cv::imwrite(path.string(), test::reduceContrast(test::rotateExpand(s.image, -1.7), 40, 230)));
  auto r = importPreprocessDeskew(path);
  ASSERT_TRUE(r.ok()) << r.error().describe();
  EXPECT_NEAR(r->skew_angle_deg, -1.7, 0.08);
  EXPECT_EQ(r->orientation_deg, 0);
  EXPECT_TRUE(r->skew_corrected);
  EXPECT_EQ(r->gray.size(), r->binary.size());
  auto residual = estimateSkew(r->binary);
  ASSERT_TRUE(residual.ok());
  EXPECT_LT(std::abs(residual->angle_deg), 0.06);
}

TEST(ImportPreprocessDeskew, UpsideDownJpegScan) {
  const auto s = score();
  cv::Mat flipped;
  cv::rotate(test::rotateExpand(s.image, 0.8), flipped, cv::ROTATE_180);
  test::TempDir dir;
  const auto path = dir.file("upside_down.jpg");
  test::writeBytes(path, test::encodeJpegWithDpi(flipped, 300, 85));
  auto r = importPreprocessDeskew(path);
  ASSERT_TRUE(r.ok()) << r.error().describe();
  EXPECT_EQ(r->orientation_deg, 180);
  EXPECT_NEAR(r->skew_angle_deg, 0.8, 0.08);  // a 180-degree turn preserves the line angle
  EXPECT_TRUE(r->orientation_corrected);
  EXPECT_TRUE(r->skew_corrected);
}
