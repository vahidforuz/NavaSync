// Barline recognition (step 12): the barline types and their line patterns,
// repeat dots, staff spans, rejection of stems, accidentals, clefs, text and
// other dots, protection of confirmed stems, sizes, styles, tilt and noise.

#include <gtest/gtest.h>

#include <cstdlib>
#include <map>
#include <sstream>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "navasync/correction/symbol_editor.hpp"
#include "navasync/recognition/barline/barline_recognition.hpp"
#include "navasync/recognition/symbol_recognition.hpp"
#include "recognition_fixture.hpp"
#include "synthetic_score.hpp"

using namespace navasync;
using namespace navasync::test;

namespace {

SymbolRecognitionResult recognize(const cv::Mat& image, RecognitionConfig config = {}) {
  // Synthetic pages are upright; their symmetric layouts can mislead the
  // quarter/half-turn heuristic, which is not under test here.
  PipelineConfig pc;
  pc.deskew.detect_orientation = false;
  const PageResult page = runPhase1(image, pc);
  auto rec = SymbolRecognizer(config).recognize(recognitionInput(page));
  EXPECT_TRUE(rec.ok()) << (rec.ok() ? "" : rec.error().describe());
  return rec.ok() ? std::move(rec).value() : SymbolRecognitionResult{};
}

/// Ground-truth barlines (typed or plain) of a labelled page.
std::vector<const GtSymbol*> truthBarlines(const LabeledScore& s) { return s.of(GtKind::kOther, "barline"); }

std::string typeOf(const GtSymbol& g) { return g.barline_type.empty() ? "single" : g.barline_type; }

struct Match {
  int tp = 0, fp = 0, fn = 0, typed = 0, spans = 0;
  std::string log;
  [[nodiscard]] double precision() const { return tp + fp == 0 ? 1.0 : tp / static_cast<double>(tp + fp); }
  [[nodiscard]] double recall() const { return tp + fn == 0 ? 1.0 : tp / static_cast<double>(tp + fn); }
};

/// One-to-one matching of ground-truth barlines and recognised ones: same
/// first staff and centres at most 0.8 interline apart.
Match matchBarlines(const LabeledScore& s, const SymbolGraph& g) {
  Match m;
  std::vector<const MusicalSymbol*> det = g.ofType(SymbolType::kBarline);
  std::vector<bool> used(det.size(), false);
  std::ostringstream log;
  for (const auto* t : truthBarlines(s)) {
    const double d = s.staves[static_cast<std::size_t>(t->staff)].spacing;
    int best = -1;
    double bestD = 0.8 * d;
    for (std::size_t i = 0; i < det.size(); ++i) {
      if (used[i]) continue;
      const auto [first, last] = barlineStaffRange(*det[i]);
      if (first > t->staff || last < t->staff) continue;
      const double dx = std::abs(det[i]->center.x - t->center.x);
      if (dx <= bestD) {
        best = static_cast<int>(i);
        bestD = dx;
      }
    }
    if (best < 0) {
      ++m.fn;
      log << "\n  missed " << typeOf(*t) << " staff " << t->staff << " " << t->box;
      continue;
    }
    used[static_cast<std::size_t>(best)] = true;
    ++m.tp;
    const auto* b = det[static_cast<std::size_t>(best)];
    if (b->subtype == typeOf(*t)) ++m.typed;
    else log << "\n  " << typeOf(*t) << " read as " << b->subtype << " " << b->bounds;
    const auto [first, last] = barlineStaffRange(*b);
    if (first == t->staff && last == (t->last_staff >= 0 ? t->last_staff : t->staff)) ++m.spans;
  }
  for (std::size_t i = 0; i < det.size(); ++i) {
    if (!used[i]) {
      ++m.fp;
      log << "\n  extra " << det[i]->id.str() << " " << det[i]->subtype << " " << det[i]->bounds << " "
          << det[i]->confidence;
    }
  }
  m.log = log.str();
  return m;
}

int dotsOf(const SymbolGraph& g, const MusicalSymbol& b) {
  int n = 0;
  for (const auto& r : g.relationshipsOf(b.id)) n += r.kind == RelationshipKind::kRepeatDotBarline ? 1 : 0;
  return n;
}

/// Quarter and half notes every 3 interlines on [x0, x1) except within
/// 2.5 interlines of the given barline positions (realistic ink density:
/// very sparse pages defeat orientation and staff detection).
void fillNotes(LabeledScoreBuilder& b, int staff, int x0, int x1, const std::vector<int>& avoid) {
  const int d = b.d(staff);
  int k = 0;
  for (int x = x0; x < x1; x += 3 * d) {
    bool near = false;
    for (int a : avoid) near = near || std::abs(x - a) < 5 * d / 2;
    if (near) continue;
    b.note(staff, x, 1 + (k * 3) % 8, k % 3 == 0 ? "half" : "filled", (k * 3) % 8 < 4 ? -1 : 1);
    ++k;
  }
}

const char* kTypes[] = {"single", "double", "final", "start_repeat", "end_repeat", "end_start_repeat"};

}  // namespace

