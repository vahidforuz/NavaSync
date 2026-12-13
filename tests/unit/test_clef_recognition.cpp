// Clef recognition and staff association (step 9).

#include <opencv2/imgproc.hpp>
#include <gtest/gtest.h>

#include <map>

#include "navasync/recognition/clef/clef_recognition.hpp"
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

bool supported(const std::string& t) { return t == "treble" || t == "bass" || t == "alto" || t == "tenor"; }

/// Clefs matched by IoU ≥ 0.4 or centres within one interline; label =
/// supported type or "unknown".
DetectionScore score(const LabeledScore& s, const SymbolRecognitionResult& r) {
  std::vector<LabeledBox> truth;
  for (const auto* c : s.of(GtKind::kClef)) {
    truth.push_back({c->box, c->center, supported(c->subtype) ? c->subtype : "unknown", c->id});
  }
  return matchObjects(truth, detectedOf(r.graph, SymbolType::kClef), s.staves[0].spacing, 0.4);
}

const Clef& clefAt(const SymbolRecognitionResult& r, const SymbolId& id) {
  for (const auto& c : r.clefs.clefs) {
    if (c.id == id) return c;
  }
  ADD_FAILURE() << "no clef " << id.str();
  return r.clefs.clefs.front();
}

}  // namespace

TEST(ClefRecognition, TrebleBassAltoAndTenorWithReferenceLines) {
  LabeledScoreBuilder b(pageOptions(20, 4));
  const char* types[] = {"treble", "bass", "alto", "tenor"};
  for (int i = 0; i < 4; ++i) {
    b.clef(i, 100, types[i]);
    b.note(i, 300, 4, "filled", 1);
  }
  const auto s = b.finish();
  const auto r = recognize(s.image);
  const auto sc = score(s, r);
  ASSERT_EQ(sc.tp, 4) << describe(sc);
  EXPECT_EQ(sc.fp, 0) << describe(sc);
  EXPECT_EQ(sc.accuracy(), 1.0) << describe(sc);
  for (auto [t, d] : sc.matches) {
    const MusicalSymbol& sym = r.graph.symbols()[static_cast<std::size_t>(d)];
    const Clef& c = clefAt(r, sym.id);
    EXPECT_EQ(c.reference_step, s.at(t).reference_step) << c.id.str();
    EXPECT_EQ(c.staff_index, s.at(t).staff);
    EXPECT_EQ(c.status, RecognitionStatus::kRecognized);
    EXPECT_GE(c.confidence, 0.7);
    EXPECT_FALSE(c.change);
    EXPECT_FALSE(c.small);
    EXPECT_NEAR(c.measured_step, c.reference_step, 0.6);
  }
  // Reference lines counted from the bottom: treble 2, bass 4, alto 3, tenor 4.
  std::map<ClefType, int> lines;
  for (const auto& c : r.clefs.clefs) lines[c.type] = c.reference_line;
  EXPECT_EQ(lines[ClefType::kTreble], 2);
  EXPECT_EQ(lines[ClefType::kBass], 4);
  EXPECT_EQ(lines[ClefType::kAlto], 3);
  EXPECT_EQ(lines[ClefType::kTenor], 4);
}

TEST(ClefRecognition, MidStaffClefChanges) {
  LabeledScoreBuilder b(pageOptions(20, 2));
  b.clef(0, 100, "treble");
  b.note(0, 300, 4, "filled", 1);
  b.clef(0, 500, "bass", 0.75);
  b.note(0, 650, 4, "filled", 1);
  b.clef(0, 850, "treble", 0.75);
  b.clef(1, 100, "alto");
  b.clef(1, 600, "tenor", 0.75);
  const auto s = b.finish();
  const auto r = recognize(s.image);
  const auto sc = score(s, r);
  EXPECT_EQ(sc.tp, 5) << describe(sc);
  EXPECT_EQ(sc.fp, 0) << describe(sc);
  EXPECT_EQ(sc.accuracy(), 1.0) << describe(sc);
  int changes = 0;
  for (const auto& c : r.clefs.clefs) {
    EXPECT_EQ(c.change, c.small) << c.id.str();
    changes += c.change ? 1 : 0;
  }
  EXPECT_EQ(changes, 3);
}

