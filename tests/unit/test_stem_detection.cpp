// Stem detection and notehead association (step 7) on labelled synthetic pages.

#include <gtest/gtest.h>

#include <map>
#include <set>

#include <opencv2/imgproc.hpp>

#include "navasync/recognition/stem/stem_detection.hpp"
#include "navasync/recognition/symbol_recognition.hpp"
#include "recognition_fixture.hpp"

using namespace navasync;
using namespace navasync::test;

namespace {

struct StemRun {
  PageResult page;
  SymbolRecognitionResult rec;
};

StemRun recognize(const cv::Mat& image, RecognitionConfig cfg = {}) {
  StemRun r;
  r.page = runPhase1(image);
  auto rec = SymbolRecognizer(cfg).recognize(recognitionInput(r.page));
  EXPECT_TRUE(rec.ok()) << (rec.ok() ? "" : rec.error().describe());
  if (rec.ok()) r.rec = std::move(rec).value();
  return r;
}

struct StemScore {
  DetectionScore stems;
  int links = 0, links_found = 0, links_extra = 0;
};

/// Stems matched by centre (0.6 d) or IoU ≥ 0.3, label = direction; notehead
/// ↔ stem links checked through the notehead matching.
StemScore scoreStems(const LabeledScore& s, const SymbolRecognitionResult& r,
                     const std::vector<LabeledBox>* truthOverride = nullptr) {
  const double d = s.staves[0].spacing;
  const auto& g = r.graph;
  StemScore out;
  const auto heads = matchObjects(truthOf(s, GtKind::kNotehead), detectedOf(g, SymbolType::kNotehead), 0.4 * d);
  out.stems = matchObjects(truthOverride ? *truthOverride : truthOf(s, GtKind::kStem),
                           detectedOf(g, SymbolType::kStem), 0.6 * d, 0.3);
  std::map<int, SymbolId> headOf;
  for (auto [t, di] : heads.matches) headOf[t] = g.symbols()[static_cast<std::size_t>(di)].id;
  for (auto [t, di] : out.stems.matches) {
    const SymbolId stem = g.symbols()[static_cast<std::size_t>(di)].id;
    std::set<SymbolId> linked;
    for (const auto& rel : g.relationshipsOf(stem)) linked.insert(rel.from);
    std::set<SymbolId> expected;
    for (int h : s.at(t).links) {
      ++out.links;
      auto it = headOf.find(h);
      if (it == headOf.end()) continue;
      expected.insert(it->second);
      if (linked.count(it->second)) ++out.links_found;
    }
    for (const auto& id : linked) out.links_extra += expected.count(id) ? 0 : 1;
  }
  return out;
}

std::string describe(const StemScore& s) {
  return test::describe(s.stems) + " links " + std::to_string(s.links_found) + "/" + std::to_string(s.links) +
         " extra " + std::to_string(s.links_extra);
}

}  // namespace

TEST(StemDetection, UpAndDownStemsWithDirectionAndAssociation) {
  LabeledScoreBuilder b(pageOptions(20, 2));
  int x = 200;
  for (int step : {1, 2, 3, 5, 6, 7, -2, 10}) {
    b.note(0, x, step, "filled", step >= 4 ? 1 : -1);
    b.note(1, x, step, "half", step >= 4 ? 1 : -1);
    x += 90;
  }
  const auto s = b.finish();
  const auto r = recognize(s.image);
  const auto sc = scoreStems(s, r.rec);
  EXPECT_EQ(sc.stems.fn, 0) << describe(sc);
  EXPECT_EQ(sc.stems.fp, 0) << describe(sc);
  EXPECT_EQ(sc.stems.accuracy(), 1.0) << describe(sc);  // direction
  EXPECT_EQ(sc.links_found, sc.links) << describe(sc);
  EXPECT_EQ(sc.links_extra, 0) << describe(sc);
  EXPECT_GE(sc.stems.mean_iou, 0.8);
  for (const auto& st : r.rec.stems.stems) {
    EXPECT_EQ(st.status, RecognitionStatus::kRecognized);
    EXPECT_GE(st.confidence, 0.7);
    EXPECT_NEAR(st.length, 3.5, 0.6);
    ASSERT_EQ(st.noteheads.size(), 1u);
    // The head end is the centre of the notehead.
    const MusicalSymbol* h = r.rec.graph.find(st.noteheads[0]);
    ASSERT_NE(h, nullptr);
    EXPECT_NEAR(st.head_end.y, h->center.y, 1.0);
    EXPECT_EQ(st.direction == StemDirection::kUp, st.free_end.y < st.head_end.y);
  }
  EXPECT_EQ(r.rec.stems.stemless_noteheads, 0u);
}

