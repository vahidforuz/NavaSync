// Step 16: musical duration calculation — rational arithmetic, note types,
// beams and flags per stem, augmentation dots (detection, association,
// rejection), rests, measure capacity and rhythm diagnostics, tuplet
// arithmetic, manual override / verification / dots with undo/redo and
// persistence, exports, step 15 compatibility and the pipeline integration.
#include <gtest/gtest.h>

#include <algorithm>
#include <limits>
#include <set>
#include <string>

#include "navasync/correction/correction_json.hpp"
#include "navasync/correction/correction_persistence.hpp"
#include "navasync/correction/music_edit.hpp"
#include "navasync/correction/symbol_editor.hpp"
#include "navasync/io/json_reader.hpp"
#include "navasync/notation/musicxml.hpp"
#include "navasync/pipeline/omr_pipeline.hpp"
#include "navasync/recognition/context/musical_context.hpp"
#include "navasync/recognition/duration/duration.hpp"
#include "recognition_fixture.hpp"

using namespace navasync;
using namespace navasync::test;

namespace {

Rational R(std::int64_t n, std::int64_t d = 1) { return *Rational::make(n, d); }

// --- synthetic page -------------------------------------------------------------------------

/// One treble staff (top line y = 100, interline 20), four measures of 200 px,
/// an optional time signature, and symbols with explicit relationships.
struct Score {
  StaffDetectionResult staves;
  MeasureStructure measures;
  SymbolRecognitionResult recognition;
  CoordinateTransform transform;
  std::uint32_t next = 1;
  int width = 800;

  explicit Score(std::optional<Meter> meter = Meter{4, 4}, int staff_count = 1) {
    for (int i = 0; i < staff_count; ++i) staff(100 + i * 200);
    std::vector<int> ids;
    for (int i = 0; i < staff_count; ++i) ids.push_back(i);
    system(ids);
    for (int i = 0; i < staff_count; ++i) {
      clef(i, 2, "treble");
      KeySignature k;  // C major: alterations known (step 15)
      k.id = "K" + std::to_string(i + 1);
      k.staff_index = i;
      k.x_left = 20;
      k.x_right = 25;
      k.fifths = 0;
      recognition.key_signatures.signatures.push_back(k);
      if (meter) time(i, 30, *meter);
    }
  }
  SymbolGraph& graph() { return recognition.graph; }

  void staff(int top, int il = 20) {
    Staff s;
    s.index = static_cast<int>(staves.staves.size());
    s.system_index = 0;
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
  }
  const Staff& at(int staff_id) const { return staves.staves[static_cast<std::size_t>(staff_id)]; }
  double yOf(int staff_id, double position) const { return at(staff_id).geometry.bottom - position * 10.0; }

