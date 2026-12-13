// Step 15: musical pitch and octave calculation — arithmetic, clefs, keys,
// accidentals and their measure scope, staff ambiguity, missing context,
// manual override / verification with undo/redo and persistence, exports
// and the pipeline integration.
#include <gtest/gtest.h>

#include <algorithm>
#include <set>
#include <string>

#include "navasync/correction/correction_json.hpp"
#include "navasync/correction/correction_persistence.hpp"
#include "navasync/correction/symbol_editor.hpp"
#include "navasync/io/json_reader.hpp"
#include "navasync/pipeline/omr_pipeline.hpp"
#include "navasync/recognition/context/musical_context.hpp"
#include "navasync/recognition/pitch/pitch.hpp"
#include "recognition_fixture.hpp"

using namespace navasync;
using namespace navasync::test;

namespace {

constexpr int kC = 0, kD = 1, kE = 2, kF = 3, kG = 4, kA = 5, kB = 6;

std::string nameAt(std::string_view clef, int position) {
  const auto p = pitchAtPosition(*clefBottomLineIndex(clef), position);
  return pitchName(p.step, p.octave, 0);
}

/// A synthetic page: straight staves with known geometry, measures of 200 px,
/// noteheads at exact staff positions, clefs, key signatures, accidentals and
/// ledger lines as symbols; the context comes from the real step 13 resolver.
struct Score {
  StaffDetectionResult staves;
  MeasureStructure measures;
  SymbolRecognitionResult recognition;
  CoordinateTransform transform;
  std::uint32_t next = 1;
  int width = 800;

  explicit Score(std::size_t page = 0) {
    measures.page_index = page;
    recognition.page_index = page;
  }
  SymbolGraph& graph() { return recognition.graph; }

  int staff(int system, int top, int il = 20) {
    Staff s;
    s.index = static_cast<int>(staves.staves.size());
    s.system_index = system;
    for (int i = 0; i < Staff::kLineCount; ++i) {
      auto& l = s.lines[static_cast<std::size_t>(i)];
      const double y = top + i * il;
      l.points = {{0.0, y}, {static_cast<double>(width), y}};
      l.observed = {1, 1};
      l.thickness = 2;
      l.coverage = 1;
      l.left = 0;
      l.right = width;
    }
    s.geometry.interline = il;
    s.geometry.line_thickness = 2;
    s.geometry.left = 0;
    s.geometry.right = width;
    s.geometry.top = top;
    s.geometry.bottom = top + 4 * il;
    s.bounds = {0, top - 1, width, 4 * il + 3};
    s.confidence = 1;
    staves.staves.push_back(s);
    staves.global_interline = il;
    return s.index;
  }
  const Staff& at(int staff_id) const { return staves.staves[static_cast<std::size_t>(staff_id)]; }
  double il(int staff_id) const { return at(staff_id).geometry.interline; }
  /// y of a staff position (bottom line 0, up positive).
  double yOf(int staff_id, double position) const {
    return at(staff_id).geometry.bottom - position * il(staff_id) / 2.0;
  }

  void system(int index, std::vector<int> staff_ids, int count = 4) {
    SystemMeasures sys;
    sys.system_index = index;
    sys.staves = staff_ids;
    for (int i = 0; i < count; ++i) {
      Measure m;
      m.id = "MP" + std::to_string(measures.page_index + 1) + "S" + std::to_string(index + 1) + "M" + std::to_string(i + 1);
      m.page_index = measures.page_index;
      m.system_index = index;
      m.system_slot = static_cast<int>(measures.systems.size());
      m.logical_index = static_cast<int>(measures.measures.size()) + 1;
      m.staves = staff_ids;
      m.left.left = m.left.right = i * 200;
      m.right.left = m.right.right = (i + 1) * 200;
      sys.measures.push_back(measures.measures.size());
      measures.measures.push_back(m);
    }
    measures.systems.push_back(sys);
  }
  void associate(const SymbolId& id, int staff_id, double x) {
    const int system = at(staff_id).system_index;
    for (const auto& m : measures.measures) {
      if (m.system_index != system || x < m.left.right || x >= m.right.left) continue;
      SymbolMeasureAssociation a;
      a.symbol = id;
      a.measure_id = m.id;
      a.logical_index = m.logical_index;
      a.staff_index = staff_id;
      a.method = "test";
      measures.associations.push_back(a);
      return;
    }
  }

  MusicalSymbol symbol(SymbolType type, std::string subtype, int staff_id, BoundingBox box) {
    MusicalSymbol s;
    s.id = {type, next++};
    s.type = type;
    s.subtype = std::move(subtype);
    s.page_index = measures.page_index;
    s.staff_index = staff_id;
    s.bounds = box;
    s.original_bounds = box;
    s.center = Point(box.x + (box.width - 1) / 2.0, box.y + (box.height - 1) / 2.0);
    s.original_center = s.center;
    s.confidence = 0.9;
    return s;
  }
  /// Notehead centred at (x, position); `measured` adds an association.
  SymbolId head(int staff_id, int x, double position, bool measured = true) {
    const double y = yOf(staff_id, position);
    const int w = static_cast<int>(il(staff_id) * 1.3), h = static_cast<int>(il(staff_id) * 0.9);
    MusicalSymbol s = symbol(SymbolType::kNotehead, "filled", staff_id,
                             {x - w / 2, static_cast<int>(std::lround(y)) - h / 2, w, h});
    s.center = Point(x, y);
    s.original_center = s.center;
    graph().add(s);
    if (measured) associate(s.id, staff_id, x);
    return s.id;
  }
  SymbolId rest(int staff_id, int x) {
    MusicalSymbol s = symbol(SymbolType::kRest, "quarter", staff_id,
                             {x - 6, static_cast<int>(yOf(staff_id, 4)) - 15, 12, 30});
    graph().add(s);
    associate(s.id, staff_id, x);
    return s.id;
  }
  SymbolId clef(int staff_id, int x, std::string type) {
    MusicalSymbol s = symbol(SymbolType::kClef, std::move(type), staff_id, {x, at(staff_id).bounds.y, 8, 70});
    graph().add(s);
    return s.id;
  }
  void key(int staff_id, int x, std::optional<int> fifths, KeySignatureRole role = KeySignatureRole::kInitial) {
    KeySignature k;
    k.id = "K" + std::to_string(recognition.key_signatures.signatures.size() + 1);
    k.staff_index = staff_id;
    k.system_index = at(staff_id).system_index;
    k.x_left = x;
    k.x_right = x + 10;
    k.fifths = fifths;
    k.role = role;
    recognition.key_signatures.signatures.push_back(k);
  }
  /// An accidental left of `head`, linked to it.
  SymbolId accidental(const SymbolId& head_id, std::string type, bool ambiguous = false, bool courtesy = false,
                      int shift = 0) {
    const auto* h = graph().find(head_id);
    MusicalSymbol s = symbol(SymbolType::kAccidental, std::move(type), h->staff_index,
                             {h->bounds.x - 16 - shift, h->bounds.y - 10, 10, h->bounds.height + 20});
    if (courtesy) s.attributes.emplace_back("courtesy", 1.0);
    graph().add(s);
    SymbolRelationship r;
    r.from = s.id;
    r.to = head_id;
    r.kind = RelationshipKind::kAccidentalNotehead;
    r.confidence = 0.8;
    r.ambiguous = ambiguous;
    graph().relate(r);
    return s.id;
  }
  /// A detected ledger line at `position` through the head.
  SymbolId ledger(const SymbolId& head_id, int position) {
    const auto* h = graph().find(head_id);
    const int y = static_cast<int>(std::lround(yOf(h->staff_index, position)));
    MusicalSymbol s = symbol(SymbolType::kLedgerLine, position > 0 ? "above" : "below", h->staff_index,
                             {h->bounds.x - 5, y - 1, h->bounds.width + 10, 3});
    graph().add(s);
    SymbolRelationship r;
    r.from = s.id;
    r.to = head_id;
    r.kind = RelationshipKind::kLedgerLineNotehead;
    r.confidence = 0.9;
    graph().relate(r);
    return s.id;
  }

