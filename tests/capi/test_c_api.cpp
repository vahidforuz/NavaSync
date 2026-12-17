// Tests of the C ABI (libnavasync_c) through its public header only, the way
// Dart FFI uses it: ownership of strings/images, error propagation, stage
// states, run modes, invalidation, cancellation, images and export.

#include <gtest/gtest.h>

#include <atomic>
#include <random>
#include <chrono>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <fstream>
#include <sstream>
#include <thread>

#include "fixtures.hpp"
#include "navasync/io/json_reader.hpp"
#include "navasync/navasync_c.h"
#include "labeled_score.hpp"
#include "recognition_fixture.hpp"
#include "synthetic_score.hpp"

namespace fs = std::filesystem;
using namespace navasync::test;

namespace {

std::string takeString(char* s) {
  std::string out = s ? s : "";
  ns_string_free(s);
  return out;
}

std::string lastError() { return takeString(ns_last_error()); }

class CApi : public ::testing::Test {
 protected:
  static void SetUpTestSuite() {
    // One directory per test process: ctest runs the tests of this suite in
    // parallel processes, which must not delete each other's files.
    dir_ = fs::temp_directory_path() /
           ("navasync_capi_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
            "_" + std::to_string(std::random_device{}()));
    fs::remove_all(dir_);
    fs::create_directories(dir_);
    SyntheticScoreOptions o;
    o.width = 1200;
    o.height = 1000;
    o.staves = 3;
    o.spacing = 18;
    o.first_staff_top = 200;
    o.seed = 11;
    const auto score = generateScore(o);
    writeBytes(dir_ / "score.png", encodePngWithDpi(rotateExpand(score.image, 1.0), 200));
    writeBytes(dir_ / "corrupt.png", {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n', 1, 2, 3});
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
  void openScore() { ASSERT_EQ(ns_session_open(s_, (dir_ / "score.png").string().c_str()), NS_OK) << lastError(); }

  static fs::path dir_;
  ns_session* s_ = nullptr;
};
fs::path CApi::dir_;

TEST_F(CApi, LibraryInfo) {
  EXPECT_EQ(ns_abi_version(), NS_ABI_VERSION);
  EXPECT_STRNE(ns_engine_version(), "");
  EXPECT_TRUE(ns_pdf_supported() == 0 || ns_pdf_supported() == 1);
  const std::string params = takeString(ns_session_json(s_, 0, NS_JSON_PARAMETERS));
  EXPECT_NE(params.find("\"preprocessing.binarization\""), std::string::npos);
  EXPECT_NE(params.find("\"notehead.min_confidence\""), std::string::npos);
}

TEST_F(CApi, NullAndStateErrors) {
  EXPECT_EQ(ns_session_open(nullptr, "x"), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(ns_session_open(s_, nullptr), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(ns_session_page_count(s_), 0);
  EXPECT_EQ(ns_session_run(s_, 0, NS_STAGE_RESTS, NS_RUN_UP_TO), NS_ERR_STATE);
  EXPECT_NE(lastError(), "");
  EXPECT_EQ(ns_session_stage_state(s_, 0, NS_STAGE_IMPORT), NS_STATE_UNAVAILABLE);
  ns_image img{};
  EXPECT_NE(ns_session_image(s_, 0, NS_VIEW_ORIGINAL, 0, &img), NS_OK);
  EXPECT_EQ(img.pixels, nullptr);
  ns_image_free(&img);  // freeing an empty image is allowed
  ns_image_free(nullptr);
  ns_string_free(nullptr);
}

TEST_F(CApi, MissingAndCorruptedFiles) {
  EXPECT_EQ(ns_session_open(s_, (dir_ / "missing.png").string().c_str()), NS_ERR_IO);
  EXPECT_NE(lastError().find("missing"), std::string::npos);
  EXPECT_EQ(ns_session_open(s_, (dir_ / "corrupt.png").string().c_str()), NS_ERR_IO);
  EXPECT_EQ(ns_session_page_count(s_), 0);
}

TEST_F(CApi, RunAllStagesAndReadResults) {
  openScore();
  ASSERT_EQ(ns_session_page_count(s_), 1);
  EXPECT_EQ(ns_session_stage_state(s_, 0, NS_STAGE_IMPORT), NS_STATE_NOT_STARTED);
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_DURATION, NS_RUN_UP_TO), NS_OK) << lastError();
  for (int st = NS_STAGE_IMPORT; st <= NS_STAGE_DURATION; ++st) {
    EXPECT_EQ(ns_session_stage_state(s_, 0, st), NS_STATE_COMPLETED) << st;
  }
  EXPECT_NE(takeString(ns_session_json(s_, 0, NS_JSON_BARLINES)).find("navasync.barlines/1"), std::string::npos);
  const std::string measures = takeString(ns_session_json(s_, 0, NS_JSON_MEASURES));
  EXPECT_NE(measures.find("navasync.measures/1"), std::string::npos);
  EXPECT_NE(measures.find("\"numbering_provisional\": false"), std::string::npos);
  EXPECT_NE(takeString(ns_session_json(s_, 0, NS_JSON_SYMBOL_MEASURES)).find("navasync.symbol_measures/1"),
            std::string::npos);
  EXPECT_NE(takeString(ns_session_json(s_, 0, NS_JSON_BARLINE_REPORT)).find("navasync.barline_report/1"),
            std::string::npos);
  EXPECT_NE(takeString(ns_session_json(s_, 0, NS_JSON_ACCIDENTALS)).find("navasync.accidentals/1"), std::string::npos);
  EXPECT_NE(takeString(ns_session_json(s_, 0, NS_JSON_ACCIDENTAL_ASSOCIATIONS)).find("accidental_associations"),
            std::string::npos);
  EXPECT_NE(takeString(ns_session_json(s_, 0, NS_JSON_ACCIDENTAL_REPORT)).find("accidental_report"), std::string::npos);
  const std::string status = takeString(ns_session_json(s_, 0, NS_JSON_STATUS));
  EXPECT_NE(status.find("\"processed_size\""), std::string::npos);
  const std::string symbols = takeString(ns_session_json(s_, 0, NS_JSON_SYMBOLS));
  EXPECT_NE(symbols.find("navasync.symbols/1"), std::string::npos);
  EXPECT_NE(symbols.find("\"notehead\""), std::string::npos);
  EXPECT_NE(takeString(ns_session_json(s_, 0, NS_JSON_RELATIONSHIPS)).find("notehead_stem"), std::string::npos);
  EXPECT_NE(takeString(ns_session_json(s_, 0, NS_JSON_REPORT)).find("recognition_report"), std::string::npos);
  EXPECT_NE(takeString(ns_session_json(s_, 0, NS_JSON_PAGE)).find("\"staves\""), std::string::npos);

  for (int view = 0; view < NS_VIEW_COUNT; ++view) {
    ns_image img{};
    ASSERT_EQ(ns_session_image(s_, 0, view, 0, &img), NS_OK) << view << ": " << lastError();
    EXPECT_GT(img.width, 0);
    EXPECT_EQ(img.stride, img.width * 4);
    ns_image_free(&img);
    EXPECT_EQ(img.pixels, nullptr);
  }
  ns_image small{};
  ASSERT_EQ(ns_session_image(s_, 0, NS_VIEW_ORIGINAL, 300, &small), NS_OK);
  EXPECT_EQ(std::max(small.width, small.height), 300);
  ns_image_free(&small);
  ns_image thumb{};
  ASSERT_EQ(ns_session_thumbnail(s_, 0, 128, &thumb), NS_OK) << lastError();
  EXPECT_LE(std::max(thumb.width, thumb.height), 128);
  ns_image_free(&thumb);
}

TEST_F(CApi, RunModesAndDependencies) {
  openScore();
  // A single stage needs its prerequisite.
  EXPECT_EQ(ns_session_run(s_, 0, NS_STAGE_DESKEW, NS_RUN_SINGLE), NS_ERR_STATE);
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_IMPORT, NS_RUN_SINGLE), NS_OK);
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_PREPROCESSING, NS_RUN_SINGLE), NS_OK);
  EXPECT_EQ(ns_session_stage_state(s_, 0, NS_STAGE_DESKEW), NS_STATE_NOT_STARTED);
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_STEMS, NS_RUN_UP_TO), NS_OK);
  EXPECT_EQ(ns_session_stage_state(s_, 0, NS_STAGE_STEMS), NS_STATE_COMPLETED);
  EXPECT_EQ(ns_session_stage_state(s_, 0, NS_STAGE_BEAMS_FLAGS), NS_STATE_NOT_STARTED);
  // Views of later stages are refused.
  ns_image img{};
  EXPECT_EQ(ns_session_image(s_, 0, NS_VIEW_RESTS, 0, &img), NS_ERR_STATE);

  // Re-running a stage marks completed later stages stale... then reruns.
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_RESTS, NS_RUN_UP_TO), NS_OK);
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_STAFF_DETECTION, NS_RUN_RERUN), NS_OK);
  EXPECT_EQ(ns_session_stage_state(s_, 0, NS_STAGE_STAFF_DETECTION), NS_STATE_COMPLETED);
  EXPECT_EQ(ns_session_stage_state(s_, 0, NS_STAGE_STAFF_REMOVAL), NS_STATE_STALE);
  EXPECT_EQ(ns_session_stage_state(s_, 0, NS_STAGE_RESTS), NS_STATE_STALE);
  EXPECT_EQ(ns_session_json(s_, 0, NS_JSON_SYMBOLS), nullptr);
  EXPECT_EQ(ns_session_stage_state(s_, 0, NS_STAGE_PREPROCESSING), NS_STATE_COMPLETED);

  // Changing a parameter invalidates its stage and the later ones.
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_RESTS, NS_RUN_UP_TO), NS_OK);
  ASSERT_EQ(ns_session_set_parameter(s_, "stem.min_confidence", "0.5"), NS_OK) << lastError();
  EXPECT_EQ(ns_session_stage_state(s_, 0, NS_STAGE_NOTEHEADS), NS_STATE_COMPLETED);
  EXPECT_EQ(ns_session_stage_state(s_, 0, NS_STAGE_STEMS), NS_STATE_STALE);
  // Results of the last completed recognition stage stay readable.
  EXPECT_NE(takeString(ns_session_json(s_, 0, NS_JSON_SYMBOLS)).find("\"notehead\""), std::string::npos);
  EXPECT_EQ(ns_session_set_parameter(s_, "stem.min_confidence", "abc"), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(ns_session_set_parameter(s_, "no.such", "1"), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(ns_session_set_parameter(s_, "preprocessing.binarization", "sauvola"), NS_OK);
  EXPECT_EQ(ns_session_stage_state(s_, 0, NS_STAGE_PREPROCESSING), NS_STATE_STALE);
  EXPECT_EQ(ns_session_stage_state(s_, 0, NS_STAGE_IMPORT), NS_STATE_COMPLETED);

  // Reset to NOT_STARTED.
  ASSERT_EQ(ns_session_invalidate(s_, -1, NS_STAGE_IMPORT, 1), NS_OK);
  EXPECT_EQ(ns_session_stage_state(s_, 0, NS_STAGE_IMPORT), NS_STATE_NOT_STARTED);
  ASSERT_EQ(ns_session_reset_parameters(s_), NS_OK);
}

TEST_F(CApi, InconsistentParametersAreRejected) {
  openScore();
  // Each value is valid alone, but min > max fails the engine's validation:
  // the change is refused and the previous configuration is kept.
  EXPECT_EQ(ns_session_set_parameter(s_, "staff.min_interline", "400"), NS_OK);
  EXPECT_EQ(ns_session_set_parameter(s_, "staff.max_interline", "10"), NS_ERR_INVALID_ARGUMENT);
  EXPECT_FALSE(lastError().empty());
  const std::string params = takeString(ns_session_json(s_, 0, NS_JSON_PARAMETERS));
  EXPECT_NE(params.find("\"name\": \"staff.max_interline\""), std::string::npos);
}

TEST_F(CApi, CancelStopsBetweenStages) {
  openScore();
  std::atomic<ns_status> result{-1};
  std::thread worker([&] { result = ns_session_run(s_, 0, NS_STAGE_RESTS, NS_RUN_UP_TO); });
  // Wait until the run started, then cancel.
  for (int i = 0; i < 2000 && ns_session_progress(s_, nullptr, nullptr) == 0 && result == -1; ++i) {
    std::this_thread::sleep_for(std::chrono::microseconds(200));
  }
  ns_session_cancel(s_);
  worker.join();
  if (result == NS_ERR_CANCELLED) {
    int cancelled = 0;
    for (int st = 1; st <= NS_STAGE_COUNT; ++st) cancelled += ns_session_stage_state(s_, 0, st) == NS_STATE_CANCELLED;
    EXPECT_EQ(cancelled, 1);
    EXPECT_NE(ns_session_stage_state(s_, 0, NS_STAGE_RESTS), NS_STATE_COMPLETED);
  } else {
    EXPECT_EQ(result, NS_OK);  // finished before the request was seen
  }
  int page = 0, stage = 0;
  EXPECT_EQ(ns_session_progress(s_, &page, &stage), 0);
  // The session stays usable.
  EXPECT_EQ(ns_session_run(s_, 0, NS_STAGE_RESTS, NS_RUN_UP_TO), NS_OK);
}

TEST_F(CApi, ConcurrentReadsDuringRun) {
  openScore();
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_IMPORT, NS_RUN_UP_TO), NS_OK);
  std::atomic<bool> done{false};
  std::thread worker([&] {
    EXPECT_EQ(ns_session_run(s_, 0, NS_STAGE_RESTS, NS_RUN_UP_TO), NS_OK);
    done = true;
  });
  int reads = 0;
  while (!done) {
    ns_image img{};
    if (ns_session_image(s_, 0, NS_VIEW_ORIGINAL, 256, &img) == NS_OK) ++reads;
    ns_image_free(&img);
    ns_string_free(ns_session_json(s_, 0, NS_JSON_STATUS));
    // A second run is refused while the first is active.
    if (!done) {
      const ns_status second = ns_session_run(s_, 0, NS_STAGE_IMPORT, NS_RUN_UP_TO);
      EXPECT_TRUE(second == NS_ERR_STATE || second == NS_OK);
    }
  }
  worker.join();
  EXPECT_GT(reads, 0);
}

TEST_F(CApi, ExportWritesArtifacts) {
  openScore();
  const fs::path out = dir_ / "export";
  fs::remove_all(out);
  EXPECT_EQ(ns_session_export(s_, 0, out.string().c_str(), 1, 1), NS_ERR_STATE);
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_RESTS, NS_RUN_UP_TO), NS_OK);
  ASSERT_EQ(ns_session_export(s_, 0, out.string().c_str(), 1, 1), NS_OK) << lastError();
  EXPECT_TRUE(fs::exists(out / "processed.png"));
  EXPECT_TRUE(fs::exists(out / "staff_geometry.json"));
  EXPECT_TRUE(fs::exists(out / "01_original.png"));
  EXPECT_TRUE(fs::exists(out / "recognition" / "recognized_symbols.json"));
  EXPECT_TRUE(fs::exists(out / "recognition" / "all_detected_symbols.png"));
}

TEST_F(CApi, SignatureContextJsonLookupAndErrors) {
  EXPECT_EQ(ns_session_context_at(nullptr, 0, 0, "M1", 0), nullptr);
  EXPECT_EQ(ns_session_recalculate_context(nullptr, 0), NS_ERR_INVALID_ARGUMENT);
  openScore();
  EXPECT_EQ(ns_session_json(s_, 0, NS_JSON_MUSICAL_CONTEXT), nullptr);
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_BARLINES, NS_RUN_UP_TO), NS_OK) << lastError();
  for (int kind : {NS_JSON_KEY_SIGNATURES, NS_JSON_TIME_SIGNATURES, NS_JSON_MUSICAL_CONTEXT,
                   NS_JSON_SIGNATURE_REPORT, NS_JSON_CONTEXT_ISSUES}) {
    char* raw = ns_session_json(s_, 0, kind);
    ASSERT_NE(raw, nullptr) << kind << ": " << lastError();
    auto parsed = navasync::parseJson(takeString(raw));
    ASSERT_TRUE(parsed) << kind;
  }
  auto contexts = navasync::parseJson(takeString(ns_session_json(s_, 0, NS_JSON_MUSICAL_CONTEXT)));
  ASSERT_TRUE(contexts);
  ASSERT_FALSE((*contexts)["contexts"].items().empty());
  const auto& first = (*contexts)["contexts"].items().front();
  const auto measure = first["measure_id"].asString();
  const int staff = std::stoi(first["staff_id"].asString().substr(6)) - 1;
  const double x = first["x"].asNumber();
  char* found = ns_session_context_at(s_, 0, staff, measure.c_str(), x);
  ASSERT_NE(found, nullptr) << lastError();
  auto one = navasync::parseJson(takeString(found));
  ASSERT_TRUE(one);
  EXPECT_EQ((*one)["contexts"].items().size(), 1u);
  EXPECT_EQ((*one)["contexts"].items().front()["id"].asString(), first["id"].asString());
  EXPECT_EQ(ns_session_recalculate_context(s_, 0), NS_OK) << lastError();
  EXPECT_EQ(ns_session_context_at(s_, 0, staff, "missing", x), nullptr);
  EXPECT_NE(lastError(), "");
  EXPECT_EQ(ns_session_context_at(s_, 0, staff, nullptr, x), nullptr);
  EXPECT_EQ(ns_session_context_at(s_, 0, -1, measure.c_str(), x), nullptr);
}

