// Accidentals through the complete pipeline (step 11): exports, assisted
// addition, manual correction of class, geometry, context and notehead
// association, undo/redo, persistence and reconciliation after reprocessing.

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "navasync/correction/correction_json.hpp"
#include "navasync/correction/correction_persistence.hpp"
#include "navasync/correction/manual_symbols.hpp"
#include "navasync/io/json_reader.hpp"
#include "navasync/pipeline/omr_pipeline.hpp"
#include "navasync/recognition/accidental/accidental_recognition.hpp"
#include "recognition_fixture.hpp"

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

CorrectionContext contextOf(const PageResult& r) { return CorrectionContext{0, r.deskew.transform, r.staves}; }

double iou(const cv::Rect& a, const cv::Rect& b) {
  const double i = (a & b).area();
  return i / std::max(1.0, static_cast<double>(a.area() + b.area()) - i);
}

std::vector<const MusicalSymbol*> near(const SymbolGraph& g, SymbolType type, cv::Point2d original, double radius) {
  std::vector<const MusicalSymbol*> out;
  for (const auto& s : g.symbols()) {
    if (s.type == type && cv::norm(s.original_center - original) <= radius) out.push_back(&s);
  }
  return out;
}

SymbolId linkedHead(const SymbolGraph& g, const SymbolId& acc) {
  for (const auto& rel : g.relationshipsOf(acc)) {
    if (rel.kind == RelationshipKind::kAccidentalNotehead && rel.from == acc && !rel.ambiguous) return rel.to;
  }
  return {};
}

const SymbolRelationship* accidentalLink(const SymbolGraph& g, const SymbolId& acc) {
  for (const auto& rel : g.relationshipsOf(acc)) {
    if (rel.kind == RelationshipKind::kAccidentalNotehead && rel.from == acc) return &rel;
  }
  return nullptr;
}

bool hasIssue(const SymbolGraph& g, int staves, const std::string& code) {
  const auto issues = validateGraph(g, staves);
  return std::any_of(issues.begin(), issues.end(), [&](const GraphIssue& i) { return i.code == code; });
}

/// A detected local accidental linked to a notehead (first one found).
const MusicalSymbol* associatedAccidental(const SymbolGraph& g) {
  for (const auto* a : g.ofType(SymbolType::kAccidental)) {
    if (accidentalContextOf(*a) == AccidentalContext::kLocal && linkedHead(g, a->id).valid()) return a;
  }
  return nullptr;
}

}  // namespace

TEST(AccidentalPipeline, ExportsPerPage) {
  const auto s = composeRandomPage(randomPage(311));
  const PageResult r = runFull(s.image);
  ASSERT_TRUE(r.recognition.performed);
  const SymbolGraph& g = r.recognition.graph;
  ASSERT_FALSE(g.ofType(SymbolType::kAccidental).empty());

  auto doc = parseJson(recognizedAccidentalsToJson(r.recognition));
  ASSERT_TRUE(doc) << doc.error().describe();
  EXPECT_EQ((*doc)["format"].asString(), "navasync.accidentals/1");
  const auto& list = (*doc)["accidentals"].items();
  ASSERT_EQ(list.size(), g.ofType(SymbolType::kAccidental).size());
  for (const auto& a : list) {
    EXPECT_FALSE(a["id"].asString().empty());
    EXPECT_FALSE(a["type"].asString().empty());
    EXPECT_GT(a["bbox"]["width"].asNumber(), 0);
    EXPECT_FALSE(a["association_status"].asString().empty());
    EXPECT_FALSE(a["context"].asString().empty());
    EXPECT_EQ(a["source"].asString(), "automatic");
    EXPECT_GE(a["classification_score"].asNumber(-1), 0.0);  // automatic: a real score
  }
  auto assoc = parseJson(accidentalAssociationsToJson(r.recognition));
  ASSERT_TRUE(assoc) << assoc.error().describe();
  int links = 0;
  for (const auto& rel : g.relationships()) links += rel.kind == RelationshipKind::kAccidentalNotehead ? 1 : 0;
  EXPECT_EQ(static_cast<int>((*assoc)["associations"].items().size()), links);
  auto report = parseJson(accidentalReportToJson(r.recognition));
  ASSERT_TRUE(report) << report.error().describe();
  EXPECT_EQ(static_cast<std::size_t>((*report)["accidentals"].asNumber()), list.size());
}