  void system(std::vector<int> staff_ids, int count = 4) {
    SystemMeasures sys;
    sys.system_index = 0;
    sys.staves = staff_ids;
    for (int i = 0; i < count; ++i) {
      Measure m;
      m.id = "MP1S1M" + std::to_string(i + 1);
      m.system_index = 0;
      m.logical_index = i + 1;
      m.staves = staff_ids;
      m.left.left = m.left.right = i * 200;
      m.right.left = m.right.right = (i + 1) * 200;
      sys.measures.push_back(measures.measures.size());
      measures.measures.push_back(m);
    }
    measures.systems.push_back(sys);
  }
  void associate(const SymbolId& id, int staff_id, double x) {
    for (const auto& m : measures.measures) {
      if (x < m.left.right || x >= m.right.left) continue;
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
    s.staff_index = staff_id;
    s.bounds = box;
    s.original_bounds = box;
    s.center = Point(box.x + (box.width - 1) / 2.0, box.y + (box.height - 1) / 2.0);
    s.original_center = s.center;
    s.confidence = 0.9;
    return s;
  }
  void relate(const SymbolId& from, const SymbolId& to, RelationshipKind kind, bool ambiguous = false) {
    graph().relate({from, to, kind, 0.9, ambiguous, false});
  }
  void clef(int staff_id, int x, std::string type) {
    graph().add(symbol(SymbolType::kClef, std::move(type), staff_id, {x, at(staff_id).bounds.y, 8, 70}));
  }
  void time(int staff_id, int x, Meter m, TimeSignatureRole role = TimeSignatureRole::kInitial,
            TimeSignatureDisplay display = TimeSignatureDisplay::kNumeric) {
    TimeSignature t;
    t.id = "T" + std::to_string(recognition.time_signatures.signatures.size() + 1);
    t.staff_index = staff_id;
    t.bounds = {x, static_cast<int>(at(staff_id).geometry.top), 16, 80};
    t.display = display;
    t.meter = m;
    t.status = TimeSignatureStatus::kRecognized;
    t.role = role;
    t.score = 0.9;
    recognition.time_signatures.signatures.push_back(t);
  }

  /// Notehead centred at (x, position) of class `head`.
  SymbolId head(int x, double position = 4, std::string head = "filled", int staff_id = 0) {
    const double y = yOf(staff_id, position);
    MusicalSymbol s = symbol(SymbolType::kNotehead, std::move(head), staff_id,
                             {x - 13, static_cast<int>(std::lround(y)) - 9, 26, 18});
    s.center = Point(x, y);
    s.original_center = s.center;
    graph().add(s);
    associate(s.id, staff_id, x);
    return s.id;
  }
  /// Stem on the right (up) or left (down) of the heads.
  SymbolId stem(std::vector<SymbolId> heads, bool up = true, bool ambiguous = false) {
    const auto* h = graph().find(heads.front());
    const int x = up ? h->bounds.x + h->bounds.width - 2 : h->bounds.x;
    const int y = up ? h->bounds.y - 60 : h->bounds.y + 9;
    MusicalSymbol s = symbol(SymbolType::kStem, up ? "up" : "down", h->staff_index, {x, y, 2, 70});
    graph().add(s);
    for (const auto& hd : heads) relate(hd, s.id, RelationshipKind::kNoteheadStem, ambiguous);
    return s.id;
  }
  /// Beam across `stems` at `y` (horizontal).
  SymbolId beam(std::vector<SymbolId> stems, int y, std::string subtype = "full") {
    int l = std::numeric_limits<int>::max(), r = 0;
    for (const auto& st : stems) {
      const auto* s = graph().find(st);
      l = std::min(l, s->bounds.x);
      r = std::max(r, s->bounds.x + s->bounds.width);
    }
    if (subtype == "partial") r = l + 14;
    MusicalSymbol b = symbol(SymbolType::kBeam, std::move(subtype), 0, {l, y - 3, std::max(6, r - l), 7});
    b.attributes = {{"left_x", static_cast<double>(l)},  {"left_y", static_cast<double>(y)},
                    {"right_x", static_cast<double>(r)}, {"right_y", static_cast<double>(y)},
                    {"level", 1.0}};
    graph().add(b);
    for (const auto& st : stems) relate(b.id, st, RelationshipKind::kBeamStem);
    return b.id;
  }
  SymbolId flag(const SymbolId& stem_id, int count, int dy = 0, std::string subtype = "") {
    const auto* s = graph().find(stem_id);
    static const char* kNames[] = {"unknown", "single", "double", "triple", "quadruple"};
    if (subtype.empty()) subtype = count >= 0 && count <= 4 ? kNames[count] : "unknown";
    MusicalSymbol f = symbol(SymbolType::kFlag, std::move(subtype), 0, {s->bounds.x, s->bounds.y + dy, 14, 30});
    if (count > 0) f.attributes = {{"count", static_cast<double>(count)}};
    graph().add(f);
    relate(f.id, stem_id, RelationshipKind::kFlagStem);
    return f.id;
  }
  SymbolId rest(int x, std::string type, int staff_id = 0) {
    MusicalSymbol s = symbol(SymbolType::kRest, std::move(type), staff_id,
                             {x - 7, static_cast<int>(yOf(staff_id, 4)) - 15, 14, 30});
    graph().add(s);
    associate(s.id, staff_id, x);
    return s.id;
  }
  /// Augmentation dot right of `target` (index k for second, third dots).
  SymbolId dot(const SymbolId& target, int k = 0, bool ambiguous = false, std::vector<SymbolId> also = {}) {
    const auto* t = graph().find(target);
    MusicalSymbol d = symbol(SymbolType::kAugmentationDot, "augmentation", t->staff_index,
                             {t->bounds.x + t->bounds.width + 6 + 10 * k, static_cast<int>(t->center.y) - 3, 6, 6});
    d.attributes = {{"order", static_cast<double>(k + 1)}};
    graph().add(d);
    auto kindOf = [](const SymbolId& s) {
      return s.type == SymbolType::kRest ? RelationshipKind::kAugmentationDotRest
                                         : RelationshipKind::kAugmentationDotNotehead;
    };
    relate(d.id, target, kindOf(target), ambiguous);
    for (const auto& o : also) relate(d.id, o, kindOf(o), ambiguous);
    return d.id;
  }
  /// Filled head + stem + `flags` flags (0 = quarter).
  SymbolId note(int x, int flags = 0, double position = 4, bool up = true) {
    const auto h = head(x, position);
    const auto s = stem({h}, up);
    if (flags > 0) flag(s, flags);
    return h;
  }

  MusicalContextResolutionResult context() const {
    auto r = MusicalContextResolver().resolve({{&staves, &measures, &recognition, &transform}});
    EXPECT_TRUE(r) << (r ? "" : r.error().describe());
    return r ? *r : MusicalContextResolutionResult{};
  }
  struct Out {
    PitchInterpretation notes;
    DurationInterpretation d;
    const NoteDuration& of(const SymbolId& id) const {
      if (const auto* n = notes.find(id); n && n->duration) return *n->duration;
      if (const auto* r = d.findRest(id)) return r->duration;
      ADD_FAILURE() << "no duration for " << id.str();
      static const NoteDuration kNone;
      return kNone;
    }
    const MeasureRhythm& measure(int index, int staff = 0) const {
      for (const auto& m : d.measures) {
        if (m.logical_index == index && m.staff_index == staff) return m;
      }
      ADD_FAILURE() << "no measure " << index;
      static const MeasureRhythm kNone;
      return kNone;
    }
  };
  Out interpret(const SymbolGraph* g = nullptr) const {
    const auto ctx = context();
    const SymbolGraph& graph = g ? *g : recognition.graph;
    Out o;
    auto p = interpretPitches(graph, staves, transform, 0, measures, &ctx, {});
    EXPECT_TRUE(p) << (p ? "" : p.error().describe());
    if (!p) return o;
    o.notes = std::move(p).value();
    auto d = interpretDurations(graph, staves, 0, measures, &ctx, o.notes, {});
    EXPECT_TRUE(d) << (d ? "" : d.error().describe());
    if (d) o.d = std::move(d).value();
    return o;
  }
};

bool hasWarning(const NoteDuration& d, std::string_view text) {
  return std::any_of(d.warnings.begin(), d.warnings.end(),
                     [&](const std::string& w) { return w.find(text) != std::string::npos; });
}
bool hasCandidate(const NoteDuration& d, NoteType t, int dots = -1) {
  return std::any_of(d.candidates.begin(), d.candidates.end(),
                     [&](const DurationCandidate& c) { return c.type == t && (dots < 0 || c.dots == dots); });
}

std::string edit(CorrectionEditor& ed, const std::string& request) {
  auto r = applyEditRequest(ed, request);
  EXPECT_TRUE(r.ok()) << (r.ok() ? "" : r.error().describe()) << "\n" << request;
  return request;
}
std::string overrideRequest(const SymbolId& id, NoteType t, int dots, bool verified_only,
                            std::optional<TupletRatio> tuplet = std::nullopt, bool full = false, int multi = 0) {
  std::string o = R"({"operations":[{"op":"update","id":")" + id.str() + R"(","attributes":{)";
  bool first = true;
  for (const auto& [k, v] : durationOverrideAttributes(t, dots, tuplet, full, verified_only, multi)) {
    o += std::string(first ? "" : ",") + "\"" + k + "\":" + std::to_string(v);
    first = false;
  }
  return o + "}}]}";
}
std::string clearRequest(const SymbolId& id) {
  std::string o = R"({"operations":[{"op":"update","id":")" + id.str() + R"(","attributes":{)";
  bool first = true;
  for (const auto& k : durationOverrideKeys()) {
    o += std::string(first ? "" : ",") + "\"" + k + "\":null";
    first = false;
  }
  return o + "}}]}";
}

}  // namespace

// --- arithmetic -------------------------------------------------------------------------------

TEST(DurationArithmetic, RationalsAreNormalisedAndExact) {
  EXPECT_EQ(R(2, 4), R(1, 2));
  EXPECT_EQ(R(3, -6), R(-1, 2));
  EXPECT_EQ(R(-3, -6).str(), "1/2");
  EXPECT_EQ(R(8, 2).str(), "4");
  EXPECT_FALSE(Rational::make(1, 0));
  EXPECT_EQ(*R(1, 3).plus(R(1, 6)), R(1, 2));
  EXPECT_EQ(*R(1, 2).minus(R(3, 4)), R(-1, 4));
  EXPECT_EQ(*R(3, 4).times(R(2, 3)), R(1, 2));
  EXPECT_EQ(*R(3, 2).dividedBy(R(3, 4)), R(2));
  EXPECT_FALSE(R(1).dividedBy(R(0)));
  EXPECT_LT(R(1, 3), R(1, 2));
  EXPECT_GT(R(7, 4), R(3, 2));
  EXPECT_DOUBLE_EQ(R(15, 8).value(), 1.875);
}

TEST(DurationArithmetic, OverflowIsReportedNotWrapped) {
  const auto big = R(std::numeric_limits<std::int64_t>::max());
  EXPECT_FALSE(big.times(R(2)));
  EXPECT_FALSE(big.plus(R(1)));
  EXPECT_FALSE(Rational::make(std::numeric_limits<std::int64_t>::min(), 1));
  // Large but representable denominators still add exactly.
  EXPECT_EQ(*R(1, 1LL << 40).plus(R(1, 1LL << 40)), R(1, 1LL << 39));
}

TEST(DurationArithmetic, NoteTypeValuesAndNames) {
  const std::vector<std::pair<NoteType, Rational>> expected{
      {NoteType::kBreve, R(8)},       {NoteType::kWhole, R(4)},       {NoteType::kHalf, R(2)},
      {NoteType::kQuarter, R(1)},     {NoteType::kEighth, R(1, 2)},   {NoteType::k16th, R(1, 4)},
      {NoteType::k32nd, R(1, 8)},     {NoteType::k64th, R(1, 16)},    {NoteType::k128th, R(1, 32)}};
  for (const auto& [t, v] : expected) {
    EXPECT_EQ(baseDuration(t), v) << toString(t);
    EXPECT_EQ(parseNoteType(toString(t)), t);
  }
  EXPECT_FALSE(parseNoteType("sixteenth"));
  EXPECT_EQ(noteTypeForLevels(0), NoteType::kQuarter);
  EXPECT_EQ(noteTypeForLevels(4), NoteType::k64th);
  EXPECT_FALSE(noteTypeForLevels(6));
  EXPECT_EQ(noteTypeOfRestClass("thirty_second"), NoteType::k32nd);
  EXPECT_FALSE(noteTypeOfRestClass("unknown"));
}

TEST(DurationArithmetic, DottedDurations) {
  EXPECT_EQ(*dottedDuration(R(1), 0), R(1));
  EXPECT_EQ(*dottedDuration(R(1), 1), R(3, 2));
  EXPECT_EQ(*dottedDuration(R(1), 2), R(7, 4));
  EXPECT_EQ(*dottedDuration(R(1), 3), R(15, 8));
  EXPECT_EQ(*dottedDuration(R(2), 1), R(3));
  EXPECT_EQ(*dottedDuration(R(1, 2), 1), R(3, 4));
  EXPECT_FALSE(dottedDuration(R(1), 4));
  EXPECT_FALSE(dottedDuration(R(1), -1));
}

TEST(DurationArithmetic, TupletRatios) {
  const auto third = *tupletDuration(R(1, 2), {3, 2});
  EXPECT_EQ(third, R(1, 3));
  EXPECT_EQ(*third.plus(third)->plus(third), R(1));  // three triplet eighths = one quarter
  EXPECT_EQ(*tupletDuration(R(1, 4), {5, 4}), R(1, 5));
  EXPECT_EQ(*tupletDuration(R(3, 4), {2, 3}), R(9, 8));  // duplet of dotted eighths
  EXPECT_FALSE(tupletDuration(R(1), {0, 2}));
  EXPECT_FALSE(tupletDuration(R(1), {3, 0}));
}

TEST(DurationArithmetic, MeasureCapacity) {
  EXPECT_EQ(*measureCapacity(2, 4), R(2));
  EXPECT_EQ(*measureCapacity(3, 4), R(3));
  EXPECT_EQ(*measureCapacity(4, 4), R(4));
  EXPECT_EQ(*measureCapacity(6, 8), R(3));
  EXPECT_EQ(*measureCapacity(9, 8), R(9, 2));
  EXPECT_EQ(*measureCapacity(12, 8), R(6));
  EXPECT_EQ(*measureCapacity(2, 2), R(4));  // cut time
  EXPECT_FALSE(measureCapacity(0, 4));
  EXPECT_FALSE(measureCapacity(3, 0));
}

TEST(DurationArithmetic, Labels) {
  EXPECT_EQ(durationLabel(NoteType::kQuarter, 0), "Quarter");
  EXPECT_EQ(durationLabel(NoteType::kQuarter, 1), "Dotted quarter");
  EXPECT_EQ(durationLabel(NoteType::kEighth, 2), "Double-dotted eighth");
  EXPECT_EQ(durationLabel(NoteType::k16th, 0), "Sixteenth");
  EXPECT_EQ(durationLabel(std::nullopt, 0), "Unknown");
}

// --- note types ----------------------------------------------------------------------------------

TEST(Duration, HeadStemAndFlagRules) {
  Score s;
  const auto whole = s.head(40, 4, "whole");
  const auto halfHead = s.head(80, 4, "half");
  s.stem({halfHead});
  const auto quarter = s.note(120);
  const auto down = s.note(160, 0, 6, false);  // stem direction does not matter
  const auto eighth = s.note(240, 1);
  const auto sixteenth = s.note(280, 2);
  const auto thirtySecond = s.note(320, 3);
  const auto sixtyFourth = s.note(360, 4);
  const auto o = s.interpret();
  EXPECT_EQ(o.of(whole).type, NoteType::kWhole);
  EXPECT_EQ(o.of(whole).status, DurationStatus::kResolved);
  EXPECT_EQ(o.of(halfHead).type, NoteType::kHalf);
  EXPECT_EQ(o.of(quarter).type, NoteType::kQuarter);
  EXPECT_EQ(o.of(down).type, NoteType::kQuarter);
  EXPECT_EQ(o.of(eighth).type, NoteType::kEighth);
  EXPECT_EQ(o.of(sixteenth).type, NoteType::k16th);
  EXPECT_EQ(o.of(thirtySecond).type, NoteType::k32nd);
  EXPECT_EQ(o.of(sixtyFourth).type, NoteType::k64th);
  EXPECT_EQ(*o.of(sixtyFourth).written, R(1, 16));
  EXPECT_EQ(o.of(eighth).flag_levels, 1);
  EXPECT_EQ(o.of(eighth).flags.size(), 1u);
  EXPECT_TRUE(o.of(eighth).stem.has_value());
}

TEST(Duration, StemlessHeadsAreNotAllWholeNotes) {
  Score s;
  const auto filled = s.head(40);          // stem missed: no duration
  const auto halfHead = s.head(80, 4, "half");
  const auto hollow = s.head(120, 4, "hollow");
  const auto o = s.interpret();
  EXPECT_EQ(o.of(filled).status, DurationStatus::kUnresolved);
  EXPECT_FALSE(o.of(filled).type.has_value());
  EXPECT_FALSE(o.of(filled).written.has_value());
  EXPECT_TRUE(hasCandidate(o.of(filled), NoteType::kQuarter));
  EXPECT_EQ(o.of(halfHead).status, DurationStatus::kUnresolved);
  EXPECT_TRUE(hasCandidate(o.of(halfHead), NoteType::kHalf));
  EXPECT_TRUE(hasCandidate(o.of(halfHead), NoteType::kWhole));
  EXPECT_EQ(o.of(hollow).type, NoteType::kWhole);
  EXPECT_EQ(o.of(hollow).status, DurationStatus::kAmbiguous);
  EXPECT_TRUE(hasCandidate(o.of(hollow), NoteType::kHalf));
}

TEST(Duration, AmbiguousNoteheadKeepsAlternatives) {
  Score s;
  const auto h = s.head(60);
  s.stem({h});
  {
    MusicalSymbol m = *s.graph().find(h);
    m.status = RecognitionStatus::kAmbiguous;
    m.alternatives = {{"half", 0.4}};
    s.graph().replace(m);
  }
  const auto o = s.interpret();
  EXPECT_EQ(o.of(h).type, NoteType::kQuarter);
  EXPECT_EQ(o.of(h).status, DurationStatus::kAmbiguous);
  EXPECT_TRUE(hasCandidate(o.of(h), NoteType::kHalf));
}

// --- beams and flags ------------------------------------------------------------------------

TEST(Duration, BeamLevelsAreCountedPerStem) {
  Score s;
  std::vector<SymbolId> heads, stems;
  for (int i = 0; i < 4; ++i) {
    heads.push_back(s.head(40 + 30 * i));
    stems.push_back(s.stem({heads.back()}));
  }
  s.beam(stems, 92);                          // primary beam over the group
  s.beam({stems[2], stems[3]}, 107);          // second beam on the last two only
  const auto o = s.interpret();
  EXPECT_EQ(o.of(heads[0]).type, NoteType::kEighth);
  EXPECT_EQ(o.of(heads[1]).type, NoteType::kEighth);
  EXPECT_EQ(o.of(heads[2]).type, NoteType::k16th);
  EXPECT_EQ(o.of(heads[3]).type, NoteType::k16th);
  EXPECT_EQ(o.of(heads[3]).beam_levels, 2);
  EXPECT_EQ(o.of(heads[0]).beams.size(), 1u);
}

TEST(Duration, TripleAndQuadrupleBeams) {
  Score s;
  const auto a = s.head(40), b = s.head(80);
  const auto sa = s.stem({a}), sb = s.stem({b});
  for (int k = 0; k < 3; ++k) s.beam({sa, sb}, 92 + 15 * k);
  const auto c = s.head(240), d = s.head(280);
  const auto sc = s.stem({c}), sd = s.stem({d});
  for (int k = 0; k < 4; ++k) s.beam({sc, sd}, 92 + 15 * k);
  const auto o = s.interpret();
  EXPECT_EQ(o.of(a).type, NoteType::k32nd);
  EXPECT_EQ(o.of(b).type, NoteType::k32nd);
  EXPECT_EQ(o.of(c).type, NoteType::k64th);
}

TEST(Duration, PartialBeamHookAddsALevelToItsStemOnly) {
  Score s;
  const auto a = s.head(40), b = s.head(80);
  const auto sa = s.stem({a}), sb = s.stem({b});
  s.beam({sa, sb}, 92);
  s.beam({sa}, 107, "partial");  // dotted-eighth + sixteenth pattern (hook on the first)
  const auto o = s.interpret();
  EXPECT_EQ(o.of(a).type, NoteType::k16th);
  EXPECT_EQ(o.of(b).type, NoteType::kEighth);
}

TEST(Duration, SplitBeamDetectionsAtOneHeightCountOnce) {
  Score s;
  const auto a = s.head(40), b = s.head(80), c = s.head(120);
  const auto sa = s.stem({a}), sb = s.stem({b}), sc = s.stem({c});
  s.beam({sa, sb}, 92);
  s.beam({sb, sc}, 93);  // the same beam detected in two pieces
  const auto o = s.interpret();
  EXPECT_EQ(o.of(b).type, NoteType::kEighth);
  EXPECT_EQ(o.of(b).beam_levels, 1);
  EXPECT_EQ(o.of(b).beams.size(), 2u);
  EXPECT_TRUE(hasWarning(o.of(b), "counted once"));
}

TEST(Duration, FlagAndBeamEvidenceIsNotDoubleCounted) {
  Score s;
  const auto a = s.head(40), b = s.head(80);
  const auto sa = s.stem({a}), sb = s.stem({b});
  s.beam({sa, sb}, 92);
  const auto* st = s.graph().find(sa);
  // A flag detection on the beam (the beam end misread as a flag).
  s.flag(sa, 1, 92 - st->bounds.y - 10);
  const auto o = s.interpret();
  EXPECT_EQ(o.of(a).type, NoteType::kEighth);
  EXPECT_EQ(o.of(a).status, DurationStatus::kResolved);
  EXPECT_TRUE(hasWarning(o.of(a), "counted once"));
}

TEST(Duration, SeparateBeamAndFlagIsAConflict) {
  Score s;
  const auto a = s.head(40), b = s.head(80);
  const auto sa = s.stem({a}), sb = s.stem({b});
  s.beam({sa, sb}, 50);
  s.flag(sa, 1, 40);  // far from the beam
  const auto o = s.interpret();
  EXPECT_EQ(o.of(a).type, NoteType::kEighth);
  EXPECT_EQ(o.of(a).status, DurationStatus::kAmbiguous);
  EXPECT_TRUE(hasCandidate(o.of(a), NoteType::k16th));
}

TEST(Duration, OverlappingFlagDetectionsCountOnce) {
  Score s;
  const auto h = s.head(60);
  const auto st = s.stem({h});
  s.flag(st, 2);
  s.flag(st, 1);  // the same flag found again (a part of it)
  const auto o = s.interpret();
  EXPECT_EQ(o.of(h).type, NoteType::k16th);
  EXPECT_TRUE(hasWarning(o.of(h), "overlapping flag"));
}

TEST(Duration, FlagWithUnknownCountIsAmbiguous) {
  Score s;
  const auto h = s.head(60);
  s.flag(s.stem({h}), 0, 0, "unknown");
  const auto o = s.interpret();
  EXPECT_EQ(o.of(h).status, DurationStatus::kAmbiguous);
  EXPECT_TRUE(hasWarning(o.of(h), "unknown number"));
}

TEST(Duration, TooManyLevelsAreUnsupported) {
  Score s;
  const auto h = s.head(60);
  const auto st = s.stem({h});
  s.flag(st, 4);
  s.flag(st, 2, 45);  // separate: 6 levels
  const auto o = s.interpret();
  EXPECT_EQ(o.of(h).status, DurationStatus::kUnsupported);
  EXPECT_FALSE(o.of(h).written.has_value());
}

TEST(Duration, ChordSharesStemEvidenceAndIsOneEvent) {
  Score s;
  const auto low = s.head(60, 2), high = s.head(60, 6);
  const auto st = s.stem({low, high});
  s.flag(st, 1);
  s.note(110, 1);
  s.note(150);
  s.note(180);  // chord 1/2 + 1/2 + 1 + 1 = 3 of 4
  const auto o = s.interpret();
  EXPECT_EQ(o.of(low).type, NoteType::kEighth);
  EXPECT_EQ(o.of(high).type, NoteType::kEighth);
  EXPECT_EQ(o.of(low).stem, o.of(high).stem);
  const auto& m = o.measure(1);
  EXPECT_EQ(m.notes, 5);
  EXPECT_EQ(m.events, 4);  // chord counted once
  ASSERT_TRUE(m.total.has_value());
  EXPECT_EQ(*m.total, R(3));
}

TEST(Duration, UncertainStemAssociationWeakensTheReading) {
  Score s;
  const auto h = s.head(60);
  s.stem({h}, true, true);
  const auto o = s.interpret();
  EXPECT_EQ(o.of(h).type, NoteType::kQuarter);
  EXPECT_EQ(o.of(h).status, DurationStatus::kAmbiguous);
  EXPECT_TRUE(hasWarning(o.of(h), "uncertain"));
}

// --- augmentation dots ----------------------------------------------------------------------

TEST(Duration, SingleDoubleAndTripleDots) {
  Score s;
  const auto a = s.note(40);
  s.dot(a);
  const auto b = s.note(100);
  s.dot(b);
  s.dot(b, 1);
  const auto c = s.note(160, 1);
  for (int k = 0; k < 3; ++k) s.dot(c, k);
  const auto o = s.interpret();
  EXPECT_EQ(o.of(a).dots, 1);
  EXPECT_EQ(*o.of(a).base, R(1));
  EXPECT_EQ(*o.of(a).written, R(3, 2));
  EXPECT_EQ(o.of(a).label(), "Dotted quarter");
  EXPECT_EQ(*o.of(b).written, R(7, 4));
  EXPECT_EQ(o.of(b).dot_symbols.size(), 2u);
  EXPECT_EQ(o.of(c).type, NoteType::kEighth);  // base type kept apart from the dots
  EXPECT_EQ(*o.of(c).written, R(15, 16));
  EXPECT_EQ(*o.of(c).effective, R(15, 16));
}

TEST(Duration, MoreThanThreeDotsAreUnsupported) {
  Score s;
  const auto a = s.note(40);
  for (int k = 0; k < 4; ++k) s.dot(a, k);
  const auto o = s.interpret();
  EXPECT_EQ(o.of(a).status, DurationStatus::kUnsupported);
  EXPECT_EQ(o.of(a).dots, 4);
  EXPECT_FALSE(o.of(a).written.has_value());
}

TEST(Duration, AmbiguousDotIsPreservedAsACandidate) {
  Score s;
  const auto a = s.note(40), b = s.note(80);
  const auto d = s.dot(a, 0, true, {b});
  const auto o = s.interpret();
  for (const auto& id : {a, b}) {
    EXPECT_EQ(o.of(id).status, DurationStatus::kAmbiguous) << id.str();
    EXPECT_EQ(o.of(id).dots, 0);
    EXPECT_TRUE(hasCandidate(o.of(id), NoteType::kQuarter, 1)) << id.str();
    EXPECT_TRUE(hasWarning(o.of(id), d.str()));
  }
}

TEST(Duration, DotAmbiguousWithinOneChordDotsTheChord) {
  Score s;
  const auto low = s.head(60, 3), high = s.head(60, 5);
  s.stem({low, high});
  s.dot(low, 0, true, {high});
  const auto o = s.interpret();
  EXPECT_EQ(o.of(low).dots, 1);
  EXPECT_EQ(o.of(high).dots, 1);
  EXPECT_EQ(o.of(low).status, DurationStatus::kResolved);
}

TEST(Duration, ChordNoteheadsShareTheDotsOfTheirStem) {
  Score s;
  const auto low = s.head(60, 2), high = s.head(60, 6);
  s.stem({low, high});
  s.dot(high);  // engraved for the top note only (spaces differ)
  const auto o = s.interpret();
  EXPECT_EQ(o.of(high).dots, 1);
  EXPECT_EQ(o.of(low).dots, 1);
  EXPECT_TRUE(hasWarning(o.of(low), "another notehead of the chord"));
}

// --- rests -------------------------------------------------------------------------------------

TEST(Duration, RestTypesAndDottedRests) {
  Score s(std::nullopt);
  const std::vector<std::pair<std::string, Rational>> types{
      {"whole", R(4)}, {"half", R(2)}, {"quarter", R(1)}, {"eighth", R(1, 2)},
      {"sixteenth", R(1, 4)}, {"thirty_second", R(1, 8)}};
  std::vector<SymbolId> ids;
  int x = 40;
  for (const auto& t : types) {
    ids.push_back(s.rest(x, t.first));
    x += 25;
  }
  const auto unknown = s.rest(250, "unknown");
  const auto dotted = s.rest(300, "eighth");
  s.dot(dotted);
  const auto o = s.interpret();
  for (std::size_t i = 0; i < types.size(); ++i) {
    EXPECT_EQ(*o.of(ids[i]).written, types[i].second) << types[i].first;
    EXPECT_FALSE(o.of(ids[i]).full_measure);  // not alone in its measure
  }
  EXPECT_EQ(o.of(unknown).status, DurationStatus::kUnresolved);
  EXPECT_EQ(o.of(dotted).dots, 1);
  EXPECT_EQ(*o.of(dotted).written, R(3, 4));
  // Rests never become pitched notes.
  for (const auto& n : o.notes.notes) EXPECT_NE(n.notehead.type, SymbolType::kRest);
  EXPECT_EQ(o.d.rests.size(), types.size() + 2);
}

TEST(Duration, FullMeasureRestTakesTheMeasureCapacity) {
  for (const auto& [meter, capacity] : {std::pair{Meter{3, 4}, R(3)}, std::pair{Meter{6, 8}, R(3)},
                                        std::pair{Meter{4, 4}, R(4)}, std::pair{Meter{12, 8}, R(6)}}) {
    Score s(meter);
    const auto r = s.rest(100, "whole");
    const auto o = s.interpret();
    EXPECT_TRUE(o.of(r).full_measure) << meter.str();
    EXPECT_EQ(o.of(r).status, DurationStatus::kResolved);
    ASSERT_TRUE(o.of(r).written.has_value());
    EXPECT_EQ(*o.of(r).written, capacity) << meter.str();
    EXPECT_EQ(o.measure(1).status, "complete") << meter.str();
  }
}

TEST(Duration, FullMeasureRestWithUnknownMeterIsNeverAssumed44) {
  Score s(std::nullopt);
  const auto r = s.rest(100, "whole");
  const auto o = s.interpret();
  EXPECT_TRUE(o.of(r).full_measure);
  EXPECT_EQ(o.of(r).status, DurationStatus::kUnresolved);
  EXPECT_FALSE(o.of(r).written.has_value());
  EXPECT_TRUE(hasWarning(o.of(r), "time signature unknown"));
}

TEST(Duration, MultiMeasureRestIsADistinctRepresentation) {
  Score s(Meter{3, 4});
  const auto r = s.rest(100, "whole");
  CorrectionEditor ed(s.graph(), {0, s.transform, s.staves});
  edit(ed, overrideRequest(r, NoteType::kWhole, 0, false, std::nullopt, true, 8));
  const auto o = s.interpret(&ed.graph());
  EXPECT_EQ(o.of(r).multi_measure_count, 8);
  EXPECT_EQ(*o.of(r).written, R(24));
  EXPECT_EQ(o.measure(1).status, "complete");
  // A multi-measure count on a note is refused (kept as a warning).
  const auto n = s.note(500);
  CorrectionEditor ed2(s.graph(), {0, s.transform, s.staves});
  edit(ed2, overrideRequest(n, NoteType::kQuarter, 0, false, std::nullopt, false, 4));
  const auto o2 = s.interpret(&ed2.graph());
  EXPECT_FALSE(o2.of(n).multi_measure_count.has_value());
  EXPECT_TRUE(hasWarning(o2.of(n), "multi-measure"));
}

// --- meters and measure diagnostics --------------------------------------------------------

TEST(Duration, MeasureStatusAgainstTheMeter) {
  Score s(Meter{4, 4});
  for (int x : {40, 80, 120, 160}) s.note(x);       // complete
  for (int x : {240, 290, 340}) s.note(x);          // incomplete
  for (int x : {420, 450, 480, 510, 540}) s.note(x);  // overfilled (stems up: one voice)
  const auto o = s.interpret();
  EXPECT_EQ(o.measure(1).status, "complete");
  EXPECT_EQ(*o.measure(1).capacity, R(4));
  EXPECT_EQ(o.measure(2).status, "incomplete");
  EXPECT_EQ(*o.measure(2).total, R(3));
  EXPECT_EQ(o.measure(3).status, "overfilled");
  EXPECT_EQ(*o.measure(3).total, R(5));
  EXPECT_EQ(o.measure(4).status, "empty");
  // Durations are never forced to fit.
  for (const auto& n : o.notes.notes) EXPECT_EQ(*n.duration->written, R(1));
}

TEST(Duration, CompoundAndSimpleMeters) {
  struct Case {
    Meter meter;
    std::vector<int> dots;  // dotted quarters (1) or quarters (0)
  };
  for (const auto& c : {Case{{2, 4}, {0, 0}}, Case{{3, 4}, {0, 0, 0}}, Case{{6, 8}, {1, 1}},
                        Case{{9, 8}, {1, 1, 1}}, Case{{12, 8}, {1, 1, 1, 1}}}) {
    Score s(c.meter);
    int x = 50;
    for (int d : c.dots) {
      const auto h = s.note(x);
      if (d) s.dot(h);
      x += 35;
    }
    const auto o = s.interpret();
    EXPECT_EQ(o.measure(1).status, "complete") << c.meter.str();
    EXPECT_EQ(*o.measure(1).capacity, *measureCapacity(c.meter.numerator, c.meter.denominator));
  }
}

TEST(Duration, CommonAndCutTimeUseTheirResolvedMeters) {
  Score common(std::nullopt);
  common.time(0, 30, {4, 4}, TimeSignatureRole::kInitial, TimeSignatureDisplay::kCommon);
  common.rest(100, "whole");
  EXPECT_EQ(*common.interpret().measure(1).capacity, R(4));
  Score cut(std::nullopt);
  cut.time(0, 30, {2, 2}, TimeSignatureRole::kInitial, TimeSignatureDisplay::kCut);
  const auto h = cut.head(60, 4, "half");
  cut.stem({h});
  const auto h2 = cut.head(120, 4, "half");
  cut.stem({h2});
  const auto o = cut.interpret();
  EXPECT_EQ(*o.measure(1).capacity, R(4));
  EXPECT_EQ(o.measure(1).status, "complete");
}

TEST(Duration, MeterChangeAppliesFromItsMeasure) {
  Score s(Meter{4, 4});
  s.time(0, 205, {3, 4}, TimeSignatureRole::kChange);
  const auto r1 = s.rest(100, "whole");
  const auto r2 = s.rest(320, "whole");
  const auto o = s.interpret();
  EXPECT_EQ(*o.of(r1).written, R(4));
  EXPECT_EQ(*o.of(r2).written, R(3));
  EXPECT_EQ(*o.measure(2).capacity, R(3));
}

TEST(Duration, UnknownMeterGivesNoCapacity) {
  Score s(std::nullopt);
  s.note(60);
  s.note(120);
  const auto o = s.interpret();
  EXPECT_FALSE(o.measure(1).capacity.has_value());
  EXPECT_EQ(o.measure(1).status, "unknown_meter");
  EXPECT_EQ(*o.measure(1).total, R(2));
}

TEST(Duration, PickupMeasureIsReportedNotCorrected) {
  Score s(Meter{4, 4});
  s.measures.measures.front().possible_pickup = true;
  s.note(150);
  const auto o = s.interpret();
  EXPECT_EQ(o.measure(1).status, "incomplete");
  EXPECT_TRUE(o.measure(1).possible_pickup);
  EXPECT_NE(o.measure(1).warnings.front().find("pickup"), std::string::npos);
}

// Step 17: simultaneous events are no longer left unsummed; they are
// separated into voices, each checked on its own.
TEST(Duration, SimultaneousEventsAreSplitIntoVoices) {
  Score s(Meter{4, 4});
  const auto a = s.head(60, 6), b = s.head(62, 0);
  s.stem({a}, true);
  s.stem({b}, false);  // two voices at one position
  s.note(120);
  const auto o = s.interpret();
  const auto& m = o.measure(1);
  EXPECT_TRUE(m.simultaneous);
  ASSERT_EQ(m.voices.size(), 2u);
  EXPECT_EQ(m.voices[0].voice, 1);
  EXPECT_EQ(*m.voices[0].end, R(2));
  EXPECT_EQ(m.voices[1].voice, 2);
  EXPECT_EQ(*m.voices[1].end, R(1));
  EXPECT_EQ(m.status, "incomplete");  // neither voice fills 4/4
  EXPECT_EQ(*m.total, R(2));          // the latest voice end, never a sum over voices
  EXPECT_EQ(o.d.eventOfSymbol(a)->onset, R(0));
  EXPECT_EQ(o.d.eventOfSymbol(b)->onset, R(0));
}

TEST(Duration, OverfilledWithStemsBothWaysIsTreatedAsPolyphony) {
  Score s(Meter{2, 4});
  const auto low = s.head(50, 0, "half");
  s.stem({low}, false);
  const auto q1 = s.note(100, 0, 7, true);
  const auto q2 = s.note(150, 0, 7, true);
  const auto o = s.interpret();
  const auto& m = o.measure(1);
  ASSERT_EQ(m.voices.size(), 2u);
  EXPECT_EQ(m.status, "complete");  // voice 1: two quarters, voice 2: one half
  EXPECT_EQ(o.d.eventOfSymbol(low)->voice, 2);
  EXPECT_EQ(o.d.eventOfSymbol(q1)->voice, 1);
  EXPECT_EQ(*o.d.eventOfSymbol(q2)->onset, R(1));
}

TEST(Duration, UnresolvedEventsBlockTheTotal) {
  Score s(Meter{4, 4});
  s.note(60);
  s.head(120);  // no stem
  const auto o = s.interpret();
  EXPECT_EQ(o.measure(1).status, "unresolved_events");
  EXPECT_EQ(o.measure(1).unresolved, 1);
  EXPECT_FALSE(o.measure(1).total.has_value());
}

// --- tuplets ---------------------------------------------------------------------------------

TEST(Duration, TupletsAreNeverInvented) {
  Score s(Meter{2, 4});
  for (int x : {40, 70, 100}) s.note(x, 1);  // three beamed-like eighths: a triplet?
  s.note(150);
  const auto o = s.interpret();
  for (const auto& n : o.notes.notes) EXPECT_FALSE(n.duration->tuplet.has_value());
  EXPECT_EQ(o.measure(1).status, "overfilled");  // 5/2 of 2: reported, never fitted
}

TEST(Duration, ManualTupletGivesTheEffectiveDuration) {
  Score s(Meter{2, 4});
  std::vector<SymbolId> eighths;
  for (int x : {40, 70, 100}) eighths.push_back(s.note(x, 1));
  s.note(150);
  CorrectionEditor ed(s.graph(), {0, s.transform, s.staves});
  for (const auto& e : eighths) edit(ed, overrideRequest(e, NoteType::kEighth, 0, false, TupletRatio{3, 2}));
  const auto o = s.interpret(&ed.graph());
  EXPECT_EQ(*o.of(eighths[0]).written, R(1, 2));
  EXPECT_EQ(*o.of(eighths[0]).effective, R(1, 3));
  EXPECT_EQ((o.of(eighths[0]).tuplet), (TupletRatio{3, 2}));
  EXPECT_EQ(o.measure(1).status, "complete");
  EXPECT_EQ(*o.measure(1).total, R(2));
}

// --- manual corrections -------------------------------------------------------------------

TEST(Duration, OverrideVerificationRemovalUndoRedo) {
  Score s;
  const auto h = s.note(60);
  CorrectionEditor ed(s.graph(), {0, s.transform, s.staves});
  edit(ed, overrideRequest(h, NoteType::kHalf, 1, false));
  auto o = s.interpret(&ed.graph());
  EXPECT_EQ(o.of(h).type, NoteType::kHalf);
  EXPECT_EQ(*o.of(h).written, R(3));
  EXPECT_EQ(o.of(h).source, DurationSource::kManualOverride);
  EXPECT_TRUE(o.of(h).manual_override);
  EXPECT_EQ(o.of(h).automatic_label, "Quarter");
  // Graphical evidence is kept apart from the override.
  EXPECT_TRUE(o.of(h).stem.has_value());
  edit(ed, clearRequest(h));
  o = s.interpret(&ed.graph());
  EXPECT_EQ(o.of(h).type, NoteType::kQuarter);
  EXPECT_EQ(o.of(h).source, DurationSource::kAutomatic);
  ASSERT_TRUE(ed.undo());
  EXPECT_EQ(s.interpret(&ed.graph()).of(h).type, NoteType::kHalf);
  ASSERT_TRUE(ed.redo());
  EXPECT_EQ(s.interpret(&ed.graph()).of(h).type, NoteType::kQuarter);
}

TEST(Duration, VerificationSurvivesNewEvidenceWithAWarning) {
  Score s;
  const auto h = s.head(60);
  const auto st = s.stem({h});
  CorrectionEditor ed(s.graph(), {0, s.transform, s.staves});
  edit(ed, overrideRequest(h, NoteType::kQuarter, 0, true));
  auto o = s.interpret(&ed.graph());
  EXPECT_EQ(o.of(h).source, DurationSource::kVerified);
  EXPECT_TRUE(o.of(h).verified);
  EXPECT_FALSE(o.of(h).manual_override);
  // A flag added later (graphical correction) does not change the verified value.
  const std::string addFlag = R"({"operations":[{"op":"add","type":"flag","subtype":"single","space":"processed",)"
                              R"("bounds":{"x":)" + std::to_string(s.graph().find(st)->bounds.x) +
                              R"(,"y":80,"width":14,"height":30},"attributes":{"count":1}},)"
                              R"({"op":"relate","from":"$0","to":")" + st.str() + R"("}]})";
  edit(ed, addFlag);
  o = s.interpret(&ed.graph());
  EXPECT_EQ(o.of(h).type, NoteType::kQuarter);
  EXPECT_EQ(o.of(h).automatic_label, "Eighth");
  EXPECT_TRUE(hasWarning(o.of(h), "verified as Quarter"));
}

TEST(Duration, DotCorrectionsRecalculateTheDuration) {
  Score s;
  const auto h = s.note(60);
  CorrectionEditor ed(s.graph(), {0, s.transform, s.staves});
  const auto* hd = ed.graph().find(h);
  const std::string add = R"({"operations":[{"op":"add","type":"augmentation_dot","subtype":"augmentation",)"
                          R"("space":"processed","bounds":{"x":)" + std::to_string(hd->bounds.x + hd->bounds.width + 6) +
                          R"(,"y":)" + std::to_string(static_cast<int>(hd->center.y) - 3) +
                          R"(,"width":6,"height":6}},{"op":"relate","from":"$0","to":")" + h.str() + R"("}]})";
  edit(ed, add);
  auto o = s.interpret(&ed.graph());
  EXPECT_EQ(o.of(h).dots, 1);
  ASSERT_EQ(o.of(h).dot_symbols.size(), 1u);
  const auto dot = o.of(h).dot_symbols.front();
  edit(ed, R"({"operations":[{"op":"delete","id":")" + dot.str() + R"("}]})");
  o = s.interpret(&ed.graph());
  EXPECT_EQ(o.of(h).dots, 0);
  ASSERT_TRUE(ed.undo());
  EXPECT_EQ(s.interpret(&ed.graph()).of(h).dots, 1);
}

TEST(Duration, InvalidManualDurationsAreIgnored) {
  Score s;
  const auto h = s.note(60);
  CorrectionEditor ed(s.graph(), {0, s.transform, s.staves});
  edit(ed, R"({"operations":[{"op":"update","id":")" + h.str() +
               R"(","attributes":{"duration_type":42,"duration_override":1,"duration_verified":1}}]})");
  auto o = s.interpret(&ed.graph());
  EXPECT_EQ(o.of(h).type, NoteType::kQuarter);
  EXPECT_EQ(o.of(h).source, DurationSource::kAutomatic);
  EXPECT_TRUE(hasWarning(o.of(h), "invalid manual duration"));
  edit(ed, R"({"operations":[{"op":"update","id":")" + h.str() +
               R"(","attributes":{"duration_type":3,"duration_tuplet_actual":3,"duration_override":1}}]})");
  o = s.interpret(&ed.graph());
  EXPECT_TRUE(hasWarning(o.of(h), "tuplet"));
}