// --- model ----------------------------------------------------------------------

TEST(BarlineModel, TypesRoundTripAndDescribeTheirDots) {
  for (BarlineType t : barlineTypes()) {
    BarlineType p = BarlineType::kUnknown;
    ASSERT_TRUE(parseBarlineType(toString(t), p)) << toString(t);
    EXPECT_EQ(p, t);
  }
  BarlineType none = BarlineType::kSingle;
  EXPECT_FALSE(parseBarlineType("triple", none));
  EXPECT_TRUE(isRepeatBarline(BarlineType::kStartRepeat));
  EXPECT_TRUE(isRepeatBarline(BarlineType::kEndStartRepeat));
  EXPECT_FALSE(isRepeatBarline(BarlineType::kFinal));
  EXPECT_TRUE(barlineHasDotsLeft(BarlineType::kEndRepeat));
  EXPECT_FALSE(barlineHasDotsRight(BarlineType::kEndRepeat));
  EXPECT_TRUE(barlineHasDotsRight(BarlineType::kStartRepeat));
  EXPECT_TRUE(barlineHasDotsLeft(BarlineType::kEndStartRepeat) && barlineHasDotsRight(BarlineType::kEndStartRepeat));
}

TEST(BarlineModel, LinePatternsDecideTheType) {
  auto line = [](double x, bool heavy) { return BarlineLine{x, heavy ? 10.0 : 2.0, 0, 80, heavy}; };
  struct Case {
    std::vector<BarlineLine> lines;
    int left, right;
    BarlineType expected;
  };
  const std::vector<Case> cases{
      {{line(0, false)}, 0, 0, BarlineType::kSingle},
      {{line(0, false), line(8, false)}, 0, 0, BarlineType::kDouble},
      {{line(0, false), line(10, true)}, 0, 0, BarlineType::kFinal},
      {{line(0, true), line(12, false)}, 0, 2, BarlineType::kStartRepeat},
      {{line(0, false), line(10, true)}, 2, 0, BarlineType::kEndRepeat},
      {{line(0, false), line(10, true), line(22, false)}, 2, 2, BarlineType::kEndStartRepeat},
  };
  for (const auto& c : cases) {
    std::vector<AlternativeClassification> alts;
    double certainty = 0;
    EXPECT_EQ(inferBarlineType(c.lines, c.left, c.right, &alts, &certainty), c.expected) << toString(c.expected);
    EXPECT_GT(certainty, 0.5) << toString(c.expected);
  }
  // Heavy-thin without dots fits no type well: unknown or ambiguous.
  std::vector<AlternativeClassification> alts;
  double certainty = 0;
  const BarlineType t = inferBarlineType({line(0, true), line(12, false)}, 0, 0, &alts, &certainty);
  EXPECT_TRUE(t == BarlineType::kUnknown || certainty < 0.7) << toString(t) << " " << certainty;
}

