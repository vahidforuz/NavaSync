// Measures from barlines (step 12) on complete pipeline results: grand
// staves, several systems and pages, inferred boundaries, pickups, staff
// grouping, symbol-to-measure association, exports and manual correction
// (add/move/delete/retype barlines, split/merge measures, pinned symbols,
// undo/redo, persistence and reprocessing).

#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <set>

#include "navasync/correction/correction_json.hpp"
#include "navasync/correction/correction_persistence.hpp"
#include "navasync/correction/manual_symbols.hpp"
#include "navasync/io/json_reader.hpp"
#include "navasync/pipeline/omr_pipeline.hpp"
#include "navasync/recognition/measure/measure.hpp"
#include "recognition_fixture.hpp"

using namespace navasync;
using namespace navasync::test;

namespace {

constexpr int kD = 18;

/// Complete pipeline; synthetic pages are upright (their symmetric layouts
/// can mislead the quarter/half-turn heuristic, which is not tested here).
PageResult runFull(const cv::Mat& image) {
  Page page;
  page.image = image;
  PipelineConfig config;
  config.deskew.detect_orientation = false;
  auto r = OmrPipeline(config).processPage(page);
  if (!r) {
    ADD_FAILURE() << r.error().describe();
    return {};
  }
  return std::move(r).value();
}

struct GrandStaffPage {
  LabeledScore score;
  /// x of the internal barlines (left edges) and of the notes per measure.
  std::vector<int> barlines;
  std::vector<std::vector<int>> notes;  // per measure (both staves)
};

/// Two grand-staff systems (treble + bass): a system barline at the start,
/// internal barlines at `bars`, and (with `final`) a final barline at the
/// end; notes every 3 interlines inside each measure on both staves, except
/// in measures listed in `empty`.
GrandStaffPage grandStaffPage(const std::vector<int>& bars, bool final = true, std::set<int> empty = {},
                              int systems = 2) {
  auto o = pageOptions(kD, 2 * systems);
  o.grand_staff = true;
  o.height += 3 * kD * systems;
  LabeledScoreBuilder b(o);
  GrandStaffPage out;
  for (int x : bars) out.barlines.push_back(x * kD);
  for (int sys = 0; sys < systems; ++sys) {
    const int top = 2 * sys;
    const int left = b.staff(top).left;
    const int end = b.staff(top).right - b.typedBarlineWidth(top, "final") + 1;
    b.typedBarline(top, left, "single", 2);
    b.clef(top, left + kD, "treble");
    b.clef(top + 1, left + kD, "bass");
    for (int x : out.barlines) b.typedBarline(top, x, "single", 2);
    if (final) b.typedBarline(top, end, "final", 2);
    std::vector<int> edges{left + 5 * kD};
    for (int x : out.barlines) edges.push_back(x);
    edges.push_back(final ? end : b.staff(top).right);
    for (std::size_t m = 0; m + 1 < edges.size(); ++m) {
      std::vector<int> xs;
      if (!empty.count(static_cast<int>(m))) {
        for (int x = edges[m] + 2 * kD; x < edges[m + 1] - kD; x += 3 * kD) {
          xs.push_back(x);
          b.note(top, x, 3 + static_cast<int>(xs.size() % 4), "filled", -1);
          b.note(top + 1, x, 5 - static_cast<int>(xs.size() % 3), "filled", 1);
        }
      }
      if (sys == 0) out.notes.push_back(xs);
    }
  }
  out.score = b.finish();
  return out;
}

MeasureStructure measuresOf(const PageResult& r, int first = 1, bool firstPage = true) {
  return buildMeasures(r.recognition.graph, r.staves, r.deskew.transform, r.page_index, first, firstPage);
}

MeasureStructure measuresOf(const CorrectionEditor& e, const PageResult& r) {
  return buildMeasures(e.graph(), r.staves, r.deskew.transform, r.page_index);
}

CorrectionEditor editorOf(const PageResult& r) {
  return CorrectionEditor(r.recognition.graph, CorrectionContext{r.page_index, r.deskew.transform, r.staves});
}

/// The measure containing a point of staff `staff` (by its regions).
const Measure* measureAt(const MeasureStructure& ms, int staff, double x) {
  for (const auto& m : ms.measures) {
    for (const auto& sm : m.staff_measures) {
      if (sm.staff_index == staff && x >= sm.region.x && x < sm.region.x + sm.region.width) return &m;
    }
  }
  return nullptr;
}

/// Noteheads per measure id.
std::map<std::string, int> headsPerMeasure(const MeasureStructure& ms, const SymbolGraph& g) {
  std::map<std::string, int> out;
  for (const auto& a : ms.associations) {
    const auto* s = g.find(a.symbol);
    if (s && s->type == SymbolType::kNotehead && !a.measure_id.empty()) out[a.measure_id]++;
  }
  return out;
}

/// A barline of the first system (staff 0) near x.
const MusicalSymbol* barlineNear(const SymbolGraph& g, double x, double tol = 1.0 * kD) {
  for (const auto* b : g.ofType(SymbolType::kBarline)) {
    if (barlineStaffRange(*b).first == 0 && std::abs(b->center.x - x) <= tol) return b;
  }
  return nullptr;
}

std::string bboxJson(const cv::Rect& r) {
  return R"({"x":)" + std::to_string(r.x) + R"(,"y":)" + std::to_string(r.y) + R"(,"width":)" +
         std::to_string(r.width) + R"(,"height":)" + std::to_string(r.height) + "}";
}

}  // namespace

