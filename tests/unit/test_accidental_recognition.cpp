// Accidental recognition (step 11): classification of the five glyphs,
// rejection of other ink, duplicates, key-signature context and notehead
// association.

#include <gtest/gtest.h>

#include <map>
#include <sstream>

#include <opencv2/imgproc.hpp>

#include "navasync/recognition/accidental/accidental_recognition.hpp"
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
  return matchObjects(truthOf(s, GtKind::kAccidental), detectedOf(r.graph, SymbolType::kAccidental),
                      0.6 * s.staves[0].spacing, 0.4);
}

/// Unmatched ground truth and detections, for failure messages.
std::string explain(const LabeledScore& s, const SymbolRecognitionResult& r, const DetectionScore& sc) {
  std::ostringstream o;
  for (int t : sc.unmatched_truth) o << "\n  missed " << s.at(t).subtype << " " << s.at(t).box;
  for (int d : sc.unmatched_detections) {
    const auto& a = r.graph.symbols()[static_cast<std::size_t>(d)];
    o << "\n  extra " << a.id.str() << " " << a.subtype << " " << a.bounds << " " << a.confidence;
  }
  for (auto [t, d] : sc.matches) {
    const auto& a = r.graph.symbols()[static_cast<std::size_t>(d)];
    if (a.subtype != s.at(t).subtype) o << "\n  " << s.at(t).subtype << " read as " << a.subtype << " " << a.bounds;
  }
  return o.str();
}

/// The accidental→notehead relationship of `acc` (not ambiguous), if any.
SymbolId linkedHead(const SymbolGraph& g, const SymbolId& acc) {
  for (const auto& rel : g.relationshipsOf(acc)) {
    if (rel.kind == RelationshipKind::kAccidentalNotehead && rel.from == acc && !rel.ambiguous) return rel.to;
  }
  return {};
}

const char* kTypes[] = {"sharp", "flat", "natural", "double_sharp", "double_flat"};

}  // namespace

TEST(AccidentalModel, NamesAlterationsAndStatesRoundTrip) {
  for (AccidentalType t : kAccidentalClasses) {
    AccidentalType back = AccidentalType::kUnknown;
    ASSERT_TRUE(parseAccidentalType(toString(t), back)) << toString(t);
    EXPECT_EQ(back, t);
  }
  EXPECT_EQ(semitoneAlteration(AccidentalType::kSharp), 1);
  EXPECT_EQ(semitoneAlteration(AccidentalType::kFlat), -1);
  EXPECT_EQ(semitoneAlteration(AccidentalType::kNatural), 0);
  EXPECT_EQ(semitoneAlteration(AccidentalType::kDoubleSharp), 2);
  EXPECT_EQ(semitoneAlteration(AccidentalType::kDoubleFlat), -2);
  EXPECT_EQ(toString(AccidentalAssociation::kUnassociated), "unassociated");
  EXPECT_EQ(toString(AccidentalAssociation::kAssociated), "associated");
  EXPECT_EQ(toString(AccidentalAssociation::kAmbiguous), "ambiguous");
  EXPECT_EQ(toString(AccidentalAssociation::kKeySignature), "key_signature");
  EXPECT_EQ(toString(AccidentalAssociation::kManual), "manually_associated");
  for (auto c : {AccidentalContext::kLocal, AccidentalContext::kKeySignature, AccidentalContext::kUnknown}) {
    AccidentalContext back = AccidentalContext::kUnknown;
    ASSERT_TRUE(parseAccidentalContext(toString(c), back)) << toString(c);
    EXPECT_EQ(back, c);
  }
  EXPECT_TRUE(AccidentalRecognitionConfig{}.validate().ok());
  AccidentalRecognitionConfig bad;
  bad.min_height = 5;  // above max_height
  EXPECT_FALSE(bad.validate().ok());
}

