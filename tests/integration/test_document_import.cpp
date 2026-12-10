#include <gtest/gtest.h>

#include <cmath>
#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "fixtures.hpp"
#include "navasync/document/document.hpp"

using namespace navasync;
using test::PdfBuilder;
using test::TempDir;

namespace {

/// A small synthetic "scan": white page with five horizontal lines and a blob.
cv::Mat makeScoreLike(int w, int h, bool color) {
  cv::Mat img(h, w, color ? CV_8UC3 : CV_8UC1, cv::Scalar::all(255));
  for (int i = 0; i < 5; ++i) {
    const int y = h / 3 + i * 10;
    cv::line(img, {10, y}, {w - 10, y}, cv::Scalar::all(0), 2);
  }
  cv::ellipse(img, {w / 2, h / 3 + 15}, {7, 5}, -20, 0, 360, cv::Scalar(30, 60, 90), cv::FILLED);
  return img;
}

double meanAbsDiff(const cv::Mat& a, const cv::Mat& b) {
  cv::Mat d;
  cv::absdiff(a, b, d);
  return cv::mean(d)[0];
}

void requirePdf() {
  if (!DocumentImporter::pdfSupported()) GTEST_SKIP() << "built without PDFium";
}

}  // namespace

// ------------------------------------------------------------------ images

TEST(ImageImport, PngGreyscaleWithDensity) {
  TempDir dir;
  const cv::Mat src = makeScoreLike(320, 240, false);
  const auto path = dir.file("page.png");
  test::writeBytes(path, test::encodePngWithDpi(src, 400));

  auto doc = DocumentImporter().open(path);
  ASSERT_TRUE(doc.ok()) << doc.error().describe();
  EXPECT_EQ(doc->metadata().format, SourceFormat::kPng);
  EXPECT_EQ(doc->pageCount(), 1u);
  EXPECT_EQ(doc->metadata().page_count, 1u);
  EXPECT_EQ(doc->metadata().content_hash.size(), 16u);

  auto page = doc->loadPage(0);
  ASSERT_TRUE(page.ok()) << page.error().describe();
  EXPECT_EQ(page->image.size(), src.size());
  EXPECT_EQ(page->image.type(), CV_8UC1);
  EXPECT_EQ(meanAbsDiff(page->image, src), 0.0);  // lossless, dimensions preserved
  EXPECT_TRUE(page->metadata.dpi_known);
  EXPECT_NEAR(page->metadata.dpi_x, 400.0, 0.1);
  EXPECT_NEAR(page->metadata.width_pt, 320 * 72.0 / 400.0, 0.05);
}

TEST(ImageImport, PngRgbaIsCompositedOntoWhite) {
  TempDir dir;
  cv::Mat rgba(50, 60, CV_8UC4, cv::Scalar(0, 0, 0, 0));        // fully transparent black
  cv::rectangle(rgba, {10, 10}, {20, 20}, cv::Scalar(0, 0, 0, 255), cv::FILLED);  // opaque black square
  const auto path = dir.file("alpha.png");
  ASSERT_TRUE(cv::imwrite(path.string(), rgba));

  auto pages = DocumentImporter().importAllPages(path);
  ASSERT_TRUE(pages.ok()) << pages.error().describe();
  const cv::Mat& img = pages->front().image;
  EXPECT_EQ(img.type(), CV_8UC3);
  EXPECT_EQ(img.at<cv::Vec3b>(0, 0), cv::Vec3b(255, 255, 255));
  EXPECT_EQ(img.at<cv::Vec3b>(15, 15), cv::Vec3b(0, 0, 0));
  EXPECT_EQ(pages->front().metadata.source_channels, 4);
}

TEST(ImageImport, Png16BitIsScaledTo8Bit) {
  TempDir dir;
  cv::Mat img16(20, 20, CV_16UC1, cv::Scalar(65535));
  img16(cv::Rect(0, 0, 10, 20)).setTo(0);
  const auto path = dir.file("deep.png");
  ASSERT_TRUE(cv::imwrite(path.string(), img16));
  auto pages = DocumentImporter().importAllPages(path);
  ASSERT_TRUE(pages.ok()) << pages.error().describe();
  const auto& page = pages->front();
  EXPECT_EQ(page.image.type(), CV_8UC1);
  EXPECT_EQ(page.image.at<unsigned char>(5, 15), 255);
  EXPECT_EQ(page.image.at<unsigned char>(5, 5), 0);
  EXPECT_EQ(page.metadata.source_bit_depth, 16);
}

