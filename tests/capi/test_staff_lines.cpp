// Step 16.9: empty staff lines (systems) inserted anywhere in the digital
// score, through the C ABI only (ns_session_music_edit JSON operations), the
// way the Dart FFI bindings use it.

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <map>
#include <set>
#include <random>
#include <string>
#include <vector>

#include <opencv2/core.hpp>

#include "fixtures.hpp"
#include "labeled_score.hpp"
#include "navasync/io/json_reader.hpp"
#include "navasync/navasync_c.h"
#include "recognition_fixture.hpp"
#include "synthetic_score.hpp"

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

/// The MusicXML with its <note> content only (pitch, rest, duration, type...),
/// per part, to compare the music of existing measures.
std::vector<std::string> measuresOf(const std::string& xml) {
  std::vector<std::string> out;
  for (std::size_t p = xml.find("<measure "); p != std::string::npos; p = xml.find("<measure ", p + 1)) {
    const std::size_t e = xml.find("</measure>", p);
    out.push_back(xml.substr(p, e - p));
  }
  return out;
}

class StaffLines : public ::testing::Test {
 protected:
  static void SetUpTestSuite() {
    dir_ = fs::temp_directory_path() /
           ("navasync_staff_lines_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "_" +
            std::to_string(std::random_device{}()));
    fs::remove_all(dir_);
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

  JsonValue edit(int page, const std::string& req, ns_status expected = NS_OK) {
    char* r = nullptr;
    const ns_status st = ns_session_music_edit(s_, page, req.c_str(), &r);
    EXPECT_EQ(st, expected) << req << ": " << lastError();
    auto doc = navasync::parseJson(st == NS_OK ? takeString(r) : std::string("{}"));
    return doc ? *doc : JsonValue{};
  }
  std::vector<JsonValue> systems(int page = 0) {
    const JsonValue doc = edit(page, R"({"op":"list_systems"})");
    return doc["systems"].items();
  }
  std::map<std::string, JsonValue> events(int page = 0) {
    std::map<std::string, JsonValue> m;
    const JsonValue doc = edit(page, R"({"op":"list"})");
    for (const auto& e : doc["events"].items()) m[e["id"].asString()] = e;
    return m;
  }
  std::string musicxml(int page = 0) {
    char* r = nullptr;
    EXPECT_EQ(ns_session_preview_musicxml(s_, page, R"({"policy":"draft"})", &r), NS_OK) << lastError();
    auto doc = navasync::parseJson(takeString(r));
    return doc ? (*doc)["musicxml"].asString() : std::string();
  }
  void undo(int n, int page = 0) {
    for (int i = 0; i < n; ++i) {
      char* label = nullptr;
      ASSERT_EQ(ns_session_undo(s_, page, &label), NS_OK) << i << ": " << lastError();
      ns_string_free(label);
    }
  }
  void redo(int n, int page = 0) {
    for (int i = 0; i < n; ++i) {
      char* label = nullptr;
      ASSERT_EQ(ns_session_redo(s_, page, &label), NS_OK) << i << ": " << lastError();
      ns_string_free(label);
    }
  }

  static fs::path dir_;
  ns_session* s_ = nullptr;
};
fs::path StaffLines::dir_;

/// One piano-like system (treble + bass, F major, 4/4), two measures.
std::string pianoPage(const fs::path& dir) {
  constexpr int d = 20;
  LabeledScoreBuilder b(pageOptions(d, 2));
  b.barline(0, 90, 0, 2);
  b.clef(0, 110, "treble");
  b.clef(1, 110, "bass");
  b.markKeySignature(b.flat(0, 110 + 2 * d + d / 2, 4));
  b.markKeySignature(b.flat(1, 110 + 3 * d + d / 2, 6));
  b.timeSignature(0, 110 + 6 * d, 4, 4);
  b.timeSignature(1, 110 + 6 * d, 4, 4);
  b.note(0, 110 + 10 * d, 4, "filled", 1);
  b.note(0, 110 + 13 * d, 2, "filled", 1);
  b.chord(0, 110 + 17 * d, {4, 6}, "half", 1);
  b.note(1, 110 + 10 * d, 4, "half", -1);
  b.note(1, 110 + 15 * d, 6, "half", -1);
  b.barline(0, 110 + 22 * d, 0, 2);
  b.note(0, 110 + 26 * d, 5, "half", 1);
  b.rest(0, 110 + 31 * d, "half");
  b.rest(1, 110 + 28 * d, "whole");
  b.barline(0, 110 + 36 * d, 0, 2);
  const auto page = b.finish();
  const fs::path file = dir / "piano.png";
  writeBytes(file, encodePngWithDpi(page.image, 300));
  return file.string();
}

/// Two one-staff systems: treble 3/4 on the first; the second restates the
/// clef only (its meter is inherited).
std::string twoLinePage(const fs::path& dir) {
  constexpr int d = 20;
  LabeledScoreBuilder b(pageOptions(d, 2));
  for (int s = 0; s < 2; ++s) {
    b.clef(s, 110, "treble");
    if (s == 0) b.timeSignature(0, 110 + 3 * d, 3, 4);
    b.note(s, 110 + 9 * d, 5, "filled", 1);
    b.note(s, 110 + 13 * d, 4, "filled", 1);
    b.note(s, 110 + 17 * d, 3, "filled", 1);
    b.barline(s, 110 + 21 * d);
    b.note(s, 110 + 25 * d, 6, "half", 1);
    b.rest(s, 110 + 30 * d, "quarter");
    b.barline(s, 110 + 34 * d);
  }
  const auto page = b.finish();
  const fs::path file = dir / "two_lines.png";
  writeBytes(file, encodePngWithDpi(page.image, 300));
  return file.string();
}

/// One page of `lines` one-staff systems (treble 4/4, two measures each).
std::string manyLinePage(const fs::path& dir, int lines) {
  constexpr int d = 20;
  LabeledScoreBuilder b(pageOptions(d, lines));
  for (int s = 0; s < lines; ++s) {
    b.clef(s, 110, "treble");
    if (s == 0) b.timeSignature(0, 110 + 3 * d, 4, 4);
    b.note(s, 110 + 9 * d, 4 + s % 3, "half", 1);
    b.note(s, 110 + 15 * d, 3, "half", 1);
    b.barline(s, 110 + 21 * d);
    b.rest(s, 110 + 27 * d, "whole");
    b.barline(s, 110 + 34 * d);
  }
  const auto page = b.finish();
  const fs::path file = dir / ("lines_" + std::to_string(lines) + ".png");
  writeBytes(file, encodePngWithDpi(page.image, 300));
  return file.string();
}

}  // namespace

