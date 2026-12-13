#include <gtest/gtest.h>

#include "navasync/io/json_reader.hpp"
#include "navasync/recognition/context/musical_context.hpp"

using namespace navasync;

namespace {

struct Fixture {
  StaffDetectionResult staves;
  MeasureStructure measures;
  SymbolRecognitionResult recognition;

  explicit Fixture(std::size_t page = 0) {
    measures.page_index = page;
    recognition.page_index = page;
  }
  int staff(int system, int y) {
    Staff s;
    s.index = static_cast<int>(staves.staves.size());
    s.system_index = system;
    s.bounds = {0, y, 500, 80};
    s.geometry.left = 0;
    s.geometry.right = 500;
    s.geometry.interline = 20;
    staves.staves.push_back(s);
    return s.index;
  }
  void system(int index, std::vector<int> staff_ids, int count = 2, bool uncertain = false) {
    SystemMeasures sys;
    sys.system_index = index;
    sys.staves = staff_ids;
    sys.grouping_uncertain = uncertain;
    for (int i = 0; i < count; ++i) {
      Measure m;
      m.id = "MP" + std::to_string(measures.page_index + 1) + "S" + std::to_string(index + 1) + "M" + std::to_string(i + 1);
      m.page_index = measures.page_index;
      m.system_index = index;
      m.system_slot = static_cast<int>(measures.systems.size());
      m.logical_index = static_cast<int>(measures.measures.size()) + 1;
      m.staves = staff_ids;
      m.left.left = i * 200;
      m.left.right = i * 200;
      m.right.left = (i + 1) * 200;
      m.right.right = (i + 1) * 200;
      sys.measures.push_back(measures.measures.size());
      measures.measures.push_back(m);
    }
    measures.systems.push_back(sys);
  }
  SymbolId clef(int staff_id, int x, std::string type, bool manual = false) {
    MusicalSymbol s;
    s.id = {SymbolType::kClef, static_cast<std::uint32_t>(recognition.graph.symbols().size() + 1)};
    s.type = SymbolType::kClef;
    s.staff_index = staff_id;
    s.page_index = measures.page_index;
    s.subtype = std::move(type);
    s.bounds = {x, staves.staves[static_cast<std::size_t>(staff_id)].bounds.y, 8, 70};
    if (manual) { s.origin = SymbolOrigin::kManual; s.verified = true; }
    recognition.graph.add(s);
    return s.id;
  }
  KeySignature& key(int staff_id, int system_id, int x, std::optional<int> fifths,
                    KeySignatureRole role = KeySignatureRole::kInitial) {
    KeySignature k;
    k.id = "K" + std::to_string(recognition.key_signatures.signatures.size() + 1);
    k.staff_index = staff_id;
    k.system_index = system_id;
    k.x_left = x;
    k.x_right = x + 10;
    k.fifths = fifths;
    k.role = role;
    recognition.key_signatures.signatures.push_back(k);
    return recognition.key_signatures.signatures.back();
  }
  TimeSignature& time(int staff_id, int system_id, int x, std::optional<Meter> meter,
                      TimeSignatureRole role = TimeSignatureRole::kInitial,
                      TimeSignatureDisplay display = TimeSignatureDisplay::kNumeric) {
    TimeSignature t;
    t.id = "T" + std::to_string(recognition.time_signatures.signatures.size() + 1);
    t.staff_index = staff_id;
    t.system_index = system_id;
    t.bounds = {x, staves.staves[static_cast<std::size_t>(staff_id)].bounds.y, 12, 70};
    t.meter = meter;
    t.status = TimeSignatureStatus::kRecognized;
    t.role = role;
    t.display = display;
    recognition.time_signatures.signatures.push_back(t);
    return recognition.time_signatures.signatures.back();
  }
  MusicalContextPage input() const { return {&staves, &measures, &recognition}; }
  MusicalContextResolutionResult resolve() const {
    auto r = MusicalContextResolver().resolve({input()});
    EXPECT_TRUE(r) << (r ? "" : r.error().describe());
    return r ? *r : MusicalContextResolutionResult{};
  }
};

const MusicalContext* at(const MusicalContextResolutionResult& r, const Fixture& f, int staff, int measure, double x) {
  return r.contextAt(f.measures.page_index, staff, f.measures.measures[static_cast<std::size_t>(measure)].id, x);
}

}  // namespace