  MusicalContextPage input() const { return {&staves, &measures, &recognition, &transform}; }
  MusicalContextResolutionResult context() const {
    auto r = MusicalContextResolver().resolve({input()});
    EXPECT_TRUE(r) << (r ? "" : r.error().describe());
    return r ? *r : MusicalContextResolutionResult{};
  }
  PitchInterpretation interpret(PitchInterpretationConfig cfg = {}, const SymbolGraph* g = nullptr,
                                const MusicalContextResolutionResult* ctx = nullptr) const {
    const auto c = ctx ? *ctx : context();
    auto r = interpretPitches(g ? *g : recognition.graph, staves, transform, measures.page_index, measures, &c, cfg);
    EXPECT_TRUE(r) << (r ? "" : r.error().describe());
    return r ? *r : PitchInterpretation{};
  }
};

/// One treble staff with key `fifths` and four measures.
Score treble(std::optional<int> fifths = 0, std::string clef = "treble") {
  Score s;
  s.staff(0, 100);
  s.system(0, {0});
  s.clef(0, 2, std::move(clef));
  s.key(0, 20, fifths);
  return s;
}

const InterpretedNote& note(const PitchInterpretation& p, const SymbolId& head) {
  const auto* n = p.find(head);
  EXPECT_NE(n, nullptr) << head.str();
  static const InterpretedNote kNone;
  return n ? *n : kNone;
}

bool hasWarning(const InterpretedNote& n, std::string_view text) {
  return std::any_of(n.warnings.begin(), n.warnings.end(),
                     [&](const std::string& w) { return w.find(text) != std::string::npos; });
}

bool hasAlternative(const InterpretedNote& n, std::string_view name, std::string_view reason = {}) {
  return std::any_of(n.alternatives.begin(), n.alternatives.end(), [&](const PitchCandidate& c) {
    return c.name == name && (reason.empty() || c.reason == reason);
  });
}

std::string edit(CorrectionEditor& ed, const std::string& request) {
  auto r = applyEditRequest(ed, request);
  EXPECT_TRUE(r.ok()) << (r.ok() ? "" : r.error().describe());
  return request;
}

std::string overrideRequest(const SymbolId& head, int step, int octave, int alter, bool verified_only) {
  std::string attrs;
  for (const auto& [k, v] : pitchOverrideAttributes(step, octave, alter, verified_only)) {
    attrs += (attrs.empty() ? "" : ",") + ("\"" + k + "\":" + std::to_string(v));
  }
  return R"({"label":"pitch","operations":[{"op":"update","id":")" + head.str() + R"(","attributes":{)" + attrs +
         "}}]}";
}

std::string clearRequest(const SymbolId& head) {
  return R"({"label":"clear","operations":[{"op":"update","id":")" + head.str() +
         R"(","attributes":{"pitch_step":null,"pitch_octave":null,"pitch_alter":null,"pitch_override":null,"pitch_verified":null}}]})";
}

}  // namespace

// --- arithmetic ------------------------------------------------------------------------

TEST(PitchArithmetic, StaffLinesSpacesAndLedgerPositions) {
  // Treble: bottom line E4 ... top line F5; ledger positions above and below.
  const char* lines[] = {"E4", "F4", "G4", "A4", "B4", "C5", "D5", "E5", "F5"};
  for (int p = 0; p <= 8; ++p) EXPECT_EQ(nameAt("treble", p), lines[p]) << p;
  EXPECT_EQ(nameAt("treble", 9), "G5");
  EXPECT_EQ(nameAt("treble", 10), "A5");   // first ledger above
  EXPECT_EQ(nameAt("treble", 12), "C6");   // second ledger above
  EXPECT_EQ(nameAt("treble", 14), "E6");
  EXPECT_EQ(nameAt("treble", -1), "D4");
  EXPECT_EQ(nameAt("treble", -2), "C4");   // first ledger below
  EXPECT_EQ(nameAt("treble", -4), "A3");
  EXPECT_EQ(nameAt("treble", -6), "F3");
  EXPECT_TRUE(isLedgerPosition(10));
  EXPECT_TRUE(isLedgerPosition(-2));
  EXPECT_FALSE(isLedgerPosition(9));
  EXPECT_EQ(requiredLedgerPositions(-4), (std::vector<int>{-2, -4}));
}

TEST(PitchArithmetic, FourClefsAndUnsupportedClefs) {
  EXPECT_EQ(nameAt("treble", 0), "E4");
  EXPECT_EQ(nameAt("bass", 0), "G2");
  EXPECT_EQ(nameAt("alto", 0), "F3");
  EXPECT_EQ(nameAt("tenor", 0), "D3");
  // Middle C: below the treble staff, above the bass staff, middle line of
  // the alto clef, fourth line of the tenor clef.
  EXPECT_EQ(nameAt("treble", -2), "C4");
  EXPECT_EQ(nameAt("bass", 10), "C4");
  EXPECT_EQ(nameAt("alto", 4), "C4");
  EXPECT_EQ(nameAt("tenor", 6), "C4");
  // Not substituted by treble.
  for (const char* c : {"", "unknown", "percussion", "treble_8vb", "soprano", "Treble"}) {
    EXPECT_FALSE(clefBottomLineIndex(c).has_value()) << c;
  }
}

