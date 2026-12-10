// Rest detection and classification (step 10).

#include <gtest/gtest.h>

#include <opencv2/imgproc.hpp>

#include "navasync/recognition/rest/rest_recognition.hpp"
#include "navasync/recognition/symbol_recognition.hpp"
#include "recognition_fixture.hpp"

using namespace navasync;
using namespace navasync::test;

namespace {

SymbolRecognitionResult recognize(const cv::Mat& image) {
  const PageResult page = runPhase1(image);
  auto rec = SymbolRecognizer().recognize(recognitionInput(page));
  EXPECT_TRUE(rec.ok()) << (rec.ok() ? "" : rec.error().describe());
  return rec.ok() ? std::move(rec).value() : SymbolRecognitionResult{};
}

DetectionScore score(const LabeledScore& s, const SymbolRecognitionResult& r) {
  return matchObjects(truthOf(s, GtKind::kRest), detectedOf(r.graph, SymbolType::kRest), 0.6 * s.staves[0].spacing,
                      0.4);
}

const char* kTypes[] = {"whole", "half", "quarter", "eighth", "sixteenth", "thirty_second"};

}  // namespace

TEST(RestRecognition, AllSupportedTypesInEveryStyle) {
  for (int style : {0, 1, 2}) {
    LabeledScoreBuilder b(pageOptions(20, 2, style));
    int x = 150;
    for (const char* t : kTypes) {
      b.rest(0, x, t);
      b.rest(1, x + 40, t);
      x += 120;
    }
    const auto s = b.finish();
    const auto r = recognize(s.image);
    const auto sc = score(s, r);
    EXPECT_EQ(sc.tp, 12) << "style " << style << " " << describe(sc);
    EXPECT_EQ(sc.fp, 0) << "style " << style << " " << describe(sc);
    EXPECT_EQ(sc.accuracy(), 1.0) << "style " << style << " " << describe(sc);
    EXPECT_GT(sc.mean_iou, 0.8);
    for (const auto& rest : r.rests.rests) {
      EXPECT_EQ(rest.status, RecognitionStatus::kRecognized) << "style " << style << " " << rest.id.str() << " " << toString(rest.type);
      EXPECT_GE(rest.confidence, 0.5);
      EXPECT_GE(rest.staff_index, 0);
    }
  }
}

TEST(RestRecognition, WholeAndHalfFromTheLineTheyTouch) {
  // The same rectangle hangs from a line (whole) or sits on it (half);
  // offsets move them to other lines, including ledger lines.
  LabeledScoreBuilder b(pageOptions(20, 1));
  int x = 150;
  for (int offset : {0, 2, -2, 4, -6, 8}) {
    b.rest(0, x, "whole", offset);
    b.rest(0, x + 60, "half", offset);
    x += 160;
  }
  const auto s = b.finish();
  const auto r = recognize(s.image);
  const auto sc = score(s, r);
  EXPECT_EQ(sc.tp, 12) << describe(sc);
  EXPECT_EQ(sc.fp, 0) << describe(sc);
  EXPECT_EQ(sc.accuracy(), 1.0) << describe(sc);
  for (auto [t, d] : sc.matches) {
    const MusicalSymbol& sym = r.graph.symbols()[static_cast<std::size_t>(d)];
    EXPECT_EQ(static_cast<int>(sym.attribute("line_step")), s.at(t).reference_step) << sym.id.str();
  }
}

TEST(RestRecognition, RectangleAwayFromLinesIsRejected) {
  LabeledScoreBuilder b(pageOptions(20, 1));
  b.note(0, 400, 4, "filled", 1);
  auto s = b.finish();
  // A filled rectangle centred in a space, touching no line.
  const auto& st = s.staves[0];
  const double y = st.line_top[0] + 2.5 * st.spacing - 4;  // centred in the space between lines 3 and 4
  cv::rectangle(s.image, cv::Rect(200, static_cast<int>(y), 24, 8), cv::Scalar(0), cv::FILLED);
  const auto r = recognize(s.image);
  EXPECT_TRUE(r.rests.rests.empty());
  bool rejected = false;
  for (const auto& c : r.rests.candidates) rejected = rejected || c.rejection == "not touching a line";
  EXPECT_TRUE(rejected);
}

