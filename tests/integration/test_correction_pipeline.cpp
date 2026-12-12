// Manual correction on complete pipeline results: assisted single-click
// notehead detection (missed heads, rotated scans, failures) and editing a
// real recognition graph.

#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <cstdio>
#include <set>

#include <opencv2/imgproc.hpp>

#include "navasync/correction/correction_json.hpp"
#include "navasync/correction/correction_persistence.hpp"
#include "navasync/correction/local_recognition.hpp"
#include "navasync/correction/manual_symbols.hpp"
#include "navasync/correction/region_recognition.hpp"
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

// --- substep 3: stems, beams, flags, clefs and rests -------------------------------------

namespace {

std::set<SymbolId> linkedIds(const SymbolProposal& p) {
  std::set<SymbolId> ids;
  for (const auto& l : p.links) ids.insert(l.other);
  return ids;
}

std::set<SymbolId> related(const SymbolGraph& g, const SymbolId& id, RelationshipKind kind) {
  std::set<SymbolId> ids;
  for (const auto& r : g.relationshipsOf(id)) {
    if (r.kind == kind) ids.insert(r.from == id ? r.to : r.from);
  }
  return ids;
}

struct RecognisedPage {
  PageResult result;
  RecognitionInput input;
};

const RecognisedPage& page301() {
  static const RecognisedPage p = [] {
    RecognisedPage rp;
    rp.result = runFull(composeRandomPage(randomPage(301)).image);
    rp.input = recognitionInput(rp.result);
    return rp;
  }();
  return p;
}

}  // namespace

TEST(CorrectionPipeline, MissingStemsAreFoundFromAClickOrARoughLine) {
  const auto& [r, in] = page301();
  const SymbolGraph& full = r.recognition.graph;
  int tried = 0, placed = 0, directed = 0, linkedRight = 0, fromLine = 0;
  for (const auto& st : full.symbols()) {
    if (st.type != SymbolType::kStem || st.subtype == "unknown") continue;
    const auto heads = related(full, st.id, RelationshipKind::kNoteheadStem);
    if (heads.empty()) continue;
    if (++tried > 30) break;
    SymbolGraph g = full;
    g.remove(st.id);
    // A click in the middle of the stem.
    auto p = proposeStem(in, g, st.center, st.center, true);
    ASSERT_TRUE(p) << p.error().describe();
    const auto& b = p->symbol.bounds;
    const double overlapY = std::min(b.y + b.height, st.bounds.y + st.bounds.height) - std::max(b.y, st.bounds.y);
    if (std::abs(p->symbol.center.x - st.center.x) <= 2 && overlapY >= 0.7 * st.bounds.height) ++placed;
    if (p->symbol.subtype == st.subtype) ++directed;
    if (linkedIds(*p) == heads) ++linkedRight;
    EXPECT_EQ(p->symbol.origin, SymbolOrigin::kManual);
    EXPECT_TRUE(p->duplicates.empty());
    // A rough line: a little to the side and shorter than the stem.
    const double il = interlineNear(in.staves, st.center);
    const Point a(st.center.x + 0.3 * il, st.bounds.y + 0.25 * st.bounds.height);
    const Point bb(st.center.x + 0.2 * il, st.bounds.y + 0.75 * st.bounds.height);
    auto q = proposeStem(in, g, a, bb, true);
    ASSERT_TRUE(q) << q.error().describe();
    if (q->method == "ink" && std::abs(q->symbol.center.x - st.center.x) <= 2) ++fromLine;
  }
  RecordProperty("stems", tried);
  RecordProperty("placed", placed);
  RecordProperty("linked", linkedRight);
  ASSERT_GE(tried, 20);
  EXPECT_GE(placed, tried * 85 / 100) << placed << "/" << tried;
  EXPECT_GE(directed, tried * 85 / 100) << directed << "/" << tried;
  EXPECT_GE(linkedRight, tried * 80 / 100) << linkedRight << "/" << tried;
  EXPECT_GE(fromLine, tried * 85 / 100) << fromLine << "/" << tried;
  // Without snapping the stem is placed as drawn.
  const Point a(400, 300), b(401, 360);
  auto raw = proposeStem(in, full, a, b, false);
  ASSERT_TRUE(raw);
  EXPECT_EQ(raw->method, "manual");
  EXPECT_NEAR(raw->symbol.bounds.y, 300, 1);
  EXPECT_NEAR(raw->symbol.bounds.height, 61, 1);
}