TEST(ImageImport, JpegColour) {
  TempDir dir;
  const cv::Mat src = makeScoreLike(300, 200, true);
  const auto path = dir.file("scan.jpg");
  test::writeBytes(path, test::encodeJpegWithDpi(src, 200));
  auto doc = DocumentImporter().open(path);
  ASSERT_TRUE(doc.ok()) << doc.error().describe();
  EXPECT_EQ(doc->metadata().format, SourceFormat::kJpeg);
  auto page = doc->loadPage(0);
  ASSERT_TRUE(page.ok());
  EXPECT_EQ(page->image.size(), src.size());
  EXPECT_EQ(page->image.type(), CV_8UC3);
  EXPECT_LT(meanAbsDiff(page->image, src), 4.0);  // lossy but close
  EXPECT_DOUBLE_EQ(page->metadata.dpi_x, 200.0);
  EXPECT_EQ(page->metadata.source_channels, 3);
}

TEST(ImageImport, JpegWithoutDensityUsesFallbackDpi) {
  TempDir dir;
  const auto path = dir.file("nodpi.jpg");
  ASSERT_TRUE(cv::imwrite(path.string(), makeScoreLike(100, 80, false)));  // OpenCV writes aspect-only JFIF
  ImportOptions opt;
  opt.fallback_image_dpi = 250;
  auto pages = DocumentImporter(opt).importAllPages(path);
  ASSERT_TRUE(pages.ok());
  EXPECT_FALSE(pages->front().metadata.dpi_known);
  EXPECT_DOUBLE_EQ(pages->front().metadata.dpi_x, 250.0);
}

TEST(ImageImport, TiffSinglePageWithResolution) {
  TempDir dir;
  const cv::Mat src = makeScoreLike(256, 128, false);
  const auto path = dir.file("page.tif");
  ASSERT_TRUE(cv::imwrite(path.string(), src,
                          {cv::IMWRITE_TIFF_RESUNIT, 2, cv::IMWRITE_TIFF_XDPI, 300, cv::IMWRITE_TIFF_YDPI, 300}));
  auto doc = DocumentImporter().open(path);
  ASSERT_TRUE(doc.ok()) << doc.error().describe();
  EXPECT_EQ(doc->metadata().format, SourceFormat::kTiff);
  auto page = doc->loadPage(0);
  ASSERT_TRUE(page.ok());
  EXPECT_EQ(meanAbsDiff(page->image, src), 0.0);
  EXPECT_TRUE(page->metadata.dpi_known);
  EXPECT_DOUBLE_EQ(page->metadata.dpi_x, 300.0);
}

TEST(ImageImport, TiffMultiPagePreservesOrder) {
  TempDir dir;
  std::vector<cv::Mat> pages;
  for (int i = 0; i < 4; ++i) {
    cv::Mat p(200, 160 + 10 * i, CV_8UC1, cv::Scalar(255));
    for (int b = 0; b <= i; ++b) cv::rectangle(p, {10, 20 + 30 * b}, {p.cols - 10, 30 + 30 * b}, 0, cv::FILLED);
    pages.push_back(p);
  }
  const auto path = dir.file("multi.tiff");
  ASSERT_TRUE(cv::imwritemulti(path.string(), pages));
  auto doc = DocumentImporter().open(path);
  ASSERT_TRUE(doc.ok()) << doc.error().describe();
  ASSERT_EQ(doc->pageCount(), 4u);
  auto all = doc->loadAllPages();
  ASSERT_TRUE(all.ok());
  for (int i = 0; i < 4; ++i) {
    const auto& page = (*all)[static_cast<std::size_t>(i)];
    EXPECT_EQ(page.metadata.index, static_cast<std::size_t>(i));
    EXPECT_EQ(page.image.cols, 160 + 10 * i);
    EXPECT_EQ(test::countHorizontalBars(page.image), i + 1);
  }
}

TEST(ImageImport, BilevelTiffTypicalOfFaxScans) {
  TempDir dir;
  cv::Mat src = makeScoreLike(203, 101, false);  // width not a multiple of 8
  cv::threshold(src, src, 128, 255, cv::THRESH_BINARY);
  const auto path = dir.file("bilevel.tif");
  test::writeBytes(path, test::encodeBilevelTiff(src, 600));
  auto pages = DocumentImporter().importAllPages(path);
  ASSERT_TRUE(pages.ok()) << pages.error().describe();
  const auto& page = pages->front();
  EXPECT_EQ(page.metadata.source_bit_depth, 1);
  EXPECT_DOUBLE_EQ(page.metadata.dpi_x, 600.0);
  cv::Mat gray = page.image;
  if (gray.channels() == 3) cv::cvtColor(gray, gray, cv::COLOR_BGR2GRAY);
  EXPECT_EQ(meanAbsDiff(gray, src), 0.0);
}

