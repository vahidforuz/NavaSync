// Time signature recognition (step 13.2) on synthetic pages run through the
// real pipeline: numeric (multi-digit) signatures, common and cut time,
// changes, repeated and courtesy signatures, grand staves, carried meters,
// distractor numbers and text, measure association and manual work.

#include <gtest/gtest.h>

#include <opencv2/imgproc.hpp>

#include "navasync/recognition/measure/measure.hpp"
#include "navasync/recognition/symbol_recognition.hpp"
#include "navasync/recognition/time/time_signature.hpp"
#include "recognition_fixture.hpp"

using namespace navasync;
using namespace navasync::test;

namespace {

struct PageRun {
  PageResult page;
  SymbolRecognitionResult r;
};

PageRun run(const cv::Mat& image) {
  PageRun out{runPhase1(image), {}};
  auto rec = SymbolRecognizer().recognize(recognitionInput(out.page));
  EXPECT_TRUE(rec.ok()) << (rec.ok() ? "" : rec.error().describe());
  if (rec.ok()) out.r = std::move(rec).value();
  return out;
}

std::string dump(const TimeSignatureResult& t) {
  std::string s;
  for (const auto& x : t.signatures) {
    s += x.id + " staff " + std::to_string(x.staff_index) + " " + std::string(toString(x.display)) + " " +
         (x.meter ? x.meter->str() : "?") + " " + std::string(toString(x.status)) + " " +
         std::string(toString(x.role)) + " score " + std::to_string(x.score) + "\n";
  }
  for (const auto& c : t.rejected) s += "rejected staff " + std::to_string(c.staff_index) + ": " + c.rejection + "\n";
  return s;
}

std::vector<const TimeSignature*> on(const TimeSignatureResult& t, int staff) {
  std::vector<const TimeSignature*> v;
  for (const auto& x : t.signatures) {
    if (x.staff_index == staff) v.push_back(&x);
  }
  return v;
}

/// Clef at 110, then `draw` at 110 + 3d, then four notes.
template <typename Draw>
LabeledScore onePage(Draw draw) {
  LabeledScoreBuilder b(pageOptions(20, 1));
  const int d = b.d(0);
  b.clef(0, 110, "treble");
  draw(b, 110 + 3 * d);
  for (int i = 0; i < 4; ++i) b.note(0, 110 + (9 + 4 * i) * d, 4 + (i % 3), "filled", i % 2 ? -1 : 1);
  return b.finish();
}

}  // namespace

TEST(TimeSignature, DigitClassifier) {
  for (int font : {cv::FONT_HERSHEY_SIMPLEX, cv::FONT_HERSHEY_TRIPLEX}) {
    for (int digit = 0; digit <= 9; ++digit) {
      cv::Mat m = cv::Mat::zeros(60, 60, CV_8U);
      cv::putText(m, std::to_string(digit), {12, 45}, font, 1.1, 255, 2, cv::LINE_8);
      const auto s = classifyDigit(m);
      ASSERT_FALSE(s.empty());
      EXPECT_EQ(s[0].first, digit) << "font " << font << " " << s[0].second << " vs " << s[1].first << " " << s[1].second;
      EXPECT_GT(s[0].second, 0.7);
    }
  }
  // A blob is no digit.
  cv::Mat blob = cv::Mat::zeros(60, 60, CV_8U);
  cv::ellipse(blob, {30, 30}, {14, 9}, 30, 0, 360, 255, cv::FILLED);
  EXPECT_LT(classifyDigit(blob)[0].second, 0.62);
  TimeSignatureConfig bad;
  bad.min_digit_score = 0.1;
  EXPECT_FALSE(bad.validate());
  bad = {};
  bad.initial = Meter{3, 5};
  EXPECT_FALSE(bad.validate());
}

class NumericMeters : public ::testing::TestWithParam<std::pair<int, int>> {};

TEST_P(NumericMeters, Recognized) {
  const auto [num, den] = GetParam();
  const auto s = onePage([&](LabeledScoreBuilder& b, int x) { b.timeSignature(0, x, num, den); });
  const auto run1 = run(s.image);
  const auto& t = run1.r.time_signatures;
  ASSERT_EQ(t.signatures.size(), 1u) << dump(t);
  const auto& sig = t.signatures[0];
  ASSERT_TRUE(sig.meter) << dump(t);
  EXPECT_EQ(*sig.meter, (Meter{num, den})) << dump(t);
  EXPECT_EQ(sig.status, TimeSignatureStatus::kRecognized) << dump(t);
  EXPECT_EQ(sig.display, TimeSignatureDisplay::kNumeric);
  EXPECT_EQ(sig.role, TimeSignatureRole::kInitial);
  EXPECT_EQ(sig.digits.size(), std::to_string(num).size() + std::to_string(den).size());
  EXPECT_EQ(t.meterAt(0, sig.bounds.br().x + 50.0), (Meter{num, den}));
  // The signature does not alter the symbol graph.
  EXPECT_EQ(run1.r.graph.count(SymbolType::kTimeSignature), 0u);
}