TEST(StemDetection, ChordsShareOneStem) {
  LabeledScoreBuilder b(pageOptions(20, 2));
  b.chord(0, 200, {2, 4, 6}, "filled", 1);
  b.chord(0, 320, {4, 5}, "filled", 1);   // second: displaced head on the right
  b.chord(0, 440, {3, 4, 7}, "filled", -1);
  b.chord(0, 560, {1, 5}, "half", -1);    // wide interval
  b.chord(1, 200, {-3, -1, 1, 3}, "filled", -1);
  b.chord(1, 340, {5, 6, 7}, "filled", 1);
  const auto s = b.finish();
  const auto r = recognize(s.image);
  const auto sc = scoreStems(s, r.rec);
  EXPECT_EQ(sc.stems.fn, 0) << describe(sc);
  EXPECT_EQ(sc.stems.fp, 0) << describe(sc);
  EXPECT_EQ(sc.stems.accuracy(), 1.0) << describe(sc);
  EXPECT_EQ(sc.links_found, sc.links) << describe(sc);
  EXPECT_EQ(sc.links_extra, 0) << describe(sc);
  // Exactly one association per head, the end head first.
  std::map<SymbolId, int> perHead;
  for (const auto& a : r.rec.stems.associations) ++perHead[a.notehead];
  for (const auto& [id, n] : perHead) EXPECT_EQ(n, 1) << id.str();
  for (const auto& st : r.rec.stems.stems) {
    const MusicalSymbol* end = r.rec.graph.find(st.noteheads.front());
    ASSERT_NE(end, nullptr);
    for (const auto& id : st.noteheads) {
      const MusicalSymbol* h = r.rec.graph.find(id);
      if (st.direction == StemDirection::kUp) EXPECT_LE(h->center.y, end->center.y + 0.5);
      else EXPECT_GE(h->center.y, end->center.y - 0.5);
    }
  }
}

TEST(StemDetection, BeamedAndFlaggedStems) {
  LabeledScoreBuilder b(pageOptions(20, 2));
  b.beamGroup(0, {200, 260, 320, 380}, {6, 5, 7, 4}, {1, 2, 2, 1});
  b.beamGroup(0, {520, 580, 640}, {1, 2, 0}, {3, 3, 3});
  b.beamGroup(0, {780, 850}, {8, 2}, {1, 1}, 0, 0.12);  // steep beam
  b.note(1, 200, 6, "filled", 1, 1);
  b.note(1, 300, 2, "filled", -1, 2);
  b.note(1, 400, 7, "filled", 1, 3);
  b.note(1, 500, 1, "filled", -1, 3);
  const auto s = b.finish();
  const auto r = recognize(s.image);
  const auto sc = scoreStems(s, r.rec);
  EXPECT_EQ(sc.stems.fn, 0) << describe(sc);
  EXPECT_EQ(sc.stems.fp, 0) << describe(sc);
  EXPECT_EQ(sc.stems.accuracy(), 1.0);
  EXPECT_EQ(sc.links_found, sc.links);
  EXPECT_GE(sc.stems.mean_iou, 0.8) << "stems must reach the beam's outer edge / flag tip";
}

TEST(StemDetection, InterruptedStemsAreBridged) {
  LabeledScoreBuilder b(pageOptions(20, 1));
  for (int i = 0; i < 8; ++i) b.note(0, 200 + 90 * i, i % 2 ? 2 : 6, "filled", i % 2 ? -1 : 1);
  auto s = b.finish();
  // A 4-pixel (0.2 interline) break in the middle of every stem.
  for (const auto* st : s.of(GtKind::kStem)) {
    const int y = static_cast<int>((st->p0.y + st->p1.y) / 2);
    s.image(cv::Rect(st->box.x - 1, y, st->box.width + 2, 4)).setTo(255);
  }
  const auto r = recognize(s.image);
  const auto sc = scoreStems(s, r.rec);
  EXPECT_EQ(sc.stems.fn, 0) << describe(sc);
  EXPECT_EQ(sc.stems.fp, 0) << describe(sc);
  EXPECT_GE(sc.stems.mean_iou, 0.8);
  for (const auto& st : r.rec.stems.stems) EXPECT_GE(st.gaps, 1);
}

