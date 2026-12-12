// Manual correction: JSON reader, symbol editor (transactions, undo/redo,
// ids, provenance, duplicates, relationships, validation), coordinates.

#include <gtest/gtest.h>

#include <cmath>

#include "navasync/correction/correction_json.hpp"
#include "navasync/correction/manual_symbols.hpp"
#include "navasync/correction/symbol_editor.hpp"
#include "navasync/io/json_reader.hpp"
#include "navasync/recognition/symbol_recognition.hpp"

using namespace navasync;

namespace {

MusicalSymbol sym(SymbolType t, std::uint32_t index, cv::Rect box, std::string subtype = "filled", int staff = 0) {
  MusicalSymbol s;
  s.id = {t, index};
  s.type = t;
  s.subtype = std::move(subtype);
  s.staff_index = staff;
  s.bounds = box;
  s.center = {box.x + box.width / 2.0, box.y + box.height / 2.0};
  s.original_bounds = box;
  s.original_center = s.center;
  s.confidence = 0.9;
  return s;
}

/// One staff (interline 20, top line at y = 100) with a note N1 + stem S1 and
/// a flag F1 on it, and a second notehead N2 without stem.
CorrectionEditor makeEditor() {
  SymbolGraph g;
  g.add(sym(SymbolType::kNotehead, 1, {100, 130, 26, 20}));
  g.add(sym(SymbolType::kStem, 1, {124, 70, 3, 70}, "up"));
  g.add(sym(SymbolType::kFlag, 1, {127, 70, 14, 30}, "single"));
  g.add(sym(SymbolType::kNotehead, 2, {200, 110, 26, 20}, "whole"));
  g.relate({{SymbolType::kNotehead, 1}, {SymbolType::kStem, 1}, RelationshipKind::kNoteheadStem, 0.9, false});
  g.relate({{SymbolType::kFlag, 1}, {SymbolType::kStem, 1}, RelationshipKind::kFlagStem, 0.9, false});
  CorrectionContext ctx;
  ctx.page_index = 0;
  ctx.transform = CoordinateTransform::identity({800, 400});
  Staff staff;
  staff.index = 0;
  for (int i = 0; i < 5; ++i) {
    staff.lines[static_cast<std::size_t>(i)].points = {{50, 100.0 + 20 * i}, {750, 100.0 + 20 * i}};
    staff.lines[static_cast<std::size_t>(i)].left = 50;
    staff.lines[static_cast<std::size_t>(i)].right = 750;
  }
  staff.geometry.interline = 20;
  staff.bounds = {50, 99, 700, 83};
  ctx.staves.staves.push_back(staff);
  ctx.staves.global_interline = 20;
  return CorrectionEditor(std::move(g), std::move(ctx));
}

const SymbolId N1{SymbolType::kNotehead, 1}, N2{SymbolType::kNotehead, 2}, S1{SymbolType::kStem, 1},
    F1{SymbolType::kFlag, 1};

}  // namespace

TEST(JsonReader, ParsesDocuments) {
  auto v = parseJson(R"( {"a": [1, -2.5e1, true, null, "x\"\u00e9\ud83c\udfb5"], "b": {"c": {}}} )");
  ASSERT_TRUE(v) << v.error().describe();
  EXPECT_EQ((*v)["a"].items().size(), 5u);
  EXPECT_EQ((*v)["a"].items()[1].asNumber(), -25.0);
  EXPECT_TRUE((*v)["a"].items()[2].asBool());
  EXPECT_TRUE((*v)["a"].items()[3].isNull());
  EXPECT_EQ((*v)["a"].items()[4].asString(), "x\"\xc3\xa9\xf0\x9f\x8e\xb5");
  EXPECT_TRUE((*v)["b"]["c"].isObject());
  EXPECT_TRUE((*v)["missing"].isNull());
  for (const char* badText : {"", "{", "[1,]", "{\"a\" 1}", "tru", "\"abc", "1 2", "{\"a\":01x}", "\"\\q\""}) {
    EXPECT_FALSE(parseJson(badText)) << badText;
  }
  std::string deep(200, '[');
  EXPECT_FALSE(parseJson(deep + std::string(200, ']')));
}

