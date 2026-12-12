// Key signature recognition (step 13.1) on hand-built staves and symbol
// graphs: all 15 keys in the four clefs, ordering and position validation,
// local accidentals, changes, cancellations, courtesy and repeated
// signatures, unknown signatures and preservation of manual work.

#include <gtest/gtest.h>

#include "navasync/recognition/key/key_signature.hpp"

using namespace navasync;

namespace {

constexpr double kD = 16.0;  // interline

struct Page {
  StaffDetectionResult staves;
  SymbolGraph graph;
  int next = 0;

  /// A straight staff whose top line is at `top`.
  int staff(int system, double top, int x0 = 50, int x1 = 1500) {
    Staff s;
    s.index = static_cast<int>(staves.staves.size());
    s.system_index = system;
    for (int l = 0; l < 5; ++l) {
      StaffLine& line = s.lines[static_cast<std::size_t>(l)];
      line.points = {{static_cast<double>(x0), top + l * kD}, {static_cast<double>(x1), top + l * kD}};
      line.observed = {1, 1};
      line.thickness = 2;
      line.coverage = 1;
      line.left = x0;
      line.right = x1;
    }
    s.geometry.interline = kD;
    s.geometry.line_thickness = 2;
    s.geometry.left = x0;
    s.geometry.right = x1;
    s.bounds = cv::Rect(x0, static_cast<int>(top) - 1, x1 - x0 + 1, static_cast<int>(4 * kD) + 3);
    staves.staves.push_back(s);
    return s.index;
  }

  SymbolId add(SymbolType type, int staffIndex, const std::string& subtype, cv::Rect box,
               std::vector<std::pair<std::string, double>> attrs = {}) {
    MusicalSymbol s;
    s.id = SymbolId{type, static_cast<std::uint32_t>(next++)};
    s.type = type;
    s.subtype = subtype;
    s.staff_index = staffIndex;
    s.bounds = box;
    s.center = Point(box.x + (box.width - 1) / 2.0, box.y + (box.height - 1) / 2.0);
    s.confidence = 0.9;
    s.attributes = std::move(attrs);
    graph.add(s);
    return s.id;
  }
  double y(int st, double step) const { return staves.staves[static_cast<std::size_t>(st)].lines[0].points[0].y + step * kD / 2; }

  SymbolId clef(int st, int x, const std::string& type) {
    return add(SymbolType::kClef, st, type, cv::Rect(x, static_cast<int>(y(st, -2)), static_cast<int>(2.4 * kD),
                                                       static_cast<int>(6 * kD)));
  }
  SymbolId acc(int st, int x, double step, const std::string& type) {
    const int h = static_cast<int>(2.4 * kD);
    return add(SymbolType::kAccidental, st, type,
               cv::Rect(x, static_cast<int>(y(st, step)) - h / 2, static_cast<int>(0.8 * kD), h),
               {{"staff_step", step}, {"context", 0}});
  }
  SymbolId head(int st, int x, double step) {
    return add(SymbolType::kNotehead, st, "filled",
               cv::Rect(x, static_cast<int>(y(st, step) - kD / 2), static_cast<int>(1.2 * kD), static_cast<int>(kD)),
               {{"staff_step", step}});
  }
  SymbolId barline(int first, int last, int x, const std::string& type = "single") {
    const int top = static_cast<int>(y(first, 0)), bottom = static_cast<int>(y(last, 8));
    return add(SymbolType::kBarline, first, type, cv::Rect(x, top, type == "single" ? 2 : 8, bottom - top + 1),
               {{"first_staff", first}, {"last_staff", last}});
  }
  /// Writes a standard signature from x; returns the x after it.
  int signature(int st, int x, int fifths, KeyClef clef, std::vector<SymbolId>* ids = nullptr) {
    const bool sharp = fifths > 0;
    const auto& steps = keySignatureSteps(clef, sharp);
    for (int i = 0; i < std::abs(fifths); ++i, x += static_cast<int>(1.0 * kD)) {
      const SymbolId id = acc(st, x, steps[static_cast<std::size_t>(i)], sharp ? "sharp" : "flat");
      if (ids) ids->push_back(id);
    }
    return x;
  }
  KeySignatureResult run(const KeySignatureConfig& cfg = {}) {
    auto r = recognizeKeySignatures(graph, staves, cfg);
    EXPECT_TRUE(static_cast<bool>(r)) << r.error().describe();
    return r ? *r : KeySignatureResult{};
  }
};

const KeySignature* firstOn(const KeySignatureResult& r, int staff) {
  for (const auto& k : r.signatures) {
    if (k.staff_index == staff) return &k;
  }
  return nullptr;
}

}  // namespace