// Insertion below, at the start (several at once, other clef, key and time),
// context inheritance and restoration, measure numbering, notes, chords,
// copy/paste, transposition, measures, deletion with confirmation, one
// undo step per operation, persistence and recognition reruns.
TEST_F(StaffLines, PianoSystemInsertionEditingHistoryAndPersistence) {
  ASSERT_EQ(ns_session_open(s_, pianoPage(dir_).c_str()), NS_OK) << lastError();
  char* out = nullptr;
  EXPECT_EQ(ns_session_music_edit(s_, 0, R"({"op":"list_systems"})", &out), NS_ERR_STATE);
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_DURATION, NS_RUN_UP_TO), NS_OK) << lastError();

  auto sys = systems();
  ASSERT_EQ(sys.size(), 1u);
  EXPECT_FALSE(sys[0]["inserted"].asBool(true));
  ASSERT_EQ(sys[0]["staves"].items().size(), 2u);
  ASSERT_EQ(sys[0]["measures"].items().size(), 2u);
  EXPECT_EQ(sys[0]["end_context"]["clefs"].items()[0].asString(), "treble");
  EXPECT_EQ(sys[0]["end_context"]["clefs"].items()[1].asString(), "bass");
  EXPECT_EQ(sys[0]["end_context"]["fifths"].asInt(), -1);
  EXPECT_EQ(sys[0]["end_context"]["time"]["beats"].asInt(), 4);
  const int detected = sys[0]["system_index"].asInt();
  const std::string original = musicxml();
  const auto originalMeasures = measuresOf(original);
  ASSERT_EQ(originalMeasures.size(), 4u);  // 2 parts × 2 measures
  auto before = events();
  std::map<std::string, std::string> names;
  for (const auto& [id, e] : before) names[id] = e["name"].asString() + "|" + e["measure_id"].asString();
  int steps = 0;

  // Refusals change nothing.
  edit(0, R"({"op":"insert_system","position":"middle"})", NS_ERR_INVALID_ARGUMENT);
  edit(0, R"({"op":"insert_system","position":"below","system_index":99})", NS_ERR_INVALID_ARGUMENT);
  edit(0, R"({"op":"insert_system","count":0})", NS_ERR_INVALID_ARGUMENT);
  edit(0, R"({"op":"insert_system","measures":65})", NS_ERR_INVALID_ARGUMENT);
  edit(0, R"({"op":"insert_system","clefs":["soprano"]})", NS_ERR_INVALID_ARGUMENT);
  edit(0, R"({"op":"insert_system","fifths":9})", NS_ERR_INVALID_ARGUMENT);
  edit(0, R"({"op":"delete_system","system":"N1"})", NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(systems().size(), 1u);
  EXPECT_EQ(musicxml(), original);

  // 1. Below the system: inherits two staves, clefs, key and time.
  auto r = edit(0, R"({"op":"insert_system","position":"below","system_index":)" + std::to_string(detected) +
                       R"(,"measures":3})");
  ++steps;
  ASSERT_EQ(r["created"].items().size(), 1u);
  const std::string below = r["created"].items()[0].asString();
  EXPECT_TRUE(r["warnings"].items().empty());
  sys = systems();
  ASSERT_EQ(sys.size(), 2u);
  EXPECT_TRUE(sys[1]["inserted"].asBool());
  EXPECT_EQ(sys[1]["id"].asString(), below);
  ASSERT_EQ(sys[1]["staves"].items().size(), 2u);
  ASSERT_EQ(sys[1]["measures"].items().size(), 3u);
  EXPECT_EQ(sys[1]["measures"].items()[0]["logical_index"].asInt(), 3);
  EXPECT_EQ(sys[1]["start_context"]["clefs"].items()[1].asString(), "bass");
  EXPECT_EQ(sys[1]["start_context"]["fifths"].asInt(), -1);
  EXPECT_EQ(sys[1]["start_context"]["time"]["beats"].asInt(), 4);
  EXPECT_TRUE(sys[1]["settings"]["fifths"].isNull());  // inherited, not copied
  std::string xml = musicxml();
  auto ms = measuresOf(xml);
  ASSERT_EQ(ms.size(), 10u);  // 2 parts × 5 measures
  EXPECT_EQ(countText(xml, R"(<rest measure="yes"/>)"), 6u + countText(original, R"(<rest measure="yes"/>)"));
  // The existing measures are unchanged.
  EXPECT_EQ(ms[0], originalMeasures[0]);
  EXPECT_EQ(ms[1], originalMeasures[1]);
  EXPECT_EQ(ms[5], originalMeasures[2]);
  EXPECT_EQ(ms[6], originalMeasures[3]);
  const int bottomStaff = sys[1]["staves"].items()[1].asInt();
  const int topStaff = sys[1]["staves"].items()[0].asInt();
  const std::string bm1 = sys[1]["measures"].items()[0]["id"].asString();
  const std::string bm2 = sys[1]["measures"].items()[1]["id"].asString();

  // 2. At the start: two lines at once, alto + bass, D major, 3/4.
  r = edit(0, R"({"op":"insert_system","position":"start","count":2,"measures":2,"clefs":["alto","bass"],)"
              R"("fifths":2,"time":{"beats":3,"beat_type":4}})");
  ++steps;
  ASSERT_EQ(r["created"].items().size(), 2u);
  sys = systems();
  ASSERT_EQ(sys.size(), 4u);
  EXPECT_TRUE(sys[0]["inserted"].asBool());
  EXPECT_TRUE(sys[1]["inserted"].asBool());
  EXPECT_FALSE(sys[2]["inserted"].asBool(true));
  EXPECT_TRUE(sys[3]["inserted"].asBool());
  EXPECT_EQ(sys[0]["start_context"]["clefs"].items()[0].asString(), "alto");
  EXPECT_EQ(sys[1]["start_context"]["fifths"].asInt(), 2);
  EXPECT_EQ(sys[1]["start_context"]["time"]["beats"].asInt(), 3);
  // Measure numbering follows the score order.
  EXPECT_EQ(sys[0]["measures"].items()[0]["logical_index"].asInt(), 1);
  EXPECT_EQ(sys[2]["measures"].items()[0]["logical_index"].asInt(), 5);
  EXPECT_EQ(sys[3]["measures"].items()[0]["logical_index"].asInt(), 7);
  // The detected system keeps its own context, and its notes their pitches.
  EXPECT_EQ(sys[2]["start_context"]["clefs"].items()[0].asString(), "treble");
  EXPECT_EQ(sys[2]["start_context"]["fifths"].asInt(), -1);
  EXPECT_EQ(sys[2]["start_context"]["time"]["beats"].asInt(), 4);
  for (const auto& [id, e] : events()) {
    if (names.count(id)) {
      EXPECT_EQ(e["name"].asString() + "|" + e["measure_id"].asString(), names[id]) << id;
    }
  }
  xml = musicxml();
  ASSERT_EQ(measuresOf(xml).size(), 18u);
  EXPECT_NE(xml.find("<fifths>2</fifths>"), std::string::npos);
  EXPECT_NE(xml.find("<beats>3</beats>"), std::string::npos);
  EXPECT_NE(xml.find("<sign>C</sign>"), std::string::npos);
  // The restored context is written where the detected system starts.
  EXPECT_NE(xml.find("<fifths>-1</fifths>"), std::string::npos);

  // Staff indices of an inserted line do not change when others are added.
  EXPECT_EQ(sys[3]["staves"].items()[0].asInt(), topStaff);
  EXPECT_EQ(sys[3]["staves"].items()[1].asInt(), bottomStaff);

  // 3. Notes, a rest and a chord on the inserted line (key F: B is flat).
  r = edit(0, R"({"op":"insert_note","staff":)" + std::to_string(topStaff) + R"(,"measure_id":")" + bm1 +
                  R"(","position":4,"type":"quarter"})");
  ++steps;
  const std::string n1 = r["created"].items()[0].asString();
  r = edit(0, R"({"op":"insert_note","staff":)" + std::to_string(topStaff) + R"(,"measure_id":")" + bm1 +
                  R"(","position":3,"type":"quarter","after":")" + n1 + R"("})");
  ++steps;
  const std::string n2 = r["created"].items()[0].asString();
  r = edit(0, R"({"op":"insert_rest","staff":)" + std::to_string(bottomStaff) + R"(,"measure_id":")" + bm1 +
                  R"(","type":"whole","full_measure":true})");
  ++steps;
  auto ev = events();
  ASSERT_EQ(ev.count(n1), 1u);
  EXPECT_EQ(ev[n1]["name"].asString(), "Bb4");
  EXPECT_EQ(ev[n1]["measure_id"].asString(), bm1);
  EXPECT_EQ(ev[n1]["staff_index"].asInt(), topStaff);
  EXPECT_EQ(ev[n1]["provenance"].asString(), "inserted");
  EXPECT_EQ(ev[n2]["name"].asString(), "A4");
  EXPECT_LT(ev[n1]["order"].asNumber(), ev[n2]["order"].asNumber());
  // Transpose and duration change.
  edit(0, R"({"op":"move","events":[")" + n2 + R"("],"semitones":2})");
  ++steps;
  edit(0, R"({"op":"set_duration","events":[")" + n1 + R"("],"type":"half"})");
  ++steps;
  ev = events();
  EXPECT_EQ(ev[n2]["name"].asString(), "B4");
  EXPECT_EQ(ev[n1]["type"].asString(), "half");

  // 4. Copy an existing measure's notes and paste them into the inserted line.
  std::vector<std::string> sourceIds;
  const std::string firstMeasure = sys[2]["measures"].items()[0]["id"].asString();
  const int detectedTop = sys[2]["staves"].items()[0].asInt();
  for (const auto& [id, e] : ev) {
    if (e["measure_id"].asString() == firstMeasure && e["staff_index"].asInt() == detectedTop) sourceIds.push_back(id);
  }
  ASSERT_GE(sourceIds.size(), 3u);
  std::string ids;
  for (const auto& id : sourceIds) ids += (ids.empty() ? "\"" : ",\"") + id + "\"";
  char* clip = nullptr;
  ASSERT_EQ(ns_session_music_edit(s_, 0, (R"({"op":"copy","events":[)" + ids + "]}").c_str(), &clip), NS_OK)
      << lastError();
  const std::string clipText = takeString(clip);
  r = edit(0, R"({"op":"paste","clipboard":)" + clipText + R"(,"destination":{"staff":)" + std::to_string(topStaff) +
                  R"(,"measure_id":")" + bm2 + R"(","position":"start"}})");
  ++steps;
  ASSERT_EQ(r["created"].items().size(), sourceIds.size());
  ev = events();
  std::multiset<std::string> copied, pasted;
  for (const auto& id : sourceIds) copied.insert(ev[id]["name"].asString());
  for (const auto& v : r["created"].items()) {
    EXPECT_EQ(ev[v.asString()]["measure_id"].asString(), bm2);
    pasted.insert(ev[v.asString()]["name"].asString());
  }
  EXPECT_EQ(copied, pasted);
  xml = musicxml();
  EXPECT_GE(countText(xml, "<chord/>"), 2u);  // the copied chord, and the original

  // 5. Measures of an inserted line: add one before, then remove, with
  // confirmation when it has content; ids of the other measures are kept.
  edit(0, R"({"op":"insert_measure","system":")" + below + R"(","before":")" + bm1 + R"("})");
  ++steps;
  sys = systems();
  ASSERT_EQ(sys[3]["measures"].items().size(), 4u);
  EXPECT_EQ(sys[3]["measures"].items()[1]["id"].asString(), bm1);
  EXPECT_EQ(events()[n1]["measure_id"].asString(), bm1);
  edit(0, R"({"op":"delete_measure","system":")" + below + R"(","measure_id":")" + bm1 + R"("})",
       NS_ERR_INVALID_ARGUMENT);
  r = edit(0, R"({"op":"delete_measure","system":")" + below + R"(","measure_id":")" + bm1 + R"(","confirm":true})");
  ++steps;
  EXPECT_EQ(events().count(n1), 0u);
  edit(0, R"({"op":"set_system_measures","system":")" + below + R"(","measures":5})");
  ++steps;
  EXPECT_EQ(systems()[3]["measures"].items().size(), 5u);
  edit(0, R"({"op":"set_system_context","system":")" + below + R"(","fifths":0})");
  ++steps;
  EXPECT_EQ(systems()[3]["start_context"]["fifths"].asInt(), 0);

  // 6. Deletion: refused for a scanned line, confirmed when not empty.
  const std::string first = systems()[0]["id"].asString();
  edit(0, R"({"op":"delete_system","system":")" + below + R"("})", NS_ERR_INVALID_ARGUMENT);
  edit(0, R"({"op":"delete_system","system":")" + first + R"("})");  // empty: no confirmation
  ++steps;
  EXPECT_EQ(systems().size(), 3u);
  const std::string edited = musicxml();

  // History: one step per operation.
  undo(steps);
  EXPECT_EQ(musicxml(), original);
  EXPECT_EQ(systems().size(), 1u);
  redo(steps);
  EXPECT_EQ(musicxml(), edited);

  // Persistence (correction set round trip) and reruns of recognition,
  // including staff detection: the inserted lines and their notes are kept.
  const std::string set = takeString(ns_session_json(s_, 0, NS_JSON_CORRECTION_SET));
  ASSERT_EQ(ns_session_discard_corrections(s_, 0), NS_OK);
  EXPECT_EQ(musicxml(), original);
  ASSERT_EQ(ns_session_import_corrections(s_, 0, set.c_str()), NS_OK) << lastError();
  EXPECT_EQ(musicxml(), edited);
  ASSERT_EQ(ns_session_invalidate(s_, 0, NS_STAGE_NOTEHEADS, 0), NS_OK);
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_DURATION, NS_RUN_UP_TO), NS_OK) << lastError();
  EXPECT_EQ(musicxml(), edited);
  ASSERT_EQ(ns_session_invalidate(s_, 0, NS_STAGE_STAFF_DETECTION, 0), NS_OK);
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_DURATION, NS_RUN_UP_TO), NS_OK) << lastError();
  EXPECT_EQ(musicxml(), edited);
  const std::string corrections = takeString(ns_session_json(s_, 0, NS_JSON_CORRECTIONS));
  EXPECT_EQ(corrections.find("review_position"), std::string::npos) << corrections;

  // The musical data export lists the inserted systems in score order.
  const auto data = navasync::parseJson(takeString(ns_session_json(s_, 0, NS_JSON_MUSICAL_DATA)));
  ASSERT_TRUE(data);
  const auto& dataSystems = (*data)["systems"].items();
  ASSERT_EQ(dataSystems.size(), 3u);
  EXPECT_TRUE(dataSystems[0].has("inserted_system"));
  EXPECT_FALSE(dataSystems[1].has("inserted_system"));
  EXPECT_EQ(dataSystems[2]["inserted_system"].asString(), below);

  // Rendering: each staff line starts a rendered system, without a layout,
  // with the automatic layout and with a fixed count (inserted lines act as
  // manual breaks, so the request is still achieved).
  for (const char* request : {R"({"policy":"draft"})", R"({"policy":"draft","layout":{"measures_per_system":0}})",
                              R"({"policy":"draft","layout":{"measures_per_system":2}})"}) {
    ASSERT_EQ(ns_session_render_preview(s_, 0, request, &out), NS_OK) << lastError();
    const auto render = navasync::parseJson(takeString(out));
    ASSERT_TRUE(render);
    EXPECT_EQ((*render)["status"].asString(), "rendered") << request;
    EXPECT_EQ((*render)["report"]["unmapped"].asInt(), 0) << request;
    int svgSystems = 0;
    for (int p = 1; p <= ns_session_rendered_page_count(s_); ++p) {
      ASSERT_EQ(ns_session_rendered_svg(s_, p, &out), NS_OK) << lastError();
      svgSystems += static_cast<int>(countText(takeString(out), "class=\"system\""));
    }
    EXPECT_GE(svgSystems, 3) << request;
    if (std::string(request).find(":2}") != std::string::npos) {
      ASSERT_EQ(ns_session_rendered_json(s_, NS_RENDER_REPORT, &out), NS_OK);
      const auto rep = navasync::parseJson(takeString(out));
      ASSERT_TRUE(rep);
      EXPECT_TRUE((*rep)["layout"]["requested_achieved"].asBool(false)) << request;
    }
  }
}

