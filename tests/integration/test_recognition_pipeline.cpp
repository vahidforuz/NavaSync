// Phase-2 integration: the complete pipeline with symbol recognition, the
// recognition artifacts (JSON, overlays) and the command line tool.

#include <gtest/gtest.h>

#include <cstdlib>
#include <fstream>
#include <map>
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

TEST(RecognitionPipeline, StemsAndAssociationsOnACompletePage) {
  const auto s = composeRandomPage(randomPage(206));
  const PageResult r = runFull(s.image);
  const auto& g = r.recognition.graph;
  ASSERT_TRUE(g.consistent());
  const double d = s.staves[0].spacing;
  const auto heads = matchObjects(truthOf(s, GtKind::kNotehead), detectedOf(g, SymbolType::kNotehead), 0.4 * d);
  const auto stems = matchObjects(truthOf(s, GtKind::kStem), detectedOf(g, SymbolType::kStem), 0.6 * d, 0.3);
  EXPECT_GE(stems.recall(), 0.97) << describe(stems);
  EXPECT_GE(stems.precision(), 0.98) << describe(stems);
  EXPECT_GE(stems.accuracy(), 0.98) << describe(stems);  // direction
  // Association accuracy: ground-truth notehead → stem links found.
  std::map<int, SymbolId> headId;
  for (auto [t, di] : heads.matches) headId[t] = g.symbols()[static_cast<std::size_t>(di)].id;
  int links = 0, found = 0;
  for (auto [t, di] : stems.matches) {
    const SymbolId stem = g.symbols()[static_cast<std::size_t>(di)].id;
    for (int h : s.at(t).links) {
      ++links;
      auto it = headId.find(h);
      if (it == headId.end()) continue;
      for (const auto& rel : g.relationshipsOf(stem)) found += rel.from == it->second ? 1 : 0;
    }
  }
  EXPECT_GE(found, 0.97 * links) << found << "/" << links;
  // Every relationship joins two symbols of the graph, ending at a stem
  // (accidentals point at the notehead they alter).
  for (const auto& rel : g.relationships()) {
    ASSERT_NE(g.find(rel.from), nullptr);
    ASSERT_NE(g.find(rel.to), nullptr);
    if (rel.kind == RelationshipKind::kAccidentalNotehead) {
      EXPECT_EQ(g.find(rel.from)->type, SymbolType::kAccidental);
      EXPECT_EQ(g.find(rel.to)->type, SymbolType::kNotehead);
      continue;
    }
    if (rel.kind == RelationshipKind::kLedgerLineNotehead) {  // step 14
      EXPECT_EQ(g.find(rel.from)->type, SymbolType::kLedgerLine);
      EXPECT_EQ(g.find(rel.to)->type, SymbolType::kNotehead);
      continue;
    }
    EXPECT_EQ(g.find(rel.to)->type, SymbolType::kStem);
    const SymbolType from = g.find(rel.from)->type;
    EXPECT_EQ(from, rel.kind == RelationshipKind::kNoteheadStem ? SymbolType::kNotehead
                    : rel.kind == RelationshipKind::kBeamStem   ? SymbolType::kBeam
                                                                : SymbolType::kFlag);
  }
  // A stem never carries both a beam and a flag.
  for (const auto* st : g.ofType(SymbolType::kStem)) {
    bool beam = false, flag = false;
    for (const auto& rel : g.relationshipsOf(st->id)) {
      beam = beam || rel.kind == RelationshipKind::kBeamStem;
      flag = flag || rel.kind == RelationshipKind::kFlagStem;
    }
    EXPECT_FALSE(beam && flag) << st->id.str();
  }
}

