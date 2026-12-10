#include <gtest/gtest.h>

#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>

#include "document/raster_header.hpp"
#include "fixtures.hpp"
#include "navasync/document/format_detection.hpp"

using namespace navasync;

namespace {
std::vector<unsigned char> bytes(std::initializer_list<unsigned char> b) { return b; }
}  // namespace

TEST(FormatDetection, RecognisesMagicBytes) {
  EXPECT_EQ(detectFormat(bytes({0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A, 0})), SourceFormat::kPng);
  EXPECT_EQ(detectFormat(bytes({0xFF, 0xD8, 0xFF, 0xE0})), SourceFormat::kJpeg);
  EXPECT_EQ(detectFormat(bytes({'I', 'I', 42, 0, 8, 0, 0, 0})), SourceFormat::kTiff);
  EXPECT_EQ(detectFormat(bytes({'M', 'M', 0, 42, 0, 0, 0, 8})), SourceFormat::kTiff);
  EXPECT_EQ(detectFormat(bytes({'%', 'P', 'D', 'F', '-', '1', '.', '4'})), SourceFormat::kPdf);
}

TEST(FormatDetection, PdfHeaderAfterLeadingJunk) {
  std::vector<unsigned char> b(100, ' ');
  const char* hdr = "%PDF-1.7";
  b.insert(b.end(), hdr, hdr + 8);
  EXPECT_EQ(detectFormat(b), SourceFormat::kPdf);
}

TEST(FormatDetection, UnknownAndTruncated) {
  EXPECT_EQ(detectFormat(bytes({})), SourceFormat::kUnknown);
  EXPECT_EQ(detectFormat(bytes({0x89, 'P'})), SourceFormat::kUnknown);
  EXPECT_EQ(detectFormat(bytes({'B', 'M', 0, 0})), SourceFormat::kUnknown);  // BMP is not supported
  EXPECT_EQ(detectFormat(bytes({'h', 'e', 'l', 'l', 'o'})), SourceFormat::kUnknown);
}

TEST(FormatDetection, Extensions) {
  EXPECT_EQ(formatFromExtension("a/score.PDF"), SourceFormat::kPdf);
  EXPECT_EQ(formatFromExtension("x.jpeg"), SourceFormat::kJpeg);
  EXPECT_EQ(formatFromExtension("x.JPG"), SourceFormat::kJpeg);
  EXPECT_EQ(formatFromExtension("x.tif"), SourceFormat::kTiff);
  EXPECT_EQ(formatFromExtension("x.png"), SourceFormat::kPng);
  EXPECT_EQ(formatFromExtension("x.bmp"), SourceFormat::kUnknown);
  EXPECT_EQ(formatFromExtension("noext"), SourceFormat::kUnknown);
}

TEST(RasterHeader, PngIhdrAndPhys) {
  cv::Mat img(30, 40, CV_8UC3, cv::Scalar(255, 255, 255));
  const auto png = test::encodePngWithDpi(img, 600);
  const auto info = detail::parseRasterHeaders(png, SourceFormat::kPng);
  ASSERT_EQ(info.size(), 1u);
  EXPECT_EQ(info[0].width, 40);
  EXPECT_EQ(info[0].height, 30);
  EXPECT_EQ(info[0].channels, 3);
  EXPECT_EQ(info[0].bits_per_sample, 8);
  ASSERT_TRUE(info[0].dpi_known);
  EXPECT_NEAR(info[0].dpi_x, 600.0, 0.1);
}

TEST(RasterHeader, JpegSofAndJfif) {
  cv::Mat img(31, 47, CV_8UC1, cv::Scalar(200));
  const auto jpg = test::encodeJpegWithDpi(img, 150);
  const auto info = detail::parseRasterHeaders(jpg, SourceFormat::kJpeg);
  ASSERT_EQ(info.size(), 1u);
  EXPECT_EQ(info[0].width, 47);
  EXPECT_EQ(info[0].height, 31);
  EXPECT_EQ(info[0].channels, 1);
  ASSERT_TRUE(info[0].dpi_known);
  EXPECT_DOUBLE_EQ(info[0].dpi_x, 150.0);
}

TEST(RasterHeader, BilevelTiff) {
  cv::Mat img(20, 33, CV_8UC1, cv::Scalar(255));
  const auto tif = test::encodeBilevelTiff(img, 400);
  const auto info = detail::parseRasterHeaders(tif, SourceFormat::kTiff);
  ASSERT_EQ(info.size(), 1u);
  EXPECT_EQ(info[0].width, 33);
  EXPECT_EQ(info[0].bits_per_sample, 1);
  EXPECT_EQ(info[0].channels, 1);
  ASSERT_TRUE(info[0].dpi_known);
  EXPECT_DOUBLE_EQ(info[0].dpi_y, 400.0);
}

TEST(RasterHeader, MalformedInputDoesNotCrash) {
  std::vector<unsigned char> junk = {'I', 'I', 42, 0, 0xFF, 0xFF, 0xFF, 0x7F};  // IFD offset out of range
  EXPECT_NO_THROW((void)detail::parseRasterHeaders(junk, SourceFormat::kTiff));
  std::vector<unsigned char> loop = {'I', 'I', 42, 0, 8, 0, 0, 0, 0, 0, 8, 0, 0, 0};  // IFD points to itself
  EXPECT_NO_THROW((void)detail::parseRasterHeaders(loop, SourceFormat::kTiff));
  std::vector<unsigned char> png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A, 0xFF, 0xFF, 0xFF, 0xFF, 'I', 'H'};
  EXPECT_NO_THROW((void)detail::parseRasterHeaders(png, SourceFormat::kPng));
  std::vector<unsigned char> jpg = {0xFF, 0xD8, 0xFF, 0xE0, 0x00};
  EXPECT_NO_THROW((void)detail::parseRasterHeaders(jpg, SourceFormat::kJpeg));
}
