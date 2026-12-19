// Step 21.5: PDF export through the C ABI: the export render (the edited
// score at a paper size, without touching the session's kept render), the
// SVG → vector PDF writer (paper sizes, orientation, pagination, page
// numbers, fonts, annotations, unsupported SVG), previews, failures, and the
// preservation of the musical data and of the imported file.

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "fixtures.hpp"
#include "labeled_score.hpp"
#include "navasync/io/json_reader.hpp"
#include "navasync/navasync_c.h"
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
std::string readAll(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

/// Six measures in 4/4 on two single-staff systems (as make_sample's
/// follow_score.png).
std::string scorePage(const fs::path& dir) {
  constexpr int d = 20;
  LabeledScoreOptions fo;
  fo.spacing = d;
  fo.thickness = 2;
  fo.staves = 2;
  fo.width = d * 80;
  fo.first_staff_top = d * 8;
  fo.height = fo.first_staff_top + 2 * 11 * d + 6 * d;
  fo.margin_left = d * 4;
  fo.margin_right = d * 4;
  LabeledScoreBuilder b(fo);
  for (int staff = 0; staff < 2; ++staff) {
    b.clef(staff, 110, "treble");
    b.timeSignature(staff, 110 + 3 * d, 4, 4);
  }
  const int m = 21 * d;
  int x = 110 + 6 * d;
  for (int k = 0; k < 4; ++k) b.note(0, x + d + 4 * d * k, 4 + k, "filled", k < 2 ? 1 : -1);
  b.barline(0, x += m);
  b.note(0, x + d, 4, "half", 1);
  b.note(0, x + 8 * d, 6, "filled", -1);
  b.beamGroup(0, {x + 12 * d, x + 15 * d}, {5, 7}, {1, 1});
  b.barline(0, x += m);
  b.chord(0, x + 2 * d, {2, 4, 6}, "half", 1);
  b.note(0, x + 10 * d, 5, "half", 1);
  b.barline(0, x += m);
  x = 110 + 6 * d;
  for (int k = 0; k < 4; ++k) b.note(1, x + d + 4 * d * k, 7 - k, "filled", k < 2 ? -1 : 1);
  b.barline(1, x += m);
  b.note(1, x + 4 * d, 4, "whole", 0);
  b.barline(1, x += m);
  b.note(1, x + d, 6, "half", -1);
  b.augmentationDot(1, x + d, 6);
  b.note(1, x + 12 * d, 4, "filled", 1);
  b.barline(1, x += m);
  const fs::path file = dir / "pdf_export_score.png";
  writeBytes(file, encodePngWithDpi(b.finish().image, 300));
  return file.string();
}

std::string fontsJson() {
  const std::string d = NAVASYNC_FONT_DIR;
  return R"({"serif":")" + d + R"(/LiberationSerif-Regular.ttf","serif_bold":")" + d +
         R"(/LiberationSerif-Bold.ttf","serif_italic":")" + d + R"(/LiberationSerif-Italic.ttf","serif_bold_italic":")" +
         d + R"(/LiberationSerif-BoldItalic.ttf","sans":")" + d + R"(/LiberationSans-Regular.ttf","music":")" + d +
         R"(/Leipzig.ttf"})";
}

struct Written {
  ns_status status = NS_OK;
  JsonValue report;
};

Written writePdf(const std::vector<std::string>& svgs, const std::string& request, const fs::path& path) {
  std::vector<const char*> ptrs;
  for (const auto& s : svgs) ptrs.push_back(s.c_str());
  char* report = nullptr;
  Written w;
  w.status = ns_pdf_write(request.c_str(), ptrs.data(), static_cast<int32_t>(ptrs.size()), path.string().c_str(),
                          &report);
  auto doc = navasync::parseJson(w.status == NS_OK ? takeString(report) : std::string("{}"));
  w.report = doc ? *doc : JsonValue{};
  return w;
}