// Between two one-staff systems, with another time signature: the following
// system keeps its inherited 3/4 and complete measures; multiple lines.
TEST_F(StaffLines, BetweenSystemsWithDifferentMeter) {
  ASSERT_EQ(ns_session_open(s_, twoLinePage(dir_).c_str()), NS_OK) << lastError();
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_DURATION, NS_RUN_UP_TO), NS_OK) << lastError();
  auto sys = systems();
  ASSERT_EQ(sys.size(), 2u);
  ASSERT_EQ(sys[1]["start_context"]["time"]["beats"].asInt(), 3);
  const std::string original = musicxml();
  const auto rhythm = takeString(ns_session_json(s_, 0, NS_JSON_MEASURE_RHYTHM));

  auto r = edit(0, R"({"op":"insert_system","position":"above","system_index":)" +
                       std::to_string(sys[1]["system_index"].asInt()) +
                       R"(,"count":3,"measures":2,"time":{"beats":2,"beat_type":4,"symbol":"numeric"}})");
  ASSERT_EQ(r["created"].items().size(), 3u);
  sys = systems();
  ASSERT_EQ(sys.size(), 5u);
  for (int k : {1, 2, 3}) {
    EXPECT_TRUE(sys[k]["inserted"].asBool()) << k;
    EXPECT_EQ(sys[k]["start_context"]["time"]["beats"].asInt(), 2) << k;
    EXPECT_EQ(sys[k]["start_context"]["clefs"].items()[0].asString(), "treble") << k;
  }
  EXPECT_EQ(sys[1]["id"].asString(), r["created"].items()[0].asString());
  EXPECT_FALSE(sys[4]["inserted"].asBool(true));
  EXPECT_EQ(sys[4]["start_context"]["time"]["beats"].asInt(), 3);
  EXPECT_EQ(sys[4]["measures"].items()[0]["logical_index"].asInt(), 9);
  // The following system's rhythm is unchanged (still complete in 3/4).
  EXPECT_EQ(takeString(ns_session_json(s_, 0, NS_JSON_MEASURE_RHYTHM)).find("overfilled"), rhythm.find("overfilled"));
  const std::string xml = musicxml();
  EXPECT_EQ(measuresOf(xml).size(), 10u);
  // 2/4 for the inserted lines, 3/4 again for the last system.
  EXPECT_EQ(countText(xml, "<beats>3</beats>"), 2u);
  EXPECT_EQ(countText(xml, "<beats>2</beats>"), 1u);
  EXPECT_EQ(countText(xml, R"(<rest measure="yes"/>)"), 6u + countText(original, R"(<rest measure="yes"/>)"));
  // Several lines at the same place: each new one goes right above.
  r = edit(0, R"({"op":"insert_system","position":"above","system")" + std::string(":\"") + sys[2]["id"].asString() +
                  R"("})");
  sys = systems();
  ASSERT_EQ(sys.size(), 6u);
  EXPECT_EQ(sys[2]["id"].asString(), r["created"].items()[0].asString());
  EXPECT_EQ(sys[2]["measures"].items().size(), 4u);  // default measures
  undo(2);
  EXPECT_EQ(musicxml(), original);
}

