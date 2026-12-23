// Blank score creation and page management, through the C ABI only
// (ns_session_pages, ns_session_music_edit, previews and renders), the way
// the Dart FFI bindings use it.

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

#include <opencv2/core.hpp>

#include "fixtures.hpp"
#include "labeled_score.hpp"
#include "navasync/io/json_reader.hpp"
#include "navasync/navasync_c.h"
#include "recognition_fixture.hpp"

namespace fs = std::filesystem;
using namespace navasync::test;
using navasync::JsonValue;

namespace {

std::string takeString(char* s) {
  std::string out = s ? s : "";
  ns_string_free(s);
  return out;
}
std::string lastError() { return takeString(ns_last_error()); }

std::size_t countText(const std::string& s, const std::string& what) {
  std::size_t n = 0;
  for (std::size_t p = s.find(what); p != std::string::npos; p = s.find(what, p + what.size())) ++n;
  return n;
}

class Pages : public ::testing::Test {
 protected:
  static void SetUpTestSuite() {
    dir_ = fs::temp_directory_path() /
           ("navasync_pages_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "_" +
            std::to_string(std::random_device{}()));
    fs::create_directories(dir_);
  }
  static void TearDownTestSuite() {
    std::error_code ec;
    fs::remove_all(dir_, ec);
  }
  void SetUp() override {
    s_ = ns_session_create();
    ASSERT_NE(s_, nullptr);
  }
  void TearDown() override { ns_session_destroy(s_); }

  JsonValue pages(const std::string& req, ns_status expected = NS_OK, ns_session* s = nullptr) {
    char* r = nullptr;
    const ns_status st = ns_session_pages(s ? s : s_, req.c_str(), &r);
    EXPECT_EQ(st, expected) << req << ": " << (st == NS_OK ? "" : lastError());
    auto doc = navasync::parseJson(st == NS_OK ? takeString(r) : std::string("{}"));
    return doc ? *doc : JsonValue{};
  }
  JsonValue edit(int page, const std::string& req, ns_status expected = NS_OK) {
    char* r = nullptr;
    const ns_status st = ns_session_music_edit(s_, page, req.c_str(), &r);
    EXPECT_EQ(st, expected) << req << ": " << (st == NS_OK ? "" : lastError());
    auto doc = navasync::parseJson(st == NS_OK ? takeString(r) : std::string("{}"));
    return doc ? *doc : JsonValue{};
  }
  std::vector<JsonValue> systems(int page) { return edit(page, R"({"op":"list_systems"})")["systems"].items(); }
  std::string musicxml(const std::string& request = R"({"policy":"draft"})", ns_session* s = nullptr) {
    char* r = nullptr;
    EXPECT_EQ(ns_session_preview_musicxml(s ? s : s_, -1, request.c_str(), &r), NS_OK) << lastError();
    auto doc = navasync::parseJson(takeString(r));
    return doc ? (*doc)["musicxml"].asString() : std::string();
  }
  /// Inserts a quarter note in the first measure of `staff` (session staff
  /// index) of the page's first system.
  JsonValue note(int page, int staffInSystem, const char* step, int octave, int system = 0) {
    const auto sys = systems(page);
    const int staff = sys[static_cast<std::size_t>(system)]["staves"].items()[static_cast<std::size_t>(staffInSystem)].asInt();
    const std::string mid = sys[static_cast<std::size_t>(system)]["measures"].items()[0]["id"].asString();
    return edit(page, R"({"op":"insert_note","staff":)" + std::to_string(staff) + R"(,"measure_id":")" + mid +
                          R"(","step":")" + step + R"(","octave":)" + std::to_string(octave) + R"(,"type":"quarter"})");
  }
  int renderedPages(const std::string& request = R"({"policy":"draft"})") {
    char* out = nullptr;
    EXPECT_EQ(ns_session_render_preview(s_, -1, request.c_str(), &out), NS_OK) << lastError();
    const auto render = navasync::parseJson(takeString(out));
    EXPECT_TRUE(render);
    EXPECT_EQ((*render)["report"]["unmapped"].asInt(), 0);
    return ns_session_rendered_page_count(s_);
  }

  static fs::path dir_;
  ns_session* s_ = nullptr;
};
fs::path Pages::dir_;