TEST_F(CApi, DocumentSignatureExportIsValidJson) {
  openScore();
  const fs::path out = dir_ / "signature_document_export";
  fs::remove_all(out);
  EXPECT_EQ(ns_session_export_document(s_, out.string().c_str(), 0, 0), NS_ERR_STATE);
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_BARLINES, NS_RUN_UP_TO), NS_OK) << lastError();
  ASSERT_EQ(ns_session_export_document(s_, out.string().c_str(), 0, 0), NS_OK) << lastError();
  for (const char* name : {"recognized_key_signatures.json", "recognized_time_signatures.json",
                           "musical_context.json", "signature_recognition_report.json"}) {
    std::ifstream in(out / name, std::ios::binary);
    ASSERT_TRUE(in) << name;
    std::stringstream text;
    text << in.rdbuf();
    auto parsed = navasync::parseJson(text.str());
    ASSERT_TRUE(parsed) << name;
    EXPECT_TRUE(fs::exists(out / "page-001" / "recognition" / name));
  }
  EXPECT_EQ(ns_session_export_document(nullptr, out.string().c_str(), 0, 0), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(ns_session_export_document(s_, nullptr, 0, 0), NS_ERR_INVALID_ARGUMENT);
}

namespace {
// Canonical text of a JSON value, for equality checks in tests.
std::string canon(const navasync::JsonValue& v) {
  if (v.isNull()) return "null";
  if (v.isBool()) return v.asBool() ? "true" : "false";
  if (v.isNumber()) return std::to_string(v.asNumber());
  if (v.isString()) return "\"" + v.asString() + "\"";
  std::string out;
  if (v.isArray()) {
    out = "[";
    for (const auto& i : v.items()) out += canon(i) + ",";
    return out + "]";
  }
  out = "{";
  for (const auto& [k, m] : v.members()) out += k + ":" + canon(m) + ",";
  return out + "}";
}
}  // namespace

namespace {
// Two one-staff pages: page 1 with clef, two sharps and 4/4; page 2 restates
// clef and key without a time signature (its meter is inherited).
std::vector<unsigned char> twoPageSignatureScore() {
  SyntheticScoreOptions options;
  options.width = 900;
  options.height = 650;
  options.staves = 1;
  options.spacing = 20;
  options.first_staff_top = 200;
  options.seed = 6;  // no note or accidental drawn over the 4/4
  const auto first = generateScore(options);
  options.with_time_signature = false;  // continuation page: clef and key restated, meter inherited
  const auto second = generateScore(options);
  navasync::test::PdfBuilder pdf;
  for (const auto* score : {&first, &second})
    pdf.addPage({score->image.cols * 72.0 / 200, score->image.rows * 72.0 / 200, 0, "", score->image});
  return pdf.build();
}
}  // namespace

TEST_F(CApi, MultiPageSignatureExportUsesDocumentContext) {
  if (!ns_pdf_supported()) GTEST_SKIP();
  const auto file = dir_ / "signature_pages.pdf";
  writeBytes(file, twoPageSignatureScore());
  ASSERT_EQ(ns_session_open(s_, file.string().c_str()), NS_OK) << lastError();
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_BARLINES, NS_RUN_UP_TO), NS_OK) << lastError();
  ASSERT_EQ(ns_session_run(s_, 1, NS_STAGE_BARLINES, NS_RUN_UP_TO), NS_OK) << lastError();
  auto page1 = navasync::parseJson(takeString(ns_session_json(s_, 0, NS_JSON_MUSICAL_CONTEXT)));
  auto context = navasync::parseJson(takeString(ns_session_json(s_, 1, NS_JSON_MUSICAL_CONTEXT)));
  ASSERT_TRUE(page1);
  ASSERT_TRUE(context);
  ASSERT_FALSE((*page1)["contexts"].items().empty());
  ASSERT_FALSE((*context)["contexts"].items().empty());
  const auto& last1 = (*page1)["contexts"].items().back();
  const auto& first2 = (*context)["contexts"].items().front();
  // The first measure of page 2 carries page 1's effective values and sources.
  EXPECT_EQ(canon(first2["time_signature"]), canon(last1["time_signature"]));
  EXPECT_EQ(canon(first2["key_signature"]["fifths"]), canon(last1["key_signature"]["fifths"]));
  // Page 2 draws no time signature: its meter and source come from page 1.
  ASSERT_FALSE(last1["time_source"].isNull());
  EXPECT_EQ(first2["time_source"].asString().rfind("P1:", 0), 0u) << canon(first2["time_source"]);
  EXPECT_EQ(first2["time_signature"]["numerator"].asInt(), 4);
  EXPECT_EQ(first2["time_signature"]["denominator"].asInt(), 4);

  const auto out = dir_ / "signature_multi_export";
  fs::remove_all(out);
  ASSERT_EQ(ns_session_export_document(s_, out.string().c_str(), 0, 0), NS_OK) << lastError();
  auto readJson = [](const fs::path& p) {
    std::ifstream in(p);
    std::stringstream text;
    text << in.rdbuf();
    return navasync::parseJson(text.str());
  };
  auto parsed = readJson(out / "recognized_time_signatures.json");
  ASSERT_TRUE(parsed);
  EXPECT_EQ((*parsed)["pages"].items().size(), 2u);
  for (const char* name : {"recognized_key_signatures.json", "recognized_time_signatures.json",
                           "musical_context.json", "signature_recognition_report.json"}) {
    EXPECT_TRUE(readJson(out / name)) << name;
    EXPECT_TRUE(readJson(out / "page-002" / "recognition" / name)) << name;
  }
  auto exported = readJson(out / "page-002" / "recognition" / "musical_context.json");
  ASSERT_TRUE(exported);
  ASSERT_EQ((*exported)["contexts"].items().size(), (*context)["contexts"].items().size());
  // The page export keeps the inherited values, not an isolated re-resolution.
  const auto& e = (*exported)["contexts"].items().front();
  EXPECT_EQ(canon(e["clef"]), canon(first2["clef"]));
  EXPECT_EQ(canon(e["key_signature"]), canon(first2["key_signature"]));
  EXPECT_EQ(canon(e["time_signature"]), canon(first2["time_signature"]));
  EXPECT_EQ(canon(e["key_source"]), canon(first2["key_source"]));
  EXPECT_EQ(canon(e["time_source"]), canon(first2["time_source"]));
}

TEST_F(CApi, LogDrainReturnsJson) {
  openScore();
  const std::string logs = takeString(ns_log_drain());
  ASSERT_FALSE(logs.empty());
  EXPECT_EQ(logs.front(), '[');
  EXPECT_NE(logs.find("opened"), std::string::npos);
  EXPECT_EQ(takeString(ns_log_drain()), "[]");
}

TEST_F(CApi, CloseReleasesDocument) {
  openScore();
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_PREPROCESSING, NS_RUN_UP_TO), NS_OK);
  ASSERT_EQ(ns_session_close(s_), NS_OK);
  EXPECT_EQ(ns_session_page_count(s_), 0);
  EXPECT_EQ(ns_session_stage_state(s_, 0, NS_STAGE_IMPORT), NS_STATE_UNAVAILABLE);
}

}  // namespace

namespace {

std::string readText(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

// Step 13.4.3: key/time signature corrections are correction symbols. They
// drive context reconstruction (also across pages), are undone/redone
// atomically, persist in correction sets, survive reprocessing and appear in
// every export.
TEST_F(CApi, SignatureCorrectionsDriveContextAndPersist) {
  if (!ns_pdf_supported()) GTEST_SKIP();
  const auto file = dir_ / "signature_corrections.pdf";
  writeBytes(file, twoPageSignatureScore());
  ASSERT_EQ(ns_session_open(s_, file.string().c_str()), NS_OK) << lastError();
  for (int p : {0, 1}) ASSERT_EQ(ns_session_run(s_, p, NS_STAGE_BARLINES, NS_RUN_UP_TO), NS_OK) << lastError();
  auto json = [&](int page, int kind) {
    auto v = navasync::parseJson(takeString(ns_session_json(s_, page, kind)));
    EXPECT_TRUE(v);
    return v ? *v : navasync::JsonValue();
  };
  auto firstContext = [&](int page) { return json(page, NS_JSON_MUSICAL_CONTEXT)["contexts"].items().front(); };
  auto lastContext = [&](int page) { return json(page, NS_JSON_MUSICAL_CONTEXT)["contexts"].items().back(); };

  const auto times = json(0, NS_JSON_TIME_SIGNATURES)["signatures"].items();
  ASSERT_EQ(times.size(), 1u);
  const auto& t1 = times[0];
  ASSERT_EQ(t1["time_signature"]["numerator"].asInt(), 4);
  const auto keys = json(0, NS_JSON_KEY_SIGNATURES)["signatures"].items();
  ASSERT_FALSE(keys.empty());
  const auto& k1 = keys[0];
  EXPECT_EQ(firstContext(1)["time_signature"]["numerator"].asInt(), 4);
  auto box = [](const navasync::JsonValue& b) {
    return "{\"x\":" + std::to_string(b["x"].asInt()) + ",\"y\":" + std::to_string(b["y"].asInt()) + ",\"width\":" +
           std::to_string(b["width"].asInt()) + ",\"height\":" + std::to_string(b["height"].asInt()) + "}";
  };
  const std::string staff = "\"staff_index\":0";

  // Localized recognition in a drawn region proposes the value to add.
  const std::string askTime = R"({"action":"time_signature","bounds":)" + box(t1["bounds"]) + "}";
  auto proposal = navasync::parseJson(takeString(ns_session_assist(s_, 0, askTime.c_str())));
  ASSERT_TRUE(proposal) << lastError();
  EXPECT_EQ((*proposal)["symbol"]["type"].asString(), "time_signature");
  EXPECT_NE((*proposal)["method"].asString(), "none") << (*proposal)["message"].asString();
  EXPECT_EQ((*proposal)["symbol"]["attributes"]["numerator"].asInt(), 4);
  const std::string askBlank = R"({"action":"time_signature","bounds":{"x":5,"y":5,"width":30,"height":30}})";
  auto blank = navasync::parseJson(takeString(ns_session_assist(s_, 0, askBlank.c_str())));
  ASSERT_TRUE(blank) << lastError();
  EXPECT_EQ((*blank)["method"].asString(), "none");
  EXPECT_EQ((*blank)["symbol"]["attributes"]["unknown"].asInt(), 1);  // never a default meter
  const std::string askKey = R"({"action":"key_signature","bounds":)" + box(k1["bounds"]) + "}";
  auto keyProposal = navasync::parseJson(takeString(ns_session_assist(s_, 0, askKey.c_str())));
  ASSERT_TRUE(keyProposal) << lastError();
  EXPECT_EQ((*keyProposal)["symbol"]["attributes"]["fifths"].asInt(), k1["fifths"].asInt());

  // Correct 4/4 -> 3/4: page 2 inherits 3/4 from the correction.
  const std::string fix = R"({"label":"Correct time signature","operations":[{"op":"add","type":"time_signature","subtype":"numeric","bounds":)" +
                          box(t1["bounds"]) + "," + staff + R"(,"attributes":{"numerator":3,"denominator":4}}]})";
  char* result = nullptr;
  ASSERT_EQ(ns_session_edit(s_, 0, fix.c_str(), &result), NS_OK) << lastError();
  const std::string added = takeString(result);
  EXPECT_NE(added.find("T100001"), std::string::npos) << added;
  auto corrected = json(0, NS_JSON_TIME_SIGNATURES)["signatures"].items();
  ASSERT_EQ(corrected.size(), 1u);
  EXPECT_EQ(corrected[0]["id"].asString(), "T100001");
  EXPECT_EQ(corrected[0]["provenance"].asString(), "manual");
  EXPECT_EQ(corrected[0]["replaces"].items().size(), 1u);
  EXPECT_EQ(corrected[0]["time_signature"]["numerator"].asInt(), 3);
  EXPECT_EQ(lastContext(0)["time_signature"]["numerator"].asInt(), 3);
  EXPECT_EQ(firstContext(1)["time_signature"]["numerator"].asInt(), 3);
  EXPECT_EQ(firstContext(1)["time_source"].asString(), "P1:T100001");
  EXPECT_EQ(firstContext(1)["time_provenance"].asString(), "manual");

  // Undo / redo restore recognition state and context together.
  ASSERT_EQ(ns_session_undo(s_, 0, nullptr), NS_OK);
  EXPECT_EQ(firstContext(1)["time_signature"]["numerator"].asInt(), 4);
  EXPECT_EQ(json(0, NS_JSON_TIME_SIGNATURES)["signatures"].items()[0]["provenance"].asString(), "automatic");
  ASSERT_EQ(ns_session_redo(s_, 0, nullptr), NS_OK);
  EXPECT_EQ(firstContext(1)["time_signature"]["numerator"].asInt(), 3);

  // Invalid values are refused and change nothing (atomic).
  const std::string before = takeString(ns_session_json(s_, 0, NS_JSON_TIME_SIGNATURES));
  const std::string bad = R"({"operations":[{"op":"update","id":"T100001","attributes":{"numerator":0}}]})";
  EXPECT_EQ(ns_session_edit(s_, 0, bad.c_str(), nullptr), NS_ERR_INVALID_ARGUMENT);
  const std::string badKey = R"({"operations":[{"op":"add","type":"key_signature","bounds":)" + box(k1["bounds"]) +
                             "," + staff + R"(,"attributes":{"fifths":9}}]})";
  EXPECT_EQ(ns_session_edit(s_, 0, badKey.c_str(), nullptr), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(takeString(ns_session_json(s_, 0, NS_JSON_TIME_SIGNATURES)), before);

  // An unsupported meter is kept as entered, without a meter.
  const std::string odd = R"({"operations":[{"op":"update","id":"T100001","attributes":{"numerator":5,"denominator":3}}]})";
  ASSERT_EQ(ns_session_edit(s_, 0, odd.c_str(), nullptr), NS_OK) << lastError();
  auto unsupported = json(0, NS_JSON_TIME_SIGNATURES)["signatures"].items()[0];
  EXPECT_TRUE(unsupported["time_signature"]["numerator"].isNull());
  EXPECT_EQ(unsupported["entered_value"]["denominator"].asInt(), 3);
  EXPECT_EQ(unsupported["status"].asString(), "unknown");
  ASSERT_EQ(ns_session_undo(s_, 0, nullptr), NS_OK);

  // Key: correct two sharps -> three, verified. Context of page 1 follows.
  const std::string key = R"({"label":"Correct key","operations":[{"op":"add","type":"key_signature","subtype":"key","bounds":)" +
                          box(k1["bounds"]) + "," + staff + R"(,"verified":true,"attributes":{"fifths":3}}]})";
  ASSERT_EQ(ns_session_edit(s_, 0, key.c_str(), nullptr), NS_OK) << lastError();
  EXPECT_EQ(lastContext(0)["key_signature"]["fifths"].asInt(), 3);
  auto kc = json(0, NS_JSON_KEY_SIGNATURES)["signatures"].items()[0];
  EXPECT_EQ(kc["fifths"].asInt(), 3);
  EXPECT_TRUE(kc["verified"].asBool());
  EXPECT_EQ(kc["members"].items().size(), 2u);  // the two drawn sharps
  EXPECT_FALSE(kc["warnings"].items().empty());  // 2 accidentals vs 3 fifths

  // Delete the corrected time signature's place: tombstone. The automatic
  // 4/4 stays suppressed and page 2 has no meter source any more.
  const std::string del = R"({"label":"Delete time signature","operations":[{"op":"update","id":"T100001","attributes":{"deleted":1}}]})";
  ASSERT_EQ(ns_session_edit(s_, 0, del.c_str(), nullptr), NS_OK) << lastError();
  auto afterDelete = json(0, NS_JSON_TIME_SIGNATURES);
  EXPECT_TRUE(afterDelete["signatures"].items().empty());
  ASSERT_EQ(afterDelete["deleted"].items().size(), 1u);
  EXPECT_TRUE(firstContext(1)["time_signature"]["numerator"].isNull());
  ASSERT_EQ(ns_session_undo(s_, 0, nullptr), NS_OK);
  EXPECT_EQ(firstContext(1)["time_signature"]["numerator"].asInt(), 3);

  // Persistence: the correction set carries the signature corrections.
  const std::string set = takeString(ns_session_json(s_, 0, NS_JSON_CORRECTION_SET));
  EXPECT_NE(set.find("time_signature"), std::string::npos);
  EXPECT_NE(set.find("key_signature"), std::string::npos);
  ASSERT_EQ(ns_session_discard_corrections(s_, 0), NS_OK);
  EXPECT_EQ(firstContext(1)["time_signature"]["numerator"].asInt(), 4);
  ASSERT_EQ(ns_session_import_corrections(s_, 0, set.c_str()), NS_OK) << lastError();
  EXPECT_EQ(firstContext(1)["time_signature"]["numerator"].asInt(), 3);
  EXPECT_EQ(lastContext(0)["key_signature"]["fifths"].asInt(), 3);

  // Reprocessing keeps the corrections; the replaced detection stays
  // replaced (no duplicate).
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_NOTEHEADS, NS_RUN_RERUN), NS_OK) << lastError();
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_BARLINES, NS_RUN_UP_TO), NS_OK) << lastError();
  auto rerun = json(0, NS_JSON_TIME_SIGNATURES)["signatures"].items();
  ASSERT_EQ(rerun.size(), 1u);
  EXPECT_EQ(rerun[0]["time_signature"]["numerator"].asInt(), 3);
  EXPECT_EQ(rerun[0]["provenance"].asString(), "manual");
  EXPECT_EQ(json(0, NS_JSON_KEY_SIGNATURES)["signatures"].items()[0]["fifths"].asInt(), 3);
  EXPECT_EQ(firstContext(1)["time_signature"]["numerator"].asInt(), 3);

  // Document export reflects the corrected state on every level.
  const auto out = dir_ / "signature_corrections_export";
  fs::remove_all(out);
  ASSERT_EQ(ns_session_export_document(s_, out.string().c_str(), 0, 0), NS_OK) << lastError();
  auto read = [](const fs::path& p) { return navasync::parseJson(readText(p)); };
  auto pageTimes = read(out / "page-001" / "recognition" / "recognized_time_signatures.json");
  ASSERT_TRUE(pageTimes);
  EXPECT_EQ((*pageTimes)["signatures"].items()[0]["provenance"].asString(), "manual");
  auto ctx2 = read(out / "page-002" / "recognition" / "musical_context.json");
  ASSERT_TRUE(ctx2);
  EXPECT_EQ((*ctx2)["contexts"].items()[0]["time_signature"]["numerator"].asInt(), 3);
  auto doc = read(out / "musical_context.json");
  ASSERT_TRUE(doc);
  auto docKeys = read(out / "recognized_key_signatures.json");
  ASSERT_TRUE(docKeys);
  EXPECT_EQ((*docKeys)["pages"].items()[0]["signatures"].items()[0]["fifths"].asInt(), 3);
  EXPECT_EQ((*docKeys)["pages"].items()[0]["signatures"].items()[0]["provenance"].asString(), "manual");
  EXPECT_TRUE(read(out / "signature_recognition_report.json"));
}


}  // namespace