// ------------------------------------------------------------------ PDF

TEST(PdfImport, SinglePageDefault300Dpi) {
  requirePdf();
  TempDir dir;
  const auto path = dir.file("one.pdf");
  test::writeBytes(path, PdfBuilder()
                             .setInfo("Etude No. 1", "Test Composer")
                             .addPage({595, 842, 0, PdfBuilder::barsContent(3, 595, 842), {}})
                             .build());
  auto doc = DocumentImporter().open(path);
  ASSERT_TRUE(doc.ok()) << doc.error().describe();
  const auto& meta = doc->metadata();
  EXPECT_EQ(meta.format, SourceFormat::kPdf);
  EXPECT_EQ(meta.page_count, 1u);
  EXPECT_EQ(meta.title, "Etude No. 1");
  EXPECT_EQ(meta.author, "Test Composer");
  EXPECT_EQ(meta.producer, "NavaSync test PdfBuilder");
  EXPECT_EQ(meta.pdf_version, 17);

  auto page = doc->loadPage(0);
  ASSERT_TRUE(page.ok()) << page.error().describe();
  EXPECT_EQ(page->image.cols, std::lround(595 / 72.0 * 300));
  EXPECT_EQ(page->image.rows, std::lround(842 / 72.0 * 300));
  EXPECT_EQ(page->image.type(), CV_8UC3);
  EXPECT_DOUBLE_EQ(page->metadata.dpi_x, 300.0);
  EXPECT_DOUBLE_EQ(page->metadata.width_pt, 595.0);
  EXPECT_EQ(test::countHorizontalBars(page->image), 3);
  EXPECT_EQ(page->image.at<cv::Vec3b>(5, 5), cv::Vec3b(255, 255, 255));  // white background
}

TEST(PdfImport, MultiPagePreservesOrderAndSizes) {
  requirePdf();
  TempDir dir;
  PdfBuilder builder;
  for (int i = 0; i < 5; ++i) {
    const double w = 500 + 10 * i, h = 700;
    builder.addPage({w, h, 0, PdfBuilder::barsContent(i + 1, w, h), {}});
  }
  const auto path = dir.file("five.pdf");
  test::writeBytes(path, builder.build());

  ImportOptions opt;
  opt.pdf_dpi = 100;  // keep the test fast
  auto doc = DocumentImporter(opt).open(path);
  ASSERT_TRUE(doc.ok()) << doc.error().describe();
  ASSERT_EQ(doc->pageCount(), 5u);
  for (std::size_t i = 0; i < 5; ++i) {
    auto meta = doc->pageMetadata(i);
    ASSERT_TRUE(meta.ok());
    EXPECT_EQ(meta->index, i);
    EXPECT_DOUBLE_EQ(meta->width_pt, 500.0 + 10.0 * static_cast<double>(i));
    auto page = doc->loadPage(i);
    ASSERT_TRUE(page.ok());
    EXPECT_EQ(page->image.cols, meta->pixel_width);
    EXPECT_EQ(test::countHorizontalBars(page->image), static_cast<int>(i) + 1) << "page " << i;
  }
}

TEST(PdfImport, ConfigurableResolution) {
  requirePdf();
  TempDir dir;
  const auto path = dir.file("dpi.pdf");
  test::writeBytes(path, PdfBuilder().addPage({612, 792, 0, PdfBuilder::barsContent(2, 612, 792), {}}).build());
  for (double dpi : {72.0, 150.0, 300.0, 600.0}) {
    ImportOptions opt;
    opt.pdf_dpi = dpi;
    auto page = DocumentImporter(opt).open(path).value().loadPage(0);
    ASSERT_TRUE(page.ok());
    EXPECT_EQ(page->image.cols, std::lround(612 / 72.0 * dpi)) << dpi;
    EXPECT_EQ(page->image.rows, std::lround(792 / 72.0 * dpi)) << dpi;
    EXPECT_DOUBLE_EQ(page->metadata.dpi_y, dpi);
    EXPECT_EQ(test::countHorizontalBars(page->image), 2);
  }
}