TEST(KeySignature, PatternsAndNames) {
  EXPECT_EQ(keyClefOf("bass"), KeyClef::kBass);
  EXPECT_FALSE(keyClefOf("percussion"));
  // Sharps F C G D A E B, flats in reverse order of pitch classes.
  const auto& s = keySignatureSteps(KeyClef::kTreble, true);
  const auto& f = keySignatureSteps(KeyClef::kTreble, false);
  EXPECT_EQ(s[0], 0);   // F5 top line
  EXPECT_EQ(f[0], 4);   // B4 middle line
  EXPECT_EQ(keySignatureSteps(KeyClef::kBass, true)[0], 2);   // F3 4th line
  EXPECT_EQ(keySignatureSteps(KeyClef::kTenor, true)[0], 6);  // tenor sharps written low
  EXPECT_EQ(toString(KeySignatureRole::kCourtesy), "courtesy");
  EXPECT_EQ(toString(KeySignatureStatus::kUnknown), "unknown");
  KeySignatureConfig bad;
  bad.min_score = 0.2;
  EXPECT_FALSE(bad.validate());
  bad = {};
  bad.initial_fifths = 9;
  EXPECT_FALSE(bad.validate());
}

class AllKeys : public ::testing::TestWithParam<std::tuple<std::string, int>> {};

TEST_P(AllKeys, RecognizedAfterTheClef) {
  const auto& [clefName, fifths] = GetParam();
  Page p;
  const int st = p.staff(0, 100);
  p.clef(st, 60, clefName);
  std::vector<SymbolId> ids;
  const int after = p.signature(st, 60 + static_cast<int>(3.0 * kD), fifths, *keyClefOf(clefName), &ids);
  p.head(st, after + static_cast<int>(3 * kD), 4);
  const auto r = p.run();
  const auto* k = firstOn(r, st);
  ASSERT_NE(k, nullptr);
  ASSERT_TRUE(k->fifths.has_value());
  EXPECT_EQ(*k->fifths, fifths);
  EXPECT_EQ(k->status, KeySignatureStatus::kRecognized);
  EXPECT_EQ(k->role, KeySignatureRole::kInitial);
  EXPECT_EQ(k->members, ids);
  EXPECT_EQ(k->implicit, fifths == 0);
  EXPECT_EQ(r.keyAt(st, after + 10.0), fifths);
  // Members become key-signature accidentals.
  applyKeySignatureContexts(p.graph, r);
  for (const auto& id : ids) EXPECT_EQ(p.graph.find(id)->attribute("context"), 1.0);
}

INSTANTIATE_TEST_SUITE_P(KeySignature, AllKeys,
                         ::testing::Combine(::testing::Values("treble", "bass", "alto", "tenor"),
                                            ::testing::Range(-7, 8)));