TEST_F(CApi, ManualCorrectionsWithUndoRedo) {
  openScore();
  const char* add = R"({"label":"Add notehead","operations":[{"op":"add","type":"notehead","subtype":"filled",
      "bounds":{"x":600,"y":260,"width":24,"height":18},"space":"original","allow_duplicate":true}]})";
  // No recognition yet.
  char* result = nullptr;
  EXPECT_EQ(ns_session_edit(s_, 0, add, &result), NS_ERR_STATE);
  EXPECT_EQ(result, nullptr);
  EXPECT_NE(lastError().find("recognition"), std::string::npos);
  EXPECT_EQ(ns_session_json(s_, 0, NS_JSON_CORRECTIONS), nullptr);
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_RESTS, NS_RUN_UP_TO), NS_OK) << lastError();
  const std::string before = takeString(ns_session_json(s_, 0, NS_JSON_SYMBOLS));
  EXPECT_NE(takeString(ns_session_json(s_, 0, NS_JSON_CORRECTIONS)).find("\"can_undo\": false"), std::string::npos);

  ASSERT_EQ(ns_session_edit(s_, 0, add, &result), NS_OK) << lastError();
  const std::string r = takeString(result);
  EXPECT_NE(r.find("\"added\":[\"N100001\"]"), std::string::npos) << r;
  std::string symbols = takeString(ns_session_json(s_, 0, NS_JSON_SYMBOLS));
  EXPECT_NE(symbols.find("\"id\": \"N100001\""), std::string::npos);
  EXPECT_NE(symbols.find("\"origin\": \"manual\""), std::string::npos);
  const std::string status = takeString(ns_session_json(s_, 0, NS_JSON_CORRECTIONS));
  EXPECT_NE(status.find("\"undo_label\": \"Add notehead\""), std::string::npos) << status;
  EXPECT_NE(status.find("\"manual\": 1"), std::string::npos);
  // Exports and engine overlays use the corrected model.
  const fs::path out = dir_ / "export-corrected";
  fs::remove_all(out);
  ASSERT_EQ(ns_session_export(s_, 0, out.string().c_str(), 0, 0), NS_OK) << lastError();
  EXPECT_NE(readText(out / "recognition" / "recognized_symbols.json").find("N100001"), std::string::npos);

  char* label = nullptr;
  ASSERT_EQ(ns_session_undo(s_, 0, &label), NS_OK);
  EXPECT_EQ(takeString(label), "Add notehead");
  EXPECT_EQ(takeString(ns_session_json(s_, 0, NS_JSON_SYMBOLS)), before);
  ASSERT_EQ(ns_session_redo(s_, 0, nullptr), NS_OK);  // label is optional
  EXPECT_NE(takeString(ns_session_json(s_, 0, NS_JSON_SYMBOLS)).find("N100001"), std::string::npos);
  ASSERT_EQ(ns_session_redo(s_, 0, &label), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(label, nullptr);

  // Invalid requests change nothing.
  EXPECT_EQ(ns_session_edit(s_, 0, "{not json", nullptr), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(ns_session_edit(s_, 0, R"({"operations":[{"op":"delete","id":"N99999"}]})", nullptr),
            NS_ERR_INVALID_ARGUMENT);
  EXPECT_NE(lastError().find("N99999"), std::string::npos);
  EXPECT_EQ(ns_session_edit(s_, 7, add, nullptr), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(ns_session_edit(nullptr, 0, add, nullptr), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(ns_session_edit(s_, 0, nullptr, nullptr), NS_ERR_INVALID_ARGUMENT);
  symbols = takeString(ns_session_json(s_, 0, NS_JSON_SYMBOLS));
  EXPECT_NE(symbols.find("N100001"), std::string::npos);
}

TEST_F(CApi, AssistedNoteheadProposal) {
  openScore();
  EXPECT_EQ(ns_session_assist(s_, 0, R"({"action":"notehead","point":[600,260]})"), nullptr);
  EXPECT_NE(lastError().find("staff removal"), std::string::npos);
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_RESTS, NS_RUN_UP_TO), NS_OK) << lastError();
  const std::string p = takeString(ns_session_assist(s_, 0, R"({"action":"notehead","point":[600,260],"space":"original"})"));
  EXPECT_NE(p.find("\"format\":\"navasync.proposal/1\""), std::string::npos) << lastError();
  EXPECT_NE(p.find("\"method\":"), std::string::npos);
  EXPECT_EQ(ns_session_assist(s_, 0, R"({"action":"teleport"})"), nullptr);
  EXPECT_EQ(ns_session_assist(s_, 0, R"({"action":"notehead","point":[1]})"), nullptr);
  EXPECT_EQ(ns_session_assist(s_, 0, "]"), nullptr);
  EXPECT_EQ(ns_session_assist(nullptr, 0, "{}"), nullptr);
}

TEST_F(CApi, AssistedStemsBeamsFlagsClefsAndRests) {
  openScore();
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_RESTS, NS_RUN_UP_TO), NS_OK) << lastError();
  auto ok = [&](const char* req) {
    const std::string p = takeString(ns_session_assist(s_, 0, req));
    EXPECT_NE(p.find("\"format\":\"navasync.proposal/1\""), std::string::npos) << req << ": " << lastError();
    EXPECT_NE(p.find("\"links\":["), std::string::npos) << p;
    return p;
  };
  ok(R"({"action":"stem","from":[600,200],"to":[600,280],"space":"original"})");
  ok(R"({"action":"stem","point":[600,240],"snap":false})");
  ok(R"({"action":"beam","from":[500,200],"to":[640,210]})");
  const std::string box = R"("bounds":{"x":60,"y":200,"width":30,"height":70})";
  const std::string clef = ok((R"({"action":"describe","type":"clef",)" + box + "}").c_str());
  EXPECT_NE(clef.find("\"reference_line\""), std::string::npos) << clef;
  ok((R"({"action":"describe","type":"rest","subtype":"eighth",)" + box + "}").c_str());
  const std::string links = takeString(ns_session_assist(s_, 0, R"({"action":"links","id":"N1"})"));
  EXPECT_NE(links.find("\"format\":\"navasync.link_suggestions/1\""), std::string::npos) << lastError();
  EXPECT_EQ(ns_session_assist(s_, 0, R"({"action":"links","id":"N99999"})"), nullptr);
  const std::string region = takeString(ns_session_assist(
      s_, 0, R"({"action":"region","bounds":{"x":400,"y":150,"width":300,"height":200},"space":"original","stages":["noteheads","stems"]})"));
  EXPECT_NE(region.find("\"format\":\"navasync.region_candidates/1\""), std::string::npos) << lastError();
  EXPECT_NE(region.find("\"stages\":[\"noteheads\",\"stems\"]"), std::string::npos) << region;
  EXPECT_EQ(ns_session_assist(s_, 0, R"({"action":"region","bounds":{"x":1,"y":1,"width":50,"height":50},"stages":["pitch"]})"),
            nullptr);
  EXPECT_EQ(ns_session_assist(s_, 0, R"({"action":"region","bounds":{"x":1,"y":1,"width":0,"height":5}})"), nullptr);
  EXPECT_EQ(ns_session_assist(s_, 0, R"({"action":"links"})"), nullptr);
  EXPECT_EQ(ns_session_assist(s_, 0, R"({"action":"beam"})"), nullptr);
  EXPECT_EQ(ns_session_assist(s_, 0, R"({"action":"beam","stems":["N1"]})"), nullptr);
  EXPECT_EQ(ns_session_assist(s_, 0, R"({"action":"flag","stem":"S999"})"), nullptr);
  EXPECT_EQ(ns_session_assist(s_, 0, R"({"action":"stem","from":[-5,0],"to":[1,1]})"), nullptr);
}

TEST_F(CApi, CorrectionsSurviveReprocessing) {
  openScore();
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_RESTS, NS_RUN_UP_TO), NS_OK);
  auto symbols = [&] {
    auto v = navasync::parseJson(takeString(ns_session_json(s_, 0, NS_JSON_SYMBOLS)));
    EXPECT_TRUE(static_cast<bool>(v));
    return v ? (*v)["symbols"].items() : navasync::JsonValue::Array{};
  };
  auto find = [&](const std::string& id) -> std::optional<navasync::JsonValue> {
    for (const auto& x : symbols()) {
      if (x["id"].asString() == id) return x;
    }
    return std::nullopt;
  };
  const auto automatic = symbols();
  std::string head, head2;
  for (const auto& x : automatic) {
    if (x["type"].asString() != "notehead") continue;
    (head.empty() ? head : head2) = x["id"].asString();
    if (!head2.empty()) break;
  }
  ASSERT_FALSE(head2.empty());
  // A manual rest, a rejected detection and a verified one.
  ASSERT_EQ(ns_session_edit(s_, 0, (R"({"label":"Fix","operations":[{"op":"add","type":"rest","subtype":"quarter",
      "bounds":{"x":500,"y":250,"width":12,"height":40},"allow_duplicate":true},{"op":"delete","id":")" + head +
      R"("},{"op":"update","id":")" + head2 + R"(","verified":true}]})").c_str(), nullptr), NS_OK) << lastError();
  auto check = [&](const char* when) {
    SCOPED_TRACE(when);
    const auto now = symbols();
    EXPECT_EQ(now.size(), automatic.size());  // +1 rest, -1 rejected notehead
    EXPECT_FALSE(find(head).has_value());
    auto v = find(head2);
    ASSERT_TRUE(v.has_value());
    EXPECT_TRUE((*v)["verified"].asBool());
    int manualRests = 0;
    for (const auto& x : now) manualRests += x["origin"].asString() == "manual" && x["type"].asString() == "rest";
    EXPECT_EQ(manualRests, 1);
  };
  check("edited");
  // Invalidation keeps the corrections pending...
  ASSERT_EQ(ns_session_invalidate(s_, 0, NS_STAGE_NOTEHEADS, 1), NS_OK);
  EXPECT_EQ(ns_session_json(s_, 0, NS_JSON_CORRECTIONS), nullptr);
  EXPECT_EQ(ns_session_undo(s_, 0, nullptr), NS_ERR_STATE);
  const std::string pending = takeString(ns_session_json(s_, 0, NS_JSON_CORRECTION_SET));
  EXPECT_NE(pending.find("\"added\":1"), std::string::npos) << pending;
  EXPECT_NE(pending.find("\"deleted\":1"), std::string::npos);
  // ...and the next run restores them (also a partial run followed by a re-run).
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_STEMS, NS_RUN_UP_TO), NS_OK);
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_RESTS, NS_RUN_UP_TO), NS_OK);
  check("re-run");
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_DESKEW, NS_RUN_RERUN), NS_OK);
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_RESTS, NS_RUN_UP_TO), NS_OK);
  check("re-run from deskew");
  // Exports contain the corrected result and the corrections themselves.
  const fs::path out = fs::path(::testing::TempDir()) / "navasync_corr_export";
  fs::remove_all(out);
  ASSERT_EQ(ns_session_export(s_, 0, out.string().c_str(), 0, 0), NS_OK) << lastError();
  ASSERT_TRUE(fs::exists(out / "recognition" / "recognized_symbols.json"));
  ASSERT_TRUE(fs::exists(out / "recognition" / "manual_corrections.json"));
  const std::string exported = readText(out / "recognition" / "recognized_symbols.json");
  EXPECT_EQ(exported.find("\"" + head + "\""), std::string::npos);
  EXPECT_NE(exported.find("\"manual\""), std::string::npos);
  EXPECT_NE(readText(out / "recognition" / "manual_corrections.json").find("navasync.correction_set/1"), std::string::npos);
  fs::remove_all(out);
  const std::string status = takeString(ns_session_json(s_, 0, NS_JSON_CORRECTIONS));
  EXPECT_NE(status.find("\"earlier_history\""), std::string::npos);
  EXPECT_NE(status.find("Fix"), std::string::npos);
  // The set round-trips through import; discard returns to the automatic result.
  const std::string set = takeString(ns_session_json(s_, 0, NS_JSON_CORRECTION_SET));
  ASSERT_EQ(ns_session_discard_corrections(s_, 0), NS_OK);
  EXPECT_EQ(symbols().size(), automatic.size());
  EXPECT_TRUE(find(head).has_value());
  ASSERT_EQ(ns_session_import_corrections(s_, 0, set.c_str()), NS_OK) << lastError();
  check("imported");
  EXPECT_EQ(ns_session_import_corrections(s_, 0, "{\"format\":\"other\"}"), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(ns_session_import_corrections(s_, 0, nullptr), NS_ERR_INVALID_ARGUMENT);
}