TEST(PitchArithmetic, StepsOctavesBoundariesAndNegativePositions) {
  const int c4 = diatonicIndex(kC, 4);
  const char letters[] = {'C', 'D', 'E', 'F', 'G', 'A', 'B'};
  for (int s = 0; s < 7; ++s) {
    EXPECT_EQ(stepLetter(s), letters[s]);
    EXPECT_EQ(parseStepLetter(letters[s]), s);
    const auto p = pitchAtPosition(c4, s);
    EXPECT_EQ(p.step, s);
    EXPECT_EQ(p.octave, 4);
  }
  EXPECT_EQ(stepLetter(7), '?');
  EXPECT_FALSE(parseStepLetter('H').has_value());
  // Octave boundary between B and C.
  EXPECT_EQ(nameAt("treble", -3), "B3");
  EXPECT_EQ(nameAt("treble", -2), "C4");
  EXPECT_EQ(nameAt("bass", 3), "C3");
  EXPECT_EQ(nameAt("bass", 2), "B2");
  // Negative diatonic indices floor correctly.
  const auto low = pitchAtPosition(0, -1);
  EXPECT_EQ(low.step, kB);
  EXPECT_EQ(low.octave, -1);
  const auto lower = pitchAtPosition(diatonicIndex(kC, 0), -8);
  EXPECT_EQ(lower.step, kB);
  EXPECT_EQ(lower.octave, -2);
}

TEST(PitchArithmetic, MidiNamesAndRange) {
  EXPECT_EQ(midiNote(kC, 4, 0), 60);
  EXPECT_EQ(midiNote(kA, 4, 0), 69);
  EXPECT_EQ(midiNote(kB, 3, 1), 60);   // B#3
  EXPECT_EQ(midiNote(kC, 4, -1), 59);  // Cb4
  EXPECT_EQ(midiNote(kC, 4, 1), midiNote(kD, 4, -1));  // C#4 / Db4 differ only in spelling
  EXPECT_EQ(midiNote(kC, -1, 0), 0);
  EXPECT_EQ(midiNote(kG, 9, 0), 127);
  EXPECT_FALSE(midiNote(kG, 9, 1).has_value());   // 128: unavailable, not clamped
  EXPECT_FALSE(midiNote(kC, -1, -1).has_value());  // -1
  EXPECT_EQ(midiValue(kG, 9, 1), 128);
  EXPECT_EQ(midiValue(kC, -1, -2), -2);
  EXPECT_EQ(pitchName(kB, 3, -1), "Bb3");
  EXPECT_EQ(pitchName(kF, 5, 1), "F#5");
  EXPECT_EQ(pitchName(kC, 4, 1), "C#4");
  EXPECT_EQ(pitchName(kD, 4, -1), "Db4");
  EXPECT_EQ(pitchName(kC, 4, 2), "C##4");
  EXPECT_EQ(pitchName(kE, 2, -2), "Ebb2");
  EXPECT_EQ(pitchName(kB, 4, std::nullopt), "B?4");
}

TEST(PitchArithmetic, AllFifteenKeySignatures) {
  // Sharps F C G D A E B; flats B E A D G C F.
  const int sharps[] = {kF, kC, kG, kD, kA, kE, kB};
  const int flats[] = {kB, kE, kA, kD, kG, kC, kF};
  for (int fifths = -7; fifths <= 7; ++fifths) {
    std::set<int> altered;
    for (int i = 0; i < std::abs(fifths); ++i) altered.insert(fifths > 0 ? sharps[i] : flats[i]);
    for (int step = 0; step < 7; ++step) {
      const int expected = altered.count(step) ? (fifths > 0 ? 1 : -1) : 0;
      EXPECT_EQ(keyAlteration(fifths, step), expected) << "fifths " << fifths << " step " << step;
    }
  }
}

// --- staff positions on a page -----------------------------------------------------------

TEST(Pitch, PositionsWithAndWithoutLedgerLines) {
  Score s = treble();
  std::vector<std::pair<SymbolId, std::string>> heads;
  int x = 60;
  const char* names[] = {"C4", "D4", "E4", "F4", "G4", "A4", "B4", "C5", "D5", "E5", "F5", "G5", "A5"};
  for (int p = -2; p <= 10; ++p) {
    heads.emplace_back(s.head(0, x, p), names[p + 2]);
    x += 25;
    if (x % 200 < 30) x += 30;  // keep away from the measure boundaries
  }
  const auto below2 = s.head(0, 730, -4);  // A3: two ledger lines below, observed
  s.ledger(below2, -2);
  s.ledger(below2, -4);
  const auto p = s.interpret();
  for (const auto& [id, name] : heads) {
    const auto& n = note(p, id);
    EXPECT_EQ(n.name, name);
    EXPECT_EQ(n.status, PitchStatus::kResolved) << name;
    EXPECT_EQ(n.source, PitchSource::kNatural) << name;
  }
  // Inside the staff the lines are the evidence; outside without detected
  // ledger lines the staff geometry (still resolved: no ledger is required
  // to exist physically).
  EXPECT_EQ(note(p, heads[4].first).position_evidence, PositionEvidence::kStaffLines);
  EXPECT_EQ(note(p, heads[0].first).position_evidence, PositionEvidence::kStaffGeometry);
  EXPECT_EQ(note(p, heads[0].first).inferred_ledger_positions, (std::vector<int>{-2}));
  EXPECT_EQ(note(p, heads[12].first).position_evidence, PositionEvidence::kStaffGeometry);
  const auto& a3 = note(p, below2);
  EXPECT_EQ(a3.name, "A3");
  EXPECT_EQ(a3.position, -4);
  EXPECT_EQ(a3.position_evidence, PositionEvidence::kLedgerLines);
  EXPECT_EQ(a3.ledger_lines.size(), 2u);
  EXPECT_EQ(a3.midi, 57);

  // When the ledger stage ran, a missing ledger line is reported and raises
  // the uncertainty, but the pitch from the geometry is kept.
  PitchInterpretationConfig cfg;
  cfg.ledger_evidence_expected = true;
  const auto q = s.interpret(cfg);
  const auto& c4 = note(q, heads[0].first);
  EXPECT_EQ(c4.name, "C4");
  EXPECT_EQ(c4.status, PitchStatus::kResolved);
  EXPECT_TRUE(hasWarning(c4, "not found"));
  EXPECT_GE(c4.position_uncertainty, 0.3);
  EXPECT_FALSE(hasWarning(note(q, below2), "not found"));
}

