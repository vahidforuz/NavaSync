// navasync-make-sample: writes synthetic score pages (PNG and a multi-page
// PDF) for trying the CLI without third-party scores. Development tool only.
//
// Usage: navasync-make-sample <output-dir>

#include <filesystem>
#include <iostream>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "fixtures.hpp"
#include "labeled_score.hpp"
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

  // A clean page with known rhythms for score following: treble clef, 4/4,
  // two systems (one staff each).
  //   M1 four quarters; M2 half, quarter, two beamed eighths;
  //   M3 a three-note chord (half) and a half note;
  //   M4 four quarters; M5 a whole note; M6 a dotted half and a quarter.
  const fs::path followPath = dir / "follow_score.png";
  {
    constexpr int d = 20;
    LabeledScoreOptions fo;
    fo.spacing = d;
    fo.thickness = 2;
    fo.staves = 2;
    fo.width = d * 80;
    fo.first_staff_top = d * 8;
    fo.height = fo.first_staff_top + 2 * 11 * d + 6 * d;
    fo.margin_left = d * 4;
    fo.margin_right = d * 4;
    LabeledScoreBuilder b(fo);
    for (int staff = 0; staff < 2; ++staff) {
      b.clef(staff, 110, "treble");
      b.timeSignature(staff, 110 + 3 * d, 4, 4);
    }
    const int m = 21 * d;  // measure width (fills the staff)
    int x = 110 + 6 * d;
    // System 1.
    for (int k = 0; k < 4; ++k) b.note(0, x + d + 4 * d * k, 4 + k, "filled", k < 2 ? 1 : -1);
    b.barline(0, x += m);
    b.note(0, x + d, 4, "half", 1);
    b.note(0, x + 8 * d, 6, "filled", -1);
    b.beamGroup(0, {x + 12 * d, x + 15 * d}, {5, 7}, {1, 1});
    b.barline(0, x += m);
    b.chord(0, x + 2 * d, {2, 4, 6}, "half", 1);
    b.note(0, x + 10 * d, 5, "half", 1);
    b.barline(0, x += m);
    // System 2.
    x = 110 + 6 * d;
    for (int k = 0; k < 4; ++k) b.note(1, x + d + 4 * d * k, 7 - k, "filled", k < 2 ? -1 : 1);
    b.barline(1, x += m);
    b.note(1, x + 4 * d, 4, "whole", 0);
    b.barline(1, x += m);
    const int half = b.note(1, x + d, 6, "half", -1);
    (void)half;
    b.augmentationDot(1, x + d, 6);
    b.note(1, x + 12 * d, 4, "filled", 1);
    b.barline(1, x += m);
    const cv::Mat follow = b.finish().image;
    writeBytes(followPath, encodePngWithDpi(follow, 300));

    // Feature 20 (automatic score generation): the same page as a JPEG, as
    // a single-page PDF, and a three-page PDF of clean pages (fast to
    // recognize: progressive display, cancellation and retry tests), plus a
    // blank page (nothing to recognize).
    std::vector<unsigned char> jpg;
    cv::imencode(".jpg", follow, jpg, {cv::IMWRITE_JPEG_QUALITY, 95});
    writeBytes(dir / "follow_score.jpg", jpg);
    const double fdpi = 300;
    const PdfBuilder::PageSpec page{follow.cols * 72.0 / fdpi, follow.rows * 72.0 / fdpi, 0, "", follow};
    PdfBuilder single;
    single.setInfo("NavaSync single page", "navasync-make-sample");
    single.addPage(page);
    writeBytes(dir / "follow_score.pdf", single.build());
    PdfBuilder three;
    three.setInfo("NavaSync three pages", "navasync-make-sample");
    for (int i = 0; i < 3; ++i) three.addPage(page);
    writeBytes(dir / "follow_pages.pdf", three.build());
    cv::Mat blank(follow.rows, follow.cols, CV_8UC1, cv::Scalar(255));
    writeBytes(dir / "blank_page.png", encodePngWithDpi(blank, 300));
  }

  // A piano grand staff (treble + bass, barlines across both staves) with
  // different rhythms per staff, two systems:
  //   M1 upper four quarters, lower two halves;
  //   M2 upper a half-note chord and two quarters,
  //      lower a whole note;
  //   M3 upper two halves, lower four quarters;  M4 whole notes in both.
  const fs::path grandPath = dir / "follow_grand.png";
  {
    constexpr int d = 20;
    LabeledScoreOptions fo;
    fo.spacing = d;
    fo.thickness = 2;
    fo.staves = 4;
    fo.grand_staff = true;
    fo.width = d * 80;
    fo.first_staff_top = d * 8;
    fo.height = fo.first_staff_top + 4 * 11 * d + 2 * 3 * d + 6 * d;
    fo.margin_left = d * 4;
    fo.margin_right = d * 4;
    LabeledScoreBuilder b(fo);
    const int m = 30 * d;
    for (int sys = 0; sys < 2; ++sys) {
      const int up = 2 * sys, low = up + 1;
      b.clef(up, 110, "treble");
      b.clef(low, 110, "bass");
      if (sys == 0) {
        b.timeSignature(up, 110 + 3 * d, 4, 4);
        b.timeSignature(low, 110 + 3 * d, 4, 4);
      }
      int x = 110 + 6 * d;
      b.barline(up, fo.margin_left, 0, 2);  // system start line across both staves
      if (sys == 0) {
        for (int k = 0; k < 4; ++k) b.note(up, x + 2 * d + 7 * d * k, 4 + k, "filled", -1);
        for (int k = 0; k < 2; ++k) b.note(low, x + 2 * d + 14 * d * k, 4 - k, "half", 1);
        b.barline(up, x += m, 0, 2);
        b.chord(up, x + 2 * d, {2, 4, 6}, "half", 1);
        b.note(up, x + 16 * d, 5, "filled", -1);
        b.note(up, x + 23 * d, 6, "filled", -1);
        b.note(low, x + 6 * d, 3, "whole", 0);
        b.barline(up, x += m, 0, 2);
      } else {
        for (int k = 0; k < 2; ++k) b.note(up, x + 2 * d + 14 * d * k, 5 + k, "half", 1);
        for (int k = 0; k < 4; ++k) b.note(low, x + 2 * d + 7 * d * k, 2 + k, "filled", 1);
        b.barline(up, x += m, 0, 2);
        b.note(up, x + 6 * d, 4, "whole", 0);
        b.note(low, x + 6 * d, 4, "whole", 0);
        b.barline(up, x += m, 0, 2);
      }
    }
    writeBytes(grandPath, encodePngWithDpi(b.finish().image, 300));
  }

  std::cout << png.string() << '\n' << pdfPath.string() << '\n' << followPath.string() << '\n'
            << grandPath.string() << '\n';
  return 0;
}