TEST_F(CApi, AccidentalStageViewAssistAndCorrections) {
  // A labelled page with accidentals of every class.
  navasync::test::RandomPageOptions options;
  options.page.seed = 321;
  options.page.spacing = 18;
  options.page.thickness = 2;
  options.page.staves = 4;
  options.page.width = 18 * 70;
  options.page.first_staff_top = 18 * 8;
  options.page.height = options.page.first_staff_top + 4 * 11 * 18 + 6 * 18;
  options.page.margin_left = options.page.margin_right = 18 * 4;
  const auto page = navasync::test::composeRandomPage(options);
  const fs::path file = dir_ / "accidentals.png";
  writeBytes(file, encodePngWithDpi(page.image, 300));
  ASSERT_EQ(ns_session_open(s_, file.string().c_str()), NS_OK) << lastError();
  // Before stage 11 the accidental results are not available.
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_RESTS, NS_RUN_UP_TO), NS_OK) << lastError();
  EXPECT_EQ(ns_session_json(s_, 0, NS_JSON_ACCIDENTALS), nullptr);
  ns_image img{};
  EXPECT_NE(ns_session_image(s_, 0, NS_VIEW_ACCIDENTALS, 400, &img), NS_OK);
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_ACCIDENTALS, NS_RUN_UP_TO), NS_OK) << lastError();
  EXPECT_EQ(ns_session_stage_state(s_, 0, NS_STAGE_ACCIDENTALS), NS_STATE_COMPLETED);
  ASSERT_EQ(ns_session_image(s_, 0, NS_VIEW_ACCIDENTALS, 400, &img), NS_OK) << lastError();
  EXPECT_GT(img.width, 0);
  ns_image_free(&img);

  auto accidentals = [&] {
    auto v = navasync::parseJson(takeString(ns_session_json(s_, 0, NS_JSON_ACCIDENTALS)));
    EXPECT_TRUE(static_cast<bool>(v));
    return v ? (*v)["accidentals"].items() : navasync::JsonValue::Array{};
  };
  const auto automatic = accidentals();
  ASSERT_GE(automatic.size(), page.of(navasync::test::GtKind::kAccidental).size() * 9 / 10);
  // An associated local accidental.
  std::string acc, head;
  for (const auto& a : automatic) {
    if (a["association_status"].asString() == "associated") {
      acc = a["id"].asString();
      head = a["notehead_id"].asString();
      break;
    }
  }
  ASSERT_FALSE(acc.empty());
  ASSERT_FALSE(head.empty());

  // Assisted detection at a ground-truth accidental.
  const auto* gt = page.of(navasync::test::GtKind::kAccidental).front();
  const std::string req = R"({"action":"accidental","point":[)" + std::to_string(gt->center.x) + "," +
                          std::to_string(gt->center.y) + R"(],"space":"original"})";
  const std::string proposal = takeString(ns_session_assist(s_, 0, req.c_str()));
  EXPECT_NE(proposal.find("\"format\":\"navasync.proposal/1\""), std::string::npos) << lastError();
  EXPECT_NE(proposal.find("\"type\":\"accidental\""), std::string::npos) << proposal;
  EXPECT_NE(proposal.find("\"duplicates\":[\""), std::string::npos) << "the detection exists already: " << proposal;
  EXPECT_EQ(ns_session_assist(s_, 0, R"({"action":"accidental"})"), nullptr);

  // Class change and manual unassociation through the edit request.
  auto find = [&](const std::string& id) -> std::optional<navasync::JsonValue> {
    for (const auto& a : accidentals()) {
      if (a["id"].asString() == id) return a;
    }
    return std::nullopt;
  };
  const std::string before = find(acc)->operator[]("type").asString();
  const std::string other = before == "natural" ? "sharp" : "natural";
  ASSERT_EQ(ns_session_edit(s_, 0, (R"({"label":"Accidental","operations":[{"op":"update","id":")" + acc +
                                    R"(","subtype":")" + other + R"(","verified":true},{"op":"unrelate","from":")" +
                                    acc + R"(","to":")" + head + R"(","kind":"accidental_notehead"}]})").c_str(),
                            nullptr),
            NS_OK)
      << lastError();
  auto edited = find(acc);
  ASSERT_TRUE(edited.has_value());
  EXPECT_EQ((*edited)["type"].asString(), other);
  EXPECT_EQ((*edited)["association_status"].asString(), "unassociated");
  EXPECT_TRUE((*edited)["manually_verified"].asBool());
  // Manual association again.
  ASSERT_EQ(ns_session_edit(s_, 0, (R"({"operations":[{"op":"relate","from":")" + acc + R"(","to":")" + head +
                                    R"("}]})").c_str(),
                            nullptr),
            NS_OK)
      << lastError();
  EXPECT_EQ((*find(acc))["association_status"].asString(), "manually_associated");
  // Undo / redo.
  char* label = nullptr;
  ASSERT_EQ(ns_session_undo(s_, 0, &label), NS_OK);
  ns_string_free(label);
  EXPECT_EQ((*find(acc))["association_status"].asString(), "unassociated");
  ASSERT_EQ(ns_session_redo(s_, 0, nullptr), NS_OK);
  EXPECT_EQ((*find(acc))["association_status"].asString(), "manually_associated");

  // A parameter change invalidates stage 11 only; the corrections survive the re-run.
  ASSERT_EQ(ns_session_set_parameter(s_, "accidental.min_confidence", "0.5"), NS_OK) << lastError();
  EXPECT_NE(ns_session_stage_state(s_, 0, NS_STAGE_ACCIDENTALS), NS_STATE_COMPLETED);
  EXPECT_EQ(ns_session_stage_state(s_, 0, NS_STAGE_RESTS), NS_STATE_COMPLETED);
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_ACCIDENTALS, NS_RUN_UP_TO), NS_OK) << lastError();
  std::optional<navasync::JsonValue> again;
  for (const auto& a : accidentals()) {
    if (a["type"].asString() == other && a["association_status"].asString() == "manually_associated") again = a;
  }
  ASSERT_TRUE(again.has_value()) << "the corrected accidental after the re-run";
  EXPECT_TRUE((*again)["manually_verified"].asBool());
  EXPECT_EQ(ns_session_set_parameter(s_, "accidental.min_confidence", "7"), NS_ERR_INVALID_ARGUMENT);

  // Export: the three accidental files and the overlay.
  const fs::path out = fs::path(::testing::TempDir()) / "navasync_acc_export";
  fs::remove_all(out);
  ASSERT_EQ(ns_session_export(s_, 0, out.string().c_str(), 0, 1), NS_OK) << lastError();
  EXPECT_TRUE(fs::exists(out / "recognition" / "recognized_accidentals.json"));
  EXPECT_TRUE(fs::exists(out / "recognition" / "accidental_associations.json"));
  EXPECT_TRUE(fs::exists(out / "recognition" / "accidental_recognition_report.json"));
  EXPECT_TRUE(fs::exists(out / "recognition" / "11_accidentals.png"));
  fs::remove_all(out);
}

TEST_F(CApi, BarlineStageMeasuresAssistAndCorrections) {
  // A grand staff with a system barline, two internal barlines (one an end
  // repeat) and a final barline; notes in every measure.
  using navasync::test::LabeledScoreBuilder;
  constexpr int d = 18;
  navasync::test::LabeledScoreOptions o;
  o.spacing = d;
  o.thickness = 2;
  o.staves = 2;
  o.grand_staff = true;
  o.width = 70 * d;
  o.first_staff_top = 8 * d;
  o.height = o.first_staff_top + 2 * 11 * d + 9 * d;
  o.margin_left = o.margin_right = 4 * d;
  LabeledScoreBuilder b(o);
  const int end = b.staff(0).right - b.typedBarlineWidth(0, "final") + 1;
  b.typedBarline(0, b.staff(0).left, "single", 2);
  b.clef(0, b.staff(0).left + d, "treble");
  b.clef(1, b.staff(1).left + d, "bass");
  b.typedBarline(0, 30 * d, "single", 2);
  b.typedBarline(0, 48 * d, "end_repeat", 2);
  b.typedBarline(0, end, "final", 2);
  for (int st = 0; st < 2; ++st) {
    for (int x : {10, 14, 18, 22, 26, 34, 38, 42, 54, 58, 62}) b.note(st, x * d, 4, "filled", st ? 1 : -1);
  }
  const auto page = b.finish();
  const fs::path file = dir_ / "barlines.png";
  writeBytes(file, encodePngWithDpi(page.image, 300));
  ASSERT_EQ(ns_session_open(s_, file.string().c_str()), NS_OK) << lastError();
  ASSERT_EQ(ns_session_set_parameter(s_, "deskew.detect_orientation", "false"), NS_OK) << lastError();
  // Barline results need stage 12.
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_ACCIDENTALS, NS_RUN_UP_TO), NS_OK) << lastError();
  EXPECT_EQ(ns_session_json(s_, 0, NS_JSON_MEASURES), nullptr);
  EXPECT_NE(lastError().find("barlines"), std::string::npos);
  ns_image img{};
  EXPECT_NE(ns_session_image(s_, 0, NS_VIEW_MEASURES, 400, &img), NS_OK);
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_BARLINES, NS_RUN_UP_TO), NS_OK) << lastError();
  for (int view : {NS_VIEW_BARLINES, NS_VIEW_MEASURES}) {
    ASSERT_EQ(ns_session_image(s_, 0, view, 400, &img), NS_OK) << lastError();
    EXPECT_GT(img.width, 0);
    ns_image_free(&img);
  }

  auto json = [&](int kind) {
    auto v = navasync::parseJson(takeString(ns_session_json(s_, 0, kind)));
    EXPECT_TRUE(static_cast<bool>(v)) << lastError();
    return v ? *v : navasync::JsonValue{};
  };
  const auto bars = json(NS_JSON_BARLINES);
  ASSERT_EQ(bars["barlines"].items().size(), 4u);
  std::map<std::string, int> types;
  for (const auto& x : bars["barlines"].items()) types[x["type"].asString()]++;
  EXPECT_EQ(types["end_repeat"], 1);
  EXPECT_EQ(types["final"], 1);
  EXPECT_EQ(bars["repeat_dots"].items().size(), 4u);
  auto measures = json(NS_JSON_MEASURES);
  ASSERT_EQ(measures["measures"].items().size(), 3u);
  EXPECT_FALSE(measures["numbering_provisional"].asBool(true));
  EXPECT_EQ(measures["measures"].items()[0]["staff_ids"].items().size(), 2u);  // shared by the grand staff
  EXPECT_EQ(json(NS_JSON_SYMBOL_MEASURES)["format"].asString(), "navasync.symbol_measures/1");
  EXPECT_EQ(json(NS_JSON_BARLINE_REPORT)["format"].asString(), "navasync.barline_report/1");

  // Assisted addition: a click on the end repeat (after deleting it) finds
  // it with its dots; adding it with the dots in one transaction.
  std::string endRepeat;
  for (const auto& x : bars["barlines"].items()) {
    if (x["type"].asString() == "end_repeat") endRepeat = x["id"].asString();
  }
  char* result = nullptr;
  ASSERT_EQ(ns_session_edit(s_, 0, (R"({"label":"Delete","operations":[{"op":"delete","id":")" + endRepeat +
                                    R"("}]})").c_str(), &result), NS_OK) << lastError();
  takeString(result);
  EXPECT_EQ(json(NS_JSON_MEASURES)["measures"].items().size(), 2u);  // merged
  const double cx = 48 * d + b.typedBarlineWidth(0, "end_repeat") / 2.0;
  const std::string cy = std::to_string(b.staff(0).top() + 2 * d);
  auto proposal = navasync::parseJson(takeString(ns_session_assist(
      s_, 0, (R"({"action":"barline","point":[)" + std::to_string(cx) + "," + cy + "]}").c_str())));
  ASSERT_TRUE(static_cast<bool>(proposal)) << lastError();
  EXPECT_EQ((*proposal)["format"].asString(), "navasync.proposal/1");
  EXPECT_EQ((*proposal)["method"].asString(), "detector");
  EXPECT_EQ((*proposal)["symbol"]["subtype"].asString(), "end_repeat");
  // The deleted dots are still in the graph, offered as links.
  EXPECT_FALSE((*proposal)["links"].items().empty());
  const auto& sym = (*proposal)["symbol"];
  const auto& bb = sym["bounds"];
  std::string add = R"({"label":"Add barline","operations":[{"op":"add","type":"barline","subtype":"end_repeat",)"
                    R"("bounds":{"x":)" + std::to_string(bb["x"].asInt()) + R"(,"y":)" + std::to_string(bb["y"].asInt()) +
                    R"(,"width":)" + std::to_string(bb["width"].asInt()) + R"(,"height":)" +
                    std::to_string(bb["height"].asInt()) + R"(},"attributes":{"first_staff":0,"last_staff":1}})";
  for (const auto& l : (*proposal)["links"].items()) {
    add += R"(,{"op":"relate","from":")" + l["from"].asString() + R"(","to":"$0"})";
  }
  add += "]}";
  ASSERT_EQ(ns_session_edit(s_, 0, add.c_str(), &result), NS_OK) << lastError();
  takeString(result);
  measures = json(NS_JSON_MEASURES);
  EXPECT_EQ(measures["measures"].items().size(), 3u);  // split again
  // Barlines and repeat dots without score for the manual barline.
  const auto edited = json(NS_JSON_BARLINES);
  for (const auto& x : edited["barlines"].items()) {
    if (x["provenance"].asString() == "manual") {
      EXPECT_TRUE(x["score"].isNull());
    }
  }
  // Undo/redo of the addition.
  ASSERT_EQ(ns_session_undo(s_, 0, &result), NS_OK);
  takeString(result);
  EXPECT_EQ(json(NS_JSON_MEASURES)["measures"].items().size(), 2u);
  ASSERT_EQ(ns_session_redo(s_, 0, &result), NS_OK);
  takeString(result);
  EXPECT_EQ(json(NS_JSON_MEASURES)["measures"].items().size(), 3u);

  // A barline parameter re-runs stage 12 only; the corrections survive.
  ASSERT_EQ(ns_session_set_parameter(s_, "barline.min_confidence", "0.4"), NS_OK) << lastError();
  EXPECT_NE(ns_session_stage_state(s_, 0, NS_STAGE_BARLINES), NS_STATE_COMPLETED);
  EXPECT_EQ(ns_session_stage_state(s_, 0, NS_STAGE_ACCIDENTALS), NS_STATE_COMPLETED);
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_BARLINES, NS_RUN_UP_TO), NS_OK) << lastError();
  int manual = 0;
  const auto rerun = json(NS_JSON_BARLINES);
  for (const auto& x : rerun["barlines"].items()) manual += x["provenance"].asString() == "manual";
  EXPECT_EQ(manual, 1);
  EXPECT_EQ(json(NS_JSON_MEASURES)["measures"].items().size(), 3u);
  EXPECT_EQ(ns_session_set_parameter(s_, "barline.min_confidence", "3"), NS_ERR_INVALID_ARGUMENT);
  // Bad requests fail cleanly.
  EXPECT_EQ(ns_session_assist(s_, 0, R"({"action":"barline"})"), nullptr);
  EXPECT_EQ(ns_session_assist(s_, 0, R"({"action":"barline","point":[-4,-4]})"), nullptr);

  // Export: the four step-12 files and two overlays.
  const fs::path out = dir_ / "barline_export";
  fs::remove_all(out);
  ASSERT_EQ(ns_session_export(s_, 0, out.string().c_str(), 0, 1), NS_OK) << lastError();
  for (const char* name : {"recognized_barlines.json", "recognized_measures.json", "symbol_measure_associations.json",
                           "barline_recognition_report.json", "12_barlines.png", "12_measures.png"}) {
    EXPECT_TRUE(fs::exists(out / "recognition" / name)) << name;
  }
}