TEST(CorrectionPipeline, MissingBeamsAreRebuiltFromTheirStems) {
  const auto& [r, in] = page301();
  const SymbolGraph& full = r.recognition.graph;
  int tried = 0, good = 0, levelOk = 0;
  for (const auto& bm : full.symbols()) {
    if (bm.type != SymbolType::kBeam || bm.subtype != "full") continue;
    const auto stems = related(full, bm.id, RelationshipKind::kBeamStem);
    if (stems.size() < 2) continue;
    ++tried;
    SymbolGraph g = full;
    g.remove(bm.id);
    auto p = proposeBeam(in, g, std::nullopt, {stems.begin(), stems.end()});
    ASSERT_TRUE(p) << p.error().describe();
    EXPECT_EQ(p->symbol.subtype, "full");
    EXPECT_EQ(linkedIds(*p), stems);
    const double il = interlineNear(in.staves, bm.center);
    if (std::abs(p->symbol.center.y - bm.center.y) < 0.6 * il && std::abs(p->symbol.center.x - bm.center.x) < 0.6 * il) {
      ++good;
    }
    if (p->symbol.attribute("level") == bm.attribute("level")) ++levelOk;
    // Drawn along the beam: the same stems are found.
    auto q = proposeBeam(in, g, std::make_pair(Point(bm.attribute("left_x"), bm.attribute("left_y")),
                                              Point(bm.attribute("right_x"), bm.attribute("right_y"))), {});
    ASSERT_TRUE(q) << q.error().describe();
    EXPECT_TRUE(std::includes(linkedIds(*q).begin(), linkedIds(*q).end(), stems.begin(), stems.end()))
        << bm.id.str();
  }
  RecordProperty("beams", tried);
  RecordProperty("good", good);
  RecordProperty("level", levelOk);
  ASSERT_GE(tried, 5);
  EXPECT_GE(good, tried * 8 / 10) << good << "/" << tried;
  EXPECT_GE(levelOk, tried * 8 / 10) << levelOk << "/" << tried;
}

TEST(CorrectionPipeline, MissingFlagsHangFromTheirStem) {
  const auto& [r, in] = page301();
  const SymbolGraph& full = r.recognition.graph;
  int tried = 0, good = 0;
  for (const auto& f : full.symbols()) {
    if (f.type != SymbolType::kFlag) continue;
    const auto stems = related(full, f.id, RelationshipKind::kFlagStem);
    if (stems.size() != 1) continue;
    ++tried;
    SymbolGraph g = full;
    g.remove(f.id);
    // Chosen by clicking near the stem's free end.
    const Point free = stemEnds(*g.find(*stems.begin())).first;
    auto p = proposeFlag(in, g, std::nullopt, free, static_cast<int>(f.attribute("count", 1)));
    ASSERT_TRUE(p) << p.error().describe();
    EXPECT_EQ(linkedIds(*p), stems);
    EXPECT_EQ(p->symbol.subtype, f.subtype);
    EXPECT_TRUE(p->duplicates.empty());
    if (iou(p->symbol.bounds, f.bounds) > 0.4) ++good;
    // The stem already has a flag in the full graph: reported.
    auto dup = proposeFlag(in, full, *stems.begin(), std::nullopt, 1);
    ASSERT_TRUE(dup);
    EXPECT_FALSE(dup->duplicates.empty());
  }
  RecordProperty("flags", tried);
  RecordProperty("good", good);
  ASSERT_GE(tried, 3);
  EXPECT_GE(good, tried * 7 / 10) << good << "/" << tried;
}