// --- reconstruction ---------------------------------------------------------------

TEST(MeasureReconstruction, GrandStaffMeasuresAreSharedAndNumberedAcrossSystems) {
  const auto p = grandStaffPage({30, 50});
  const PageResult r = runFull(p.score.image);
  ASSERT_TRUE(r.recognition.performed);
  ASSERT_EQ(r.staves.system_count, 2);
  const auto ms = measuresOf(r);
  ASSERT_EQ(ms.measures.size(), 6u) << recognizedMeasuresToJson(ms);
  for (std::size_t i = 0; i < ms.measures.size(); ++i) {
    const Measure& m = ms.measures[i];
    EXPECT_EQ(m.logical_index, static_cast<int>(i) + 1);
    // One measure for both staves of the grand staff (never numbered twice).
    EXPECT_EQ(m.staves.size(), 2u) << m.id;
    EXPECT_EQ(m.staff_measures.size(), 2u) << m.id;
    EXPECT_EQ(m.status, BoundaryStatus::kResolved) << m.id;
    EXPECT_EQ(m.system_index, static_cast<int>(i / 3));
    EXPECT_FALSE(m.empty) << m.id;
  }
  for (const auto& sm : ms.systems) EXPECT_FALSE(sm.grouping_uncertain);
  // Every notehead of both staves is in the measure of its region.
  const auto heads = headsPerMeasure(ms, r.recognition.graph);
  for (std::size_t m = 0; m < 3; ++m) {
    const auto& id = ms.measures[m].id;
    EXPECT_EQ(heads.count(id) ? heads.at(id) : 0, static_cast<int>(2 * p.notes[m].size())) << id;
  }
  // Stems follow their noteheads; nothing is left unassigned on the staves.
  for (const auto& a : ms.associations) {
    const auto* s = r.recognition.graph.find(a.symbol);
    ASSERT_NE(s, nullptr);
    if (s->type == SymbolType::kStem) {
      EXPECT_EQ(a.method, "notehead") << s->id.str();
    }
    if (s->type == SymbolType::kNotehead) {
      EXPECT_FALSE(a.ambiguous) << s->id.str();
    }
  }
  for (const auto& id : ms.unassigned) {
    const auto* s = r.recognition.graph.find(id);
    EXPECT_TRUE(s == nullptr || s->type == SymbolType::kBarline || s->type == SymbolType::kRepeatDot)
        << id.str();
  }
}

TEST(MeasureReconstruction, NumberingContinuesOnLaterPages) {
  const auto p = grandStaffPage({30, 50});
  const PageResult r = runFull(p.score.image);
  const auto first = measuresOf(r);
  const auto second = measuresOf(r, static_cast<int>(first.measures.size()) + 1, false);
  ASSERT_EQ(second.measures.size(), first.measures.size());
  EXPECT_EQ(second.first_logical_index, 7);
  for (std::size_t i = 0; i < second.measures.size(); ++i) {
    EXPECT_EQ(second.measures[i].logical_index, static_cast<int>(7 + i));
    EXPECT_EQ(second.measures[i].id, first.measures[i].id);  // ids are page-local, stable
  }
}

