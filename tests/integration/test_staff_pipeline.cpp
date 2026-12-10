#include <gtest/gtest.h>

#include <cmath>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "fixtures.hpp"
#include "navasync/deskewing/deskew.hpp"
#include "navasync/document/document.hpp"
#include "navasync/preprocessing/preprocessing.hpp"
#include "navasync/staff/staff_detection.hpp"
#include "synthetic_score.hpp"

using namespace navasync;

TEST(ImportToStaffDetection, SkewedNoisyGrandStaffScan) {
  test::SyntheticScoreOptions o;
  o.width = 1400;
  o.height = 1800;
  o.staves = 8;
  o.grand_staff = true;
  o.spacing = 17;
  o.first_staff_top = 180;
  o.seed = 44;
  const auto s = test::generateScore(o);

  const double angle = 1.3;
  cv::Mat scan = test::rotateExpand(s.image, angle);
  scan = test::addGaussianNoise(test::reduceContrast(scan, 45, 225), 12, 8);
  test::TempDir dir;
  const auto path = dir.file("grand.png");
  ASSERT_TRUE(cv::imwrite(path.string(), scan));

  auto pages = DocumentImporter().importAllPages(path);
  ASSERT_TRUE(pages.ok());
  auto pre = Preprocessor().run(pages->front().image);
  ASSERT_TRUE(pre.ok());
  auto desk = Deskewer().run(pre->binary, pre->gray);
  ASSERT_TRUE(desk.ok());
  EXPECT_NEAR(desk->skew_angle_deg, angle, 0.08);
  auto staves = StaffDetector().detect(desk->binary);
  ASSERT_TRUE(staves.ok());
  ASSERT_EQ(staves->staves.size(), 8u);
  EXPECT_EQ(staves->system_count, 4);

  // Map ground truth (upright page) → scan (test rotation) → deskewed page.
  const cv::Point2f c((s.image.cols - 1) / 2.0f, (s.image.rows - 1) / 2.0f);
  cv::Mat m = cv::getRotationMatrix2D(c, angle, 1.0);
  m.at<double>(0, 2) += scan.cols / 2.0 - c.x;
  m.at<double>(1, 2) += scan.rows / 2.0 - c.y;
  auto toDeskewed = [&](double x, double y) {
    const cv::Point2d inScan(m.at<double>(0, 0) * x + m.at<double>(0, 1) * y + m.at<double>(0, 2),
                             m.at<double>(1, 0) * x + m.at<double>(1, 1) * y + m.at<double>(1, 2));
    return desk->transform.toTarget(inScan);
  };
  for (std::size_t i = 0; i < s.staves.size(); ++i) {
    const auto& truth = s.staves[i];
    const Staff& staff = staves->staves[i];
    for (int k = 0; k < 5; k += 2) {
      for (int x = truth.left + 50; x < truth.right - 50; x += 200) {
        const cv::Point2d p = toDeskewed(x, truth.lineCenter(k));
        EXPECT_NEAR(staff.lines[static_cast<std::size_t>(k)].yAt(p.x), p.y, 1.5)
            << "staff " << i << " line " << k << " x " << x;
      }
    }
  }

  auto overlay = drawStaffOverlay(desk->gray, *staves, false);
  ASSERT_TRUE(overlay.ok());
  EXPECT_EQ(overlay->size(), desk->gray.size());
}
