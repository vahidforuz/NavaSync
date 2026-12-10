// Beam and flag detection with stem associations (step 8).

#include <gtest/gtest.h>

#include <map>
#include <set>

#include "navasync/recognition/beam/beam_flag_detection.hpp"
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

struct BeamFlagScore {
  DetectionScore beams;  // label: full|partial + level
  DetectionScore flags;  // label: count
  int links = 0, found = 0, extra = 0;
};

BeamFlagScore score(const LabeledScore& s, const SymbolRecognitionResult& r) {
  const double d = s.staves[0].spacing;
  const auto& g = r.graph;
  std::vector<LabeledBox> tb, db, tf, df;
  for (const auto* b : s.of(GtKind::kBeam)) {
    tb.push_back({b->box, b->center, std::string(b->hook ? "partial" : "full") + std::to_string(b->level), b->id});
  }
  for (const auto* f : s.of(GtKind::kFlag)) tf.push_back({f->box, f->center, std::to_string(f->level), f->id});
  for (std::size_t i = 0; i < g.symbols().size(); ++i) {
    const auto& m = g.symbols()[i];
    if (m.type == SymbolType::kBeam) {
      db.push_back({m.bounds, m.center, m.subtype + std::to_string(static_cast<int>(m.attribute("level"))),
                    static_cast<int>(i)});
    }
    if (m.type == SymbolType::kFlag) {
      df.push_back({m.bounds, m.center, std::to_string(static_cast<int>(m.attribute("count"))), static_cast<int>(i)});
    }
  }
  BeamFlagScore out;
  out.beams = matchObjects(tb, db, 0.5 * d, 0.4);
  out.flags = matchObjects(tf, df, 0.8 * d, 0.3);
  const auto stems = matchObjects(truthOf(s, GtKind::kStem), detectedOf(g, SymbolType::kStem), 0.6 * d, 0.3);
  std::map<int, SymbolId> stemOf;
  for (auto [t, di] : stems.matches) stemOf[t] = g.symbols()[static_cast<std::size_t>(di)].id;
  auto check = [&](const std::vector<std::pair<int, int>>& matches) {
    for (auto [t, di] : matches) {
      const SymbolId id = g.symbols()[static_cast<std::size_t>(di)].id;
      std::set<SymbolId> got, expected;
      for (const auto& rel : g.relationshipsOf(id)) got.insert(rel.to);
      for (int st : s.at(t).links) {
        ++out.links;
        auto it = stemOf.find(st);
        if (it == stemOf.end()) continue;
        expected.insert(it->second);
        out.found += got.count(it->second) ? 1 : 0;
      }
      for (const auto& x : got) out.extra += expected.count(x) ? 0 : 1;
    }
  };
  check(out.beams.matches);
  check(out.flags.matches);
  return out;
}

std::string describe(const BeamFlagScore& s) {
  return "beams " + test::describe(s.beams) + " | flags " + test::describe(s.flags) + " | links " +
         std::to_string(s.found) + "/" + std::to_string(s.links) + " extra " + std::to_string(s.extra);
}

void expectPerfect(const BeamFlagScore& sc) {
  EXPECT_EQ(sc.beams.fn, 0) << describe(sc);
  EXPECT_EQ(sc.beams.fp, 0) << describe(sc);
  EXPECT_EQ(sc.beams.accuracy(), 1.0) << describe(sc);
  EXPECT_EQ(sc.flags.fn, 0) << describe(sc);
  EXPECT_EQ(sc.flags.fp, 0) << describe(sc);
  EXPECT_EQ(sc.flags.accuracy(), 1.0) << describe(sc);
  EXPECT_EQ(sc.found, sc.links) << describe(sc);
  EXPECT_EQ(sc.extra, 0) << describe(sc);
}

}  // namespace

TEST(BeamFlagDetection, SingleDoubleAndTripleBeamsWithLevels) {
  LabeledScoreBuilder b(pageOptions(20, 2));
  b.beamGroup(0, {200, 260}, {6, 5}, {1, 1});
  b.beamGroup(0, {380, 440, 500, 560}, {2, 3, 1, 2}, {2, 2, 2, 2});
  b.beamGroup(0, {700, 760, 820}, {7, 6, 7}, {3, 3, 3});
  b.beamGroup(1, {200, 260, 320, 380}, {6, 5, 7, 4}, {1, 2, 2, 1});  // inner beam on two stems
  b.beamGroup(1, {520, 580, 640}, {2, 1, 2}, {3, 1, 3});            // inner levels as hooks
  const auto s = b.finish();
  const auto r = recognize(s.image);
  expectPerfect(score(s, r));
  EXPECT_EQ(r.beams_flags.groups.size(), 5u);
  for (const auto& grp : r.beams_flags.groups) {
    EXPECT_GE(grp.stems.size(), 2u);
    ASSERT_FALSE(grp.levels.empty());
    EXPECT_EQ(grp.levels.front().level, 1);
  }
  // Levels on a stem are numbered from the free end.
  for (const auto& a : r.beams_flags.beam_stems) {
    EXPECT_GE(a.level, 1);
    EXPECT_LE(a.level, 3);
    EXPECT_FALSE(a.ambiguous);
  }
}