TEST(MeasureReconstruction, MissingFinalBarlineGivesAnInferredBoundary) {
  const auto p = grandStaffPage({30, 50}, false);
  const PageResult r = runFull(p.score.image);
  const auto ms = measuresOf(r);
  ASSERT_EQ(ms.measures.size(), 6u) << recognizedMeasuresToJson(ms);
  for (int i : {2, 5}) {
    const Measure& m = ms.measures[static_cast<std::size_t>(i)];
    EXPECT_EQ(m.right.source, BoundarySource::kInferred) << m.id;
    EXPECT_EQ(m.status, BoundaryStatus::kInferred) << m.id;
    EXPECT_FALSE(m.warnings.empty()) << m.id;
    // An inferred boundary is never reported as a detected barline.
    EXPECT_TRUE(m.right.barlines.empty()) << m.id;
  }
}

TEST(MeasureReconstruction, PickupAndEmptyMeasuresAreFlaggedNotRemoved) {
  // A short first measure (pickup) and an empty second measure.
  const auto p = grandStaffPage({14, 34, 52}, true, {1});
  const PageResult r = runFull(p.score.image);
  const auto ms = measuresOf(r);
  ASSERT_EQ(ms.measures.size(), 8u) << recognizedMeasuresToJson(ms);
  EXPECT_TRUE(ms.measures[0].possible_pickup);
  for (std::size_t i = 1; i < ms.measures.size(); ++i) EXPECT_FALSE(ms.measures[i].possible_pickup) << i;
  EXPECT_TRUE(ms.measures[1].empty);
  EXPECT_FALSE(ms.measures[2].empty);
  // Only the document's first page can start with a pickup.
  const auto later = measuresOf(r, 9, false);
  EXPECT_FALSE(later.measures[0].possible_pickup);
}

TEST(MeasureReconstruction, DisagreeingStavesKeepTheGroupingUncertain) {
  auto o = pageOptions(kD, 2);
  o.grand_staff = true;
  LabeledScoreBuilder b(o);
  b.typedBarline(0, b.staff(0).left, "single", 2);
  b.clef(0, b.staff(0).left + kD, "treble");
  b.clef(1, b.staff(1).left + kD, "bass");
  // Barlines of the two staves at different positions (not one grand staff).
  for (int x : {22, 40, 58}) b.typedBarline(0, x * kD, "single");
  for (int x : {30, 48}) b.typedBarline(1, x * kD, "single");
  for (int st = 0; st < 2; ++st) {
    for (int x = 8; x < 64; x += 3) {
      bool near = false;
      for (int bx : {22, 30, 40, 48, 58}) near = near || std::abs(x - bx) < 2;
      if (!near) b.note(st, x * kD, 4, "filled", st == 0 ? -1 : 1);
    }
  }
  const auto s = b.finish();
  const PageResult r = runFull(s.image);
  ASSERT_EQ(r.staves.system_count, 1);
  const auto ms = measuresOf(r);
  ASSERT_FALSE(ms.systems.empty());
  EXPECT_TRUE(ms.systems[0].grouping_uncertain) << recognizedMeasuresToJson(ms);
  EXPECT_FALSE(ms.warnings.empty());
  // Measures per staff: none spans both staves.
  for (const auto& m : ms.measures) EXPECT_EQ(m.staves.size(), 1u) << m.id;
}