// A page without any staff (an empty score): the first staff line needs its
// clef, key and time chosen; then it is an ordinary editable system.
TEST_F(StaffLines, EmptyScore) {
  cv::Mat blank(900, 1200, CV_8UC1, cv::Scalar(255));
  const fs::path file = dir_ / "blank.png";
  writeBytes(file, encodePngWithDpi(blank, 300));
  ASSERT_EQ(ns_session_open(s_, file.string().c_str()), NS_OK) << lastError();
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_DURATION, NS_RUN_UP_TO), NS_OK) << lastError();
  EXPECT_TRUE(systems().empty());
  // Without a chosen context: inserted, with a warning.
  auto r = edit(0, R"({"op":"insert_system","position":"end","staves":1})");
  EXPECT_EQ(r["warnings"].items().size(), 1u);
  undo(1);
  r = edit(0, R"({"op":"insert_system","position":"end","staves":2,"measures":2,"clefs":["treble","bass"],)"
              R"("fifths":0,"time":{"symbol":"common"}})");
  EXPECT_TRUE(r["warnings"].items().empty());
  auto sys = systems();
  ASSERT_EQ(sys.size(), 1u);
  EXPECT_EQ(sys[0]["start_context"]["time"]["symbol"].asString(), "common");
  const int staff = sys[0]["staves"].items()[0].asInt();
  r = edit(0, R"({"op":"insert_note","staff":)" + std::to_string(staff) + R"(,"measure_id":")" +
                  sys[0]["measures"].items()[0]["id"].asString() + R"(","step":"G","octave":4,"type":"whole"})");
  const std::string xml = musicxml();
  EXPECT_EQ(countText(xml, "<part id="), 2u);
  EXPECT_EQ(countText(xml, "<pitch>"), 1u);
  EXPECT_EQ(countText(xml, R"(<rest measure="yes"/>)"), 3u);
  EXPECT_NE(xml.find(R"(<time symbol="common">)"), std::string::npos);
  EXPECT_EQ(events()[r["created"].items()[0].asString()]["name"].asString(), "G4");
}