TEST(AccidentalRecognition, EveryClassInEveryStyleAndSize) {
  for (int spacing : {12, 18, 26}) {
    for (int style : {0, 1, 2}) {
      LabeledScoreBuilder b(pageOptions(spacing, 2, style));
      const int d = b.d(0);
      const int left = b.options().margin_left;
      b.clef(0, left + 2 * d, "treble");
      b.clef(1, left + 2 * d, "bass");
      int x = left + 7 * d;
      // Each class on a line and in a space, each in front of its note.
      for (const char* t : kTypes) {
        for (int step : {4, 5}) {
          const int acc = b.accidental(0, x, step, t);
          const int chord = b.note(0, x + 2 * d, step, "filled", step < 4 ? -1 : 1);
          b.linkAccidental(acc, b.headsOf(chord).front());
          x += 4 * d;
        }
      }
      const auto s = b.finish();
      const auto r = recognize(s.image);
      const auto sc = score(s, r);
      // Measured limitation: at a 12 px interline the double flat is the
      // weakest class — in the heavy style its two bowls fill in and merge,
      // in the narrow style a bowl on the middle line loses its edge to the
      // line (see docs/recognition.md). One of its two double flats may be
      // missed or misread there.
      const bool smallHeavy = spacing == 12 && style != 0;
      EXPECT_GE(sc.tp, smallHeavy ? 9 : 10) << "spacing " << spacing << " style " << style << " " << describe(sc)
                                            << explain(s, r, sc);
      EXPECT_EQ(sc.fp, 0) << "spacing " << spacing << " style " << style << " " << describe(sc);
      EXPECT_GE(sc.accuracy(), smallHeavy ? 0.85 : 1.0) << "spacing " << spacing << " style " << style << " "
                                                        << describe(sc) << explain(s, r, sc);
      for (const auto& a : r.accidentals.accidentals) {
        EXPECT_GE(a.confidence, 0.45) << a.id.str();
        EXPECT_GE(a.staff_index, 0) << a.id.str();
        EXPECT_EQ(a.context, AccidentalContext::kLocal) << a.id.str();
      }
    }
  }
}

TEST(AccidentalRecognition, GlyphsCrossingAndTouchingStaffLines) {
  // Every step from below the staff to above it: the glyphs cross lines,
  // touch them from either side and sit on ledger-line positions.
  LabeledScoreBuilder b(pageOptions(20, 1));
  b.clef(0, 120, "treble");
  int x = 230;
  for (int step = -3; step <= 11; ++step) {
    b.accidental(0, x, step, kTypes[(step + 3) % 5]);
    x += 75;
  }
  const auto s = b.finish();
  const auto r = recognize(s.image);
  const auto sc = score(s, r);
  EXPECT_GE(sc.recall(), 14.0 / 15.0) << describe(sc) << explain(s, r, sc);
  EXPECT_EQ(sc.fp, 0) << describe(sc);
  EXPECT_EQ(sc.accuracy(), 1.0) << describe(sc);
}

TEST(AccidentalRecognition, OtherSymbolsAreNotAccidentals) {
  // Notes, chords, beams, flags, rests, clefs, barlines, time signatures,
  // slurs and text without any accidental.
  LabeledScoreBuilder b(pageOptions(20, 2));
  b.clef(0, 110, "treble");
  b.timeSignature(0, 190, 3, 4);
  b.note(0, 260, 5, "filled", 1);
  b.chord(0, 330, {2, 4, 6}, "half", 1);
  b.beamGroup(0, {410, 460, 510, 560}, {3, 5, 4, 6}, {2, 2, 1, 1});
  b.note(0, 640, 7, "filled", -1, 2);
  b.rest(0, 720, "quarter");
  b.rest(0, 790, "eighth");
  b.barline(0, 860);
  b.slur(0, 900, 1100, 9, false);
  b.note(0, 920, 4, "whole", 0);
  b.chord(0, 1000, {3, 4}, "filled", 1);  // a second (displaced head)
  b.clef(1, 110, "bass");
  b.text({300, 560}, "Allegro", 0.9, 2);
  b.beamGroup(1, {300, 340, 380}, {6, 7, 8}, {3, 3, 3});
  const auto s = b.finish();
  const auto r = recognize(s.image);
  EXPECT_TRUE(r.accidentals.accidentals.empty()) << r.accidentals.accidentals.size() << " accidental(s), first at "
                                                  << (r.accidentals.accidentals.empty() ? cv::Rect()
                                                                                         : r.accidentals.accidentals[0].bounds);
  EXPECT_EQ(r.noteheads_in_accidentals, 0);
}

