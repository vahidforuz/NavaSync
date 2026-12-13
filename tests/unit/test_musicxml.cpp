// Step 16.5.1: basic MusicXML export from the corrected native data.

#include <gtest/gtest.h>

#include <array>
#include <string>

#include "navasync/io/json_reader.hpp"
#include "navasync/notation/musicxml.hpp"

namespace navasync {
namespace {

int count(const std::string& s, const std::string& what) {
  int n = 0;
  for (auto p = s.find(what); p != std::string::npos; p = s.find(what, p + what.size())) ++n;
  return n;
}

/// One page with staves (one system unless stated) and measures.
struct Page {
  StaffDetectionResult staves;
  MeasureStructure measures;
  MusicalContextResolutionResult context;
  PitchInterpretation notes;
  DurationInterpretation durations;
  SymbolGraph graph;
  std::uint32_t next = 1;

  explicit Page(int staffCount = 1, int systems = 1) {
    for (int s = 0; s < staffCount * systems; ++s) {
      Staff st;
      st.index = s;
      st.system_index = s / staffCount;
      staves.staves.push_back(st);
    }
  }

  Measure& measure(const std::string& id, int staff, double left, double right, int system = 0,
                   const std::string& rhythm = "complete") {
    Measure m;
    m.id = id;
    m.logical_index = static_cast<int>(measures.measures.size()) + 1;
    m.system_index = system;
    m.staves = {staff};
    m.left.right = left;
    m.right.left = right;
    measures.measures.push_back(m);
    MeasureRhythm r;
    r.measure_id = id;
    r.staff_index = staff;
    r.status = rhythm;
    durations.measures.push_back(r);
    return measures.measures.back();
  }

  void ctx(int staff, const std::string& measure, double x, std::optional<std::string> clef, std::optional<int> fifths,
           std::optional<Meter> meter, TimeSignatureDisplay display = TimeSignatureDisplay::kNumeric) {
    MusicalContext c;
    c.id = "C" + std::to_string(context.contexts.size());
    c.staff_index = staff;
    c.measure_id = measure;
    c.x = x;
    c.clef = std::move(clef);
    c.fifths = fifths;
    c.meter = meter;
    if (meter) c.display = display;
    context.contexts.push_back(c);
    context.rebuildIndex();
  }

  static NoteDuration dur(NoteType t, int dots = 0, std::optional<TupletRatio> tuplet = std::nullopt,
                          DurationStatus status = DurationStatus::kResolved) {
    NoteDuration d;
    d.type = t;
    d.dots = dots;
    d.base = baseDuration(t);
    const Rational w = *dottedDuration(*d.base, dots);
    d.written = w;
    d.effective = tuplet ? *w.times(*Rational::make(tuplet->normal, tuplet->actual)) : w;
    d.tuplet = tuplet;
    d.status = status;
    return d;
  }

  InterpretedNote& note(int staff, const std::string& measure, double x, int step, int alter, int octave,
                        std::optional<NoteDuration> d, bool accidental = false) {
    InterpretedNote n;
    n.notehead = {SymbolType::kNotehead, next++};
    n.id = "note_" + n.notehead.str();
    n.staff_index = staff;
    n.measure_id = measure;
    n.center = {x, 0};
    n.step = step;
    n.alter = alter;
    n.octave = octave;
    n.midi = 12 * (octave + 1) + std::array{0, 2, 4, 5, 7, 9, 11}[static_cast<std::size_t>(step)] + alter;
    n.name = std::string(1, stepLetter(step)) + (alter > 0 ? "#" : alter < 0 ? "b" : "") + std::to_string(octave);
    n.status = PitchStatus::kResolved;
    n.staff_assignment = StaffAssignmentStatus::kAutomatic;
    if (accidental) n.accidental = SymbolId{SymbolType::kAccidental, next++};
    n.duration = std::move(d);
    notes.notes.push_back(n);
    return notes.notes.back();
  }

  InterpretedRest& rest(int staff, const std::string& measure, double x, NoteDuration d) {
    InterpretedRest r;
    r.rest = {SymbolType::kRest, next++};
    r.id = "rest_" + r.rest.str();
    r.staff_index = staff;
    r.measure_id = measure;
    r.center = {x, 0};
    r.duration = std::move(d);
    durations.rests.push_back(r);
    return durations.rests.back();
  }

