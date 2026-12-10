// Notehead detection (step 6) on labelled synthetic pages.

#include <gtest/gtest.h>

#include <cmath>

#include "navasync/recognition/notehead/notehead_detection.hpp"
#include "navasync/recognition/symbol_recognition.hpp"
#include "recognition_fixture.hpp"

using namespace navasync;
using namespace navasync::test;

namespace {

struct Run {
  PageResult page;
  NoteheadDetectionResult heads;
};

Run detect(const cv::Mat& image, const NoteheadDetectionConfig& cfg = {}) {
  Run r;
  r.page = runPhase1(image);
  auto heads = NoteheadDetector(cfg).detect(recognitionInput(r.page));
  EXPECT_TRUE(heads.ok()) << (heads.ok() ? "" : heads.error().describe());
  if (heads.ok()) r.heads = std::move(heads).value();
  return r;
}

std::vector<LabeledBox> detected(const NoteheadDetectionResult& r) {
  std::vector<LabeledBox> out;
  for (std::size_t i = 0; i < r.noteheads.size(); ++i) {
    const auto& h = r.noteheads[i];
    out.push_back({h.bounds, h.center, std::string(toString(h.type)), static_cast<int>(i)});
  }
  return out;
}

DetectionScore score(const LabeledScore& s, const NoteheadDetectionResult& r) {
  return matchObjects(truthOf(s, GtKind::kNotehead), detected(r), 0.4 * s.staves[0].spacing);
}

}  // namespace

TEST(NoteheadDetection, FilledNoteheadsWithUpAndDownStems) {
  LabeledScoreBuilder b(pageOptions(20, 2));
  int x = 200;
  for (int step : {1, 3, 5, 7, 2, 6}) {
    b.note(0, x, step, "filled", step > 4 ? 1 : -1);
    b.note(1, x, step, "filled", step > 4 ? -1 : 1);  // stems in the "wrong" direction too
    x += 90;
  }
  const auto s = b.finish();
  const auto r = detect(s.image);
  const auto sc = score(s, r.heads);
  EXPECT_EQ(sc.fn, 0) << describe(sc);
  EXPECT_EQ(sc.fp, 0) << describe(sc);
  EXPECT_EQ(sc.correct_label, sc.tp);
  for (const auto& h : r.heads.noteheads) {
    EXPECT_TRUE(h.stem_evidence);
    EXPECT_GE(h.confidence, 0.7);
    EXPECT_EQ(h.status, RecognitionStatus::kRecognized);
  }
}

TEST(NoteheadDetection, HollowHalfAndWholeNoteheads) {
  LabeledScoreBuilder b(pageOptions(20, 2));
  int x = 200;
  for (int step : {0, 3, 4, 7, 8}) {
    b.note(0, x, step, "half", step > 4 ? 1 : -1);
    b.note(1, x, step, "whole", 0);
    x += 100;
  }
  for (int step : {2, 5}) {  // a few filled heads give the page reference size
    b.note(0, x, step, "filled", 1);
    b.note(1, x, step, "filled", -1);
    x += 100;
  }
  const auto s = b.finish();
  const auto r = detect(s.image);
  const auto sc = score(s, r.heads);
  EXPECT_EQ(sc.fn, 0) << describe(sc);
  EXPECT_EQ(sc.fp, 0) << describe(sc);
  EXPECT_EQ(sc.accuracy(), 1.0) << describe(sc);
  for (const auto& h : r.heads.noteheads) {
    if (h.type != NoteheadType::kFilled) {
      EXPECT_GT(h.hole_ratio, 0.12);
    }
    if (h.type == NoteheadType::kWhole) {
      EXPECT_FALSE(h.stem_evidence);
    }
  }
}

TEST(NoteheadDetection, NoteheadsOnAndBetweenLinesReportTheirStaffStep) {
  LabeledScoreBuilder b(pageOptions(18, 1));
  int x = 160;
  for (int step = 0; step <= 8; ++step) {
    b.note(0, x, step, step % 3 == 0 ? "half" : "filled", step >= 4 ? 1 : -1);
    x += 70;
  }
  const auto s = b.finish();
  const auto r = detect(s.image);
  const auto sc = score(s, r.heads);
  ASSERT_EQ(sc.fn, 0) << describe(sc);
  EXPECT_EQ(sc.fp, 0) << describe(sc);
  for (auto [t, d] : sc.matches) {
    const auto& h = r.heads.noteheads[static_cast<std::size_t>(d)];
    EXPECT_EQ(h.staff_index, 0);
    EXPECT_NEAR(h.staff_step, s.at(t).reference_step, 0.3) << "truth step " << s.at(t).reference_step;
  }
}