TEST(AccidentalRecognition, NoDuplicatesAndStableIds) {
  const auto s = composeRandomPage(randomPage(401, 18, 1));
  const auto r1 = recognize(s.image);
  const auto r2 = recognize(s.image);
  ASSERT_FALSE(r1.accidentals.accidentals.empty());
  // Deterministic.
  ASSERT_EQ(r1.accidentals.accidentals.size(), r2.accidentals.accidentals.size());
  for (std::size_t i = 0; i < r1.accidentals.accidentals.size(); ++i) {
    EXPECT_EQ(r1.accidentals.accidentals[i].id, r2.accidentals.accidentals[i].id);
    EXPECT_EQ(r1.accidentals.accidentals[i].bounds, r2.accidentals.accidentals[i].bounds);
  }
  // No two accidentals overlap substantially.
  const auto& accs = r1.accidentals.accidentals;
  for (std::size_t i = 0; i < accs.size(); ++i) {
    for (std::size_t j = i + 1; j < accs.size(); ++j) {
      const double inter = (accs[i].bounds & accs[j].bounds).area();
      EXPECT_LT(inter, 0.3 * std::min(accs[i].bounds.area(), accs[j].bounds.area()))
          << accs[i].id.str() << " " << accs[j].id.str();
    }
  }
  // Every accidental is in the graph once, with the accidental type.
  int inGraph = 0;
  for (const auto& sym : r1.graph.symbols()) inGraph += sym.type == SymbolType::kAccidental ? 1 : 0;
  EXPECT_EQ(inGraph, static_cast<int>(accs.size()));
}

TEST(AccidentalRecognition, NoteheadsInsideAccidentalsAreRemoved) {
  // A flat's bowl and a natural's centre look like small noteheads; the
  // accidental stage removes such heads instead of keeping both.
  LabeledScoreBuilder b(pageOptions(20, 1, 1));
  int x = 150;
  for (int i = 0; i < 6; ++i) {
    b.accidental(0, x, 3 + i % 3, i % 2 ? "natural" : "flat");
    x += 160;
  }
  const auto s = b.finish();
  const auto r = recognize(s.image);
  EXPECT_EQ(score(s, r).tp, 6) << describe(score(s, r));
  // No notehead is left inside an accidental.
  for (const auto* h : r.graph.ofType(SymbolType::kNotehead)) {
    for (const auto& a : r.accidentals.accidentals) {
      EXPECT_FALSE(a.bounds.contains(cv::Point(static_cast<int>(h->center.x), static_cast<int>(h->center.y))))
          << h->id.str() << " inside " << a.id.str();
    }
  }
}

TEST(AccidentalRecognition, KeySignaturesAfterTheClef) {
  // Treble with 4 sharps and bass with 3 flats at the conventional steps,
  // then local accidentals in the music.
  LabeledScoreBuilder b(pageOptions(20, 2));
  const int d = b.d(0);
  b.clef(0, 110, "treble");
  int x = 110 + 2 * d + d / 2;
  std::vector<int> keys;
  for (int step : {0, 3, -1, 2}) {  // F C G D (top line = 0)
    keys.push_back(b.sharp(0, x, step));
    x += static_cast<int>(1.1 * d);
  }
  b.clef(1, 110, "bass");
  x = 110 + 3 * d + d / 2;  // the bass clef with its dots is wider
  for (int step : {6, 3, 7}) {  // B E A in the bass clef
    keys.push_back(b.flat(1, x, step));
    x += static_cast<int>(1.1 * d);
  }
  for (int k : keys) b.markKeySignature(k);
  // Local accidentals well into the measure, each before its note.
  const int n1 = b.natural(0, 500, 4);
  b.linkAccidental(n1, b.headsOf(b.note(0, 500 + 2 * d, 4, "filled", 1)).front());
  const int f1 = b.flat(1, 640, 5);
  b.linkAccidental(f1, b.headsOf(b.note(1, 640 + 2 * d, 5, "filled", 1)).front());
  const auto s = b.finish();
  const auto r = recognize(s.image);
  const auto sc = score(s, r);
  ASSERT_EQ(sc.tp, 9) << describe(sc) << explain(s, r, sc);
  for (auto [t, di] : sc.matches) {
    const MusicalSymbol& a = r.graph.symbols()[static_cast<std::size_t>(di)];
    if (s.at(t).key_signature) {
      EXPECT_EQ(accidentalContextOf(a), AccidentalContext::kKeySignature) << a.id.str();
      EXPECT_EQ(accidentalAssociationStatus(r.graph, a), AccidentalAssociation::kKeySignature) << a.id.str();
      EXPECT_FALSE(linkedHead(r.graph, a.id).valid()) << "key signature member linked: " << a.id.str();
      EXPECT_GE(a.attribute("key_signature_score"), 0.6);
    } else {
      EXPECT_EQ(accidentalContextOf(a), AccidentalContext::kLocal) << a.id.str();
      EXPECT_EQ(accidentalAssociationStatus(r.graph, a), AccidentalAssociation::kAssociated) << a.id.str();
    }
  }
}