  MusicXmlPageInput input(std::size_t index = 0) {
    measures.page_index = index;
    for (auto& c : context.contexts) c.page_index = index;
    context.rebuildIndex();
    return {index, &staves, &measures, &context, &notes, &durations, &graph};
  }
};

MusicXmlExport run(Page& p, MusicXmlPolicy policy = MusicXmlPolicy::kDraft) {
  MusicXmlOptions o;
  o.policy = policy;
  auto r = exportMusicXml({p.input()}, o);
  EXPECT_TRUE(r) << (r ? "" : r.error().message);
  return r ? *r : MusicXmlExport{};
}

TEST(MusicXmlDivisions, ExactLcmOverflowAndRepresentability) {
  EXPECT_EQ(divisionsFor({{1, 1}, {1, 2}, {1, 3}}, 1000), 6);
  EXPECT_EQ(divisionsFor({{3, 2}, {1, 4}}, 1000), 4);
  EXPECT_FALSE(divisionsFor({{1, 7}, {1, 11}, {1, 13}}, 1000));  // 1001 > limit
  EXPECT_EQ(toDivisions({3, 2}, 4), 6);
  EXPECT_EQ(toDivisions({1, 3}, 6), 2);
  EXPECT_FALSE(toDivisions({1, 3}, 4));  // not an integer: never rounded
  EXPECT_FALSE(toDivisions({0, 1}, 4));
  EXPECT_FALSE(toDivisions({std::int64_t{1} << 40, 1}, 4));  // beyond 32 bits
}

TEST(MusicXml, BasicMeasureWithContextPitchesDotsAndRests) {
  Page p;
  p.measure("M1", 0, 0, 100);
  p.ctx(0, "M1", 0, "treble", 1, Meter{3, 4});
  p.note(0, "M1", 10, 3, 1, 4, Page::dur(NoteType::kQuarter, 1));  // F#4 dotted quarter (from the key)
  p.note(0, "M1", 30, 0, 0, 5, Page::dur(NoteType::kEighth));      // C5 eighth
  p.rest(0, "M1", 50, Page::dur(NoteType::kQuarter));
  const auto x = run(p);
  EXPECT_EQ(x.status, "complete");
  EXPECT_EQ(x.divisions, 2);
  EXPECT_EQ(x.notes, 2);
  EXPECT_EQ(x.rests, 1);
  const auto& s = x.musicxml;
  EXPECT_NE(s.find("<score-partwise version=\"4.0\">"), std::string::npos);
  EXPECT_NE(s.find("<divisions>2</divisions>"), std::string::npos);
  EXPECT_NE(s.find("<fifths>1</fifths>"), std::string::npos);
  EXPECT_NE(s.find("<beats>3</beats>"), std::string::npos);
  EXPECT_NE(s.find("<sign>G</sign>"), std::string::npos);
  EXPECT_NE(s.find("<step>F</step>\n          <alter>1</alter>\n          <octave>4</octave>"), std::string::npos);
  EXPECT_NE(s.find("<duration>3</duration>"), std::string::npos);  // dotted quarter = 3 eighths
  EXPECT_EQ(count(s, "<dot/>"), 1);
  EXPECT_EQ(count(s, "<rest/>"), 1);
  EXPECT_EQ(count(s, "<accidental>"), 0);  // F# from the key: no written accidental
  EXPECT_EQ(count(s, "color="), 0);
  // Source map: one entry per event, ids stable and distinct.
  auto map = parseJson(x.source_map_json);
  ASSERT_TRUE(map);
  ASSERT_EQ((*map)["events"].items().size(), 3u);
  EXPECT_EQ((*map)["events"].items()[0]["id"].asString(), p.notes.notes[0].id);
  EXPECT_EQ((*map)["events"].items()[0]["source_symbol_id"].asString(), p.notes.notes[0].notehead.str());
  EXPECT_EQ((*map)["events"].items()[2]["kind"].asString(), "rest");
  EXPECT_EQ((*map)["events"].items()[0]["measure_id"].asString(), "M1");
  EXPECT_NE(s.find("id=\"" + (*map)["events"].items()[1]["musicxml_id"].asString() + "\""), std::string::npos);
  auto report = parseJson(x.report_json);
  ASSERT_TRUE(report);
  EXPECT_EQ((*report)["status"].asString(), "complete");
}

TEST(MusicXml, SpellingIsPreserved) {
  Page p;
  p.measure("M1", 0, 0, 100);
  p.ctx(0, "M1", 0, "treble", 0, Meter{2, 4});
  p.note(0, "M1", 10, 0, 1, 4, Page::dur(NoteType::kQuarter), true);   // C#4
  p.note(0, "M1", 30, 1, -1, 4, Page::dur(NoteType::kQuarter), true);  // Db4
  const auto s = run(p).musicxml;
  EXPECT_NE(s.find("<step>C</step>\n          <alter>1</alter>"), std::string::npos);
  EXPECT_NE(s.find("<step>D</step>\n          <alter>-1</alter>"), std::string::npos);
  EXPECT_NE(s.find("<accidental>sharp</accidental>"), std::string::npos);
  EXPECT_NE(s.find("<accidental>flat</accidental>"), std::string::npos);
}

TEST(MusicXml, TupletsDoubleDotsAndDivisions) {
  Page p;
  p.measure("M1", 0, 0, 100);
  p.ctx(0, "M1", 0, "bass", -2, Meter{4, 4});
  for (int i = 0; i < 3; ++i) p.note(0, "M1", 10 + 5 * i, 4, 0, 3, Page::dur(NoteType::kEighth, 0, TupletRatio{3, 2}));
  p.note(0, "M1", 40, 4, 0, 3, Page::dur(NoteType::kHalf, 2));  // double-dotted half = 3.5 quarters
  const auto x = run(p);
  EXPECT_EQ(x.divisions, 6);  // lcm of 3 (1/3) and 2 (7/2)
  EXPECT_EQ(count(x.musicxml, "<time-modification>"), 3);
  EXPECT_EQ(count(x.musicxml, "<actual-notes>3</actual-notes>"), 3);
  EXPECT_EQ(count(x.musicxml, "<duration>2</duration>"), 3);
  EXPECT_NE(x.musicxml.find("<duration>21</duration>"), std::string::npos);
  EXPECT_EQ(count(x.musicxml, "<dot/>"), 2);
  EXPECT_NE(x.musicxml.find("<sign>F</sign>\n          <line>4</line>"), std::string::npos);
  EXPECT_NE(x.musicxml.find("<fifths>-2</fifths>"), std::string::npos);
}

TEST(MusicXml, MissingContextIsReportedNotAssumed) {
  Page p;
  p.measure("M1", 0, 0, 100);
  p.note(0, "M1", 10, 0, 0, 4, Page::dur(NoteType::kWhole));
  const auto x = run(p);
  EXPECT_EQ(count(x.musicxml, "<clef>"), 0);
  EXPECT_EQ(count(x.musicxml, "<key>"), 0);
  EXPECT_EQ(count(x.musicxml, "<time"), 0);
  EXPECT_EQ(x.missing_context.size(), 3u);
  EXPECT_EQ(x.status, "partial");
}

TEST(MusicXml, UnknownPitchAndDurationAreOmittedNeverInvented) {
  Page p;
  p.measure("M1", 0, 0, 100, 0, "unresolved_events");
  p.ctx(0, "M1", 0, "treble", 0, Meter{4, 4});
  auto& unknown = p.note(0, "M1", 10, 0, 0, 4, Page::dur(NoteType::kQuarter));
  unknown.step.reset();
  unknown.status = PitchStatus::kUnresolved;
  NoteDuration none;
  p.note(0, "M1", 20, 0, 0, 4, none);
  p.note(0, "M1", 30, 2, 0, 4, Page::dur(NoteType::kHalf));
  const auto draft = run(p);
  EXPECT_EQ(draft.notes, 1);
  ASSERT_EQ(draft.omitted.size(), 2u);
  EXPECT_NE(draft.omitted[0].reason.find("pitch unknown"), std::string::npos);
  EXPECT_NE(draft.omitted[1].reason.find("duration"), std::string::npos);
  EXPECT_EQ(draft.provisional_measures.size(), 1u);
  EXPECT_NE(draft.musicxml.find("2 omitted"), std::string::npos);
  EXPECT_NE(draft.musicxml.find("color=\"#E65100\""), std::string::npos);
  const auto strict = run(p, MusicXmlPolicy::kStrict);
  EXPECT_EQ(strict.notes, 0);
  EXPECT_EQ(strict.status, "empty");
  EXPECT_EQ(count(strict.musicxml, "color="), 0);
}

TEST(MusicXml, StrictSkipsNonSequentialMeasuresDraftMarksThem) {
  Page p;
  p.measure("M1", 0, 0, 100, 0, "complete");
  p.measure("M2", 0, 100, 200, 0, "not_sequential");
  p.ctx(0, "M1", 0, "treble", 0, Meter{2, 4});
  p.note(0, "M1", 10, 0, 0, 4, Page::dur(NoteType::kHalf));
  p.note(0, "M2", 110, 0, 0, 4, Page::dur(NoteType::kHalf));
  p.note(0, "M2", 112, 4, 0, 4, Page::dur(NoteType::kHalf));
  const auto strict = run(p, MusicXmlPolicy::kStrict);
  EXPECT_EQ(strict.notes, 1);
  EXPECT_EQ(strict.measures, 2);  // the measure stays (empty) so numbering is kept
  bool listed = false;
  for (const auto& o : strict.omitted) listed |= o.kind == "measure" && o.measure_id == "M2";
  EXPECT_TRUE(listed);
  const auto draft = run(p);
  EXPECT_EQ(draft.notes, 3);
  ASSERT_EQ(draft.provisional_measures.size(), 1u);
  EXPECT_NE(draft.provisional_measures[0].find("not_sequential"), std::string::npos);
  EXPECT_EQ(count(draft.musicxml, "<chord/>"), 0);  // no chord from x positions alone
}

TEST(MusicXml, ChordOnlyFromAFirmSharedStem) {
  Page p;
  p.measure("M1", 0, 0, 100);
  p.ctx(0, "M1", 0, "treble", 0, Meter{1, 4});
  const SymbolId stem{SymbolType::kStem, 900};
  auto d = Page::dur(NoteType::kQuarter);
  d.stem = stem;
  auto& a = p.note(0, "M1", 10, 4, 0, 4, d);  // G4
  auto& b = p.note(0, "M1", 10, 0, 0, 4, d);  // C4
  MusicalSymbol s;
  s.id = stem;
  s.type = SymbolType::kStem;
  p.graph.add(s);
  for (const auto* n : {&a, &b}) {
    MusicalSymbol h;
    h.id = n->notehead;
    h.type = SymbolType::kNotehead;
    p.graph.add(h);
    p.graph.relate({n->notehead, stem, RelationshipKind::kNoteheadStem});
  }
  const auto x = run(p);
  EXPECT_EQ(x.notes, 2);
  EXPECT_EQ(count(x.musicxml, "<chord/>"), 1);
  EXPECT_EQ(count(x.musicxml, "<duration>1</duration>"), 2);
  // The lower note first, then the chord note.
  EXPECT_LT(x.musicxml.find("<step>C</step>"), x.musicxml.find("<step>G</step>"));
}

TEST(MusicXml, ContextChangesCancellationAndPartsPerStaff) {
  Page p(2, 2);  // two systems of two staves
  p.measure("M1", 0, 0, 100, 0);
  p.measure("M1", 1, 0, 100, 0);
  p.measure("M2", 2, 0, 100, 1);
  p.measure("M2", 3, 0, 100, 1);
  p.ctx(0, "M1", 0, "treble", 2, Meter{4, 4}, TimeSignatureDisplay::kCommon);
  p.ctx(1, "M1", 0, "bass", 2, Meter{4, 4}, TimeSignatureDisplay::kCommon);
  p.ctx(2, "M2", 0, "treble", 0, Meter{4, 4}, TimeSignatureDisplay::kCommon);  // key change to C
  p.ctx(3, "M2", 0, "bass", 0, Meter{4, 4}, TimeSignatureDisplay::kCommon);
  for (int s = 0; s < 4; ++s) p.rest(s, s < 2 ? "M1" : "M2", 50, [] {
    auto d = Page::dur(NoteType::kWhole);
    d.full_measure = true;
    return d;
  }());
  const auto x = run(p);
  EXPECT_EQ(x.parts, 2);
  EXPECT_EQ(x.measures, 2);
  EXPECT_EQ(count(x.musicxml, "<score-part "), 2);
  EXPECT_EQ(count(x.musicxml, "<cancel>2</cancel>"), 2);
  EXPECT_EQ(count(x.musicxml, "<time symbol=\"common\">"), 2);  // not repeated in measure 2
  EXPECT_EQ(count(x.musicxml, "<clef>"), 2);                     // nor the clefs
  EXPECT_EQ(count(x.musicxml, "<rest measure=\"yes\"/>"), 4);
  EXPECT_EQ(count(x.musicxml, "new-system=\"yes\""), 2);
}

TEST(MusicXml, RejectsIncompleteInput) {
  MusicXmlPageInput in;
  EXPECT_FALSE(exportMusicXml({in}));
}

}  // namespace
}  // namespace navasync