/// Fraction of non-white pixels of a preview of `page`.
double inkOf(const fs::path& pdf, int page, int* width = nullptr, int* height = nullptr) {
  ns_image img{};
  if (ns_pdf_render_file_page(pdf.string().c_str(), page, 600, &img) != NS_OK) return -1;
  std::size_t dark = 0;
  for (int y = 0; y < img.height; ++y) {
    for (int x = 0; x < img.width; ++x) {
      const uint8_t* p = img.pixels + static_cast<std::size_t>(y) * static_cast<std::size_t>(img.stride) + static_cast<std::size_t>(x) * 4;
      if (p[0] < 128 && p[1] < 128 && p[2] < 128) ++dark;
    }
  }
  if (width) *width = img.width;
  if (height) *height = img.height;
  const double f = static_cast<double>(dark) / (static_cast<double>(img.width) * img.height);
  ns_image_free(&img);
  return f;
}

class PdfExport : public ::testing::Test {
 protected:
  static void SetUpTestSuite() {
    dir_ = fs::temp_directory_path() /
           ("navasync_pdf_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(dir_);
    page_ = scorePage(dir_);
  }
  static void TearDownTestSuite() {
    std::error_code ec;
    fs::remove_all(dir_, ec);
  }
  void SetUp() override {
    s_ = ns_session_create();
    ASSERT_EQ(ns_session_open(s_, page_.c_str()), NS_OK) << lastError();
    ASSERT_EQ(ns_session_run(s_, 0, NS_STAGE_DURATION, NS_RUN_UP_TO), NS_OK) << lastError();
  }
  void TearDown() override { ns_session_destroy(s_); }

  /// Export render of page 0: (json, svg pages).
  std::pair<JsonValue, std::vector<std::string>> exportRender(const std::string& extra = "") {
    // Keys of `extra` come first: they override the defaults (the JSON
    // reader keeps the first occurrence of a key).
    const std::string request =
        "{" + (extra.empty() ? std::string() : extra.substr(1) + ",") +
        R"("policy":"draft","omission_marks":false,"color_provisional":false,"page_width":2100,"page_height":2970,)"
        R"("scale":100,"margin_top":150,"margin_bottom":200,"margin_left":150,"margin_right":150,"footer":"none"})";
    char* out = nullptr;
    EXPECT_EQ(ns_session_render_export(s_, 0, request.c_str(), &out), NS_OK) << lastError() << " " << request;
    auto doc = navasync::parseJson(takeString(out));
    std::vector<std::string> svgs;
    if (doc) {
      for (const auto& p : (*doc)["svg"].items()) svgs.push_back(p.asString());
    }
    return {doc ? *doc : JsonValue{}, svgs};
  }

  std::string events() {
    char* r = nullptr;
    EXPECT_EQ(ns_session_music_edit(s_, 0, R"({"op":"list"})", &r), NS_OK) << lastError();
    return takeString(r);
  }

  static fs::path dir_;
  static std::string page_;
  ns_session* s_ = nullptr;
};
fs::path PdfExport::dir_;
std::string PdfExport::page_;

}  // namespace