TEST(AccidentalRecognition, AccidentalBeforeTheFirstNoteIsNotAKeySignature) {
  // A single sharp right after the clef with its note right behind it.
  LabeledScoreBuilder b(pageOptions(20, 1));
  const int d = b.d(0);
  b.clef(0, 110, "treble");
  const int acc = b.sharp(0, 110 + 3 * d, 6);
  const int head = b.headsOf(b.note(0, 110 + 3 * d + 2 * d, 6, "filled", 1)).front();
  b.linkAccidental(acc, head);
  b.note(0, 110 + 9 * d, 4, "filled", 1);
  const auto s = b.finish();
  const auto r = recognize(s.image);
  const auto sc = score(s, r);
  ASSERT_EQ(sc.tp, 1) << describe(sc);
  const MusicalSymbol& a = r.graph.symbols()[static_cast<std::size_t>(sc.matches[0].second)];
  EXPECT_NE(accidentalContextOf(a), AccidentalContext::kKeySignature);
  EXPECT_TRUE(linkedHead(r.graph, a.id).valid());
}

TEST(AccidentalRecognition, AssociationWithTheRightNotehead) {
  LabeledScoreBuilder b(pageOptions(20, 2));
  const int d = b.d(0);
  std::map<int, int> truth;  // accidental gt id -> head gt id
  auto pair = [&](int acc, int chord, int which) { truth[acc] = b.headsOf(chord)[static_cast<std::size_t>(which)]; };
  // Single notes, close and far (but plausible) gaps.
  int x = 160;
  for (double gap : {1.2, 1.6, 2.0}) {
    const int acc = b.sharp(0, x, 5);
    pair(acc, b.note(0, x + static_cast<int>(gap * d), 5, "filled", 1), 0);
    x += 5 * d;
  }
  // Notes above and below the staff (ledger lines).
  {
    const int acc = b.flat(0, x, -3);
    pair(acc, b.note(0, x + 2 * d, -3, "filled", -1), 0);
    x += 5 * d;
    const int acc2 = b.natural(0, x, 11);
    pair(acc2, b.note(0, x + 2 * d, 11, "filled", 1), 0);
    x += 5 * d;
  }
  // Chord with one altered note: the accidental belongs to the head at its height.
  {
    const int chord = b.chord(1, 180, {2, 4, 6}, "filled", 1);
    const auto heads = b.headsOf(chord);
    const int acc = b.sharp(1, 180 - 2 * d, 4);
    truth[acc] = heads[1];
  }
  // Chord with two altered notes: staggered accidentals.
  {
    const int chord = b.chord(1, 480, {1, 5}, "filled", 1);
    const auto heads = b.headsOf(chord);
    // Too close vertically to stand in one column: the lower one is moved
    // to the left, as engravers do.
    const int a1 = b.flat(1, 480 - 2 * d, 1);
    const int a2 = b.flat(1, 480 - 3 * d - d / 2, 5);
    truth[a1] = heads[0];
    truth[a2] = heads[1];
  }
  for (auto [acc, head] : truth) b.linkAccidental(acc, head);
  const auto s = b.finish();
  const auto r = recognize(s.image);
  const auto accs = score(s, r);
  ASSERT_EQ(accs.tp, static_cast<int>(truth.size())) << describe(accs) << explain(s, r, accs);
  const auto heads = matchObjects(truthOf(s, GtKind::kNotehead), detectedOf(r.graph, SymbolType::kNotehead), 0.4 * d);
  std::map<int, SymbolId> headOf;
  for (auto [t, di] : heads.matches) headOf[t] = r.graph.symbols()[static_cast<std::size_t>(di)].id;
  for (auto [t, di] : accs.matches) {
    const MusicalSymbol& a = r.graph.symbols()[static_cast<std::size_t>(di)];
    ASSERT_TRUE(headOf.contains(truth[t])) << "head of " << a.id.str() << " not detected";
    EXPECT_EQ(linkedHead(r.graph, a.id), headOf[truth[t]]) << a.id.str() << " at " << a.bounds;
  }
  // At most one accidental per notehead.
  std::map<SymbolId, int> perHead;
  for (const auto& rel : r.graph.relationships()) {
    if (rel.kind == RelationshipKind::kAccidentalNotehead && !rel.ambiguous) ++perHead[rel.to];
  }
  for (auto [h, n] : perHead) EXPECT_EQ(n, 1) << h.str();
}