TEST(AccidentalPipeline, AssistedAdditionOfAMissedAccidental) {
  int tried = 0, located = 0, classified = 0, byDetector = 0;
  PageResult r;
  for (std::uint32_t seed : {312u, 318u, 319u, 320u}) {
    const auto s = composeRandomPage(randomPage(seed));
    r = runFull(s.image);
    const RecognitionInput in = recognitionInput(r);
    for (const auto* gt : s.of(GtKind::kAccidental)) {
      if (tried == 20) break;
      // Remove the detection of this accidental (a "missed" one).
      SymbolGraph g = r.recognition.graph;
      for (const auto* a : g.ofType(SymbolType::kAccidental)) {
        if (iou(a->bounds, gt->box) > 0.3) {
          g.remove(a->id);
          break;
        }
      }
      ++tried;
      auto p = proposeAccidental(in, RecognitionConfig{}, g, gt->center);
      ASSERT_TRUE(p) << p.error().describe();
      if (iou(p->symbol.bounds, gt->box) > 0.5) ++located;
      if (p->symbol.subtype == gt->subtype) ++classified;
      if (p->method == "detector") ++byDetector;
      EXPECT_FALSE(p->symbol.id.valid());  // a proposal, not added
      EXPECT_TRUE(p->duplicates.empty());
    }
  }
  ASSERT_EQ(tried, 20);
  EXPECT_GE(located, tried * 9 / 10) << located << "/" << tried;
  EXPECT_GE(classified, tried * 9 / 10) << classified << "/" << tried;
  EXPECT_GE(byDetector, tried * 8 / 10) << byDetector << "/" << tried;
  const RecognitionInput in = recognitionInput(r);

  // A click on an existing accidental reports the duplicate.
  const auto* existing = r.recognition.graph.ofType(SymbolType::kAccidental).front();
  auto dup = proposeAccidental(in, RecognitionConfig{}, r.recognition.graph, existing->center);
  ASSERT_TRUE(dup);
  EXPECT_FALSE(dup->duplicates.empty());
  // Empty paper: a default box the user can adjust ("none").
  auto none = proposeAccidental(in, RecognitionConfig{}, r.recognition.graph, {10, 10});
  ASSERT_TRUE(none);
  EXPECT_EQ(none->method, "none");
  EXPECT_GT(none->symbol.bounds.area(), 0);
}