// Two pages: inserted at the end of page 1 and the start of page 2; measure
// numbering continues across pages and page 2 inherits from page 1.
TEST_F(StaffLines, MultiPageScore) {
  if (!ns_pdf_supported()) GTEST_SKIP();
  SyntheticScoreOptions options;
  options.width = 900;
  options.height = 650;
  options.staves = 1;
  options.spacing = 20;
  options.first_staff_top = 200;
  options.seed = 6;
  const auto firstPage = generateScore(options);
  options.with_time_signature = false;
  const auto secondPage = generateScore(options);
  PdfBuilder pdf;
  for (const auto* score : {&firstPage, &secondPage})
    pdf.addPage({score->image.cols * 72.0 / 200, score->image.rows * 72.0 / 200, 0, "", score->image});
  const fs::path file = dir_ / "two_pages.pdf";
  writeBytes(file, pdf.build());
  ASSERT_EQ(ns_session_open(s_, file.string().c_str()), NS_OK) << lastError();
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_DURATION, NS_RUN_UP_TO), NS_OK) << lastError();
  ASSERT_EQ(ns_session_run(s_, 1, NS_STAGE_DURATION, NS_RUN_UP_TO), NS_OK) << lastError();
  const int page1Measures = static_cast<int>(systems(0)[0]["measures"].items().size());
  const int page2First = systems(1)[0]["measures"].items()[0]["logical_index"].asInt();
  ASSERT_EQ(page2First, page1Measures + 1);

  edit(0, R"({"op":"insert_system","position":"end","measures":2})");
  auto r = edit(1, R"({"op":"insert_system","position":"start","measures":3})");
  // The meter is inherited from page 1 (its clef and key are not read on
  // this synthetic page: reported, not invented).
  for (const auto& w : r["warnings"].items()) EXPECT_EQ(w.asString().find("time"), std::string::npos) << w.asString();
  const auto s1 = systems(1);
  ASSERT_EQ(s1.size(), 2u);
  EXPECT_TRUE(s1[0]["inserted"].asBool());
  EXPECT_EQ(s1[0]["measures"].items()[0]["logical_index"].asInt(), page1Measures + 3);
  EXPECT_EQ(s1[1]["measures"].items()[0]["logical_index"].asInt(), page1Measures + 6);
  EXPECT_EQ(s1[0]["start_context"]["time"]["beats"].asInt(), 4);
  EXPECT_TRUE(s1[0]["settings"]["time"].isNull());

  char* out = nullptr;
  ASSERT_EQ(ns_session_preview_musicxml(s_, -1, R"({"policy":"draft"})", &out), NS_OK) << lastError();
  const auto doc = navasync::parseJson(takeString(out));
  ASSERT_TRUE(doc);
  const std::string xml = (*doc)["musicxml"].asString();
  EXPECT_EQ(countText(xml, "<measure "), static_cast<std::size_t>(page1Measures + 2 + 3) +
                                             systems(1)[1]["measures"].items().size());
  EXPECT_EQ(countText(xml, R"(new-page="yes")"), 1u);
}