TEST(ClefRecognition, UnsupportedClefsAreKeptAsUnresolved) {
  LabeledScoreBuilder b(pageOptions(20, 3));
  b.clef(0, 100, "french_violin");
  b.clef(1, 100, "baritone_f");
  b.clef(2, 100, "soprano");
  const auto s = b.finish();
  const auto r = recognize(s.image);
  const auto sc = score(s, r);
  ASSERT_EQ(sc.tp, 3) << describe(sc);
  EXPECT_EQ(sc.accuracy(), 1.0) << describe(sc);  // "unknown"
  for (auto [t, d] : sc.matches) {
    const Clef& c = clefAt(r, r.graph.symbols()[static_cast<std::size_t>(d)].id);
    EXPECT_EQ(c.type, ClefType::kUnknown);
    EXPECT_EQ(c.status, RecognitionStatus::kUnresolved);
    EXPECT_EQ(c.reference_step, s.at(t).reference_step);
    ASSERT_FALSE(c.alternatives.empty());
    EXPECT_EQ(c.alternatives.front().label, s.at(t).subtype);
  }
  // Not reported as recognised in the graph either.
  for (const auto* sym : r.graph.ofType(SymbolType::kClef)) {
    EXPECT_EQ(sym->subtype, "unknown");
    EXPECT_NE(sym->status, RecognitionStatus::kRecognized);
  }
}

TEST(ClefRecognition, GrandStaffs) {
  auto o = randomPage(71, 18, 0, 4);
  o.page.grand_staff = true;
  const auto s = composeRandomPage(o);
  const auto r = recognize(s.image);
  const auto sc = score(s, r);
  EXPECT_EQ(sc.fn, 0) << describe(sc);
  EXPECT_EQ(sc.fp, 0) << describe(sc);
  EXPECT_EQ(sc.accuracy(), 1.0) << describe(sc);
  // Treble on the upper, bass on the lower staff of every pair.
  for (const auto& c : r.clefs.clefs) {
    if (c.change) continue;
    EXPECT_EQ(c.type, c.staff_index % 2 == 0 ? ClefType::kTreble : ClefType::kBass) << c.id.str();
  }
}

TEST(ClefRecognition, StylesAndSizes) {
  for (int style : {0, 1, 2}) {
    for (int spacing : {14, 26}) {
      const auto s = composeRandomPage(randomPage(80 + style, spacing, style, 4));
      const auto r = recognize(s.image);
      const auto sc = score(s, r);
      EXPECT_EQ(sc.fn, 0) << "style " << style << " spacing " << spacing << " " << describe(sc);
      EXPECT_EQ(sc.fp, 0) << "style " << style << " spacing " << spacing << " " << describe(sc);
      EXPECT_EQ(sc.accuracy(), 1.0) << "style " << style << " spacing " << spacing << " " << describe(sc);
    }
  }
}

TEST(ClefRecognition, OtherSymbolsAreNotClefs) {
  LabeledScoreBuilder b(pageOptions(20, 2));
  b.timeSignature(0, 120);
  b.timeSignature(1, 120, 3, 8);
  int x = 250;
  for (const char* rest : {"whole", "half", "quarter", "eighth", "sixteenth", "thirty_second"}) {
    b.rest(0, x, rest);
    x += 80;
  }
  b.note(0, 800, 6, "filled", 1, 3);
  b.note(0, 900, 2, "half", -1);
  b.beamGroup(1, {250, 310, 370}, {6, 5, 4}, {3, 3, 3});
  b.sharp(1, 500, 3);
  b.flat(1, 560, 4);
  b.natural(1, 620, 5);
  b.barline(1, 700, 10);  // final barline
  b.text({300, 80}, "Andante", 1.2, 2);
  const auto s = b.finish();
  const auto r = recognize(s.image);
  EXPECT_TRUE(r.clefs.clefs.empty()) << r.clefs.clefs.size() << " false clefs, first at "
                                     << (r.clefs.clefs.empty() ? cv::Rect() : r.clefs.clefs[0].bounds);
  EXPECT_FALSE(r.clefs.candidates.empty());
  // Staves without clef are reported.
  bool warned = false;
  for (const auto& w : r.warnings) warned = warned || w.find("no clef found") != std::string::npos;
  EXPECT_TRUE(warned);
}