TEST(AccidentalPipeline, ManualAdditionIsConfirmedWithoutConfidence) {
  const auto s = composeRandomPage(randomPage(313));
  const PageResult r = runFull(s.image);
  CorrectionEditor e(r.recognition.graph, contextOf(r));
  const auto* acc = associatedAccidental(e.graph());
  ASSERT_NE(acc, nullptr);
  const SymbolId head = linkedHead(e.graph(), acc->id);
  const cv::Rect box = acc->bounds;
  const std::string type = acc->subtype;
  // The user deletes the detection, draws a box, classifies and links it.
  std::ostringstream req;
  req << R"({"label":"Add accidental","operations":[{"op":"delete","id":")" << acc->id.str() << R"("},)"
      << R"({"op":"add","type":"accidental","subtype":")" << type << R"(","bounds":{"x":)" << box.x << R"(,"y":)" << box.y
      << R"(,"width":)" << box.width << R"(,"height":)" << box.height << R"(},"verified":true},)"
      << R"({"op":"relate","from":"$0","to":")" << head.str() << R"("}]})";
  auto res = applyEditRequest(e, req.str());
  ASSERT_TRUE(res) << res.error().describe();
  const auto added = near(e.graph(), SymbolType::kAccidental, acc->original_center, 3.0);
  ASSERT_EQ(added.size(), 1u);
  const MusicalSymbol& m = *added[0];
  EXPECT_EQ(m.origin, SymbolOrigin::kManual);
  EXPECT_TRUE(m.verified);
  EXPECT_EQ(m.confidence, 0.0);  // no invented confidence for manual symbols
  EXPECT_EQ(m.subtype, type);
  EXPECT_EQ(static_cast<int>(m.attribute("semitones")), [&] {
    AccidentalType t = AccidentalType::kUnknown;
    parseAccidentalType(type, t);
    return semitoneAlteration(t);
  }());
  EXPECT_EQ(linkedHead(e.graph(), m.id), head);
  EXPECT_EQ(accidentalAssociationStatus(e.graph(), m), AccidentalAssociation::kManual);
  // In the export: manual source, no classification score.
  SymbolRecognitionResult corrected = r.recognition;
  corrected.graph = e.graph();
  auto doc = parseJson(recognizedAccidentalsToJson(corrected));
  ASSERT_TRUE(doc);
  bool found = false;
  for (const auto& a : (*doc)["accidentals"].items()) {
    if (a["id"].asString() != m.id.str()) continue;
    found = true;
    EXPECT_EQ(a["source"].asString(), "manual");
    EXPECT_TRUE(a["classification_score"].isNull());
    EXPECT_EQ(a["association_status"].asString(), "manually_associated");
    EXPECT_TRUE(a["manually_verified"].asBool(false));
  }
  EXPECT_TRUE(found);
  EXPECT_TRUE(e.graph().consistent());
}