TEST_F(PdfExport, SinglePageVectorPdfWithTitleComposerFontsAndPreview) {
  const std::string imported = readAll(page_);
  const std::string before = events();
  auto [json, svgs] = exportRender(
      R"(,"title":"Étude №1 — Flöte","composer":"Ünïcödé Composer","header":"auto","part_names":false)");
  EXPECT_EQ(json["format"].asString(), "navasync.export_render/1");
  EXPECT_EQ(json["status"].asString(), "rendered");
  ASSERT_EQ(svgs.size(), 1u);
  EXPECT_EQ(json["page_count"].asInt(), 1);
  EXPECT_NE(svgs[0].find("Étude №1 — Flöte"), std::string::npos);
  EXPECT_NE(svgs[0].find("Ünïcödé Composer"), std::string::npos);
  EXPECT_EQ(svgs[0].find("Staff 1"), std::string::npos);  // no part names in a clean export
  // No editing aids in an export: no provisional colour, no omission marks.
  EXPECT_EQ(countText(svgs[0], "#E65100"), 0u);
  EXPECT_EQ(countText(svgs[0], "omitted"), 0u);

  const fs::path pdf = dir_ / "single.pdf";
  const auto w = writePdf(svgs, R"({"paper":"a4","orientation":"portrait","page_numbers":true,"fonts":)" + fontsJson() + "}",
                          pdf);
  ASSERT_EQ(w.status, NS_OK) << lastError();
  EXPECT_EQ(w.report["format"].asString(), "navasync.pdf_export/1");
  EXPECT_EQ(w.report["pages"].asInt(), 1);
  EXPECT_GT(w.report["paths"].asInt(), 50);  // staff lines, stems, glyph outlines: vector
  EXPECT_GE(w.report["texts"].asInt(), 3);   // title, composer, page number (+ measure numbers)
  EXPECT_TRUE(w.report["skipped"].members().empty()) << w.report["skipped"].members().size();
  for (const auto& warning : w.report["warnings"].items()) ADD_FAILURE() << warning.asString();
  const std::string bytes = readAll(pdf);
  ASSERT_GT(bytes.size(), 1000u);
  EXPECT_EQ(bytes.substr(0, 5), "%PDF-");
  EXPECT_NE(bytes.find("FontFile2"), std::string::npos);  // embedded TrueType
  EXPECT_NE(bytes.find("ToUnicode"), std::string::npos);  // searchable Unicode text
  EXPECT_EQ(bytes.find("/Subtype /Image"), std::string::npos);  // nothing rasterised
  EXPECT_FALSE(fs::exists(pdf.string() + ".part"));
  EXPECT_EQ(static_cast<std::int64_t>(bytes.size()), w.report["bytes"].asInt());

  // The PDF reads back: one A4 page with music on it.
  EXPECT_EQ(ns_pdf_file_page_count(pdf.string().c_str()), 1);
  int pw = 0, ph = 0;
  const double ink = inkOf(pdf, 0, &pw, &ph);
  EXPECT_GT(ink, 0.004);
  EXPECT_LT(ink, 0.3);
  EXPECT_NEAR(static_cast<double>(pw) / ph, 210.0 / 297.0, 0.01);

  // Export changes nothing: the musical data and the imported file.
  EXPECT_EQ(events(), before);
  EXPECT_EQ(readAll(page_), imported);
}

TEST_F(PdfExport, ExportRenderLeavesTheEditorsRenderUntouched) {
  char* out = nullptr;
  ASSERT_EQ(ns_session_render_preview(s_, 0, R"({"policy":"draft"})", &out), NS_OK) << lastError();
  ns_string_free(out);
  char* svg = nullptr;
  ASSERT_EQ(ns_session_rendered_svg(s_, 1, &svg), NS_OK);
  const std::string kept = takeString(svg);
  const int keptPages = ns_session_rendered_page_count(s_);
  auto [json, svgs] = exportRender(R"(,"page_width":2970,"page_height":2100)");
  ASSERT_FALSE(svgs.empty());
  EXPECT_NE(svgs[0], kept);
  EXPECT_EQ(ns_session_rendered_page_count(s_), keptPages);
  ASSERT_EQ(ns_session_rendered_svg(s_, 1, &svg), NS_OK);
  EXPECT_EQ(takeString(svg), kept);
}