// The exact requests the Flutter UI sends (StaffLineSettings.request and
// MusicEditRequests), and the preview source map the UI uses to turn a
// click into a staff slot (part, number, page_index, staff_index,
// measure_id) on an inserted line.
TEST_F(StaffLines, RequestsAsSentByTheApplication) {
  ASSERT_EQ(ns_session_open(s_, twoLinePage(dir_).c_str()), NS_OK) << lastError();
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_DURATION, NS_RUN_UP_TO), NS_OK) << lastError();
  auto sys = systems();
  ASSERT_EQ(sys.size(), 2u);
  // Dialog defaults below the first line: everything inherited.
  auto r = edit(0, R"({"op":"insert_system","position":"below","system_index":)" +
                       std::to_string(sys[0]["system_index"].asInt()) + R"(,"count":1,"measures":2,"staves":1})");
  ASSERT_EQ(r["created"].items().size(), 1u) << r["warnings"].items().size();
  // Menu "Insert at End" with an explicit change (dialog: key changed).
  r = edit(0, R"({"op":"insert_system","position":"end","count":2,"measures":3,"staves":1,"fifths":-2,)"
              R"("time":{"beats":6,"beat_type":8,"symbol":"numeric"}})");
  ASSERT_EQ(r["created"].items().size(), 2u);
  // Menu "Insert at Beginning" with all values explicit (empty context).
  r = edit(0, R"({"op":"insert_system","position":"start","count":1,"measures":4,"staves":1,"clefs":["treble"],)"
              R"("fifths":0,"time":{"beats":4,"beat_type":4,"symbol":"numeric"}})");
  ASSERT_EQ(r["created"].items().size(), 1u);
  sys = systems();
  ASSERT_EQ(sys.size(), 6u);
  const JsonValue first = sys[0];
  const JsonValue below = sys[2];
  ASSERT_TRUE(first["inserted"].asBool());
  ASSERT_TRUE(below["inserted"].asBool());

  // The rendered source map must place every inserted measure on its staff.
  // (The application reads it from ns_session_preview_musicxml.)
  char* out = nullptr;
  ASSERT_EQ(ns_session_preview_musicxml(s_, 0, R"({"policy":"draft"})", &out), NS_OK) << lastError();
  const auto render = navasync::parseJson(takeString(out));
  ASSERT_TRUE(render);
  std::map<std::string, JsonValue> byMeasure;
  for (const auto& m : (*render)["source_map"]["measures"].items()) {
    if (m.has("measure_id")) byMeasure[m["measure_id"].asString()] = m;
  }
  for (const auto& s : sys) {
    for (const auto& m : s["measures"].items()) {
      const std::string id = m["id"].asString();
      std::string known;
      for (const auto& [k, v] : byMeasure) known += k + "(" + std::to_string(v["staff_index"].asInt()) + ") ";
      ASSERT_TRUE(byMeasure.count(id)) << id << " position " << s["position"].asInt() << " known: " << known
                                       << " status " << (*render)["status"].asString();
      EXPECT_EQ(byMeasure[id]["staff_index"].asInt(), s["staves"].items()[0].asInt()) << id;
      EXPECT_EQ(byMeasure[id]["page_index"].asInt(), 0) << id;
    }
  }

  // A click on the inserted staff: insert_note as MusicEditRequests builds it.
  const std::string staff = std::to_string(below["staves"].items()[0].asInt());
  const std::string mid = below["measures"].items()[1]["id"].asString();
  r = edit(0, R"({"op":"insert_note","staff":)" + staff + R"(,"measure_id":")" + mid +
                  R"(","position":4,"type":"quarter","dots":0,"accidental":"context"})");
  ASSERT_EQ(r["created"].items().size(), 1u);
  r = edit(0, R"({"op":"insert_rest","staff":)" + staff + R"(,"measure_id":")" + mid +
                  R"(","type":"quarter","dots":0,"full_measure":false})");
  ASSERT_EQ(r["created"].items().size(), 1u);
  EXPECT_EQ(systems()[2]["events"].asInt(), 2);
  // Measures menu, context dialog ("as before" for the clef), delete.
  const std::string id = below["id"].asString();
  edit(0, R"({"op":"set_system_measures","system":")" + id + R"(","measures":3})");
  edit(0, R"({"op":"set_system_context","system":")" + id + R"(","clefs":[],"fifths":3,"time":null})");
  EXPECT_EQ(systems()[2]["start_context"]["fifths"].asInt(), 3);
  // Removing measures with content needs the confirmation (dry run first).
  char* res = nullptr;
  const std::string cut = R"({"op":"set_system_measures","system":")" + id + R"(","measures":1,"validate_only":true})";
  EXPECT_EQ(ns_session_music_edit(s_, 0, cut.c_str(), &res), NS_ERR_INVALID_ARGUMENT);
  EXPECT_NE(lastError().find("confirm"), std::string::npos) << lastError();
  edit(0, R"({"op":"delete_system","system":")" + id + R"("})", NS_ERR_INVALID_ARGUMENT);
  edit(0, R"({"op":"delete_system","system":")" + id + R"(","confirm":true})");
  EXPECT_EQ(systems().size(), 5u);
}