TEST(StemDetection, InclinedStems) {
  LabeledScoreBuilder b(pageOptions(20, 2));
  for (int i = 0; i < 8; ++i) {
    b.note(0, 200 + 100 * i, 2 + i % 5, "filled", i % 2 ? -1 : 1);
    b.beamGroup(1, {200 + 200 * (i % 4), 260 + 200 * (i % 4)}, {3, 5}, {1, 1});
    if (i >= 3) break;
  }
  const auto s = b.finish();
  // Horizontal shear: staff lines stay horizontal, stems lean by ≈ 3.4°.
  const double k = 0.06, cy = s.image.rows / 2.0;
  cv::Mat sheared;
  cv::warpAffine(s.image, sheared, cv::Matx23d(1, k, -k * cy, 0, 1, 0), s.image.size(), cv::INTER_NEAREST,
                 cv::BORDER_CONSTANT, 255);
  std::vector<LabeledBox> truth;
  for (const auto* st : s.of(GtKind::kStem)) {
    const cv::Point2d c(st->center.x + k * (st->center.y - cy), st->center.y);
    truth.push_back({cv::Rect(cv::Point(c) - cv::Point(2, st->box.height / 2), cv::Size(4, st->box.height)), c,
                     st->subtype, st->id});
  }
  PipelineConfig cfg;
  cfg.deskew_enabled = false;
  const PageResult page = runPhase1(sheared, cfg);
  auto rec = SymbolRecognizer().recognize(recognitionInput(page));
  ASSERT_TRUE(rec.ok());
  const auto sc = matchObjects(truth, detectedOf(rec->graph, SymbolType::kStem), 0.6 * 20, 2.0);
  EXPECT_GE(sc.recall(), 0.9) << describe(sc) << " heads " << rec->noteheads.noteheads.size() << " of "
                              << s.of(GtKind::kNotehead).size();
  EXPECT_EQ(sc.fp, 0) << describe(sc);
  for (const auto& st : rec->stems.stems) EXPECT_NEAR(st.slant, k, 0.03);
}

TEST(StemDetection, BarlinesAndOtherVerticalStrokesAreNotStems) {
  LabeledScoreBuilder b(pageOptions(20, 3));
  b.clef(0, 130, "treble");
  b.clef(1, 130, "bass");
  b.clef(2, 130, "alto");
  for (int i = 0; i < 4; ++i) {
    b.barline(0, 300 + 200 * i);
    b.barline(1, 300 + 200 * i, 4);  // thick barline
    b.sharp(2, 300 + 200 * i, 3);
    b.flat(2, 360 + 200 * i, 5);
    b.natural(2, 420 + 200 * i, 2);
  }
  b.barline(0, 1150, 0, 2);  // system barline over two staves
  b.timeSignature(1, 230);
  b.rest(0, 380, "quarter");
  b.rest(0, 580, "eighth");
  b.rest(0, 780, "sixteenth");
  b.text({300, 100}, "Allegro", 1.0, 2);
  // Notes right next to barlines and whole notes (which have no stem).
  b.note(1, 340, 4, "filled", 1);
  b.note(1, 560, 4, "whole", 0);
  b.note(1, 740, 6, "whole", 0);
  const auto s = b.finish();
  const auto r = recognize(s.image);
  const auto sc = scoreStems(s, r.rec);
  EXPECT_EQ(sc.stems.fp, 0) << describe(sc);
  EXPECT_EQ(sc.stems.fn, 0) << describe(sc);
  std::map<std::string, int> reasons;
  for (const auto& c : r.rec.stems.candidates) {
    if (!c.accepted) ++reasons[c.rejection];
  }
  EXPECT_GE(reasons["barline (spans the staff, no notehead)"], 4);
  EXPECT_GE(reasons["no notehead attached"], 4);
  // Whole notes keep no stem.
  for (const auto& a : r.rec.stems.associations) {
    EXPECT_NE(r.rec.graph.find(a.notehead)->subtype, "whole");
  }
}

TEST(StemDetection, CompetingStemsAreKeptAsAmbiguous) {
  // Two voices: an up-stem note and a down-stem note a second higher share
  // one vertical stroke (the up stem of the lower note runs into the down
  // stem of the upper one).
  LabeledScoreBuilder b(pageOptions(20, 1));
  const double hw = b.headHalfWidth(0, "filled");
  const int sw = std::max(2, static_cast<int>(std::lround(b.style().stem_w * 20)));
  b.note(0, 300, 7, "filled", 1);
  b.note(0, static_cast<int>(std::lround(300 + 2 * hw - sw + 1)), 1, "filled", -1);
  b.note(0, 500, 5, "filled", 1);  // an unambiguous reference
  const auto s = b.finish();
  const auto r = recognize(s.image);
  bool sawAmbiguous = false;
  for (const auto& st : r.rec.stems.stems) {
    if (st.status == RecognitionStatus::kAmbiguous) {
      sawAmbiguous = true;
      EXPECT_EQ(st.noteheads.size(), 2u);
    }
  }
  EXPECT_TRUE(sawAmbiguous) << r.rec.stems.stems.size() << " stems";
}