TEST(NoteheadDetection, NoteheadsAboveAndBelowTheStaffWithLedgerLines) {
  LabeledScoreBuilder b(pageOptions(20, 2));
  int x = 200;
  for (int step : {-2, -3, -4, -6, 10, 11, 12, 14}) {
    b.note(0, x, step, "filled", step < 4 ? -1 : 1);
    b.note(1, x, step, step % 2 == 0 ? "half" : "filled", step < 4 ? -1 : 1);
    x += 90;
  }
  const auto s = b.finish();
  const auto r = detect(s.image);
  const auto sc = score(s, r.heads);
  EXPECT_EQ(sc.fn, 0) << describe(sc);
  EXPECT_EQ(sc.fp, 0) << describe(sc);
  EXPECT_EQ(sc.accuracy(), 1.0);
  for (auto [t, d] : sc.matches) {
    EXPECT_EQ(r.heads.noteheads[static_cast<std::size_t>(d)].staff_index, s.at(t).staff);
  }
}

TEST(NoteheadDetection, NoteheadsConnectedToStemsBeamsAndFlags) {
  LabeledScoreBuilder b(pageOptions(20, 2));
  b.beamGroup(0, {200, 260, 320, 380}, {6, 5, 7, 4}, {1, 1, 2, 2});
  b.beamGroup(0, {520, 580}, {1, 2}, {3, 3});
  b.note(0, 700, 6, "filled", 1, 1);
  b.note(0, 800, 2, "filled", -1, 2);
  b.note(0, 900, 7, "filled", 1, 3);
  b.beamGroup(1, {200, 260, 320}, {2, 3, 1}, {2, 1, 2});
  b.note(1, 500, 4, "half", 1);
  const auto s = b.finish();
  const auto r = detect(s.image);
  const auto sc = score(s, r.heads);
  EXPECT_EQ(sc.fn, 0) << describe(sc);
  EXPECT_EQ(sc.fp, 0) << describe(sc);
  EXPECT_EQ(sc.accuracy(), 1.0);
}

TEST(NoteheadDetection, AdjacentAndOverlappingNoteheadsInChordsAreSeparated) {
  LabeledScoreBuilder b(pageOptions(20, 2));
  b.chord(0, 200, {2, 4, 6}, "filled", 1);          // stacked thirds (touching)
  b.chord(0, 320, {4, 5}, "filled", 1);             // second: displaced head
  b.chord(0, 440, {3, 4, 6}, "filled", -1);         // second with a down stem
  b.chord(0, 560, {1, 3, 5, 7}, "half", -1);        // four hollow heads
  b.chord(1, 200, {5, 6, 7}, "filled", 1);          // cluster of seconds
  b.chord(1, 340, {2, 3}, "half", -1);
  b.chord(1, 460, {-3, -1, 1}, "filled", -1);       // above the staff
  const auto s = b.finish();
  const auto r = detect(s.image);
  const auto sc = score(s, r.heads);
  EXPECT_GE(sc.recall(), 0.95) << describe(sc);
  EXPECT_EQ(sc.fp, 0) << describe(sc);
  EXPECT_GE(sc.accuracy(), 0.95) << describe(sc);
  EXPECT_GT(r.heads.clusters_split, 0u);
}

TEST(NoteheadDetection, DifferentResolutionsAndStaffSizes) {
  for (int spacing : {12, 16, 24, 32}) {
    const auto s = composeRandomPage(randomPage(11, spacing, 0, 4));
    const auto r = detect(s.image);
    const auto sc = score(s, r.heads);
    EXPECT_GE(sc.recall(), spacing <= 12 ? 0.9 : 0.97) << "spacing " << spacing << " " << describe(sc);
    // Known limitation: the stacked time-signature digits "4/4" have a closed
    // counter and a long vertical stroke, like a half note with a stem, and
    // are not rejected at every size (time signatures are recognised in a
    // later phase).
    // At 12 px per interline, stacked flags also merge into head-sized solid
    // lumps at the stem tip.
    EXPECT_GE(sc.precision(), spacing <= 12 ? 0.88 : 0.93) << "spacing " << spacing << " " << describe(sc);
    EXPECT_GE(sc.accuracy(), 0.95) << "spacing " << spacing << " " << describe(sc);
  }
}

TEST(NoteheadDetection, DifferentEngravingStyles) {
  for (int style : {0, 1, 2}) {
    const auto s = composeRandomPage(randomPage(12, 20, style));
    const auto r = detect(s.image);
    const auto sc = score(s, r.heads);
    EXPECT_GE(sc.recall(), 0.95) << "style " << style << " " << describe(sc);
    EXPECT_GE(sc.precision(), 0.97) << "style " << style << " " << describe(sc);
    EXPECT_GE(sc.accuracy(), 0.97) << "style " << style << " " << describe(sc);
  }
}

TEST(NoteheadDetection, NoisyScans) {
  const auto s = composeRandomPage(randomPage(13, 20, 0, 4));
  cv::Mat scan = addGaussianNoise(reduceContrast(s.image, 40, 225), 12, 5);
  scan = addSaltPepper(scan, 0.002, 6);
  const auto r = detect(scan);
  const auto sc = score(s, r.heads);
  EXPECT_GE(sc.recall(), 0.93) << describe(sc);
  EXPECT_GE(sc.precision(), 0.95) << describe(sc);
}