TEST(CorrectionEditor, AddsManualSymbolsWithNewIdsAndNoConfidence) {
  auto e = makeEditor();
  auto d = e.begin("Add notehead");
  MusicalSymbol s;
  s.type = SymbolType::kNotehead;
  s.subtype = "filled";
  s.staff_index = 0;
  placeSymbol(s, {300, 130, 26, 20}, CoordinateSpace::kProcessed, e.context().transform);
  s.confidence = 0.99;  // ignored: manual symbols carry no confidence
  auto id = d.add(s);
  ASSERT_TRUE(id) << id.error().describe();
  EXPECT_EQ(id->str(), "N100001");
  auto r = e.commit(std::move(d));
  ASSERT_TRUE(r);
  const MusicalSymbol* added = e.graph().find(*id);
  ASSERT_NE(added, nullptr);
  EXPECT_EQ(added->origin, SymbolOrigin::kManual);
  EXPECT_TRUE(added->user_edited);
  EXPECT_EQ(added->confidence, 0.0);
  // The new notehead has no stem: reported, not invented.
  ASSERT_EQ(r->warnings.size(), 1u);
  EXPECT_EQ(r->warnings[0].code, "notehead_without_stem");
  // Undo removes it, redo restores the same id; ids are never reused.
  EXPECT_EQ(*e.undo(), "Add notehead");
  EXPECT_EQ(e.graph().find(*id), nullptr);
  EXPECT_EQ(*e.redo(), "Add notehead");
  EXPECT_NE(e.graph().find(*id), nullptr);
  ASSERT_TRUE(e.undo());
  auto d2 = e.begin("again");
  auto id2 = d2.add(s);
  ASSERT_TRUE(id2);
  EXPECT_EQ(id2->str(), "N100002");
  ASSERT_TRUE(e.commit(std::move(d2)));
  EXPECT_FALSE(e.canRedo());  // a new transaction clears the redo history
  EXPECT_EQ(e.automatic().symbols().size(), 4u);  // baseline untouched
}

TEST(CorrectionEditor, RefusesProbableDuplicatesUnlessAllowed) {
  auto e = makeEditor();
  MusicalSymbol s;
  s.type = SymbolType::kNotehead;
  placeSymbol(s, {104, 132, 26, 20}, CoordinateSpace::kProcessed, e.context().transform);
  auto d = e.begin("dup");
  auto id = d.add(s);
  ASSERT_FALSE(id);
  EXPECT_NE(id.error().message.find("duplicate: the new notehead overlaps N1"), std::string::npos);
  EXPECT_EQ(findDuplicates(e.graph(), SymbolType::kNotehead, s.bounds), std::vector<SymbolId>{N1});
  // A legitimate overlap (e.g. a unison) is an explicit override.
  EXPECT_TRUE(d.add(s, /*allow_duplicate=*/true));
  // Other types never count as duplicates.
  EXPECT_TRUE(findDuplicates(e.graph(), SymbolType::kRest, s.bounds).empty());
}

TEST(CorrectionEditor, DeleteRemovesRelationshipsAndUndoRestoresThem) {
  auto e = makeEditor();
  auto d = e.begin("Delete S1");
  ASSERT_TRUE(d.remove(S1));
  auto r = e.commit(std::move(d));
  ASSERT_TRUE(r);
  EXPECT_EQ(r->removed, std::vector<SymbolId>{S1});
  EXPECT_TRUE(e.graph().consistent());  // no dangling ids
  EXPECT_TRUE(e.graph().relationships().empty());
  EXPECT_NE(e.graph().find(N1), nullptr);  // unrelated symbols kept
  ASSERT_TRUE(e.undo());
  EXPECT_NE(e.graph().find(S1), nullptr);
  EXPECT_TRUE(e.graph().hasRelationship(N1, S1, RelationshipKind::kNoteheadStem));
  EXPECT_TRUE(e.graph().hasRelationship(F1, S1, RelationshipKind::kFlagStem));
}