TEST(Pitch, DifferentStaffSpacings) {
  for (int il : {10, 14, 30}) {
    Score s;
    s.staff(0, 120, il);
    s.system(0, {0});
    s.clef(0, 2, "bass");
    s.key(0, 20, 0);
    const auto a = s.head(0, 60, 0), b = s.head(0, 110, 10), c = s.head(0, 260, -3);
    const auto p = s.interpret();
    EXPECT_EQ(note(p, a).name, "G2") << il;
    EXPECT_EQ(note(p, b).name, "C4") << il;
    EXPECT_EQ(note(p, c).name, "D2") << il;
    EXPECT_LT(std::abs(note(p, b).residual), 0.15) << il;
  }
}

TEST(Pitch, AmbiguousPositionKeepsTheNeighbour) {
  Score s = treble(-1);
  const auto between = s.head(0, 60, 1.45);   // F4 / G4
  const auto close = s.head(0, 260, 2.1);     // G4, clear
  const auto p = s.interpret();
  const auto& n = note(p, between);
  EXPECT_EQ(n.position, 1);
  EXPECT_NEAR(n.residual, 0.45, 0.06);
  EXPECT_EQ(n.status, PitchStatus::kAmbiguous);
  EXPECT_TRUE(hasAlternative(n, "G4", "position")) << n.alternatives.size();
  EXPECT_TRUE(hasWarning(n, "between positions"));
  EXPECT_GT(n.position_uncertainty, 0.8);
  // The alternative carries its own key alteration (F major: B flat only).
  const auto& m = note(p, close);
  EXPECT_EQ(m.name, "G4");
  EXPECT_EQ(m.status, PitchStatus::kResolved);
  EXPECT_TRUE(m.alternatives.empty());
}

// --- clefs -------------------------------------------------------------------------------------

TEST(Pitch, FourClefsOnTheMiddleLine) {
  Score s;
  const char* clefs[] = {"treble", "bass", "alto", "tenor"};
  const char* expected[] = {"B4", "D3", "C4", "A3"};
  std::vector<SymbolId> heads;
  for (int i = 0; i < 4; ++i) {
    s.staff(i, 100 + 200 * i);
    s.system(i, {i}, 1);
    s.clef(i, 2, clefs[i]);
    s.key(i, 20, 0);
    heads.push_back(s.head(i, 100, 4));
  }
  const auto p = s.interpret();
  for (int i = 0; i < 4; ++i) {
    EXPECT_EQ(note(p, heads[static_cast<std::size_t>(i)]).name, expected[i]) << clefs[i];
    EXPECT_EQ(note(p, heads[static_cast<std::size_t>(i)]).clef, clefs[i]);
    EXPECT_FALSE(note(p, heads[static_cast<std::size_t>(i)]).clef_source.empty());
  }
}

TEST(Pitch, ClefChangeWithinAMeasure) {
  Score s = treble();
  // (A clef near the start of a system belongs to its header: step 13.)
  const auto before = s.head(0, 240, 4);
  s.clef(0, 290, "bass");
  const auto after = s.head(0, 350, 4);
  const auto next = s.head(0, 460, 4);
  const auto p = s.interpret();
  EXPECT_EQ(note(p, before).name, "B4");
  EXPECT_EQ(note(p, after).name, "D3");
  EXPECT_EQ(note(p, next).name, "D3");  // inherited by the next measure
}

TEST(Pitch, UnknownAndUnsupportedClefAreUnresolved) {
  Score missing;
  missing.staff(0, 100);
  missing.system(0, {0});
  missing.key(0, 20, 0);
  const auto a = missing.head(0, 60, 4);
  const auto p = missing.interpret();
  EXPECT_EQ(note(p, a).status, PitchStatus::kUnresolved);
  EXPECT_FALSE(note(p, a).step.has_value());
  EXPECT_FALSE(note(p, a).midi.has_value());
  EXPECT_EQ(note(p, a).name, "unknown");
  EXPECT_EQ(note(p, a).confidence, 0.0);
  EXPECT_TRUE(hasWarning(note(p, a), "clef unknown"));

  Score unknown = treble(0, "unknown");
  const auto b = unknown.head(0, 60, 4);
  const auto q = unknown.interpret();
  EXPECT_EQ(note(q, b).status, PitchStatus::kUnresolved);
  EXPECT_NE(note(q, b).name, "B4");  // never treated as treble
}

// --- key signatures ---------------------------------------------------------------------------

TEST(Pitch, KeySignatureAppliesInEveryOctave) {
  Score s = treble(2);  // F# C#
  const auto f4 = s.head(0, 60, 1), f5 = s.head(0, 90, 8), f3 = s.head(0, 120, -6);
  const auto c5 = s.head(0, 150, 5), g4 = s.head(0, 260, 2), c4 = s.head(0, 290, -2);
  const auto p = s.interpret();
  EXPECT_EQ(note(p, f4).name, "F#4");
  EXPECT_EQ(note(p, f5).name, "F#5");
  EXPECT_EQ(note(p, f3).name, "F#3");
  EXPECT_EQ(note(p, c5).name, "C#5");
  EXPECT_EQ(note(p, c4).name, "C#4");
  EXPECT_EQ(note(p, f4).source, PitchSource::kKeySignature);
  EXPECT_FALSE(note(p, f4).key_source.empty());
  EXPECT_EQ(note(p, f4).fifths, 2);
  EXPECT_EQ(note(p, g4).name, "G4");
  EXPECT_EQ(note(p, g4).source, PitchSource::kNatural);
  EXPECT_EQ(note(p, f4).midi, 66);
}

TEST(Pitch, FlatKeysAndEnharmonicSpelling) {
  Score s = treble(-3);  // Bb Eb Ab
  const auto b4 = s.head(0, 60, 4), e4 = s.head(0, 90, 0), a4 = s.head(0, 120, 3), d4 = s.head(0, 150, -1);
  const auto p = s.interpret();
  EXPECT_EQ(note(p, b4).name, "Bb4");
  EXPECT_EQ(note(p, e4).name, "Eb4");
  EXPECT_EQ(note(p, a4).name, "Ab4");
  EXPECT_EQ(note(p, d4).name, "D4");
  // Ab4 is not respelled as G#4.
  EXPECT_EQ(*note(p, a4).step, kA);
  EXPECT_EQ(*note(p, a4).alter, -1);
  EXPECT_EQ(note(p, a4).midi, 68);
}

