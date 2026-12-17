// Step 17: chords and voices end to end through the C ABI: recognition of
// chords and two voices on a synthetic scanned page, the chord and voice
// editing operations, MusicXML (chord, voice, backup, forward, stem),
// rendering, copy/paste of polyphonic measures into an inserted staff line,
// undo/redo, persistence and recognition reruns.

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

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
[[maybe_unused]] std::size_t countText(const std::string& s, const std::string& what) {
  std::size_t n = 0;
  for (std::size_t p = s.find(what); p != std::string::npos; p = s.find(what, p + what.size())) ++n;
  return n;
}

/// One treble staff in 4/4:
///   M1: chords of 2, 3 (one sharp) and 4 notes (a ledger line below), and a
///       2-note chord above the staff (ledger lines), stems up and down;
///   M2: two voices: four quarters (stems up) over two halves (stems down);
///   M3: a whole-note chord (no stem).
std::string polyphonicPage(const fs::path& dir) {
  constexpr int d = 20;
  LabeledScoreOptions o = pageOptions(d, 1);
  o.width = d * 80;
  LabeledScoreBuilder b(o);
  b.clef(0, 110, "treble");
  b.timeSignature(0, 110 + 3 * d, 4, 4);
  int x = 110 + 7 * d;
  b.chord(0, x, {6, 4}, "filled", 1);
  x += 5 * d;
  const int sharp = b.sharp(0, x - 2 * d, 4);
  const int c3 = b.chord(0, x, {8, 6, 4}, "filled", -1);
  for (int h : b.headsOf(c3)) {
    if (std::abs(b.stepY(0, 4) - b.stepY(0, 4)) < 1) b.linkAccidental(sharp, h);
    break;
  }
  x += 5 * d;
  b.chord(0, x, {10, 8, 6, 4}, "filled", 1);
  x += 5 * d;
  b.chord(0, x, {-3, -1}, "filled", -1);
  x += 3 * d;
  b.barline(0, x);
  const int m2 = x;
  for (int k = 0; k < 4; ++k) b.note(0, m2 + 3 * d + 4 * d * k, 2 + (k % 2), "filled", 1);
  for (int k = 0; k < 2; ++k) b.note(0, m2 + 3 * d + 8 * d * k, 7, "half", -1);
  x = m2 + 19 * d;
  b.barline(0, x);
  b.chord(0, x + 6 * d, {7, 3}, "whole", 0);
  b.barline(0, x + 14 * d);
  const auto page = b.finish();
  const fs::path file = dir / "polyphony.png";
  writeBytes(file, encodePngWithDpi(page.image, 300));
  return file.string();
}

class Polyphony : public ::testing::Test {
 protected:
  static void SetUpTestSuite() {
    dir_ = fs::temp_directory_path() /
           ("navasync_polyphony_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(dir_);
  }
  static void TearDownTestSuite() {
    std::error_code ec;
    fs::remove_all(dir_, ec);
  }
  void SetUp() override { s_ = ns_session_create(); }
  void TearDown() override { ns_session_destroy(s_); }

  JsonValue edit(const std::string& req, ns_status expected = NS_OK) {
    char* r = nullptr;
    const ns_status st = ns_session_music_edit(s_, 0, req.c_str(), &r);
    EXPECT_EQ(st, expected) << req << ": " << lastError();
    auto doc = navasync::parseJson(st == NS_OK ? takeString(r) : std::string("{}"));
    return doc ? *doc : JsonValue{};
  }
  /// Events by measure index, in list order.
  std::vector<JsonValue> events() { return edit(R"({"op":"list"})")["events"].items(); }
  std::string musicxml() {
    char* r = nullptr;
    EXPECT_EQ(ns_session_preview_musicxml(s_, 0, R"({"policy":"draft"})", &r), NS_OK) << lastError();
    auto doc = navasync::parseJson(takeString(r));
    return doc ? (*doc)["musicxml"].asString() : std::string();
  }
  static fs::path dir_;
  ns_session* s_ = nullptr;
};
fs::path Polyphony::dir_;

std::string describe(const std::vector<JsonValue>& evs) {
  std::string out;
  for (const auto& e : evs) {
    out += e["id"].asString() + " m" + std::to_string(e["measure_index"].asInt()) + " " + e["kind"].asString() + " " +
           e["name"].asString() + " " + e["type"].asString() + " v" + std::to_string(e["voice"].asInt()) + " @" +
           e["onset"].asString() + " chord=" + e["chord_id"].asString() + "(" + e["chord_source"].asString() + ")\n";
  }
  return out;
}

}  // namespace