TEST(PdfImport, RotatedPageReportsEffectiveSize) {
  requirePdf();
  TempDir dir;
  const auto path = dir.file("rot.pdf");
  test::writeBytes(path, PdfBuilder().addPage({612, 792, 90, PdfBuilder::barsContent(1, 612, 792), {}}).build());
  ImportOptions opt;
  opt.pdf_dpi = 72;
  auto doc = DocumentImporter(opt).open(path);
  ASSERT_TRUE(doc.ok());
  auto page = doc->loadPage(0);
  ASSERT_TRUE(page.ok());
  EXPECT_EQ(page->metadata.pdf_rotation_deg, 90);
  EXPECT_EQ(page->image.cols, 792);
  EXPECT_EQ(page->image.rows, 612);
}

TEST(PdfImport, EmbeddedScanImage) {
  requirePdf();
  TempDir dir;
  cv::Mat scan = makeScoreLike(400, 300, false);
  const auto path = dir.file("scan.pdf");
  test::writeBytes(path, PdfBuilder().addPage({400 * 72.0 / 100, 300 * 72.0 / 100, 0, "", scan}).build());
  ImportOptions opt;
  opt.pdf_dpi = 100;  // 1 image pixel per output pixel
  auto page = DocumentImporter(opt).open(path).value().loadPage(0);
  ASSERT_TRUE(page.ok()) << page.error().describe();
  cv::Mat gray;
  cv::cvtColor(page->image, gray, cv::COLOR_BGR2GRAY);
  ASSERT_EQ(gray.size(), scan.size());
  EXPECT_LT(meanAbsDiff(gray, scan), 3.0);
}

TEST(PdfImport, CorruptedPdfIsRejected) {
  requirePdf();
  TempDir dir;
  auto bytes = PdfBuilder().addPage({612, 792, 0, "", {}}).build();
  // Keep the header, destroy the body, xref and trailer.
  std::vector<unsigned char> corrupted(bytes.begin(), bytes.begin() + 15);
  corrupted.insert(corrupted.end(), 200, 'x');
  const auto path = dir.file("broken.pdf");
  test::writeBytes(path, corrupted);
  auto doc = DocumentImporter().open(path);
  ASSERT_FALSE(doc.ok());
  EXPECT_EQ(doc.error().code, ErrorCode::kCorruptedData);
}

TEST(PdfImport, PageLimitProtectsMemory) {
  requirePdf();
  TempDir dir;
  const auto path = dir.file("big.pdf");
  test::writeBytes(path, PdfBuilder().addPage({14400, 14400, 0, "", {}}).build());  // 200 x 200 inch
  auto doc = DocumentImporter().open(path);
  ASSERT_TRUE(doc.ok());
  auto page = doc->loadPage(0);
  ASSERT_FALSE(page.ok());
  EXPECT_EQ(page.error().code, ErrorCode::kResourceExhausted);
}

// ------------------------------------------------------------------ errors

TEST(ImportErrors, MissingFile) {
  auto doc = DocumentImporter().open("/definitely/not/here/score.pdf");
  ASSERT_FALSE(doc.ok());
  EXPECT_EQ(doc.error().code, ErrorCode::kFileNotFound);
}

TEST(ImportErrors, Directory) {
  TempDir dir;
  auto doc = DocumentImporter().open(dir.path());
  ASSERT_FALSE(doc.ok());
  EXPECT_EQ(doc.error().code, ErrorCode::kInvalidArgument);
}

TEST(ImportErrors, EmptyFile) {
  TempDir dir;
  test::writeBytes(dir.file("empty.png"), {});
  auto doc = DocumentImporter().open(dir.file("empty.png"));
  ASSERT_FALSE(doc.ok());
  EXPECT_EQ(doc.error().code, ErrorCode::kCorruptedData);
}

TEST(ImportErrors, UnsupportedFormat) {
  TempDir dir;
  const auto path = dir.file("notes.txt");
  test::writeBytes(path, {'h', 'e', 'l', 'l', 'o', '\n'});
  auto doc = DocumentImporter().open(path);
  ASSERT_FALSE(doc.ok());
  EXPECT_EQ(doc.error().code, ErrorCode::kUnsupportedFormat);

  const auto bmp = dir.file("img.bmp");
  ASSERT_TRUE(cv::imwrite(bmp.string(), cv::Mat(10, 10, CV_8UC1, cv::Scalar(0))));
  auto bmpDoc = DocumentImporter().open(bmp);
  ASSERT_FALSE(bmpDoc.ok());
  EXPECT_EQ(bmpDoc.error().code, ErrorCode::kUnsupportedFormat);
}