TEST_F(PdfExport, PaperSizesAndOrientations) {
  auto [json, svgs] = exportRender();
  ASSERT_EQ(svgs.size(), 1u);
  struct Case {
    const char* paper;
    const char* orientation;
    double ratio;  // width / height
  };
  for (const Case c : {Case{"a4", "portrait", 210.0 / 297}, Case{"a4", "landscape", 297.0 / 210},
                       Case{"a3", "portrait", 297.0 / 420}, Case{"letter", "portrait", 8.5 / 11},
                       Case{"letter", "landscape", 11 / 8.5}}) {
    const fs::path pdf = dir_ / (std::string(c.paper) + "_" + c.orientation + ".pdf");
    const auto w = writePdf(svgs,
                            std::string(R"({"paper":")") + c.paper + R"(","orientation":")" + c.orientation +
                                R"(","fonts":)" + fontsJson() + "}",
                            pdf);
    ASSERT_EQ(w.status, NS_OK) << c.paper << " " << lastError();
    int pw = 0, ph = 0;
    EXPECT_GT(inkOf(pdf, 0, &pw, &ph), 0.001) << c.paper;
    EXPECT_NEAR(static_cast<double>(pw) / ph, c.ratio, 0.01) << c.paper << " " << c.orientation;
  }
  // Unknown paper or orientation: refused, nothing written.
  const fs::path bad = dir_ / "bad.pdf";
  EXPECT_EQ(writePdf(svgs, R"({"paper":"a7"})", bad).status, NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(writePdf(svgs, R"({"paper":"a4","orientation":"diagonal"})", bad).status, NS_ERR_INVALID_ARGUMENT);
  EXPECT_FALSE(fs::exists(bad));
}

TEST_F(PdfExport, MultiPagePaginationKeepsEverySystemAndNumbersPages) {
  // A short page, a large scale and one measure per system: several pages.
  auto [json, svgs] = exportRender(
      R"(,"page_height":700,"scale":120,"margin_top":80,"margin_bottom":120,"layout":{"measures_per_system":1})");
  ASSERT_GE(svgs.size(), 2u);
  EXPECT_EQ(json["page_count"].asInt(), static_cast<int>(svgs.size()));
  // Every note is placed on some page (nothing dropped to fit).
  EXPECT_EQ(json["report"]["unmapped"].asInt(), 0);
  EXPECT_EQ(json["report"]["mapped_notes"].asInt(), 19);  // 18 events, a 3-note chord
  const fs::path pdf = dir_ / "multi.pdf";
  const auto w = writePdf(svgs,
                          R"({"page_width_pt":595.28,"page_height_pt":198.4,"page_numbers":true,"page_number_offset_pt":10,)"
                          R"("page_number_format":"Page {n} of {N}","fonts":)" + fontsJson() + "}",
                          pdf);
  ASSERT_EQ(w.status, NS_OK) << lastError();
  EXPECT_EQ(w.report["pages"].asInt(), static_cast<int>(svgs.size()));
  EXPECT_EQ(ns_pdf_file_page_count(pdf.string().c_str()), static_cast<int>(svgs.size()));
  for (int p = 0; p < static_cast<int>(svgs.size()); ++p) EXPECT_GT(inkOf(pdf, p), 0.002) << "page " << p + 1;
}