TEST(MusicalContext, InitialAndInheritedAcrossMeasures) {
  Fixture f;
  f.staff(0, 10);
  f.system(0, {0}, 3);
  f.clef(0, 2, "treble");
  f.key(0, 0, 20, 2);
  f.time(0, 0, 40, Meter{4, 4});
  auto r = f.resolve();
  ASSERT_NE(at(r, f, 0, 0, 100), nullptr);
  EXPECT_EQ(at(r, f, 0, 0, 100)->clef, "treble");
  EXPECT_EQ(at(r, f, 0, 0, 100)->fifths, 2);
  EXPECT_EQ(at(r, f, 0, 0, 100)->meter, (Meter{4, 4}));
  EXPECT_EQ(at(r, f, 0, 1, 250)->status, ContextStatus::kInherited);
  EXPECT_EQ(at(r, f, 0, 2, 450)->fifths, 2);
  EXPECT_EQ(at(r, f, 0, 2, 450)->meter, (Meter{4, 4}));
}

TEST(MusicalContext, ChangesAndClefWithinMeasure) {
  Fixture f;
  f.staff(0, 10);
  f.system(0, {0}, 2);
  f.clef(0, 2, "treble");
  f.key(0, 0, 20, 2);
  f.time(0, 0, 40, Meter{4, 4});
  f.clef(0, 150, "bass");
  f.key(0, 0, 220, -1, KeySignatureRole::kChange);
  f.time(0, 0, 240, Meter{6, 8}, TimeSignatureRole::kChange);
  auto r = f.resolve();
  EXPECT_EQ(at(r, f, 0, 0, 100)->clef, "treble");
  EXPECT_EQ(at(r, f, 0, 0, 180)->clef, "bass");
  EXPECT_EQ(at(r, f, 0, 1, 210)->fifths, 2);
  EXPECT_EQ(at(r, f, 0, 1, 300)->fifths, -1);
  EXPECT_EQ(at(r, f, 0, 1, 300)->meter, (Meter{6, 8}));
}

TEST(MusicalContext, AcrossSystemsAndPages) {
  Fixture a(0), b(1);
  a.staff(0, 10); a.system(0, {0}, 1);
  a.staff(1, 10); a.system(1, {1}, 1);
  a.clef(0, 2, "treble"); a.key(0, 0, 20, 2); a.time(0, 0, 40, Meter{4, 4});
  b.staff(0, 10); b.system(0, {0}, 1);
  auto result = MusicalContextResolver().resolve({b.input(), a.input()});
  ASSERT_TRUE(result);
  EXPECT_EQ(at(*result, a, 1, 1, 100)->fifths, 2);
  EXPECT_EQ(at(*result, a, 1, 1, 100)->status, ContextStatus::kInherited);
  EXPECT_EQ(at(*result, b, 0, 0, 100)->clef, "treble");
  EXPECT_EQ(at(*result, b, 0, 0, 100)->meter, (Meter{4, 4}));
  EXPECT_EQ(at(*result, b, 0, 0, 100)->status, ContextStatus::kInherited);
  EXPECT_EQ(at(*result, b, 0, 0, 100)->key_source, "P1:K1");
  EXPECT_EQ(at(*result, b, 0, 0, 100)->time_source, "P1:T1");
  EXPECT_EQ(at(*result, b, 0, 0, 100)->clef_source, "P1:C1");
}