TEST(Duration, OverridePersistsThroughSerializationAndReprocessing) {
  Score s;
  const auto a = s.note(60), b = s.note(120);
  CorrectionEditor ed(s.graph(), {0, s.transform, s.staves});
  edit(ed, overrideRequest(a, NoteType::kEighth, 2, false));
  edit(ed, overrideRequest(b, NoteType::kQuarter, 0, true));
  const std::string json = correctionSetToJson(exportCorrections(ed), 1);
  auto set = parseCorrectionSet(json);
  ASSERT_TRUE(set) << set.error().describe();
  CorrectionEditor rerun(s.graph(), {0, s.transform, s.staves});
  reconcileCorrections(rerun, *set);
  const auto o = s.interpret(&rerun.graph());
  EXPECT_EQ(o.of(a).label(), "Double-dotted eighth");
  EXPECT_EQ(*o.of(a).written, R(7, 8));
  EXPECT_EQ(o.of(b).source, DurationSource::kVerified);
  std::set<std::string> ids;
  for (const auto& n : o.notes.notes) EXPECT_TRUE(ids.insert(n.id).second) << n.id;
  EXPECT_EQ(o.notes.notes.size(), 2u);
}

// --- step 15 compatibility and exports ----------------------------------------------------

TEST(Duration, PitchAndDurationAreResolvedIndependently) {
  Score s;
  const auto noStem = s.head(60, 4);    // B4, duration unresolved
  const auto timed = s.note(120, 1, 4);
  const auto o = s.interpret();
  const auto* n1 = o.notes.find(noStem);
  ASSERT_NE(n1, nullptr);
  EXPECT_EQ(n1->status, PitchStatus::kResolved);
  EXPECT_EQ(n1->name, "B4");
  EXPECT_EQ(n1->duration->status, DurationStatus::kUnresolved);
  EXPECT_EQ(n1->id, "note_" + noStem.str());  // step 15 ids unchanged

  // No clef: pitch unresolved, duration still resolved.
  Score t;
  t.graph().remove(t.graph().ofType(SymbolType::kClef).front()->id);
  const auto h = t.note(120, 1);
  const auto o2 = t.interpret();
  EXPECT_EQ(o2.notes.find(h)->status, PitchStatus::kUnresolved);
  EXPECT_EQ(o2.of(h).type, NoteType::kEighth);
  EXPECT_EQ(o2.of(h).status, DurationStatus::kResolved);
  (void)timed;
}

