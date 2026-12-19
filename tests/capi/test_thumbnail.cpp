// Regression tests for page thumbnails through the C ABI (ns_session_thumbnail),
// the entry point that crashed on Android ARM64 (SIGBUS while unwinding an
// exception). They cover JPEG/PNG and single/multi-page PDF thumbnails,
// invalid session handles, corrupted files, repeated and concurrent requests,
// exceptions thrown and caught inside the engine, and buffer ownership.

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include <opencv2/imgproc.hpp>

#include "fixtures.hpp"
#include "navasync/navasync_c.h"
#include "synthetic_score.hpp"

namespace fs = std::filesystem;
using namespace navasync::test;

namespace {

std::string lastError() {
  char* s = ns_last_error();
  std::string out = s ? s : "";
  ns_string_free(s);
  return out;
}

/// Owns an ns_image for the duration of a test.
struct Image {
  ns_image img{0, 0, 0, nullptr};
  Image() = default;
  Image(const Image&) = delete;
  Image& operator=(const Image&) = delete;
  ~Image() { ns_image_free(&img); }
};

/// Checks an RGBA thumbnail: size, stride and opaque, non-blank content.
void expectValidThumbnail(const ns_image& img, int max_dimension) {
  ASSERT_NE(img.pixels, nullptr);
  EXPECT_GT(img.width, 0);
  EXPECT_GT(img.height, 0);
  EXPECT_LE(std::max(img.width, img.height), max_dimension);
  EXPECT_EQ(img.stride, img.width * 4);
  bool dark = false, light = false;
  for (int y = 0; y < img.height; ++y) {
    const uint8_t* row = img.pixels + static_cast<std::ptrdiff_t>(y) * img.stride;
    for (int x = 0; x < img.width; ++x) {
      ASSERT_EQ(row[4 * x + 3], 255) << "alpha at " << x << "," << y;
      const int v = row[4 * x];
      dark = dark || v < 128;
      light = light || v >= 128;
    }
  }
  EXPECT_TRUE(dark && light) << "thumbnail is blank";
}

class Thumbnails : public ::testing::Test {
 protected:
  static void SetUpTestSuite() {
    dir_ = fs::temp_directory_path() /
           ("navasync_thumbnail_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
            "_" + std::to_string(std::random_device{}()));
    fs::remove_all(dir_);
    fs::create_directories(dir_);
    SyntheticScoreOptions o;
    o.width = 900;
    o.height = 700;
    o.staves = 2;
    o.spacing = 18;
    o.first_staff_top = 150;
    o.seed = 5;
    const auto score = generateScore(o);
    writeBytes(dir_ / "score.png", encodePngWithDpi(score.image, 200));
    writeBytes(dir_ / "score.jpg", encodeJpegWithDpi(score.image, 200));
    cv::Mat bgr;
    cv::cvtColor(score.image, bgr, cv::COLOR_GRAY2BGR);
    writeBytes(dir_ / "score_color.png", encodePngWithDpi(bgr, 200));

    const double w = score.image.cols * 72.0 / 200, h = score.image.rows * 72.0 / 200;
    writeBytes(dir_ / "one.pdf", PdfBuilder().addPage({w, h, 0, "", score.image}).build());
    PdfBuilder multi;
    for (int i = 0; i < 3; ++i) multi.addPage({w, h, 0, PdfBuilder::barsContent(i + 1, w, h), cv::Mat()});
    writeBytes(dir_ / "three.pdf", multi.build());

    writeBytes(dir_ / "corrupt.png", {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n', 1, 2, 3});
    writeBytes(dir_ / "corrupt.jpg", {0xFF, 0xD8, 0xFF, 0xE0, 0, 0x10, 'J', 'F', 'I', 'F', 0, 1});
    writeBytes(dir_ / "corrupt.pdf", {'%', 'P', 'D', 'F', '-', '1', '.', '7', '\n', 'g', 'a', 'r', 'b', 'a', 'g', 'e'});
    auto truncated = readBytes(dir_ / "one.pdf");
    truncated.resize(truncated.size() / 3);
    writeBytes(dir_ / "truncated.pdf", truncated);
  }
  static void TearDownTestSuite() {
    std::error_code ec;
    fs::remove_all(dir_, ec);
  }
  void SetUp() override {
    s_ = ns_session_create();
    ASSERT_NE(s_, nullptr);
  }
  void TearDown() override { ns_session_destroy(s_); }

  ns_status open(const char* name) { return ns_session_open(s_, (dir_ / name).string().c_str()); }

  static fs::path dir_;
  ns_session* s_ = nullptr;
};
fs::path Thumbnails::dir_;

TEST_F(Thumbnails, PngThumbnail) {
  ASSERT_EQ(open("score.png"), NS_OK) << lastError();
  Image t;
  ASSERT_EQ(ns_session_thumbnail(s_, 0, 128, &t.img), NS_OK) << lastError();
  expectValidThumbnail(t.img, 128);
}

TEST_F(Thumbnails, ColorPngThumbnail) {
  ASSERT_EQ(open("score_color.png"), NS_OK) << lastError();
  Image t;
  ASSERT_EQ(ns_session_thumbnail(s_, 0, 200, &t.img), NS_OK) << lastError();
  expectValidThumbnail(t.img, 200);
}

TEST_F(Thumbnails, JpegThumbnail) {
  ASSERT_EQ(open("score.jpg"), NS_OK) << lastError();
  Image t;
  ASSERT_EQ(ns_session_thumbnail(s_, 0, 200, &t.img), NS_OK) << lastError();
  expectValidThumbnail(t.img, 200);
}

TEST_F(Thumbnails, DefaultMaxDimension) {
  ASSERT_EQ(open("score.png"), NS_OK) << lastError();
  Image t;
  ASSERT_EQ(ns_session_thumbnail(s_, 0, 0, &t.img), NS_OK) << lastError();
  expectValidThumbnail(t.img, 256);
  Image n;
  ASSERT_EQ(ns_session_thumbnail(s_, 0, -5, &n.img), NS_OK) << lastError();
  EXPECT_EQ(n.img.width, t.img.width);
}

TEST_F(Thumbnails, SinglePagePdfThumbnail) {
  if (!ns_pdf_supported()) GTEST_SKIP() << "built without PDFium";
  ASSERT_EQ(open("one.pdf"), NS_OK) << lastError();
  Image t;
  ASSERT_EQ(ns_session_thumbnail(s_, 0, 200, &t.img), NS_OK) << lastError();
  expectValidThumbnail(t.img, 200);
}

TEST_F(Thumbnails, MultiPagePdfThumbnails) {
  if (!ns_pdf_supported()) GTEST_SKIP() << "built without PDFium";
  ASSERT_EQ(open("three.pdf"), NS_OK) << lastError();
  ASSERT_EQ(ns_session_page_count(s_), 3);
  for (int page = 0; page < 3; ++page) {
    Image t;
    ASSERT_EQ(ns_session_thumbnail(s_, page, 160, &t.img), NS_OK) << "page " << page << ": " << lastError();
    expectValidThumbnail(t.img, 160);
  }
  Image beyond;
  EXPECT_EQ(ns_session_thumbnail(s_, 3, 160, &beyond.img), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(beyond.img.pixels, nullptr);
  Image negative;
  EXPECT_EQ(ns_session_thumbnail(s_, -1, 160, &negative.img), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(negative.img.pixels, nullptr);
}

TEST_F(Thumbnails, NoDocumentIsAnError) {
  Image t;
  const ns_status st = ns_session_thumbnail(s_, 0, 128, &t.img);
  EXPECT_NE(st, NS_OK);
  EXPECT_EQ(t.img.pixels, nullptr);
  EXPECT_FALSE(lastError().empty());
}

TEST_F(Thumbnails, CorruptedFilesAreRejectedWithoutCrashing) {
  for (const char* name : {"corrupt.png", "corrupt.jpg", "corrupt.pdf", "truncated.pdf", "missing.png"}) {
    SCOPED_TRACE(name);
    if (std::string(name).ends_with(".pdf") && !ns_pdf_supported()) continue;
    const ns_status st = open(name);
    if (st == NS_OK) {
      // A partially readable file may open: a thumbnail must then succeed or fail cleanly.
      Image t;
      const ns_status ts = ns_session_thumbnail(s_, 0, 128, &t.img);
      if (ts != NS_OK) {
        EXPECT_EQ(t.img.pixels, nullptr);
      }
      continue;
    }
    EXPECT_TRUE(st == NS_ERR_IO || st == NS_ERR_UNSUPPORTED) << st;
    EXPECT_FALSE(lastError().empty());
    Image t;
    EXPECT_NE(ns_session_thumbnail(s_, 0, 128, &t.img), NS_OK);
    EXPECT_EQ(t.img.pixels, nullptr);
  }
  // The session is still usable afterwards.
  ASSERT_EQ(open("score.png"), NS_OK) << lastError();
  Image t;
  EXPECT_EQ(ns_session_thumbnail(s_, 0, 128, &t.img), NS_OK) << lastError();
}

TEST_F(Thumbnails, InvalidSessionHandles) {
  Image t;
  EXPECT_EQ(ns_session_thumbnail(nullptr, 0, 128, &t.img), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(t.img.pixels, nullptr);
  EXPECT_EQ(ns_session_thumbnail(s_, 0, 128, nullptr), NS_ERR_INVALID_ARGUMENT);

  // A pointer that was never returned by ns_session_create() is rejected
  // without being dereferenced.
  alignas(16) unsigned char fake[256];
  std::fill(std::begin(fake), std::end(fake), static_cast<unsigned char>(0xAA));
  auto* bogus = reinterpret_cast<ns_session*>(fake);
  EXPECT_EQ(ns_session_thumbnail(bogus, 0, 128, &t.img), NS_ERR_INVALID_ARGUMENT);
  EXPECT_NE(lastError().find("invalid session"), std::string::npos);
  EXPECT_EQ(ns_session_open(bogus, (dir_ / "score.png").string().c_str()), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(ns_session_page_count(bogus), 0);
  ns_session_destroy(bogus);  // ignored

  // A destroyed handle is rejected, and destroying it twice is a no-op.
  ns_session* gone = ns_session_create();
  ASSERT_NE(gone, nullptr);
  ns_session_destroy(gone);
  EXPECT_EQ(ns_session_thumbnail(gone, 0, 128, &t.img), NS_ERR_INVALID_ARGUMENT);
  ns_session_destroy(gone);
  ns_session_destroy(nullptr);
}

TEST_F(Thumbnails, RepeatedRequestsAndReopen) {
  if (!ns_pdf_supported()) GTEST_SKIP() << "built without PDFium";
  for (int round = 0; round < 3; ++round) {
    for (const char* name : {"score.png", "three.pdf", "score.jpg", "one.pdf"}) {
      SCOPED_TRACE(name);
      ASSERT_EQ(open(name), NS_OK) << lastError();
      for (int i = 0; i < 10; ++i) {
        Image t;
        ASSERT_EQ(ns_session_thumbnail(s_, 0, 96 + 8 * i, &t.img), NS_OK) << lastError();
        expectValidThumbnail(t.img, 96 + 8 * i);
      }
    }
  }
  ASSERT_EQ(ns_session_close(s_), NS_OK);
  Image t;
  EXPECT_NE(ns_session_thumbnail(s_, 0, 128, &t.img), NS_OK);
  EXPECT_EQ(t.img.pixels, nullptr);
}

TEST_F(Thumbnails, ConcurrentRequestsOnOneSession) {
  if (!ns_pdf_supported()) GTEST_SKIP() << "built without PDFium";
  ASSERT_EQ(open("three.pdf"), NS_OK) << lastError();
  std::atomic<int> failures{0};
  std::vector<std::thread> threads;
  for (int t = 0; t < 6; ++t) {
    threads.emplace_back([&, t] {
      for (int i = 0; i < 15; ++i) {
        ns_image img{0, 0, 0, nullptr};
        if (ns_session_thumbnail(s_, (t + i) % 3, 120, &img) != NS_OK || !img.pixels || img.width <= 0) ++failures;
        ns_image_free(&img);
      }
    });
  }
  for (auto& th : threads) th.join();
  EXPECT_EQ(failures.load(), 0);
}

TEST_F(Thumbnails, ConcurrentSessions) {
  if (!ns_pdf_supported()) GTEST_SKIP() << "built without PDFium";
  std::atomic<int> failures{0};
  std::vector<std::thread> threads;
  for (int t = 0; t < 4; ++t) {
    threads.emplace_back([&, t] {
      ns_session* s = ns_session_create();
      if (!s) {
        ++failures;
        return;
      }
      const char* name = t % 2 ? "one.pdf" : "score.jpg";
      if (ns_session_open(s, (dir_ / name).string().c_str()) != NS_OK) ++failures;
      for (int i = 0; i < 10; ++i) {
        ns_image img{0, 0, 0, nullptr};
        if (ns_session_thumbnail(s, 0, 100, &img) != NS_OK || !img.pixels) ++failures;
        ns_image_free(&img);
      }
      ns_session_destroy(s);
    });
  }
  for (auto& th : threads) th.join();
  EXPECT_EQ(failures.load(), 0);
}

// A C++ exception thrown and caught inside the engine must unwind correctly.
// (On Android ARM64 any such exception crashed the process with SIGBUS before
// the engine linked the NDK libunwind privately.) A non-numeric value for a
// numeric parameter makes std::stod throw inside the library.
TEST_F(Thumbnails, ExceptionsCaughtInsideTheEngineAreSurvivable) {
  for (int i = 0; i < 20; ++i) {
    EXPECT_EQ(ns_session_set_parameter(s_, "import.pdf_dpi", "not-a-number"), NS_ERR_INVALID_ARGUMENT);
  }
  EXPECT_FALSE(lastError().empty());
  ASSERT_EQ(open("score.png"), NS_OK) << lastError();
  Image t;
  EXPECT_EQ(ns_session_thumbnail(s_, 0, 128, &t.img), NS_OK) << lastError();
}

TEST_F(Thumbnails, BufferOwnership) {
  ASSERT_EQ(open("score.png"), NS_OK) << lastError();
  ns_image img{0, 0, 0, nullptr};
  ASSERT_EQ(ns_session_thumbnail(s_, 0, 64, &img), NS_OK) << lastError();
  ASSERT_NE(img.pixels, nullptr);
  // The buffer belongs to the caller and outlives the session's document.
  ASSERT_EQ(ns_session_close(s_), NS_OK);
  volatile uint8_t sum = 0;
  for (int i = 0; i < img.stride * img.height; ++i) sum = static_cast<uint8_t>(sum + img.pixels[i]);
  (void)sum;
  ns_image_free(&img);
  EXPECT_EQ(img.pixels, nullptr);
  EXPECT_EQ(img.width, 0);
  EXPECT_EQ(img.height, 0);
  EXPECT_EQ(img.stride, 0);
  ns_image_free(&img);   // freeing an emptied image is a no-op
  ns_image_free(nullptr);
}

}  // namespace