TEST(MusicalContext, RepeatsAndCourtesyDoNotChangeEarly) {
  Fixture f;
  f.staff(0, 10); f.system(0, {0}, 2);
  f.staff(1, 10); f.system(1, {1}, 1);
  f.clef(0, 2, "treble"); f.key(0, 0, 20, 2); f.time(0, 0, 40, Meter{4, 4});
  f.key(0, 0, 220, 2, KeySignatureRole::kRepeated);
  f.time(0, 0, 230, Meter{4, 4}, TimeSignatureRole::kRepeated);
  f.key(0, 0, 380, -1, KeySignatureRole::kCourtesy);
  f.time(0, 0, 385, Meter{6, 8}, TimeSignatureRole::kCourtesy);
  auto r = f.resolve();
  EXPECT_EQ(at(r, f, 0, 1, 395)->fifths, 2);
  EXPECT_EQ(at(r, f, 0, 1, 395)->meter, (Meter{4, 4}));
  EXPECT_EQ(at(r, f, 1, 2, 50)->fifths, -1);
  EXPECT_EQ(at(r, f, 1, 2, 50)->meter, (Meter{6, 8}));
  int applied_repeats = 0;
  for (const auto& c : r.changes) if (c.role == "repeated" && c.applied) ++applied_repeats;
  EXPECT_EQ(applied_repeats, 0);
}

TEST(MusicalContext, ZeroVsUnknownAndCancellation) {
  Fixture f;
  f.staff(0, 10); f.system(0, {0}, 2);
  f.clef(0, 2, "treble");
  auto& implicit = f.key(0, 0, 20, 0); implicit.implicit = true;
  auto r = f.resolve();
  EXPECT_FALSE(at(r, f, 0, 0, 100)->fifths);
  auto& zero = f.key(0, 0, 220, 0, KeySignatureRole::kChange);
  zero.cancelled = 2;
  r = f.resolve();
  EXPECT_EQ(at(r, f, 0, 1, 300)->fifths, 0);
  EXPECT_EQ(at(r, f, 0, 1, 300)->status, ContextStatus::kPartial);
  zero.status = KeySignatureStatus::kUnknown;
  r = f.resolve();
  EXPECT_FALSE(at(r, f, 0, 1, 300)->fifths);
}

TEST(MusicalContext, GrandStaffSharingAndConflict) {
  Fixture f;
  f.staff(0, 10); f.staff(0, 160); f.system(0, {0, 1}, 1);
  f.clef(0, 2, "treble"); f.clef(1, 2, "bass");
  f.key(0, 0, 20, 2); f.time(0, 0, 40, Meter{4, 4});
  auto r = f.resolve();
  EXPECT_EQ(at(r, f, 1, 0, 100)->clef, "bass");
  EXPECT_EQ(at(r, f, 1, 0, 100)->fifths, 2);
  EXPECT_EQ(at(r, f, 1, 0, 100)->meter, (Meter{4, 4}));
  // Field-level status: the clef was read on the staff, key and time were
  // inferred from the grouped staff.
  EXPECT_EQ(at(r, f, 1, 0, 100)->clef_status, ContextStatus::kResolved);
  EXPECT_EQ(at(r, f, 1, 0, 100)->key_status, ContextStatus::kPartial);
  EXPECT_EQ(at(r, f, 1, 0, 100)->time_status, ContextStatus::kPartial);
  EXPECT_EQ(at(r, f, 0, 0, 100)->key_status, ContextStatus::kResolved);
  f.key(1, 0, 20, -1).user_confirmed = true;
  r = f.resolve();
  EXPECT_EQ(at(r, f, 0, 0, 100)->status, ContextStatus::kConflicting);
  EXPECT_EQ(at(r, f, 1, 0, 100)->fifths, -1);
  // Only the key is in conflict: the clefs stay resolved.
  for (int staff : {0, 1}) {
    EXPECT_EQ(at(r, f, staff, 0, 100)->key_status, ContextStatus::kConflicting);
    EXPECT_EQ(at(r, f, staff, 0, 100)->clef_status, ContextStatus::kResolved);
  }
  // Exported per field.
  const std::string json = musicalContextToJson(r);
  EXPECT_NE(json.find("\"field_status\""), std::string::npos);
  EXPECT_NE(json.find("\"key\": \"conflicting\""), std::string::npos);
}

TEST(MusicalContext, UncertainGroupingDoesNotShare) {
  Fixture f;
  f.staff(0, 10); f.staff(0, 160); f.system(0, {0, 1}, 1, true);
  f.key(0, 0, 20, 2);
  auto r = f.resolve();
  EXPECT_FALSE(at(r, f, 1, 0, 100)->fifths);
}