TEST(Pitch, KeyChangeAndCancellation) {
  Score s = treble(3);  // F# C# G#
  const auto m1 = s.head(0, 100, 1);
  s.key(0, 205, 0, KeySignatureRole::kChange);  // naturals cancel the key
  const auto m2 = s.head(0, 260, 1);
  s.key(0, 405, -2, KeySignatureRole::kChange);
  const auto m3 = s.head(0, 460, 4);
  const auto p = s.interpret();
  EXPECT_EQ(note(p, m1).name, "F#4");
  EXPECT_EQ(note(p, m2).name, "F4");
  EXPECT_EQ(note(p, m2).source, PitchSource::kNatural);
  EXPECT_EQ(note(p, m3).name, "Bb4");
}

TEST(Pitch, UnknownKeyIsNotAssumedToBeC) {
  Score s = treble(std::nullopt);
  const auto f = s.head(0, 60, 1);
  const auto p = s.interpret();
  const auto& n = note(p, f);
  EXPECT_EQ(n.status, PitchStatus::kAmbiguous);
  EXPECT_EQ(n.step, kF);
  EXPECT_EQ(n.octave, 4);
  EXPECT_FALSE(n.alter.has_value());
  EXPECT_FALSE(n.midi.has_value());
  EXPECT_EQ(n.name, "F?4");
  EXPECT_TRUE(hasAlternative(n, "F4"));
  EXPECT_TRUE(hasAlternative(n, "F#4"));
  EXPECT_TRUE(hasAlternative(n, "Fb4"));
  // An accidental on the note still decides it.
  Score t = treble(std::nullopt);
  const auto g = t.head(0, 60, 1);
  t.accidental(g, "natural");
  EXPECT_EQ(note(t.interpret(), g).name, "F4");
  EXPECT_EQ(note(t.interpret(), g).status, PitchStatus::kResolved);
}

// Step 13 context fix: a key the context marks as conflicting (grouped
// staves disagree) does not give resolved alterations; a written accidental
// still does.
TEST(Pitch, ConflictingKeyContextLeavesKeyAlterationsAmbiguous) {
  Score s = treble(-1);
  const auto b = s.head(0, 60, 4);  // B4: flat from the key
  const auto f = s.head(0, 90, 1);  // F4: natural from the key
  const auto g = s.head(0, 120, 2);  // G4 with a written sharp
  s.accidental(g, "sharp");
  auto ctx = s.context();
  EXPECT_EQ(note(s.interpret({}, nullptr, &ctx), b).status, PitchStatus::kResolved);
  for (auto& c : ctx.contexts) c.key_status = ContextStatus::kConflicting;
  const auto p = s.interpret({}, nullptr, &ctx);
  EXPECT_EQ(note(p, b).status, PitchStatus::kAmbiguous);
  EXPECT_EQ(note(p, b).name, "Bb4");  // the reading is kept, flagged
  EXPECT_TRUE(hasWarning(note(p, b), "key signature conflicting"));
  EXPECT_EQ(note(p, f).status, PitchStatus::kAmbiguous);
  EXPECT_EQ(note(p, g).status, PitchStatus::kResolved);
  EXPECT_EQ(note(p, g).name, "G#4");
}

// --- accidentals -------------------------------------------------------------------------------

TEST(Pitch, FiveAccidentalTypesOverrideTheKey) {
  Score s = treble(-1);  // Bb
  const std::pair<const char*, const char*> cases[] = {
      {"sharp", "B#4"}, {"flat", "Bb4"}, {"natural", "B4"}, {"double_sharp", "B##4"}, {"double_flat", "Bbb4"}};
  std::vector<SymbolId> heads;
  int x = 80;
  for (const auto& [type, name] : cases) {
    heads.push_back(s.head(0, x, 4));
    s.accidental(heads.back(), type);
    x += 200;
    (void)name;
  }
  s.width = 1000;
  const auto p = s.interpret();
  for (std::size_t i = 0; i < 4; ++i) {  // four measures; the fifth has none
    const auto& n = note(p, heads[i]);
    EXPECT_EQ(n.name, cases[i].second);
    EXPECT_EQ(n.source, PitchSource::kLocalAccidental);
    EXPECT_TRUE(n.accidental.has_value());
  }
  EXPECT_EQ(note(p, heads[0]).midi, 72);  // B#4 = C5
  EXPECT_EQ(note(p, heads[3]).midi, 73);
}

TEST(Pitch, AccidentalPersistsInTheMeasureAndResetsAtTheBarline) {
  Score s = treble(0);
  const auto first = s.head(0, 40, 1);  // F#4
  const auto sharp = s.accidental(first, "sharp");
  const auto repeat = s.head(0, 90, 1);      // F#4 by the measure state
  const auto octave = s.head(0, 120, 8);     // F5: other octave, unaffected
  const auto natural = s.head(0, 150, 1);    // F4 with a natural
  s.accidental(natural, "natural");
  const auto after = s.head(0, 180, 1);      // F4 (the natural now applies)
  const auto nextBar = s.head(0, 240, 1);    // F4: reset at the barline
  const auto p = s.interpret();
  EXPECT_EQ(note(p, first).name, "F#4");
  EXPECT_EQ(note(p, first).accidental, sharp);
  EXPECT_EQ(note(p, repeat).name, "F#4");
  EXPECT_EQ(note(p, repeat).source, PitchSource::kMeasureAccidental);
  EXPECT_EQ(note(p, repeat).carried_from, first);
  EXPECT_EQ(note(p, octave).name, "F5");
  EXPECT_EQ(note(p, natural).name, "F4");
  EXPECT_EQ(note(p, after).name, "F4");
  EXPECT_EQ(note(p, after).carried_from, natural);
  EXPECT_EQ(note(p, nextBar).name, "F4");
  EXPECT_EQ(note(p, nextBar).source, PitchSource::kNatural);
  EXPECT_FALSE(note(p, nextBar).carried_from.has_value());
}

TEST(Pitch, NaturalCancelsTheKeyForTheRestOfTheMeasure) {
  Score s = treble(1);  // F#
  const auto a = s.head(0, 60, 1);
  s.accidental(a, "natural");
  const auto b = s.head(0, 120, 1);
  const auto c = s.head(0, 260, 1);
  const auto p = s.interpret();
  EXPECT_EQ(note(p, a).name, "F4");
  EXPECT_EQ(note(p, b).name, "F4");
  EXPECT_EQ(note(p, b).source, PitchSource::kMeasureAccidental);
  EXPECT_EQ(note(p, c).name, "F#4");
  EXPECT_EQ(note(p, c).source, PitchSource::kKeySignature);
}