/// A one-staff scanned page (treble, 4/4, two measures with notes).
std::string scannedPage(const fs::path& dir) {
  constexpr int d = 20;
  LabeledScoreBuilder b(pageOptions(d, 1));
  b.clef(0, 110, "treble");
  b.timeSignature(0, 110 + 3 * d, 4, 4);
  b.note(0, 110 + 9 * d, 4, "half", 1);
  b.note(0, 110 + 15 * d, 3, "half", 1);
  b.barline(0, 110 + 21 * d);
  b.rest(0, 110 + 27 * d, "whole");
  b.barline(0, 110 + 34 * d);
  const auto page = b.finish();
  const fs::path file = dir / "scanned.png";
  writeBytes(file, encodePngWithDpi(page.image, 300));
  return file.string();
}

}  // namespace

// Default new score: one A4 page, four piano systems of four measures, C
// major 4/4, every stage completed without recognition, no undo step.
TEST_F(Pages, NewPianoScore) {
  auto r = pages(R"({"op":"new_score","page":{}})");
  EXPECT_TRUE(r["blank_score"].asBool());
  ASSERT_EQ(r["page_count"].asInt(), 1);
  EXPECT_TRUE(r["pages"].items()[0]["blank"].asBool());
  EXPECT_EQ(r["pages"].items()[0]["source"].asInt(), -1);
  EXPECT_EQ(r["pages"].items()[0]["settings"]["staff_type"].asString(), "grand_staff");
  EXPECT_EQ(r["pages"].items()[0]["settings"]["paper"].asString(), "a4");
  EXPECT_FALSE(r["can_undo"].asBool(true));
  EXPECT_EQ(ns_session_page_count(s_), 1);
  for (int stage = 1; stage <= NS_STAGE_DURATION; ++stage) EXPECT_EQ(ns_session_stage_state(s_, 0, stage), NS_STATE_COMPLETED);

  const auto sys = systems(0);
  ASSERT_EQ(sys.size(), 4u);
  for (std::size_t k = 0; k < sys.size(); ++k) {
    EXPECT_TRUE(sys[k]["inserted"].asBool());
    EXPECT_EQ(sys[k]["staves"].items().size(), 2u);
    EXPECT_EQ(sys[k]["measures"].items().size(), 4u);
    EXPECT_EQ(sys[k]["measures"].items()[0]["logical_index"].asInt(), static_cast<int>(1 + 4 * k));
    EXPECT_EQ(sys[k]["start_context"]["clefs"].items()[0].asString(), "treble");
    EXPECT_EQ(sys[k]["start_context"]["clefs"].items()[1].asString(), "bass");
    EXPECT_EQ(sys[k]["start_context"]["fifths"].asInt(99), 0);
    EXPECT_EQ(sys[k]["start_context"]["time"]["beats"].asInt(), 4);
  }
  // The creation is the page's baseline: nothing to undo.
  char* label = nullptr;
  EXPECT_NE(ns_session_undo(s_, 0, &label), NS_OK);

  // Clean empty measures: full-measure rests, one piano part pair with a brace.
  const std::string xml = musicxml();
  EXPECT_EQ(countText(xml, "<part id="), 2u);
  EXPECT_EQ(countText(xml, "<measure "), 32u);
  EXPECT_EQ(countText(xml, R"(<rest measure="yes"/>)"), 32u);
  EXPECT_EQ(countText(xml, "<group-symbol>brace</group-symbol>"), 1u);
  EXPECT_EQ(countText(xml, "<sign>G</sign>"), 1u);
  EXPECT_EQ(countText(xml, "<sign>F</sign>"), 1u);
  EXPECT_EQ(countText(xml, "<pitch>"), 0u);
  EXPECT_EQ(xml.find("omitted"), std::string::npos);

  // Recognition never runs on a blank page.
  EXPECT_EQ(ns_session_run(s_, 0, NS_STAGE_DURATION, NS_RUN_RERUN), NS_OK) << lastError();
  EXPECT_EQ(ns_session_invalidate(s_, 0, NS_STAGE_IMPORT, 1), NS_OK);
  EXPECT_EQ(ns_session_stage_state(s_, 0, NS_STAGE_DURATION), NS_STATE_COMPLETED);
  EXPECT_EQ(systems(0).size(), 4u);
  // A parameter change invalidates recognised pages, not blank ones.
  EXPECT_EQ(ns_session_set_parameter(s_, "preprocessing.denoise", "median"), NS_OK) << lastError();
  EXPECT_EQ(ns_session_stage_state(s_, 0, NS_STAGE_DURATION), NS_STATE_COMPLETED);
  // The original view shows plain A4 paper (portrait).
  ns_image img{};
  ASSERT_EQ(ns_session_image(s_, 0, NS_VIEW_ORIGINAL, 0, &img), NS_OK) << lastError();
  EXPECT_NEAR(static_cast<double>(img.height) / img.width, 297.0 / 210.0, 0.01);
  EXPECT_EQ(img.pixels[0], 255);
  ns_image_free(&img);
}