TEST(Duration, ExportsCarryTheDurationObject) {
  Score s(Meter{3, 4});
  const auto h = s.note(60);
  s.dot(h);
  s.rest(140, "quarter");
  s.rest(180, "sixteenth");
  const auto o = s.interpret();
  auto notes = parseJson(interpretedNotesToJson(o.notes));
  ASSERT_TRUE(notes);
  const auto& d = (*notes)["notes"].items()[0]["duration"];
  EXPECT_EQ(d["type"].asString(), "quarter");
  EXPECT_EQ(d["dots"].asInt(), 1);
  EXPECT_EQ(d["unit"].asString(), "quarter_note");
  EXPECT_EQ(d["written"]["numerator"].asInt(), 3);
  EXPECT_EQ(d["written"]["denominator"].asInt(), 2);
  EXPECT_EQ(d["base"]["numerator"].asInt(), 1);
  EXPECT_TRUE(d["tuplet"].isNull());
  EXPECT_EQ(d["status"].asString(), "resolved");
  EXPECT_EQ(d["augmentation_dot_ids"].items().size(), 1u);

  auto rests = parseJson(interpretedRestsToJson(o.d));
  ASSERT_TRUE(rests);
  EXPECT_EQ((*rests)["rests"].items().size(), 2u);
  EXPECT_EQ((*rests)["rests"].items()[1]["duration"]["type"].asString(), "16th");

  auto rhythm = parseJson(measureRhythmReportToJson(o.d));
  ASSERT_TRUE(rhythm);
  EXPECT_EQ((*rhythm)["measures"].items()[0]["status"].asString(), "incomplete");  // 3/2 + 1 + 1/4 of 3
  EXPECT_EQ((*rhythm)["measures"].items()[0]["total"]["numerator"].asInt(), 11);

  auto report = parseJson(durationReportToJson(o.notes, o.d));
  ASSERT_TRUE(report);
  EXPECT_EQ((*report)["note_count"].asInt(), 1);
  EXPECT_EQ((*report)["rest_count"].asInt(), 2);

  // Unified musical data: measures with contexts, events in graphical order.
  const auto ctx = s.context();
  auto data = parseJson(musicalDataToJson(s.staves, s.measures, &ctx, o.notes, o.d));
  ASSERT_TRUE(data);
  const auto& m = (*data)["systems"].items()[0]["staves"].items()[0]["measures"].items()[0];
  EXPECT_EQ(m["clef"].asString(), "treble");
  EXPECT_EQ(m["time_signature"]["numerator"].asInt(), 3);
  const auto& ev = m["events"];
  ASSERT_EQ(ev.items().size(), 3u);
  EXPECT_EQ(ev.items()[0]["kind"].asString(), "note");
  EXPECT_EQ(ev.items()[0]["pitch"]["step"].asString(), "B");
  EXPECT_EQ(ev.items()[1]["kind"].asString(), "rest");
  // Step 17: the rest follows the dotted quarter in voice 1.
  EXPECT_EQ(ev.items()[1]["voice"].asInt(), 1);
  EXPECT_EQ(ev.items()[1]["onset"]["numerator"].asInt(), 3);
  EXPECT_EQ(ev.items()[1]["onset"]["denominator"].asInt(), 2);
  EXPECT_TRUE(ev.items()[0]["chord_id"].isNull());
  EXPECT_EQ((*rhythm)["measures"].items()[0]["voices"].items().size(), 1u);

  auto cands = parseJson(durationCandidatesToJson(o.notes, o.d));
  ASSERT_TRUE(cands);
  EXPECT_TRUE((*cands)["events"].items().empty());
}