TEST(Pitch, IndependentStavesDoNotShareAccidentals) {
  Score s;
  s.staff(0, 100);
  s.staff(0, 260);
  s.system(0, {0, 1});
  s.clef(0, 2, "treble");
  s.clef(1, 2, "treble");
  s.key(0, 20, 0);
  s.key(1, 20, 0);
  const auto top = s.head(0, 60, 1);
  s.accidental(top, "sharp");
  const auto bottom = s.head(1, 120, 1);
  const auto p = s.interpret();
  EXPECT_EQ(note(p, top).name, "F#4");
  EXPECT_EQ(note(p, bottom).name, "F4");
  EXPECT_EQ(note(p, bottom).staff_index, 1);
}

TEST(Pitch, CourtesyAccidentals) {
  Score s = treble(0);
  const auto a = s.head(0, 60, 1);
  s.accidental(a, "sharp");
  const auto b = s.head(0, 260, 1);  // next measure: courtesy natural
  s.accidental(b, "natural", false, true);
  const auto c = s.head(0, 460, 2);  // a courtesy sharp that does change the pitch
  s.accidental(c, "sharp", false, true);
  const auto p = s.interpret();
  EXPECT_EQ(note(p, b).name, "F4");
  EXPECT_TRUE(note(p, b).courtesy_accidental);
  EXPECT_FALSE(hasWarning(note(p, b), "courtesy"));
  EXPECT_EQ(note(p, c).name, "G#4");  // applied, but reported
  EXPECT_TRUE(hasWarning(note(p, c), "courtesy"));
}

TEST(Pitch, ConflictingAndUncertainAccidentals) {
  Score s = treble(0);
  const auto a = s.head(0, 60, 1);
  s.accidental(a, "sharp");
  s.accidental(a, "flat", false, false, 14);
  const auto b = s.head(0, 260, 2);
  s.accidental(b, "flat", true);  // ambiguous link
  const auto p = s.interpret();
  EXPECT_EQ(note(p, a).status, PitchStatus::kAmbiguous);
  EXPECT_TRUE(hasWarning(note(p, a), "conflicting"));
  EXPECT_EQ(note(p, a).alternatives.size(), 1u);
  const auto& nb = note(p, b);
  EXPECT_EQ(nb.name, "G4");
  EXPECT_EQ(nb.status, PitchStatus::kAmbiguous);
  EXPECT_TRUE(hasAlternative(nb, "Gb4", "accidental"));
  EXPECT_LT(nb.confidence, note(p, a).confidence + 1.0);
}

TEST(Pitch, SimultaneousNoteheadsDoNotInventAnOrder) {
  Score s = treble(0);
  // A chord F#4 + A4 (different steps: independent).
  const auto f = s.head(0, 60, 1);
  s.accidental(f, "sharp");
  const auto a = s.head(0, 60, 3);
  // Two overlapping noteheads on the same F4, only one with a sharp.
  const auto u1 = s.head(0, 260, 1);
  s.accidental(u1, "sharp");
  const auto u2 = s.head(0, 268, 1);
  const auto p = s.interpret();
  EXPECT_EQ(note(p, f).name, "F#4");
  EXPECT_EQ(note(p, a).name, "A4");
  EXPECT_EQ(note(p, a).status, PitchStatus::kResolved);
  EXPECT_EQ(note(p, u1).name, "F#4");
  const auto& n = note(p, u2);
  EXPECT_EQ(n.status, PitchStatus::kAmbiguous);
  EXPECT_TRUE(hasAlternative(n, "F#4", "simultaneous_accidental"));
  EXPECT_FALSE(n.carried_from.has_value());
}

// --- staves, context ------------------------------------------------------------------------

TEST(Pitch, GrandStaffAndAmbiguousStaffAssignment) {
  Score s;
  s.staff(0, 100);  // treble: bottom line y = 180
  s.staff(0, 260);  // bass: top line y = 260
  s.system(0, {0, 1});
  s.clef(0, 2, "treble");
  s.clef(1, 2, "bass");
  s.key(0, 20, -1);
  s.key(1, 20, -1);
  const auto upper = s.head(0, 60, -2);  // C4 below the treble staff
  const auto lower = s.head(1, 90, 10);  // C4 above the bass staff
  // Exactly between the staves: A3 on the treble staff or E4 on the bass staff.
  MusicalSymbol mid = s.symbol(SymbolType::kNotehead, "filled", 0, {108, 211, 26, 18});
  mid.center = Point(120, 220);
  mid.original_center = mid.center;
  s.graph().add(mid);
  s.associate(mid.id, 0, 120);
  const auto p = s.interpret();
  EXPECT_EQ(note(p, upper).name, "C4");
  EXPECT_EQ(note(p, upper).staff_index, 0);
  EXPECT_EQ(note(p, lower).name, "C4");
  EXPECT_EQ(note(p, lower).staff_index, 1);
  const auto& n = note(p, mid.id);
  ASSERT_EQ(n.staff_assignment, StaffAssignmentStatus::kAmbiguous) << n.staff_index;
  EXPECT_EQ(n.status, PitchStatus::kAmbiguous);
  const std::string other = n.staff_index == 0 ? "E4" : "A3";
  EXPECT_TRUE(hasAlternative(n, other, "staff")) << n.name;
  EXPECT_TRUE(hasWarning(n, "staff assignment ambiguous"));
  EXPECT_GE(n.position_uncertainty, 0.5);
}

TEST(Pitch, MissingContextAndMeasure) {
  Score s = treble(1);
  const auto a = s.head(0, 60, 1);
  const auto free = s.head(0, 300, 1, false);  // no measure association
  const auto rest = s.rest(0, 330);
  // No context at all: nothing is guessed.
  auto none = interpretPitches(s.graph(), s.staves, s.transform, 0, s.measures, nullptr);
  ASSERT_TRUE(none);
  EXPECT_EQ(none->count(PitchStatus::kUnresolved), 2);
  EXPECT_FALSE(none->warnings.empty());
  // With context: the free notehead takes the staff's context by position.
  const auto p = s.interpret();
  EXPECT_EQ(p.notes.size(), 2u);  // no note from a rest
  EXPECT_EQ(p.find(rest), nullptr);
  EXPECT_EQ(note(p, a).name, "F#4");
  EXPECT_EQ(note(p, free).name, "F#4");
  EXPECT_TRUE(note(p, free).measure_id.empty());
  EXPECT_TRUE(hasWarning(note(p, free), "not assigned to a measure"));
}