TEST(AccidentalRecognition, ImplausibleNeighboursAreNotAssociated) {
  // An accidental with its "note" too far away, one with the note at
  // another height, and one with the note on its left.
  LabeledScoreBuilder b(pageOptions(20, 1));
  const int d = b.d(0);
  b.sharp(0, 200, 4);
  b.note(0, 200 + 6 * d, 4, "filled", 1);  // too far
  b.flat(0, 500, 3);
  b.note(0, 500 + 2 * d, 8, "filled", 1);  // other height
  b.note(0, 800, 5, "filled", 1);
  b.natural(0, 800 + 3 * d, 5);  // note on the left only
  const auto s = b.finish();
  const auto r = recognize(s.image);
  ASSERT_EQ(score(s, r).tp, 3) << describe(score(s, r));
  for (const auto* a : r.graph.ofType(SymbolType::kAccidental)) {
    EXPECT_FALSE(linkedHead(r.graph, a->id).valid()) << a->id.str();
    EXPECT_EQ(accidentalAssociationStatus(r.graph, *a), AccidentalAssociation::kUnassociated) << a->id.str();
  }
}

TEST(AccidentalRecognition, AmbiguousAssociationsAreKeptAsAlternatives) {
  // Two noteheads at the same height right of one natural, equally close
  // (a second displaced to the left is also at this height on another
  // stem): the nearer one is chosen, the other may be offered as an
  // ambiguous alternative but never as a second firm link.
  LabeledScoreBuilder b(pageOptions(20, 1));
  const int d = b.d(0);
  const int acc = b.natural(0, 300, 4);
  const int h1 = b.headsOf(b.note(0, 300 + 2 * d, 4, "filled", 1)).front();
  b.note(0, 300 + 3 * d + d / 2, 4, "filled", -1);
  b.linkAccidental(acc, h1);
  const auto s = b.finish();
  const auto r = recognize(s.image);
  ASSERT_EQ(score(s, r).tp, 1);
  const auto* a = r.graph.ofType(SymbolType::kAccidental).front();
  int firm = 0;
  for (const auto& rel : r.graph.relationshipsOf(a->id)) {
    if (rel.kind == RelationshipKind::kAccidentalNotehead && !rel.ambiguous) ++firm;
  }
  EXPECT_LE(firm, 1);
  const SymbolId linked = linkedHead(r.graph, a->id);
  ASSERT_TRUE(linked.valid());
  EXPECT_LT(r.graph.find(linked)->center.x, 300 + 3 * d);  // the nearer one
}

