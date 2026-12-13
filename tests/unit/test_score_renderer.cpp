// Step 16.5.2: offline notation rendering with the real Verovio library.
// Set NAVASYNC_RENDER_OUTPUT=<dir> to keep the rendered fixture score
// (MusicXML, SVG pages and artifacts) for inspection.

#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>

#include "musicxml_fixture.hpp"
#include "navasync/io/json_reader.hpp"
#include "navasync/notation/score_renderer.hpp"

namespace navasync {
namespace {

using test::count;
using test::Page;

/// Single voice, treble, G major, 3/4: durations, dots, rests, accidentals,
/// repeated identical notes, a triplet and a chord over four measures.
Page firstScore() {
  Page p;
  p.measure("M1", 0, 0, 100);
  p.measure("M2", 0, 100, 200);
  p.measure("M3", 0, 200, 300);
  p.measure("M4", 0, 300, 400);
  p.ctx(0, "M1", 0, "treble", 1, Meter{3, 4});
  p.note(0, "M1", 10, 3, 1, 4, Page::dur(NoteType::kQuarter, 1));  // F#4 dotted quarter (key)
  p.note(0, "M1", 30, 4, 0, 4, Page::dur(NoteType::kEighth));      // G4 eighth
  p.note(0, "M1", 50, 5, 0, 4, Page::dur(NoteType::kQuarter));     // A4 quarter
  p.rest(0, "M2", 110, Page::dur(NoteType::kQuarter));
  p.note(0, "M2", 130, 6, -1, 4, Page::dur(NoteType::kHalf), true);  // Bb4 half, written flat
  p.note(0, "M3", 210, 4, 0, 4, Page::dur(NoteType::kQuarter));      // G4 ×2: identical notes
  p.note(0, "M3", 230, 4, 0, 4, Page::dur(NoteType::kQuarter));
  p.rest(0, "M3", 260, Page::dur(NoteType::kEighth));
  // Beamed (recognised beam symbols B1, B2).
  auto sixteenth = Page::dur(NoteType::k16th);
  sixteenth.beams = {SymbolId{SymbolType::kBeam, 1}};
  p.note(0, "M3", 280, 0, 1, 5, sixteenth, true);  // C#5
  p.note(0, "M3", 290, 1, 0, 5, sixteenth);        // D5
  auto triplet = Page::dur(NoteType::kEighth, 0, TupletRatio{3, 2});
  triplet.beams = {SymbolId{SymbolType::kBeam, 2}};
  for (int i = 0; i < 3; ++i) p.note(0, "M4", 310 + 5 * i, 4 - i, 0, 5, triplet);
  const SymbolId stem{SymbolType::kStem, 900};
  auto chord = Page::dur(NoteType::kHalf);
  chord.stem = stem;
  for (int step : {0, 4}) {  // C5 + G5 on one stem
    auto& n = p.note(0, "M4", 350, step, 0, 5, chord);
    MusicalSymbol h;
    h.id = n.notehead;
    h.type = SymbolType::kNotehead;
    p.graph.add(h);
    p.graph.relate({n.notehead, stem, RelationshipKind::kNoteheadStem});
  }
  MusicalSymbol s;
  s.id = stem;
  s.type = SymbolType::kStem;
  p.graph.add(s);
  return p;
}

MusicXmlExport exportOf(Page& p, MusicXmlPolicy policy = MusicXmlPolicy::kDraft) {
  MusicXmlOptions o;
  o.policy = policy;
  o.title = "NavaSync first digital score";
  auto r = exportMusicXml({p.input()}, o);
  EXPECT_TRUE(r);
  return r ? *r : MusicXmlExport{};
}

std::unique_ptr<ScoreRenderer> renderer() {
  auto r = makeScoreRenderer();
  EXPECT_TRUE(r) << (r ? "" : r.error().message);
  return r ? std::move(r).value() : nullptr;
}

void keep(const std::string& name, const MusicXmlExport& x, const PreviewRendering& r) {
  const char* dir = std::getenv("NAVASYNC_RENDER_OUTPUT");
  if (!dir || !*dir) return;
  const auto root = std::filesystem::path(dir) / name;
  std::filesystem::create_directories(root);
  auto write = [&](const std::string& f, const std::string& text) { std::ofstream(root / f) << text; };
  write("preview_score.musicxml", x.musicxml);
  write("preview_source_map.json", x.source_map_json);
  write("preview_export_report.json", x.report_json);
  write("preview_render_manifest.json", r.manifest_json);
  write("preview_render_map.json", r.map_json);
  write("preview_render_report.json", r.report_json);
  for (const auto& p : r.output.pages) {
    char f[32];
    std::snprintf(f, sizeof f, "preview_page_%03d.svg", p.number);
    write(f, p.svg);
  }
}

TEST(RenderOptions, Validation) {
  RenderOptions o;
  EXPECT_TRUE(o.validate());
  o.scale = 0;
  EXPECT_FALSE(o.validate());
  o = {};
  o.page_width = 50;
  EXPECT_FALSE(o.validate());
  o = {};
  o.margin_left = o.margin_right = 400;
  o.page_width = 700;
  EXPECT_FALSE(o.validate());
  o = {};
  o.spacing_staff = 49;
  EXPECT_FALSE(o.validate());
  o = {};
  o.font = "../x";
  EXPECT_FALSE(o.validate());
  EXPECT_NE(RenderOptions{}.json().find("\"page_width\":2100"), std::string::npos);
}

TEST(ScoreRenderer, InitialisationAndMissingResources) {
  ASSERT_TRUE(rendererAvailable());
  auto r = renderer();
  ASSERT_TRUE(r);
  EXPECT_EQ(r->name(), "verovio");
  EXPECT_EQ(r->version().rfind("6.4.1", 0), 0u) << r->version();
  auto missing = makeScoreRenderer("/nonexistent/verovio-data");
  ASSERT_FALSE(missing);
  EXPECT_EQ(missing.error().code, ErrorCode::kIoError);
  // A directory without fonts.
  const auto empty = std::filesystem::temp_directory_path() / "navasync-empty-verovio-data";
  std::filesystem::create_directories(empty);
  EXPECT_FALSE(makeScoreRenderer(empty.string()));
}

TEST(ScoreRenderer, FirstDigitalScoreIsRealNotationWithMappedIds) {
  auto p = firstScore();
  const auto x = exportOf(p);
  auto r = renderer();
  ASSERT_TRUE(r);
  auto rendered = renderPreview(x, *r, RenderOptions{});
  ASSERT_TRUE(rendered) << rendered.error().message;
  keep("first-score", x, *rendered);
  EXPECT_EQ(rendered->status, "rendered");
  ASSERT_EQ(rendered->output.pages.size(), 1u);
  const std::string& svg = rendered->output.pages[0].svg;
  EXPECT_EQ(svg.rfind("<svg", 0), 0u);
  // Real notation: Verovio's groups for clef, key, meter, notes, rests,
  // accidentals, dots, beams, tuplet, chord, barlines and SMuFL glyphs.
  for (const char* cls : {"class=\"clef\"", "class=\"keySig\"", "class=\"meterSig\"", "class=\"note\"",
                          "class=\"rest\"", "class=\"accid\"", "class=\"dots\"", "class=\"beam\"",
                          "class=\"tuplet\"", "class=\"chord\"", "class=\"barLine\"", "class=\"staff\"",
                          "<use "}) {
    EXPECT_NE(svg.find(cls), std::string::npos) << cls;
  }
  EXPECT_EQ(svg.find("bounding-box"), std::string::npos);  // geometry helpers stripped
  // Every exported note and rest is in the SVG under its MusicXML id.
  EXPECT_EQ(rendered->mapped_notes, x.notes);
  EXPECT_EQ(rendered->mapped_rests, x.rests);
  EXPECT_EQ(rendered->unmapped, 0);
  auto map = parseJson(rendered->map_json);
  ASSERT_TRUE(map);
  std::set<std::pair<double, double>> positions;
  for (const auto& e : (*map)["events"].items()) {
    const std::string id = e["svg_id"].asString();
    EXPECT_NE(svg.find("id=\"" + id + "\""), std::string::npos) << id;
    EXPECT_EQ(e["mapping"].asString(), "mapped") << id;
    EXPECT_EQ(e["rendered_page"].asInt(), 1);
    EXPECT_GT(e["bbox"]["width"].asNumber(), 0.0);
    EXPECT_GT(e["bbox"]["height"].asNumber(), 0.0);
    positions.insert({e["bbox"]["x"].asNumber(), e["bbox"]["y"].asNumber()});
  }
  // The two identical G4 quarters are distinct elements at distinct places.
  const auto& ev = (*map)["events"].items();
  EXPECT_EQ(ev.size(), static_cast<std::size_t>(x.notes + x.rests));
  EXPECT_EQ(positions.size(), ev.size());  // chord heads share x but not y
  auto manifest = parseJson(rendered->manifest_json);
  ASSERT_TRUE(manifest);
  EXPECT_EQ((*manifest)["page_count"].asInt(), 1);
  EXPECT_EQ((*manifest)["renderer"].asString(), "verovio");
  EXPECT_EQ((*manifest)["revision"].asString(), contentHash(x.musicxml));
  EXPECT_FALSE((*manifest)["pages"].items()[0]["view_box"].asString().empty());
}

TEST(ScoreRenderer, MultiplePagesConfigurationAndRepeatability) {
  auto p = firstScore();
  // 24 more measures of quarters so the score needs several small pages.
  for (int m = 5; m < 29; ++m) {
    const std::string id = "M" + std::to_string(m);
    p.measure(id, 0, 100.0 * m, 100.0 * m + 100);
    for (int i = 0; i < 3; ++i) p.note(0, id, 100.0 * m + 10 + 20 * i, (m + i) % 7, 0, 4, Page::dur(NoteType::kQuarter));
  }
  const auto x = exportOf(p);
  auto r = renderer();
  ASSERT_TRUE(r);
  RenderOptions small;
  small.page_width = 1500;
  small.page_height = 800;
  auto a = renderPreview(x, *r, small);
  ASSERT_TRUE(a) << a.error().message;
  ASSERT_GT(a->output.pages.size(), 1u);
  auto map = parseJson(a->map_json);
  std::set<int> pages;
  for (const auto& e : (*map)["events"].items()) pages.insert(e["rendered_page"].asInt());
  EXPECT_EQ(pages.size(), a->output.pages.size());  // events spread over every page
  EXPECT_EQ(pages.count(0), 0u);
  EXPECT_EQ(a->unmapped, 0);
  // Deterministic: the same input renders to the same SVG.
  auto b = renderPreview(x, *r, small);
  ASSERT_TRUE(b);
  ASSERT_EQ(b->output.pages.size(), a->output.pages.size());
  EXPECT_EQ(b->output.pages[0].svg, a->output.pages[0].svg);
  // The scale only scales the output (Verovio keeps the layout).
  RenderOptions big = small;
  big.scale = 80;
  auto c = renderPreview(x, *r, big);
  ASSERT_TRUE(c);
  EXPECT_EQ(c->output.pages.size(), a->output.pages.size());
  EXPECT_DOUBLE_EQ(c->output.pages[0].width, 2 * a->output.pages[0].width);
  EXPECT_EQ(a->output.pages[0].view_box, "0 0 600 320");  // 1500 × 800 at 40 %
  RenderOptions bad;
  bad.scale = 0;
  EXPECT_FALSE(renderPreview(x, *r, bad));
}

TEST(ScoreRenderer, InvalidAndEmptyInput) {
  auto r = renderer();
  ASSERT_TRUE(r);
  EXPECT_FALSE(r->render("", RenderOptions{}, {}));
  EXPECT_FALSE(r->render("this is not xml", RenderOptions{}, {}));
  EXPECT_FALSE(r->render("<html><body/></html>", RenderOptions{}, {}));
  EXPECT_FALSE(r->render("<score-partwise version=\"4.0\">", RenderOptions{}, {}));  // truncated
  RenderOptions tiny;
  tiny.max_input_bytes = 10;
  EXPECT_FALSE(r->render("<score-partwise version=\"4.0\"/>", tiny, {}));
  // An empty strict export: explicit empty status, no pages.
  Page p;
  p.measure("M1", 0, 0, 100, 0, "incomplete");
  p.ctx(0, "M1", 0, "treble", 0, Meter{4, 4});
  p.note(0, "M1", 10, 0, 0, 4, Page::dur(NoteType::kQuarter));
  const auto strict = exportOf(p, MusicXmlPolicy::kStrict);
  ASSERT_EQ(strict.notes, 0);
  auto e = renderPreview(strict, *r, RenderOptions{});
  ASSERT_TRUE(e);
  EXPECT_EQ(e->status, "empty");
  EXPECT_TRUE(e->output.pages.empty());
  EXPECT_NE(e->manifest_json.find("nothing to render"), std::string::npos);
  // Draft keeps the provisional note, with its colour in the SVG.
  const auto draft = exportOf(p);
  auto d = renderPreview(draft, *r, RenderOptions{});
  ASSERT_TRUE(d);
  EXPECT_EQ(d->status, "rendered");
  EXPECT_NE(d->manifest_json.find("\"provisional_colouring_in_svg\": true"), std::string::npos);
  EXPECT_NE(d->output.pages[0].svg.find("#E65100"), std::string::npos);
}

}  // namespace
}  // namespace navasync