TEST(ClefRecognition, NoisyScan) {
  auto o = randomPage(91, 20, 1, 4);
  o.c_clefs = true;
  const auto s = composeRandomPage(o);
  cv::Mat scan = addGaussianNoise(reduceContrast(s.image, 40, 225), 12, 5);
  scan = addSaltPepper(scan, 0.002, 6);
  const auto r = recognize(scan);
  const auto sc = score(s, r);
  EXPECT_GE(sc.recall(), 0.9) << describe(sc);
  EXPECT_GE(sc.precision(), 0.9) << describe(sc);
  EXPECT_GE(sc.accuracy(), 0.9) << describe(sc);
}

TEST(ClefRecognition, NamesConfigAndStagePlumbing) {
  EXPECT_EQ(clefName(ClefShape::kG, 6), "treble");
  EXPECT_EQ(clefName(ClefShape::kG, 8), "french_violin");
  EXPECT_EQ(clefName(ClefShape::kF, 2), "bass");
  EXPECT_EQ(clefName(ClefShape::kC, 4), "alto");
  EXPECT_EQ(clefName(ClefShape::kC, 2), "tenor");
  EXPECT_EQ(clefName(ClefShape::kC, 8), "soprano");
  EXPECT_EQ(clefName(ClefShape::kG, 3), "");
  EXPECT_EQ(toString(ClefType::kTenor), "tenor");

  ClefRecognitionConfig bad;
  bad.max_line_offset = 2;
  EXPECT_FALSE(bad.validate().ok());
  EXPECT_TRUE(ClefRecognitionConfig{}.validate().ok());

  RecognitionConfig c;
  c.enableOnly({RecognitionStage::kClefs});
  EXPECT_TRUE(c.stageEnabled(RecognitionStage::kClefs));
  EXPECT_FALSE(c.stageEnabled(RecognitionStage::kNoteheads));  // independent stage
  RecognitionStage st{};
  EXPECT_TRUE(parseRecognitionStage("clefs", st));
  EXPECT_EQ(st, RecognitionStage::kClefs);
  EXPECT_TRUE(setRecognitionParameter(c, "clef.max_line_offset", 0.6).ok());

  // Clefs alone (no notehead/stem stages) still work.
  LabeledScoreBuilder b(pageOptions(20, 1));
  b.clef(0, 100, "bass");
  const auto s = b.finish();
  const PageResult page = runPhase1(s.image);
  auto rec = SymbolRecognizer(c).recognize(recognitionInput(page));
  ASSERT_TRUE(rec.ok());
  ASSERT_EQ(rec->clefs.clefs.size(), 1u);
  EXPECT_EQ(rec->clefs.clefs[0].type, ClefType::kBass);
}


// Regression (Step 13 context fix): on photographed pages the clef at the
// system start touches the system barline (blur, thick ink), so the first
// segmentation sees one tall barline-and-clef shape and no clef; every
// key signature and context of the page then lacked a clef. The staff-start
// recovery pass cuts the barline away and finds both clefs.
TEST(ClefRecognition, ClefsTouchingTheSystemBarlineAreRecovered) {
  auto o = pageOptions(20, 2);
  o.grand_staff = true;
  LabeledScoreBuilder b(o);
  b.clef(0, 110, "treble");
  b.clef(1, 110, "bass");
  b.note(0, 400, 4, "filled", 1);
  b.note(1, 400, 4, "filled", 1);
  const int top = static_cast<int>(b.stepY(0, 0)), bottom = static_cast<int>(b.stepY(1, 8));
  auto s = b.finish();
  int x = 0;
  for (const auto* c : s.of(GtKind::kClef)) x = std::max(x, c->box.x + 1);
  cv::line(s.image, {x, top}, {x, bottom}, cv::Scalar(0), 4);
  const auto r = recognize(s.image);
  const auto sc = score(s, r);
  EXPECT_EQ(sc.tp, 2) << describe(sc);
  EXPECT_EQ(sc.fp, 0) << describe(sc);
  EXPECT_EQ(sc.accuracy(), 1.0) << describe(sc);
}