TEST(NoteheadDetection, RejectsNonNoteheadSymbols) {
  LabeledScoreBuilder b(pageOptions(20, 3));
  int x = 140;
  b.clef(0, x, "treble");
  b.clef(1, x, "bass");
  b.clef(2, x, "alto");
  x += 120;
  for (const char* rest : {"whole", "half", "quarter", "eighth", "sixteenth", "thirty_second"}) {
    b.rest(0, x, rest);
    x += 70;
  }
  x = 260;
  for (int i = 0; i < 4; ++i) {
    b.sharp(1, x, 1 + 2 * i);
    b.flat(1, x + 60, 2 + i);
    b.natural(1, x + 120, 3 + i);
    x += 200;
  }
  b.barline(0, 900);
  b.barline(2, 400, 9);
  b.slur(2, 500, 800, 2, true);
  b.text({300, 120}, "Allegro moderato", 1.0, 2);
  const auto s = b.finish();
  const auto r = detect(s.image);
  EXPECT_TRUE(r.heads.noteheads.empty()) << r.heads.noteheads.size() << " false noteheads, first at "
                                         << (r.heads.noteheads.empty() ? cv::Rect() : r.heads.noteheads[0].bounds);
  EXPECT_FALSE(r.heads.candidates.empty());  // they were examined and rejected
}

TEST(NoteheadDetection, NoDuplicateDetectionsBetweenCloseStaves) {
  auto o = pageOptions(18, 3);
  o.staff_distance = 8 * 18;  // tight staves: search regions overlap
  LabeledScoreBuilder b(o);
  for (int i = 0; i < 8; ++i) {
    b.note(0, 200 + i * 80, 10 + i % 2, "filled", 1);   // below staff 0
    b.note(1, 200 + i * 80, -2 - i % 2, "filled", -1);  // above staff 1
  }
  const auto s = b.finish();
  const auto r = detect(s.image);
  const auto sc = score(s, r.heads);
  EXPECT_EQ(sc.fn, 0) << describe(sc);
  EXPECT_EQ(sc.fp, 0) << describe(sc);
  for (std::size_t i = 0; i < r.heads.noteheads.size(); ++i) {
    for (std::size_t j = i + 1; j < r.heads.noteheads.size(); ++j) {
      const cv::Rect inter = r.heads.noteheads[i].bounds & r.heads.noteheads[j].bounds;
      EXPECT_LT(inter.area(), r.heads.noteheads[i].bounds.area() / 4);
    }
  }
  for (auto [t, d] : sc.matches) EXPECT_EQ(r.heads.noteheads[static_cast<std::size_t>(d)].staff_index, s.at(t).staff);
}

TEST(NoteheadDetection, IdsAreUniqueAndInReadingOrder) {
  const auto s = composeRandomPage(randomPage(14));
  const auto r = detect(s.image);
  ASSERT_FALSE(r.heads.noteheads.empty());
  for (std::size_t i = 0; i < r.heads.noteheads.size(); ++i) {
    const auto& h = r.heads.noteheads[i];
    EXPECT_EQ(h.id.type, SymbolType::kNotehead);
    EXPECT_EQ(h.id.index, i + 1);
    if (i > 0) {
      const auto& p = r.heads.noteheads[i - 1];
      EXPECT_TRUE(p.staff_index < h.staff_index || (p.staff_index == h.staff_index && p.center.x <= h.center.x + 0.5));
    }
  }
}

TEST(NoteheadDetection, ConfigValidationAndEmptyPages) {
  NoteheadDetectionConfig bad;
  bad.min_width = 3;
  EXPECT_FALSE(bad.validate().ok());
  bad = {};
  bad.filled_max_hole = 0.5;
  EXPECT_FALSE(bad.validate().ok());
  EXPECT_TRUE(NoteheadDetectionConfig{}.validate().ok());

  RecognitionInput in;
  in.binary = cv::Mat::zeros(100, 100, CV_8UC1);
  in.staff_removed = in.binary.clone();
  auto r = NoteheadDetector().detect(in);
  ASSERT_TRUE(r.ok());
  EXPECT_TRUE(r->noteheads.empty());
  EXPECT_FALSE(r->warnings.empty());

  in.staff_removed = cv::Mat::zeros(50, 50, CV_8UC1);
  EXPECT_FALSE(NoteheadDetector().detect(in).ok());
}

TEST(NoteheadDetection, HealingRestoresSymbolPixelsCutByStaffRemoval) {
  cv::Mat removed = cv::Mat::zeros(20, 5, CV_8UC1), mask = cv::Mat::zeros(20, 5, CV_8UC1);
  // Column 1: symbol above and below a removed line → healed.
  removed(cv::Rect(1, 5, 1, 5)).setTo(255);
  removed(cv::Rect(1, 12, 1, 5)).setTo(255);
  mask(cv::Rect(0, 10, 5, 2)).setTo(255);
  // Column 3: symbol only above the line → the line stays removed.
  removed(cv::Rect(3, 5, 1, 5)).setTo(255);
  const cv::Mat healed = healStaffGaps(removed, mask);
  EXPECT_EQ(healed.at<unsigned char>(10, 1), 255);
  EXPECT_EQ(healed.at<unsigned char>(11, 1), 255);
  EXPECT_EQ(healed.at<unsigned char>(10, 3), 0);
  EXPECT_EQ(healed.at<unsigned char>(10, 0), 0);
}