TEST_F(Polyphony, RecognitionEditingExportHistoryAndPersistence) {
  ASSERT_EQ(ns_session_open(s_, polyphonicPage(dir_).c_str()), NS_OK) << lastError();
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_DURATION, NS_RUN_UP_TO), NS_OK) << lastError();
  auto byId = [&]() {
    std::map<std::string, JsonValue> m;
    for (const auto& e : events()) m[e["id"].asString()] = e;
    return m;
  };
  auto ev = byId();
  const std::string trace = describe(events());
  // --- 17.1 chord recognition (stems, accidentals, ledger lines, stemless) ---
  std::map<std::string, std::set<std::string>> chords;  // chord id → member names, measure 1
  for (const auto& [id, e] : ev) {
    if (e["measure_index"].asInt() == 1) chords[e["chord_id"].asString()].insert(e["name"].asString());
  }
  ASSERT_EQ(chords.size(), 4u) << trace;
  std::multiset<std::size_t> sizes;
  for (const auto& [c, names] : chords) sizes.insert(names.size());
  EXPECT_EQ(sizes, (std::multiset<std::size_t>{2, 2, 3, 4})) << trace;
  bool ledgerC4 = false, sharpInChord = false;
  for (const auto& [c, names] : chords) {
    ledgerC4 = ledgerC4 || (names.contains("C4") && names.size() == 4);
    sharpInChord = sharpInChord || names.contains("B#4");
  }
  EXPECT_TRUE(ledgerC4) << trace;
  EXPECT_TRUE(sharpInChord) << trace;
  // --- 17.2/17.3 voices and onsets ---
  std::map<int, std::vector<std::string>> m2;  // voice → onsets
  for (const auto& e : events()) {
    if (e["measure_index"].asInt() == 2) m2[e["voice"].asInt()].push_back(e["onset"].asString());
  }
  EXPECT_EQ(m2[1], (std::vector<std::string>{"0", "1", "2", "3"})) << trace;
  EXPECT_EQ(m2[2], (std::vector<std::string>{"0", "2"})) << trace;
  int stemless = 0;
  for (const auto& [id, e] : ev) stemless += e["chord_source"].asString() == "alignment" ? 1 : 0;
  EXPECT_EQ(stemless, 2) << trace;
  const std::string rhythm = takeString(ns_session_json(s_, 0, NS_JSON_MEASURE_RHYTHM));
  EXPECT_EQ(countText(rhythm, R"("status": "complete")"), 3u + 4u) << rhythm;  // 3 measures + 4 voices
  // --- 17.10 MusicXML ---
  const std::string original = musicxml();
  EXPECT_EQ(countText(original, "<chord/>"), 7u + 1u);  // 1 + 2 + 3 + 1 in measure 1, the whole-note chord
  EXPECT_EQ(countText(original, "<backup>"), 1u);
  EXPECT_EQ(countText(original, "<voice>2</voice>"), 2u);
  EXPECT_EQ(countText(original, "<stem>down</stem>"), 2u);
  // Rendering (Verovio lays out the voices) maps every note.
  {
    char* out = nullptr;
    ASSERT_EQ(ns_session_render_preview(s_, 0, R"({"policy":"draft"})", &out), NS_OK) << lastError();
    const auto r = navasync::parseJson(takeString(out));
    EXPECT_EQ((*r)["status"].asString(), "rendered");
    EXPECT_EQ((*r)["report"]["unmapped"].asInt(), 0);
    EXPECT_EQ((*r)["report"]["mapped_notes"].asInt(), 19);
  }
  // Voice colours (editing aid) only on request.
  {
    char* out = nullptr;
    ASSERT_EQ(ns_session_preview_musicxml(s_, 0, R"({"policy":"draft","color_voices":true})", &out), NS_OK);
    const std::string colored = takeString(out);
    EXPECT_GT(countText(colored, "#2E7D32"), 0u);  // voice 2
    EXPECT_EQ(countText(original, "#2E7D32"), 0u);
  }

  // --- 17.5 chord editing ---
  std::string pair, triple;  // measure 1: the first 2-note chord's members
  std::vector<std::string> firstChord;
  {
    std::string cid;
    double best = 1e18;
    for (const auto& [id, e] : ev) {
      if (e["measure_index"].asInt() == 1 && e["order"].asNumber() < best) {
        best = e["order"].asNumber();
        cid = e["chord_id"].asString();
      }
    }
    for (const auto& [id, e] : ev) {
      if (e["chord_id"].asString() == cid) firstChord.push_back(id);
    }
  }
  ASSERT_EQ(firstChord.size(), 2u);
  int steps = 0;
  auto r = edit(R"({"op":"add_to_chord","event":")" + firstChord[0] + R"(","position":6})");  // D5
  ++steps;
  ASSERT_EQ(r["created"].items().size(), 1u);
  const std::string added = r["created"].items()[0].asString();
  ev = byId();
  EXPECT_EQ(ev[added]["chord_members"].items().size(), 3u);
  EXPECT_EQ(ev[added]["onset"].asString(), "0");
  EXPECT_EQ(ev[added]["name"].asString(), "D5");
  EXPECT_EQ(ev[firstChord[0]]["chord_id"].asString(), ev[added]["chord_id"].asString());
  edit(R"({"op":"add_to_chord","event":")" + added + R"(","position":6})", NS_ERR_INVALID_ARGUMENT);  // twice
  EXPECT_EQ(countText(musicxml(), "<chord/>"), 9u);
  // Transpose the whole chord: intervals kept.
  r = edit(R"({"op":"move","events":[")" + firstChord[0] + R"(",")" + firstChord[1] + R"(",")" + added +
           R"("],"semitones":2})");
  ++steps;
  ev = byId();
  std::set<std::string> names;
  for (const auto& id : {firstChord[0], firstChord[1], added}) names.insert(ev[id]["name"].asString());
  EXPECT_EQ(names, (std::set<std::string>{"A4", "C#5", "E5"})) << describe(events());
  // One member's pitch alone.
  edit(R"({"op":"set_pitch","events":[")" + added + R"("],"step":"F","octave":5,"alter":0})");
  ++steps;
  EXPECT_EQ(byId()[added]["name"].asString(), "F5");
  // Duration of the whole chord from one member.
  r = edit(R"({"op":"set_duration","events":[")" + firstChord[1] + R"("],"type":"eighth"})");
  ++steps;
  EXPECT_EQ(r["changed"].items().size(), 3u);
  ev = byId();
  for (const auto& id : {firstChord[0], firstChord[1], added}) EXPECT_EQ(ev[id]["type"].asString(), "eighth");
  // Separate a note into voice 2; delete one member; make a chord of two
  // single notes (one duration needed).
  r = edit(R"({"op":"separate_from_chord","events":[")" + added + R"("],"voice":2})");
  ++steps;
  ev = byId();
  EXPECT_TRUE(ev[added]["chord_id"].isNull());
  EXPECT_EQ(ev[added]["voice"].asInt(), 2);
  EXPECT_TRUE(ev[added]["manual_voice"].asBool());
  EXPECT_EQ(ev[firstChord[0]]["chord_members"].items().size(), 2u);
  edit(R"({"op":"separate_from_chord","events":[")" + added + R"("]})", NS_ERR_INVALID_ARGUMENT);

  // --- 17.6 voice editing ---
  std::vector<std::string> v1, v2;
  for (const auto& e : events()) {
    if (e["measure_index"].asInt() != 2) continue;
    (e["voice"].asInt() == 1 ? v1 : v2).push_back(e["id"].asString());
  }
  ASSERT_EQ(v1.size(), 4u);
  ASSERT_EQ(v2.size(), 2u);
  edit(R"({"op":"set_voice","events":[")" + v2[1] + R"("],"voice":3})");
  ++steps;
  ev = byId();
  EXPECT_EQ(ev[v2[1]]["voice"].asInt(), 3);
  EXPECT_EQ(ev[v2[1]]["onset"].asString(), "2");  // aligned with voice 1's third quarter
  EXPECT_EQ(countText(musicxml(), "<voice>3</voice>"), 2u);  // forward + note
  edit(R"({"op":"set_voice","events":[")" + v2[1] + R"("],"voice":0})", NS_ERR_INVALID_ARGUMENT);
  edit(R"({"op":"set_voice","events":[")" + v2[1] + R"("],"voice":null})");
  ++steps;
  EXPECT_EQ(byId()[v2[1]]["voice"].asInt(), 2);
  EXPECT_FALSE(byId()[v2[1]]["manual_voice"].asBool(true));
  r = edit(R"({"op":"make_chord","events":[")" + v1[0] + R"(",")" + v1[1] + R"("]})");
  ++steps;
  EXPECT_EQ(byId()[v1[1]]["chord_members"].items().size(), 2u);
  edit(R"({"op":"make_chord","events":[")" + v1[2] + R"(",")" + v2[0] + R"("]})", NS_ERR_INVALID_ARGUMENT);  // quarter + half
  // A note entered in voice 2 of measure 3.
  const std::string m3 = byId()[v1[0]]["measure_id"].asString() == "" ? "" : [&] {
    for (const auto& e : events()) {
      if (e["measure_index"].asInt() == 3) return e["measure_id"].asString();
    }
    return std::string();
  }();
  r = edit(R"({"op":"insert_note","staff":0,"measure_id":")" + m3 +
           R"(","position":0,"type":"half","dots":0,"accidental":"context","voice":2})");
  ++steps;
  const std::string inV2 = r["created"].items()[0].asString();
  EXPECT_EQ(byId()[inV2]["voice"].asInt(), 2);
  const std::string edited = musicxml();

  // --- copy/paste of a polyphonic measure into an inserted staff line ---
  std::map<int, std::vector<std::string>> source;  // measure 2 as copied (with the new chord)
  for (const auto& e : events()) {
    if (e["measure_index"].asInt() == 2) source[e["voice"].asInt()].push_back(e["onset"].asString());
  }
  std::string list;
  for (const auto& id : v1) list += (list.empty() ? "\"" : ",\"") + id + "\"";
  for (const auto& id : v2) list += ",\"" + id + "\"";
  r = edit(R"({"op":"copy","events":[)" + list + "]}");
  const std::string clip = [&] {
    char* out = nullptr;
    const std::string q = R"({"op":"copy","events":[)" + list + "]}";
    EXPECT_EQ(ns_session_music_edit(s_, 0, q.c_str(), &out), NS_OK);
    return takeString(out);
  }();
  EXPECT_NE(clip.find(R"("voice":2)"), std::string::npos) << clip;
  r = edit(R"({"op":"insert_system","position":"end","measures":1})");
  ++steps;
  std::string newMeasure;
  int newStaff = -1;
  const JsonValue systemsDoc = edit(R"({"op":"list_systems"})");
  for (const auto& sys : systemsDoc["systems"].items()) {
    if (sys["inserted"].asBool()) {
      newMeasure = sys["measures"].items()[0]["id"].asString();
      newStaff = sys["staves"].items()[0].asInt();
    }
  }
  ASSERT_FALSE(newMeasure.empty());
  r = edit(R"({"op":"paste","clipboard":)" + clip + R"(,"destination":{"staff":)" + std::to_string(newStaff) +
           R"(,"measure_id":")" + newMeasure + R"(","position":"start"}})");
  ++steps;
  std::map<int, std::vector<std::string>> pasted;
  for (const auto& e : events()) {
    if (e["measure_id"].asString() == newMeasure) pasted[e["voice"].asInt()].push_back(e["onset"].asString());
  }
  EXPECT_EQ(pasted, source) << describe(events());
  EXPECT_EQ(source[1], (std::vector<std::string>{"0", "0", "1", "2"}));  // chord of two at 0
  const std::string withPaste = musicxml();
  EXPECT_EQ(countText(withPaste, "<backup>"), countText(edited, "<backup>") + 1u);

  // --- undo / redo, persistence and reruns ---
  for (int i = 0; i < steps; ++i) {
    char* label = nullptr;
    ASSERT_EQ(ns_session_undo(s_, 0, &label), NS_OK) << i;
    ns_string_free(label);
  }
  EXPECT_EQ(musicxml(), original);
  for (int i = 0; i < steps; ++i) {
    char* label = nullptr;
    ASSERT_EQ(ns_session_redo(s_, 0, &label), NS_OK) << i;
    ns_string_free(label);
  }
  EXPECT_EQ(musicxml(), withPaste);
  const std::string set = takeString(ns_session_json(s_, 0, NS_JSON_CORRECTION_SET));
  ASSERT_EQ(ns_session_discard_corrections(s_, 0), NS_OK);
  EXPECT_EQ(musicxml(), original);
  ASSERT_EQ(ns_session_import_corrections(s_, 0, set.c_str()), NS_OK) << lastError();
  EXPECT_EQ(musicxml(), withPaste);
  ASSERT_EQ(ns_session_invalidate(s_, 0, NS_STAGE_NOTEHEADS, 0), NS_OK);
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_DURATION, NS_RUN_UP_TO), NS_OK) << lastError();
  EXPECT_EQ(musicxml(), withPaste);
  // reset_edits also clears voice and chord edits (inserted events go).
  edit(R"({"op":"reset_edits","confirm":true})");
  for (const auto& e : events()) EXPECT_FALSE(e["manual_voice"].asBool(true)) << e["id"].asString();
}