TEST(AccidentalRecognition, CourtesyAccidentalsInParentheses) {
  LabeledScoreBuilder b(pageOptions(22, 1));
  const int d = b.d(0);
  const int acc = b.sharp(0, 300, 5);
  b.parenthesize(acc);
  b.note(0, 300 + 3 * d, 5, "filled", 1);
  const int plain = b.flat(0, 700, 4);
  b.note(0, 700 + 2 * d, 4, "filled", 1);
  const auto s = b.finish();
  const auto r = recognize(s.image);
  const auto sc = score(s, r);
  ASSERT_EQ(sc.tp, 2) << describe(sc);
  for (auto [t, di] : sc.matches) {
    const MusicalSymbol& a = r.graph.symbols()[static_cast<std::size_t>(di)];
    EXPECT_EQ(a.attribute("courtesy") != 0, s.at(t).courtesy) << a.id.str();
    EXPECT_EQ(a.attribute("parenthesized") != 0, s.at(t).courtesy) << a.id.str();
  }
  (void)plain;
}

TEST(AccidentalRecognition, RandomPagesMeetTheQualityBar) {
  // Pages not used for tuning (the tuning used seeds 301, 302 and the
  // evaluation 1001+); thresholds well below the measured values.
  DetectionScore total;
  for (std::uint32_t seed : {501u, 502u, 503u}) {
    for (int spacing : {14, 22}) {
      const auto s = composeRandomPage(randomPage(seed, spacing, static_cast<int>(seed % 3)));
      total += score(s, recognize(s.image));
    }
  }
  EXPECT_GE(total.precision(), 0.95) << describe(total);
  EXPECT_GE(total.recall(), 0.95) << describe(total);
  EXPECT_GE(total.accuracy(), 0.95) << describe(total);
}

TEST(AccidentalRecognition, StageCanBeDisabledAndConfigured) {
  const auto s = composeRandomPage(randomPage(504));
  const PageResult page = runPhase1(s.image);
  RecognitionConfig off;
  off.accidentals = false;
  auto r = SymbolRecognizer(off).recognize(recognitionInput(page));
  ASSERT_TRUE(r);
  EXPECT_TRUE(r->graph.ofType(SymbolType::kAccidental).empty());
  RecognitionConfig strict;
  strict.accidental.min_confidence = 0.99;
  auto rs = SymbolRecognizer(strict).recognize(recognitionInput(page));
  ASSERT_TRUE(rs);
  auto rd = SymbolRecognizer().recognize(recognitionInput(page));
  ASSERT_TRUE(rd);
  EXPECT_LT(rs->graph.ofType(SymbolType::kAccidental).size(), rd->graph.ofType(SymbolType::kAccidental).size());
  RecognitionConfig invalid;
  invalid.accidental.min_width = -1;
  EXPECT_FALSE(SymbolRecognizer(invalid).recognize(recognitionInput(page)));
}

TEST(AccidentalRecognition, ClassifierOnIsolatedGlyphs) {
  // The classifier alone, on glyph masks cut from a rendered page.
  for (int style : {0, 1, 2}) {
    LabeledScoreBuilder b(pageOptions(24, 1, style));
    std::vector<int> ids;
    int x = 160;
    for (const char* t : kTypes) {
      ids.push_back(b.accidental(0, x, -4, t));  // above the staff: no line crosses it
      x += 120;
    }
    const auto s = b.finish();
    for (int id : ids) {
      const GtSymbol& gt = s.at(id);
      const cv::Rect box = gt.box & cv::Rect(0, 0, s.image.cols, s.image.rows);
      cv::Mat mask = s.image(box) < 128;
      mask.convertTo(mask, CV_8UC1, 255);
      const auto c = classifyAccidentalGlyph(mask, 24.0);
      EXPECT_EQ(std::string(toString(c.type)), gt.subtype) << "style " << style;
      EXPECT_GE(c.score, 0.5) << gt.subtype << " style " << style;
      // The other classes score lower.
      for (std::size_t k = 0; k < c.scores.size(); ++k) {
        if (kAccidentalClasses[k] != c.type) {
          EXPECT_LT(c.scores[k], c.score) << gt.subtype;
        }
      }
    }
  }
  // Empty and degenerate masks.
  EXPECT_EQ(classifyAccidentalGlyph(cv::Mat::zeros(30, 20, CV_8UC1), 20.0).type, AccidentalType::kUnknown);
  cv::Mat blob = cv::Mat::zeros(30, 30, CV_8UC1);
  cv::circle(blob, {15, 15}, 12, 255, cv::FILLED);
  EXPECT_LT(classifyAccidentalGlyph(blob, 20.0).score, 0.45);
}