TEST(RecognitionPipeline, CompletePhase2Page) {
  // Every symbol class of phase 2 on held-out pages (tuning used seeds 1-4),
  // grand staffs, C clefs and clef changes included.
  for (int style : {0, 1, 2}) {
    auto o = randomPage(300 + style, 18, style, 4);
    o.c_clefs = style != 1;
    o.page.grand_staff = style == 1;
    const auto s = composeRandomPage(o);
    const PageResult r = runFull(s.image);
    ASSERT_TRUE(r.recognition.performed);
    const auto& g = r.recognition.graph;
    ASSERT_TRUE(g.consistent());
    const double d = s.staves[0].spacing;
    const auto heads = matchObjects(truthOf(s, GtKind::kNotehead), detectedOf(g, SymbolType::kNotehead), 0.4 * d);
    const auto stems = matchObjects(truthOf(s, GtKind::kStem), detectedOf(g, SymbolType::kStem), 0.6 * d, 0.3);
    const auto beams = matchObjects(truthOf(s, GtKind::kBeam), detectedOf(g, SymbolType::kBeam), 0.8 * d, 0.3);
    const auto flags = matchObjects(truthOf(s, GtKind::kFlag), detectedOf(g, SymbolType::kFlag), 0.8 * d, 0.3);
    const auto rests = matchObjects(truthOf(s, GtKind::kRest), detectedOf(g, SymbolType::kRest), 0.6 * d, 0.4);
    std::vector<LabeledBox> clefTruth;
    for (const auto* c : s.of(GtKind::kClef)) clefTruth.push_back({c->box, c->center, c->subtype, c->id});
    const auto clefs = matchObjects(clefTruth, detectedOf(g, SymbolType::kClef), d, 0.4);
    const std::string where = "style " + std::to_string(style) + " ";
    const std::pair<const char*, const DetectionScore*> strict[] = {
        {"noteheads", &heads}, {"stems", &stems}, {"rests", &rests}, {"clefs", &clefs}};
    for (const auto& [name, sc] : strict) {
      EXPECT_GE(sc->precision(), 0.95) << where << name << " " << describe(*sc);
      EXPECT_GE(sc->recall(), 0.95) << where << name << " " << describe(*sc);
      EXPECT_GE(sc->accuracy(), 0.95) << where << name << " " << describe(*sc);
    }
    const std::pair<const char*, const DetectionScore*> loose[] = {{"beams", &beams}, {"flags", &flags}};
    for (const auto& [name, sc] : loose) {
      EXPECT_GE(sc->precision(), 0.9) << where << name << " " << describe(*sc);
      EXPECT_GE(sc->recall(), 0.9) << where << name << " " << describe(*sc);
    }
    // No symbol of one class overlaps a rest (rests ignore recognised ink).
    for (const auto* rest : g.ofType(SymbolType::kRest)) {
      for (const auto& other : g.symbols()) {
        if (other.type == SymbolType::kRest || other.type == SymbolType::kStem) continue;
        EXPECT_LT(boxIou(rest->bounds, other.bounds), 0.5) << rest->id.str() << " vs " << other.id.str();
      }
    }
    // Every stage ran and was timed.
    EXPECT_EQ(r.recognition.stages_run.size(), allRecognitionStages().size());
    EXPECT_EQ(r.recognition.timings.size(), allRecognitionStages().size());
  }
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
                           "06_noteheads.png", "07_stems.png", "08_beams_flags.png",
                           "09_clefs.png", "10_rests.png", "all_detected_symbols.png"}) {
    ASSERT_TRUE(fs::exists(rec / name)) << name;
    EXPECT_GT(fs::file_size(rec / name), 0u) << name;
  }
  const cv::Mat overlay = cv::imread((rec / "06_noteheads.png").string());
  EXPECT_EQ(overlay.size(), r.deskew.binary.size());
  EXPECT_EQ(overlay.channels(), 3);

  const std::string symbols = readFile(rec / "recognized_symbols.json");
  EXPECT_NE(symbols.find("\"format\": \"navasync.symbols/1\""), std::string::npos);
  EXPECT_NE(symbols.find("\"id\": \"N"), std::string::npos);
  EXPECT_NE(symbols.find("\"original_bounds\""), std::string::npos);
  EXPECT_NE(symbols.find("\"staff_step\""), std::string::npos);
  const std::string report = readFile(rec / "recognition_report.json");
  EXPECT_NE(report.find("navasync.recognition_report/1"), std::string::npos);
  EXPECT_NE(report.find("\"rejected_candidates\""), std::string::npos);
  const std::string relationships = readFile(rec / "symbol_relationships.json");
  EXPECT_NE(relationships.find("navasync.relationships/1"), std::string::npos);
  EXPECT_NE(relationships.find("\"kind\": \"notehead_stem\""), std::string::npos);
  EXPECT_NE(symbols.find("\"type\": \"stem\""), std::string::npos);
  EXPECT_NE(symbols.find("\"length_interlines\""), std::string::npos);
  EXPECT_NE(report.find("\"stems\": {"), std::string::npos);
  EXPECT_NE(report.find("\"beams_flags\": {"), std::string::npos);
  EXPECT_NE(relationships.find("\"kind\": \"beam_stem\""), std::string::npos);
  EXPECT_NE(relationships.find("\"kind\": \"flag_stem\""), std::string::npos);
  EXPECT_NE(symbols.find("\"type\": \"beam\""), std::string::npos);
  EXPECT_NE(symbols.find("\"type\": \"flag\""), std::string::npos);
  EXPECT_NE(symbols.find("\"type\": \"clef\""), std::string::npos);
  EXPECT_NE(symbols.find("\"reference_step\""), std::string::npos);
  EXPECT_NE(report.find("\"clefs\": {"), std::string::npos);
  EXPECT_NE(symbols.find("\"type\": \"rest\""), std::string::npos);
  EXPECT_NE(report.find("\"rests\": {"), std::string::npos);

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
  EXPECT_FALSE(fs::exists(out / "page-001" / "recognition" / "07_stems.png"));  // stage not selected
  EXPECT_FALSE(fs::exists(out / "page-001" / "01_original.png"));  // overlays only, no debug images

  const auto out3 = dir.path() / "out3";
  ASSERT_EQ(runCli("\"" + png.string() + "\" -o \"" + out3.string() + "\" --stages stems --overlays", log), 0)
      << readFile(log);
  EXPECT_NE(readFile(log).find("stems "), std::string::npos);
  EXPECT_TRUE(fs::exists(out3 / "page-001" / "recognition" / "06_noteheads.png"));  // dependency ran
  EXPECT_TRUE(fs::exists(out3 / "page-001" / "recognition" / "07_stems.png"));

  const auto out4 = dir.path() / "out4";
  ASSERT_EQ(runCli("\"" + png.string() + "\" -o \"" + out4.string() + "\" --stages beams_flags --overlays", log), 0)
      << readFile(log);
  EXPECT_NE(readFile(log).find("flags "), std::string::npos);
  EXPECT_TRUE(fs::exists(out4 / "page-001" / "recognition" / "08_beams_flags.png"));

  const auto out5 = dir.path() / "out5";
  ASSERT_EQ(runCli("\"" + png.string() + "\" -o \"" + out5.string() + "\" --stages clefs --overlays", log), 0)
      << readFile(log);
  EXPECT_NE(readFile(log).find("clefs "), std::string::npos);
  EXPECT_TRUE(fs::exists(out5 / "page-001" / "recognition" / "09_clefs.png"));
  EXPECT_FALSE(fs::exists(out5 / "page-001" / "recognition" / "06_noteheads.png"));  // clefs are independent

  const auto out6 = dir.path() / "out6";
  ASSERT_EQ(runCli("\"" + png.string() + "\" -o \"" + out6.string() + "\" --stages rests --overlays", log), 0)
      << readFile(log);
  EXPECT_NE(readFile(log).find("rests "), std::string::npos);
  EXPECT_TRUE(fs::exists(out6 / "page-001" / "recognition" / "10_rests.png"));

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