TEST(CorrectionEditor, UpdatesMarkEditsButVerificationAloneIsNotAnEdit) {
  auto e = makeEditor();
  MusicalSymbol v = *e.graph().find(N1);
  v.verified = true;
  auto d = e.begin("Verify");
  ASSERT_TRUE(d.update(v));
  ASSERT_TRUE(e.commit(std::move(d)));
  EXPECT_TRUE(e.graph().find(N1)->verified);
  EXPECT_FALSE(e.graph().find(N1)->user_edited);
  MusicalSymbol h = *e.graph().find(N1);
  h.subtype = "half";
  auto d2 = e.begin("Classify");
  ASSERT_TRUE(d2.update(h));
  ASSERT_TRUE(e.commit(std::move(d2)));
  EXPECT_TRUE(e.graph().find(N1)->user_edited);
  EXPECT_EQ(e.graph().find(N1)->origin, SymbolOrigin::kAutomatic);
  EXPECT_DOUBLE_EQ(e.graph().find(N1)->confidence, 0.9);  // the detection's own score
  h.type = SymbolType::kRest;
  EXPECT_FALSE(e.begin("x").update(h));  // type changes are delete + add
  // Reset to the automatic version, also after deletion.
  auto d3 = e.begin("Delete");
  ASSERT_TRUE(d3.remove(N1));
  ASSERT_TRUE(e.commit(std::move(d3)));
  auto d4 = e.begin("Reset");
  ASSERT_TRUE(d4.restore(N1));
  ASSERT_TRUE(e.commit(std::move(d4)));
  EXPECT_EQ(e.graph().find(N1)->subtype, "filled");
  EXPECT_FALSE(e.graph().find(N1)->user_edited);
  EXPECT_TRUE(e.graph().hasRelationship(N1, S1, RelationshipKind::kNoteheadStem));
}

TEST(CorrectionEditor, RelationshipsAreValidated) {
  auto e = makeEditor();
  auto d = e.begin("Link");
  EXPECT_FALSE(d.relate({N2, N1, RelationshipKind::kNoteheadStem, 1, false}));  // incompatible kinds
  EXPECT_FALSE(d.relate({N1, S1, RelationshipKind::kNoteheadStem, 1, false}));  // duplicate
  // A shared stem is legitimate.
  EXPECT_TRUE(d.relate({N2, S1, RelationshipKind::kNoteheadStem, 1, false}));
  // A flag has one stem: a second one conflicts unless replaced.
  auto d2 = e.begin("second stem");
  MusicalSymbol stem = sym(SymbolType::kStem, 1, {300, 60, 3, 70}, "up");
  auto sid = d2.add(stem);
  ASSERT_TRUE(sid);
  auto c = d2.relate({F1, *sid, RelationshipKind::kFlagStem, 1, false});
  ASSERT_FALSE(c);
  EXPECT_NE(c.error().message.find("conflict"), std::string::npos);
  ASSERT_TRUE(d2.relate({F1, *sid, RelationshipKind::kFlagStem, 1, false}, /*replace=*/true));
  EXPECT_FALSE(d2.graph().hasRelationship(F1, S1, RelationshipKind::kFlagStem));
  EXPECT_FALSE(d2.unrelate(N2, *sid));
  EXPECT_TRUE(d2.unrelate(F1, *sid));
  EXPECT_TRUE(validateGraph(d2.graph(), 1).size() > 0);  // the flag is now unattached (warning)
  for (const auto& i : validateGraph(d2.graph(), 1)) EXPECT_EQ(i.severity, GraphIssue::Severity::kWarning) << i.message;
}

TEST(CorrectionEditor, ValidationFindsBrokenGraphs) {
  SymbolGraph g;
  g.add(sym(SymbolType::kNotehead, 1, {0, 0, 10, 10}, "filled", 3));
  g.add(sym(SymbolType::kNotehead, 1, {20, 0, 10, 10}));
  g.relate({{SymbolType::kNotehead, 1}, {SymbolType::kStem, 9}, RelationshipKind::kNoteheadStem, 1, false});
  std::set<std::string> codes;
  for (const auto& i : validateGraph(g, 1)) {
    if (i.severity == GraphIssue::Severity::kError) codes.insert(i.code);
  }
  EXPECT_EQ(codes, (std::set<std::string>{"duplicate_id", "invalid_staff", "dangling_relationship"}));
}