TEST(Duration, OverlayIsDrawn) {
  Score s;
  s.note(60);
  s.rest(140, "quarter");
  const auto o = s.interpret();
  OverlayBackground bg;
  bg.image = cv::Mat(400, 800, CV_8UC1, cv::Scalar(255));
  bg.is_binary = false;
  auto img = drawDurationOverlay(bg, o.notes, o.d, 20);
  ASSERT_TRUE(img) << img.error().describe();
  EXPECT_EQ(img->cols, 800);
  auto dots = drawAugmentationDotOverlay(bg, s.graph(), nullptr);
  ASSERT_TRUE(dots);
}

// --- rendered pages: dot detection and the pipeline ------------------------------------

TEST(AugmentationDots, DetectedAssociatedAndDistinguishedFromStaccatoAndRepeats) {
  LabeledScoreBuilder b(pageOptions(20, 1));
  const int d = 20;
  b.clef(0, 110, "treble");
  b.timeSignature(0, 110 + 3 * d, 4, 4);
  const int x1 = 110 + 7 * d, x2 = 110 + 12 * d, x3 = 110 + 17 * d, x4 = 110 + 22 * d, x5 = 110 + 27 * d;
  const int dotted = b.note(0, x1, 5, "filled", 1);   // space: dot beside the head
  b.augmentationDot(0, x1, 5);
  const int lineNote = b.note(0, x2, 4, "filled", 1);  // line: dot in the space above
  b.augmentationDot(0, x2, 4);
  const int staccato = b.note(0, x3, 5, "filled", 1);
  b.staccato(0, x3, 5, false);
  const int plain = b.note(0, x4, 5, "filled", 1);
  const int rest = b.rest(0, x5, "quarter");
  (void)rest;
  b.typedBarline(0, 110 + 31 * d, "repeat_end");
  const auto score = b.finish();
  Page page;
  page.image = score.image;
  auto r = OmrPipeline().processPage(page);
  ASSERT_TRUE(r) << r.error().describe();
  const auto& rec = r->recognition;
  ASSERT_NE(std::find(rec.stages_run.begin(), rec.stages_run.end(), RecognitionStage::kAugmentationDots),
            rec.stages_run.end());
  auto noteNear = [&](int id) -> const InterpretedNote* {
    const auto c = score.at(b.headsOf(id).front()).center;
    for (const auto& n : r->pitch.notes) {
      if (std::abs(n.center.x - c.x) < d / 2.0 && std::abs(n.center.y - c.y) < d / 4.0) return &n;
    }
    return nullptr;
  };
  for (int id : {dotted, lineNote, staccato, plain}) ASSERT_NE(noteNear(id), nullptr) << id;
  EXPECT_EQ(noteNear(dotted)->duration->dots, 1);
  EXPECT_EQ(noteNear(dotted)->duration->label(), "Dotted quarter");
  EXPECT_EQ(noteNear(lineNote)->duration->dots, 1);
  EXPECT_EQ(noteNear(staccato)->duration->dots, 0);
  EXPECT_EQ(noteNear(plain)->duration->dots, 0);
  EXPECT_EQ(rec.graph.count(SymbolType::kAugmentationDot), 2u);
  const bool staccatoRejected = std::any_of(rec.augmentation_dots.rejected.begin(), rec.augmentation_dots.rejected.end(),
                                            [](const RejectedDot& x) { return x.reason == "staccato_or_fermata"; });
  EXPECT_TRUE(staccatoRejected);
  // Durations travel with the pipeline result.
  EXPECT_FALSE(r->duration.measures.empty());
}