TEST(KeySignature, OrderAndPositionsAreValidated) {
  // Three sharps in the wrong order: same pitch classes → ambiguous.
  Page p;
  const int st = p.staff(0, 100);
  p.clef(st, 60, "treble");
  const auto& sh = keySignatureSteps(KeyClef::kTreble, true);
  int x = 60 + static_cast<int>(3 * kD);
  for (int i : {2, 0, 1}) {
    p.acc(st, x, sh[static_cast<std::size_t>(i)], "sharp");
    x += static_cast<int>(kD);
  }
  auto r = p.run();
  ASSERT_NE(firstOn(r, st), nullptr);
  EXPECT_EQ(firstOn(r, st)->status, KeySignatureStatus::kAmbiguous);
  EXPECT_EQ(firstOn(r, st)->fifths, 3);

  // Positions fitting no signature: unknown, no key claimed.
  Page q;
  const int s2 = q.staff(0, 100);
  q.clef(s2, 60, "treble");
  x = 60 + static_cast<int>(3 * kD);
  for (double step : {6.0, 7.0, 8.0}) {
    q.acc(s2, x, step, "sharp");
    x += static_cast<int>(kD);
  }
  r = q.run();
  ASSERT_NE(firstOn(r, s2), nullptr);
  EXPECT_EQ(firstOn(r, s2)->status, KeySignatureStatus::kUnknown);
  EXPECT_FALSE(firstOn(r, s2)->fifths.has_value());
  EXPECT_FALSE(firstOn(r, s2)->alternatives.empty());

  // Octave-displaced member (same pitch class) still fits, less well.
  Page o;
  const int s3 = o.staff(0, 100);
  o.clef(s3, 60, "treble");
  x = 60 + static_cast<int>(3 * kD);
  o.acc(s3, x, 7, "sharp");  // F4 instead of F5
  o.acc(s3, x + static_cast<int>(kD), 3, "sharp");
  o.acc(s3, x + static_cast<int>(2 * kD), -1, "sharp");
  r = o.run();
  EXPECT_EQ(firstOn(r, s3)->fifths, 3);
  EXPECT_LT(firstOn(r, s3)->score, 1.0);
}

TEST(KeySignature, LocalAccidentalsAreNotMembers) {
  Page p;
  const int st = p.staff(0, 100);
  p.clef(st, 60, "treble");
  int x = p.signature(st, 60 + static_cast<int>(3 * kD), 1, KeyClef::kTreble);
  // A sharp right before a notehead at its height: local.
  const SymbolId local = p.acc(st, x, 5, "sharp");
  p.head(st, x + static_cast<int>(1.0 * kD), 5);
  // A lone sharp after a plain barline is local too.
  p.barline(st, st, 600);
  const SymbolId lone = p.acc(st, 610, 3, "sharp");
  p.head(st, 640, 3);
  const auto r = p.run();
  ASSERT_EQ(r.signatures.size(), 1u);
  EXPECT_EQ(r.signatures[0].fifths, 1);
  const std::set<SymbolId> in(r.signature_accidentals.begin(), r.signature_accidentals.end());
  EXPECT_FALSE(in.count(local));
  EXPECT_FALSE(in.count(lone));
  EXPECT_EQ(r.keyAt(st, 700), 1);
}