TEST(BeamFlagDetection, PartialBeamsAttachToOneStem) {
  LabeledScoreBuilder b(pageOptions(20, 1));
  b.beamGroup(0, {200, 280}, {6, 5}, {2, 1});        // hook to the right
  b.beamGroup(0, {400, 480}, {2, 3}, {1, 2});        // hook to the left
  b.beamGroup(0, {600, 670, 740}, {5, 6, 5}, {1, 2, 1});
  const auto s = b.finish();
  const auto r = recognize(s.image);
  expectPerfect(score(s, r));
  int partial = 0;
  for (const auto& beam : r.beams_flags.beams) {
    if (!beam.partial) continue;
    ++partial;
    EXPECT_EQ(beam.stems.size(), 1u);
    EXPECT_EQ(beam.level, 2);
  }
  EXPECT_EQ(partial, 3);
}

TEST(BeamFlagDetection, InclinedBeams) {
  LabeledScoreBuilder b(pageOptions(20, 2));
  b.beamGroup(0, {200, 260, 320}, {7, 5, 3}, {1, 1, 1});            // automatic slope
  b.beamGroup(0, {460, 540}, {8, 1}, {2, 2}, 1, -0.25);             // steep, up stems
  b.beamGroup(1, {200, 280, 360}, {1, 3, 5}, {1, 2, 1}, -1, 0.2);   // down stems
  const auto s = b.finish();
  const auto r = recognize(s.image);
  expectPerfect(score(s, r));
  bool steep = false;
  for (const auto& beam : r.beams_flags.beams) steep = steep || std::abs(beam.slope) > 0.15;
  EXPECT_TRUE(steep);
}

TEST(BeamFlagDetection, FlagsOnUpAndDownStemsAreCounted) {
  LabeledScoreBuilder b(pageOptions(20, 2));
  int x = 200;
  for (int flags = 1; flags <= 4; ++flags) {
    b.note(0, x, 6, "filled", 1, flags);
    b.note(0, x + 100, 2, "filled", -1, flags);
    b.note(1, x, flags % 2 ? 7 : 5, "filled", 1, flags);
    b.note(1, x + 100, flags % 2 ? 1 : 3, "filled", -1, flags);
    x += 220;
  }
  const auto s = b.finish();
  const auto r = recognize(s.image);
  expectPerfect(score(s, r));
  for (const auto& f : r.beams_flags.flags) {
    EXPECT_EQ(f.status, RecognitionStatus::kRecognized);
    EXPECT_GE(f.confidence, 0.7);
  }
}

TEST(BeamFlagDetection, FlagStylesAndSizes) {
  for (int style : {0, 1, 2}) {
    for (int spacing : {14, 24}) {
      LabeledScoreBuilder b(pageOptions(spacing, 1, style));
      for (int i = 0; i < 8; ++i) {
        b.note(0, spacing * (10 + 5 * i), i % 2 ? 2 : 6, "filled", i % 2 ? -1 : 1, 1 + i % 4);
      }
      const auto s = b.finish();
      const auto r = recognize(s.image);
      const auto sc = score(s, r);
      EXPECT_EQ(sc.flags.fn, 0) << "style " << style << " spacing " << spacing << " " << describe(sc);
      EXPECT_EQ(sc.flags.fp, 0) << "style " << style << " spacing " << spacing << " " << describe(sc);
      EXPECT_EQ(sc.flags.accuracy(), 1.0) << "style " << style << " spacing " << spacing << " " << describe(sc);
    }
  }
}

TEST(BeamFlagDetection, InterruptedBeamsAreJoined) {
  LabeledScoreBuilder b(pageOptions(20, 1));
  b.beamGroup(0, {200, 300, 400}, {5, 6, 5}, {1, 1, 1});
  auto s = b.finish();
  // Cut the beam between the stems with 3-pixel white gaps.
  for (const auto* beam : s.of(GtKind::kBeam)) {
    for (double f : {0.25, 0.75}) {
      const int x = static_cast<int>(beam->p0.x + f * (beam->p1.x - beam->p0.x));
      s.image(cv::Rect(x, beam->box.y, 3, beam->box.height)).setTo(255);
    }
  }
  const auto r = recognize(s.image);
  const auto sc = score(s, r);
  EXPECT_EQ(sc.beams.tp, 1) << describe(sc);
  EXPECT_EQ(sc.beams.fp, 0) << describe(sc);
  ASSERT_EQ(r.beams_flags.beams.size(), 1u);
  EXPECT_EQ(r.beams_flags.beams[0].stems.size(), 3u);
}