TEST(BarlineModel, SymbolsKeepLinesStavesAndProvenance) {
  StaffDetectionResult staves;
  Barline b;
  b.id = SymbolId{SymbolType::kBarline, 3};
  b.first_staff = 0;
  b.last_staff = 1;
  b.bounds = cv::Rect(100, 50, 14, 200);
  b.center = Point(106.5, 149.5);
  b.type = BarlineType::kFinal;
  b.lines = {BarlineLine{101, 3, 50, 249, false}, BarlineLine{109, 8, 50, 249, true}};
  b.confidence = 0.9;
  const MusicalSymbol s = toSymbol(b, staves);
  EXPECT_EQ(s.type, SymbolType::kBarline);
  EXPECT_EQ(s.subtype, "final");
  EXPECT_EQ(barlineStaffRange(s), (std::pair<int, int>{0, 1}));
  const auto lines = barlineLines(s);
  ASSERT_EQ(lines.size(), 2u);
  EXPECT_FALSE(lines[0].heavy);
  EXPECT_TRUE(lines[1].heavy);
  EXPECT_NEAR(lines[1].width, 8, 1e-9);
  // Synthesised lines follow the type's pattern inside the box.
  for (const char* type : kTypes) {
    BarlineType t = BarlineType::kUnknown;
    ASSERT_TRUE(parseBarlineType(type, t));
    const auto syn = synthesizeBarlineLines(t, BoundingBox(0, 0, 30, 100), 3, 20);
    std::vector<AlternativeClassification> alts;
    double c = 0;
    const int dl = barlineHasDotsLeft(t) ? 2 : 0, dr = barlineHasDotsRight(t) ? 2 : 0;
    EXPECT_EQ(inferBarlineType(syn, dl, dr, &alts, &c), t) << type;
  }
}

TEST(BarlineModel, InvalidConfigurationIsRejected) {
  BarlineRecognitionConfig c;
  c.min_coverage = 1.5;
  EXPECT_FALSE(c.validate());
  c = {};
  c.dot_min_size = 0.9;
  c.dot_max_size = 0.5;
  EXPECT_FALSE(c.validate());
  EXPECT_TRUE(BarlineRecognitionConfig{}.validate());
}

// --- recognition of the types ---------------------------------------------------

class BarlineTypes : public ::testing::TestWithParam<int> {};

TEST_P(BarlineTypes, EveryTypeIsRecognisedWithItsDots) {
  const int spacing = GetParam();
  LabeledScoreBuilder b(pageOptions(spacing, 3));
  // One barline of each type per staff (staves are separate systems here),
  // with notes between them.
  for (int si = 0; si < 3; ++si) {
    int x = 8 * spacing;
    for (int k = 0; k < 6; ++k) {
      const char* type = kTypes[(k + si) % 6];
      b.note(si, x - 4 * spacing, 4 + (k % 3) - 1, "filled", k % 2 ? 1 : -1);
      b.note(si, x - 2 * spacing, 6, "half", 1);
      b.typedBarline(si, x, type);
      x += 10 * spacing;
    }
  }
  const auto s = b.finish();
  const auto r = recognize(s.image);
  const Match m = matchBarlines(s, r.graph);
  EXPECT_EQ(m.fn, 0) << m.log;
  EXPECT_EQ(m.fp, 0) << m.log;
  EXPECT_EQ(m.typed, m.tp) << m.log;
  // Repeat dots: two per staff on each dotted side, linked to their barline.
  for (const auto* bl : r.graph.ofType(SymbolType::kBarline)) {
    BarlineType t = BarlineType::kUnknown;
    ASSERT_TRUE(parseBarlineType(bl->subtype, t)) << bl->subtype;
    const int expected = (barlineHasDotsLeft(t) ? 2 : 0) + (barlineHasDotsRight(t) ? 2 : 0);
    EXPECT_EQ(dotsOf(r.graph, *bl), expected) << bl->id.str() << " " << bl->subtype;
  }
  EXPECT_EQ(r.graph.count(SymbolType::kRepeatDot), 3u * 2u * (1 + 1 + 2));
}

INSTANTIATE_TEST_SUITE_P(Spacings, BarlineTypes, ::testing::Values(12, 16, 20, 28));

TEST(BarlineRecognition, EngravingStylesAndLineWeights) {
  // Thin lines from hairline (0.07) to bold (0.2), three glyph styles.
  for (int style = 0; style < 3; ++style) {
    for (double thin : {0.08, 0.12, 0.2}) {
      LabeledScoreBuilder b(pageOptions(18, 2, style));
      for (int si = 0; si < 2; ++si) {
        int x = 10 * 18;
        for (const char* type : {"single", "final", "end_repeat", "double"}) {
          b.note(si, x - 3 * 18, 5, "filled", 1);
          b.typedBarline(si, x, type, 1, false, thin);
          x += 12 * 18;
        }
      }
      const auto s = b.finish();
      const auto r = recognize(s.image);
      const Match m = matchBarlines(s, r.graph);
      EXPECT_EQ(m.fn, 0) << "style " << style << " thin " << thin << m.log;
      EXPECT_EQ(m.fp, 0) << "style " << style << " thin " << thin << m.log;
      EXPECT_EQ(m.typed, m.tp) << "style " << style << " thin " << thin << m.log;
    }
  }
}