TEST(AugmentationDots, DisabledStageFindsNothing) {
  LabeledScoreBuilder b(pageOptions(20, 1));
  b.clef(0, 110, "treble");
  b.note(0, 250, 5, "filled", 1);
  b.augmentationDot(0, 250, 5);
  const auto score = b.finish();
  Page page;
  page.image = score.image;
  PipelineConfig cfg;
  cfg.recognition.augmentation_dots = false;
  auto r = OmrPipeline(cfg).processPage(page);
  ASSERT_TRUE(r) << r.error().describe();
  EXPECT_EQ(r->recognition.graph.count(SymbolType::kAugmentationDot), 0u);
}

TEST(AugmentationDots, ConfigValidation) {
  AugmentationDotConfig c;
  EXPECT_TRUE(c.validate());
  c.min_size = 0.9;  // above max_size
  EXPECT_FALSE(c.validate());
  DurationInterpretationConfig dc;
  EXPECT_TRUE(dc.validate());
  dc.simultaneous_overlap = 0;
  EXPECT_FALSE(dc.validate());
}

// --- Step 17: chords, voices and onsets ------------------------------------------------------

namespace {
const RhythmicEvent& eventOf(const Score::Out& o, const SymbolId& id) {
  const auto* e = o.d.eventOfSymbol(id);
  if (!e) {
    ADD_FAILURE() << "no event for " << id.str();
    static const RhythmicEvent kNone;
    return kNone;
  }
  return *e;
}
void setAttr(Score& s, const SymbolId& id, const std::string& key, double v) {
  MusicalSymbol sym = *s.graph().find(id);
  sym.attributes.emplace_back(key, v);
  s.graph().replace(sym);
}
}  // namespace