TEST_F(PdfExport, CustomMeasuresPerLineAndEditedNotes) {
  // One measure per system (Step 16.7 layout): six systems.
  auto [json, svgs] = exportRender(R"(,"layout":{"measures_per_system":1})");
  ASSERT_FALSE(svgs.empty());
  int systems = 0;
  for (const auto& s : json["report"]["systems"].items()) systems += s["measures"].items().empty() ? 0 : 1;
  EXPECT_EQ(systems, 6);
  EXPECT_TRUE(json["report"]["layout"]["requested_achieved"].asBool());

  // An edit (pitch up) changes the export; undo restores it exactly.
  auto [plainJson, plain] = exportRender();
  const auto list = navasync::parseJson(events());
  ASSERT_TRUE(list);
  std::string first;
  for (const auto& e : (*list)["events"].items()) {
    if (e["kind"].asString() == "note") {
      first = e["id"].asString();
      break;
    }
  }
  ASSERT_FALSE(first.empty());
  char* r = nullptr;
  ASSERT_EQ(ns_session_music_edit(s_, 0, (R"({"op":"move","events":[")" + first + R"("],"diatonic":2})").c_str(), &r),
            NS_OK)
      << lastError();
  ns_string_free(r);
  auto [editedJson, edited] = exportRender();
  ASSERT_EQ(edited.size(), plain.size());
  EXPECT_NE(edited[0], plain[0]);
  const fs::path pdf = dir_ / "edited.pdf";
  ASSERT_EQ(writePdf(edited, R"({"fonts":)" + fontsJson() + "}", pdf).status, NS_OK) << lastError();
  char* label = nullptr;
  ASSERT_EQ(ns_session_undo(s_, 0, &label), NS_OK) << lastError();
  ns_string_free(label);
  auto [undoneJson, undone] = exportRender();
  EXPECT_EQ(undone, plain);
}

TEST_F(PdfExport, AnnotationsUnicodeGlyphsAndUnsupportedSvgAreReported) {
  auto [json, svgs] = exportRender();
  ASSERT_EQ(svgs.size(), 1u);
  const fs::path clean = dir_ / "clean.pdf";
  const auto c = writePdf(svgs, R"({"fonts":)" + fontsJson() + "}", clean);
  ASSERT_EQ(c.status, NS_OK);
  // The annotation layer as the application composes it (annotation_svg.dart).
  std::string annotated = svgs[0];
  const auto end = annotated.rfind("</svg>");
  ASSERT_NE(end, std::string::npos);
  annotated.insert(end,
                   R"~(<g id="navasync-annotations" transform="translate(0 0)">)~"
                   R"(<path d="M 100 100 L 300 140" fill="none" stroke="#d32f2f" stroke-opacity="0.800" stroke-width="4.000" stroke-linecap="round"/>)"
                   R"(<path d="M 300 140 L 420 90" fill="none" stroke="#d32f2f" stroke-opacity="0.800" stroke-width="4.000" stroke-linecap="round"/>)"
                   R"(<rect x="400" y="500" width="200" height="60" fill="#fff59d" fill-opacity="0.500"/>)"
                   R"(<text x="400" y="520" text-anchor="start" font-family="sans-serif" font-size="14.000" fill="#1565c0" fill-opacity="1.000">Breathe — piano ♭</text>)"
                   R"(<text x="400" y="540" font-family="Leipzig" font-size="20">&#xE050;</text>)"
                   R"(</g>)");
  const fs::path pdf = dir_ / "annotated.pdf";
  const auto a = writePdf({annotated}, R"({"fonts":)" + fontsJson() + "}", pdf);
  ASSERT_EQ(a.status, NS_OK) << lastError();
  EXPECT_EQ(a.report["paths"].asInt(), c.report["paths"].asInt() + 3);
  EXPECT_EQ(a.report["texts"].asInt(), c.report["texts"].asInt() + 2);
  EXPECT_TRUE(a.report["warnings"].items().empty());
  EXPECT_GT(inkOf(pdf, 0), inkOf(clean, 0));

  // Text outside the embedded fonts' scripts is written and reported.
  std::string persian = svgs[0];
  persian.insert(persian.rfind("</svg>"), R"(<text x="100" y="100" font-size="20">سلام</text>)");
  const auto p = writePdf({persian}, R"({"fonts":)" + fontsJson() + "}", dir_ / "persian.pdf");
  ASSERT_EQ(p.status, NS_OK);
  ASSERT_EQ(p.report["warnings"].items().size(), 1u);
  EXPECT_NE(p.report["warnings"].items()[0].asString().find("not shaped"), std::string::npos);

  // Unsupported SVG content is counted and reported, not dropped silently.
  std::string withImage = svgs[0];
  withImage.insert(withImage.rfind("</svg>"), R"(<image href="x.png" width="10" height="10"/><foreignObject/>)");
  const auto u = writePdf({withImage}, R"({"fonts":)" + fontsJson() + "}", dir_ / "image.pdf");
  ASSERT_EQ(u.status, NS_OK);
  EXPECT_EQ(u.report["skipped"]["image"].asInt(), 1);
  EXPECT_EQ(u.report["skipped"]["foreignObject"].asInt(), 1);
  EXPECT_EQ(u.report["warnings"].items().size(), 2u);

  // Missing fonts: standard PDF fonts, with a warning.
  const auto nf = writePdf(svgs, "{}", dir_ / "nofonts.pdf");
  ASSERT_EQ(nf.status, NS_OK);
  EXPECT_FALSE(nf.report["warnings"].items().empty());
}