// --- spans ------------------------------------------------------------------------

TEST(BarlineRecognition, SystemBarlinesSpanTheStavesTheyCross) {
  auto o = pageOptions(18, 4);
  o.grand_staff = true;
  LabeledScoreBuilder b(o);
  for (int sys = 0; sys < 2; ++sys) {
    const int top = 2 * sys;
    const int end = b.staff(top).right - b.typedBarlineWidth(top, "final") + 1;
    b.typedBarline(top, b.staff(top).left, "single", 2);  // system start
    b.typedBarline(top, 30 * 18, "single", 2);
    b.typedBarline(top, 50 * 18, "end_repeat", 2);
    b.typedBarline(top, end, "final", 2);
    for (int st = top; st <= top + 1; ++st) {
      b.clef(st, b.staff(st).left + 2 * 18, st == top ? "treble" : "bass");
      fillNotes(b, st, 8 * 18, end, {30 * 18, 50 * 18, end});
    }
  }
  const auto s = b.finish();
  const auto r = recognize(s.image);
  const Match m = matchBarlines(s, r.graph);
  EXPECT_EQ(m.fn, 0) << m.log;
  EXPECT_EQ(m.fp, 0) << m.log;
  EXPECT_EQ(m.spans, m.tp) << m.log;
  EXPECT_EQ(m.typed, m.tp) << m.log;
  int starts = 0;
  for (const auto* bl : r.graph.ofType(SymbolType::kBarline)) {
    starts += bl->attribute("system_start", 0) > 0.5 ? 1 : 0;
    EXPECT_EQ(bl->attribute("connected", 0), 1) << bl->id.str();
  }
  EXPECT_EQ(starts, 2);
}

TEST(BarlineRecognition, BarlinesInterruptedBetweenStavesAreFoundOnEachStaff) {
  auto o = pageOptions(18, 2);
  o.grand_staff = true;
  LabeledScoreBuilder b(o);
  b.typedBarline(0, b.staff(0).left, "single", 2);  // joins the system
  b.typedBarline(0, 30 * 18, "single", 2, true);
  b.typedBarline(0, 45 * 18, "final", 2, true);
  for (int st = 0; st < 2; ++st) {
    b.clef(st, b.staff(st).left + 2 * 18, st == 0 ? "treble" : "bass");
    fillNotes(b, st, 8 * 18, 60 * 18, {30 * 18, 45 * 18});
  }
  const auto s = b.finish();
  const auto r = recognize(s.image);
  // Either one barline over both staves (not connected) or one per staff.
  int covered = 0;
  for (const auto* bl : r.graph.ofType(SymbolType::kBarline)) {
    const auto [first, last] = barlineStaffRange(*bl);
    if (std::abs(bl->center.x - 30 * 18) < 2 * 18 || std::abs(bl->center.x - 45 * 18) < 2 * 18) {
      covered += last - first + 1;
      if (last > first) {
        EXPECT_EQ(bl->attribute("connected", 1), 0) << bl->id.str();
      }
    }
  }
  EXPECT_EQ(covered, 4);
}

// --- what is not a barline -----------------------------------------------------

TEST(BarlineRecognition, StemsAccidentalsClefsAndTextAreNotBarlines) {
  LabeledScoreBuilder b(pageOptions(20, 3));
  int x = 8 * 20;
  for (int si = 0; si < 3; ++si) b.clef(si, 6 * 20, si == 1 ? "bass" : si == 2 ? "alto" : "treble");
  // Long stems covering the staff: chords from the top to the bottom line.
  for (int k = 0; k < 6; ++k) {
    b.chord(0, x + k * 5 * 20, {0, 8}, "filled", k % 2 ? 1 : -1);
    b.chord(1, x + k * 5 * 20, {-1, 4, 9}, "half", k % 2 ? -1 : 1);
  }
  // Beamed groups with steep stems.
  b.beamGroup(2, {x, x + 2 * 20, x + 4 * 20, x + 6 * 20}, {0, 8, 0, 8}, {2, 2, 2, 2});
  // Naturals and sharps (vertical strokes), double sharps, flats.
  for (int k = 0; k < 5; ++k) {
    b.accidental(2, 44 * 20 + k * 3 * 20, 2 + 2 * k, k % 2 ? "natural" : "sharp");
    b.accidental(0, 40 * 20 + k * 3 * 20, 4, k % 2 ? "flat" : "double_sharp");
  }
  b.text({45 * 20, b.staff(1).top() + 3 * 20}, "Il1|", 1.6, 3);
  b.timeSignature(1, 12 * 20, 4, 4);
  // One real barline per staff to anchor the page.
  for (int si = 0; si < 3; ++si) b.typedBarline(si, 62 * 20, "single");
  const auto s = b.finish();
  const auto r = recognize(s.image);
  const Match m = matchBarlines(s, r.graph);
  EXPECT_EQ(m.fp, 0) << m.log;
  EXPECT_EQ(m.fn, 0) << m.log;
}