TEST(MusicalContext, ExplicitUnknownIsNotOverriddenByOtherStaff) {
  Fixture f;
  f.staff(0, 10); f.staff(0, 160); f.system(0, {0, 1}, 1);
  f.key(0, 0, 20, 2);
  auto& unknown = f.key(1, 0, 20, std::nullopt);
  unknown.status = KeySignatureStatus::kUnknown;
  auto r = f.resolve();
  EXPECT_FALSE(at(r, f, 1, 0, 100)->fifths);
  EXPECT_FALSE(at(r, f, 1, 0, 100)->key_source.empty());
}

TEST(MusicalContext, UnsupportedTimeAndUnknownClefRemainUnresolved) {
  Fixture f;
  f.staff(0, 10); f.staff(0, 160); f.system(0, {0, 1}, 1, true);
  f.clef(0, 2, "tenor"); f.clef(1, 2, "unknown");
  f.time(0, 0, 40, Meter{2, 2}, TimeSignatureRole::kInitial, TimeSignatureDisplay::kCut);
  auto& unsupported = f.time(1, 0, 40, std::nullopt);
  unsupported.status = TimeSignatureStatus::kUnknown;
  auto r = f.resolve();
  EXPECT_EQ(at(r, f, 0, 0, 100)->clef, "tenor");
  EXPECT_EQ(at(r, f, 0, 0, 100)->display, TimeSignatureDisplay::kCut);
  EXPECT_FALSE(at(r, f, 1, 0, 100)->clef);
  EXPECT_FALSE(at(r, f, 1, 0, 100)->meter);
  EXPECT_FALSE(at(r, f, 1, 0, 100)->time_source.empty());
}

TEST(MusicalContext, CourtesyConflictKeepsExplicitRestatement) {
  Fixture f;
  f.staff(0, 10); f.system(0, {0}, 1);
  f.staff(1, 10); f.system(1, {1}, 1);
  f.key(0, 0, 20, 2);
  f.key(0, 0, 180, -1, KeySignatureRole::kCourtesy);
  f.key(1, 1, 20, 3, KeySignatureRole::kChange).user_confirmed = true;
  auto r = f.resolve();
  EXPECT_EQ(at(r, f, 1, 1, 100)->fifths, 3);
  EXPECT_EQ(at(r, f, 1, 1, 100)->status, ContextStatus::kConflicting);
}

TEST(MusicalContext, RecalculationAndManualPreservation) {
  Fixture f;
  f.staff(0, 10); f.system(0, {0}, 1);
  const auto id = f.clef(0, 2, "alto", true);
  f.key(0, 0, 20, 2).user_confirmed = true;
  auto r = f.resolve();
  EXPECT_EQ(at(r, f, 0, 0, 100)->clef, "alto");
  EXPECT_EQ(at(r, f, 0, 0, 100)->clef_provenance, "manual");
  EXPECT_TRUE(f.recognition.graph.find(id)->verified);
  f.key(0, 0, 220, -1, KeySignatureRole::kChange);
  f.measures.measures[0].right.left = f.measures.measures[0].right.right = 400;
  r = f.resolve();
  EXPECT_EQ(at(r, f, 0, 0, 300)->fifths, -1);
  EXPECT_EQ(f.recognition.key_signatures.signatures.front().fifths, 2);
}

TEST(MusicalContext, DanglingReferencesAndInvalidInput) {
  Fixture f;
  f.staff(0, 10); f.system(0, {0}, 1);
  f.key(0, 0, 20, 2).members.push_back({SymbolType::kAccidental, 999});
  auto r = f.resolve();
  EXPECT_EQ(at(r, f, 0, 0, 100)->status, ContextStatus::kConflicting);
  auto bad = MusicalContextResolver().resolve({{nullptr, &f.measures, &f.recognition}});
  EXPECT_FALSE(bad);
  f.key(42, 0, 20, 1);
  r = f.resolve();
  bool warned = false;
  for (const auto& warning : r.warnings) warned |= warning.find("invalid staff reference") != std::string::npos;
  EXPECT_TRUE(warned);
}