namespace navasync {
namespace {

// Preview fix (16.5): the renderer alone, on hand-written MusicXML (no
// recognition, no exporter). Separates renderer problems from data problems.
constexpr const char* kKnownGood = R"(<?xml version="1.0" encoding="UTF-8"?>
<score-partwise version="4.0">
  <part-list>
    <score-part id="P1"><part-name>Upper</part-name></score-part>
    <score-part id="P2"><part-name>Lower</part-name></score-part>
  </part-list>
  <part id="P1">
    <measure number="1">
      <attributes><divisions>2</divisions><key><fifths>-3</fifths></key>
        <time><beats>3</beats><beat-type>4</beat-type></time><clef><sign>G</sign><line>2</line></clef></attributes>
      <note id="k1"><pitch><step>E</step><alter>-1</alter><octave>5</octave></pitch><duration>2</duration><type>quarter</type></note>
      <note id="k2"><pitch><step>F</step><octave>5</octave></pitch><duration>1</duration><type>eighth</type><beam number="1">begin</beam></note>
      <note id="k3"><pitch><step>G</step><octave>5</octave></pitch><duration>1</duration><type>eighth</type><beam number="1">end</beam></note>
      <note id="k4"><rest/><duration>2</duration><type>quarter</type></note>
    </measure>
    <measure number="2">
      <note id="k5"><pitch><step>B</step><alter>0</alter><octave>4</octave></pitch><duration>3</duration><type>quarter</type><dot/><accidental>natural</accidental></note>
      <note id="k6"><pitch><step>C</step><octave>5</octave></pitch><duration>1</duration><type>eighth</type></note>
      <note id="k7"><pitch><step>D</step><alter>1</alter><octave>5</octave></pitch><duration>2</duration><type>quarter</type><accidental>sharp</accidental></note>
    </measure>
  </part>
  <part id="P2">
    <measure number="1">
      <attributes><divisions>2</divisions><key><fifths>-3</fifths></key>
        <time><beats>3</beats><beat-type>4</beat-type></time><clef><sign>F</sign><line>4</line></clef></attributes>
      <note id="k8"><pitch><step>E</step><alter>-1</alter><octave>3</octave></pitch><duration>4</duration><type>half</type></note>
      <note id="k9"><rest/><duration>2</duration><type>quarter</type></note>
    </measure>
    <measure number="2">
      <note id="k10"><pitch><step>G</step><octave>2</octave></pitch><duration>6</duration><type>half</type><dot/></note>
    </measure>
  </part>
</score-partwise>)";

int countOf(const std::string& s, const std::string& what) { return test::count(s, what); }

TEST(ScoreRenderer, KnownGoodMusicXmlRendersRealNotesDirectly) {
  auto r = renderer();
  ASSERT_TRUE(r);
  std::vector<std::string> ids;
  for (int i = 1; i <= 10; ++i) ids.push_back("k" + std::to_string(i));
  auto out = r->render(kKnownGood, RenderOptions{}, ids);
  ASSERT_TRUE(out) << out.error().message;
  ASSERT_EQ(out->pages.size(), 1u);
  const std::string& svg = out->pages[0].svg;
  // Exactly the written content, not merely a non-empty SVG.
  EXPECT_EQ(countOf(svg, "class=\"note\""), 8);
  EXPECT_EQ(countOf(svg, "class=\"rest\""), 2);
  EXPECT_EQ(countOf(svg, "class=\"clef\""), 2);
  EXPECT_EQ(countOf(svg, "class=\"keySig\""), 2);
  EXPECT_EQ(countOf(svg, "class=\"meterSig\""), 2);
  EXPECT_EQ(countOf(svg, "class=\"measure\""), 2);
  EXPECT_EQ(countOf(svg, "class=\"dots\""), 2);
  EXPECT_EQ(countOf(svg, "class=\"beam\""), 1);
  EXPECT_GE(countOf(svg, "class=\"accid\""), 2);  // natural and sharp (plus the written flat if shown)
  EXPECT_EQ(countOf(svg, "class=\"notehead\""), 8);
  EXPECT_EQ(countOf(svg, "class=\"stem\""), 8);  // every note here has a stem
  // Every glyph reference resolves to a definition in the same SVG.
  std::size_t refs = 0;
  for (auto p = svg.find("xlink:href=\"#"); p != std::string::npos; p = svg.find("xlink:href=\"#", p + 1)) {
    const auto start = p + 13;
    const std::string id = svg.substr(start, svg.find('"', start) - start);
    EXPECT_NE(svg.find("id=\"" + id + "\""), std::string::npos) << id;
    ++refs;
  }
  EXPECT_GT(refs, 10u);
  // Every requested id was found on page 1, inside the page.
  ASSERT_EQ(out->elements.size(), ids.size());
  for (const auto& e : out->elements) {
    EXPECT_EQ(e.page, 1) << e.id;
    ASSERT_TRUE(e.box) << e.id;
    EXPECT_GT(e.box->x, 0) << e.id;
    EXPECT_LT(e.box->x + e.box->width, out->pages[0].width) << e.id;
  }
}

}  // namespace
}  // namespace navasync