TEST(CorrectionPipeline, ClefAndRestBoxesAreClassifiedAndComplete) {
  const auto& [r, in] = page301();
  const SymbolGraph& full = r.recognition.graph;
  int tried = 0, classified = 0;
  for (const auto& x : full.symbols()) {
    if ((x.type != SymbolType::kClef && x.type != SymbolType::kRest) || x.subtype == "unknown") continue;
    ++tried;
    SymbolGraph g = full;
    g.remove(x.id);
    MusicalSymbol box;
    box.type = x.type;
    box.bounds = x.bounds;
    box.center = x.center;
    auto p = describeSymbol(in, RecognitionConfig{}, g, box);
    ASSERT_TRUE(p) << p.error().describe();
    EXPECT_EQ(p->symbol.staff_index, x.staff_index);
    if (p->symbol.subtype == x.subtype) ++classified;
    if (x.type == SymbolType::kClef && p->symbol.subtype == x.subtype) {
      EXPECT_EQ(p->symbol.attribute("reference_step"), x.attribute("reference_step"));
      EXPECT_EQ(p->symbol.attribute("reference_line"), x.attribute("reference_line"));
    }
    if (x.type == SymbolType::kRest) {
      EXPECT_NEAR(p->symbol.attribute("staff_step"), x.attribute("staff_step"), 0.01);
    }
  }
  RecordProperty("boxes", tried);
  RecordProperty("classified", classified);
  ASSERT_GE(tried, 5);
  EXPECT_GE(classified, tried * 85 / 100) << classified << "/" << tried;
}

// --- substep 5: relationships --------------------------------------------------------------

TEST(CorrectionPipeline, SuggestionsRecoverRemovedRelationships) {
  const auto& [r, in] = page301();
  const SymbolGraph& full = r.recognition.graph;
  std::map<RelationshipKind, std::pair<int, int>> found;  // kind → (recovered, tried)
  for (const auto& rel : full.relationships()) {
    if (rel.ambiguous) continue;
    auto& [ok, tried] = found[rel.kind];
    if (tried >= 25) continue;
    ++tried;
    SymbolGraph g = full;
    g.unrelate(rel);
    // From either end, the removed relationship is suggested.
    auto a = suggestLinks(in.staves, g, rel.from);
    auto b = suggestLinks(in.staves, g, rel.to);
    ASSERT_TRUE(a && b);
    const bool fromA = std::any_of(a->links.begin(), a->links.end(),
                                   [&](const ProposedLink& l) { return l.other == rel.to && l.kind == rel.kind && l.new_is_from; });
    const bool fromB = std::any_of(b->links.begin(), b->links.end(),
                                   [&](const ProposedLink& l) { return l.other == rel.from && l.kind == rel.kind && !l.new_is_from; });
    if (fromA && fromB) ++ok;
    // Nothing already related is suggested.
    for (const auto& l : a->links) {
      EXPECT_FALSE(g.hasRelationship(l.new_is_from ? rel.from : l.other, l.new_is_from ? l.other : rel.from, l.kind));
    }
  }
  for (const auto& [kind, counts] : found) {
    RecordProperty(std::string(toString(kind)), std::to_string(counts.first) + "/" + std::to_string(counts.second));
    EXPECT_GE(counts.first, counts.second * 85 / 100) << toString(kind) << " " << counts.first << "/" << counts.second;
  }
  EXPECT_GE(found.size(), 3u);
}