TEST(MusicalContext, JsonExportsAreValidAndRetainDisplay) {
  Fixture f;
  f.staff(0, 10); f.system(0, {0}, 1);
  f.clef(0, 2, "treble"); f.key(0, 0, 20, 2);
  f.time(0, 0, 40, Meter{4, 4}, TimeSignatureRole::kInitial, TimeSignatureDisplay::kCommon);
  auto r = f.resolve();
  auto key = parseJson(recognizedKeySignaturesToJson(f.input()));
  auto time = parseJson(recognizedTimeSignaturesToJson(f.input()));
  auto context = parseJson(musicalContextToJson(r));
  auto report = parseJson(signatureRecognitionReportToJson(f.input(), r));
  ASSERT_TRUE(key); ASSERT_TRUE(time); ASSERT_TRUE(context); ASSERT_TRUE(report);
  EXPECT_EQ((*key)["signatures"].items().size(), 1u);
  EXPECT_EQ((*time)["signatures"].items().size(), 1u);
  EXPECT_TRUE((*key)["signatures"].items()[0]["bounds"].isObject());
  EXPECT_TRUE((*time)["signatures"].items()[0]["original_bounds"].isObject());
  EXPECT_EQ((*time)["signatures"].items()[0]["time_signature"]["display_type"].asString(), "common");
  EXPECT_EQ((*context)["contexts"].items()[0]["key_signature"]["alterations"]["F"].asInt(), 1);
  EXPECT_TRUE((*context)["contexts"].items()[0]["key_signature"]["mode"].isNull());
}

// Step 13 stabilisation: an implicit zero fills an unknown key as an
// uncertain zero only when the clef was read and nothing on the page
// contradicts it; it never replaces an established key.
TEST(MusicalContext, ImplicitZeroCorroboratedByThePage) {
  {
    Fixture f;
    f.staff(0, 10); f.system(0, {0}, 2);
    f.clef(0, 2, "treble");
    auto& k = f.key(0, 0, 20, 0); k.implicit = true; k.clef = "treble";
    auto r = f.resolve();
    ASSERT_NE(at(r, f, 0, 1, 300), nullptr);
    EXPECT_EQ(at(r, f, 0, 1, 300)->fifths, 0);
    EXPECT_EQ(at(r, f, 0, 1, 300)->status, ContextStatus::kAmbiguous);
    EXPECT_EQ(at(r, f, 0, 1, 300)->key_source, "P1:K1");
  }
  {
    // A written key with accidentals elsewhere on the page: no corroboration.
    Fixture f;
    f.staff(0, 10); f.staff(0, 110); f.system(0, {0, 1}, 1);
    f.clef(0, 2, "treble"); f.clef(1, 2, "bass");
    auto& k = f.key(0, 0, 20, 0); k.implicit = true; k.clef = "treble";
    auto& w = f.key(1, 0, 20, -2); w.members = {};
    auto r = f.resolve();
    EXPECT_NE(at(r, f, 0, 0, 100)->fifths, std::optional<int>(0));
  }
  {
    // Page 2 shows no accidentals but page 1 established two sharps.
    Fixture a(0), b(1);
    a.staff(0, 10); a.system(0, {0}, 1);
    a.clef(0, 2, "treble"); a.key(0, 0, 20, 2);
    b.staff(0, 10); b.system(0, {0}, 1);
    b.clef(0, 2, "treble");
    auto& k = b.key(0, 0, 20, 0); k.implicit = true; k.clef = "treble";
    auto r = MusicalContextResolver().resolve({a.input(), b.input()});
    ASSERT_TRUE(r);
    EXPECT_EQ(at(*r, b, 0, 0, 100)->fifths, 2);
    EXPECT_EQ(at(*r, b, 0, 0, 100)->key_source, "P1:K1");
  }
}

// --- manual signature corrections (step 13.4.3) ------------------------------

#include "navasync/recognition/context/signature_corrections.hpp"

namespace {
MusicalSymbol correction(SymbolType type, std::uint32_t n, int staff, BoundingBox box,
                         std::vector<std::pair<std::string, double>> attributes, std::string subtype = "") {
  MusicalSymbol s;
  s.id = {type, 100000 + n};
  s.type = type;
  s.staff_index = staff;
  s.bounds = box;
  s.center = Point(box.x + box.width / 2.0, box.y + box.height / 2.0);
  s.origin = SymbolOrigin::kManual;
  s.subtype = std::move(subtype);
  s.attributes = std::move(attributes);
  return s;
}
}  // namespace