TEST(StemDetection, RandomPagesAtSeveralSizesAndStyles) {
  for (auto [spacing, style] : {std::pair{14, 0}, {20, 1}, {24, 2}}) {
    const auto s = composeRandomPage(randomPage(31 + spacing, spacing, style, 4));
    const auto r = recognize(s.image);
    const auto sc = scoreStems(s, r.rec);
    const std::string what = "spacing " + std::to_string(spacing) + " style " + std::to_string(style) + ": ";
    EXPECT_GE(sc.stems.recall(), 0.97) << what << describe(sc);
    EXPECT_GE(sc.stems.precision(), 0.98) << what << describe(sc);
    EXPECT_GE(sc.stems.accuracy(), 0.98) << what << describe(sc);
    EXPECT_GE(sc.links_found, 0.97 * sc.links) << what << describe(sc);
  }
}

TEST(StemDetection, NoisyScan) {
  const auto s = composeRandomPage(randomPage(41, 20, 0, 4));
  cv::Mat scan = addGaussianNoise(reduceContrast(s.image, 40, 225), 12, 5);
  scan = addSaltPepper(scan, 0.002, 6);
  const auto r = recognize(scan);
  const auto sc = scoreStems(s, r.rec);
  EXPECT_GE(sc.stems.recall(), 0.95) << describe(sc);
  EXPECT_GE(sc.stems.precision(), 0.97) << describe(sc);
}

TEST(StemDetection, StemEvidenceRetypesHollowHeads) {
  NoteheadDetectionResult nh;
  Notehead h;
  h.id = {SymbolType::kNotehead, 1};
  h.type = NoteheadType::kHollow;
  h.status = RecognitionStatus::kAmbiguous;
  h.alternatives = {{"half", 0.5}, {"whole", 0.5}};
  nh.noteheads.push_back(h);
  h.id = {SymbolType::kNotehead, 2};
  h.type = NoteheadType::kFilled;
  nh.noteheads.push_back(h);
  h.id = {SymbolType::kNotehead, 3};
  h.type = NoteheadType::kWhole;
  nh.noteheads.push_back(h);
  StemDetectionResult st;
  st.associations.push_back({{SymbolType::kNotehead, 1}, {SymbolType::kStem, 1}, 0.9, false, 1, true});
  st.associations.push_back({{SymbolType::kNotehead, 2}, {SymbolType::kStem, 2}, 0.9, false, 1, true});
  EXPECT_EQ(applyStemEvidence(nh, st), 1u);
  EXPECT_EQ(nh.noteheads[0].type, NoteheadType::kHalf);
  EXPECT_EQ(nh.noteheads[0].status, RecognitionStatus::kRecognized);
  EXPECT_EQ(nh.noteheads[1].type, NoteheadType::kFilled);
  EXPECT_EQ(nh.noteheads[2].type, NoteheadType::kWhole);  // no stem: unchanged
}

TEST(StemDetection, ConfigValidationAndStagePlumbing) {
  StemDetectionConfig bad;
  bad.min_length = 0.5;  // below min_segment
  EXPECT_FALSE(bad.validate().ok());
  bad = {};
  bad.max_slant = 0.8;
  EXPECT_FALSE(bad.validate().ok());
  EXPECT_TRUE(StemDetectionConfig{}.validate().ok());

  RecognitionConfig c;
  c.enableOnly({RecognitionStage::kStems});
  EXPECT_TRUE(c.stageEnabled(RecognitionStage::kNoteheads));  // dependency
  EXPECT_TRUE(c.stageEnabled(RecognitionStage::kStems));
  c.noteheads = false;
  EXPECT_FALSE(c.stageEnabled(RecognitionStage::kStems));
  RecognitionStage st{};
  EXPECT_TRUE(parseRecognitionStage("stems", st));
  EXPECT_EQ(st, RecognitionStage::kStems);
  EXPECT_TRUE(setRecognitionParameter(c, "stem.max_gap", 0.4).ok());
  EXPECT_DOUBLE_EQ(c.stem.max_gap, 0.4);

  RecognitionInput in;
  in.binary = cv::Mat::zeros(60, 60, CV_8UC1);
  in.staff_removed = in.binary.clone();
  auto r = StemDetector().detect(in, {});
  ASSERT_TRUE(r.ok());
  EXPECT_TRUE(r->stems.empty());
  EXPECT_FALSE(r->warnings.empty());
}