TEST(ImportErrors, ExtensionDoesNotMatchContent) {
  TempDir dir;
  const auto path = dir.file("fake.png");
  test::writeBytes(path, {'n', 'o', 't', ' ', 'a', ' ', 'p', 'n', 'g'});
  auto doc = DocumentImporter().open(path);
  ASSERT_FALSE(doc.ok());
  EXPECT_EQ(doc.error().code, ErrorCode::kCorruptedData);
}

TEST(ImportErrors, TruncatedImages) {
  TempDir dir;
  std::vector<unsigned char> png;
  cv::imencode(".png", makeScoreLike(200, 100, false), png);
  png.resize(40);
  test::writeBytes(dir.file("cut.png"), png);
  auto doc = DocumentImporter().open(dir.file("cut.png"));
  ASSERT_FALSE(doc.ok());
  EXPECT_EQ(doc.error().code, ErrorCode::kCorruptedData);

  std::vector<unsigned char> tif = {'I', 'I', 42, 0, 8, 0, 0, 0, 0, 0};
  test::writeBytes(dir.file("cut.tif"), tif);
  auto tdoc = DocumentImporter().open(dir.file("cut.tif"));
  ASSERT_FALSE(tdoc.ok());
  EXPECT_EQ(tdoc.error().code, ErrorCode::kCorruptedData);
}

TEST(ImportErrors, InvalidOptions) {
  ImportOptions opt;
  opt.pdf_dpi = 10;
  EXPECT_FALSE(opt.validate().ok());
  TempDir dir;
  ASSERT_TRUE(cv::imwrite(dir.file("a.png").string(), makeScoreLike(50, 50, false)));
  auto doc = DocumentImporter(opt).open(dir.file("a.png"));
  ASSERT_FALSE(doc.ok());
  EXPECT_EQ(doc.error().code, ErrorCode::kInvalidArgument);
}

TEST(ImportErrors, PageIndexOutOfRange) {
  TempDir dir;
  ASSERT_TRUE(cv::imwrite(dir.file("a.png").string(), makeScoreLike(50, 50, false)));
  auto doc = DocumentImporter().open(dir.file("a.png"));
  ASSERT_TRUE(doc.ok());
  EXPECT_EQ(doc->loadPage(1).error().code, ErrorCode::kOutOfRange);
  EXPECT_EQ(doc->pageMetadata(7).error().code, ErrorCode::kOutOfRange);
}

TEST(ImportErrors, FileSizeLimit) {
  TempDir dir;
  ASSERT_TRUE(cv::imwrite(dir.file("a.png").string(), makeScoreLike(50, 50, false)));
  ImportOptions opt;
  opt.max_file_bytes = 16;
  auto doc = DocumentImporter(opt).open(dir.file("a.png"));
  ASSERT_FALSE(doc.ok());
  EXPECT_EQ(doc.error().code, ErrorCode::kResourceExhausted);
}

// ------------------------------------------------------------------ preservation

TEST(ImportPreservation, SourceFileAndPagesAreNotModified) {
  TempDir dir;
  const auto path = dir.file("keep.png");
  ASSERT_TRUE(cv::imwrite(path.string(), makeScoreLike(120, 90, false)));
  const auto before = test::readBytes(path);

  auto doc = DocumentImporter().open(path);
  ASSERT_TRUE(doc.ok());
  auto first = doc->loadPage(0);
  ASSERT_TRUE(first.ok());
  first->image.setTo(cv::Scalar(0));  // caller scribbles on its copy
  auto second = doc->loadPage(0);
  ASSERT_TRUE(second.ok());
  EXPECT_GT(cv::countNonZero(second->image), 0) << "document page must be unaffected by caller edits";

  EXPECT_EQ(test::readBytes(path), before);
  auto again = DocumentImporter().open(path);
  ASSERT_TRUE(again.ok());
  EXPECT_EQ(again->metadata().content_hash, doc->metadata().content_hash);
}

TEST(ImportPreservation, OpenMemoryMatchesOpenFile) {
  TempDir dir;
  const auto path = dir.file("m.png");
  ASSERT_TRUE(cv::imwrite(path.string(), makeScoreLike(64, 48, true)));
  auto fromFile = DocumentImporter().open(path);
  auto fromMem = DocumentImporter().openMemory(test::readBytes(path), "m.png");
  ASSERT_TRUE(fromFile.ok());
  ASSERT_TRUE(fromMem.ok());
  EXPECT_EQ(fromFile->metadata().content_hash, fromMem->metadata().content_hash);
  EXPECT_EQ(meanAbsDiff(fromFile->loadPage(0)->image, fromMem->loadPage(0)->image), 0.0);
}