TEST(SignatureCorrections, ValidationOfValues) {
  const BoundingBox b{10, 0, 10, 80};
  EXPECT_TRUE(checkSignatureCorrection(correction(SymbolType::kKeySignature, 1, 0, b, {{"fifths", -7}})).error.empty());
  EXPECT_FALSE(checkSignatureCorrection(correction(SymbolType::kKeySignature, 1, 0, b, {{"fifths", 8}})).error.empty());
  EXPECT_FALSE(checkSignatureCorrection(correction(SymbolType::kKeySignature, 1, 0, b, {{"fifths", 1.5}})).error.empty());
  EXPECT_FALSE(checkSignatureCorrection(correction(SymbolType::kKeySignature, 1, 0, b, {})).error.empty());
  EXPECT_TRUE(checkSignatureCorrection(correction(SymbolType::kKeySignature, 1, 0, b, {{"unknown", 1}})).error.empty());
  EXPECT_FALSE(checkSignatureCorrection(correction(SymbolType::kKeySignature, 1, -1, b, {{"fifths", 0}})).error.empty());
  auto time = [&](std::vector<std::pair<std::string, double>> a, std::string display = "numeric") {
    return checkSignatureCorrection(correction(SymbolType::kTimeSignature, 2, 0, b, std::move(a), std::move(display)));
  };
  EXPECT_TRUE(time({{"numerator", 6}, {"denominator", 8}}).error.empty());
  EXPECT_TRUE(time({{"numerator", 6}, {"denominator", 8}}).warning.empty());
  EXPECT_FALSE(time({{"numerator", 0}, {"denominator", 4}}).error.empty());
  EXPECT_FALSE(time({{"numerator", 3}}).error.empty());
  EXPECT_FALSE(time({{"numerator", 3}, {"denominator", 4}}, "weird").error.empty());
  EXPECT_TRUE(time({}, "common").error.empty());
  EXPECT_TRUE(time({}, "cut").error.empty());
  EXPECT_TRUE(time({{"unknown", 1}}).error.empty());
  const auto odd = time({{"numerator", 5}, {"denominator", 3}});
  EXPECT_TRUE(odd.error.empty());
  EXPECT_FALSE(odd.warning.empty());
}

TEST(SignatureCorrections, OverrideDeleteAddAndContext) {
  Fixture f;
  const int s0 = f.staff(0, 0);
  f.system(0, {s0}, 3);
  f.clef(s0, 2, "treble");
  f.key(s0, 0, 20, 2);
  f.time(s0, 0, 40, Meter{4, 4});
  f.time(s0, 0, 410, Meter{3, 4}, TimeSignatureRole::kChange);  // misread change in measure 3

  // Value correction of the key (geometric match, whatever its id), deletion
  // of the false time change, and a 6/8 added in measure 2.
  f.recognition.graph.add(correction(SymbolType::kKeySignature, 1, s0, {18, 0, 14, 80}, {{"fifths", -3}}));
  f.recognition.graph.add(correction(SymbolType::kTimeSignature, 2, s0, {405, 0, 20, 80}, {{"deleted", 1}}));
  f.recognition.graph.add(
      correction(SymbolType::kTimeSignature, 3, s0, {210, 0, 12, 80}, {{"numerator", 6}, {"denominator", 8}}, "numeric"));
  applySignatureCorrections(f.recognition, f.staves);
  applySignatureCorrections(f.recognition, f.staves);  // idempotent

  const auto& keys = f.recognition.key_signatures.signatures;
  ASSERT_EQ(keys.size(), 1u);
  EXPECT_EQ(keys[0].id, "K100001");
  EXPECT_EQ(keys[0].fifths, -3);
  EXPECT_EQ(keys[0].provenance, "manual");
  EXPECT_EQ(keys[0].role, KeySignatureRole::kInitial);
  ASSERT_EQ(keys[0].replaces.size(), 1u);
  EXPECT_EQ(keys[0].replaces[0], "K1");
  const auto& times = f.recognition.time_signatures.signatures;
  ASSERT_EQ(times.size(), 2u);
  EXPECT_EQ(times[0].id, "T1");
  EXPECT_EQ(times[1].id, "T100003");
  EXPECT_EQ(times[1].role, TimeSignatureRole::kChange);
  ASSERT_EQ(f.recognition.time_signatures.deleted.size(), 1u);
  EXPECT_EQ(f.recognition.time_signatures.deleted[0].replaces, std::vector<std::string>{"T2"});

  const auto r = f.resolve();
  const auto* m1 = at(r, f, s0, 0, 100);
  ASSERT_NE(m1, nullptr);
  EXPECT_EQ(m1->fifths, -3);
  EXPECT_EQ(m1->key_provenance, "manual");
  const auto* m2 = at(r, f, s0, 1, 300);
  ASSERT_NE(m2, nullptr);
  EXPECT_EQ(m2->meter, (Meter{6, 8}));
  EXPECT_EQ(m2->time_provenance, "manual");
  const auto* m3 = at(r, f, s0, 2, 450);
  ASSERT_NE(m3, nullptr);
  EXPECT_EQ(m3->meter, (Meter{6, 8}));  // the deleted 3/4 no longer applies
}