TEST_F(CApi, LedgerLineStageGeometryAssistRecalculationAndCorrections) {
  // One staff with notes above and below it (ledger lines 10, 12, -2, -4).
  using navasync::test::LabeledScoreBuilder;
  constexpr int d = 18;
  navasync::test::LabeledScoreOptions o;
  o.spacing = d;
  o.thickness = 2;
  o.staves = 1;
  o.width = 50 * d;
  o.first_staff_top = 8 * d;
  o.height = o.first_staff_top + 4 * d + 9 * d;
  o.margin_left = o.margin_right = 4 * d;
  LabeledScoreBuilder b(o);
  for (int x : {6, 10, 14}) b.note(0, x * d, 4, "filled", 1);
  b.note(0, 20 * d, -4, "filled", -1);  // position 12
  b.note(0, 26 * d, 11, "filled", 1);   // position -3
  b.note(0, 32 * d, 12, "half", 1);     // position -4
  const auto page = b.finish();
  const fs::path file = dir_ / "ledgers.png";
  writeBytes(file, encodePngWithDpi(page.image, 300));
  ASSERT_EQ(ns_session_open(s_, file.string().c_str()), NS_OK) << lastError();
  ASSERT_EQ(ns_session_set_parameter(s_, "deskew.detect_orientation", "false"), NS_OK) << lastError();
  // Ledger results need stage 13.
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_BARLINES, NS_RUN_UP_TO), NS_OK) << lastError();
  EXPECT_EQ(ns_session_json(s_, 0, NS_JSON_LEDGER_LINES), nullptr);
  EXPECT_NE(lastError().find("ledger"), std::string::npos);
  char* result = nullptr;
  EXPECT_EQ(ns_session_recalculate_ledger_lines(s_, 0, 1, &result), NS_ERR_STATE);
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_LEDGER_LINES, NS_RUN_UP_TO), NS_OK) << lastError();
  EXPECT_EQ(ns_session_stage_state(s_, 0, NS_STAGE_LEDGER_LINES), NS_STATE_COMPLETED);
  ns_image img{};
  for (int view : {NS_VIEW_LEDGER_LINES, NS_VIEW_EXTENDED_STAFF}) {
    ASSERT_EQ(ns_session_image(s_, 0, view, 400, &img), NS_OK) << lastError();
    EXPECT_GT(img.width, 0);
    ns_image_free(&img);
  }
  auto json = [&](int kind) {
    auto v = navasync::parseJson(takeString(ns_session_json(s_, 0, kind)));
    EXPECT_TRUE(static_cast<bool>(v)) << lastError();
    return v ? *v : navasync::JsonValue{};
  };
  auto lines = json(NS_JSON_LEDGER_LINES);
  ASSERT_EQ(lines["format"].asString(), "navasync.ledger_lines/1");
  std::map<int, int> positions;
  for (const auto& l : lines["ledger_lines"].items()) positions[l["position"].asInt()]++;
  EXPECT_EQ(positions, (std::map<int, int>{{-4, 1}, {-2, 2}, {10, 1}, {12, 1}}));
  EXPECT_EQ(json(NS_JSON_LEDGER_ASSOCIATIONS)["format"].asString(), "navasync.ledger_line_associations/1");
  const auto geo = json(NS_JSON_EXTENDED_STAFF_GEOMETRY);
  EXPECT_EQ(geo["format"].asString(), "navasync.extended_staff_geometry/1");
  std::map<int, int> headPositions;
  for (const auto& n : geo["noteheads"].items()) headPositions[n["position"].asInt()]++;
  EXPECT_EQ(headPositions[12], 1);
  EXPECT_EQ(headPositions[-3], 1);
  EXPECT_EQ(headPositions[-4], 1);
  EXPECT_EQ(json(NS_JSON_STAFF_ASSIGNMENT)["format"].asString(), "navasync.staff_assignment/1");
  EXPECT_EQ(json(NS_JSON_LEDGER_REPORT)["format"].asString(), "navasync.ledger_line_report/1");

  // Delete the ledger line at -4: the head now lacks evidence (inferred).
  std::string lowId;
  for (const auto& l : lines["ledger_lines"].items()) {
    if (l["position"].asInt() == -4) lowId = l["id"].asString();
  }
  ASSERT_FALSE(lowId.empty());
  ASSERT_EQ(ns_session_edit(s_, 0, (R"({"label":"Delete","operations":[{"op":"delete","id":")" + lowId + R"("}]})").c_str(),
                            &result),
            NS_OK)
      << lastError();
  takeString(result);
  auto inferred = [&]() {
    int n = 0;
    const auto g = json(NS_JSON_EXTENDED_STAFF_GEOMETRY);
    for (const auto& h : g["noteheads"].items()) {
      for (const auto& rl : h["required_ledgers"].items()) n += rl["evidence"].asString() == "inferred";
    }
    return n;
  };
  EXPECT_EQ(inferred(), 1);
  // Redetection does not bring it back.
  ASSERT_EQ(ns_session_recalculate_ledger_lines(s_, 0, 1, &result), NS_OK) << lastError();
  auto recalc = navasync::parseJson(takeString(result));
  ASSERT_TRUE(static_cast<bool>(recalc));
  EXPECT_EQ((*recalc)["suppressed"].asInt(), 1);
  EXPECT_EQ(json(NS_JSON_LEDGER_LINES)["ledger_lines"].items().size(), 4u);
  ASSERT_EQ(ns_session_recalculate_ledger_lines(s_, 0, 0, &result), NS_OK) << lastError();
  takeString(result);

  // Assisted re-addition: a click near the erased line snaps to its ink.
  const auto& st = b.staff(0);
  const std::string cx = std::to_string(32 * d), cy = std::to_string(st.lineCenter(4) + 2 * d + 3);
  auto proposal = navasync::parseJson(
      takeString(ns_session_assist(s_, 0, (R"({"action":"ledger_line","point":[)" + cx + "," + cy + "]}").c_str())));
  ASSERT_TRUE(static_cast<bool>(proposal)) << lastError();
  EXPECT_EQ((*proposal)["format"].asString(), "navasync.proposal/1");
  EXPECT_EQ((*proposal)["method"].asString(), "ink");
  ASSERT_EQ((*proposal)["links"].items().size(), 1u);
  const auto& bb = (*proposal)["symbol"]["bounds"];
  const auto& link = (*proposal)["links"].items()[0];
  std::string add = R"({"label":"Add ledger line","operations":[{"op":"add","type":"ledger_line","bounds":{"x":)" +
                    std::to_string(bb["x"].asInt()) + R"(,"y":)" + std::to_string(bb["y"].asInt()) + R"(,"width":)" +
                    std::to_string(bb["width"].asInt()) + R"(,"height":)" + std::to_string(bb["height"].asInt()) +
                    R"(},"staff_index":0,"allow_duplicate":true},{"op":"relate","from":"$0","to":")" +
                    link["to"].asString() + R"("}]})";
  EXPECT_EQ(link["from"].asString(), "$new");
  ASSERT_EQ(ns_session_edit(s_, 0, add.c_str(), &result), NS_OK) << lastError();
  takeString(result);
  EXPECT_EQ(inferred(), 0);
  int manual = 0;
  const auto withManual = json(NS_JSON_LEDGER_LINES);
  for (const auto& l : withManual["ledger_lines"].items()) {
    if (l["provenance"].asString() == "manual") {
      ++manual;
      EXPECT_EQ(l["position"].asInt(), -4);
      EXPECT_EQ(l["noteheads"].items().size(), 1u);
    }
  }
  EXPECT_EQ(manual, 1);
  // Undo/redo.
  ASSERT_EQ(ns_session_undo(s_, 0, &result), NS_OK);
  EXPECT_EQ(takeString(result), "Add ledger line");
  EXPECT_EQ(inferred(), 1);
  ASSERT_EQ(ns_session_redo(s_, 0, &result), NS_OK);
  takeString(result);
  EXPECT_EQ(inferred(), 0);

  // A ledger parameter reruns stage 13 only; the corrections survive.
  ASSERT_EQ(ns_session_set_parameter(s_, "ledger.min_confidence", "0.35"), NS_OK) << lastError();
  EXPECT_NE(ns_session_stage_state(s_, 0, NS_STAGE_LEDGER_LINES), NS_STATE_COMPLETED);
  EXPECT_EQ(ns_session_stage_state(s_, 0, NS_STAGE_BARLINES), NS_STATE_COMPLETED);
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_LEDGER_LINES, NS_RUN_UP_TO), NS_OK) << lastError();
  const auto rerunDoc = json(NS_JSON_LEDGER_LINES);
  const auto& rerun = rerunDoc["ledger_lines"].items();
  EXPECT_EQ(rerun.size(), 5u);
  manual = 0;
  for (const auto& l : rerun) manual += l["provenance"].asString() == "manual";
  EXPECT_EQ(manual, 1);
  EXPECT_EQ(ns_session_set_parameter(s_, "ledger.min_confidence", "3"), NS_ERR_INVALID_ARGUMENT);
  // Bad requests fail cleanly.
  EXPECT_EQ(ns_session_assist(s_, 0, R"({"action":"ledger_line"})"), nullptr);
  EXPECT_EQ(ns_session_assist(s_, 0, R"({"action":"ledger_line","point":[-4,-4]})"), nullptr);
  EXPECT_EQ(ns_session_recalculate_ledger_lines(nullptr, 0, 1, &result), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(ns_session_recalculate_ledger_lines(s_, 5, 1, &result), NS_ERR_INVALID_ARGUMENT);

  // Export: the five step-14 files and two overlays.
  const fs::path out = dir_ / "ledger_export";
  fs::remove_all(out);
  ASSERT_EQ(ns_session_export(s_, 0, out.string().c_str(), 0, 1), NS_OK) << lastError();
  for (const char* name : {"recognized_ledger_lines.json", "ledger_line_associations.json",
                           "extended_staff_geometry.json", "staff_assignment_report.json",
                           "ledger_line_recognition_report.json", "14_ledger_lines.png",
                           "14_extended_staff_geometry.png"}) {
    EXPECT_TRUE(fs::exists(out / "recognition" / name)) << name;
  }
}

TEST_F(CApi, DurationStageDotsCorrectionsAndRecalculation) {
  using navasync::test::LabeledScoreBuilder;
  constexpr int d = 20;
  LabeledScoreBuilder b(navasync::test::pageOptions(d, 1));
  b.clef(0, 110, "treble");
  b.timeSignature(0, 110 + 3 * d, 4, 4);
  b.note(0, 110 + 8 * d, 5, "filled", 1);  // dotted quarter
  b.augmentationDot(0, 110 + 8 * d, 5);
  b.note(0, 110 + 13 * d, 6, "filled", 1, 1);  // eighth
  b.note(0, 110 + 17 * d, 5, "half", 1);       // half
  b.barline(0, 110 + 22 * d);
  b.rest(0, 110 + 26 * d, "quarter");
  const auto page = b.finish();
  const fs::path file = dir_ / "duration.png";
  writeBytes(file, encodePngWithDpi(page.image, 300));
  ASSERT_EQ(ns_session_open(s_, file.string().c_str()), NS_OK) << lastError();
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_PITCH, NS_RUN_UP_TO), NS_OK) << lastError();

  auto json = [&](int kind) {
    auto v = navasync::parseJson(takeString(ns_session_json(s_, 0, kind)));
    EXPECT_TRUE(static_cast<bool>(v)) << lastError();
    return v ? *v : navasync::JsonValue{};
  };
  // A pitch correction before the duration stage survives its recognition rerun.
  const std::string head = json(NS_JSON_INTERPRETED_NOTES)["notes"].items().front()["source_notehead_id"].asString();
  const std::string pitchSet = R"({"notehead":")" + head + R"(","action":"set","step":"D","octave":5,"alter":-1})";
  ASSERT_EQ(ns_session_pitch_correction(s_, 0, pitchSet.c_str(), nullptr), NS_OK) << lastError();
  // Duration results need stage 15.
  EXPECT_EQ(ns_session_json(s_, 0, NS_JSON_INTERPRETED_RESTS), nullptr);
  char* result = nullptr;
  EXPECT_EQ(ns_session_recalculate_durations(s_, 0, &result), NS_ERR_STATE);
  EXPECT_EQ(ns_session_duration_correction(s_, 0, R"({"symbol":"N1","action":"verify"})", nullptr), NS_ERR_STATE);
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_DURATION, NS_RUN_UP_TO), NS_OK) << lastError();
  EXPECT_EQ(ns_session_stage_state(s_, 0, NS_STAGE_DURATION), NS_STATE_COMPLETED);
  for (int view : {NS_VIEW_DURATION, NS_VIEW_AUGMENTATION_DOTS}) {
    ns_image img{};
    ASSERT_EQ(ns_session_image(s_, 0, view, 400, &img), NS_OK) << lastError();
    EXPECT_GT(img.width, 0);
    ns_image_free(&img);
  }
  auto labels = [&]() {
    std::vector<std::string> out;
    const auto doc = json(NS_JSON_INTERPRETED_NOTES);
    for (const auto& n : doc["notes"].items()) out.push_back(n["duration"]["label"].asString());
    return out;
  };
  const auto notes = json(NS_JSON_INTERPRETED_NOTES);
  ASSERT_EQ(notes["notes"].items().size(), 3u);
  EXPECT_EQ(notes["notes"].items().front()["display_name"].asString(), "Db5");  // pitch override kept
  EXPECT_EQ(labels(), (std::vector<std::string>{"Dotted quarter", "Eighth", "Half"}));
  const auto& first = notes["notes"].items().front()["duration"];
  EXPECT_EQ(first["written"]["numerator"].asInt(), 3);
  EXPECT_EQ(first["written"]["denominator"].asInt(), 2);
  EXPECT_EQ(first["unit"].asString(), "quarter_note");
  const auto dots = json(NS_JSON_AUGMENTATION_DOTS);
  ASSERT_EQ(dots["dots"].items().size(), 1u);
  const std::string dotId = dots["dots"].items().front()["id"].asString();
  EXPECT_EQ(dots["dots"].items().front()["targets"].items().front()["id"].asString(), head);
  const auto rests = json(NS_JSON_INTERPRETED_RESTS);
  ASSERT_EQ(rests["rests"].items().size(), 1u);
  const std::string rest = rests["rests"].items().front()["source_rest_id"].asString();
  EXPECT_EQ(json(NS_JSON_DURATION_REPORT)["format"].asString(), "navasync.duration_report/1");
  EXPECT_EQ(json(NS_JSON_DURATION_CANDIDATES)["format"].asString(), "navasync.duration_candidates/1");
  const auto rhythm = json(NS_JSON_MEASURE_RHYTHM);
  ASSERT_FALSE(rhythm["measures"].items().empty());
  EXPECT_EQ(rhythm["measures"].items().front()["capacity"]["numerator"].asInt(), 4);
  EXPECT_EQ(rhythm["measures"].items().front()["status"].asString(), "complete");  // 3/2 + 1/2 + 2
  EXPECT_EQ(json(NS_JSON_MUSICAL_DATA)["format"].asString(), "navasync.musical_data/1");

  // One event.
  auto one = navasync::parseJson(takeString(ns_session_event_duration(s_, 0, rest.c_str())));
  ASSERT_TRUE(static_cast<bool>(one)) << lastError();
  {
    const navasync::JsonValue doc = *one;
    EXPECT_EQ(doc["kind"].asString(), "rest");
  }
  EXPECT_EQ(ns_session_event_duration(s_, 0, "N9999"), nullptr);

  // Override with tuplet, undo/redo, clear, verify.
  const std::string second = notes["notes"].items()[1]["source_notehead_id"].asString();
  const std::string set = R"({"symbol":")" + second +
                          R"(","action":"set","type":"eighth","dots":0,"tuplet":{"actual":3,"normal":2}})";
  ASSERT_EQ(ns_session_duration_correction(s_, 0, set.c_str(), &result), NS_OK) << lastError();
  ns_string_free(result);
  {
    const auto n = json(NS_JSON_INTERPRETED_NOTES)["notes"].items()[1]["duration"];
    EXPECT_EQ(n["source"].asString(), "manual_override");
    EXPECT_EQ(n["effective"]["denominator"].asInt(), 3);
    EXPECT_EQ(n["tuplet"]["actual_notes"].asInt(), 3);
  }
  char* label = nullptr;
  ASSERT_EQ(ns_session_undo(s_, 0, &label), NS_OK) << lastError();
  ns_string_free(label);
  EXPECT_TRUE(json(NS_JSON_INTERPRETED_NOTES)["notes"].items()[1]["duration"]["tuplet"].isNull());
  ASSERT_EQ(ns_session_redo(s_, 0, &label), NS_OK) << lastError();
  ns_string_free(label);
  const std::string clear = R"({"symbol":")" + second + R"(","action":"clear"})";
  ASSERT_EQ(ns_session_duration_correction(s_, 0, clear.c_str(), nullptr), NS_OK) << lastError();
  EXPECT_EQ(json(NS_JSON_INTERPRETED_NOTES)["notes"].items()[1]["duration"]["source"].asString(), "automatic");
  const std::string verifyRest = R"({"symbol":")" + rest + R"(","action":"verify"})";
  ASSERT_EQ(ns_session_duration_correction(s_, 0, verifyRest.c_str(), nullptr), NS_OK) << lastError();
  EXPECT_EQ(json(NS_JSON_INTERPRETED_RESTS)["rests"].items().front()["duration"]["source"].asString(), "verified");

  // Dots: delete the detected one, add one to the rest, re-associate.
  const std::string del = R"({"dot":")" + dotId + R"(","action":"delete_dot"})";
  ASSERT_EQ(ns_session_duration_correction(s_, 0, del.c_str(), nullptr), NS_OK) << lastError();
  EXPECT_EQ(labels().front(), "Quarter");
  const std::string add = R"({"symbol":")" + head + R"(","action":"add_dot"})";
  ASSERT_EQ(ns_session_duration_correction(s_, 0, add.c_str(), nullptr), NS_OK) << lastError();
  EXPECT_EQ(labels().front(), "Dotted quarter");
  const auto newDots = json(NS_JSON_AUGMENTATION_DOTS)["dots"].items();
  ASSERT_EQ(newDots.size(), 1u);
  const std::string manualDot = newDots.front()["id"].asString();
  const std::string assoc = R"({"dot":")" + manualDot + R"(","symbol":")" + second + R"(","action":"associate_dot"})";
  ASSERT_EQ(ns_session_duration_correction(s_, 0, assoc.c_str(), nullptr), NS_OK) << lastError();
  EXPECT_EQ(labels(), (std::vector<std::string>{"Quarter", "Dotted eighth", "Half"}));
  ASSERT_EQ(ns_session_undo(s_, 0, &label), NS_OK) << lastError();
  ns_string_free(label);
  EXPECT_EQ(labels().front(), "Dotted quarter");

  for (const char* bad : {R"({"symbol":"N1","action":"set","type":"crotchet"})",
                          R"({"symbol":"N1","action":"set","type":"quarter","dots":4})",
                          R"({"symbol":"N1","action":"set","type":"quarter","tuplet":{"actual":0,"normal":2}})",
                          R"({"symbol":"N1","action":"set","type":"whole","full_measure":true})",
                          R"({"symbol":"N1","action":"set","type":"whole","multi_measure":4})",
                          R"({"symbol":"S1","action":"verify"})", R"({"dot":"N1","action":"delete_dot"})",
                          R"({"symbol":"N1","action":"stretch"})", "not json"}) {
    EXPECT_EQ(ns_session_duration_correction(s_, 0, bad, nullptr), NS_ERR_INVALID_ARGUMENT) << bad;
  }
  EXPECT_EQ(ns_session_duration_correction(s_, 0, nullptr, nullptr), NS_ERR_INVALID_ARGUMENT);

  // Recalculation summary; a duration parameter invalidates only stage 15,
  // and the rerun keeps the manual dot and the verification.
  ASSERT_EQ(ns_session_recalculate_durations(s_, 0, &result), NS_OK) << lastError();
  {
    auto summary = navasync::parseJson(takeString(result));
    ASSERT_TRUE(static_cast<bool>(summary));
    const navasync::JsonValue doc = *summary;
    EXPECT_EQ(doc["notes"]["resolved"].asInt(-1), 3);
    EXPECT_EQ(doc["manual"].asInt(-1), 1);
  }
  ASSERT_EQ(ns_session_set_parameter(s_, "duration.beam_level_tolerance", "0.5"), NS_OK) << lastError();
  EXPECT_NE(ns_session_stage_state(s_, 0, NS_STAGE_DURATION), NS_STATE_COMPLETED);
  EXPECT_EQ(ns_session_stage_state(s_, 0, NS_STAGE_PITCH), NS_STATE_COMPLETED);
  EXPECT_EQ(ns_session_set_parameter(s_, "duration.beam_level_tolerance", "9"), NS_ERR_INVALID_ARGUMENT);
  ASSERT_EQ(ns_session_set_parameter(s_, "dot.max_gap", "2.5"), NS_OK) << lastError();
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_DURATION, NS_RUN_UP_TO), NS_OK) << lastError();
  EXPECT_EQ(labels().front(), "Dotted quarter");
  EXPECT_EQ(json(NS_JSON_AUGMENTATION_DOTS)["dots"].items().size(), 1u);  // deleted dot not back, no duplicate
  EXPECT_EQ(json(NS_JSON_INTERPRETED_RESTS)["rests"].items().front()["duration"]["source"].asString(), "verified");
  EXPECT_EQ(json(NS_JSON_INTERPRETED_NOTES)["notes"].items().front()["display_name"].asString(), "Db5");

  // Export: the step 16 files and overlays.
  const fs::path out = dir_ / "duration_export";
  ASSERT_EQ(ns_session_export(s_, 0, out.string().c_str(), 0, 1), NS_OK) << lastError();
  for (const char* name : {"recognized_augmentation_dots.json", "interpreted_notes.json", "interpreted_rests.json",
                           "duration_candidates.json", "duration_recognition_report.json",
                           "measure_rhythm_report.json", "musical_data.json", "16_duration_interpretation.png",
                           "16_augmentation_dots.png"}) {
    EXPECT_TRUE(fs::exists(out / "recognition" / name)) << name;
  }
}

