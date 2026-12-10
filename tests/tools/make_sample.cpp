// navasync-make-sample: writes synthetic score pages (PNG and a multi-page
// PDF) for trying the CLI without third-party scores. Development tool only.
//
// Usage: navasync-make-sample <output-dir>

#include <filesystem>
#include <iostream>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "fixtures.hpp"
#include "synthetic_score.hpp"

int main(int argc, char** argv) {
  if (argc != 2) {
    std::cerr << "usage: navasync-make-sample <output-dir>\n";
    return 1;
  }
  namespace fs = std::filesystem;
  using namespace navasync::test;
  const fs::path dir = argv[1];
  fs::create_directories(dir);

  // A4 at 200 dpi, piano grand staff, slightly skewed and noisy scan.
  SyntheticScoreOptions o;
  o.width = 1654;
  o.height = 2339;
  o.staves = 10;
  o.grand_staff = true;
  o.spacing = 18;
  o.first_staff_top = 260;
  o.seed = 2026;
  const auto score = generateScore(o);
  cv::Mat scan = addGaussianNoise(reduceContrast(rotateExpand(score.image, -1.2), 35, 232), 10, 3);
  const fs::path png = dir / "sample_scan.png";
  writeBytes(png, encodePngWithDpi(scan, 200));

  // Two-page PDF: an upright page and an upside-down page.
  SyntheticScoreOptions o2 = o;
  o2.grand_staff = false;
  o2.staves = 9;
  o2.seed = 7;
  cv::Mat second = generateScore(o2).image;
  cv::rotate(second, second, cv::ROTATE_180);
  const double dpi = 200;
  PdfBuilder pdf;
  pdf.setInfo("NavaSync synthetic sample", "navasync-make-sample");
  pdf.addPage({score.image.cols * 72.0 / dpi, score.image.rows * 72.0 / dpi, 0, "", score.image});
  pdf.addPage({second.cols * 72.0 / dpi, second.rows * 72.0 / dpi, 0, "", second});
  const fs::path pdfPath = dir / "sample_score.pdf";
  writeBytes(pdfPath, pdf.build());

  std::cout << png.string() << '\n' << pdfPath.string() << '\n';
  return 0;
}