TEST_F(Pages, SingleStaffScoresAndCustomSignatures) {
  pages(R"({"op":"new_score","page":{"staff_type":"treble","fifths":2,"time":{"beats":3,"beat_type":4},"systems":2,)"
        R"("measures":3,"paper":"letter","orientation":"landscape"}})");
  auto sys = systems(0);
  ASSERT_EQ(sys.size(), 2u);
  EXPECT_EQ(sys[0]["staves"].items().size(), 1u);
  EXPECT_EQ(sys[0]["start_context"]["fifths"].asInt(), 2);
  EXPECT_EQ(sys[1]["start_context"]["time"]["beats"].asInt(), 3);
  std::string xml = musicxml();
  EXPECT_EQ(countText(xml, "<part id="), 1u);
  EXPECT_EQ(countText(xml, "<measure "), 6u);
  EXPECT_NE(xml.find("<fifths>2</fifths>"), std::string::npos);
  EXPECT_NE(xml.find("<beats>3</beats>"), std::string::npos);
  EXPECT_EQ(countText(xml, "<sign>G</sign>"), 1u);
  EXPECT_EQ(xml.find("group-symbol"), std::string::npos);
  const auto list = pages(R"({"op":"list"})");
  EXPECT_NEAR(list["pages"].items()[0]["width_mm"].asNumber(), 279.4, 0.01);  // landscape letter

  pages(R"({"op":"new_score","page":{"staff_type":"bass","time":{"symbol":"cut"},"fifths":-3}})");
  sys = systems(0);
  ASSERT_EQ(sys.size(), 4u);
  EXPECT_EQ(sys[0]["start_context"]["clefs"].items()[0].asString(), "bass");
  xml = musicxml();
  EXPECT_NE(xml.find("<sign>F</sign>"), std::string::npos);
  EXPECT_NE(xml.find(R"(<time symbol="cut">)"), std::string::npos);
  EXPECT_NE(xml.find("<fifths>-3</fifths>"), std::string::npos);

  // Invalid settings are refused and leave the score unchanged.
  pages(R"({"op":"new_score","page":{"staff_type":"harp"}})", NS_ERR_INVALID_ARGUMENT);
  pages(R"({"op":"new_score","page":{"fifths":9}})", NS_ERR_INVALID_ARGUMENT);
  pages(R"({"op":"new_score","page":{"systems":0}})", NS_ERR_INVALID_ARGUMENT);
  pages(R"({"op":"new_score","page":{"time":{"beats":3,"beat_type":5}}})", NS_ERR_INVALID_ARGUMENT);
  pages(R"({"op":"new_score","page":{"paper":"b9"}})", NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(systems(0).size(), 4u);
}

// Notes on both piano staves; measure timing stays shared; the MusicXML
// file has one part with two staves.
TEST_F(Pages, PianoNotesOnBothStavesAndMergedExport) {
  pages(R"({"op":"new_score","page":{"systems":1,"measures":2}})");
  auto r = note(0, 0, "E", 5);
  ASSERT_EQ(r["created"].items().size(), 1u);
  r = note(0, 1, "C", 3);
  ASSERT_EQ(r["created"].items().size(), 1u);
  const auto listed = edit(0, R"({"op":"list"})");
  std::vector<std::string> names;
  for (const auto& e : listed["events"].items()) names.push_back(e["name"].asString());
  EXPECT_NE(std::find(names.begin(), names.end(), "E5"), names.end());
  EXPECT_NE(std::find(names.begin(), names.end(), "C3"), names.end());

  const std::string xml = musicxml();
  EXPECT_EQ(countText(xml, "<part id="), 2u);
  EXPECT_EQ(countText(xml, "<pitch>"), 2u);

  const std::string merged = musicxml(R"({"policy":"draft","merge_parts":true,"instrument_name":"Piano",)"
                                      R"("part_names":false,"color_provisional":false,"omission_marks":false})");
  EXPECT_EQ(countText(merged, "<part id="), 1u);
  EXPECT_EQ(countText(merged, "<score-part "), 1u);
  EXPECT_NE(merged.find("<staves>2</staves>"), std::string::npos);
  EXPECT_NE(merged.find("<part-symbol>brace</part-symbol>"), std::string::npos);
  EXPECT_NE(merged.find(R"(<clef number="1">)"), std::string::npos);
  EXPECT_NE(merged.find(R"(<clef number="2">)"), std::string::npos);
  EXPECT_EQ(countText(merged, "<measure "), 2u);
  EXPECT_EQ(countText(merged, "<backup>"), 2u);  // one per measure, back to the bass staff
  EXPECT_EQ(countText(merged, "<staff>1</staff>"), 2u);  // the note and the rest of measure 2
  EXPECT_EQ(countText(merged, "<staff>2</staff>"), 2u);
  EXPECT_NE(merged.find("Piano"), std::string::npos);
  EXPECT_EQ(countText(merged, "<pitch>"), 2u);
  // Bass staff voices are kept apart from the treble ones.
  EXPECT_NE(merged.find("<voice>5</voice>"), std::string::npos);
}

// Insertion before / after / at the end, numbering, preserved content,
// duplicate, move, delete with confirmation, undo and redo of each.
TEST_F(Pages, InsertDuplicateMoveDeleteWithUndo) {
  pages(R"({"op":"new_score","page":{"systems":2,"measures":2}})");
  ASSERT_EQ(note(0, 0, "G", 4)["created"].items().size(), 1u);
  const std::string original = musicxml();
  const auto uid0 = pages(R"({"op":"list"})")["pages"].items()[0]["uid"].asNumber();

  // After the current page (inherits: no new clef, key or time).
  auto r = pages(R"({"op":"insert_blank","index":1,"page":{"systems":1,"measures":3}})");
  EXPECT_EQ(r["focus"].asInt(), 1);
  ASSERT_EQ(r["page_count"].asInt(), 2);
  EXPECT_EQ(r["label"].asString(), "Add Blank Page");
  EXPECT_TRUE(r["can_undo"].asBool());
  auto s1 = systems(1);
  ASSERT_EQ(s1.size(), 1u);
  EXPECT_EQ(s1[0]["measures"].items()[0]["logical_index"].asInt(), 5);
  EXPECT_TRUE(s1[0]["settings"]["fifths"].isNull());  // inherited
  std::string xml = musicxml();
  EXPECT_EQ(countText(xml, "<pitch>"), 1u);
  EXPECT_EQ(countText(xml, "<measure "), 2u * 7u);
  EXPECT_EQ(countText(xml, R"(new-page="yes")"), 2u);  // page 2 starts a page (each part)
  EXPECT_EQ(countText(xml, "<sign>G</sign>"), 1u);     // no restated clef

  // Before the first page: explicit context, numbering shifts.
  r = pages(R"({"op":"insert_blank","index":0,"page":{"systems":1,"measures":1,"fifths":1}})");
  ASSERT_EQ(r["page_count"].asInt(), 3);
  EXPECT_EQ(r["pages"].items()[1]["uid"].asNumber(), uid0);
  EXPECT_EQ(systems(1)[0]["measures"].items()[0]["logical_index"].asInt(), 2);
  EXPECT_EQ(systems(2)[0]["measures"].items()[0]["logical_index"].asInt(), 6);
  xml = musicxml();
  EXPECT_EQ(countText(xml, "<pitch>"), 1u);
  EXPECT_EQ(countText(xml, "<measure "), 2u * 8u);
  // The note of the old first page is still there and still editable.
  {
    const auto ev = edit(1, R"({"op":"list"})")["events"].items();
    int notes = 0;
    for (const auto& e : ev) notes += e["kind"].asString() == "note" ? 1 : 0;
    EXPECT_EQ(notes, 1);
  }
  // Its edit history moved with it.
  char* label = nullptr;
  ASSERT_EQ(ns_session_undo(s_, 1, &label), NS_OK) << lastError();
  ns_string_free(label);
  EXPECT_EQ(countText(musicxml(), "<pitch>"), 0u);
  ASSERT_EQ(ns_session_redo(s_, 1, &label), NS_OK) << lastError();
  ns_string_free(label);
  EXPECT_EQ(countText(musicxml(), "<pitch>"), 1u);

  // Undo the two insertions: the original score again.
  r = pages(R"({"op":"undo"})");
  EXPECT_EQ(r["label"].asString(), "Add Blank Page");
  pages(R"({"op":"undo"})");
  EXPECT_EQ(musicxml(), original);
  EXPECT_FALSE(pages(R"({"op":"list"})")["can_undo"].asBool(true));
  pages(R"({"op":"undo"})", NS_ERR_STATE);
  // Redo both.
  pages(R"({"op":"redo"})");
  r = pages(R"({"op":"redo"})");
  EXPECT_EQ(r["page_count"].asInt(), 3);
  EXPECT_EQ(countText(musicxml(), "<measure "), 2u * 8u);

  // Duplicate the page with the note (index 1) → index 2.
  r = pages(R"({"op":"duplicate","index":1})");
  ASSERT_EQ(r["page_count"].asInt(), 4);
  EXPECT_EQ(r["focus"].asInt(), 2);
  EXPECT_EQ(countText(musicxml(), "<pitch>"), 2u);
  // The copy is independent.
  ASSERT_EQ(note(2, 1, "C", 3)["created"].items().size(), 1u);
  EXPECT_EQ(countText(musicxml(), "<pitch>"), 3u);
  ASSERT_EQ(ns_session_undo(s_, 2, &label), NS_OK);
  ns_string_free(label);

  // Move the duplicate to the front, then back.
  r = pages(R"({"op":"move","from":2,"to":0})");
  EXPECT_EQ(r["label"].asString(), "Move Page Up");
  EXPECT_EQ(r["pages"].items()[0]["events"].asInt(), 1);
  EXPECT_EQ(systems(0)[0]["measures"].items()[0]["logical_index"].asInt(), 1);
  pages(R"({"op":"undo"})");
  EXPECT_EQ(pages(R"({"op":"list"})")["pages"].items()[2]["events"].asInt(), 1);

  // Delete: a page with notes needs confirmation; undo restores it.
  pages(R"({"op":"delete","index":1})", NS_ERR_STATE);
  r = pages(R"({"op":"delete","index":1,"confirm":true})");
  EXPECT_EQ(r["page_count"].asInt(), 3);
  EXPECT_EQ(countText(musicxml(), "<pitch>"), 1u);
  r = pages(R"({"op":"undo"})");
  EXPECT_EQ(r["page_count"].asInt(), 4);
  EXPECT_EQ(r["pages"].items()[1]["uid"].asNumber(), uid0);
  EXPECT_EQ(countText(musicxml(), "<pitch>"), 2u);
  // An empty page is deleted without confirmation; the last page stays.
  pages(R"({"op":"delete","index":3})");
  pages(R"({"op":"delete","index":0})");
  pages(R"({"op":"delete","index":0,"confirm":true})");
  pages(R"({"op":"delete","index":0,"confirm":true})", NS_ERR_STATE);
  pages(R"({"op":"move","from":0,"to":3})", NS_ERR_INVALID_ARGUMENT);
}

// A blank page appended to (and inserted into) a recognised scanned score:
// the scanned page is untouched and is never re-recognised by the operation.
TEST_F(Pages, BlankPagesInImportedScore) {
  ASSERT_EQ(ns_session_open(s_, scannedPage(dir_).c_str()), NS_OK) << lastError();
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_DURATION, NS_RUN_UP_TO), NS_OK) << lastError();
  const std::string before = musicxml();
  const auto scannedSystems = systems(0);
  ASSERT_EQ(scannedSystems.size(), 1u);
  const int scannedMeasures = static_cast<int>(scannedSystems[0]["measures"].items().size());

  auto r = pages(R"({"op":"insert_blank","page":{"staff_type":"treble","systems":2,"measures":2}})");
  ASSERT_EQ(r["page_count"].asInt(), 2);
  EXPECT_FALSE(r["blank_score"].asBool(true));
  EXPECT_FALSE(r["pages"].items()[0]["blank"].asBool(true));
  EXPECT_EQ(r["pages"].items()[0]["source"].asInt(), 0);
  EXPECT_TRUE(r["pages"].items()[1]["blank"].asBool());
  EXPECT_EQ(ns_session_stage_state(s_, 0, NS_STAGE_DURATION), NS_STATE_COMPLETED);
  // Numbering continues after the scanned measures.
  EXPECT_EQ(systems(1)[0]["measures"].items()[0]["logical_index"].asInt(), scannedMeasures + 1);
  std::string xml = musicxml();
  EXPECT_EQ(countText(xml, "<measure "), static_cast<std::size_t>(scannedMeasures + 4));
  EXPECT_EQ(countText(xml, R"(new-page="yes")"), 1u);
  // The scanned measures are exported as before.
  EXPECT_EQ(xml.substr(xml.find("<part id=\"P1\">"), 200), before.substr(before.find("<part id=\"P1\">"), 200));

  // Before the scanned page: the scanned page moves to index 1 and keeps
  // its results; recognising it again uses its source page.
  r = pages(R"({"op":"insert_blank","index":0,"page":{"staff_type":"treble","systems":1,"measures":1}})");
  EXPECT_EQ(r["pages"].items()[1]["source"].asInt(), 0);
  EXPECT_EQ(ns_session_stage_state(s_, 1, NS_STAGE_DURATION), NS_STATE_COMPLETED);
  ASSERT_EQ(ns_session_run(s_, 1, NS_STAGE_DURATION, NS_RUN_RERUN), NS_OK) << lastError();
  EXPECT_EQ(systems(1).size(), 1u);
  EXPECT_FALSE(systems(1)[0]["inserted"].asBool(true));
  EXPECT_EQ(systems(1)[0]["measures"].items()[0]["logical_index"].asInt(), 2);

  // The document summary lists the score pages.
  const auto info = navasync::parseJson(takeString(ns_session_json(s_, 0, NS_JSON_DOCUMENT)));
  ASSERT_TRUE(info);
  ASSERT_EQ((*info)["score_pages"].items().size(), 3u);
  EXPECT_EQ((*info)["score_pages"].items()[1]["source"].asInt(), 0);
  EXPECT_TRUE((*info)["score_pages"].items()[0]["blank"].asBool());
  // Thumbnails of blank pages are plain paper.
  ns_image thumb{};
  ASSERT_EQ(ns_session_thumbnail(s_, 0, 200, &thumb), NS_OK) << lastError();
  EXPECT_GT(thumb.width, 0);
  EXPECT_GT(thumb.height, thumb.width);
  EXPECT_EQ(thumb.pixels[0], 255);
  ns_image_free(&thumb);
}