TEST(MeasureReconstruction, ExportsDescribeBarlinesMeasuresAndAssociations) {
  const auto p = grandStaffPage({30, 50});
  const PageResult r = runFull(p.score.image);
  const auto ms = measuresOf(r);
  auto bars = parseJson(recognizedBarlinesToJson(r.recognition.graph, r.page_index));
  ASSERT_TRUE(bars) << bars.error().describe();
  EXPECT_EQ((*bars)["format"].asString(), "navasync.barlines/1");
  ASSERT_GE((*bars)["barlines"].items().size(), 8u);
  const auto& first = (*bars)["barlines"].items().front();
  for (const char* key : {"id", "type", "status", "staff_ids", "bounds", "original_bounds", "lines", "score",
                          "alternatives", "provenance", "verified", "warnings"}) {
    EXPECT_TRUE(first.has(key)) << key;
  }
  auto meas = parseJson(recognizedMeasuresToJson(ms));
  ASSERT_TRUE(meas);
  EXPECT_EQ((*meas)["format"].asString(), "navasync.measures/1");
  EXPECT_EQ((*meas)["measures"].items().size(), 6u);
  const auto& m0 = (*meas)["measures"].items().front();
  for (const char* key : {"id", "logical_index", "displayed_number", "system_id", "staff_ids", "left_boundary",
                          "right_boundary", "regions", "boundary_status", "notehead_ids", "rhythm_complete"}) {
    EXPECT_TRUE(m0.has(key)) << key;
  }
  EXPECT_TRUE(m0["rhythm_complete"].isNull());  // no rhythmic validation in this step
  auto assoc = parseJson(symbolMeasureAssociationsToJson(ms));
  ASSERT_TRUE(assoc);
  EXPECT_EQ((*assoc)["format"].asString(), "navasync.symbol_measures/1");
  auto report = parseJson(barlineReportToJson(r.recognition.graph, &r.recognition.barlines, ms, 1.0));
  ASSERT_TRUE(report);
  EXPECT_EQ((*report)["format"].asString(), "navasync.barline_report/1");
  // Overlays draw something.
  OverlayBackground bg;
  bg.image = r.deskew.gray.empty() ? r.deskew.binary : r.deskew.gray;
  bg.is_binary = r.deskew.gray.empty();
  const auto barOverlay = drawBarlineOverlay(bg, r.recognition);
  ASSERT_TRUE(barOverlay);
  EXPECT_FALSE(barOverlay->empty());
  const auto measureOverlay = drawMeasureOverlay(bg, r.recognition.graph, ms, r.recognition.interline);
  ASSERT_TRUE(measureOverlay);
  EXPECT_FALSE(measureOverlay->empty());
}

// --- correction -----------------------------------------------------------------

TEST(BarlineCorrection, AddingAndDeletingBarlinesSplitsAndMergesMeasures) {
  const auto p = grandStaffPage({30, 50});
  const PageResult r = runFull(p.score.image);
  CorrectionEditor e = editorOf(r);
  const auto before = measuresOf(e, r);
  ASSERT_EQ(before.measures.size(), 6u);
  const auto heads = headsPerMeasure(before, e.graph());

  // Add a system barline in the middle of measure 2 (x = 40 d) over both
  // staves of system 1.
  const Staff& s0 = r.staves.staves[0];
  const Staff& s1 = r.staves.staves[1];
  const int x = 40 * kD + kD / 2;
  const cv::Rect box(x, static_cast<int>(s0.yForStep(0, x)), 3,
                     static_cast<int>(s1.yForStep(8, x) - s0.yForStep(0, x)) + 1);
  auto add = applyEditRequest(e, R"({"label":"Add barline","operations":[{"op":"add","type":"barline",)"
                                 R"("subtype":"single","bounds":)" + bboxJson(box) + "}]}");
  ASSERT_TRUE(add) << add.error().describe();
  ASSERT_EQ(add->added.size(), 1u);
  const MusicalSymbol* added = e.graph().find(add->added[0]);
  ASSERT_NE(added, nullptr);
  EXPECT_EQ(barlineStaffRange(*added), (std::pair<int, int>{0, 1}));  // staves from its box
  EXPECT_EQ(added->origin, SymbolOrigin::kManual);
  const auto split = measuresOf(e, r);
  ASSERT_EQ(split.measures.size(), 7u);
  // The notes of the old measure 2 are now in measures 2 and 3.
  const auto headsSplit = headsPerMeasure(split, e.graph());
  EXPECT_EQ(headsSplit.at(split.measures[1].id) + headsSplit.at(split.measures[2].id),
            heads.at(before.measures[1].id));
  EXPECT_EQ(split.measures[3].logical_index, 4);  // numbering shifts

  // One undo restores the measures; redo splits again.
  ASSERT_TRUE(e.undo());
  EXPECT_EQ(measuresOf(e, r).measures.size(), 6u);
  ASSERT_TRUE(e.redo());
  EXPECT_EQ(measuresOf(e, r).measures.size(), 7u);

  // Deleting a detected barline merges its two measures.
  const MusicalSymbol* bar = barlineNear(e.graph(), 30 * kD);
  ASSERT_NE(bar, nullptr);
  auto del = applyEditRequest(e, R"({"operations":[{"op":"delete","id":")" + bar->id.str() + R"("}]})");
  ASSERT_TRUE(del) << del.error().describe();
  const auto merged = measuresOf(e, r);
  EXPECT_EQ(merged.measures.size(), 6u);
  EXPECT_EQ(headsPerMeasure(merged, e.graph()).at(merged.measures[0].id),
            heads.at(before.measures[0].id) + headsSplit.at(split.measures[1].id));
}

