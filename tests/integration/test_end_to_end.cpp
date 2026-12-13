// End-to-end tests of the complete phase-1 pipeline (import → preprocessing
// → deskew → staff detection → staff removal), the artifact writer and the
// command line tool, plus regression tests on complete synthetic pages.

#include <gtest/gtest.h>

#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

#include <opencv2/core.hpp>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "fixtures.hpp"
#include "metrics.hpp"
#include "navasync/pipeline/omr_pipeline.hpp"
#include "synthetic_score.hpp"

#ifndef _WIN32
#include <sys/wait.h>
#endif

using namespace navasync;
namespace fs = std::filesystem;

namespace {

constexpr double kDpi = 200;

test::SyntheticScoreOptions pageOptions(std::uint32_t seed, bool grand = false) {
  test::SyntheticScoreOptions o;
  o.width = 1400;
  o.height = 1800;
  o.staves = 8;
  o.spacing = 18;
  o.first_staff_top = 200;
  o.grand_staff = grand;
  o.seed = seed;
  return o;
}

/// Writes a three-page PDF (upright, skewed scan, upside down) and returns
/// the ground truth of each page.
std::vector<test::SyntheticScore> writeThreePagePdf(const fs::path& path) {
  std::vector<test::SyntheticScore> truth{test::generateScore(pageOptions(101, true)),
                                          test::generateScore(pageOptions(102)),
                                          test::generateScore(pageOptions(103))};
  cv::Mat skewed = test::addGaussianNoise(test::reduceContrast(test::rotateExpand(truth[1].image, 1.5), 40, 230), 8, 5);
  cv::Mat upsideDown;
  cv::rotate(truth[2].image, upsideDown, cv::ROTATE_180);
  test::PdfBuilder pdf;
  pdf.setInfo("End-to-end sample", "NavaSync tests");
  for (const cv::Mat* m : {&truth[0].image, &skewed, &upsideDown}) {
    pdf.addPage({m->cols * 72.0 / kDpi, m->rows * 72.0 / kDpi, 0, "", *m});
  }
  test::writeBytes(path, pdf.build());
  return truth;
}

double symbolRetention(const PageResult& r, const test::SyntheticScore& s) {
  return test::coverage(r.removal.staff_removed, s.symbol_mask);
}

double staffRemoval(const PageResult& r, const test::SyntheticScore& s) {
  return test::coverage(r.removal.staff_mask, s.staff_mask & ~s.symbol_mask);
}

std::string readText(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

/// Structural JSON sanity check: balanced brackets outside strings.
bool balancedJson(const std::string& s) {
  int depth = 0;
  bool inString = false;
  for (std::size_t i = 0; i < s.size(); ++i) {
    const char c = s[i];
    if (inString) {
      if (c == '\\') ++i;
      else if (c == '"') inString = false;
      continue;
    }
    if (c == '"') inString = true;
    else if (c == '{' || c == '[') ++depth;
    else if (c == '}' || c == ']') {
      if (--depth < 0) return false;
    }
  }
  return depth == 0 && !inString;
}

}  // namespace

TEST(EndToEnd, MultiPagePdfThroughCompletePipeline) {
  test::TempDir dir;
  const auto pdf = dir.file("score.pdf");
  const auto truth = writeThreePagePdf(pdf);

  PipelineConfig cfg;
  cfg.import.pdf_dpi = kDpi;
  auto pages = OmrPipeline(cfg).processFile(pdf);
  ASSERT_TRUE(pages.ok()) << pages.error().describe();
  ASSERT_EQ(pages->size(), 3u);

  const auto& p0 = (*pages)[0];
  EXPECT_EQ(p0.original.size(), truth[0].image.size()) << "rendered at the authoring resolution";
  EXPECT_EQ(p0.staves.staves.size(), 8u);
  EXPECT_EQ(p0.staves.system_count, 4);
  EXPECT_TRUE(p0.deskew.transform.isIdentity());
  // Upright page: pixel-exact comparison with the ground truth.
  EXPECT_GT(staffRemoval(p0, truth[0]), 0.95);
  EXPECT_GT(symbolRetention(p0, truth[0]), 0.98);

  const auto& p1 = (*pages)[1];
  EXPECT_NEAR(p1.deskew.skew_angle_deg, 1.5, 0.1);
  EXPECT_TRUE(p1.deskew.skew_corrected);
  EXPECT_EQ(p1.staves.staves.size(), 8u);

  const auto& p2 = (*pages)[2];
  EXPECT_EQ(p2.deskew.orientation_deg, 180);
  EXPECT_EQ(p2.staves.staves.size(), 8u);
  // After the 180° correction the page equals the truth again.
  EXPECT_GT(staffRemoval(p2, truth[2]), 0.95);
  EXPECT_GT(symbolRetention(p2, truth[2]), 0.98);

  for (const auto& p : *pages) {
    EXPECT_GT(p.staves.confidence, 0.8) << "page " << p.page_index;
    // Partition invariant: nothing is invented, nothing is lost.
    EXPECT_EQ(cv::countNonZero((p.removal.staff_removed | p.removal.staff_mask) != p.deskew.binary), 0);
  }
}

TEST(EndToEnd, PageSelectionAndErrors) {
  test::TempDir dir;
  const auto pdf = dir.file("score.pdf");
  writeThreePagePdf(pdf);
  PipelineConfig cfg;
  cfg.import.pdf_dpi = 100;
  auto doc = DocumentImporter(cfg.import).open(pdf);
  ASSERT_TRUE(doc.ok());
  auto some = OmrPipeline(cfg).processDocument(*doc, {2});
  ASSERT_TRUE(some.ok());
  ASSERT_EQ(some->size(), 1u);
  EXPECT_EQ(some->front().page_index, 2u);

  auto outOfRange = OmrPipeline(cfg).processDocument(*doc, {7});
  ASSERT_FALSE(outOfRange.ok());
  EXPECT_EQ(outOfRange.error().code, ErrorCode::kOutOfRange);

  EXPECT_EQ(OmrPipeline(cfg).processFile(dir.file("missing.pdf")).error().code, ErrorCode::kFileNotFound);

  PipelineConfig bad;
  bad.import.pdf_dpi = -1;
  EXPECT_EQ(OmrPipeline(bad).processFile(pdf).error().code, ErrorCode::kInvalidArgument);

  Page empty;
  EXPECT_EQ(OmrPipeline().processPage(empty).error().code, ErrorCode::kInvalidArgument);
}

TEST(EndToEnd, BlankPageIsHandledWithoutStaves) {
  Page page;
  page.image = cv::Mat(1200, 900, CV_8UC1, cv::Scalar(245));
  auto r = OmrPipeline().processPage(page);
  ASSERT_TRUE(r.ok()) << r.error().describe();
  EXPECT_TRUE(r->preprocessing.blank_page);
  EXPECT_TRUE(r->staves.staves.empty());
  EXPECT_EQ(cv::countNonZero(r->removal.staff_removed), 0);
  EXPECT_FALSE(r->warnings.empty());
}

TEST(EndToEnd, DisabledStagesStillProduceConsistentOutput) {
  const auto s = test::generateScore(pageOptions(104));
  Page page;
  page.image = s.image;
  PipelineConfig cfg;
  cfg.deskew_enabled = false;
  cfg.staff_removal.enabled = false;
  auto r = OmrPipeline(cfg).processPage(page);
  ASSERT_TRUE(r.ok());
  EXPECT_TRUE(r->deskew.transform.isIdentity());
  EXPECT_EQ(r->staves.staves.size(), 8u);
  EXPECT_EQ(cv::countNonZero(r->removal.staff_removed != r->deskew.binary), 0);
  EXPECT_EQ(cv::countNonZero(r->removal.staff_mask), 0);
}

TEST(EndToEnd, ProcessingIsDeterministic) {
  const auto s = test::generateScore(pageOptions(105));
  Page page;
  page.image = test::addGaussianNoise(test::rotateExpand(s.image, -0.8), 10, 2);
  auto a = OmrPipeline().processPage(page);
  auto b = OmrPipeline().processPage(page);
  ASSERT_TRUE(a.ok() && b.ok());
  EXPECT_EQ(cv::countNonZero(a->removal.staff_removed != b->removal.staff_removed), 0);
  a->elapsed_ms = b->elapsed_ms = 0;
  EXPECT_EQ(pageResultToJson(*a), pageResultToJson(*b));
}

TEST(EndToEnd, ArtifactsAreWrittenForDebugAndNormalMode) {
  const auto s = test::generateScore(pageOptions(106, true));
  Page page;
  page.image = test::rotateExpand(s.image, 0.9);
  auto r = OmrPipeline().processPage(page);
  ASSERT_TRUE(r.ok());

  test::TempDir dir;
  auto normal = writePageArtifacts(*r, dir.path() / "normal", false);
  ASSERT_TRUE(normal.ok());
  // processed.png, staff_geometry.json and (symbol recognition is enabled by
  // default) the three recognition JSON files, the clef JSON file (clefs
  // with their candidates and rejection reasons), the three accidental JSON
  // files, four barline/measure and four signature/context JSON files, five
  // ledger line / extended staff geometry JSON files (step 14), four pitch
  // interpretation JSON files (step 15), six augmentation dot / duration /
  // rhythm / musical data JSON files (step 16); overlays only in debug mode.
  EXPECT_EQ(normal->size(), 32u);
  for (const char* name : {"recognized_clefs.json", "recognized_barlines.json", "recognized_measures.json", "symbol_measure_associations.json",
                           "barline_recognition_report.json", "recognized_key_signatures.json",
                           "recognized_time_signatures.json", "musical_context.json", "signature_recognition_report.json",
                           "recognized_ledger_lines.json", "ledger_line_associations.json", "extended_staff_geometry.json",
                           "staff_assignment_report.json", "ledger_line_recognition_report.json",
                           "interpreted_notes.json", "pitch_candidates.json", "pitch_recognition_report.json",
                           "interpretation_report.json", "recognized_augmentation_dots.json",
                           "interpreted_rests.json", "duration_candidates.json", "duration_recognition_report.json",
                           "measure_rhythm_report.json", "musical_data.json"}) {
    EXPECT_TRUE(fs::exists(dir.path() / "normal" / "recognition" / name)) << name;
  }
  EXPECT_TRUE(fs::exists(dir.path() / "normal" / "recognition" / "recognized_accidentals.json"));
  EXPECT_TRUE(fs::exists(dir.path() / "normal" / "recognition" / "accidental_associations.json"));
  EXPECT_TRUE(fs::exists(dir.path() / "normal" / "recognition" / "accidental_recognition_report.json"));
  EXPECT_TRUE(fs::exists(dir.path() / "normal" / "processed.png"));
  EXPECT_TRUE(fs::exists(dir.path() / "normal" / "recognition" / "recognized_symbols.json"));
  EXPECT_FALSE(fs::exists(dir.path() / "normal" / "recognition" / "all_detected_symbols.png"));

  auto debug = writePageArtifacts(*r, dir.path() / "debug", true);
  ASSERT_TRUE(debug.ok()) << debug.error().describe();
  for (const char* name : {"01_original.png", "02_grayscale.png", "03_normalized.png", "04_binary.png",
                           "05_deskewed.png", "06_deskewed_binary.png", "07_staff_overlay.png", "08_staff_mask.png",
                           "09_staff_removed.png", "10_removal_comparison.png", "processed.png",
                           "staff_geometry.json"}) {
    const auto p = dir.path() / "debug" / name;
    ASSERT_TRUE(fs::exists(p)) << name;
    EXPECT_GT(fs::file_size(p), 0u) << name;
  }
  // The processed image is the staff-removed page, black ink on white.
  const cv::Mat processed = cv::imread((dir.path() / "debug" / "processed.png").string(), cv::IMREAD_GRAYSCALE);
  ASSERT_EQ(processed.size(), r->removal.staff_removed.size());
  EXPECT_EQ(cv::countNonZero((255 - processed) != r->removal.staff_removed), 0);

  const std::string json = readText(dir.path() / "debug" / "staff_geometry.json");
  EXPECT_TRUE(balancedJson(json));
  EXPECT_NE(json.find("\"format\": \"navasync.page/1\""), std::string::npos);
  EXPECT_NE(json.find("\"staff_count\": 8"), std::string::npos);
  EXPECT_NE(json.find("\"skew_corrected\": true"), std::string::npos);
  EXPECT_NE(json.find("\"forward\""), std::string::npos);

  const std::string summary = documentSummaryToJson(DocumentMetadata{}, {*r});
  EXPECT_TRUE(balancedJson(summary));
  EXPECT_NE(summary.find("\"staves\": 8"), std::string::npos);
}

// --- regression: complete synthetic pages with metric thresholds ------------

struct RegressionCase {
  const char* name;
  int thickness;
  int spacing;
  bool grand;
  int gaps;
  double waviness;
  double rotation;
  double noise;
};

class PipelineRegression : public ::testing::TestWithParam<RegressionCase> {};

TEST_P(PipelineRegression, CompletePageMeetsQualityThresholds) {
  const RegressionCase c = GetParam();
  test::SyntheticScoreOptions o = pageOptions(200 + static_cast<std::uint32_t>(c.spacing * 7 + c.thickness));
  o.thickness = c.thickness;
  o.spacing = c.spacing;
  o.grand_staff = c.grand;
  o.gaps_per_line = c.gaps;
  o.gap_length = c.gaps > 0 ? 6 : 0;
  o.waviness = c.waviness;
  o.staves = 6;
  o.staff_distance = 0;
  const auto s = test::generateScore(o);
  Page page;
  page.image = s.image;
  if (c.rotation != 0) page.image = test::rotateExpand(page.image, c.rotation);
  if (c.noise > 0) page.image = test::addGaussianNoise(page.image, c.noise, 9);

  PipelineConfig cfg;
  // A sinusoidal deformation has a real net drift across the page, which the
  // deskewer may legitimately correct by a few hundredths of a degree; keep
  // that page in truth coordinates for the pixel-exact comparison.
  cfg.deskew_enabled = c.waviness == 0;
  auto r = OmrPipeline(cfg).processPage(page);
  ASSERT_TRUE(r.ok()) << r.error().describe();
  EXPECT_EQ(r->staves.staves.size(), s.staves.size());
  EXPECT_NEAR(r->staves.global_interline, c.spacing, 1.0);
  EXPECT_GT(r->staves.confidence, 0.75);
  if (c.rotation != 0) {
    EXPECT_NEAR(r->deskew.skew_angle_deg, c.rotation, 0.1);
    // Pixel metrics need the page in truth coordinates: check the
    // proportion of ink removed instead (staff lines are ~ the truth share).
    const double removedShare = static_cast<double>(r->removal.removed_pixels) / cv::countNonZero(r->deskew.binary);
    const double truthShare = static_cast<double>(cv::countNonZero(s.staff_mask & ~s.symbol_mask)) /
                              cv::countNonZero(s.staff_mask | s.symbol_mask);
    EXPECT_NEAR(removedShare, truthShare, 0.05);
    return;
  }
  ASSERT_EQ(r->removal.staff_removed.size(), s.image.size());
  EXPECT_GT(staffRemoval(*r, s), 0.94) << c.name;
  EXPECT_GT(symbolRetention(*r, s), 0.98) << c.name;
  // Line positions within 1 px of the truth.
  for (std::size_t i = 0; i < s.staves.size() && i < r->staves.staves.size(); ++i) {
    const auto& t = s.staves[i];
    for (int k = 0; k < 5; ++k) {
      const int x = (t.left + t.right) / 2;
      EXPECT_NEAR(r->staves.staves[i].lines[static_cast<std::size_t>(k)].yAt(x), t.lineCenter(k), 1.0 + c.waviness)
          << c.name << " staff " << i << " line " << k;
    }
  }
}

INSTANTIATE_TEST_SUITE_P(
    Pages, PipelineRegression,
    ::testing::Values(RegressionCase{"thin_lines", 1, 16, false, 0, 0, 0, 0},
                      RegressionCase{"standard", 2, 20, false, 0, 0, 0, 0},
                      RegressionCase{"thick_lines", 3, 24, true, 0, 0, 0, 0},
                      RegressionCase{"small_staff", 2, 12, false, 0, 0, 0, 0},
                      RegressionCase{"interrupted", 2, 18, false, 3, 0, 0, 0},
                      RegressionCase{"wavy", 2, 20, false, 0, 1.0, 0, 0},
                      RegressionCase{"skewed_noisy", 2, 18, true, 0, 0, -2.0, 10}),
    [](const ::testing::TestParamInfo<RegressionCase>& param_info) { return std::string(param_info.param.name); });

// --- command line tool -------------------------------------------------------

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

TEST(Cli, ProcessesPdfAndWritesDebugArtifacts) {
  test::TempDir dir;
  const auto pdf = dir.file("score.pdf");
  writeThreePagePdf(pdf);
  const auto out = dir.path() / "out";
  const auto log = dir.file("log.txt");
  ASSERT_EQ(runCli("\"" + pdf.string() + "\" -o \"" + out.string() + "\" --dpi 120 --pages 1,3 --debug", log), 0)
      << readText(log);
  EXPECT_TRUE(fs::exists(out / "document.json"));
  EXPECT_TRUE(fs::exists(out / "page-001" / "07_staff_overlay.png"));
  EXPECT_TRUE(fs::exists(out / "page-003" / "10_removal_comparison.png"));
  EXPECT_TRUE(fs::exists(out / "page-003" / "staff_geometry.json"));
  EXPECT_FALSE(fs::exists(out / "page-002")) << "page 2 was not selected";
  const std::string text = readText(log);
  EXPECT_NE(text.find("page 3: 8 staves"), std::string::npos) << text;
  EXPECT_TRUE(balancedJson(readText(out / "document.json")));
}

TEST(Cli, ImageInputWithPreprocessingOptions) {
  test::TempDir dir;
  const auto s = test::generateScore(pageOptions(107));
  const auto png = dir.file("page.png");
  test::writeBytes(png, test::encodePngWithDpi(test::reduceContrast(s.image, 60, 200), 200));
  const auto out = dir.path() / "out";
  const auto log = dir.file("log.txt");
  ASSERT_EQ(runCli("\"" + png.string() + "\" -o \"" + out.string() +
                       "\" --binarization sauvola --contrast clahe --denoise median --window 41 --despeckle 2"
                       " --no-orientation --trim-contacts --log-level error",
                   log),
            0)
      << readText(log);
  EXPECT_TRUE(fs::exists(out / "page-001" / "processed.png"));
  EXPECT_FALSE(fs::exists(out / "page-001" / "01_original.png")) << "no debug images without --debug";
}

TEST(Cli, ReportsUsageAndInputErrors) {
  test::TempDir dir;
  const auto log = dir.file("log.txt");
  EXPECT_EQ(runCli("--help", log), 0);
  EXPECT_NE(readText(log).find("Usage"), std::string::npos);
  EXPECT_EQ(runCli("", log), 1);
  EXPECT_EQ(runCli("x.png --bogus", log), 1);
  EXPECT_EQ(runCli("x.png --dpi abc", log), 1);
  EXPECT_EQ(runCli("x.png --dpi 5000", log), 1);
  EXPECT_EQ(runCli("x.png --binarization magic", log), 1);
  EXPECT_EQ(runCli("x.png --pages 0", log), 1);
  EXPECT_EQ(runCli("\"" + dir.file("missing.pdf").string() + "\"", log), 2);

  const auto junk = dir.file("junk.pdf");
  test::writeBytes(junk, {'%', 'P', 'D', 'F', '-', '1', '.', '7', '\n', 'x'});
  EXPECT_EQ(runCli("\"" + junk.string() + "\" -o \"" + (dir.path() / "o").string() + "\"", log), 2);

  const auto s = test::generateScore(pageOptions(108));
  const auto png = dir.file("p.png");
  test::writeBytes(png, test::encodePngWithDpi(s.image, 200));
  EXPECT_EQ(runCli("\"" + png.string() + "\" --pages 2 -o \"" + (dir.path() / "o2").string() + "\"", log), 1)
      << "page out of range";
}
#endif