std::size_t countText(const std::string& s, const std::string& what) {
  std::size_t n = 0;
  for (auto p = s.find(what); p != std::string::npos; p = s.find(what, p + what.size())) ++n;
  return n;
}

TEST_F(CApi, MusicXmlPreviewFollowsCorrections) {
  using navasync::test::LabeledScoreBuilder;
  constexpr int d = 20;
  LabeledScoreBuilder b(navasync::test::pageOptions(d, 1));
  b.clef(0, 110, "treble");
  b.timeSignature(0, 110 + 3 * d, 4, 4);
  b.note(0, 110 + 8 * d, 5, "filled", 1);  // dotted quarter
  b.augmentationDot(0, 110 + 8 * d, 5);
  b.note(0, 110 + 13 * d, 6, "filled", 1, 1);  // eighth
  b.note(0, 110 + 17 * d, 5, "half", 1);       // half
  b.barline(0, 110 + 22 * d);
  b.rest(0, 110 + 26 * d, "quarter");
  const auto page = b.finish();
  const fs::path file = dir_ / "preview.png";
  writeBytes(file, encodePngWithDpi(page.image, 300));
  ASSERT_EQ(ns_session_open(s_, file.string().c_str()), NS_OK) << lastError();
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_PITCH, NS_RUN_UP_TO), NS_OK) << lastError();
  char* out = nullptr;
  EXPECT_EQ(ns_session_preview_musicxml(s_, 0, nullptr, &out), NS_ERR_STATE);
  EXPECT_EQ(ns_session_preview_musicxml(s_, -1, nullptr, &out), NS_ERR_STATE);
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_DURATION, NS_RUN_UP_TO), NS_OK) << lastError();
  EXPECT_EQ(ns_session_preview_musicxml(nullptr, 0, nullptr, &out), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(ns_session_preview_musicxml(s_, 0, nullptr, nullptr), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(ns_session_preview_musicxml(s_, 0, R"({"policy":"loose"})", &out), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(out, nullptr);

  auto preview = [&](const char* request) {
    char* r = nullptr;
    EXPECT_EQ(ns_session_preview_musicxml(s_, -1, request, &r), NS_OK) << lastError();
    auto v = navasync::parseJson(takeString(r));
    EXPECT_TRUE(static_cast<bool>(v));
    return v ? *v : navasync::JsonValue{};
  };
  const auto draft = preview(nullptr);
  EXPECT_EQ(draft["format"].asString(), "navasync.preview/1");
  const std::string xml = draft["musicxml"].asString();
  EXPECT_EQ(xml.rfind("<?xml", 0), 0u);
  EXPECT_NE(xml.find("<sign>G</sign>"), std::string::npos);
  EXPECT_NE(xml.find("<beats>4</beats>"), std::string::npos);
  EXPECT_NE(xml.find("<dot/>"), std::string::npos);
  EXPECT_EQ(draft["report"]["format"].asString(), "navasync.preview_export_report/1");
  const auto& events = draft["source_map"]["events"].items();
  ASSERT_EQ(static_cast<int>(events.size()),
            draft["report"]["counts"]["notes"].asInt() + draft["report"]["counts"]["rests"].asInt());
  ASSERT_FALSE(events.empty());
  // Every mapped id is present in the MusicXML and names a native note or rest.
  std::string head;
  for (const auto& e : events) {
    EXPECT_NE(xml.find("id=\"" + e["musicxml_id"].asString() + "\""), std::string::npos);
    if (e["kind"].asString() == "note" && head.empty()) head = e["source_symbol_id"].asString();
  }
  ASSERT_FALSE(head.empty());
  const auto strict = preview(R"({"policy":"strict","title":"T"})");
  EXPECT_EQ(strict["report"]["policy"].asString(), "strict");
  EXPECT_NE(strict["musicxml"].asString().find("<work-title>T</work-title>"), std::string::npos);
  // Omission marks are optional in the score; the report keeps the omissions.
  const auto unmarked = preview(R"({"policy":"draft","omission_marks":false})");
  EXPECT_EQ(unmarked["musicxml"].asString().find(" omitted</words>"), std::string::npos);
  EXPECT_EQ(unmarked["report"]["omitted"].items().size(), draft["report"]["omitted"].items().size());
  EXPECT_EQ(unmarked["report"]["policy"].asString(), "draft");

  // A duration correction is reflected by the next preview (no rerun).
  const int before = static_cast<int>(countText(xml, "<type>whole</type>"));
  const std::string set = R"({"symbol":")" + head + R"(","action":"set","type":"whole","dots":0})";
  ASSERT_EQ(ns_session_duration_correction(s_, 0, set.c_str(), nullptr), NS_OK) << lastError();
  const auto after = preview(nullptr);
  EXPECT_EQ(static_cast<int>(countText(after["musicxml"].asString(), "<type>whole</type>")), before + 1);
  // A pitch correction too, and undo restores it; the corrected note keeps
  // its MusicXML id (mapping by source symbol, not by pitch or order).
  auto idOf = [&](const navasync::JsonValue& doc) {
    for (const auto& e : doc["source_map"]["events"].items()) {
      if (e["source_symbol_id"].asString() == head) return e["musicxml_id"].asString();
    }
    return std::string();
  };
  const std::string pitchSet = R"({"notehead":")" + head + R"(","action":"set","step":"E","octave":3,"alter":1})";
  ASSERT_EQ(ns_session_pitch_correction(s_, 0, pitchSet.c_str(), nullptr), NS_OK) << lastError();
  const auto corrected = preview(nullptr);
  auto hasEsharp3 = [](const std::string& text) {
    for (auto p = text.find("<step>E</step>"); p != std::string::npos; p = text.find("<step>E</step>", p + 1)) {
      const auto end = text.find("</pitch>", p);
      const auto a = text.find("<alter>1</alter>", p), o = text.find("<octave>3</octave>", p);
      if (a < end && o < end) return true;
    }
    return false;
  };
  EXPECT_FALSE(hasEsharp3(after["musicxml"].asString()));
  EXPECT_TRUE(hasEsharp3(corrected["musicxml"].asString()));
  EXPECT_FALSE(idOf(corrected).empty());
  EXPECT_EQ(idOf(corrected), idOf(after));
  char* undone = nullptr;
  ASSERT_EQ(ns_session_undo(s_, 0, &undone), NS_OK) << lastError();
  ns_string_free(undone);
  EXPECT_FALSE(hasEsharp3(preview(nullptr)["musicxml"].asString()));

  const fs::path outDir = dir_ / "preview-out";
  EXPECT_EQ(ns_session_export_preview(s_, 0, nullptr, nullptr), NS_ERR_INVALID_ARGUMENT);
  ASSERT_EQ(ns_session_export_preview(s_, 0, R"({"policy":"draft"})", outDir.string().c_str()), NS_OK) << lastError();
  for (const char* f : {"preview_score.musicxml", "preview_source_map.json", "preview_export_report.json"}) {
    EXPECT_TRUE(fs::exists(outDir / f)) << f;
  }
}

TEST_F(CApi, RenderedPreviewSvgPagesMapAndExport) {
  using navasync::test::LabeledScoreBuilder;
  constexpr int d = 20;
  LabeledScoreBuilder b(navasync::test::pageOptions(d, 1));
  b.clef(0, 110, "treble");
  b.timeSignature(0, 110 + 3 * d, 4, 4);
  b.note(0, 110 + 8 * d, 5, "filled", 1);
  b.augmentationDot(0, 110 + 8 * d, 5);
  b.note(0, 110 + 13 * d, 6, "filled", 1, 1);
  b.note(0, 110 + 17 * d, 5, "half", 1);
  b.barline(0, 110 + 22 * d);
  b.rest(0, 110 + 26 * d, "quarter");
  const auto page = b.finish();
  const fs::path file = dir_ / "render.png";
  writeBytes(file, encodePngWithDpi(page.image, 300));
  ASSERT_EQ(ns_session_open(s_, file.string().c_str()), NS_OK) << lastError();
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_DURATION, NS_RUN_UP_TO), NS_OK) << lastError();
  EXPECT_EQ(ns_session_rendered_page_count(s_), -1);
  EXPECT_EQ(ns_session_rendered_page_count(nullptr), -1);
  char* out = nullptr;
  EXPECT_EQ(ns_session_rendered_svg(s_, 1, &out), NS_ERR_STATE);
  EXPECT_EQ(ns_session_render_preview(s_, 0, R"({"scale":0})", &out), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(ns_session_render_preview(s_, 0, R"({"page_width":"wide"})", &out), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(ns_session_render_preview(s_, 0, nullptr, nullptr), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(ns_session_render_preview(s_, 0, R"({"resource_path":"/nonexistent"})", &out), NS_ERR_IO);
  EXPECT_EQ(out, nullptr);

  ASSERT_EQ(ns_session_render_preview(s_, -1, R"({"policy":"draft","page_height":1500})", &out), NS_OK) << lastError();
  auto result = navasync::parseJson(takeString(out));
  ASSERT_TRUE(static_cast<bool>(result));
  EXPECT_EQ((*result)["format"].asString(), "navasync.preview_render/1");
  EXPECT_EQ((*result)["status"].asString(), "rendered");
  const int pages = (*result)["page_count"].asInt();
  ASSERT_GE(pages, 1);
  EXPECT_EQ(ns_session_rendered_page_count(s_), pages);
  EXPECT_EQ((*result)["report"]["unmapped"].asInt(), 0);
  const auto& events = (*result)["map"]["events"].items();
  ASSERT_FALSE(events.empty());
  ASSERT_EQ(ns_session_rendered_svg(s_, 1, &out), NS_OK) << lastError();
  const std::string svg = takeString(out);
  EXPECT_EQ(svg.rfind("<svg", 0), 0u);
  for (const auto& e : events) {
    EXPECT_NE(svg.find("id=\"" + e["svg_id"].asString() + "\""), std::string::npos);
    EXPECT_GT(e["bbox"]["width"].asNumber(), 0.0);
  }
  EXPECT_EQ(ns_session_rendered_svg(s_, 0, &out), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(ns_session_rendered_svg(s_, pages + 1, &out), NS_ERR_INVALID_ARGUMENT);
  for (int kind : {NS_RENDER_MANIFEST, NS_RENDER_MAP, NS_RENDER_REPORT}) {
    ASSERT_EQ(ns_session_rendered_json(s_, kind, &out), NS_OK);
    EXPECT_TRUE(static_cast<bool>(navasync::parseJson(takeString(out))));
  }
  EXPECT_EQ(ns_session_rendered_json(s_, 7, &out), NS_ERR_INVALID_ARGUMENT);

  const fs::path outDir = dir_ / "render-out";
  ASSERT_EQ(ns_session_export_rendered_preview(s_, 0, nullptr, outDir.string().c_str()), NS_OK) << lastError();
  for (const char* f : {"preview_score.musicxml", "preview_source_map.json", "preview_export_report.json",
                        "preview_page_001.svg", "preview_render_manifest.json", "preview_render_map.json",
                        "preview_render_report.json"}) {
    EXPECT_TRUE(fs::exists(outDir / f)) << f;
  }
  ns_session_close(s_);
  EXPECT_EQ(ns_session_rendered_page_count(s_), -1);
}

TEST_F(CApi, PitchStageNotesCorrectionsAndRecalculation) {
  using navasync::test::LabeledScoreBuilder;
  constexpr int d = 20;
  LabeledScoreBuilder b(navasync::test::pageOptions(d, 1));
  b.clef(0, 110, "treble");
  b.sharp(0, 110 + 8 * d, 7);
  b.note(0, 110 + 10 * d, 7, "filled", 1);  // F#4
  b.note(0, 110 + 14 * d, 6, "filled", 1);  // G4
  b.note(0, 110 + 18 * d, 7, "filled", 1);  // F#4 (measure accidental)
  b.barline(0, 110 + 22 * d);
  b.note(0, 110 + 26 * d, 7, "filled", 1);  // F4
  const auto page = b.finish();
  const fs::path file = dir_ / "pitch.png";
  writeBytes(file, encodePngWithDpi(page.image, 300));
  ASSERT_EQ(ns_session_open(s_, file.string().c_str()), NS_OK) << lastError();
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_LEDGER_LINES, NS_RUN_UP_TO), NS_OK) << lastError();
  // Pitch results need stage 14.
  EXPECT_EQ(ns_session_json(s_, 0, NS_JSON_INTERPRETED_NOTES), nullptr);
  EXPECT_NE(lastError().find("pitch"), std::string::npos);
  char* result = nullptr;
  EXPECT_EQ(ns_session_recalculate_pitches(s_, 0, &result), NS_ERR_STATE);
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_PITCH, NS_RUN_UP_TO), NS_OK) << lastError();
  EXPECT_EQ(ns_session_stage_state(s_, 0, NS_STAGE_PITCH), NS_STATE_COMPLETED);
  ns_image img{};
  ASSERT_EQ(ns_session_image(s_, 0, NS_VIEW_PITCH, 400, &img), NS_OK) << lastError();
  EXPECT_GT(img.width, 0);
  ns_image_free(&img);

  auto json = [&](int kind) {
    auto v = navasync::parseJson(takeString(ns_session_json(s_, 0, kind)));
    EXPECT_TRUE(static_cast<bool>(v)) << lastError();
    return v ? *v : navasync::JsonValue{};
  };
  auto names = [&]() {
    std::vector<std::string> out;
    const auto notes = json(NS_JSON_INTERPRETED_NOTES);
    for (const auto& n : notes["notes"].items()) out.push_back(n["display_name"].asString());
    return out;
  };
  const auto notes = json(NS_JSON_INTERPRETED_NOTES);
  ASSERT_EQ(notes["format"].asString(), "navasync.interpreted_notes/1");
  ASSERT_EQ(notes["notes"].items().size(), 4u);
  EXPECT_EQ(names(), (std::vector<std::string>{"F#4", "G4", "F#4", "F4"}));
  const std::string last = notes["notes"].items().back()["source_notehead_id"].asString();
  EXPECT_EQ(json(NS_JSON_PITCH_CANDIDATES)["format"].asString(), "navasync.pitch_candidates/1");
  EXPECT_EQ(json(NS_JSON_PITCH_REPORT)["by_status"]["resolved"].asInt(0), 4);
  EXPECT_EQ(json(NS_JSON_INTERPRETATION_REPORT)["format"].asString(), "navasync.interpretation_report/1");

  // One note.
  auto one = navasync::parseJson(takeString(ns_session_note_pitch(s_, 0, last.c_str())));
  ASSERT_TRUE(static_cast<bool>(one)) << lastError();
  {
    const navasync::JsonValue doc = *one;
    EXPECT_EQ(doc["format"].asString(), "navasync.note_pitch/1");
    EXPECT_EQ(doc["interpreted"]["notes"].items().size(), 1u);
  }
  EXPECT_EQ(ns_session_note_pitch(s_, 0, "N9999"), nullptr);

  // Manual override, undo/redo, verify, clear; invalid requests change nothing.
  const std::string set = R"({"notehead":")" + last + R"(","action":"set","step":"E","octave":4,"alter":1})";
  ASSERT_EQ(ns_session_pitch_correction(s_, 0, set.c_str(), &result), NS_OK) << lastError();
  ns_string_free(result);
  EXPECT_EQ(ns_session_stage_state(s_, 0, NS_STAGE_PITCH), NS_STATE_COMPLETED);
  EXPECT_EQ(names().back(), "E#4");
  {
    const auto n = json(NS_JSON_INTERPRETED_NOTES)["notes"].items().back();
    EXPECT_EQ(n["pitch_source"].asString(), "manual_override");
    EXPECT_EQ(n["automatic_display_name"].asString(), "F4");
  }
  char* label = nullptr;
  ASSERT_EQ(ns_session_undo(s_, 0, &label), NS_OK) << lastError();
  ns_string_free(label);
  EXPECT_EQ(names().back(), "F4");
  ASSERT_EQ(ns_session_redo(s_, 0, &label), NS_OK) << lastError();
  ns_string_free(label);
  EXPECT_EQ(names().back(), "E#4");
  const std::string clear = R"({"notehead":")" + last + R"(","action":"clear"})";
  ASSERT_EQ(ns_session_pitch_correction(s_, 0, clear.c_str(), nullptr), NS_OK) << lastError();
  EXPECT_EQ(names().back(), "F4");
  const std::string verify = R"({"notehead":")" + last + R"(","action":"verify"})";
  ASSERT_EQ(ns_session_pitch_correction(s_, 0, verify.c_str(), nullptr), NS_OK) << lastError();
  EXPECT_EQ(json(NS_JSON_INTERPRETED_NOTES)["notes"].items().back()["pitch_source"].asString(), "verified");
  for (const char* bad : {R"({"notehead":"N1","action":"set","step":"H","octave":4,"alter":0})",
                          R"({"notehead":"N1","action":"set","step":"C","octave":4,"alter":3})",
                          R"({"notehead":"S1","action":"verify"})", R"({"notehead":"N1","action":"transpose"})",
                          "not json"}) {
    EXPECT_EQ(ns_session_pitch_correction(s_, 0, bad, nullptr), NS_ERR_INVALID_ARGUMENT) << bad;
  }
  EXPECT_EQ(ns_session_pitch_correction(s_, 0, nullptr, nullptr), NS_ERR_INVALID_ARGUMENT);

  // Recalculation summary; a pitch parameter invalidates only stage 14.
  ASSERT_EQ(ns_session_recalculate_pitches(s_, 0, &result), NS_OK) << lastError();
  {
    auto summary = navasync::parseJson(takeString(result));
    ASSERT_TRUE(static_cast<bool>(summary));
    const navasync::JsonValue doc = *summary;
    EXPECT_EQ(doc["resolved"].asInt(-1), 4);
    EXPECT_EQ(doc["manual"].asInt(-1), 1);
  }
  ASSERT_EQ(ns_session_set_parameter(s_, "pitch.ambiguous_residual", "0.25"), NS_OK) << lastError();
  EXPECT_NE(ns_session_stage_state(s_, 0, NS_STAGE_PITCH), NS_STATE_COMPLETED);
  EXPECT_EQ(ns_session_stage_state(s_, 0, NS_STAGE_LEDGER_LINES), NS_STATE_COMPLETED);
  EXPECT_EQ(ns_session_set_parameter(s_, "pitch.ambiguous_residual", "0.9"), NS_ERR_INVALID_ARGUMENT);
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_PITCH, NS_RUN_UP_TO), NS_OK) << lastError();
  EXPECT_EQ(json(NS_JSON_INTERPRETED_NOTES)["notes"].items().back()["pitch_source"].asString(), "verified");

  // Export: the four pitch files and the overlay.
  const fs::path out = dir_ / "pitch_export";
  ASSERT_EQ(ns_session_export(s_, 0, out.string().c_str(), 0, 1), NS_OK) << lastError();
  for (const char* name : {"interpreted_notes.json", "pitch_candidates.json", "pitch_recognition_report.json",
                           "interpretation_report.json", "15_pitch_interpretation.png"}) {
    EXPECT_TRUE(fs::exists(out / "recognition" / name)) << name;
  }
}