// Saving and reopening: the page order and each page's corrections.
TEST_F(Pages, SaveAndRestore) {
  pages(R"({"op":"new_score","page":{"systems":2,"measures":2,"fifths":-1},"pages":2})");
  ASSERT_EQ(note(1, 1, "A", 2)["created"].items().size(), 1u);
  pages(R"({"op":"insert_blank","index":1,"page":{"staff_type":"treble","systems":1}})");
  const std::string xml = musicxml();
  const auto list = pages(R"({"op":"list"})");
  std::vector<std::string> sets;
  for (int p = 0; p < 3; ++p) sets.push_back(takeString(ns_session_json(s_, p, NS_JSON_CORRECTION_SET)));

  ns_session* other = ns_session_create();
  std::string restore = R"({"op":"restore","pages":[)";
  for (std::size_t i = 0; i < list["pages"].items().size(); ++i) {
    const auto& settings = list["pages"].items()[i]["settings"];
    restore += (i ? "," : "") + std::string(R"({"blank":{"staff_type":")") + settings["staff_type"].asString() +
               R"(","paper":")" + settings["paper"].asString() + R"("}})";
  }
  restore += "]}";
  const auto r = pages(restore, NS_OK, other);
  EXPECT_TRUE(r["blank_score"].asBool());
  ASSERT_EQ(ns_session_page_count(other), 3);
  for (int p = 0; p < 3; ++p) {
    ASSERT_EQ(ns_session_import_corrections(other, p, sets[static_cast<std::size_t>(p)].c_str()), NS_OK) << lastError();
  }
  EXPECT_EQ(musicxml(R"({"policy":"draft"})", other), xml);
  ns_session_destroy(other);
}

// A score of blank pages is rendered page by page: one rendered page per
// score page, whatever their content.
TEST_F(Pages, RenderedPagesFollowTheScorePages) {
  pages(R"({"op":"new_score","page":{"systems":4,"measures":4},"pages":2})");
  EXPECT_EQ(renderedPages(), 2);
  pages(R"({"op":"insert_blank","index":1,"page":{"systems":1,"measures":2}})");
  EXPECT_EQ(renderedPages(), 3);
  pages(R"({"op":"undo"})");
  EXPECT_EQ(renderedPages(), 2);
  // Single staves, landscape.
  pages(R"({"op":"new_score","page":{"staff_type":"treble","systems":6,"orientation":"landscape"},"pages":3})");
  EXPECT_EQ(renderedPages(), 3);
}