TEST_F(PdfExport, EmptyInvalidAndFailingExportsWriteNothing) {
  auto [json, svgs] = exportRender();
  ASSERT_FALSE(svgs.empty());
  const fs::path out = dir_ / "never.pdf";
  // No pages.
  char* report = nullptr;
  EXPECT_EQ(ns_pdf_write("{}", nullptr, 0, out.string().c_str(), &report), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(report, nullptr);
  // Malformed or non-SVG pages.
  EXPECT_EQ(writePdf({"<svg"}, "{}", out).status, NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(writePdf({"<html/>"}, "{}", out).status, NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(writePdf({svgs[0], ""}, "{}", out).status, NS_ERR_INVALID_ARGUMENT);
  EXPECT_FALSE(fs::exists(out));
  // A folder that does not exist; a path that is a folder.
  EXPECT_EQ(writePdf(svgs, "{}", dir_ / "missing" / "x.pdf").status, NS_ERR_IO);
  const fs::path folder = dir_ / "a_folder.pdf";
  fs::create_directories(folder);
  EXPECT_EQ(writePdf(svgs, "{}", folder).status, NS_ERR_IO);
  EXPECT_FALSE(fs::exists(folder.string() + ".part"));
  // An existing file is replaced only by a complete export.
  const fs::path keep = dir_ / "keep.pdf";
  { std::ofstream(keep) << "old"; }
  EXPECT_EQ(writePdf({"<svg"}, "{}", keep).status, NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(readAll(keep), "old");
  ASSERT_EQ(writePdf(svgs, "{}", keep).status, NS_OK);
  EXPECT_EQ(readAll(keep).substr(0, 5), "%PDF-");
  // Invalid options and render requests.
  EXPECT_EQ(writePdf(svgs, R"({"page_width_pt":10,"page_height_pt":10})", out).status, NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(writePdf(svgs, "not json", out).status, NS_ERR_INVALID_ARGUMENT);
  char* r = nullptr;
  EXPECT_EQ(ns_session_render_export(s_, 0, R"({"header":"sideways"})", &r), NS_ERR_INVALID_ARGUMENT);
  EXPECT_EQ(ns_session_render_export(s_, 0, R"({"margin_left":1500,"margin_right":1500})", &r), NS_ERR_INVALID_ARGUMENT);
  // Previews of files that are not PDFs.
  EXPECT_EQ(ns_pdf_file_page_count((dir_ / "nothing.pdf").string().c_str()), -1);
  ns_image img{};
  EXPECT_NE(ns_pdf_render_file_page(page_.c_str(), 0, 200, &img), NS_OK);
  EXPECT_EQ(ns_pdf_render_file_page(keep.string().c_str(), 5, 200, &img), NS_ERR_INVALID_ARGUMENT);
}

TEST(PdfExportNoScore, RenderExportNeedsDurations) {
  ns_session* s = ns_session_create();
  char* r = nullptr;
  EXPECT_NE(ns_session_render_export(s, 0, "{}", &r), NS_OK);
  EXPECT_EQ(r, nullptr);
  ns_session_destroy(s);
}