TEST(BarlineCorrection, MovingRetypingAndPinningSymbols) {
  const auto p = grandStaffPage({30, 50});
  const PageResult r = runFull(p.score.image);
  CorrectionEditor e = editorOf(r);
  // (Symbol pointers do not survive a commit: keep ids.)
  const MusicalSymbol* found = barlineNear(e.graph(), 30 * kD);
  ASSERT_NE(found, nullptr);
  const SymbolId barId = found->id;
  const cv::Rect barBox = found->bounds;
  const auto before = measuresOf(e, r);
  const Measure* m1 = measureAt(before, 0, 20 * kD);
  ASSERT_NE(m1, nullptr);

  // Move the barline 5 interlines to the left: the notes it passes move to
  // the next measure; the measure ids stay (they follow the barline id).
  cv::Rect moved = barBox;
  moved.x -= 5 * kD;
  auto mv = applyEditRequest(e, R"({"operations":[{"op":"update","id":")" + barId.str() +
                                    R"(","bounds":)" + bboxJson(moved) + "}]}");
  ASSERT_TRUE(mv) << mv.error().describe();
  const auto after = measuresOf(e, r);
  ASSERT_EQ(after.measures.size(), before.measures.size());
  const auto hb = headsPerMeasure(before, e.graph()), ha = headsPerMeasure(after, e.graph());
  EXPECT_LT(ha.at(after.measures[0].id), hb.at(before.measures[0].id));
  EXPECT_EQ(after.measures[1].id, before.measures[1].id);

  // Retype it as an end repeat: no repeat dots → a warning, never refused.
  auto rt = applyEditRequest(e, R"({"operations":[{"op":"update","id":")" + barId.str() +
                                    R"(","subtype":"end_repeat"}]})");
  ASSERT_TRUE(rt) << rt.error().describe();
  bool warned = false;
  for (const auto& w : rt->warnings) warned = warned || w.code == "repeat_barline_without_dots";
  EXPECT_TRUE(warned);
  const MusicalSymbol* retyped = e.graph().find(barId);
  ASSERT_NE(retyped, nullptr);
  EXPECT_EQ(retyped->subtype, "end_repeat");
  EXPECT_TRUE(retyped->user_edited);
  // Its lines follow the new type (thin + heavy).
  const auto lines = barlineLines(*retyped);
  ASSERT_EQ(lines.size(), 2u);
  EXPECT_TRUE(!lines[0].heavy && lines[1].heavy);

  // Pin a notehead of measure 1 to measure 2 (manual association).
  const auto now = measuresOf(e, r);
  SymbolId head;
  for (const auto* h : e.graph().ofType(SymbolType::kNotehead)) {
    if (h->staff_index == 0 && h->center.x < 15 * kD) head = h->id;
  }
  ASSERT_TRUE(head.valid());
  const double anchor = measureAnchor(now.measures[1]);
  auto pin = applyEditRequest(e, R"({"operations":[{"op":"update","id":")" + head.str() +
                                     R"(","attributes":{"measure_anchor":)" + std::to_string(anchor) + "}}]}");
  ASSERT_TRUE(pin) << pin.error().describe();
  const auto pinned = measuresOf(e, r);
  const auto* a = pinned.associationOf(head);
  ASSERT_NE(a, nullptr);
  EXPECT_EQ(a->method, "manual");
  EXPECT_EQ(a->measure_id, pinned.measures[1].id);
  // Its stem follows the notehead.
  for (const auto& rel : e.graph().relationshipsOf(head)) {
    if (rel.kind != RelationshipKind::kNoteheadStem) continue;
    const auto* sa = pinned.associationOf(rel.to);
    ASSERT_NE(sa, nullptr);
    EXPECT_EQ(sa->measure_id, pinned.measures[1].id);
  }
  // Unpinning (attribute set to null) returns it to its position.
  ASSERT_TRUE(applyEditRequest(e, R"({"operations":[{"op":"update","id":")" + head.str() +
                                      R"(","attributes":{"measure_anchor":null}}]})"));
  EXPECT_FALSE(hasSymbolAttribute(*e.graph().find(head), "measure_anchor"));
  const auto unpinned = measuresOf(e, r);
  EXPECT_EQ(unpinned.associationOf(head)->measure_id, unpinned.measures[0].id);
}