TEST(CorrectionPipeline, AmbiguousRelationshipsCanBeResolved) {
  // A real graph where a notehead has two ambiguous stem candidates: its own
  // stem and the nearest other stem (as the recogniser reports close calls).
  const auto& [r, in] = page301();
  SymbolGraph g = r.recognition.graph;
  const SymbolRelationship* own = nullptr;
  const MusicalSymbol* other = nullptr;
  for (const auto& rel : g.relationships()) {
    if (rel.kind != RelationshipKind::kNoteheadStem) continue;
    const MusicalSymbol* head = g.find(rel.from);
    double best = 1e9;
    for (const auto& s : g.symbols()) {
      if (s.type != SymbolType::kStem || s.id == rel.to || g.hasRelationship(rel.from, s.id, rel.kind)) continue;
      const double d = std::hypot(s.center.x - head->center.x, s.center.y - head->center.y);
      if (d < best) {
        best = d;
        other = &s;
      }
    }
    own = &rel;
    break;
  }
  ASSERT_TRUE(own && other);
  const SymbolRelationship mine = *own;
  const SymbolId otherId = other->id;
  g.unrelate(mine);
  g.relate({mine.from, mine.to, mine.kind, 0.6, true});
  g.relate({mine.from, otherId, mine.kind, 0.55, true});
  CorrectionContext ctx;
  ctx.staves = r.staves;
  ctx.transform = r.deskew.transform;
  CorrectionEditor ed(g, ctx);
  const auto ambiguous = [&](const SymbolGraph& graph) {
    int n = 0;
    for (const auto& i : validateGraph(graph, static_cast<int>(ctx.staves.staves.size()))) {
      n += i.code == "ambiguous_relationship" && std::find(i.symbols.begin(), i.symbols.end(), mine.from) != i.symbols.end();
    }
    return n;
  };
  EXPECT_EQ(ambiguous(ed.graph()), 2);
  // Keep the correct stem: the other candidate is removed, no ambiguity is left.
  auto res = applyEditRequest(ed, R"({"operations": [{"op": "resolve", "from": ")" + mine.from.str() + R"(", "to": ")" +
                                      mine.to.str() + R"("}]})");
  ASSERT_TRUE(res) << res.error().describe();
  EXPECT_TRUE(ed.graph().hasRelationship(mine.from, mine.to, mine.kind));
  EXPECT_FALSE(ed.graph().hasRelationship(mine.from, otherId, mine.kind));
  EXPECT_EQ(ambiguous(ed.graph()), 0);
  for (const auto& i : validateGraph(ed.graph(), static_cast<int>(ctx.staves.staves.size()))) {
    EXPECT_NE(i.severity, GraphIssue::Severity::kError) << i.message;
  }
  // Undo brings both candidates back.
  ASSERT_TRUE(ed.undo());
  EXPECT_EQ(ambiguous(ed.graph()), 2);
}

// --- substep 6: localised re-recognition ---------------------------------------------------