// Digital pagination is derived from the music, not from the scanned pages:
// inserting lines on a one-page scan adds rendered pages (the overflowing
// systems move to them, whole and in order, with their notes mapped there);
// deleting them, or undo, removes the extra pages again.
TEST_F(StaffLines, RenderedPagesFollowTheMusicNotTheScan) {
  ASSERT_EQ(ns_session_open(s_, manyLinePage(dir_, 6).c_str()), NS_OK) << lastError();
  ASSERT_EQ(ns_session_page_count(s_), 1);
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_DURATION, NS_RUN_UP_TO), NS_OK) << lastError();
  // The application's default render request (RenderConfig.toRequest).
  const char* request =
      R"({"policy":"draft","page_width":2100,"page_height":2970,"scale":40,"margin_top":50,)"
      R"("margin_bottom":50,"margin_left":50,"margin_right":50,"adjust_page_height":false,)"
      R"("font":"Leipzig","omission_marks":false,"color_provisional":true})";
  struct Rendered {
    int pages = 0;
    std::vector<int> measurePages;            // rendered page of each measure, in score order
    std::map<std::string, int> pageOfMeasure;  // by source measure id
    std::map<std::string, int> pageOfEvent;    // by source symbol id
    int unmapped = 0;
  };
  auto render = [&]() {
    Rendered out;
    char* r = nullptr;
    EXPECT_EQ(ns_session_render_preview(s_, -1, request, &r), NS_OK) << lastError();
    ns_string_free(r);
    out.pages = ns_session_rendered_page_count(s_);
    EXPECT_EQ(ns_session_rendered_json(s_, NS_RENDER_MAP, &r), NS_OK);
    const auto map = navasync::parseJson(takeString(r));
    EXPECT_TRUE(map);
    for (const auto& m : (*map)["measures"].items()) {
      if (m["padding"].asBool(false)) continue;
      out.measurePages.push_back(m["rendered_page"].asInt());
      out.pageOfMeasure[m["measure_id"].asString()] = m["rendered_page"].asInt();
    }
    for (const auto& e : (*map)["events"].items()) {
      if (e["rendered_page"].asInt() <= 0) ++out.unmapped;
      out.pageOfEvent[e["source_symbol_id"].asString()] = e["rendered_page"].asInt();
    }
    EXPECT_EQ(ns_session_rendered_json(s_, NS_RENDER_REPORT, &r), NS_OK);
    const auto report = navasync::parseJson(takeString(r));
    EXPECT_EQ((*report)["rendered_pages"].asInt(), out.pages);
    return out;
  };
  Rendered before = render();
  ASSERT_GE(before.pages, 1);
  ASSERT_EQ(before.unmapped, 0);
  const auto scanned = systems();
  ASSERT_EQ(scanned.size(), 6u);
  const std::string lastMeasure = scanned.back()["measures"].items().back()["id"].asString();

  // Insert lines at the beginning until the score needs one more page.
  int inserted = 0;
  Rendered after = before;
  while (after.pages == before.pages && inserted < 40) {
    edit(0, R"({"op":"insert_system","position":"start","measures":2})");
    ++inserted;
    after = render();
  }
  ASSERT_EQ(after.pages, before.pages + 1) << "after " << inserted << " lines";
  EXPECT_EQ(ns_session_page_count(s_), 1);  // the scan is unchanged
  // Nothing lost or out of order: every measure is on a page, pages ascend.
  EXPECT_EQ(after.unmapped, 0);
  for (std::size_t i = 0; i < after.measurePages.size(); ++i) {
    ASSERT_GE(after.measurePages[i], 1) << i;
    if (i > 0) {
      EXPECT_GE(after.measurePages[i], after.measurePages[i - 1]) << i;
    }
  }
  // The last scanned line moved to the new page with its notes.
  EXPECT_EQ(after.pageOfMeasure.at(lastMeasure), after.pages);
  int onLastPage = 0;
  for (const auto& [id, page] : after.pageOfEvent) onLastPage += page == after.pages ? 1 : 0;
  EXPECT_GT(onLastPage, 0);
  // A system is never split across pages: both measures of each line on one page.
  for (const auto& sys : systems()) {
    std::set<int> pages;
    for (const auto& m : sys["measures"].items()) pages.insert(after.pageOfMeasure[m["id"].asString()]);
    EXPECT_EQ(pages.size(), 1u) << sys["position"].asInt();
  }

  // Edit a note on the new page: it stays there and is still mapped.
  std::string onPage2;
  for (const auto& [id, page] : after.pageOfEvent) {
    if (page == after.pages && id.rfind("N", 0) == 0) onPage2 = id;
  }
  ASSERT_FALSE(onPage2.empty());
  edit(0, R"({"op":"move","events":[")" + onPage2 + R"("],"diatonic":1})");
  Rendered edited = render();
  EXPECT_EQ(edited.pages, after.pages);
  EXPECT_EQ(edited.pageOfEvent[onPage2], after.pages);

  // Undo the note edit and the insertions: back to the original page count.
  undo(1 + inserted);
  const Rendered undone = render();
  EXPECT_EQ(undone.pages, before.pages);
  EXPECT_EQ(undone.measurePages, before.measurePages);
  // Redo across the page boundary, then delete the inserted lines instead.
  redo(inserted);
  EXPECT_EQ(render().pages, after.pages);
  std::string ids;
  for (const auto& sys : systems()) {
    if (sys["inserted"].asBool()) ids += (ids.empty() ? "\"" : ",\"") + sys["id"].asString() + "\"";
  }
  edit(0, R"({"op":"delete_system","systems":[)" + ids + "]}");
  const Rendered deleted = render();
  EXPECT_EQ(deleted.pages, before.pages);
  EXPECT_EQ(deleted.measurePages, before.measurePages);
}