TEST(CorrectionEditor, CoordinatesInBothSpaces) {
  // Deskew by 2 degrees: original → processed.
  const cv::Matx23d m = [] {
    const double a = 2.0 * CV_PI / 180.0;
    return cv::Matx23d(std::cos(a), -std::sin(a), 30, std::sin(a), std::cos(a), -10);
  }();
  const auto t = CoordinateTransform::fromForward(m, {1000, 1000}, {1000, 1000});
  MusicalSymbol s;
  placeSymbol(s, {500, 400, 26, 20}, CoordinateSpace::kOriginal, t);
  EXPECT_EQ(s.original_bounds, cv::Rect(500, 400, 26, 20));
  const cv::Point2d back = t.toSource(s.center);
  EXPECT_NEAR(back.x, 513, 1e-6);
  EXPECT_NEAR(back.y, 410, 1e-6);
  EXPECT_EQ(s.bounds.size(), cv::Size(26, 20));
  MusicalSymbol q;
  placeSymbol(q, s.bounds, CoordinateSpace::kProcessed, t);
  EXPECT_NEAR(q.original_center.x, 513, 1.0);
  EXPECT_NEAR(q.original_center.y, 410, 1.0);
}

TEST(CorrectionEditor, StaffAssociation) {
  auto e = makeEditor();
  const auto& staves = e.context().staves;
  auto on = associateStaff(staves, {300, 140});  // middle line
  EXPECT_EQ(on.staff_index, 0);
  EXPECT_NEAR(on.staff_step, 4.0, 1e-6);
  auto above = associateStaff(staves, {300, 60});  // two ledger lines above
  EXPECT_EQ(above.staff_index, 0);
  EXPECT_NEAR(above.staff_step, -4.0, 1e-6);
  EXPECT_EQ(associateStaff(staves, {300, 390}).staff_index, -1);  // far below: none
}

TEST(CorrectionJson, EditRequestsAreAtomicTransactions) {
  auto e = makeEditor();
  auto r = applyEditRequest(e, R"({"label":"Add note","operations":[
      {"op":"add","type":"notehead","subtype":"filled","bounds":{"x":300,"y":130,"width":26,"height":20}},
      {"op":"add","type":"stem","subtype":"up","bounds":{"x":324,"y":70,"width":3,"height":70},
       "attributes":{"length_interlines":3.5}},
      {"op":"relate","from":"$0","to":"$1"}]})");
  ASSERT_TRUE(r) << r.error().describe();
  ASSERT_EQ(r->added.size(), 2u);
  const MusicalSymbol* n = e.graph().find(r->added[0]);
  ASSERT_NE(n, nullptr);
  EXPECT_EQ(n->staff_index, 0);                      // nearest staff
  EXPECT_NEAR(n->attribute("staff_step", -99), 4.0, 0.1);  // between lines 2 and 4 → step 4
  EXPECT_TRUE(e.graph().hasRelationship(r->added[0], r->added[1], RelationshipKind::kNoteheadStem));
  EXPECT_TRUE(r->warnings.empty());
  EXPECT_EQ(e.history().size(), 1u);
  // One undo reverts the whole transaction.
  ASSERT_TRUE(e.undo());
  EXPECT_EQ(e.graph().symbols().size(), 4u);
  // A failing operation leaves nothing behind.
  auto bad = applyEditRequest(e, R"({"operations":[{"op":"delete","id":"N2"},{"op":"delete","id":"N77"}]})");
  ASSERT_FALSE(bad);
  EXPECT_NE(e.graph().find(N2), nullptr);
  for (const char* text : {"[]", R"({"operations":[]})", R"({"operations":[{"op":"fly"}]})",
                           R"({"operations":[{"op":"add","type":"notehead"}]})",
                           R"({"operations":[{"op":"add","type":"comet","bounds":{"x":1,"y":1,"width":2,"height":2}}]})",
                           R"({"operations":[{"op":"relate","from":"N1","to":"$4"}]})",
                           R"({"operations":[{"op":"update","id":"N1","staff_index":"x"}]})"}) {
    EXPECT_FALSE(applyEditRequest(e, text)) << text;
  }
  // Status document.
  const std::string status = correctionStatusToJson(e);
  EXPECT_NE(status.find("\"format\": \"navasync.corrections/1\""), std::string::npos);
  EXPECT_NE(status.find("\"can_redo\": true"), std::string::npos);
  EXPECT_NE(status.find("\"redo_label\": \"Add note\""), std::string::npos);
}