TEST(BeamFlagDetection, StaffLinesLedgerLinesRestsAndSlursAreNotBeams) {
  LabeledScoreBuilder b(pageOptions(20, 2));
  int x = 200;
  for (int step : {-4, -6, 12, 14}) {  // ledger lines above and below
    b.note(0, x, step, "filled", step < 4 ? -1 : 1);
    b.note(0, x + 80, step, "whole", 0);
    x += 170;
  }
  b.rest(1, 200, "whole");
  b.rest(1, 300, "half");
  b.rest(1, 400, "quarter");
  b.rest(1, 500, "eighth");
  b.rest(1, 600, "sixteenth");
  b.slur(1, 700, 1000, 1, true);
  b.clef(1, 130, "bass");
  b.barline(1, 1100, 4);  // thick barline
  const auto s = b.finish();
  const auto r = recognize(s.image);
  EXPECT_TRUE(r.beams_flags.beams.empty()) << r.beams_flags.beams.size() << " false beams, first at "
                                           << (r.beams_flags.beams.empty() ? cv::Rect() : r.beams_flags.beams[0].bounds);
  EXPECT_TRUE(r.beams_flags.flags.empty());
  EXPECT_FALSE(r.beams_flags.beam_candidates.empty());  // rests etc. were examined and rejected
}

TEST(BeamFlagDetection, RandomPagesAtSeveralSizesAndStyles) {
  for (auto [spacing, style] : {std::pair{14, 1}, {20, 2}, {26, 0}}) {
    const auto s = composeRandomPage(randomPage(51 + spacing, spacing, style, 4));
    const auto r = recognize(s.image);
    const auto sc = score(s, r);
    const std::string what = "spacing " + std::to_string(spacing) + " style " + std::to_string(style) + ": ";
    EXPECT_GE(sc.beams.recall(), 0.95) << what << describe(sc);
    EXPECT_GE(sc.beams.precision(), 0.95) << what << describe(sc);
    EXPECT_GE(sc.beams.accuracy(), 0.95) << what << describe(sc);
    EXPECT_GE(sc.flags.recall(), 0.95) << what << describe(sc);
    EXPECT_GE(sc.flags.precision(), 0.95) << what << describe(sc);
    EXPECT_GE(sc.flags.accuracy(), 0.95) << what << describe(sc);
    EXPECT_GE(sc.found, 0.95 * sc.links) << what << describe(sc);
  }
}

TEST(BeamFlagDetection, NoisyScan) {
  const auto s = composeRandomPage(randomPage(61, 20, 0, 4));
  cv::Mat scan = addGaussianNoise(reduceContrast(s.image, 40, 225), 12, 5);
  scan = addSaltPepper(scan, 0.002, 6);
  const auto r = recognize(scan);
  const auto sc = score(s, r);
  EXPECT_GE(sc.beams.recall(), 0.9) << describe(sc);
  EXPECT_GE(sc.beams.precision(), 0.9) << describe(sc);
  EXPECT_GE(sc.flags.recall(), 0.9) << describe(sc);
  EXPECT_GE(sc.flags.precision(), 0.9) << describe(sc);
}

TEST(BeamFlagDetection, ConfigValidationAndStagePlumbing) {
  BeamFlagDetectionConfig bad;
  bad.min_beam_thickness = 1.0;  // above max
  EXPECT_FALSE(bad.validate().ok());
  bad = {};
  bad.min_flag_width = 3;
  EXPECT_FALSE(bad.validate().ok());
  EXPECT_TRUE(BeamFlagDetectionConfig{}.validate().ok());

  RecognitionConfig c;
  c.enableOnly({RecognitionStage::kBeamsFlags});
  EXPECT_TRUE(c.stageEnabled(RecognitionStage::kNoteheads));
  EXPECT_TRUE(c.stageEnabled(RecognitionStage::kStems));
  EXPECT_TRUE(c.stageEnabled(RecognitionStage::kBeamsFlags));
  RecognitionStage st{};
  EXPECT_TRUE(parseRecognitionStage("beams_flags", st));
  EXPECT_EQ(st, RecognitionStage::kBeamsFlags);
  EXPECT_TRUE(setRecognitionParameter(c, "beam.max_beam_slope", 0.4).ok());
  EXPECT_DOUBLE_EQ(c.beam.max_beam_slope, 0.4);

  RecognitionInput in;
  in.binary = cv::Mat::zeros(60, 60, CV_8UC1);
  in.staff_removed = in.binary.clone();
  auto r = BeamFlagDetector().detect(in, {}, {});
  ASSERT_TRUE(r.ok());
  EXPECT_TRUE(r->beams.empty());
  EXPECT_FALSE(r->warnings.empty());
}