TEST(Pitch, ContextAcrossSystemsAndPages) {
  Score a(0), b(1);
  a.staff(0, 100);
  a.system(0, {0}, 1);
  a.staff(1, 300);
  a.system(1, {1}, 1);
  a.clef(0, 2, "bass");
  a.key(0, 20, -2);  // Bb Eb
  const auto a1 = a.head(1, 100, 2);   // system 2, no clef or key written: Bb2
  b.staff(0, 100);
  b.system(0, {0}, 1);
  const auto b1 = b.head(0, 100, 5);   // next page: Eb3
  auto all = MusicalContextResolver().resolve({b.input(), a.input()});
  ASSERT_TRUE(all);
  const auto pa = a.interpret({}, nullptr, &*all);
  const auto pb = b.interpret({}, nullptr, &*all);
  EXPECT_EQ(note(pa, a1).name, "Bb2");
  EXPECT_EQ(note(pb, b1).name, "Eb3");
  EXPECT_EQ(note(pb, b1).clef_source, "P1:" + a.graph().ofType(SymbolType::kClef).front()->id.str());
  EXPECT_EQ(note(pb, b1).page_index, 1u);
}

// --- manual correction --------------------------------------------------------------------------

TEST(Pitch, OverrideVerificationRemovalUndoRedo) {
  Score s = treble(0);
  const auto f = s.head(0, 60, 1);
  const auto later = s.head(0, 120, 1);
  CorrectionEditor ed(s.graph(), {0, s.transform, s.staves});

  // Explicit override to Gb4 (the user knows better than the graph).
  edit(ed, overrideRequest(f, kG, 4, -1, false));
  auto p = s.interpret({}, &ed.graph());
  EXPECT_EQ(note(p, f).name, "Gb4");
  EXPECT_EQ(note(p, f).source, PitchSource::kManualOverride);
  EXPECT_TRUE(note(p, f).manual_override);
  EXPECT_TRUE(note(p, f).verified);
  EXPECT_EQ(note(p, f).automatic_name, "F4");
  EXPECT_EQ(note(p, f).confidence, 1.0);
  EXPECT_EQ(note(p, f).midi, 66);
  // A manual pitch does not become an accidental for later notes.
  EXPECT_EQ(note(p, later).name, "F4");

  // Remove → automatic again; undo / redo.
  edit(ed, clearRequest(f));
  p = s.interpret({}, &ed.graph());
  EXPECT_EQ(note(p, f).name, "F4");
  EXPECT_EQ(note(p, f).source, PitchSource::kNatural);
  EXPECT_FALSE(note(p, f).manual_override);
  ASSERT_TRUE(ed.undo());
  EXPECT_EQ(note(s.interpret({}, &ed.graph()), f).name, "Gb4");
  ASSERT_TRUE(ed.redo());
  EXPECT_EQ(note(s.interpret({}, &ed.graph()), f).name, "F4");

  // Verification of the automatic result survives a change of the inputs,
  // with a warning when they now disagree.
  edit(ed, overrideRequest(later, kF, 4, 0, true));
  p = s.interpret({}, &ed.graph());
  EXPECT_EQ(note(p, later).source, PitchSource::kVerified);
  EXPECT_FALSE(note(p, later).manual_override);
  EXPECT_FALSE(note(p, later).automatic_name.has_value());
  s.recognition.key_signatures.signatures.front().fifths = 1;  // key correction: F#
  p = s.interpret({}, &ed.graph());
  EXPECT_EQ(note(p, later).name, "F4");
  EXPECT_EQ(note(p, later).automatic_name, "F#4");
  EXPECT_TRUE(hasWarning(note(p, later), "verified as F4"));
  EXPECT_EQ(note(p, f).name, "F#4");  // recalculated
}

TEST(Pitch, InvalidOrIncompleteOverridesAreIgnored) {
  Score s = treble(0);
  const auto a = s.head(0, 60, 1), b = s.head(0, 90, 2);
  CorrectionEditor ed(s.graph(), {0, s.transform, s.staves});
  edit(ed, R"({"operations":[{"op":"update","id":")" + a.str() + R"(","attributes":{"pitch_step":3}}]})");
  edit(ed, R"({"operations":[{"op":"update","id":")" + b.str() +
               R"(","attributes":{"pitch_step":3,"pitch_octave":4,"pitch_alter":5,"pitch_override":1}}]})");
  const auto p = s.interpret({}, &ed.graph());
  EXPECT_EQ(note(p, a).name, "F4");
  EXPECT_TRUE(hasWarning(note(p, a), "incomplete"));
  EXPECT_EQ(note(p, b).name, "G4");
  EXPECT_TRUE(hasWarning(note(p, b), "invalid"));
}

TEST(Pitch, OverridePersistsThroughSerializationAndReprocessing) {
  Score s = treble(0);
  const auto f = s.head(0, 60, 1);
  const auto e = s.head(0, 100, 0);
  CorrectionEditor ed(s.graph(), {0, s.transform, s.staves});
  edit(ed, overrideRequest(f, kE, 4, 1, false));  // E#4
  edit(ed, overrideRequest(e, kE, 4, 0, true));   // verified
  const std::string json = correctionSetToJson(exportCorrections(ed), 1);
  auto set = parseCorrectionSet(json);
  ASSERT_TRUE(set) << set.error().describe();
  // Reprocessing: a new automatic result, the corrections reconciled onto it.
  CorrectionEditor rerun(s.graph(), {0, s.transform, s.staves});
  reconcileCorrections(rerun, *set);
  const auto p = s.interpret({}, &rerun.graph());
  EXPECT_EQ(note(p, f).name, "E#4");
  EXPECT_EQ(note(p, f).source, PitchSource::kManualOverride);
  EXPECT_EQ(note(p, f).midi, 65);
  EXPECT_EQ(note(p, e).source, PitchSource::kVerified);
  // No stale or duplicate notes.
  std::set<std::string> ids;
  for (const auto& n : p.notes) EXPECT_TRUE(ids.insert(n.id).second) << n.id;
  EXPECT_EQ(p.notes.size(), 2u);
}