TEST(Chords, NoteheadsOnOneStemAreOneEventCountedOnce) {
  Score s(Meter{1, 4});
  // Two, three and four notes (one measure each would need more space: use
  // three measures of 1/4).
  const auto c1 = s.head(100, 0), c2 = s.head(100, 4);
  s.stem({c1, c2}, true);
  const auto t1 = s.head(300, 0), t2 = s.head(300, 2), t3 = s.head(300, 4);
  s.stem({t1, t2, t3}, false);
  const auto f1 = s.head(500, 0), f2 = s.head(500, 2), f3 = s.head(500, 4), f4 = s.head(500, 6);
  s.stem({f1, f2, f3, f4}, true);
  const auto o = s.interpret();
  EXPECT_EQ(eventOf(o, c1).notes.size(), 2u);
  EXPECT_EQ(eventOf(o, t2).notes.size(), 3u);
  EXPECT_EQ(eventOf(o, f4).notes.size(), 4u);
  EXPECT_EQ(eventOf(o, f4).chord_source, "stem");
  EXPECT_EQ(&eventOf(o, f1), &eventOf(o, f3));
  for (int m : {1, 2, 3}) {
    EXPECT_EQ(o.measure(m).status, "complete") << m;  // one quarter, not 2/3/4
    EXPECT_EQ(o.measure(m).events, 1) << m;
    ASSERT_EQ(o.measure(m).voices.size(), 1u);
  }
  // Lowest pitch first.
  const auto& ev = eventOf(o, t1);
  EXPECT_EQ(ev.noteheads.front(), t1);
  EXPECT_EQ(ev.noteheads.back(), t3);
}

TEST(Chords, AdjacentPitchesOnOneStemStayOneChord) {
  Score s(Meter{1, 4});
  // A second: the upper head is displaced to the right of the stem.
  const auto lower = s.head(100, 3), upper = s.head(124, 4);
  s.stem({lower, upper}, true);
  const auto o = s.interpret();
  EXPECT_EQ(&eventOf(o, lower), &eventOf(o, upper));
  EXPECT_EQ(o.measure(1).status, "complete");
}

TEST(Chords, StemlessWholeNotesAlignedFormAChordNotProximityAlone) {
  Score s(Meter{4, 4});
  const auto w1 = s.head(100, 0, "whole"), w2 = s.head(101, 4, "whole"), w3 = s.head(100, 8, "whole");
  // Stemmed heads close together but on two stems: not a chord.
  const auto a = s.head(300, 2), b = s.head(318, 6);
  s.stem({a}, true);
  s.stem({b}, true);
  const auto o = s.interpret();
  const auto& w = eventOf(o, w2);
  EXPECT_EQ(w.notes.size(), 3u);
  EXPECT_EQ(w.chord_source, "alignment");
  EXPECT_LT(w.chord_confidence, 1.0);
  EXPECT_EQ(&w, &eventOf(o, w1));
  EXPECT_EQ(&w, &eventOf(o, w3));
  EXPECT_EQ(o.measure(1).status, "complete");  // one whole, not three
  EXPECT_NE(&eventOf(o, a), &eventOf(o, b));
}

TEST(Chords, BeamedAndDottedChords) {
  Score s(Meter{3, 4});
  // Two beamed eighth chords, a dotted quarter chord and an eighth chord.
  const auto a1 = s.head(60, 0), a2 = s.head(60, 4);
  const auto st1 = s.stem({a1, a2}, true);
  const auto b1 = s.head(100, 2), b2 = s.head(100, 6);
  const auto st2 = s.stem({b1, b2}, true);
  s.beam({st1, st2}, 30);
  const auto d1 = s.head(140, 0), d2 = s.head(140, 4);
  s.stem({d1, d2}, true);
  s.dot(d1);
  s.dot(d2);
  const auto e1 = s.head(175, 2), e2 = s.head(175, 6);
  const auto st4 = s.stem({e1, e2}, true);
  s.flag(st4, 1);
  const auto o = s.interpret();
  EXPECT_EQ(eventOf(o, a2).notes.size(), 2u);
  EXPECT_EQ(*eventOf(o, b1).onset, R(1, 2));
  EXPECT_EQ(*eventOf(o, d1).duration, R(3, 2));
  EXPECT_EQ(*eventOf(o, e2).onset, R(5, 2));
  EXPECT_EQ(o.measure(1).status, "complete");
}

TEST(Voices, QuartersOverHalvesInFourFour) {
  Score s(Meter{4, 4});
  std::vector<SymbolId> up, down;
  for (int k = 0; k < 4; ++k) up.push_back(s.note(30 + 40 * k, 0, 7, true));
  for (int k = 0; k < 2; ++k) {
    const auto h = s.head(31 + 80 * k, 1, "half");
    s.stem({h}, false);
    down.push_back(h);
  }
  const auto o = s.interpret();
  const auto& m = o.measure(1);
  ASSERT_EQ(m.voices.size(), 2u);
  EXPECT_EQ(m.voices[0].status, "complete");
  EXPECT_EQ(m.voices[1].status, "complete");
  EXPECT_EQ(m.status, "complete");
  for (int k = 0; k < 4; ++k) {
    EXPECT_EQ(eventOf(o, up[k]).voice, 1);
    EXPECT_EQ(*eventOf(o, up[k]).onset, R(k));
  }
  EXPECT_EQ(eventOf(o, down[1]).voice, 2);
  EXPECT_EQ(*eventOf(o, down[1]).onset, R(2));
  EXPECT_EQ(eventOf(o, down[1]).voice_source, "stem");
}

TEST(Voices, EighthsOverASustainedNoteAndIndependentRests) {
  Score s(Meter{2, 4});
  std::vector<SymbolId> stems;
  std::vector<SymbolId> eighths;
  for (int k = 0; k < 4; ++k) {
    const auto h = s.head(30 + 30 * k, 7);
    eighths.push_back(h);
    stems.push_back(s.stem({h}, true));
  }
  s.beam(stems, 20);
  const auto held = s.head(31, 0, "half");
  s.stem({held}, false);
  const auto o = s.interpret();
  EXPECT_EQ(o.measure(1).status, "complete");
  EXPECT_EQ(*eventOf(o, eighths[3]).onset, R(3, 2));
  EXPECT_EQ(eventOf(o, held).voice, 2);
  // A rest below the staff middle alongside a voice-1 note goes to voice 2.
  Score r(Meter{2, 4});
  const auto n1 = r.note(40, 0, 7, true);
  r.note(100, 0, 7, true);
  MusicalSymbol low = r.symbol(SymbolType::kRest, "half", 0, {35, static_cast<int>(r.yOf(0, 1)) - 15, 14, 30});
  r.graph().add(low);
  r.associate(low.id, 0, 40);
  const auto ro = r.interpret();
  EXPECT_EQ(eventOf(ro, low.id).voice, 2);
  EXPECT_EQ(eventOf(ro, low.id).voice_source, "rest_position");
  EXPECT_EQ(eventOf(ro, n1).voice, 1);
  EXPECT_EQ(ro.measure(1).status, "complete");
}