TEST(SignatureCorrections, VerificationUnknownUnsupportedAndEffectivePosition) {
  Fixture f;
  const int s0 = f.staff(0, 0);
  f.system(0, {s0}, 2);
  f.clef(s0, 2, "treble");
  f.key(s0, 0, 20, 1);
  f.time(s0, 0, 40, Meter{4, 4});
  auto verified = correction(SymbolType::kKeySignature, 1, s0, {18, 0, 14, 80}, {{"fifths", 1}, {"verification", 1}});
  verified.verified = true;
  f.recognition.graph.add(verified);
  // The user's value is not a supported meter: kept as entered, no meter.
  f.recognition.graph.add(
      correction(SymbolType::kTimeSignature, 2, s0, {38, 0, 16, 80}, {{"numerator", 5}, {"denominator", 3}}, "numeric"));
  // A key change written at the end of measure 1 but effective in measure 2.
  f.recognition.graph.add(
      correction(SymbolType::kKeySignature, 3, s0, {180, 0, 14, 80}, {{"fifths", 2}, {"effective_x", 201}}));
  applySignatureCorrections(f.recognition, f.staves);
  const auto& keys = f.recognition.key_signatures.signatures;
  ASSERT_EQ(keys.size(), 2u);
  EXPECT_EQ(keys[0].provenance, "verified");
  EXPECT_TRUE(keys[0].user_confirmed);
  EXPECT_EQ(keys[1].role, KeySignatureRole::kChange);
  const auto& t = f.recognition.time_signatures.signatures.at(0);
  EXPECT_FALSE(t.meter.has_value());
  ASSERT_TRUE(t.unsupported.has_value());
  EXPECT_EQ(*t.unsupported, (Meter{5, 3}));
  EXPECT_EQ(t.status, TimeSignatureStatus::kUnknown);

  const auto r = f.resolve();
  const auto* m1 = at(r, f, s0, 0, 190);
  ASSERT_NE(m1, nullptr);
  EXPECT_EQ(m1->fifths, 1);  // the change is not effective yet
  EXPECT_EQ(m1->key_provenance, "verified");
  EXPECT_FALSE(m1->meter.has_value());  // never defaulted to 4/4
  const auto* m2 = at(r, f, s0, 1, 300);
  ASSERT_NE(m2, nullptr);
  EXPECT_EQ(m2->fifths, 2);

  // An unknown correction keeps the place unknown (not the automatic value).
  Fixture g;
  const int t0 = g.staff(0, 0);
  g.system(0, {t0}, 1);
  g.clef(t0, 2, "treble");
  g.key(t0, 0, 20, 4);
  g.recognition.graph.add(correction(SymbolType::kKeySignature, 1, t0, {18, 0, 14, 80}, {{"unknown", 1}}));
  applySignatureCorrections(g.recognition, g.staves);
  ASSERT_EQ(g.recognition.key_signatures.signatures.size(), 1u);
  EXPECT_FALSE(g.recognition.key_signatures.signatures[0].fifths.has_value());
  const auto rg = g.resolve();
  const auto* c = at(rg, g, t0, 0, 100);
  ASSERT_NE(c, nullptr);
  EXPECT_FALSE(c->fifths.has_value());
}