INSTANTIATE_TEST_SUITE_P(TimeSignature, NumericMeters,
                         ::testing::Values(std::pair{2, 4}, std::pair{3, 4}, std::pair{4, 4}, std::pair{5, 4},
                                           std::pair{6, 8}, std::pair{7, 8}, std::pair{9, 8}, std::pair{12, 8},
                                           std::pair{3, 2}, std::pair{3, 16}, std::pair{12, 16}));

TEST(TimeSignature, StylesAndSizes) {
  // Other page styles and interlines.
  for (int style : {1, 2}) {
    for (int spacing : {14, 20, 28}) {
      for (auto [num, den] : {std::pair{3, 4}, std::pair{6, 8}, std::pair{12, 8}}) {
        LabeledScoreBuilder b(pageOptions(spacing, 1, style));
        const int d = b.d(0);
        const int x0 = 6 * spacing;
        b.clef(0, x0, "treble");
        b.timeSignature(0, x0 + 3 * d, num, den);
        for (int i = 0; i < 3; ++i) b.note(0, x0 + (9 + 4 * i) * d, 4 + i, "filled", 1);
        const auto t = run(b.finish().image).r.time_signatures;
        ASSERT_EQ(t.signatures.size(), 1u) << "style " << style << " spacing " << spacing << "\n" << dump(t);
        EXPECT_EQ(t.signatures[0].meter, (Meter{num, den})) << "style " << style << " spacing " << spacing << "\n"
                                                             << dump(t);
      }
      for (bool cut : {false, true}) {
        LabeledScoreBuilder b(pageOptions(spacing, 1, style));
        const int d = b.d(0);
        const int x0 = 6 * spacing;
        b.clef(0, x0, "treble");
        b.commonTime(0, x0 + 3 * d, cut);
        b.note(0, x0 + 9 * d, 4, "filled", 1);
        const auto t = run(b.finish().image).r.time_signatures;
        ASSERT_EQ(t.signatures.size(), 1u) << "cut " << cut << " style " << style << " spacing " << spacing << "\n"
                                           << dump(t);
        EXPECT_EQ(t.signatures[0].meter, cut ? (Meter{2, 2}) : (Meter{4, 4}));
      }
    }
  }
}

TEST(TimeSignature, CommonAndCutTime) {
  for (bool cut : {false, true}) {
    const auto s = onePage([&](LabeledScoreBuilder& b, int x) { b.commonTime(0, x, cut); });
    const auto t = run(s.image).r.time_signatures;
    ASSERT_EQ(t.signatures.size(), 1u) << "cut " << cut << "\n" << dump(t);
    const auto& sig = t.signatures[0];
    EXPECT_EQ(sig.display, cut ? TimeSignatureDisplay::kCut : TimeSignatureDisplay::kCommon) << dump(t);
    EXPECT_EQ(sig.meter, cut ? (Meter{2, 2}) : (Meter{4, 4}));
    EXPECT_EQ(sig.status, TimeSignatureStatus::kRecognized) << dump(t);
  }
}