TEST(Pitch, RecalculationAfterNoteheadCorrections) {
  Score s = treble(0);
  const auto a = s.head(0, 60, 1);
  const auto b = s.head(0, 120, 1);
  s.accidental(a, "sharp");
  CorrectionEditor ed(s.graph(), {0, s.transform, s.staves});
  // Moving the notehead one position up (graphical correction, not an
  // override) changes the pitch; deleting the first removes its note and
  // its accidental's effect on the second.
  const auto* h = ed.graph().find(b);
  const std::string move = R"({"operations":[{"op":"update","id":")" + b.str() +
                           R"(","space":"processed","bounds":{"x":)" + std::to_string(h->bounds.x) + R"(,"y":)" +
                           std::to_string(h->bounds.y - 10) + R"(,"width":)" + std::to_string(h->bounds.width) +
                           R"(,"height":)" + std::to_string(h->bounds.height) + "}}]}";
  edit(ed, move);
  auto p = s.interpret({}, &ed.graph());
  EXPECT_EQ(note(p, b).name, "G4");
  EXPECT_FALSE(note(p, b).manual_override);
  ASSERT_TRUE(ed.undo());
  EXPECT_EQ(note(s.interpret({}, &ed.graph()), b).name, "F#4");
  edit(ed, R"({"operations":[{"op":"delete","id":")" + a.str() + R"("}]})");
  p = s.interpret({}, &ed.graph());
  EXPECT_EQ(p.find(a), nullptr);
  EXPECT_EQ(note(p, b).name, "F4");
  EXPECT_EQ(p.notes.size(), 1u);
}

// --- exports, pipeline ---------------------------------------------------------------------------

TEST(Pitch, JsonExports) {
  Score s = treble(-1);
  const auto a = s.head(0, 60, 4);       // Bb4
  const auto b = s.head(0, 260, 1.45);   // ambiguous
  const auto c = s.head(0, 460, 2);
  CorrectionEditor ed(s.graph(), {0, s.transform, s.staves});
  edit(ed, overrideRequest(c, kG, 10, 0, false));  // outside the MIDI range
  const auto p = s.interpret({}, &ed.graph());
  EXPECT_TRUE(note(p, c).midi_out_of_range);
  EXPECT_FALSE(note(p, c).midi.has_value());

  auto notes = parseJson(interpretedNotesToJson(p));
  ASSERT_TRUE(notes) << notes.error().describe();
  const JsonValue& nd = *notes;
  EXPECT_EQ(nd["format"].asString(), "navasync.interpreted_notes/1");
  const auto& list = nd["notes"].items();
  ASSERT_EQ(list.size(), 3u);
  const JsonValue& first = list.front();
  EXPECT_EQ(first["id"].asString(), "note_" + a.str());
  EXPECT_EQ(first["source_notehead_id"].asString(), a.str());
  EXPECT_EQ(first["display_name"].asString(), "Bb4");
  EXPECT_EQ(first["pitch"]["step"].asString(), "B");
  EXPECT_EQ(first["pitch"]["alter"].asInt(0), -1);
  EXPECT_EQ(first["midi"].asInt(0), 70);
  EXPECT_TRUE(first["duration"].isNull());
  EXPECT_EQ(first["pitch_source"].asString(), "key_signature");
  EXPECT_EQ(first["staff_position"]["quantized"].asInt(-99), 4);
  const JsonValue& third = list.back();
  EXPECT_TRUE(third["midi"].isNull());
  EXPECT_EQ(third["midi_status"].asString(), "out_of_range");
  EXPECT_TRUE(third["manual_override"].asBool());

  auto cand = parseJson(pitchCandidatesToJson(p));
  ASSERT_TRUE(cand);
  const JsonValue& cd = *cand;
  EXPECT_EQ(cd["format"].asString(), "navasync.pitch_candidates/1");
  ASSERT_FALSE(cd["notes"].items().empty());
  EXPECT_EQ(cd["notes"].items().front()["source_notehead_id"].asString(), b.str());

  auto report = parseJson(pitchReportToJson(p));
  ASSERT_TRUE(report);
  const JsonValue& rd = *report;
  EXPECT_EQ(rd["format"].asString(), "navasync.pitch_report/1");
  EXPECT_EQ(rd["by_status"]["ambiguous"].asInt(0), 1);
  EXPECT_EQ(rd["midi_out_of_range"].asInt(0), 1);

  const auto ctx = s.context();
  auto interp = parseJson(interpretationReportToJson(p, &ctx));
  ASSERT_TRUE(interp);
  EXPECT_EQ((*interp)["format"].asString(), "navasync.interpretation_report/1");
}

TEST(Pitch, InvalidConfiguration) {
  PitchInterpretationConfig cfg;
  cfg.ambiguous_residual = 0.0;
  EXPECT_FALSE(cfg.validate());
  cfg.ambiguous_residual = 0.3;
  cfg.simultaneous_overlap = 1.5;
  EXPECT_FALSE(cfg.validate());
  Score s = treble();
  EXPECT_FALSE(interpretPitches(s.graph(), s.staves, s.transform, 0, s.measures, nullptr, cfg));
}

TEST(Pitch, PipelineInterpretsARenderedScore) {
  LabeledScoreBuilder b(pageOptions(20, 1));
  const int d = 20;
  b.clef(0, 110, "treble");
  // Staff steps: 0 top line ... 8 bottom line (position = 8 - step).
  const int sharpX = 110 + 8 * d;
  b.sharp(0, sharpX, 7);                    // F4 sharp
  const int f1 = b.note(0, sharpX + 2 * d, 7, "filled", 1);
  const int g4 = b.note(0, 110 + 14 * d, 6, "filled", 1);
  const int f2 = b.note(0, 110 + 18 * d, 7, "filled", 1);   // F#4 by the measure
  b.barline(0, 110 + 22 * d);
  const int f3 = b.note(0, 110 + 26 * d, 7, "filled", 1);   // F4 again
  const int c5 = b.note(0, 110 + 30 * d, 3, "filled", -1);
  const auto score = b.finish();
  Page page;
  page.image = score.image;
  auto r = OmrPipeline().processPage(page);
  ASSERT_TRUE(r) << r.error().describe();
  ASSERT_FALSE(r->pitch.notes.empty());
  auto nameNear = [&](int id) -> std::string {
    const auto c = score.at(b.headsOf(id).front()).center;
    for (const auto& n : r->pitch.notes) {
      if (std::abs(n.center.x - c.x) < d / 2.0 && std::abs(n.center.y - c.y) < d / 4.0)
        return n.name;
    }
    return "missing";
  };
  EXPECT_EQ(nameNear(f1), "F#4");
  EXPECT_EQ(nameNear(g4), "G4");
  EXPECT_EQ(nameNear(f2), "F#4");
  EXPECT_EQ(nameNear(f3), "F4");
  EXPECT_EQ(nameNear(c5), "C5");
}