TEST(KeySignature, ChangesCancellationsCourtesyAndRepeats) {
  Page p;
  // System 1: three sharps; mid-staff, after a double barline, naturals
  // cancel them and two flats follow; at the system end, a courtesy change
  // to one flat.
  const int a = p.staff(0, 100);
  p.clef(a, 60, "treble");
  int x = p.signature(a, 60 + static_cast<int>(3 * kD), 3, KeyClef::kTreble);
  p.head(a, x + 40, 4);
  p.head(a, 400, 4);
  p.barline(a, a, 500, "double");
  const auto& sh = keySignatureSteps(KeyClef::kTreble, true);
  x = 520;
  std::vector<SymbolId> naturals;
  for (int i = 0; i < 3; ++i, x += static_cast<int>(kD)) naturals.push_back(p.acc(a, x, sh[static_cast<std::size_t>(i)], "natural"));
  x = p.signature(a, x, -2, KeyClef::kTreble);
  p.head(a, x + 50, 4);
  p.head(a, 1000, 4);
  // Same key written again after another double barline: repeated.
  p.barline(a, a, 1100, "double");
  x = p.signature(a, 1120, -2, KeyClef::kTreble);
  p.head(a, x + 50, 4);
  p.barline(a, a, 1400, "double");
  // Courtesy: one flat after the last notes (two naturals? no: fewer flats
  // need no naturals in this test).
  p.signature(a, 1420, -1, KeyClef::kTreble);
  // System 2: the announced key, then naturals only (to C) mid-staff.
  const int b = p.staff(1, 300);
  p.clef(b, 60, "treble");
  x = p.signature(b, 60 + static_cast<int>(3 * kD), -1, KeyClef::kTreble);
  p.head(b, x + 50, 4);
  p.barline(b, b, 600, "double");
  p.acc(b, 620, keySignatureSteps(KeyClef::kTreble, false)[0], "natural");
  p.head(b, 700, 2);
  const auto r = p.run();

  std::vector<const KeySignature*> sa, sb;
  for (const auto& k : r.signatures) (k.staff_index == a ? sa : sb).push_back(&k);
  ASSERT_EQ(sa.size(), 4u);
  EXPECT_EQ(sa[0]->role, KeySignatureRole::kInitial);
  EXPECT_EQ(sa[0]->fifths, 3);
  EXPECT_EQ(sa[1]->role, KeySignatureRole::kChange);
  EXPECT_EQ(sa[1]->fifths, -2);
  EXPECT_EQ(sa[1]->cancelled, 3);
  EXPECT_EQ(sa[1]->cancellations, naturals);
  EXPECT_EQ(sa[1]->status, KeySignatureStatus::kRecognized);
  EXPECT_EQ(sa[2]->role, KeySignatureRole::kRepeated);
  EXPECT_EQ(sa[3]->role, KeySignatureRole::kCourtesy);
  EXPECT_EQ(sa[3]->fifths, -1);
  // The courtesy does not change the key on its own system.
  EXPECT_EQ(r.keyAt(a, 300), 3);
  EXPECT_EQ(r.keyAt(a, 1450), -2);
  ASSERT_EQ(sb.size(), 2u);
  EXPECT_EQ(sb[0]->role, KeySignatureRole::kChange);
  EXPECT_EQ(sb[0]->fifths, -1);
  EXPECT_TRUE(sb[0]->warnings.empty());
  EXPECT_EQ(sb[1]->role, KeySignatureRole::kChange);
  EXPECT_EQ(sb[1]->fifths, 0);
  EXPECT_EQ(sb[1]->cancelled, 1);
  EXPECT_EQ(r.keyAt(b, 100), -1);
  EXPECT_EQ(r.keyAt(b, 800), 0);
}

TEST(KeySignature, RestatementAndMissingSignatures) {
  Page p;
  const int a = p.staff(0, 100);
  p.clef(a, 60, "bass");
  int x = p.signature(a, 60 + static_cast<int>(3 * kD), 4, KeyClef::kBass);
  p.head(a, x + 50, 4);
  const int b = p.staff(1, 300);
  p.clef(b, 60, "bass");
  x = p.signature(b, 60 + static_cast<int>(3 * kD), 4, KeyClef::kBass);
  p.head(b, x + 50, 4);
  // System 3 forgets the signature: the key is carried over, with a warning.
  const int c = p.staff(2, 500);
  p.clef(c, 60, "bass");
  p.head(c, 200, 4);
  const auto r = p.run();
  ASSERT_NE(firstOn(r, b), nullptr);
  EXPECT_EQ(firstOn(r, b)->role, KeySignatureRole::kRestatement);
  EXPECT_EQ(r.keyAt(c, 300), 4);
  bool warned = false;
  for (const auto& w : r.warnings) warned = warned || w.find("carried over") != std::string::npos;
  EXPECT_TRUE(warned);
}

