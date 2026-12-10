// Phase-2 integration: the complete pipeline with symbol recognition, the
// recognition artifacts (JSON, overlays) and the command line tool.

#include <gtest/gtest.h>

#include <cstdlib>
#include <fstream>
#include <sstream>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "fixtures.hpp"
#include "navasync/pipeline/omr_pipeline.hpp"
#include "recognition_fixture.hpp"

#ifndef _WIN32
#include <sys/wait.h>
#endif

using namespace navasync;
using namespace navasync::test;
namespace fs = std::filesystem;

namespace {

std::string readFile(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

PageResult runFull(const cv::Mat& image, PipelineConfig config = {}) {
  Page page;
  page.image = image;
  auto r = OmrPipeline(config).processPage(page);
  if (!r) {
    ADD_FAILURE() << r.error().describe();
    return {};
  }
  return std::move(r).value();
}

/// Ground-truth centre on the page (synthetic, upright) → rotated scan.
cv::Point2d rotateAbout(const cv::Mat& upright, const cv::Mat& scan, double degrees, cv::Point2d p) {
  const cv::Point2f c((upright.cols - 1) / 2.0f, (upright.rows - 1) / 2.0f);
  cv::Mat m = cv::getRotationMatrix2D(c, degrees, 1.0);
  m.at<double>(0, 2) += scan.cols / 2.0 - c.x;
  m.at<double>(1, 2) += scan.rows / 2.0 - c.y;
  return {m.at<double>(0, 0) * p.x + m.at<double>(0, 1) * p.y + m.at<double>(0, 2),
          m.at<double>(1, 0) * p.x + m.at<double>(1, 1) * p.y + m.at<double>(1, 2)};
}

}  // namespace

TEST(RecognitionPipeline, NoteheadsOnACompletePage) {
  const auto s = composeRandomPage(randomPage(201));
  const PageResult r = runFull(s.image);
  ASSERT_TRUE(r.recognition.performed);
  EXPECT_TRUE(r.recognition.graph.consistent());
  const auto sc = matchObjects(truthOf(s, GtKind::kNotehead), detectedOf(r.recognition.graph, SymbolType::kNotehead),
                               0.4 * s.staves[0].spacing);
  EXPECT_GE(sc.precision(), 0.97) << describe(sc);
  EXPECT_GE(sc.recall(), 0.97) << describe(sc);
  EXPECT_GE(sc.accuracy(), 0.97) << describe(sc);
  EXPECT_FALSE(r.recognition.timings.empty());
}

TEST(RecognitionPipeline, SkewedScanSymbolsMapBackToTheOriginalPage) {
  const auto s = composeRandomPage(randomPage(202, 20, 1, 4));
  const double angle = 1.4;
  cv::Mat scan = addGaussianNoise(reduceContrast(rotateExpand(s.image, angle), 40, 225), 8, 3);
  const PageResult r = runFull(scan);
  ASSERT_TRUE(r.deskew.skew_corrected);
  // Compare in original (scan) coordinates through original_center.
  std::vector<LabeledBox> truth, det;
  for (const auto* g : s.of(GtKind::kNotehead)) {
    const cv::Point2d c = rotateAbout(s.image, scan, angle, g->center);
    truth.push_back({cv::Rect(cv::Point(c) - cv::Point(10, 8), cv::Size(20, 16)), c, g->subtype, g->id});
  }
  for (const auto& sym : r.recognition.graph.symbols()) {
    if (sym.type != SymbolType::kNotehead) continue;
    det.push_back({sym.original_bounds, sym.original_center, sym.subtype, 0});
    // The original box contains the original centre.
    EXPECT_TRUE(cv::Rect2d(sym.original_bounds).contains(sym.original_center));
  }
  const auto sc = matchObjects(truth, det, 0.4 * s.staves[0].spacing, 2.0);
  EXPECT_GE(sc.recall(), 0.93) << describe(sc);
  EXPECT_GE(sc.precision(), 0.95) << describe(sc);
}

TEST(RecognitionPipeline, RecognitionCanBeDisabled) {
  const auto s = composeRandomPage(randomPage(203, 18, 0, 2));
  PipelineConfig cfg;
  cfg.recognition.enabled = false;
  const PageResult r = runFull(s.image, cfg);
  EXPECT_FALSE(r.recognition.performed);
  EXPECT_TRUE(r.recognition.graph.symbols().empty());
}

TEST(RecognitionPipeline, ArtifactsAndJson) {
  const auto s = composeRandomPage(randomPage(204, 18, 0, 3));
  const PageResult r = runFull(s.image);
  TempDir dir;
  auto written = writePageArtifacts(r, dir.path(), false, true);
  ASSERT_TRUE(written.ok()) << written.error().describe();
  const fs::path rec = dir.path() / "recognition";
  for (const char* name : {"recognized_symbols.json", "symbol_relationships.json", "recognition_report.json",
                           "06_noteheads.png", "all_detected_symbols.png"}) {
    ASSERT_TRUE(fs::exists(rec / name)) << name;
    EXPECT_GT(fs::file_size(rec / name), 0u) << name;
  }
  const cv::Mat overlay = cv::imread((rec / "06_noteheads.png").string());
  EXPECT_EQ(overlay.size(), r.deskew.binary.size());
  EXPECT_EQ(overlay.channels(), 3);

  const std::string symbols = readFile(rec / "recognized_symbols.json");
  EXPECT_NE(symbols.find("\"format\": \"navasync.symbols/1\""), std::string::npos);
  EXPECT_NE(symbols.find("\"id\": \"N1\""), std::string::npos);
  EXPECT_NE(symbols.find("\"original_bounds\""), std::string::npos);
  EXPECT_NE(symbols.find("\"staff_step\""), std::string::npos);
  const std::string report = readFile(rec / "recognition_report.json");
  EXPECT_NE(report.find("navasync.recognition_report/1"), std::string::npos);
  EXPECT_NE(report.find("\"rejected_candidates\""), std::string::npos);
  EXPECT_NE(readFile(rec / "symbol_relationships.json").find("navasync.relationships/1"), std::string::npos);

  const std::string summary = documentSummaryToJson(DocumentMetadata{}, {r});
  EXPECT_NE(summary.find("\"recognition_performed\": true"), std::string::npos);
}

#ifdef NAVASYNC_CLI_PATH
namespace {
int runCli(const std::string& args, const fs::path& log) {
  const std::string cmd = std::string("\"") + NAVASYNC_CLI_PATH + "\" " + args + " > \"" + log.string() + "\" 2>&1";
  const int rc = std::system(cmd.c_str());
#ifdef _WIN32
  return rc;
#else
  return WIFEXITED(rc) ? WEXITSTATUS(rc) : -1;
#endif
}
}  // namespace

TEST(RecognitionCli, StagesParametersAndOverlays) {
  TempDir dir;
  const auto s = composeRandomPage(randomPage(205, 18, 0, 3));
  const auto png = dir.file("page.png");
  ASSERT_TRUE(cv::imwrite(png.string(), s.image));
  const auto log = dir.file("log.txt");
  const auto out = dir.path() / "out";
  ASSERT_EQ(runCli("\"" + png.string() + "\" -o \"" + out.string() +
                       "\" --stages noteheads --overlays --param notehead.min_confidence=0.4 --min-confidence 0.4",
                   log),
            0)
      << readFile(log);
  EXPECT_NE(readFile(log).find("noteheads"), std::string::npos);
  EXPECT_TRUE(fs::exists(out / "page-001" / "recognition" / "06_noteheads.png"));
  EXPECT_TRUE(fs::exists(out / "page-001" / "recognition" / "recognized_symbols.json"));
  EXPECT_FALSE(fs::exists(out / "page-001" / "01_original.png"));  // overlays only, no debug images

  EXPECT_EQ(runCli("--list-params", log), 0);
  EXPECT_NE(readFile(log).find("notehead.opening_size"), std::string::npos);
  EXPECT_EQ(runCli("x.png --stages lyrics", log), 1);
  EXPECT_EQ(runCli("x.png --param notehead.bogus=1", log), 1);
  EXPECT_EQ(runCli("x.png --param notehead.opening_size", log), 1);
  EXPECT_EQ(runCli("x.png --param notehead.opening_size=abc", log), 1);
  EXPECT_EQ(runCli("x.png --param notehead.opening_size=9", log), 1);  // fails validation

  const auto out2 = dir.path() / "out2";
  ASSERT_EQ(runCli("\"" + png.string() + "\" -o \"" + out2.string() + "\" --no-recognition", log), 0) << readFile(log);
  EXPECT_FALSE(fs::exists(out2 / "page-001" / "recognition"));
}
#endif