TEST(RestRecognition, OtherSymbolsAreNotRests) {
  LabeledScoreBuilder b(pageOptions(20, 2));
  b.clef(0, 100, "treble");
  b.timeSignature(0, 200);
  b.sharp(0, 280, 3);
  b.flat(0, 340, 4);
  b.natural(0, 400, 5);
  b.note(0, 480, 6, "filled", 1, 3);
  b.note(0, 560, 2, "filled", -1, 1);
  b.note(0, 640, 4, "half", 1);
  b.note(0, 720, 4, "whole", 0);
  b.clef(1, 100, "bass");
  b.timeSignature(1, 200, 3, 8);
  b.beamGroup(1, {300, 360, 420}, {6, 5, 4}, {2, 2, 2});
  b.barline(1, 600, 10);
  b.text({300, 70}, "Allegretto", 1.2, 2);
  const auto s = b.finish();
  const auto r = recognize(s.image);
  EXPECT_TRUE(r.rests.rests.empty()) << r.rests.rests.size() << " false rests, first "
                                     << (r.rests.rests.empty() ? std::string() : std::string(toString(r.rests.rests[0].type)))
                                     << " at " << (r.rests.rests.empty() ? cv::Rect() : r.rests.rests[0].bounds);
}

TEST(RestRecognition, RandomPagesAtSeveralResolutions) {
  // Held-out seeds (tuning used 1-4).
  for (int spacing : {12, 18, 26}) {
    for (int style : {0, 1, 2}) {
      const auto s = composeRandomPage(randomPage(100 + spacing + style, spacing, style, 4));
      const auto r = recognize(s.image);
      const auto sc = score(s, r);
      EXPECT_GE(sc.recall(), 0.95) << spacing << "/" << style << " " << describe(sc);
      EXPECT_GE(sc.precision(), 0.95) << spacing << "/" << style << " " << describe(sc);
      EXPECT_GE(sc.accuracy(), 0.95) << spacing << "/" << style << " " << describe(sc);
    }
  }
}

TEST(RestRecognition, NoisyScan) {
  const auto s = composeRandomPage(randomPage(131, 20, 1, 4));
  cv::Mat scan = addGaussianNoise(reduceContrast(s.image, 40, 225), 12, 5);
  scan = addSaltPepper(scan, 0.002, 6);
  const auto r = recognize(scan);
  const auto sc = score(s, r);
  EXPECT_GE(sc.recall(), 0.9) << describe(sc);
  EXPECT_GE(sc.precision(), 0.9) << describe(sc);
  EXPECT_GE(sc.accuracy(), 0.9) << describe(sc);
}

TEST(RestRecognition, RestsIgnoreInkOfRecognisedSymbols) {
  // A rest-like glyph inside an occupied box is ignored.
  LabeledScoreBuilder b(pageOptions(20, 1));
  b.rest(0, 300, "quarter");
  b.rest(0, 500, "eighth");
  const auto s = b.finish();
  const PageResult page = runPhase1(s.image);
  const auto in = recognitionInput(page);
  auto free = RestRecognizer().recognize(in);
  ASSERT_TRUE(free.ok());
  ASSERT_EQ(free->rests.size(), 2u);
  auto blocked = RestRecognizer().recognize(in, {free->rests[0].bounds});
  ASSERT_TRUE(blocked.ok());
  ASSERT_EQ(blocked->rests.size(), 1u);
  EXPECT_EQ(blocked->rests[0].type, free->rests[1].type);
}

TEST(RestRecognition, NamesConfigAndStagePlumbing) {
  EXPECT_EQ(toString(RestType::kWhole), "whole");
  EXPECT_EQ(toString(RestType::kThirtySecond), "thirty_second");
  EXPECT_EQ(toString(RestType::kUnknown), "unknown");

  RestRecognitionConfig bad;
  bad.rect_min_width = 3;
  EXPECT_FALSE(bad.validate().ok());
  EXPECT_TRUE(RestRecognitionConfig{}.validate().ok());

  RecognitionConfig c;
  c.enableOnly({RecognitionStage::kRests});
  EXPECT_TRUE(c.stageEnabled(RecognitionStage::kRests));
  EXPECT_FALSE(c.stageEnabled(RecognitionStage::kNoteheads));
  RecognitionStage st{};
  EXPECT_TRUE(parseRecognitionStage("rests", st));
  EXPECT_EQ(st, RecognitionStage::kRests);
  EXPECT_TRUE(setRecognitionParameter(c, "rest.max_line_contact", 0.25).ok());
  EXPECT_FALSE(setRecognitionParameter(c, "rest.no_such_parameter", 1).ok());

  LabeledScoreBuilder b(pageOptions(20, 1));
  b.rest(0, 300, "sixteenth");
  const auto s = b.finish();
  const PageResult page = runPhase1(s.image);
  auto rec = SymbolRecognizer(c).recognize(recognitionInput(page));
  ASSERT_TRUE(rec.ok());
  ASSERT_EQ(rec->rests.rests.size(), 1u);
  EXPECT_EQ(rec->rests.rests[0].type, RestType::kSixteenth);
  EXPECT_EQ(rec->rests.rests[0].hooks, 2);
}