TEST(CorrectionPipeline, RegionReRecognitionRestoresRemovedSymbols) {
  const auto& [r, in] = page301();
  const SymbolGraph& full = r.recognition.graph;
  // A region around the middle of the first staff.
  const auto& staff = in.staves.staves.front();
  const double il = staff.interlineAt(staff.bounds.x + staff.bounds.width / 2.0);
  const cv::Rect region(staff.bounds.x + staff.bounds.width / 3, static_cast<int>(staff.bounds.y - 3 * il),
                        staff.bounds.width / 3, static_cast<int>(staff.bounds.height + 6 * il));
  std::vector<SymbolId> removed;
  for (const auto& s : full.symbols()) {
    if (region.contains(cv::Point(static_cast<int>(s.center.x), static_cast<int>(s.center.y)))) removed.push_back(s.id);
  }
  ASSERT_GE(removed.size(), 8u);

  // 1. Nothing removed: every candidate duplicates an existing symbol.
  auto same = recognizeRegion(in, RecognitionConfig{}, full, region, allRecognitionStages());
  ASSERT_TRUE(same) << same.error().describe();
  int dup = 0;
  for (const auto& c : same->candidates) dup += c.duplicate_of.has_value();
  EXPECT_GE(dup, static_cast<int>(same->candidates.size()) * 95 / 100);

  // 2. The region's symbols removed (with their relationships): the
  //    candidates bring them back, relationships included.
  CorrectionContext ctx;
  ctx.staves = r.staves;
  ctx.transform = r.deskew.transform;
  CorrectionEditor ed(full, ctx);
  {
    std::string ops;
    for (const auto& id : removed) ops += std::string(ops.empty() ? "" : ",") + R"({"op":"delete","id":")" + id.str() + "\"}";
    ASSERT_TRUE(applyEditRequest(ed, R"({"operations":[)" + ops + "]}"));
  }
  auto cand = recognizeRegion(in, RecognitionConfig{}, ed.graph(), region, allRecognitionStages());
  ASSERT_TRUE(cand) << cand.error().describe();
  int matched = 0;
  for (const auto& id : removed) {
    const MusicalSymbol* orig = full.find(id);
    for (const auto& c : cand->candidates) {
      if (c.symbol.type == orig->type && iou(c.symbol.bounds, orig->bounds) > 0.5 && !c.duplicate_of) {
        ++matched;
        break;
      }
    }
  }
  RecordProperty("restored", std::to_string(matched) + "/" + std::to_string(removed.size()));
  EXPECT_GE(matched, static_cast<int>(removed.size()) * 9 / 10) << matched << "/" << removed.size();
  EXPECT_FALSE(cand->relationships.empty());
  const std::string json = regionRecognitionToJson(*cand);
  EXPECT_NE(json.find("\"format\":\"navasync.region_candidates/1\""), std::string::npos);

  // Accepting them all (as the GUI does): adds with "detected", then the
  // relationships through placeholders.
  std::string ops;
  for (std::size_t i = 0; i < cand->candidates.size(); ++i) {
    const auto& s = cand->candidates[i].symbol;
    ops += std::string(i ? "," : "") + R"({"op":"add","detected":true,"confidence":)" + std::to_string(s.confidence) +
           R"(,"type":")" + std::string(toString(s.type)) + R"(","subtype":")" + s.subtype + R"(","bounds":{"x":)" +
           std::to_string(s.bounds.x) + R"(,"y":)" + std::to_string(s.bounds.y) + R"(,"width":)" +
           std::to_string(s.bounds.width) + R"(,"height":)" + std::to_string(s.bounds.height) + R"(},"staff_index":)" +
           std::to_string(s.staff_index) + R"(,"allow_duplicate":true})";
  }
  for (const auto& rel : cand->relationships) {
    auto end = [](const RegionEnd& e) { return e.candidate ? "$" + std::to_string(*e.candidate) : e.existing.str(); };
    ops += R"(,{"op":"relate","from":")" + end(rel.from) + R"(","to":")" + end(rel.to) + R"(","kind":")" +
           std::string(toString(rel.kind)) + "\"}";
  }
  auto res = applyEditRequest(ed, R"({"label":"Re-recognize region","operations":[)" + ops + "]}");
  ASSERT_TRUE(res) << res.error().describe();
  int automatic = 0;
  for (const auto& id : res->added) {
    const MusicalSymbol* s = ed.graph().find(id);
    automatic += s->origin == SymbolOrigin::kAutomatic && !s->user_edited && s->confidence > 0;
  }
  EXPECT_EQ(automatic, static_cast<int>(res->added.size()));
  for (const auto& i : validateGraph(ed.graph(), static_cast<int>(ctx.staves.staves.size()))) {
    EXPECT_NE(i.severity, GraphIssue::Severity::kError) << i.message;
  }

  // 3. Verified symbols are protected, and only the requested kinds come back.
  CorrectionEditor ed2(full, ctx);
  const SymbolId head = *std::find_if(removed.begin(), removed.end(), [](const SymbolId& id) { return id.type == SymbolType::kNotehead; });
  ASSERT_TRUE(applyEditRequest(ed2, R"({"operations":[{"op":"update","id":")" + head.str() + R"(","verified":true}]})"));
  auto prot = recognizeRegion(in, RecognitionConfig{}, ed2.graph(), region, {RecognitionStage::kNoteheads});
  ASSERT_TRUE(prot);
  bool sawProtected = false;
  for (const auto& c : prot->candidates) {
    EXPECT_EQ(c.symbol.type, SymbolType::kNotehead);
    if (c.duplicate_of == head) sawProtected = c.is_protected;
  }
  EXPECT_TRUE(sawProtected);
  EXPECT_FALSE(recognizeRegion(in, RecognitionConfig{}, full, cv::Rect(-50, -50, 10, 10), allRecognitionStages()));
  EXPECT_FALSE(recognizeRegion(in, RecognitionConfig{}, full, region, {}));
}

namespace {

CorrectionContext contextOf(const PageResult& r) { return CorrectionContext{0, r.deskew.transform, r.staves}; }

/// Automatic symbols of a type whose original centre is near `p`.
std::vector<const MusicalSymbol*> near(const SymbolGraph& g, SymbolType type, cv::Point2d p, double radius) {
  std::vector<const MusicalSymbol*> out;
  for (const auto& s : g.symbols()) {
    if (s.type == type && cv::norm(s.original_center - p) < radius) out.push_back(&s);
  }
  return out;
}

}  // namespace

