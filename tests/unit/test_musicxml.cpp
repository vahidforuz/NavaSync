// Step 16.5.1: basic MusicXML export from the corrected native data.

#include <gtest/gtest.h>

#include <array>
#include <string>

#include "navasync/io/json_reader.hpp"
#include "navasync/notation/musicxml.hpp"
#include "musicxml_fixture.hpp"

namespace navasync {
namespace {

using test::count;
using test::Page;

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
  auto triplet = Page::dur(NoteType::kEighth, 0, TupletRatio{3, 2});
  triplet.beams = {SymbolId{SymbolType::kBeam, 1}};
  for (int i = 0; i < 3; ++i) p.note(0, "M1", 10 + 5 * i, 4, 0, 3, triplet);
  p.note(0, "M1", 40, 4, 0, 3, Page::dur(NoteType::kHalf, 2));  // double-dotted half = 3.5 quarters
  const auto x = run(p);
  EXPECT_EQ(x.divisions, 6);  // lcm of 3 (1/3) and 2 (7/2)
  EXPECT_EQ(count(x.musicxml, "<time-modification>"), 3);
  EXPECT_EQ(count(x.musicxml, "<actual-notes>3</actual-notes>"), 3);
  EXPECT_EQ(count(x.musicxml, "<duration>2</duration>"), 3);
  EXPECT_NE(x.musicxml.find("<duration>21</duration>"), std::string::npos);
  EXPECT_EQ(count(x.musicxml, "<dot/>"), 2);
  // Beam from the shared beam symbol; bracket from the exact triplet total.
  EXPECT_EQ(count(x.musicxml, "<beam number=\"1\">begin</beam>"), 1);
  EXPECT_EQ(count(x.musicxml, "<beam number=\"1\">continue</beam>"), 1);
  EXPECT_EQ(count(x.musicxml, "<beam number=\"1\">end</beam>"), 1);
  EXPECT_EQ(count(x.musicxml, "<tuplet type=\"start\" bracket=\"yes\"/>"), 1);
  EXPECT_EQ(count(x.musicxml, "<tuplet type=\"stop\" bracket=\"yes\"/>"), 1);
  EXPECT_EQ(count(x.musicxml, "<beam "), 3);  // the half note is not beamed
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

// Preview fix (16.5): draft eligibility is per event. A note with a pitch
// and a duration is exported whatever its measure or neighbours look like.
TEST(MusicXml, DraftExportsEveryValidNoteWhateverItsMeasure) {
  Page p;
  p.measure("M1", 0, 0, 100, 0, "incomplete");
  p.measure("M2", 0, 100, 200, 0, "overfilled");
  p.measure("M3", 0, 200, 300, 0, "unresolved_events");
  p.ctx(0, "M1", 0, "treble", std::nullopt, std::nullopt);  // key and meter unknown
  p.note(0, "M1", 10, 0, 0, 4, Page::dur(NoteType::kQuarter));
  for (int i = 0; i < 5; ++i) p.note(0, "M2", 110 + 10 * i, i, 0, 4, Page::dur(NoteType::kQuarter));
  auto& manual = p.note(0, "M3", 210, 4, 0, 4, Page::dur(NoteType::kQuarter, 1));
  manual.manual_override = true;
  auto& unknown = p.note(0, "M3", 230, 0, 0, 4, Page::dur(NoteType::kQuarter));
  unknown.step.reset();
  unknown.status = PitchStatus::kUnresolved;
  const auto draft = run(p);
  EXPECT_EQ(draft.notes, 7);
  EXPECT_EQ(count(draft.musicxml, "<note"), 7);
  ASSERT_EQ(draft.omitted.size(), 1u);
  EXPECT_EQ(draft.omitted[0].id, unknown.id);
  EXPECT_EQ(draft.omitted[0].staff_index, 0);
  EXPECT_EQ(draft.omitted[0].measure_id, "M3");
  EXPECT_NE(draft.omitted[0].reason.find("pitch unknown"), std::string::npos);
  EXPECT_EQ(draft.provisional_measures.size(), 3u);
  EXPECT_EQ(count(draft.musicxml, "<time"), 0);  // unknown meter: none invented
  EXPECT_EQ(count(draft.musicxml, "<key>"), 0);
  EXPECT_EQ(count(draft.musicxml, "<dot/>"), 1);
  // Strict keeps none of these provisional measures' notes.
  EXPECT_EQ(run(p, MusicXmlPolicy::kStrict).notes, 0);
}

TEST(MusicXml, EventsWithoutAMeasureAreReportedNotDropped) {
  Page p;
  p.measure("M1", 0, 0, 100);
  p.ctx(0, "M1", 0, "treble", 0, Meter{1, 4});
  p.note(0, "M1", 10, 0, 0, 4, Page::dur(NoteType::kQuarter));
  auto& loose = p.note(0, "", 150, 2, 0, 4, Page::dur(NoteType::kQuarter));
  const std::string looseId = loose.id;
  const auto x = run(p);
  EXPECT_EQ(x.notes, 1);
  ASSERT_EQ(x.omitted.size(), 1u);
  EXPECT_EQ(x.omitted[0].id, looseId);
  EXPECT_EQ(x.omitted[0].reason, "no staff or measure association");
}

TEST(MusicXml, OmissionMarksCanBeLeftOutOfTheScore) {
  Page p;
  p.measure("M1", 0, 0, 100, 0, "unresolved_events");
  p.ctx(0, "M1", 0, "treble", 0, Meter{4, 4});
  auto& unknown = p.note(0, "M1", 10, 0, 0, 4, Page::dur(NoteType::kQuarter));
  unknown.step.reset();
  unknown.status = PitchStatus::kUnresolved;
  const std::string unknownId = unknown.id;  // the reference does not survive the next note
  p.note(0, "M1", 30, 2, 0, 4, Page::dur(NoteType::kHalf));
  MusicXmlOptions o;
  o.omission_marks = false;
  const auto r = exportMusicXml({p.input()}, o);
  ASSERT_TRUE(r);
  EXPECT_EQ(count(r->musicxml, "omitted"), 0);
  EXPECT_EQ(r->notes, 1);
  ASSERT_EQ(r->omitted.size(), 1u);  // still reported
  EXPECT_NE(r->report_json.find(unknownId), std::string::npos);
  EXPECT_NE(run(p).musicxml.find("1 omitted"), std::string::npos);  // default: marked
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
  // Copies: a later note() may reallocate the notes.
  const SymbolId a = p.note(0, "M1", 10, 4, 0, 4, d).notehead;  // G4
  const SymbolId b = p.note(0, "M1", 10, 0, 0, 4, d).notehead;  // C4
  MusicalSymbol s;
  s.id = stem;
  s.type = SymbolType::kStem;
  p.graph.add(s);
  for (const SymbolId& head : {a, b}) {
    MusicalSymbol h;
    h.id = head;
    h.type = SymbolType::kNotehead;
    p.graph.add(h);
    p.graph.relate({head, stem, RelationshipKind::kNoteheadStem});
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