TEST(BarlineRecognition, AugmentationAndStaccatoDotsAreNotRepeatDots) {
  LabeledScoreBuilder b(pageOptions(20, 2));
  // Dotted notes right before a single barline (their dots in spaces 2/3),
  // staccato dots under notes right after it.
  for (int si = 0; si < 2; ++si) {
    const int x = 30 * 20;
    b.note(si, x - 2 * 20, 3, "filled", 1);
    b.augmentationDot(si, x - 2 * 20, 3);
    b.note(si, x - 3 * 20 - 10, 5, "half", 1);
    b.augmentationDot(si, x - 3 * 20 - 10, 5);
    b.typedBarline(si, x, "single");
    b.note(si, x + 2 * 20, 5, "filled", 1);
    b.staccato(si, x + 2 * 20, 5, false);
    b.typedBarline(si, 50 * 20, "end_repeat");
  }
  const auto s = b.finish();
  const auto r = recognize(s.image);
  const Match m = matchBarlines(s, r.graph);
  EXPECT_EQ(m.fn, 0) << m.log;
  EXPECT_EQ(m.fp, 0) << m.log;
  EXPECT_EQ(m.typed, m.tp) << m.log;
  // Only the real repeat dots (2 per end repeat).
  EXPECT_EQ(r.graph.count(SymbolType::kRepeatDot), 4u);
}

TEST(BarlineRecognition, ConfirmedStemsAreNeverReclassified) {
  LabeledScoreBuilder b(pageOptions(20, 2));
  b.typedBarline(0, 30 * 20, "single");
  b.typedBarline(0, 50 * 20, "single");
  for (int st = 0; st < 2; ++st) {
    b.clef(st, b.staff(st).left + 2 * 20, "treble");
    fillNotes(b, st, 8 * 20, 64 * 20, {30 * 20, 50 * 20});
  }
  const auto s = b.finish();
  PipelineConfig pc;
  pc.deskew.detect_orientation = false;
  const PageResult page = runPhase1(s.image, pc);
  const RecognitionInput in = recognitionInput(page);
  // The user confirmed the stroke at x = 30 d as a stem.
  const auto truth = truthBarlines(s);
  ASSERT_EQ(truth.size(), 2u);
  BarlineContext ctx;
  BarlineContext::Item stem;
  stem.id = SymbolId{SymbolType::kStem, kManualIdBase + 1};
  stem.bounds = truth[0]->box;
  stem.verified = true;
  stem.manual = true;
  ctx.stems.push_back(stem);
  auto r = BarlineRecognizer().recognize(in, ctx);
  ASSERT_TRUE(r) << r.error().describe();
  ASSERT_EQ(r->barlines.size(), 1u) << r->barlines.size();
  EXPECT_NEAR(r->barlines[0].center.x, truth[1]->center.x, 3);
  bool reported = false;
  for (const auto& c : r->candidates) {
    reported = reported || c.rejection.find("confirmed by the user") != std::string::npos;
  }
  EXPECT_TRUE(reported);
  // An unconfirmed (automatic) stem there: kept as an ambiguous barline only
  // with strong evidence; here it has none (no aligned line on another
  // staff), so it is rejected but never silently reclassified either way.
  stem.verified = stem.manual = false;
  ctx.stems = {stem};
  auto r2 = BarlineRecognizer().recognize(in, ctx);
  ASSERT_TRUE(r2);
  for (const auto& bl : r2->barlines) {
    if (std::abs(bl.center.x - truth[0]->center.x) < 3) {
      EXPECT_EQ(bl.status, RecognitionStatus::kAmbiguous);
    }
  }
}