TEST(TimeSignature, ChangesRepeatsAndCourtesy) {
  LabeledScoreBuilder b(pageOptions(20, 2));
  const int d = b.d(0);
  // System 1: 3/4 | notes | 6/8 notes | 6/8 notes | courtesy 2/4.
  b.clef(0, 110, "treble");
  b.timeSignature(0, 110 + 3 * d, 3, 4);
  b.note(0, 110 + 8 * d, 4, "filled", 1);
  b.note(0, 110 + 12 * d, 5, "filled", 1);
  b.barline(0, 110 + 16 * d);
  b.timeSignature(0, 110 + 17 * d, 6, 8);
  b.note(0, 110 + 21 * d, 4, "filled", 1);
  b.note(0, 110 + 25 * d, 3, "filled", 1);
  b.barline(0, 110 + 29 * d);
  b.timeSignature(0, 110 + 30 * d, 6, 8);
  b.note(0, 110 + 34 * d, 4, "filled", 1);
  b.note(0, 110 + 38 * d, 6, "filled", 1);
  b.barline(0, 110 + 44 * d);
  b.timeSignature(0, 110 + 45 * d, 2, 4);
  // System 2 starts in the announced meter.
  b.clef(1, 110, "treble");
  b.timeSignature(1, 110 + 3 * d, 2, 4);
  b.note(1, 110 + 8 * d, 4, "filled", 1);
  b.note(1, 110 + 12 * d, 2, "filled", -1);
  const auto run1 = run(b.finish().image);
  const auto& t = run1.r.time_signatures;
  const auto a = on(t, 0), c = on(t, 1);
  ASSERT_EQ(a.size(), 4u) << dump(t);
  ASSERT_EQ(c.size(), 1u) << dump(t);
  EXPECT_EQ(a[0]->role, TimeSignatureRole::kInitial);
  EXPECT_EQ(a[1]->role, TimeSignatureRole::kChange);
  EXPECT_EQ(a[1]->meter, (Meter{6, 8}));
  EXPECT_EQ(a[2]->role, TimeSignatureRole::kRepeated);
  EXPECT_EQ(a[3]->role, TimeSignatureRole::kCourtesy);
  EXPECT_EQ(a[3]->meter, (Meter{2, 4}));
  EXPECT_EQ(c[0]->role, TimeSignatureRole::kChange);
  EXPECT_EQ(t.meterAt(0, 110 + 10 * d), (Meter{3, 4}));
  EXPECT_EQ(t.meterAt(0, 110 + 47 * d), (Meter{6, 8}));  // courtesy is not effective
  EXPECT_EQ(t.meterAt(1, 110 + 10 * d), (Meter{2, 4}));
  for (const auto& w : t.warnings) EXPECT_EQ(w.find("not written"), std::string::npos) << w;

  // Measure association.
  auto measures = buildMeasures(run1.r.graph, run1.page.staves, run1.page.deskew.transform, 0, 1, true);
  auto copy = t;
  associateTimeSignatures(copy, measures);
  for (const auto& sig : copy.signatures) EXPECT_FALSE(sig.measure_id.empty()) << sig.id;
  EXPECT_EQ(copy.signatures[0].measure_index, 1);
  EXPECT_EQ(on(copy, 0)[1]->measure_index, 2);
  EXPECT_EQ(on(copy, 0)[2]->measure_index, 3);
}

TEST(TimeSignature, OtherNumbersAndTextAreNotSignatures) {
  LabeledScoreBuilder b(pageOptions(20, 1));
  const int d = b.d(0);
  b.clef(0, 110, "treble");
  // Measure number above the staff start, fingering above notes, a tuplet
  // number over a group and a tempo text.
  const int top = 8 * 20;  // first_staff_top
  b.text({110, top - 2 * d}, "12", 0.55, 1);
  b.text({110 + 6 * d, top - 4 * d}, "Allegro", 0.9, 2);
  for (int i = 0; i < 3; ++i) {
    const int x = 110 + (8 + 3 * i) * d;
    b.note(0, x, 5, "filled", 1);
    b.text({x, top - d / 2 - 2}, std::to_string(i + 1), 0.45, 1);
  }
  b.text({110 + 20 * d, top - 2 * d}, "3", 0.6, 1);
  // A big "4" between two notes, mid-measure: not at a measure start.
  b.note(0, 110 + 24 * d, 4, "filled", 1);
  b.timeSignature(0, 110 + 28 * d, 4, 4);
  b.note(0, 110 + 33 * d, 4, "filled", 1);
  const auto t = run(b.finish().image).r.time_signatures;
  EXPECT_TRUE(t.signatures.empty()) << dump(t);
  // Recognition failed: no meter is assumed.
  EXPECT_FALSE(t.meterAt(0, 110 + 40 * d).has_value());
}

TEST(TimeSignature, GrandStaff) {
  LabeledScoreBuilder b(pageOptions(20, 2));
  const int d = b.d(0);
  b.barline(0, 100, 0, 2);
  b.clef(0, 110, "treble");
  b.clef(1, 110, "bass");
  b.timeSignature(0, 110 + 3 * d, 3, 4);
  b.timeSignature(1, 110 + 3 * d, 3, 4);
  b.note(0, 110 + 8 * d, 4, "filled", 1);
  b.note(1, 110 + 8 * d, 4, "filled", 1);
  b.barline(0, 110 + 14 * d, 0, 2);
  const auto run1 = run(b.finish().image);
  const auto& t = run1.r.time_signatures;
  ASSERT_EQ(t.signatures.size(), 2u) << dump(t);
  for (const auto& sig : t.signatures) {
    EXPECT_EQ(sig.meter, (Meter{3, 4}));
    for (const auto& w : sig.warnings) EXPECT_EQ(w.find("differs"), std::string::npos) << w;
  }
}