TEST(AccidentalPipeline, EditingClassGeometryContextAndLinksWithUndoRedo) {
  const auto s = composeRandomPage(randomPage(314));
  const PageResult r = runFull(s.image);
  const int staves = static_cast<int>(r.staves.staves.size());
  CorrectionEditor e(r.recognition.graph, contextOf(r));
  const auto* acc0 = associatedAccidental(e.graph());
  ASSERT_NE(acc0, nullptr);
  const MusicalSymbol original = *acc0;
  const SymbolId id = original.id;
  const SymbolId head = linkedHead(e.graph(), id);
  auto apply = [&](const std::string& ops) {
    auto res = applyEditRequest(e, R"({"operations":[)" + ops + "]}");
    EXPECT_TRUE(res) << (res ? "" : res.error().describe()) << " for " << ops;
    return static_cast<bool>(res);
  };
  const std::string sid = "\"" + id.str() + "\"";

  // Change of class: the alteration follows.
  const std::string other = original.subtype == "sharp" ? "flat" : "sharp";
  ASSERT_TRUE(apply(R"({"op":"update","id":)" + sid + R"(,"subtype":")" + other + R"("})"));
  EXPECT_EQ(e.graph().find(id)->subtype, other);
  EXPECT_EQ(static_cast<int>(e.graph().find(id)->attribute("semitones")), other == "sharp" ? 1 : -1);
  EXPECT_TRUE(e.graph().find(id)->user_edited);

  // Move and resize.
  const cv::Rect moved(original.bounds.x - 3, original.bounds.y + 2, original.bounds.width + 2, original.bounds.height + 1);
  ASSERT_TRUE(apply(R"({"op":"update","id":)" + sid + R"(,"bounds":{"x":)" + std::to_string(moved.x) + R"(,"y":)" +
                    std::to_string(moved.y) + R"(,"width":)" + std::to_string(moved.width) + R"(,"height":)" +
                    std::to_string(moved.height) + "}}"));
  EXPECT_EQ(e.graph().find(id)->bounds, moved);

  // Key signature and courtesy flags, verification.
  ASSERT_TRUE(apply(R"({"op":"update","id":)" + sid + R"(,"attributes":{"context":1,"courtesy":1},"verified":true})"));
  const MusicalSymbol* now = e.graph().find(id);
  EXPECT_EQ(accidentalContextOf(*now), AccidentalContext::kKeySignature);
  EXPECT_EQ(now->attribute("courtesy"), 1.0);
  EXPECT_TRUE(now->verified);
  // A key-signature accidental linked to a notehead is reported.
  EXPECT_TRUE(hasIssue(e.graph(), staves, "key_signature_accidental_linked"));
  ASSERT_TRUE(apply(R"({"op":"update","id":)" + sid + R"(,"attributes":{"context":0}})"));
  EXPECT_FALSE(hasIssue(e.graph(), staves, "key_signature_accidental_linked"));

  // Unassociate, then associate manually with another notehead (replace).
  ASSERT_TRUE(apply(R"({"op":"unrelate","from":)" + sid + R"(,"to":")" + head.str() + R"(","kind":"accidental_notehead"})"));
  EXPECT_FALSE(linkedHead(e.graph(), id).valid());
  EXPECT_EQ(accidentalAssociationStatus(e.graph(), *e.graph().find(id)), AccidentalAssociation::kUnassociated);
  EXPECT_TRUE(hasIssue(e.graph(), staves, "accidental_without_notehead"));
  const MusicalSymbol* otherHead = nullptr;
  for (const auto* h : e.graph().ofType(SymbolType::kNotehead)) {
    if (h->id != head && h->staff_index == original.staff_index) {
      otherHead = h;
      break;
    }
  }
  ASSERT_NE(otherHead, nullptr);
  const SymbolId otherHeadId = otherHead->id;
  ASSERT_TRUE(apply(R"({"op":"relate","from":)" + sid + R"(,"to":")" + head.str() + R"("})"));
  // A second notehead for the same accidental needs an explicit replace.
  EXPECT_FALSE(applyEditRequest(e, R"({"operations":[{"op":"relate","from":)" + sid + R"(,"to":")" +
                                       otherHeadId.str() + R"("}]})"));
  ASSERT_TRUE(apply(R"({"op":"relate","from":)" + sid + R"(,"to":")" + otherHeadId.str() + R"(","replace":true})"));
  int links = 0;
  for (const auto& x : e.graph().relationshipsOf(id)) links += x.kind == RelationshipKind::kAccidentalNotehead ? 1 : 0;
  EXPECT_EQ(links, 1);  // the old link and any ambiguous alternative are gone
  EXPECT_EQ(linkedHead(e.graph(), id), otherHeadId);
  const SymbolRelationship* rel = accidentalLink(e.graph(), id);
  ASSERT_NE(rel, nullptr);
  EXPECT_TRUE(rel->manual);
  EXPECT_EQ(accidentalAssociationStatus(e.graph(), *e.graph().find(id)), AccidentalAssociation::kManual);
  // An accidental cannot be linked to a stem.
  const auto* stem = e.graph().ofType(SymbolType::kStem).front();
  EXPECT_FALSE(applyEditRequest(e, R"({"operations":[{"op":"relate","from":)" + sid + R"(,"to":")" + stem->id.str() + R"("}]})"));

  // Delete.
  ASSERT_TRUE(apply(R"({"op":"delete","id":)" + sid + "}"));
  EXPECT_EQ(e.graph().find(id), nullptr);
  EXPECT_TRUE(e.graph().consistent());

  // Undo everything, step by step, back to the automatic result; then redo.
  int undone = 0;
  while (e.canUndo()) {
    ASSERT_TRUE(e.undo());
    ++undone;
    EXPECT_TRUE(e.graph().consistent());
  }
  EXPECT_EQ(undone, 8);  // the refused stem link committed nothing
  const MusicalSymbol* back = e.graph().find(id);
  ASSERT_NE(back, nullptr);
  EXPECT_EQ(back->subtype, original.subtype);
  EXPECT_EQ(back->bounds, original.bounds);
  EXPECT_EQ(linkedHead(e.graph(), id), head);
  EXPECT_FALSE(back->user_edited);
  while (e.canRedo()) ASSERT_TRUE(e.redo());
  EXPECT_EQ(e.graph().find(id), nullptr);
}

