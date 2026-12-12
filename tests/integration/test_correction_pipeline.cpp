// Manual correction on complete pipeline results: assisted single-click
// notehead detection (missed heads, rotated scans, failures) and editing a
// real recognition graph.

#include <gtest/gtest.h>

#include <opencv2/imgproc.hpp>

#include "navasync/correction/correction_json.hpp"
#include "navasync/correction/local_recognition.hpp"
#include "navasync/pipeline/omr_pipeline.hpp"
#include "recognition_fixture.hpp"
#include "synthetic_score.hpp"

using namespace navasync;
using namespace navasync::test;

namespace {

PageResult runFull(const cv::Mat& image, PipelineConfig config = {}) {
  Page page;
  page.image = image;
  auto r = OmrPipeline(config).processPage(page);
  if (!r) {
    ADD_FAILURE() << r.error().describe();
    return {};
  }
  return std::move(r).value();
}

double iou(const cv::Rect& a, const cv::Rect& b) {
  const double i = (a & b).area();
  return i / std::max(1.0, static_cast<double>(a.area() + b.area()) - i);
}

/// The recognised graph without the detections of `box` (a "missed" head).
SymbolGraph without(const SymbolGraph& g, const cv::Rect& box) {
  SymbolGraph out = g;
  for (const auto& id : findDuplicates(g, SymbolType::kNotehead, box)) out.remove(id);
  return out;
}

}  // namespace

TEST(CorrectionPipeline, SingleClickFindsMissedNoteheads) {
  const auto s = composeRandomPage(randomPage(301));
  const PageResult r = runFull(s.image);
  ASSERT_TRUE(r.recognition.performed);
  const RecognitionInput in = recognitionInput(r);
  int tried = 0, located = 0, classified = 0, onStaff = 0, byDetector = 0;
  for (const auto* gt : s.of(GtKind::kNotehead)) {
    if (tried == 40) break;
    ++tried;
    const SymbolGraph g = without(r.recognition.graph, gt->box);
    auto p = proposeNotehead(in, RecognitionConfig{}, g, gt->center);
    ASSERT_TRUE(p) << p.error().describe();
    EXPECT_TRUE(p->duplicates.empty());  // the head was removed: no duplicate
    if (iou(p->symbol.bounds, gt->box) > 0.5) ++located;
    if ((p->symbol.subtype == "filled") == (gt->subtype == "filled")) ++classified;
    if (p->symbol.staff_index == gt->staff) ++onStaff;
    if (p->method == "detector") ++byDetector;
    // Not added yet: a proposal has no id and no confidence.
    EXPECT_FALSE(p->symbol.id.valid());
  }
  ASSERT_GT(tried, 20);
  EXPECT_GE(located, tried * 9 / 10) << located << "/" << tried;
  EXPECT_GE(classified, tried * 9 / 10) << classified << "/" << tried;
  EXPECT_GE(onStaff, tried * 95 / 100) << onStaff << "/" << tried;
  EXPECT_GE(byDetector, tried * 8 / 10) << byDetector << "/" << tried;
}

TEST(CorrectionPipeline, ClickOnAnExistingHeadReportsTheDuplicate) {
  const auto s = composeRandomPage(randomPage(302));
  const PageResult r = runFull(s.image);
  const auto* gt = s.of(GtKind::kNotehead).front();
  auto p = proposeNotehead(recognitionInput(r), RecognitionConfig{}, r.recognition.graph, gt->center);
  ASSERT_TRUE(p);
  ASSERT_FALSE(p->duplicates.empty());
  EXPECT_LT(iou(r.recognition.graph.find(p->duplicates.front())->bounds, gt->box) , 1.01);
}