TEST(BarlineRecognition, NoStavesGivesAWarningAndNoBarlines) {
  RecognitionInput in;
  in.binary = cv::Mat::zeros(200, 300, CV_8UC1);
  in.staff_removed = in.binary.clone();
  in.staff_mask = in.binary.clone();
  auto r = BarlineRecognizer().recognize(in, {});
  ASSERT_TRUE(r) << r.error().describe();
  EXPECT_TRUE(r->barlines.empty());
  EXPECT_FALSE(r->warnings.empty());
}

TEST(BarlineRecognition, ResultIsDeterministicWithIdsInReadingOrder) {
  const auto s = composeRandomPage(randomPage(1201, 18));
  const auto a = recognize(s.image);
  const auto b = recognize(s.image);
  ASSERT_EQ(a.barlines.barlines.size(), b.barlines.barlines.size());
  for (std::size_t i = 0; i < a.barlines.barlines.size(); ++i) {
    EXPECT_EQ(a.barlines.barlines[i].id, b.barlines.barlines[i].id);
    EXPECT_EQ(a.barlines.barlines[i].bounds, b.barlines.barlines[i].bounds);
    if (i > 0) {
      const auto& p = a.barlines.barlines[i - 1];
      const auto& q = a.barlines.barlines[i];
      EXPECT_TRUE(p.first_staff < q.first_staff || (p.first_staff == q.first_staff && p.center.x < q.center.x));
    }
  }
}

// --- random pages, scans ------------------------------------------------------------

TEST(BarlineRecognition, RandomPagesAtSeveralSizes) {
  int tp = 0, fp = 0, fn = 0;
  std::string log;
  for (int spacing : {14, 18, 24}) {
    for (std::uint32_t seed : {11u, 12u, 13u}) {
      const auto s = composeRandomPage(randomPage(1200 + seed + spacing, spacing, static_cast<int>(seed % 3)));
      const auto r = recognize(s.image);
      const Match m = matchBarlines(s, r.graph);
      tp += m.tp;
      fp += m.fp;
      fn += m.fn;
      if (m.fp + m.fn > 0) log += "\nspacing " + std::to_string(spacing) + " seed " + std::to_string(seed) + m.log;
    }
  }
  ASSERT_GT(tp, 50);
  const double p = tp / static_cast<double>(tp + fp), rc = tp / static_cast<double>(tp + fn);
  EXPECT_GE(p, 0.97) << "tp " << tp << " fp " << fp << " fn " << fn << log;
  EXPECT_GE(rc, 0.95) << "tp " << tp << " fp " << fp << " fn " << fn << log;
}

TEST(BarlineRecognition, TiltedAndNoisyScans) {
  int tp = 0, fp = 0, fn = 0;
  std::string log;
  std::uint32_t seed = 40;
  for (double angle : {-1.2, 0.6, 2.0, -2.5}) {
    auto s = composeRandomPage(randomPage(1300 + seed, 18, static_cast<int>(seed % 3)));
    cv::Mat img = 255 - s.image;  // labelled pages are ink-on-black masks
    if (s.image.at<unsigned char>(0, 0) == 255) img = s.image;
    img = addGaussianNoise(img, 12, seed);
    img = addSaltPepper(img, 0.002, seed + 1);
    img = rotateExpand(img, angle);
    if (const char* dump = std::getenv("NAVASYNC_TEST_DUMP")) {
      cv::imwrite(std::string(dump) + "/tilt_" + std::to_string(seed) + ".png", img);
    }
    const auto r = recognize(img);
    // Ground truth is in unrotated coordinates; the pipeline deskews, so
    // count barlines per staff instead of matching positions.
    std::map<int, int> truthPerStaff, detPerStaff;
    for (const auto* t : truthBarlines(s)) truthPerStaff[t->staff]++;
    for (const auto* d : r.graph.ofType(SymbolType::kBarline)) detPerStaff[barlineStaffRange(*d).first]++;
    for (const auto& [st, n] : truthPerStaff) {
      const int got = detPerStaff[st];
      tp += std::min(n, got);
      fn += std::max(0, n - got);
      fp += std::max(0, got - n);
      if (got != n) log += "\nangle " + std::to_string(angle) + " staff " + std::to_string(st) + ": " +
                           std::to_string(got) + "/" + std::to_string(n);
    }
    ++seed;
  }
  ASSERT_GT(tp, 6);
  EXPECT_GE(tp / static_cast<double>(tp + fn), 0.9) << log;
  EXPECT_GE(tp / static_cast<double>(tp + fp), 0.9) << log;
}