TEST(BarlineCorrection, CorrectionsSurviveReprocessing) {
  const auto p = grandStaffPage({30, 50});
  const PageResult r = runFull(p.score.image);
  CorrectionEditor e = editorOf(r);
  const MusicalSymbol* bar = barlineNear(e.graph(), 50 * kD);
  ASSERT_NE(bar, nullptr);
  const SymbolId deleted = bar->id;
  const double deletedX = bar->center.x;
  ASSERT_TRUE(applyEditRequest(e, R"({"operations":[{"op":"delete","id":")" + deleted.str() + R"("}]})"));
  const Staff& s0 = r.staves.staves[0];
  const Staff& s1 = r.staves.staves[1];
  const int x = 40 * kD;
  const cv::Rect box(x, static_cast<int>(s0.yForStep(0, x)), 3,
                     static_cast<int>(s1.yForStep(8, x) - s0.yForStep(0, x)) + 1);
  ASSERT_TRUE(applyEditRequest(e, R"({"operations":[{"op":"add","type":"barline","subtype":"double","bounds":)" +
                                      bboxJson(box) + "}]}"));
  // Retype the detected barline at 30 d; pin a notehead of the first
  // measure to the last one.
  const MusicalSymbol* kept = barlineNear(e.graph(), 30 * kD);
  ASSERT_NE(kept, nullptr);
  const double keptX = kept->center.x;
  ASSERT_TRUE(applyEditRequest(e, R"({"operations":[{"op":"update","id":")" + kept->id.str() +
                                      R"(","subtype":"final"}]})"));
  SymbolId head;
  for (const auto* h : e.graph().ofType(SymbolType::kNotehead)) {
    if (h->staff_index == 0 && h->center.x < 20 * kD) head = h->id;
  }
  ASSERT_TRUE(head.valid());
  const double headX = e.graph().find(head)->center.x;
  const double anchor = 55 * kD;
  ASSERT_TRUE(applyEditRequest(e, R"({"operations":[{"op":"update","id":")" + head.str() +
                                      R"(","attributes":{"measure_anchor":)" + std::to_string(anchor) + "}}]}"));
  const auto expected = measuresOf(e, r);

  // Save, reprocess the page, restore.
  auto set = parseCorrectionSet(correctionSetToJson(exportCorrections(e)));
  ASSERT_TRUE(set) << set.error().describe();
  const PageResult again = runFull(p.score.image);
  CorrectionEditor fresh = editorOf(again);
  const auto summary = reconcileCorrections(fresh, *set);
  EXPECT_GE(summary.rejected, 1);
  EXPECT_GE(summary.added, 1);
  // The deleted detection does not come back; the added barline is there.
  EXPECT_EQ(barlineNear(fresh.graph(), deletedX, 0.5 * kD), nullptr);
  const MusicalSymbol* restored = barlineNear(fresh.graph(), x + 1, 0.5 * kD);
  ASSERT_NE(restored, nullptr);
  EXPECT_EQ(restored->subtype, "double");
  const auto ms = measuresOf(fresh, again);
  ASSERT_EQ(ms.measures.size(), expected.measures.size());
  for (std::size_t i = 0; i < ms.measures.size(); ++i) {
    EXPECT_NEAR(ms.measures[i].left.center(), expected.measures[i].left.center(), 2.0) << i;
  }
  // The type change and the pin are kept.
  const MusicalSymbol* retyped = barlineNear(fresh.graph(), keptX, 0.5 * kD);
  ASSERT_NE(retyped, nullptr);
  EXPECT_EQ(retyped->subtype, "final");
  const MusicalSymbol* pinnedHead = nullptr;
  for (const auto* h : fresh.graph().ofType(SymbolType::kNotehead)) {
    if (h->staff_index == 0 && std::abs(h->center.x - headX) < 1.0) pinnedHead = h;
  }
  ASSERT_NE(pinnedHead, nullptr);
  EXPECT_NEAR(pinnedHead->attribute("measure_anchor", -1), anchor, 1e-6);
  const auto* a = ms.associationOf(pinnedHead->id);
  ASSERT_NE(a, nullptr);
  EXPECT_EQ(a->method, "manual");
  const auto* before = expected.associationOf(head);
  ASSERT_NE(before, nullptr);
  EXPECT_EQ(a->logical_index, before->logical_index);
  EXPECT_GT(a->logical_index, 1);
}