TEST(Voices, ChordInOneVoiceSingleNotesInAnotherAndCrossing) {
  Score s(Meter{2, 4});
  // Voice 1: a half-note chord (up). Voice 2: two quarters (down) that cross
  // above the chord's lower note.
  const auto c1 = s.head(40, 2, "half"), c2 = s.head(40, 6, "half");
  s.stem({c1, c2}, true);
  const auto q1 = s.note(42, 0, 4, false), q2 = s.note(100, 0, 3, false);
  const auto o = s.interpret();
  EXPECT_EQ(eventOf(o, c1).voice, 1);
  EXPECT_EQ(eventOf(o, c1).notes.size(), 2u);
  EXPECT_EQ(eventOf(o, q1).voice, 2);
  EXPECT_EQ(*eventOf(o, q2).onset, R(1));
  EXPECT_EQ(o.measure(1).status, "complete");
}

TEST(Voices, ThreeAndFourVoicesAndNoFixedMaximum) {
  Score s(Meter{1, 4});
  // Four simultaneous stems: two up, two down, all quarters.
  const auto u1 = s.note(100, 0, 8, true), u2 = s.note(102, 0, 6, true);
  const auto d1 = s.note(101, 0, 2, false), d2 = s.note(103, 0, 0, false);
  const auto o = s.interpret();
  std::set<int> voices;
  for (const auto& id : {u1, u2, d1, d2}) voices.insert(eventOf(o, id).voice);
  EXPECT_EQ(voices, (std::set<int>{1, 2, 3, 4}));
  EXPECT_EQ(o.measure(1).voices.size(), 4u);
  EXPECT_EQ(o.measure(1).status, "complete");
  EXPECT_TRUE(eventOf(o, u2).voice_ambiguous);  // moved by overlap: uncertain
  // A manual voice beyond 4 is accepted.
  setAttr(s, u2, std::string(kVoiceAttr), 6);
  const auto m = s.interpret();
  EXPECT_EQ(eventOf(m, u2).voice, 6);
  EXPECT_EQ(eventOf(m, u2).voice_source, "manual");
  EXPECT_FALSE(eventOf(m, u2).voice_ambiguous);
}

TEST(Voices, ManualCorrectionsChordSeparationAndGroups) {
  Score s(Meter{2, 4});
  const auto a = s.head(60, 2), b = s.head(60, 6);
  s.stem({a, b}, true);
  s.note(120, 0, 4, true);
  auto o = s.interpret();
  EXPECT_EQ(o.measure(1).voices.size(), 1u);
  // Separate the upper note from the chord into voice 2.
  setAttr(s, b, std::string(kChordSeparateAttr), 1);
  setAttr(s, b, std::string(kVoiceAttr), 2);
  o = s.interpret();
  EXPECT_NE(&eventOf(o, a), &eventOf(o, b));
  EXPECT_EQ(eventOf(o, b).voice, 2);
  EXPECT_EQ(*eventOf(o, b).onset, R(0));
  EXPECT_EQ(o.measure(1).voices.size(), 2u);
  EXPECT_EQ(o.measure(1).voices[1].status, "incomplete");  // reported, not deleted
  bool warned = false;
  for (const auto& w : o.measure(1).warnings) warned |= w.find("voice 2 potentially incomplete") != std::string::npos;
  EXPECT_TRUE(warned);
  // A manual chord group joins two noteheads on different stems.
  Score g(Meter{1, 4});
  const auto x = g.note(100, 0, 2, true), y = g.note(130, 0, 6, true);
  setAttr(g, x, std::string(kEventChordAttr), 4242);
  setAttr(g, y, std::string(kEventChordAttr), 4242);
  const auto go = g.interpret();
  EXPECT_EQ(&eventOf(go, x), &eventOf(go, y));
  EXPECT_EQ(eventOf(go, x).chord_source, "manual");
  EXPECT_EQ(go.measure(1).status, "complete");
}

TEST(Voices, AmbiguousAssignmentKeepsNotesAndMisalignmentIsReported) {
  Score s(Meter{4, 4});
  // Two up-stem quarters at one x: the second moves to voice 3 (uncertain).
  const auto a = s.note(60, 0, 6, true), b = s.note(61, 0, 2, true);
  s.note(110, 0, 6, true);
  const auto o = s.interpret();
  EXPECT_NE(eventOf(o, a).voice, eventOf(o, b).voice);
  EXPECT_TRUE(eventOf(o, b).voice_ambiguous || eventOf(o, a).voice_ambiguous);
  int notes = 0;
  for (const auto& e : o.d.events) notes += static_cast<int>(e.notes.size());
  EXPECT_EQ(notes, 3);  // nothing dropped
  bool uncertain = false;
  for (const auto& w : o.measure(1).warnings) uncertain |= w.find("uncertain voice") != std::string::npos;
  EXPECT_TRUE(uncertain);
}

TEST(Voices, MeterChangeAndMonophonicMeasuresUnchanged) {
  Score s(Meter{4, 4});
  s.time(0, 205, {3, 4}, TimeSignatureRole::kChange);
  for (int k = 0; k < 4; ++k) s.note(30 + 40 * k);
  // Measure 2 (3/4): quarter + half in two voices at the start.
  const auto q = s.note(230, 0, 7, true);
  s.note(270, 0, 7, true);
  s.note(310, 0, 7, true);
  const auto h = s.head(231, 0, "half");
  s.stem({h}, false);
  const auto o = s.interpret();
  EXPECT_EQ(o.measure(1).status, "complete");
  ASSERT_EQ(o.measure(1).voices.size(), 1u);
  EXPECT_EQ(o.measure(1).voices[0].status, "complete");
  EXPECT_EQ(*o.measure(2).capacity, R(3));
  EXPECT_EQ(o.measure(2).voices[0].status, "complete");
  EXPECT_EQ(o.measure(2).voices[1].status, "incomplete");
  EXPECT_EQ(o.measure(2).status, "incomplete");
  EXPECT_EQ(eventOf(o, q).voice, 1);
  EXPECT_EQ(eventOf(o, h).voice, 2);
}

namespace {
std::size_t countOf(const std::string& s, const std::string& what) {
  std::size_t n = 0;
  for (auto p = s.find(what); p != std::string::npos; p = s.find(what, p + what.size())) ++n;
  return n;
}
MusicXmlExport exportScore(const Score& s, const Score::Out& o, MusicXmlOptions opt = {}) {
  const auto ctx = s.context();
  MusicXmlPageInput in;
  in.staves = &s.staves;
  in.measures = &s.measures;
  in.context = &ctx;
  in.notes = &o.notes;
  in.durations = &o.d;
  in.graph = &s.recognition.graph;
  auto r = exportMusicXml({in}, opt);
  EXPECT_TRUE(r) << (r ? "" : r.error().describe());
  return r ? *r : MusicXmlExport{};
}
}  // namespace

TEST(Voices, MusicXmlWritesVoicesBackupForwardStemsAndChords) {
  Score s(Meter{4, 4});
  // Voice 1: four quarters, the first a chord. Voice 2: a quarter rest-like
  // gap (starts on beat 2) then a dotted half.
  const auto c1 = s.head(30, 6), c2 = s.head(30, 8);
  s.stem({c1, c2}, true);
  for (int k = 1; k < 4; ++k) s.note(30 + 40 * k, 0, 7, true);
  const auto low = s.head(71, 0, "half");
  s.stem({low}, false);
  s.dot(low);
  const auto o = s.interpret();
  EXPECT_EQ(*eventOf(o, low).onset, R(1));  // aligned with the second quarter
  EXPECT_EQ(o.measure(1).status, "complete");
  const auto x = exportScore(s, o);
  const std::string& xml = x.musicxml;
  EXPECT_EQ(countOf(xml, "<chord/>"), 1u);
  EXPECT_EQ(countOf(xml, "<voice>2</voice>"), 2u);  // the forward and the note
  EXPECT_EQ(countOf(xml, "<backup>"), 1u);
  EXPECT_EQ(countOf(xml, "<forward>"), 1u);
  EXPECT_EQ(countOf(xml, "<stem>up</stem>"), 5u);  // 2 chord notes + 3 quarters
  EXPECT_EQ(countOf(xml, "<stem>down</stem>"), 1u);
  EXPECT_EQ(x.notes, 6);
  EXPECT_TRUE(x.omitted.empty());
  EXPECT_NE(x.source_map_json.find("\"voice\":2"), std::string::npos);
  // Voice colours only when asked for.
  EXPECT_EQ(countOf(xml, voiceColor(2)), 0u);
  MusicXmlOptions colored;
  colored.voice_colors = true;
  const auto cx = exportScore(s, o, colored);
  EXPECT_EQ(countOf(cx.musicxml, "color=\"" + voiceColor(2) + "\""), 1u);
  EXPECT_EQ(countOf(cx.musicxml, "color=\"" + voiceColor(1) + "\""), 5u);
  EXPECT_NE(voiceColor(1), voiceColor(2));
  // A monophonic measure is written as before: voice 1, no stems, no backup.
  Score m(Meter{2, 4});
  m.note(40);
  m.note(100);
  const auto mo = m.interpret();
  const auto mx = exportScore(m, mo);
  EXPECT_EQ(countOf(mx.musicxml, "<backup>"), 0u);
  EXPECT_EQ(countOf(mx.musicxml, "<stem>"), 0u);
  EXPECT_EQ(countOf(mx.musicxml, "<voice>1</voice>"), 2u);
}

TEST(Voices, StemlessChordIsExportedAsOneChord) {
  Score s(Meter{4, 4});
  s.head(100, 0, "whole");
  s.head(100, 4, "whole");
  const auto o = s.interpret();
  const auto x = exportScore(s, o);
  EXPECT_EQ(countOf(x.musicxml, "<chord/>"), 1u);
  EXPECT_EQ(countOf(x.musicxml, "<backup>"), 0u);
  EXPECT_TRUE(x.provisional_measures.empty());
}