// Step 16.6: musical editing of the digital score through the C ABI — the
// whole native sequence (insert, move, batch move, duration, accidental,
// replace, delete), the derived MusicXML and SVG, undo/redo, save/load of
// the corrections and protection across a recognition rerun.
TEST_F(CApi, MusicEditingSequenceHistoryPersistenceAndRerun) {
  using navasync::test::LabeledScoreBuilder;
  constexpr int d = 20;
  LabeledScoreBuilder b(navasync::test::pageOptions(d, 1));
  b.clef(0, 110, "treble");
  b.timeSignature(0, 110 + 3 * d, 4, 4);
  b.note(0, 110 + 8 * d, 5, "filled", 1);
  b.note(0, 110 + 13 * d, 6, "filled", 1);
  b.note(0, 110 + 17 * d, 5, "half", 1);
  b.barline(0, 110 + 22 * d);
  b.rest(0, 110 + 26 * d, "quarter");
  const auto page = b.finish();
  const fs::path file = dir_ / "edit.png";
  writeBytes(file, encodePngWithDpi(page.image, 300));
  ASSERT_EQ(ns_session_open(s_, file.string().c_str()), NS_OK) << lastError();
  char* out = nullptr;
  // Before the duration stage: refused.
  EXPECT_EQ(ns_session_music_edit(s_, 0, R"({"op":"list"})", &out), NS_ERR_STATE);
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_DURATION, NS_RUN_UP_TO), NS_OK) << lastError();

  auto edit = [&](const std::string& req, ns_status expected = NS_OK) {
    char* r = nullptr;
    const ns_status st = ns_session_music_edit(s_, 0, req.c_str(), &r);
    EXPECT_EQ(st, expected) << req << ": " << lastError();
    auto doc = navasync::parseJson(st == NS_OK ? takeString(r) : std::string("{}"));
    return doc ? *doc : navasync::JsonValue{};
  };
  auto events = [&] { return edit(R"({"op":"list"})")["events"].items(); };
  auto find = [&](const std::string& id) {
    for (const auto& e : events()) {
      if (e["id"].asString() == id) return e;
    }
    return navasync::JsonValue{};
  };
  auto musicxml = [&] {
    char* r = nullptr;
    EXPECT_EQ(ns_session_preview_musicxml(s_, 0, R"({"policy":"draft"})", &r), NS_OK) << lastError();
    auto doc = navasync::parseJson(takeString(r));
    return doc ? (*doc)["musicxml"].asString() : std::string();
  };

  std::vector<navasync::JsonValue> notes, rests;
  for (const auto& e : events()) (e["kind"].asString() == "note" ? notes : rests).push_back(e);
  ASSERT_EQ(notes.size(), 3u);
  ASSERT_EQ(rests.size(), 1u);
  for (const auto& n : notes) {
    EXPECT_EQ(n["provenance"].asString(), "automatic");
    EXPECT_EQ(n["clef"].asString(), "treble");
  }
  const std::string n1 = notes[0]["id"].asString(), n2 = notes[1]["id"].asString(), n3 = notes[2]["id"].asString();
  const std::string r1 = rests[0]["id"].asString();
  const std::string m1 = notes[0]["measure_id"].asString(), m2 = rests[0]["measure_id"].asString();
  ASSERT_NE(m1, m2);
  const std::string original = musicxml();
  ASSERT_NE(original.find("<note"), std::string::npos);
  const int originalNotes = static_cast<int>(countText(original, "<pitch>"));

  // Invalid requests change nothing.
  edit(R"({"op":"fly"})", NS_ERR_INVALID_ARGUMENT);
  edit(R"({"op":"delete","events":["N999"]})", NS_ERR_INVALID_ARGUMENT);
  edit(R"({"op":"move","events":[")" + r1 + R"("],"diatonic":1})", NS_ERR_INVALID_ARGUMENT);
  edit(R"({"op":"move","events":[")" + n1 + R"(",")" + n2 + R"("],"octaves":40})", NS_ERR_INVALID_ARGUMENT);
  edit(R"({"op":"insert_note","staff":0,"measure_id":")" + m1 + R"(","position":4})", NS_ERR_INVALID_ARGUMENT);
  edit(R"({"op":"insert_note","staff":3,"measure_id":")" + m1 + R"(","position":4,"type":"quarter"})",
       NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(ns_session_music_edit(s_, 0, nullptr, nullptr), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(ns_session_music_edit(nullptr, 0, "{}", nullptr), NS_ERR_INVALID_ARGUMENT);
  // validate_only checks without changing.
  EXPECT_TRUE(edit(R"({"op":"move","events":[")" + n1 + R"("],"diatonic":1,"validate_only":true})")["validated_only"].asBool());
  EXPECT_EQ(musicxml(), original);

  int steps = 0;
  // 1. Insert a note on the middle line (B4 in treble) after n1.
  auto ins = edit(R"({"op":"insert_note","staff":0,"measure_id":")" + m1 + R"(","after":")" + n1 +
                  R"(","position":4,"type":"quarter"})");
  ++steps;
  ASSERT_EQ(ins["created"].items().size(), 1u);
  const std::string e1 = ins["created"].items()[0].asString();
  EXPECT_EQ(e1[0], 'E');
  {
    const auto e = find(e1);
    EXPECT_EQ(e["name"].asString(), "B4");
    EXPECT_EQ(e["provenance"].asString(), "inserted");
    EXPECT_EQ(e["measure_id"].asString(), m1);
    EXPECT_EQ(e["position"].asInt(), 4);
    EXPECT_GT(e["order"].asNumber(), find(n1)["order"].asNumber());
    EXPECT_LT(e["order"].asNumber(), find(n2)["order"].asNumber());
  }
  // 2. Insert an eighth rest before r1.
  const std::string e2 = edit(R"({"op":"insert_rest","staff":0,"measure_id":")" + m2 + R"(","before":")" + r1 +
                              R"(","type":"eighth"})")["created"].items()[0].asString();
  ++steps;
  EXPECT_EQ(find(e2)["kind"].asString(), "rest");
  EXPECT_EQ(find(e2)["written"].asString(), "1/2");
  EXPECT_LT(find(e2)["order"].asNumber(), find(r1)["order"].asNumber());
  // 3-4. Move n1 up one step, n2 down one step.
  const std::string n1Before = find(n1)["name"].asString(), n2Before = find(n2)["name"].asString();
  const std::string n3Before = find(n3)["name"].asString();
  edit(R"({"op":"move","events":[")" + n1 + R"("],"diatonic":1})");
  edit(R"({"op":"move","events":[")" + n2 + R"("],"diatonic":-1})");
  steps += 2;
  EXPECT_NE(find(n1)["name"].asString(), n1Before);
  EXPECT_EQ(find(n1)["provenance"].asString(), "corrected");
  EXPECT_EQ(find(n1)["position"].asInt(), notes[0]["position"].asInt() + 1);
  EXPECT_EQ(find(n2)["position"].asInt(), notes[1]["position"].asInt() - 1);
  // 5. Move n1 and n3 together by two steps: one transaction, intervals kept.
  const int p1 = find(n1)["position"].asInt(), p3 = find(n3)["position"].asInt();
  edit(R"({"op":"move","events":[")" + n1 + R"(",")" + n3 + R"("],"diatonic":2})");
  ++steps;
  EXPECT_EQ(find(n1)["position"].asInt(), p1 + 2);
  EXPECT_EQ(find(n3)["position"].asInt(), p3 + 2);
  EXPECT_EQ(find(n3)["type"].asString(), notes[2]["type"].asString());  // duration untouched
  EXPECT_EQ(find(n3)["measure_id"].asString(), m1);
  // 6. Duration: n3 becomes a dotted quarter (exact 3/2).
  edit(R"({"op":"set_duration","events":[")" + n3 + R"("],"type":"quarter","dots":1})");
  ++steps;
  EXPECT_EQ(find(n3)["written"].asString(), "3/2");
  // 7. Accidental: n3 sharp, shown in the MusicXML.
  edit(R"({"op":"set_accidental","events":[")" + n3 + R"("],"accidental":"sharp"})");
  ++steps;
  EXPECT_EQ(find(n3)["alter"].asInt(), 1);
  EXPECT_NE(musicxml().find("<accidental>sharp</accidental>"), std::string::npos);
  // 8. Replace n2 by a rest (new inserted event at its place).
  auto rep = edit(R"({"op":"replace","event":")" + n2 + R"(","with":{"kind":"rest","type":"quarter"}})");
  ++steps;
  ASSERT_EQ(rep["created"].items().size(), 1u);
  const std::string e3 = rep["created"].items()[0].asString();
  EXPECT_EQ(rep["deleted"].items()[0].asString(), n2);
  EXPECT_EQ(find(e3)["kind"].asString(), "rest");
  EXPECT_EQ(find(e3)["measure_id"].asString(), m1);
  // 9. Replace r1 by a note C5.
  const std::string e4 = edit(R"({"op":"replace","event":")" + r1 +
                              R"(","with":{"kind":"note","step":"C","octave":5,"type":"half"}})")["created"]
                             .items()[0]
                             .asString();
  ++steps;
  EXPECT_EQ(find(e4)["name"].asString(), "C5");
  // 10. Delete the inserted note.
  edit(R"({"op":"delete","events":[")" + e1 + R"("]})");
  ++steps;
  EXPECT_TRUE(find(e1)["id"].asString().empty());

  // Derived MusicXML and SVG contain the edits.
  const std::string edited = musicxml();
  EXPECT_EQ(edited.find("_" + n2 + "\""), std::string::npos);  // n2 gone
  EXPECT_NE(edited.find("note_" + e4), std::string::npos);
  EXPECT_NE(edited.find("rest_" + e2), std::string::npos);
  EXPECT_NE(edited.find("rest_" + e3), std::string::npos);
  EXPECT_EQ(edited.find("note_" + e1), std::string::npos);
  EXPECT_EQ(static_cast<int>(countText(edited, "<pitch>")), originalNotes);  // -n2 +e4 (e1 inserted, deleted)
  ASSERT_EQ(ns_session_render_preview(s_, -1, R"({"policy":"draft"})", &out), NS_OK) << lastError();
  auto rendered = navasync::parseJson(takeString(out));
  ASSERT_TRUE(static_cast<bool>(rendered));
  bool mappedE4 = false;
  for (const auto& e : (*rendered)["map"]["events"].items()) {
    if (e["source_symbol_id"].asString() == e4) mappedE4 = !e["svg_id"].asString().empty();
  }
  EXPECT_TRUE(mappedE4);
  EXPECT_EQ((*rendered)["report"]["unmapped"].asInt(), 0);

  // Undo everything, then redo everything.
  for (int i = 0; i < steps; ++i) {
    char* label = nullptr;
    ASSERT_EQ(ns_session_undo(s_, 0, &label), NS_OK) << i << ": " << lastError();
    ns_string_free(label);
  }
  EXPECT_EQ(musicxml(), original);
  for (int i = 0; i < steps; ++i) {
    char* label = nullptr;
    ASSERT_EQ(ns_session_redo(s_, 0, &label), NS_OK) << i << ": " << lastError();
    ns_string_free(label);
  }
  EXPECT_EQ(musicxml(), edited);

  // Project round trip: the correction set restores the edits.
  const std::string set = takeString(ns_session_json(s_, 0, NS_JSON_CORRECTION_SET));
  ASSERT_FALSE(set.empty()) << lastError();
  ASSERT_EQ(ns_session_discard_corrections(s_, 0), NS_OK) << lastError();
  EXPECT_EQ(musicxml(), original);
  ASSERT_EQ(ns_session_import_corrections(s_, 0, set.c_str()), NS_OK) << lastError();
  EXPECT_EQ(musicxml(), edited);

  // Recognition rerun: inserted events, edits and deletions are kept.
  ASSERT_EQ(ns_session_invalidate(s_, 0, NS_STAGE_NOTEHEADS, 0), NS_OK) << lastError();
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_DURATION, NS_RUN_UP_TO), NS_OK) << lastError();
  EXPECT_EQ(musicxml(), edited);

  // Explicit reset of the musical edits (confirmation required).
  edit(R"({"op":"reset_edits"})", NS_ERR_INVALID_ARGUMENT);
  edit(R"({"op":"reset_edits","confirm":true})");
  for (const auto& e : events()) EXPECT_NE(e["provenance"].asString(), "inserted");
}

// Step 16.7 fixture: one two-staff system (treble + bass in F major on the
// lower staff), two measures, a chord and a rest.
namespace {
std::string clipboardPage(const fs::path& dir) {
  using navasync::test::LabeledScoreBuilder;
  constexpr int d = 20;
  LabeledScoreBuilder b(navasync::test::pageOptions(d, 2));
  b.barline(0, 90, 0, 2);
  b.clef(0, 110, "treble");
  b.clef(1, 110, "bass");
  b.markKeySignature(b.flat(0, 110 + 2 * d + d / 2, 4));  // Bb (F major)
  b.markKeySignature(b.flat(1, 110 + 3 * d + d / 2, 6));
  b.timeSignature(0, 110 + 6 * d, 4, 4);
  b.timeSignature(1, 110 + 6 * d, 4, 4);
  b.note(0, 110 + 10 * d, 4, "filled", 1);          // B4
  b.note(0, 110 + 13 * d, 2, "filled", 1);          // D5
  b.chord(0, 110 + 17 * d, {4, 6}, "half", 1);      // G4 + B4 (one stem)
  b.note(1, 110 + 10 * d, 4, "half", -1);           // D3
  b.note(1, 110 + 15 * d, 6, "half", -1);           // Bb2 (key)
  b.barline(0, 110 + 22 * d, 0, 2);
  b.note(0, 110 + 26 * d, 5, "half", 1);            // A4
  b.rest(0, 110 + 31 * d, "half");
  b.rest(1, 110 + 28 * d, "whole");
  b.barline(0, 110 + 36 * d, 0, 2);
  const auto page = b.finish();
  const fs::path file = dir / "clipboard.png";
  writeBytes(file, encodePngWithDpi(page.image, 300));
  return file.string();
}
}  // namespace