TEST(BarlineCorrection, AssistedAdditionFindsTypeStavesAndDots) {
  // A start repeat and an end repeat over a grand staff, then the user
  // clicks where they are (after removing them from the graph).
  auto o = pageOptions(kD, 2);
  o.grand_staff = true;
  LabeledScoreBuilder b(o);
  b.typedBarline(0, b.staff(0).left, "single", 2);
  b.clef(0, b.staff(0).left + kD, "treble");
  b.clef(1, b.staff(1).left + kD, "bass");
  b.typedBarline(0, 24 * kD, "start_repeat", 2);
  b.typedBarline(0, 48 * kD, "end_repeat", 2);
  for (int st = 0; st < 2; ++st) {
    for (int x : {10, 14, 18, 30, 34, 38, 42, 54, 58, 62}) b.note(st, x * kD, 4, "filled", st ? 1 : -1);
  }
  b.note(0, 36 * kD, -1, "filled", -1);  // a stem reaching above the staff
  const auto s = b.finish();
  const PageResult r = runFull(s.image);
  const RecognitionInput in = recognitionInput(r);
  SymbolGraph g = r.recognition.graph;
  // (Collect ids first: removing invalidates the symbol pointers.)
  std::vector<SymbolId> drop;
  for (const auto* dot : g.ofType(SymbolType::kRepeatDot)) drop.push_back(dot->id);
  for (const auto* bl : g.ofType(SymbolType::kBarline)) {
    if (bl->center.x > 10 * kD) drop.push_back(bl->id);
  }
  for (const auto& id : drop) g.remove(id);
  ASSERT_EQ(g.count(SymbolType::kRepeatDot), 0u);
  for (const auto& [x, type] : std::vector<std::pair<int, std::string>>{{24, "start_repeat"}, {48, "end_repeat"}}) {
    const double cx = x * kD + b.typedBarlineWidth(0, type) / 2.0;
    auto prop = proposeBarline(in, RecognitionConfig{}, g, Point(cx, r.staves.staves[0].yForStep(4, cx)),
                               Point(cx, r.staves.staves[0].yForStep(4, cx)));
    ASSERT_TRUE(prop) << prop.error().describe();
    EXPECT_EQ(prop->method, "detector") << prop->message;
    EXPECT_EQ(prop->symbol.subtype, type) << prop->message;
    EXPECT_EQ(barlineStaffRange(prop->symbol), (std::pair<int, int>{0, 1}));
    EXPECT_EQ(prop->extras.size(), 4u);  // two dots per staff
    EXPECT_TRUE(prop->duplicates.empty());
    EXPECT_FALSE(prop->symbol.id.valid());
    // The proposal document lists the dots.
    EXPECT_NE(proposalToJson(*prop).find("\"extra_symbols\""), std::string::npos);
  }
  // A click on a stem: no barline detection there.
  const MusicalSymbol* stem = nullptr;
  for (const auto* st : g.ofType(SymbolType::kStem)) {
    if (std::abs(st->center.x - 36 * kD) < 2 * kD && st->staff_index == 0) stem = st;
  }
  ASSERT_NE(stem, nullptr);
  auto onStem = proposeBarline(in, RecognitionConfig{}, g, stem->center, stem->center);
  ASSERT_TRUE(onStem) << onStem.error().describe();
  EXPECT_NE(onStem->method, "detector") << onStem->message;
  // Outside the page: an error, nothing thrown.
  EXPECT_FALSE(proposeBarline(in, RecognitionConfig{}, g, Point(-5, 10), Point(-5, 10)));
}