TEST(CorrectionJson, AddedSymbolsGetTheirDerivedAttributes) {
  CorrectionEditor ed = makeEditor();
  // Bass clef on the staff, a whole rest hanging from the 4th line (step 2),
  // a double flag on S1, and a stem with its notehead in one transaction.
  auto r = applyEditRequest(ed, R"({"label": "Add", "operations": [
    {"op": "add", "type": "clef", "subtype": "bass", "bounds": {"x": 60, "y": 95, "width": 30, "height": 40}},
    {"op": "add", "type": "rest", "subtype": "whole", "bounds": {"x": 300, "y": 121, "width": 22, "height": 9}},
    {"op": "add", "type": "notehead", "subtype": "filled", "bounds": {"x": 400, "y": 150, "width": 26, "height": 20}},
    {"op": "add", "type": "stem", "subtype": "up", "bounds": {"x": 424, "y": 100, "width": 3, "height": 60}},
    {"op": "relate", "from": "$2", "to": "$3"}
  ]})");
  ASSERT_TRUE(r) << r.error().describe();
  ASSERT_EQ(r->added.size(), 4u);
  const MusicalSymbol* clef = ed.graph().find(r->added[0]);
  EXPECT_EQ(clef->attribute("reference_step"), 2);
  EXPECT_EQ(clef->attribute("reference_line"), 4);
  EXPECT_EQ(clef->attribute("shape"), 1);
  EXPECT_EQ(clef->attribute("change", -1), 0);
  const MusicalSymbol* rest = ed.graph().find(r->added[1]);
  EXPECT_EQ(rest->attribute("line_step", -1), 2);
  EXPECT_NEAR(rest->attribute("staff_step"), 2.55, 0.01);
  const MusicalSymbol* stem = ed.graph().find(r->added[3]);
  EXPECT_NEAR(stem->attribute("length_interlines"), 3.0, 0.01);
  EXPECT_TRUE(ed.graph().hasRelationship(r->added[2], r->added[3], RelationshipKind::kNoteheadStem));
  // Changing the class re-derives: alto → C clef on the middle line.
  auto u = applyEditRequest(ed, R"({"operations": [{"op": "update", "id": ")" + r->added[0].str() +
                                    R"(", "subtype": "alto"}]})");
  ASSERT_TRUE(u) << u.error().describe();
  EXPECT_EQ(ed.graph().find(r->added[0])->attribute("reference_line"), 3);
  EXPECT_EQ(ed.graph().find(r->added[0])->attribute("shape"), 2);
  // Explicit attributes win.
  auto f = applyEditRequest(ed, R"({"operations": [{"op": "add", "type": "flag", "subtype": "double",
    "bounds": {"x": 427, "y": 100, "width": 14, "height": 40}, "attributes": {"stem_up": 1}},
    {"op": "relate", "from": "$0", "to": ")" + r->added[3].str() + R"("}]})");
  ASSERT_TRUE(f) << f.error().describe();
  EXPECT_EQ(ed.graph().find(f->added[0])->attribute("count"), 2);
}

TEST(CorrectionJson, MovingAStemOrBeamMovesItsEndPoints) {
  CorrectionEditor ed = makeEditor();
  auto r = applyEditRequest(ed, R"({"operations": [
    {"op": "add", "type": "beam", "subtype": "partial", "bounds": {"x": 300, "y": 60, "width": 40, "height": 20},
     "attributes": {"left_x": 300, "left_y": 70, "right_x": 340, "right_y": 70, "level": 1}}]})");
  ASSERT_TRUE(r) << r.error().describe();
  const SymbolId beam = r->added[0];
  // Moved by (+10, +5) and twice as wide.
  auto m = applyEditRequest(ed, R"({"operations": [{"op": "update", "id": ")" + beam.str() +
                                    R"(", "bounds": {"x": 310, "y": 65, "width": 80, "height": 20}}]})");
  ASSERT_TRUE(m) << m.error().describe();
  const MusicalSymbol* b = ed.graph().find(beam);
  EXPECT_DOUBLE_EQ(b->attribute("left_x"), 310);
  EXPECT_DOUBLE_EQ(b->attribute("right_x"), 390);
  EXPECT_DOUBLE_EQ(b->attribute("left_y"), 75);
  EXPECT_DOUBLE_EQ(b->attribute("slope"), 0);
  EXPECT_TRUE(b->user_edited);
  // The automatic stem S1 keeps its id; its ends follow; reset restores it.
  auto s = applyEditRequest(ed, R"({"operations": [{"op": "update", "id": "S1",
    "bounds": {"x": 134, "y": 70, "width": 3, "height": 70}}]})");
  ASSERT_TRUE(s) << s.error().describe();
  EXPECT_TRUE(ed.graph().find(S1)->user_edited);
  ASSERT_TRUE(applyEditRequest(ed, R"({"operations": [{"op": "reset", "id": "S1"}]})"));
  EXPECT_EQ(ed.graph().find(S1)->bounds, BoundingBox(124, 70, 3, 70));
  EXPECT_FALSE(ed.graph().find(S1)->user_edited);
}