TEST(AccidentalPipeline, CorrectionsSurviveSaveAndReprocessing) {
  const auto s = composeRandomPage(randomPage(315));
  const PageResult a = runFull(s.image);
  ASSERT_TRUE(a.recognition.performed);
  const double il = s.staves[0].spacing;
  CorrectionEditor ea(a.recognition.graph, contextOf(a));
  // Three associated accidentals, far apart.
  std::vector<const MusicalSymbol*> picked;
  for (const auto* acc : ea.graph().ofType(SymbolType::kAccidental)) {
    if (accidentalContextOf(*acc) != AccidentalContext::kLocal || !linkedHead(ea.graph(), acc->id).valid()) continue;
    bool apart = true;
    for (const auto* p : picked) apart &= cv::norm(p->center - acc->center) > 6 * il;
    if (apart) picked.push_back(acc);
    if (picked.size() == 3) break;
  }
  ASSERT_EQ(picked.size(), 3u);
  const MusicalSymbol rejected = *picked[0];
  const MusicalSymbol reclassified = *picked[1];
  const MusicalSymbol relinked = *picked[2];
  const SymbolId oldHead = linkedHead(ea.graph(), relinked.id);
  // The nearest other notehead on the same staff, to link instead.
  const MusicalSymbol* newHead = nullptr;
  for (const auto* h : ea.graph().ofType(SymbolType::kNotehead)) {
    if (h->id == oldHead || h->staff_index != relinked.staff_index || h->center.x < relinked.center.x) continue;
    bool hasAccidental = false;
    for (const auto& rel : ea.graph().relationshipsOf(h->id)) {
      hasAccidental |= rel.kind == RelationshipKind::kAccidentalNotehead && !rel.ambiguous;
    }
    if (hasAccidental) continue;
    if (!newHead || h->center.x < newHead->center.x) newHead = h;
  }
  ASSERT_NE(newHead, nullptr);
  const MusicalSymbol newHeadCopy = *newHead;
  {
    auto d = ea.begin("Accidental corrections");
    ASSERT_TRUE(d.remove(rejected.id));
    MusicalSymbol c = reclassified;
    c.subtype = c.subtype == "natural" ? "sharp" : "natural";
    deriveAttributes(c, a.staves);
    c.verified = true;
    ASSERT_TRUE(d.update(c));
    ASSERT_TRUE(d.unrelate(relinked.id, oldHead, RelationshipKind::kAccidentalNotehead));
    ASSERT_TRUE(d.relate({relinked.id, newHeadCopy.id, RelationshipKind::kAccidentalNotehead, 1.0, false, true}));
    ASSERT_TRUE(ea.commit(std::move(d)));
  }
  // Saved and read back.
  auto set = parseCorrectionSet(correctionSetToJson(exportCorrections(ea)));
  ASSERT_TRUE(set) << set.error().describe();
  EXPECT_EQ(set->deleted.size(), 1u);
  EXPECT_EQ(set->modified.size(), 1u);
  EXPECT_EQ(set->relationships_added.size(), 1u);
  EXPECT_GE(set->relationships_removed.size(), 1u);  // with any ambiguous alternative
  ASSERT_EQ(set->relationships_added.size(), 1u);
  EXPECT_TRUE(set->relationships_added[0].manual);

  // Reprocessed (another run of the same scan): ids may differ; matching
  // goes through the original page.
  const PageResult b = runFull(s.image);
  CorrectionEditor eb(b.recognition.graph, contextOf(b));
  const ReconcileSummary sum = reconcileCorrections(eb, *set);
  EXPECT_EQ(sum.modified, 1);
  EXPECT_EQ(sum.rejected, 1);
  EXPECT_EQ(sum.relationships, 1);
  const SymbolGraph& g = eb.graph();
  // The deleted detection does not come back.
  EXPECT_TRUE(near(g, SymbolType::kAccidental, rejected.original_center, 0.4 * il).empty());
  ASSERT_FALSE(near(b.recognition.graph, SymbolType::kAccidental, rejected.original_center, 0.4 * il).empty());
  // The class correction is kept.
  auto c = near(g, SymbolType::kAccidental, reclassified.original_center, 0.4 * il);
  ASSERT_EQ(c.size(), 1u);
  EXPECT_NE(c[0]->subtype, reclassified.subtype);
  EXPECT_TRUE(c[0]->verified);
  // The manual association is restored, the automatic one is not.
  auto l = near(g, SymbolType::kAccidental, relinked.original_center, 0.4 * il);
  ASSERT_EQ(l.size(), 1u);
  const SymbolId linked = linkedHead(g, l[0]->id);
  ASSERT_TRUE(linked.valid());
  EXPECT_LT(cv::norm(g.find(linked)->original_center - newHeadCopy.original_center), 0.4 * il);
  EXPECT_EQ(accidentalAssociationStatus(g, *l[0]), AccidentalAssociation::kManual);
  EXPECT_TRUE(g.consistent());

  // When the notehead of a manual association is gone after reprocessing,
  // the association is flagged for review instead of being dropped silently.
  SymbolGraph withoutHead = b.recognition.graph;
  for (const auto* h : near(withoutHead, SymbolType::kNotehead, newHeadCopy.original_center, 0.4 * il)) {
    withoutHead.remove(h->id);
  }
  CorrectionEditor ec(withoutHead, contextOf(b));
  const ReconcileSummary sum2 = reconcileCorrections(ec, *set);
  EXPECT_EQ(sum2.relationships, 0);
  EXPECT_FALSE(ec.review().empty());
  EXPECT_TRUE(std::any_of(ec.review().begin(), ec.review().end(),
                          [](const GraphIssue& i) { return i.code.rfind("review_", 0) == 0; }));
}