TEST(KeySignature, GrandStaffAndClefCarry) {
  // Treble + bass staves of one system; the second system has no clefs
  // recognised: the clefs of the same staff slots are carried.
  Page p;
  const int t = p.staff(0, 100), bs = p.staff(0, 200);
  p.clef(t, 60, "treble");
  p.clef(bs, 60, "bass");
  p.signature(t, 60 + static_cast<int>(3 * kD), -3, KeyClef::kTreble);
  p.signature(bs, 60 + static_cast<int>(3 * kD), -3, KeyClef::kBass);
  const int t2 = p.staff(1, 400), b2 = p.staff(1, 500);
  p.signature(t2, 60 + static_cast<int>(1 * kD), -3, KeyClef::kTreble);
  p.signature(b2, 60 + static_cast<int>(1 * kD), -3, KeyClef::kBass);
  const auto r = p.run();
  for (int s : {t, bs, t2, b2}) {
    ASSERT_NE(firstOn(r, s), nullptr) << s;
    EXPECT_EQ(firstOn(r, s)->fifths, -3) << s;
    EXPECT_EQ(firstOn(r, s)->status, KeySignatureStatus::kRecognized) << s;
  }
  EXPECT_EQ(firstOn(r, b2)->clef, "bass");
  EXPECT_EQ(firstOn(r, b2)->role, KeySignatureRole::kRestatement);
  EXPECT_TRUE(r.warnings.empty());
}

TEST(KeySignature, ManualWorkIsPreserved) {
  Page p;
  const int st = p.staff(0, 100);
  p.clef(st, 60, "treble");
  std::vector<SymbolId> ids;
  p.signature(st, 60 + static_cast<int>(3 * kD), 2, KeyClef::kTreble, &ids);
  // The user linked the second sharp to a notehead (manual): it stays local
  // and ends the signature.
  const SymbolId h = p.head(st, 400, 3);
  p.graph.relate({ids[1], h, RelationshipKind::kAccidentalNotehead, 1.0, false, true});
  // An accidental the user verified as local keeps its context, and the
  // step-11 key-signature guess of a stray accidental is withdrawn.
  const SymbolId verified = p.acc(st, 800, 0, "flat");
  {
    MusicalSymbol v = *p.graph.find(verified);
    v.verified = true;
    p.graph.replace(v);
  }
  const SymbolId stray = p.acc(st, 1000, 0, "flat");
  {
    MusicalSymbol v = *p.graph.find(stray);
    v.attributes = {{"staff_step", 0}, {"context", 1}};
    p.graph.replace(v);
  }
  // An automatic link from a member to a notehead is removed.
  const SymbolId h2 = p.head(st, 300, 0);
  p.graph.relate({ids[0], h2, RelationshipKind::kAccidentalNotehead, 0.5, false, false});
  const auto r = p.run();
  ASSERT_NE(firstOn(r, st), nullptr);
  EXPECT_EQ(firstOn(r, st)->fifths, 1);
  applyKeySignatureContexts(p.graph, r);
  EXPECT_EQ(p.graph.find(ids[0])->attribute("context"), 1.0);
  EXPECT_EQ(p.graph.find(ids[1])->attribute("context"), 0.0);
  EXPECT_TRUE(p.graph.hasRelationship(ids[1], h, RelationshipKind::kAccidentalNotehead));
  EXPECT_FALSE(p.graph.hasRelationship(ids[0], h2, RelationshipKind::kAccidentalNotehead));
  EXPECT_EQ(p.graph.find(verified)->attribute("context"), 0.0);
  EXPECT_EQ(p.graph.find(stray)->attribute("context"), 2.0);
}

TEST(KeySignature, NoStavesAndUnknownClef) {
  Page empty;
  auto r = empty.run();
  EXPECT_TRUE(r.signatures.empty());
  EXPECT_FALSE(r.warnings.empty());
  // No clef: treble positions assumed, flagged ambiguous.
  Page p;
  const int st = p.staff(0, 100);
  p.signature(st, 60 + static_cast<int>(1 * kD), 2, KeyClef::kTreble);
  r = p.run();
  ASSERT_NE(firstOn(r, st), nullptr);
  EXPECT_EQ(firstOn(r, st)->fifths, 2);
  EXPECT_EQ(firstOn(r, st)->status, KeySignatureStatus::kAmbiguous);
  EXPECT_FALSE(firstOn(r, st)->warnings.empty());
}