TEST(SignatureCorrections, LocalizedKeyProposal) {
  StaffDetectionResult staves;
  Staff st;
  st.index = 0;
  st.bounds = {0, 100, 600, 80};
  st.geometry.interline = 20;
  staves.staves.push_back(st);
  SymbolGraph graph;
  auto add = [&](SymbolType type, std::uint32_t n, int x, std::string subtype, double step) {
    MusicalSymbol s;
    s.id = {type, n};
    s.type = type;
    s.staff_index = 0;
    s.subtype = std::move(subtype);
    s.bounds = {x, 100 + static_cast<int>(step * 10) - 10, 10, 20};
    s.center = Point(x + 5, 100 + step * 10);
    s.attributes = {{"staff_step", step}};
    graph.add(s);
  };
  add(SymbolType::kClef, 1, 5, "treble", 6);
  add(SymbolType::kAccidental, 2, 40, "flat", 4);  // B flat
  add(SymbolType::kAccidental, 3, 52, "flat", 1);  // E flat
  add(SymbolType::kAccidental, 4, 64, "flat", 5);  // A flat
  auto p = proposeKeySignature(graph, staves, 0, {35, 95, 45, 90});
  ASSERT_TRUE(p);
  EXPECT_EQ(p->method, "detector");
  EXPECT_EQ(p->symbol.type, SymbolType::kKeySignature);
  EXPECT_EQ(p->symbol.attribute("fifths"), -3);
  auto empty = proposeKeySignature(graph, staves, 0, {300, 95, 40, 90});
  ASSERT_TRUE(empty);
  EXPECT_EQ(empty->method, "none");
  EXPECT_EQ(empty->symbol.attribute("unknown"), 1);
  EXPECT_FALSE(proposeKeySignature(graph, staves, 3, {35, 95, 45, 90}));
}

TEST(SignatureCorrections, ConflictingCorrectionsAreNotResolvedSilently) {
  Fixture f;
  const int s0 = f.staff(0, 0);
  f.system(0, {s0}, 2);
  f.clef(s0, 2, "treble");
  f.key(s0, 0, 20, 2);
  f.time(s0, 0, 40, Meter{4, 4});
  // Two verified corrections of the same key signature with different
  // values, and two agreeing corrections of the time signature.
  auto a = correction(SymbolType::kKeySignature, 1, s0, {18, 0, 14, 80}, {{"fifths", 3}});
  auto b = correction(SymbolType::kKeySignature, 2, s0, {20, 0, 12, 80}, {{"fifths", -1}});
  a.verified = b.verified = true;
  f.recognition.graph.add(a);
  f.recognition.graph.add(b);
  f.recognition.graph.add(
      correction(SymbolType::kTimeSignature, 3, s0, {38, 0, 16, 80}, {{"numerator", 3}, {"denominator", 4}}, "numeric"));
  f.recognition.graph.add(
      correction(SymbolType::kTimeSignature, 4, s0, {39, 0, 14, 80}, {{"numerator", 3}, {"denominator", 4}}, "numeric"));
  applySignatureCorrections(f.recognition, f.staves);
  const auto& keys = f.recognition.key_signatures.signatures;
  ASSERT_EQ(keys.size(), 2u);
  for (const auto& k : keys) {
    EXPECT_EQ(k.status, KeySignatureStatus::kAmbiguous);
    ASSERT_FALSE(k.warnings.empty());
    EXPECT_NE(k.warnings.back().find("conflicts with correction"), std::string::npos);
  }
  for (const auto& t : f.recognition.time_signatures.signatures) EXPECT_EQ(t.status, TimeSignatureStatus::kRecognized);
  const auto r = f.resolve();
  const auto* c = at(r, f, s0, 1, 300);
  ASSERT_NE(c, nullptr);
  EXPECT_FALSE(c->fifths.has_value());  // neither value chosen silently
  EXPECT_NE(c->status, ContextStatus::kResolved);
  EXPECT_EQ(c->meter, (Meter{3, 4}));
}