TEST(AccidentalPipeline, SuggestionsAndDescriptionOfADrawnBox) {
  const auto s = composeRandomPage(randomPage(316));
  const PageResult r = runFull(s.image);
  const RecognitionInput in = recognitionInput(r);
  const auto* acc = associatedAccidental(r.recognition.graph);
  ASSERT_NE(acc, nullptr);
  const SymbolId head = linkedHead(r.recognition.graph, acc->id);
  // Link suggestions for the accidental name its notehead first.
  const auto links = accidentalLinkSuggestions(r.recognition.graph, *acc, s.staves[0].spacing);
  ASSERT_FALSE(links.empty());
  EXPECT_EQ(links.front().other, head);
  // A box drawn around it without a class is classified from its ink.
  MusicalSymbol drawn;
  drawn.type = SymbolType::kAccidental;
  placeSymbol(drawn, acc->bounds, CoordinateSpace::kProcessed, r.deskew.transform);
  SymbolGraph g = r.recognition.graph;
  g.remove(acc->id);
  auto p = describeSymbol(in, RecognitionConfig{}, g, drawn);
  ASSERT_TRUE(p) << p.error().describe();
  EXPECT_EQ(p->symbol.subtype, acc->subtype) << p->message;
}

TEST(AccidentalPipeline, ArtifactsWrittenForThePage) {
  const auto s = composeRandomPage(randomPage(317));
  const auto dir = std::filesystem::temp_directory_path() / "navasync_accidental_artifacts";
  std::filesystem::remove_all(dir);
  const PageResult r = runFull(s.image);
  auto written = writePageArtifacts(r, dir, false, true);
  ASSERT_TRUE(written) << written.error().describe();
  bool overlay = false, list = false, assoc = false, report = false;
  for (const auto& f : std::filesystem::recursive_directory_iterator(dir)) {
    const std::string name = f.path().filename().string();
    overlay |= name == "11_accidentals.png";
    list |= name == "recognized_accidentals.json";
    assoc |= name == "accidental_associations.json";
    report |= name == "accidental_recognition_report.json";
  }
  EXPECT_TRUE(overlay);
  EXPECT_TRUE(list);
  EXPECT_TRUE(assoc);
  EXPECT_TRUE(report);
  std::filesystem::remove_all(dir);
}