// Step 16.7: copy, paste (insert / replace, other measure, other staff and
// clef, chords, passages over two staves), cut, duplicate, Paste at Pitch,
// refusals, new ids, undo/redo, persistence and rerun protection.
TEST_F(CApi, MusicalClipboardCopyPasteCutDuplicate) {
  ASSERT_EQ(ns_session_open(s_, clipboardPage(dir_).c_str()), NS_OK) << lastError();
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_DURATION, NS_RUN_UP_TO), NS_OK) << lastError();
  auto edit = [&](const std::string& req, ns_status expected = NS_OK) {
    char* r = nullptr;
    const ns_status st = ns_session_music_edit(s_, 0, req.c_str(), &r);
    EXPECT_EQ(st, expected) << req << ": " << lastError();
    auto doc = navasync::parseJson(st == NS_OK ? takeString(r) : std::string("{}"));
    return doc ? *doc : navasync::JsonValue{};
  };
  auto editText = [&](const std::string& req) {
    char* r = nullptr;
    EXPECT_EQ(ns_session_music_edit(s_, 0, req.c_str(), &r), NS_OK) << req << ": " << lastError();
    return takeString(r);
  };
  auto clipboardOf = [](const std::string& cutResult) {  // last member of the cut result
    const auto k = cutResult.find("\"clipboard\":");
    return k == std::string::npos ? std::string() : cutResult.substr(k + 12, cutResult.size() - k - 13);
  };
  auto events = [&] {
    std::map<std::string, navasync::JsonValue> m;
    const auto doc = edit(R"({"op":"list"})");
    for (const auto& e : doc["events"].items()) m[e["id"].asString()] = e;
    return m;
  };
  auto musicxml = [&] {
    char* r = nullptr;
    EXPECT_EQ(ns_session_preview_musicxml(s_, 0, R"({"policy":"draft"})", &r), NS_OK) << lastError();
    auto doc = navasync::parseJson(takeString(r));
    return doc ? (*doc)["musicxml"].asString() : std::string();
  };
  auto first = [](const navasync::JsonValue& r, const char* key) { return r[key].items().at(0).asString(); };
  auto ev = events();
  // Recognised: treble B4 (Bb4 in F), D5, chord G4+B4; bass D3, Bb2; then A4,
  // rests.
  std::string b4, d5, chordLow, chordHigh, d3, bb2, a4, restTop;
  for (const auto& [id, e] : ev) {
    const std::string n = e["name"].asString();
    const int staff = e["staff_index"].asInt();
    if (e["kind"].asString() == "rest") {
      if (staff == 0) restTop = id;
      continue;
    }
    if (staff == 0 && n == "Bb4" && e["type"].asString() == "quarter") b4 = id;
    else if (n == "D5") d5 = id;
    else if (n == "G4") chordLow = id;
    else if (n == "Bb4") chordHigh = id;
    else if (n == "D3") d3 = id;
    else if (n == "Bb2") bb2 = id;
    else if (n == "A4") a4 = id;
  }
  ASSERT_FALSE(b4.empty() || d5.empty() || chordLow.empty() || chordHigh.empty() || d3.empty() || bb2.empty() ||
               a4.empty() || restTop.empty());
  const std::string m1 = ev[b4]["measure_id"].asString(), m2 = ev[a4]["measure_id"].asString();
  const std::string original = musicxml();
  int steps = 0;

  // Copy creates no history entry; the payload has no ids or boxes.
  const std::string clip1Text = editText(R"({"op":"copy","events":[")" + b4 + R"("]})");
  const auto clip1 = *navasync::parseJson(clip1Text);
  EXPECT_EQ(clip1["format"].asString(), "navasync.music_clipboard/1");
  EXPECT_EQ(clip1["counts"]["notes"].asInt(), 1);
  EXPECT_EQ(clip1Text.find(b4), std::string::npos);
  EXPECT_EQ(clip1Text.find("bounds"), std::string::npos);
  EXPECT_EQ(clip1Text.find("confidence"), std::string::npos);
  char* label = nullptr;
  EXPECT_EQ(ns_session_undo(s_, 0, &label), NS_ERR_INVALID_ARGUMENT);  // nothing to undo

  // 1. Paste into another staff with another clef: the pitch is kept.
  auto r = edit(R"({"op":"paste","clipboard":)" + clip1Text + R"(,"destination":{"staff":1,"measure_id":")" + m2 +
                R"(","position":"start"}})");
  ++steps;
  const std::string p1 = first(r, "created");
  EXPECT_EQ(p1[0], 'E');
  ev = events();
  EXPECT_EQ(ev[p1]["name"].asString(), "Bb4");
  EXPECT_EQ(ev[p1]["clef"].asString(), "bass");
  EXPECT_EQ(ev[p1]["staff_index"].asInt(), 1);
  EXPECT_EQ(ev[p1]["provenance"].asString(), "inserted");
  EXPECT_NE(ev[p1]["position"].asInt(), ev[b4]["position"].asInt());
  EXPECT_FALSE(r["diagnostics"].items().empty());

  // 2. Non-consecutive notes, pasted after an event of another measure.
  const std::string clip2Text =
      editText(R"({"op":"copy","events":[")" + b4 + R"(",")" + chordLow + R"(",")" + chordHigh + R"("]})");
  const auto clip2 = *navasync::parseJson(clip2Text);
  EXPECT_EQ(clip2["counts"]["notes"].asInt(), 3);
  int chorded = 0;
  for (const auto& e : clip2["events"].items()) chorded += e["chord"].isNumber() ? 1 : 0;
  EXPECT_EQ(chorded, 2);
  r = edit(R"({"op":"paste","clipboard":)" + clip2Text + R"(,"destination":{"staff":0,"measure_id":")" + m2 +
           R"(","after":")" + a4 + R"("}})");
  ++steps;
  ASSERT_EQ(r["created"].items().size(), 3u);
  ev = events();
  std::set<std::string> ids;
  for (const auto& c : r["created"].items()) {
    ids.insert(c.asString());
    EXPECT_GT(ev[c.asString()]["order"].asNumber(), ev[a4]["order"].asNumber());
    EXPECT_LT(ev[c.asString()]["order"].asNumber(), ev[restTop]["order"].asNumber());
    EXPECT_EQ(ev[c.asString()]["measure_id"].asString(), m2);
  }
  EXPECT_EQ(ids.size(), 3u);  // unique new ids
  // The pasted chord is a chord in the MusicXML (relationship remapped).
  const std::string afterChord = musicxml();
  EXPECT_GE(countText(afterChord, "<chord/>"), 2u);

  // 3. A passage over both staves; it needs two staves below the destination.
  const std::string clip3Text = editText(R"({"op":"copy","events":[")" + d5 + R"(",")" + d3 + R"("]})");
  const auto clip3 = *navasync::parseJson(clip3Text);
  EXPECT_EQ(clip3["counts"]["staves"].asInt(), 2);
  edit(R"({"op":"paste","clipboard":)" + clip3Text + R"(,"destination":{"staff":1,"measure_id":")" + m2 + R"("}})",
       NS_ERR_INVALID_ARGUMENT);
  r = edit(R"({"op":"paste","clipboard":)" + clip3Text + R"(,"destination":{"staff":0,"measure_id":")" + m2 +
           R"(","position":"end"}})");
  ++steps;
  ASSERT_EQ(r["created"].items().size(), 2u);
  ev = events();
  std::set<int> staves;
  for (const auto& c : r["created"].items()) staves.insert(ev[c.asString()]["staff_index"].asInt());
  EXPECT_EQ(staves, (std::set<int>{0, 1}));

  // 4. Replace mode: only the listed event is replaced, in one step.
  r = edit(R"({"op":"paste","mode":"replace","clipboard":)" + clip1Text + R"(,"replace":[")" + d5 + R"("]})");
  ++steps;
  EXPECT_EQ(first(r, "deleted"), d5);
  ev = events();
  const std::string rep = first(r, "created");
  EXPECT_EQ(ev.count(d5), 0u);
  EXPECT_GT(ev[rep]["order"].asNumber(), ev[b4]["order"].asNumber());
  EXPECT_LT(ev[rep]["order"].asNumber(), ev[chordLow]["order"].asNumber());

  // 5. Duplicate: an independent copy right after the original.
  r = edit(R"({"op":"duplicate","events":[")" + b4 + R"("]})");
  ++steps;
  ev = events();
  const std::string dup = first(r, "created");
  EXPECT_EQ(ev[dup]["name"].asString(), ev[b4]["name"].asString());
  EXPECT_GT(ev[dup]["order"].asNumber(), ev[b4]["order"].asNumber());
  EXPECT_EQ(ev.count(b4), 1u);

  // 6. Cut returns the clipboard and deletes in one step; paste it back.
  const std::string cutText = editText(R"({"op":"cut","events":[")" + bb2 + R"("]})");
  ++steps;
  r = *navasync::parseJson(cutText);
  EXPECT_EQ(first(r, "deleted"), bb2);
  EXPECT_EQ(r["clipboard"]["counts"]["notes"].asInt(), 1);
  r = edit(R"({"op":"paste","clipboard":)" + clipboardOf(cutText) + R"(,"destination":{"staff":1,"measure_id":")" + m1 +
           R"(","position":"end"}})");
  ++steps;
  EXPECT_EQ(events()[first(r, "created")]["name"].asString(), "Bb2");

  // 7. Paste at Pitch transposes (distinct from paste).
  r = edit(R"({"op":"paste","clipboard":)" + clip1Text + R"(,"at_pitch":{"step":"C","octave":5},"destination":{"staff":0,"measure_id":")" + m2 + R"("}})");
  ++steps;
  EXPECT_EQ(events()[first(r, "created")]["name"].asString(), "C5");

  // 8. A B natural pasted where the key gives Bb keeps its pitch: the
  // MusicXML prints the natural.
  edit(R"({"op":"set_pitch","events":[")" + a4 + R"("],"step":"B","octave":4,"accidental":"natural"})");
  ++steps;
  const std::string clip4 = editText(R"({"op":"copy","events":[")" + a4 + R"("]})");
  r = edit(R"({"op":"paste","clipboard":)" + clip4 + R"(,"destination":{"staff":0,"measure_id":")" + m1 +
           R"(","position":"start"}})");
  ++steps;
  ev = events();
  EXPECT_EQ(ev[first(r, "created")]["name"].asString(), "B4");
  EXPECT_EQ(ev[first(r, "created")]["fifths"].asInt(), -1);

  // Refusals change nothing.
  edit(R"({"op":"paste","clipboard":{"format":"x"},"destination":{"staff":0,"measure_id":")" + m1 + R"("}})",
       NS_ERR_INVALID_ARGUMENT);
  edit(R"({"op":"paste","clipboard":)" + clip1Text + R"(,"destination":{"staff":0,"measure_id":"nowhere"}})",
       NS_ERR_INVALID_ARGUMENT);
  edit(R"({"op":"paste","mode":"replace","clipboard":)" + clip1Text + R"(,"replace":[]})", NS_ERR_INVALID_ARGUMENT);
  edit(R"({"op":"copy","events":["N999"]})", NS_ERR_INVALID_ARGUMENT);
  edit(R"({"op":"validate_clipboard","clipboard":)" + clip2Text + "}");

  // History: every operation is one step.
  const std::string edited = musicxml();
  for (int i = 0; i < steps; ++i) {
    ASSERT_EQ(ns_session_undo(s_, 0, &label), NS_OK) << i << lastError();
    ns_string_free(label);
  }
  EXPECT_EQ(musicxml(), original);
  for (int i = 0; i < steps; ++i) {
    ASSERT_EQ(ns_session_redo(s_, 0, &label), NS_OK) << i << lastError();
    ns_string_free(label);
  }
  EXPECT_EQ(musicxml(), edited);
  // Persistence and rerun protection (pasted ids kept).
  const std::string set = takeString(ns_session_json(s_, 0, NS_JSON_CORRECTION_SET));
  ASSERT_EQ(ns_session_discard_corrections(s_, 0), NS_OK);
  ASSERT_EQ(ns_session_import_corrections(s_, 0, set.c_str()), NS_OK) << lastError();
  EXPECT_EQ(musicxml(), edited);
  ASSERT_EQ(ns_session_invalidate(s_, 0, NS_STAGE_NOTEHEADS, 0), NS_OK);
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_DURATION, NS_RUN_UP_TO), NS_OK) << lastError();
  EXPECT_EQ(musicxml(), edited);
  EXPECT_EQ(events().count(p1), 1u);
}

// Step 16.7: layout directives change the presentation only.
TEST_F(CApi, ScoreLayoutChangesPresentationOnly) {
  ASSERT_EQ(ns_session_open(s_, clipboardPage(dir_).c_str()), NS_OK) << lastError();
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_DURATION, NS_RUN_UP_TO), NS_OK) << lastError();
  auto preview = [&](const std::string& layout) {
    char* r = nullptr;
    const std::string req = R"({"policy":"draft")" + (layout.empty() ? std::string() : ",\"layout\":" + layout) + "}";
    EXPECT_EQ(ns_session_preview_musicxml(s_, 0, req.c_str(), &r), NS_OK) << lastError();
    auto doc = navasync::parseJson(takeString(r));
    return doc ? *doc : navasync::JsonValue{};
  };
  auto notesOnly = [](const std::string& xml) {
    std::string out;
    for (std::size_t p = 0; (p = xml.find("<note", p)) != std::string::npos;) {
      const auto e = xml.find("</note>", p);
      out += xml.substr(p, e - p);
      p = e;
    }
    return out;
  };
  const auto base = preview("");
  const auto mapMeasures = base["source_map"]["measures"].items();
  ASSERT_FALSE(mapMeasures.empty());
  const std::string key = "p0:" + mapMeasures.back()["measure_id"].asString();
  const auto fixed = preview(R"({"measures_per_system":1,"measure_numbers":false})");
  const std::string fx = fixed["musicxml"].asString();
  EXPECT_EQ(notesOnly(fx), notesOnly(base["musicxml"].asString()));
  EXPECT_NE(fx.find(R"(<print new-system="yes"/>)"), std::string::npos);
  EXPECT_NE(fx.find("<measure-numbering>none</measure-numbering>"), std::string::npos);
  EXPECT_EQ(fixed["report"]["layout"]["mode"].asString(), "fixed");
  EXPECT_EQ(fixed["report"]["layout"]["requested_system_starts"].items().size(), 2u);
  const auto broken = preview(R"({"breaks":[")" + key + R"("]})");
  EXPECT_EQ(broken["report"]["layout"]["manual_breaks"].items().at(0).asString(), key);
  EXPECT_EQ(notesOnly(broken["musicxml"].asString()), notesOnly(base["musicxml"].asString()));
  char* r = nullptr;
  for (const char* invalid : {R"({"policy":"draft","layout":{"measures_per_system":-1}})",
                              R"({"policy":"draft","layout":{"measures_per_system":65}})",
                              R"({"policy":"draft","layout":{"system_overrides":{"p0:X":0}}})",
                              R"({"policy":"draft","layout":[1]})"}) {
    EXPECT_EQ(ns_session_preview_musicxml(s_, 0, invalid, &r), NS_ERR_INVALID_ARGUMENT) << invalid;
  }
  // The rendered systems follow the request (one measure per system).
  ASSERT_EQ(ns_session_render_preview(s_, 0, R"({"policy":"draft","layout":{"measures_per_system":1}})", &r), NS_OK)
      << lastError();
  auto rendered = navasync::parseJson(takeString(r));
  ASSERT_TRUE(static_cast<bool>(rendered));
  EXPECT_TRUE((*rendered)["report"]["layout"]["requested_achieved"].asBool());
  EXPECT_EQ((*rendered)["report"]["systems"].items().size(), 2u);
  for (const auto& s : (*rendered)["report"]["systems"].items()) EXPECT_EQ(s["measures"].items().size(), 1u);
  // Nothing was recorded in the correction history.
  EXPECT_EQ(ns_session_undo(s_, 0, &r), NS_ERR_INVALID_ARGUMENT);
}

// Step 16.8 regression: listing events after edits read symbols through a
// pointer into a destroyed temporary (heap-use-after-free; a segmentation
// fault in the application when "list" followed Regenerate). The listing
// must stay valid after edits, renders and repeated calls; run under
// AddressSanitizer (build/asan) to detect a regression.
TEST_F(CApi, MusicEventListingAfterEditsAndRenderIsMemorySafe) {
  using navasync::test::LabeledScoreBuilder;
  constexpr int d = 20;
  LabeledScoreBuilder b(navasync::test::pageOptions(d, 1));
  b.clef(0, 110, "treble");
  b.timeSignature(0, 110 + 3 * d, 4, 4);
  b.note(0, 110 + 8 * d, 5, "filled", 1);
  b.note(0, 110 + 13 * d, 6, "filled", 1);
  b.note(0, 110 + 17 * d, 5, "half", 1);
  b.barline(0, 110 + 22 * d);
  b.rest(0, 110 + 26 * d, "quarter");
  const auto page = b.finish();
  const fs::path file = dir_ / "listing.png";
  writeBytes(file, encodePngWithDpi(page.image, 300));
  ASSERT_EQ(ns_session_open(s_, file.string().c_str()), NS_OK) << lastError();
  ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_DURATION, NS_RUN_UP_TO), NS_OK) << lastError();
  auto edit = [&](const std::string& req) {
    char* r = nullptr;
    EXPECT_EQ(ns_session_music_edit(s_, 0, req.c_str(), &r), NS_OK) << req << ": " << lastError();
    auto doc = navasync::parseJson(takeString(r));
    return doc ? *doc : navasync::JsonValue{};
  };
  auto list = [&] { return edit(R"({"op":"list"})")["events"].items(); };
  const auto before = list();
  ASSERT_GE(before.size(), 3u);
  const std::string n1 = before[0]["id"].asString();
  // The edit creates the page's correction editor: "list" then builds the
  // effective recognition from it.
  edit(R"({"op":"move","events":[")" + n1 + R"("],"diatonic":1})");
  edit(R"({"op":"verify","events":[")" + n1 + R"("]})");
  for (int round = 0; round < 3; ++round) {
    char* r = nullptr;
    ASSERT_EQ(ns_session_render_preview(s_, -1, R"({"policy":"draft"})", &r), NS_OK) << lastError();
    ns_string_free(r);
    const auto events = list();
    ASSERT_EQ(events.size(), before.size());
    bool seen = false;
    for (const auto& e : events) {
      if (e["id"].asString() != n1) continue;
      seen = true;
      EXPECT_EQ(e["provenance"].asString(), "corrected");
      EXPECT_TRUE(e["verified"].asBool());
    }
    EXPECT_TRUE(seen);
  }
  // The clipboard path reads the same effective graph.
  const auto copied = edit(R"({"op":"copy","events":[")" + n1 + R"("]})");
  EXPECT_EQ(copied["format"].asString(), "navasync.music_clipboard/1");
  EXPECT_EQ(copied["counts"]["notes"].asInt(), 1);
}