TEST(CorrectionJson, SuggestionsAndAmbiguityResolution) {
  CorrectionEditor ed = makeEditor();
  // A second stem S2 touching N1 on its left side (ambiguous with S1), and a
  // stem S3 next to N2.
  auto r = applyEditRequest(ed, R"({"operations": [
    {"op": "add", "type": "stem", "subtype": "down", "bounds": {"x": 98, "y": 140, "width": 3, "height": 60}},
    {"op": "add", "type": "stem", "subtype": "up", "bounds": {"x": 224, "y": 60, "width": 3, "height": 60}}]})");
  ASSERT_TRUE(r) << r.error().describe();
  const SymbolId S2 = r->added[0], S3 = r->added[1];
  auto sg = suggestLinks(ed.context().staves, ed.graph(), N2);
  ASSERT_TRUE(sg);
  ASSERT_EQ(sg->links.size(), 1u);
  EXPECT_EQ(sg->links[0].other, S3);
  EXPECT_EQ(sg->links[0].kind, RelationshipKind::kNoteheadStem);
  EXPECT_TRUE(sg->links[0].new_is_from);
  EXPECT_EQ(sg->staff.staff_index, 0);
  // Existing relationships are not suggested again; the stem sees its heads.
  auto s1 = suggestLinks(ed.context().staves, ed.graph(), S1);
  ASSERT_TRUE(s1);
  EXPECT_TRUE(s1->links.empty());
  auto s3 = suggestLinks(ed.context().staves, ed.graph(), S3);
  ASSERT_TRUE(s3);
  ASSERT_EQ(s3->links.size(), 1u);
  EXPECT_EQ(s3->links[0].other, N2);
  EXPECT_FALSE(s3->links[0].new_is_from);
  EXPECT_NE(linkSuggestionsToJson(*s3).find(R"("from":"N2","to":")" + S3.str()), std::string::npos);
  EXPECT_FALSE(suggestLinks(ed.context().staves, ed.graph(), SymbolId{SymbolType::kStem, 77}));

  // N1 ambiguous between S1 and S2; keeping S2 removes the S1 candidate.
  ASSERT_TRUE(applyEditRequest(ed, R"({"operations": [{"op": "relate", "from": "N1", "to": ")" + S2.str() + R"("}]})"));
  auto res = applyEditRequest(ed, R"({"operations": [{"op": "resolve", "from": "N1", "to": ")" + S2.str() + R"("}]})");
  ASSERT_TRUE(res) << res.error().describe();
  EXPECT_TRUE(ed.graph().hasRelationship(N1, S2, RelationshipKind::kNoteheadStem));
  // S1 was not ambiguous: kept.
  EXPECT_TRUE(ed.graph().hasRelationship(N1, S1, RelationshipKind::kNoteheadStem));
  ASSERT_TRUE(ed.undo());
  EXPECT_TRUE(ed.graph().hasRelationship(N1, S2, RelationshipKind::kNoteheadStem));
  // Incompatible and duplicate relationships are refused.
  EXPECT_FALSE(applyEditRequest(ed, R"({"operations": [{"op": "relate", "from": "N1", "to": "N2"}]})"));
  EXPECT_FALSE(applyEditRequest(ed, R"({"operations": [{"op": "relate", "from": "N1", "to": "S1"}]})"));
  EXPECT_FALSE(applyEditRequest(ed, R"({"operations": [{"op": "relate", "from": "N1", "to": "S1", "kind": "beam_stem"}]})"));
}