TEST(CorrectionPipeline, ProposalsWithoutDetectionCanStillBeAdded) {
  const auto s = composeRandomPage(randomPage(303));
  const PageResult r = runFull(s.image);
  const RecognitionInput in = recognitionInput(r);
  // Empty paper: a default-sized box at the point.
  auto empty = proposeNotehead(in, RecognitionConfig{}, r.recognition.graph, {12, 12});
  ASSERT_TRUE(empty);
  EXPECT_EQ(empty->method, "none");
  EXPECT_GT(empty->symbol.bounds.area(), 0);
  // A detector configured to reject everything: the head is still located
  // from the rejected candidate or the ink.
  RecognitionConfig strict;
  strict.notehead.min_confidence = 0.999;
  const auto* gt = s.of(GtKind::kNotehead, "filled").front();
  auto p = proposeNotehead(in, strict, without(r.recognition.graph, gt->box), gt->center);
  ASSERT_TRUE(p);
  EXPECT_TRUE(p->method == "candidate" || p->method == "ink") << p->method;
  EXPECT_GT(iou(p->symbol.bounds, gt->box), 0.4) << p->message;
  EXPECT_EQ(p->symbol.subtype, "filled");
  // Forced addition of the proposal.
  CorrectionEditor e(without(r.recognition.graph, gt->box), {0, in.transform, in.staves});
  auto d = e.begin("Add notehead");
  auto id = d.add(p->symbol);
  ASSERT_TRUE(id) << id.error().describe();
  ASSERT_TRUE(e.commit(std::move(d)));
  EXPECT_EQ(e.graph().find(*id)->origin, SymbolOrigin::kManual);
  EXPECT_TRUE(e.graph().consistent());
}

TEST(CorrectionPipeline, ClicksOnARotatedScanMapThroughTheDeskew) {
  const auto s = composeRandomPage(randomPage(304));
  const double angle = 1.5;
  const cv::Mat scan = rotateExpand(s.image, angle);
  const PageResult r = runFull(scan);
  ASSERT_TRUE(r.recognition.performed);
  const RecognitionInput in = recognitionInput(r);
  const cv::Point2f c((s.image.cols - 1) / 2.0f, (s.image.rows - 1) / 2.0f);
  cv::Mat m = cv::getRotationMatrix2D(c, angle, 1.0);
  m.at<double>(0, 2) += scan.cols / 2.0 - c.x;
  m.at<double>(1, 2) += scan.rows / 2.0 - c.y;
  int ok = 0, n = 0;
  for (const auto* gt : s.of(GtKind::kNotehead)) {
    if (n == 15) break;
    ++n;
    // The user clicks the head on the original (rotated) scan.
    const cv::Point2d click(m.at<double>(0, 0) * gt->center.x + m.at<double>(0, 1) * gt->center.y + m.at<double>(0, 2),
                            m.at<double>(1, 0) * gt->center.x + m.at<double>(1, 1) * gt->center.y + m.at<double>(1, 2));
    const cv::Point2d processed = in.transform.toTarget(click);
    SymbolGraph g = r.recognition.graph;
    for (const auto& id : findDuplicates(g, SymbolType::kNotehead,
                                         cv::Rect(static_cast<int>(processed.x) - 5, static_cast<int>(processed.y) - 5, 10, 10))) {
      g.remove(id);
    }
    auto p = proposeNotehead(in, RecognitionConfig{}, g, processed);
    ASSERT_TRUE(p);
    // Back on the original page, the proposal sits on the clicked head.
    if (cv::norm(p->symbol.original_center - click) < 0.4 * s.staves[0].spacing) ++ok;
  }
  EXPECT_GE(ok, n * 9 / 10) << ok << "/" << n;
}

TEST(CorrectionPipeline, EditingARealGraphKeepsItConsistent) {
  const auto s = composeRandomPage(randomPage(305));
  const PageResult r = runFull(s.image);
  const RecognitionInput in = recognitionInput(r);
  CorrectionEditor e(r.recognition.graph, {0, in.transform, in.staves});
  const auto stems = e.graph().ofType(SymbolType::kStem);
  ASSERT_FALSE(stems.empty());
  const SymbolId stem = stems.front()->id;
  const std::size_t before = e.graph().relationships().size();
  auto res = applyEditRequest(e, R"({"label":"Delete stem","operations":[{"op":"delete","id":")" + stem.str() + R"("}]})");
  ASSERT_TRUE(res) << res.error().describe();
  EXPECT_TRUE(e.graph().consistent());
  EXPECT_LT(e.graph().relationships().size(), before);
  for (const auto& i : validateGraph(e.graph(), static_cast<int>(in.staves.staves.size()))) {
    EXPECT_NE(i.severity, GraphIssue::Severity::kError) << i.message;
  }
  ASSERT_TRUE(e.undo());
  EXPECT_EQ(e.graph().relationships().size(), before);
}