TEST(TimeSignature, CarriedMeterAndManualWork) {
  // Second page without a signature: the previous page's meter carries.
  const auto s = onePage([](LabeledScoreBuilder&, int) {});
  PageRun plain = run(s.image);
  EXPECT_TRUE(plain.r.time_signatures.signatures.empty());
  TimeSignatureConfig cfg;
  cfg.initial = Meter{6, 8};
  const RecognitionInput input = recognitionInput(plain.page);
  auto carried = recognizeTimeSignatures(input, plain.r.graph, cfg);
  ASSERT_TRUE(carried.ok());
  EXPECT_EQ(carried->meterAt(0, 500), (Meter{6, 8}));

  // Same meter written again on the next page: repeated.
  const auto s2 = onePage([](LabeledScoreBuilder& b, int x) { b.timeSignature(0, x, 6, 8); });
  PageRun written = run(s2.image);
  const RecognitionInput in2 = recognitionInput(written.page);
  auto again = recognizeTimeSignatures(in2, written.r.graph, cfg);
  ASSERT_TRUE(again.ok());
  ASSERT_EQ(again->signatures.size(), 1u) << dump(*again);
  EXPECT_EQ(again->signatures[0].role, TimeSignatureRole::kRepeated);

  // A symbol the user verified where the signature is: kept, signature
  // not proposed over it.
  SymbolGraph g = written.r.graph;
  const auto box = again->signatures[0].bounds;
  MusicalSymbol v;
  v.id = SymbolId{SymbolType::kRest, 999};
  v.type = SymbolType::kRest;
  v.subtype = "quarter";
  v.staff_index = 0;
  v.bounds = box;
  v.center = Point(box.x + box.width / 2.0, box.y + box.height / 2.0);
  v.verified = true;
  g.add(v);
  auto manual = recognizeTimeSignatures(in2, g, cfg);
  ASSERT_TRUE(manual.ok());
  EXPECT_TRUE(manual->signatures.empty()) << dump(*manual);
  EXPECT_TRUE(std::any_of(manual->rejected.begin(), manual->rejected.end(),
                          [](const TimeCandidate& c) { return c.rejection.find("verified") != std::string::npos; }));
}

// Regression (Step 13 stabilisation): a first note set close after the
// signature, whose ledger lines, stem or beam overlap it horizontally, made
// the glyph cluster leave the staff, so the signature was lost.
TEST(TimeSignature, TightlySetFirstNoteDoesNotHideIt) {
  for (int variant = 0; variant < 2; ++variant) {
    LabeledScoreBuilder b(pageOptions(20, 1));
    const int d = b.d(0);
    b.clef(0, 110, "treble");
    const int x = 110 + 3 * d;
    b.timeSignature(0, x, 4, 4);
    if (variant == 0) {
      b.note(0, x + 2 * d, 12, "filled", 1);  // two ledger lines below, stem up
    } else {
      b.beamGroup(0, {x + 2 * d, x + 4 * d}, {11, 9}, {1, 1}, 1);
    }
    for (int i = 0; i < 3; ++i) b.note(0, x + (9 + 4 * i) * d, 4 + i, "filled", 1);
    const auto t = run(b.finish().image).r.time_signatures;
    ASSERT_EQ(t.signatures.size(), 1u) << "variant " << variant << "\n" << dump(t);
    EXPECT_EQ(t.signatures[0].meter, (Meter{4, 4})) << dump(t);
  }
}

// Regression (Step 13 stabilisation): a quarter rest, a barline or a note
// whose stem crosses the staff right after a barline was read as "1/1",
// "5/1" or "13/1".
TEST(TimeSignature, NotesRestsAndBarlinesAfterABarlineAreNotSignatures) {
  LabeledScoreBuilder b(pageOptions(20, 1));
  const int d = b.d(0);
  b.clef(0, 110, "treble");
  b.timeSignature(0, 110 + 3 * d, 4, 4);
  b.note(0, 110 + 8 * d, 4, "filled", 1);
  b.barline(0, 110 + 11 * d);
  b.rest(0, 110 + 12 * d, "quarter");
  b.note(0, 110 + 15 * d, 6, "filled", 1);
  b.barline(0, 110 + 18 * d);
  b.note(0, 110 + 19 * d, 3, "half", -1);  // stem down through the staff
  b.note(0, 110 + 22 * d, 7, "filled", 1);
  b.barline(0, 110 + 25 * d);
  b.note(0, 110 + 26 * d, 1, "filled", -1);
  b.note(0, 110 + 29 * d, 5, "filled", 1);
  b.barline(0, 110 + 32 * d);
  const auto t = run(b.finish().image).r.time_signatures;
  ASSERT_EQ(t.signatures.size(), 1u) << dump(t);
  EXPECT_EQ(t.signatures[0].meter, (Meter{4, 4})) << dump(t);
  EXPECT_EQ(t.meterAt(0, 110 + 30 * d), (Meter{4, 4}));
}