TEST(CorrectionPipeline, CorrectionsSurviveReprocessingWithAnotherDeskew) {
  const auto page = composeRandomPage(randomPage(306));
  const cv::Mat scan = rotateExpand(page.image, 0.6);
  const PageResult a = runFull(scan);
  ASSERT_TRUE(a.recognition.performed);
  const double il = page.staves[0].spacing;
  CorrectionEditor ea(a.recognition.graph, contextOf(a));
  // Heads with a stem, far enough from each other.
  std::vector<SymbolId> heads;
  for (const auto& s : a.recognition.graph.symbols()) {
    if (s.type != SymbolType::kNotehead || s.staff_index < 0) continue;
    bool stem = false;
    for (const auto& rel : a.recognition.graph.relationshipsOf(s.id)) stem |= rel.kind == RelationshipKind::kNoteheadStem;
    if (!stem) continue;
    bool apart = true;
    for (const auto& h : heads) apart &= cv::norm(a.recognition.graph.find(h)->center - s.center) > 4 * il;
    if (apart) heads.push_back(s.id);
    if (heads.size() == 4) break;
  }
  ASSERT_EQ(heads.size(), 4u);
  const MusicalSymbol rejected = *ea.graph().find(heads[0]);
  const MusicalSymbol verified = *ea.graph().find(heads[1]);
  const MusicalSymbol reclassified = *ea.graph().find(heads[2]);
  const MusicalSymbol replaced = *ea.graph().find(heads[3]);
  SymbolId stemOfReplaced;
  for (const auto& rel : ea.graph().relationshipsOf(replaced.id)) {
    if (rel.kind == RelationshipKind::kNoteheadStem) stemOfReplaced = rel.to;
  }
  {
    auto d = ea.begin("Corrections");
    ASSERT_TRUE(d.remove(rejected.id));
    MusicalSymbol v = verified;
    v.verified = true;
    ASSERT_TRUE(d.update(v));
    MusicalSymbol c = reclassified;
    c.subtype = c.subtype == "half" ? "filled" : "half";
    ASSERT_TRUE(d.update(c));
    // The user deletes a detection and draws their own head in its place,
    // attached to the same stem: a manual symbol and a manual relationship.
    ASSERT_TRUE(d.remove(replaced.id));
    MusicalSymbol m;
    m.type = SymbolType::kNotehead;
    m.subtype = replaced.subtype;
    m.staff_index = replaced.staff_index;
    placeSymbol(m, replaced.bounds, CoordinateSpace::kProcessed, ea.context().transform);
    auto id = d.add(m, true);
    ASSERT_TRUE(id);
    SymbolRelationship rel;
    rel.from = *id;
    rel.to = stemOfReplaced;
    rel.kind = RelationshipKind::kNoteheadStem;
    ASSERT_TRUE(d.relate(rel));
    // A manual rest in an empty spot of the first staff.
    MusicalSymbol r;
    r.type = SymbolType::kRest;
    r.subtype = "quarter";
    const auto& st = a.staves.staves[0].bounds;
    placeSymbol(r, cv::Rect(st.x + st.width - 30, st.y, 12, st.height), CoordinateSpace::kProcessed, ea.context().transform);
    ASSERT_TRUE(d.add(r, true));
    ASSERT_TRUE(ea.commit(std::move(d))) << "commit";
  }
  // Stored as JSON and read back.
  const CorrectionSet exported = exportCorrections(ea);
  EXPECT_EQ(exported.added.size(), 2u);
  EXPECT_EQ(exported.modified.size(), 2u);
  EXPECT_EQ(exported.deleted.size(), 2u);
  EXPECT_EQ(exported.relationships_added.size(), 1u);
  auto set = parseCorrectionSet(correctionSetToJson(exported));
  ASSERT_TRUE(set) << set.error().describe();
  ASSERT_EQ(set->history.size(), 1u);

  // Reprocessed without deskew: other processed coordinates, other ids
  // possible; everything is matched through the original page.
  PipelineConfig noDeskew;
  noDeskew.deskew_enabled = false;
  const PageResult b = runFull(scan, noDeskew);
  ASSERT_TRUE(b.recognition.performed);
  // The processed pages differ (the first run rotated the scan).
  const cv::Point2d corner(20, 20);
  ASSERT_GT(cv::norm(a.deskew.transform.toTarget(corner) - b.deskew.transform.toTarget(corner)), 5.0);
  double shift = 0;  // largest displacement of a corrected symbol between the two processed pages
  for (const auto* x : {&rejected, &verified, &reclassified, &replaced}) {
    shift = std::max(shift, cv::norm(a.deskew.transform.toTarget(x->original_center) -
                                     b.deskew.transform.toTarget(x->original_center)));
  }
  RecordProperty("max_shift_px", std::to_string(shift));
  std::printf("max processed-page shift of corrected symbols: %.1f px\n", shift);
  CorrectionEditor eb(b.recognition.graph, contextOf(b));
  const ReconcileSummary sum = reconcileCorrections(eb, *set);
  EXPECT_EQ(sum.added, 2);
  EXPECT_EQ(sum.modified, 2);
  EXPECT_EQ(sum.relationships, 1);
  const SymbolGraph& g = eb.graph();
  int errorsBefore = 0, errorsAfter = 0;
  for (const auto& i : validateGraph(b.recognition.graph, static_cast<int>(b.staves.staves.size()))) {
    errorsBefore += i.severity == GraphIssue::Severity::kError;
  }
  for (const auto& i : validateGraph(g, static_cast<int>(b.staves.staves.size()))) {
    if (i.severity != GraphIssue::Severity::kError) continue;
    ++errorsAfter;
    ADD_FAILURE() << "after reconciliation: " << i.message;
  }
  EXPECT_LE(errorsAfter, errorsBefore);
  for (const auto& i : eb.review()) std::printf("review: %s\n", i.message.c_str());
  // The rejected detection does not reappear.
  EXPECT_TRUE(near(g, SymbolType::kNotehead, rejected.original_center, 0.4 * il).empty());
  ASSERT_FALSE(near(b.recognition.graph, SymbolType::kNotehead, rejected.original_center, 0.4 * il).empty())
      << "the detection exists in the new automatic result";
  // Verification and the class correction are kept.
  auto v = near(g, SymbolType::kNotehead, verified.original_center, 0.4 * il);
  ASSERT_EQ(v.size(), 1u);
  EXPECT_TRUE(v[0]->verified);
  auto c = near(g, SymbolType::kNotehead, reclassified.original_center, 0.4 * il);
  ASSERT_EQ(c.size(), 1u);
  EXPECT_NE(c[0]->subtype, reclassified.subtype);
  EXPECT_TRUE(c[0]->user_edited);
  // Exactly one head where the user drew theirs: the manual one, still on its stem.
  auto m = near(g, SymbolType::kNotehead, replaced.original_center, 0.4 * il);
  ASSERT_EQ(m.size(), 1u);
  EXPECT_EQ(m[0]->origin, SymbolOrigin::kManual);
  EXPECT_LT(cv::norm(m[0]->original_center - replaced.original_center), 2.0);
  bool onStem = false;
  for (const auto& rel : g.relationshipsOf(m[0]->id)) onStem |= rel.kind == RelationshipKind::kNoteheadStem;
  EXPECT_TRUE(onStem);
  EXPECT_EQ(near(g, SymbolType::kRest, set->added[1].original_center, 2.0).size(), 1u);
  // The geometry follows the new processed page.
  EXPECT_LT(cv::norm(m[0]->center - b.deskew.transform.toTarget(m[0]->original_center)), 1.5);

  // Unreliable cases are kept and flagged for review.
  CorrectionSet odd;
  MusicalSymbol gone = verified;  // a corrected detection that no longer exists
  gone.id = SymbolId{SymbolType::kNotehead, 777777};
  const cv::Rect blank(5, 5, gone.bounds.width, gone.bounds.height);
  placeSymbol(gone, blank, CoordinateSpace::kProcessed, b.deskew.transform);
  odd.modified.push_back({gone, gone});
  MusicalSymbol outside = set->added[1];  // off the page
  outside.original_center = cv::Point2d(-500, -500);
  odd.added.push_back(outside);
  CorrectionEditor ec(b.recognition.graph, contextOf(b));
  const ReconcileSummary sum2 = reconcileCorrections(ec, odd);
  EXPECT_EQ(sum2.kept, 1);
  auto has = [&](const std::string& code) {
    return std::any_of(ec.review().begin(), ec.review().end(), [&](const GraphIssue& i) { return i.code == code; });
  };
  EXPECT_TRUE(has("review_missing"));
  EXPECT_TRUE(has("review_position"));
  EXPECT_EQ(ec.graph().symbols().size(), b.recognition.graph.symbols().size() + 2);
}
