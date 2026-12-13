// Step 14: ledger line detection, notehead association, staff assignment,
// extended staff geometry, manual correction and persistence.

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <sstream>

#include <opencv2/imgproc.hpp>

#include "navasync/correction/correction_json.hpp"
#include "navasync/correction/correction_persistence.hpp"
#include "navasync/correction/manual_symbols.hpp"
#include "navasync/correction/symbol_editor.hpp"
#include "navasync/io/json_reader.hpp"
#include "navasync/recognition/ledger/ledger_lines.hpp"
#include "navasync/recognition/symbol_recognition.hpp"
#include "recognition_fixture.hpp"

using namespace navasync;
using namespace navasync::test;

namespace {

struct Run {
  PageResult page;
  RecognitionInput input;
  const SymbolGraph& graph() const { return page.recognition.graph; }
};

Run recognize(const cv::Mat& image, RecognitionConfig cfg = {}, PipelineConfig pipeline = {}) {
  Run r;
  r.page = runPhase1(image, pipeline);
  r.input = recognitionInput(r.page);
  auto rec = SymbolRecognizer(cfg).recognize(r.input);
  EXPECT_TRUE(rec.ok()) << (rec.ok() ? "" : rec.error().describe());
  if (rec.ok()) r.page.recognition = std::move(rec).value();
  return r;
}

std::vector<LabeledBox> ledgerTruth(const LabeledScore& s) {
  std::vector<LabeledBox> out;
  for (const auto* g : s.of(GtKind::kOther, "ledger")) {
    out.push_back({g->box, Point(g->box.x + (g->box.width - 1) / 2.0, g->box.y + (g->box.height - 1) / 2.0), "ledger",
                   g->id});
  }
  return out;
}

std::vector<LabeledBox> ledgerDetections(const SymbolGraph& g) {
  std::vector<LabeledBox> out;
  const auto& all = g.symbols();
  for (std::size_t i = 0; i < all.size(); ++i) {
    if (all[i].type == SymbolType::kLedgerLine) out.push_back({all[i].bounds, all[i].center, "ledger", static_cast<int>(i)});
  }
  return out;
}

/// Candidates and missed truth, printed when a detection expectation fails.
std::string dumpLedgers(const std::vector<LabeledBox>& truth, const DetectionScore& sc, const Run& r) {
  std::ostringstream os;
  for (int t : sc.unmatched_truth) {
    for (const auto& b : truth) {
      if (b.ref == t) os << "missed " << b.box << "\n";
    }
  }
  for (const auto& c : r.page.recognition.ledger_lines.candidates) {
    os << (c.accepted ? "accepted " : "rejected ") << c.bounds << " staff " << c.staff_index << " pos "
       << c.continuous_position << " len " << c.length << " thick " << c.thickness << " slope " << c.slope << " "
       << c.rejection << "\n";
  }
  return os.str();
}

std::string dumpHeads(const SymbolGraph& g) {
  std::ostringstream os;
  for (const auto* h : g.ofType(SymbolType::kNotehead)) {
    os << "head " << h->id.str() << " " << h->bounds << " " << h->subtype << " staff " << h->staff_index << " status "
       << static_cast<int>(h->status) << "\n";
  }
  return os.str();
}

DetectionScore scoreLedgers(const LabeledScore& s, const SymbolGraph& g) {
  return matchObjects(ledgerTruth(s), ledgerDetections(g), 0.4 * s.staves[0].spacing, 0.3);
}

/// Recognised notehead nearest a ground-truth notehead (nullptr if none
/// within half an interline).
const MusicalSymbol* headAt(const SymbolGraph& g, const GtSymbol& truth, double d) {
  const MusicalSymbol* best = nullptr;
  double bestD = 0.5 * d;
  for (const auto* h : g.ofType(SymbolType::kNotehead)) {
    const double dist = cv::norm(h->center - truth.center);
    if (dist < bestD) {
      bestD = dist;
      best = h;
    }
  }
  return best;
}

std::vector<SymbolId> ledgersOf(const SymbolGraph& g, const SymbolId& head) {
  std::vector<SymbolId> out;
  for (const auto& r : g.relationships()) {
    if (r.kind == RelationshipKind::kLedgerLineNotehead && r.to == head) out.push_back(r.from);
  }
  return out;
}

std::vector<SymbolId> headsOf(const SymbolGraph& g, const SymbolId& ledger) {
  std::vector<SymbolId> out;
  for (const auto& r : g.relationships()) {
    if (r.kind == RelationshipKind::kLedgerLineNotehead && r.from == ledger) out.push_back(r.to);
  }
  return out;
}

/// A page with notes above and below staff 0 (steps in the builder's
/// top-down convention) and a few filled notes inside the staff (reference
/// head size).
LabeledScore notesPage(int spacing, const std::vector<std::pair<int, std::string>>& notes, int staves = 2) {
  LabeledScoreBuilder b(pageOptions(spacing, staves));
  int x = 5 * spacing;
  for (int step : {3, 5, 4}) {
    b.note(0, x, step, "filled", step > 4 ? 1 : -1);
    x += 4 * spacing;
  }
  for (const auto& [step, head] : notes) {
    const int dir = head == "whole" ? 0 : (step < 4 ? -1 : 1);
    b.note(0, x, step, head, dir);
    x += 4 * spacing;
  }
  return b.finish();
}

int positionOf(int step) { return 8 - step; }

/// Removes every ledger line from the scan except where it crosses a
/// notehead (which stays intact).
void eraseLedgersOutsideHeads(LabeledScore& s) {
  for (const auto* g : s.of(GtKind::kOther, "ledger")) {
    for (int x = g->box.x; x < g->box.br().x; ++x) {
      bool inHead = false;
      for (const auto* h : s.of(GtKind::kNotehead)) {
        inHead = inHead || (x >= h->box.x && x < h->box.br().x && (h->box & g->box).area() > 0);
      }
      if (!inHead) s.image(cv::Rect(x, g->box.y, 1, g->box.height)).setTo(255);
    }
  }
}

}  // namespace

// --- position convention --------------------------------------------------------------

TEST(LedgerGeometry, PositionConventionAndRequiredLedgers) {
  EXPECT_TRUE(isLedgerPosition(10));
  EXPECT_TRUE(isLedgerPosition(12));
  EXPECT_TRUE(isLedgerPosition(-2));
  EXPECT_TRUE(isLedgerPosition(-4));
  EXPECT_FALSE(isLedgerPosition(8));
  EXPECT_FALSE(isLedgerPosition(0));
  EXPECT_FALSE(isLedgerPosition(11));
  EXPECT_FALSE(isLedgerPosition(-3));
  EXPECT_TRUE(requiredLedgerPositions(9).empty());
  EXPECT_TRUE(requiredLedgerPositions(-1).empty());
  EXPECT_TRUE(requiredLedgerPositions(4).empty());
  EXPECT_EQ(requiredLedgerPositions(10), (std::vector<int>{10}));
  EXPECT_EQ(requiredLedgerPositions(11), (std::vector<int>{10}));
  EXPECT_EQ(requiredLedgerPositions(12), (std::vector<int>{10, 12}));
  EXPECT_EQ(requiredLedgerPositions(-2), (std::vector<int>{-2}));
  EXPECT_EQ(requiredLedgerPositions(-3), (std::vector<int>{-2}));
  EXPECT_EQ(requiredLedgerPositions(-6), (std::vector<int>{-2, -4, -6}));
  EXPECT_EQ(quantizePosition(9.6), 10);
  EXPECT_EQ(quantizePosition(-2.4), -2);
}

TEST(LedgerGeometry, StaffPositionsFollowTheBottomUpConvention) {
  LabeledScoreBuilder b(pageOptions(20, 1));
  const auto s = b.finish();
  const auto page = runPhase1(s.image);
  ASSERT_EQ(page.staves.staves.size(), 1u);
  const Staff& st = page.staves.staves[0];
  const double x = (st.geometry.left + st.geometry.right) / 2.0;
  const auto& truth = s.staves[0];
  // Bottom line 0, middle line 4, top line 8.
  EXPECT_NEAR(staffPosition(st, Point(x, truth.lineCenter(4))), 0.0, 0.15);
  EXPECT_NEAR(staffPosition(st, Point(x, truth.lineCenter(2))), 4.0, 0.15);
  EXPECT_NEAR(staffPosition(st, Point(x, truth.lineCenter(0))), 8.0, 0.15);
  // Spaces and ledger positions outside.
  EXPECT_NEAR(staffPosition(st, Point(x, truth.lineCenter(4) - truth.spacing / 2.0)), 1.0, 0.15);
  EXPECT_NEAR(staffPosition(st, Point(x, truth.lineCenter(0) - truth.spacing)), 10.0, 0.15);
  EXPECT_NEAR(staffPosition(st, Point(x, truth.lineCenter(0) - 2 * truth.spacing)), 12.0, 0.15);
  EXPECT_NEAR(staffPosition(st, Point(x, truth.lineCenter(4) + truth.spacing / 2.0)), -1.0, 0.15);
  EXPECT_NEAR(staffPosition(st, Point(x, truth.lineCenter(4) + truth.spacing)), -2.0, 0.15);
  EXPECT_NEAR(staffPosition(st, Point(x, truth.lineCenter(4) + 2 * truth.spacing)), -4.0, 0.15);
  for (int p : {-6, -4, -2, -1, 0, 3, 8, 9, 10, 14}) {
    EXPECT_NEAR(staffPosition(st, Point(x, yForPosition(st, p, x))), p, 1e-6) << p;
  }
}

// --- detection ------------------------------------------------------------------------------

TEST(LedgerDetection, LedgerLinesAboveAndBelowTheStaff) {
  // Above: positions 10, 11, 12, 14; below: -2, -3, -4, -6.
  const auto s = notesPage(20, {{-2, "filled"}, {-3, "filled"}, {-4, "filled"}, {-6, "filled"},
                                {10, "filled"}, {11, "filled"}, {12, "filled"}, {14, "filled"}});
  const auto r = recognize(s.image);
  const auto sc = scoreLedgers(s, r.graph());
  EXPECT_EQ(sc.fn, 0) << describe(sc);
  EXPECT_EQ(sc.fp, 0) << describe(sc);
  int above = 0, below = 0;
  for (const auto* l : r.graph().ofType(SymbolType::kLedgerLine)) {
    const int pos = static_cast<int>(l->attribute("position", 0));
    EXPECT_TRUE(isLedgerPosition(pos)) << l->id.str() << " " << pos;
    EXPECT_EQ(l->staff_index, 0);
    EXPECT_LE(std::abs(l->attribute("residual", 1)), 0.3) << l->id.str();
    EXPECT_EQ(l->subtype, pos > 0 ? "above" : "below");
    EXPECT_EQ(l->origin, SymbolOrigin::kAutomatic);
    EXPECT_GT(l->confidence, 0.5);
    EXPECT_EQ(l->status, RecognitionStatus::kRecognized);
    EXPECT_FALSE(headsOf(r.graph(), l->id).empty()) << l->id.str();
    (pos > 0 ? above : below)++;
  }
  EXPECT_EQ(above, 1 + 1 + 2 + 3);
  EXPECT_EQ(below, 1 + 1 + 2 + 3);
  EXPECT_TRUE(r.graph().consistent());
  for (const auto& i : validateGraph(r.graph(), static_cast<int>(r.page.staves.staves.size()))) {
    EXPECT_NE(i.severity, GraphIssue::Severity::kError) << i.message;
  }
}

TEST(LedgerDetection, MultipleLedgerLinesForOneNoteAndNotesBetweenThem) {
  const auto s = notesPage(20, {{-6, "filled"}, {-3, "filled"}, {13, "filled"}});
  const auto r = recognize(s.image);
  const double d = s.staves[0].spacing;
  const auto heads = s.of(GtKind::kNotehead);
  std::map<int, std::size_t> expected{{-6, 3}, {-3, 1}, {13, 2}};
  for (const auto* t : heads) {
    if (!expected.contains(t->reference_step)) continue;
    const MusicalSymbol* h = headAt(r.graph(), *t, d);
    ASSERT_NE(h, nullptr) << t->reference_step;
    const auto ls = ledgersOf(r.graph(), h->id);
    EXPECT_EQ(ls.size(), expected[t->reference_step]) << "step " << t->reference_step;
    std::set<int> positions;
    for (const auto& id : ls) positions.insert(static_cast<int>(r.graph().find(id)->attribute("position", 0)));
    const auto req = requiredLedgerPositions(positionOf(t->reference_step));
    EXPECT_EQ(positions, std::set<int>(req.begin(), req.end())) << "step " << t->reference_step;
  }
}

TEST(LedgerDetection, ChordsShareLedgerLines) {
  LabeledScoreBuilder b(pageOptions(20, 1));
  for (int x : {100, 180, 260}) b.note(0, x, 4, "filled", 1);
  b.chord(0, 400, {-2, -4}, "filled", -1);        // positions 10 and 12
  b.chord(0, 560, {-3, -4}, "filled", -1);        // a second: heads on both sides of the stem
  b.chord(0, 720, {10, 12, 14}, "filled", 1);     // three heads below the staff
  const auto s = b.finish();
  const auto r = recognize(s.image);
  const auto sc = scoreLedgers(s, r.graph());
  EXPECT_EQ(sc.fn, 0) << describe(sc) << "\n" << dumpLedgers(ledgerTruth(s), sc, r);
  EXPECT_EQ(sc.fp, 0) << describe(sc);
  // Ledger 10 of the first chord supports both heads; -2 of the last chord all three.
  int shared = 0;
  for (const auto* l : r.graph().ofType(SymbolType::kLedgerLine)) {
    const auto hs = headsOf(r.graph(), l->id);
    const int pos = static_cast<int>(l->attribute("position", 0));
    if (hs.size() >= 2) ++shared;
    if (pos == -2 && l->center.x > 650) {
      EXPECT_EQ(hs.size(), 3u);
    }
    if (pos == -6) {
      EXPECT_EQ(hs.size(), 1u);
    }
  }
  EXPECT_GE(shared, 4);  // 10 (chord 1), 10 and 12 (the second), -2 and -4 (chord 3)
  // Many-to-many relationships stay unique.
  std::set<std::pair<SymbolId, SymbolId>> seen;
  for (const auto& rel : r.graph().relationships()) {
    if (rel.kind != RelationshipKind::kLedgerLineNotehead) continue;
    EXPECT_TRUE(seen.emplace(rel.from, rel.to).second);
    EXPECT_EQ(r.graph().find(rel.from)->type, SymbolType::kLedgerLine);
    EXPECT_EQ(r.graph().find(rel.to)->type, SymbolType::kNotehead);
  }
}

TEST(LedgerDetection, FilledAndHollowNoteheads) {
  const auto s = notesPage(20, {{-2, "half"}, {-4, "half"}, {-3, "whole"}, {12, "whole"}, {11, "half"}, {-2, "filled"}});
  const auto r = recognize(s.image);
  const auto sc = scoreLedgers(s, r.graph());
  EXPECT_EQ(sc.fn, 0) << describe(sc) << "\n" << dumpLedgers(ledgerTruth(s), sc, r);
  EXPECT_EQ(sc.fp, 0) << describe(sc);
  for (const auto* l : r.graph().ofType(SymbolType::kLedgerLine)) {
    EXPECT_FALSE(headsOf(r.graph(), l->id).empty()) << l->id.str();
  }
}

class LedgerScale : public ::testing::TestWithParam<int> {};

TEST_P(LedgerScale, DifferentStaffSpacingAndResolution) {
  const int spacing = GetParam();
  const auto s = notesPage(spacing, {{-2, "filled"}, {-5, "filled"}, {11, "filled"}, {14, "half"}, {-4, "whole"}});
  const auto r = recognize(s.image);
  const auto sc = scoreLedgers(s, r.graph());
  EXPECT_GE(sc.recall(), 0.99) << spacing << ": " << describe(sc) << "\n" << dumpLedgers(ledgerTruth(s), sc, r)
                               << dumpHeads(r.graph());
  EXPECT_GE(sc.precision(), 0.99) << spacing << ": " << describe(sc);
  // Positions do not depend on the resolution.
  const auto geo = buildExtendedStaffGeometry(r.graph(), r.page.staves, r.page.deskew.transform, 0);
  const double d = s.staves[0].spacing;
  for (const auto* t : s.of(GtKind::kNotehead)) {
    const MusicalSymbol* h = headAt(r.graph(), *t, d);
    if (!h) continue;
    const auto* n = geo.notehead(h->id);
    ASSERT_NE(n, nullptr);
    EXPECT_EQ(n->position, positionOf(t->reference_step)) << spacing << " step " << t->reference_step;
  }
}

INSTANTIATE_TEST_SUITE_P(Spacings, LedgerScale, ::testing::Values(12, 16, 20, 28, 36));

TEST(LedgerDetection, CurvedStaffGeometry) {
  SyntheticScoreOptions o;
  o.waviness = 3.0;
  o.staves = 4;
  o.seed = 7;
  const auto s = generateScore(o);
  ASSERT_FALSE(s.ledger_lines.empty());
  // As in the staff-detection tests, deskewing is off for wavy pages (the
  // waviness itself is what the ledger detector must follow).
  PipelineConfig pc;
  pc.deskew_enabled = false;
  const auto r = recognize(s.image, {}, pc);
  ASSERT_EQ(r.page.staves.staves.size(), 4u);
  std::vector<LabeledBox> truth;
  for (std::size_t i = 0; i < s.ledger_lines.size(); ++i) {
    const auto& b = s.ledger_lines[i];
    truth.push_back({b, Point(b.x + (b.width - 1) / 2.0, b.y + (b.height - 1) / 2.0), "ledger", static_cast<int>(i)});
  }
  const auto sc = matchObjects(truth, ledgerDetections(r.graph()), 0.4 * o.spacing, 0.3);
  EXPECT_GE(sc.recall(), 0.9) << describe(sc) << "\n" << dumpLedgers(truth, sc, r).substr(0, 3000);
  EXPECT_GE(sc.precision(), 0.95) << describe(sc);
}

// --- false positives -----------------------------------------------------------------------

TEST(LedgerDetection, RejectsHorizontalStrokesThatAreNotLedgerLines) {
  LabeledScoreBuilder b(pageOptions(20, 2));
  for (int x : {100, 180, 260}) b.note(0, x, 4, "filled", 1);
  b.note(0, 360, -1, "filled", -1);  // space above the staff: no ledger line
  b.note(0, 460, 9, "filled", 1);    // space below the staff: no ledger line
  b.beamGroup(0, {600, 680, 760}, {3, 2, 3}, {1, 1, 1}, 1);  // stems up: the beam lies at ledger heights
  b.rest(0, 880, "whole", -4);       // a whole rest outside the staff
  b.text(cv::Point(1000, 70), "Allegro", 0.9, 2);
  auto s = b.finish();
  const auto& st = s.staves[0];
  const int d = st.spacing;
  // Tenuto mark above the head in the space above the staff (position ~10.8).
  cv::line(s.image, {350, static_cast<int>(st.lineCenter(0) - 1.4 * d)}, {372, static_cast<int>(st.lineCenter(0) - 1.4 * d)},
           0, 2);
  // Text underline at a ledger position, far from notes.
  const int yu = static_cast<int>(std::lround(st.lineCenter(4) + d));
  cv::line(s.image, {1000, yu}, {1000 + 7 * d, yu}, 0, 2);
  // A lone dash at the first ledger position, no note near it.
  const int yl = static_cast<int>(std::lround(st.lineCenter(0) - d));
  cv::line(s.image, {1150, yl}, {1150 + 2 * d, yl}, 0, 2);
  const auto r = recognize(s.image);
  EXPECT_EQ(r.graph().count(SymbolType::kLedgerLine), 0u) << dumpLedgers({}, DetectionScore{}, r);
  const auto& cands = r.page.recognition.ledger_lines.candidates;
  EXPECT_FALSE(cands.empty());
  std::map<std::string, int> reasons;
  for (const auto& c : cands) {
    EXPECT_FALSE(c.accepted);
    ++reasons[c.rejection];
  }
  EXPECT_GE(reasons["no_notehead"] + reasons["too_long"] + reasons["off_position"], 2);
}

// --- missing evidence and extended geometry --------------------------------------------------

TEST(ExtendedStaffGeometry, MissingLedgerEvidenceIsInferredNotObserved) {
  LabeledScoreBuilder b(pageOptions(20, 1));
  for (int x : {100, 180, 260}) b.note(0, x, 4, "filled", 1);
  const int head = b.note(0, 420, -4, "whole", 0);  // position 12: ledgers 10 and 12
  auto s = b.finish();
  // Erase the inner ledger line (position 10) from the scan.
  for (const auto* g : s.of(GtKind::kOther, "ledger")) {
    if (std::abs(g->box.y - (s.staves[0].line_top[0] - s.staves[0].spacing)) <= 2) s.image(g->box).setTo(255);
  }
  const auto r = recognize(s.image);
  const MusicalSymbol* h = headAt(r.graph(), s.at(head), 20);
  ASSERT_NE(h, nullptr);
  const auto geo = buildExtendedStaffGeometry(r.graph(), r.page.staves, r.page.deskew.transform, 0);
  const auto* n = geo.notehead(h->id);
  ASSERT_NE(n, nullptr);
  EXPECT_EQ(n->position, 12);
  ASSERT_EQ(n->required_ledgers.size(), 2u);
  EXPECT_EQ(n->required_ledgers[0].position, 10);
  EXPECT_EQ(n->required_ledgers[0].evidence, LedgerEvidence::kInferred);
  EXPECT_FALSE(n->required_ledgers[0].ledger.has_value());
  EXPECT_EQ(n->required_ledgers[1].position, 12);
  EXPECT_EQ(n->required_ledgers[1].evidence, LedgerEvidence::kDetected);
  EXPECT_GE(n->uncertainty, 0.3);
  EXPECT_EQ(n->reference, "ledger_line");
  // The inferred position is never reported as a physical line.
  for (const auto& l : geo.ledger_lines) EXPECT_NE(l.position, 10);
  ASSERT_EQ(geo.staves.size(), 1u);
  EXPECT_EQ(geo.staves[0].inferred_ledger_positions, (std::vector<int>{10}));
  EXPECT_EQ(geo.staves[0].observed_ledger_positions, (std::vector<int>{12}));
  // Exports mark the inferred position.
  auto json = parseJson(ledgerLineAssociationsToJson(r.graph(), geo));
  ASSERT_TRUE(json.ok());
  bool inferred = false;
  for (const auto& nh : (*json)["noteheads"].items()) {
    for (const auto& rl : nh["required_ledgers"].items()) {
      if (rl["evidence"].asString() == "inferred") {
        inferred = true;
        EXPECT_FALSE(rl["physically_observed"].asBool(true));
      }
    }
  }
  EXPECT_TRUE(inferred);
}

TEST(ExtendedStaffGeometry, ContinuousAndQuantisedPositionsWithResiduals) {
  const auto s = notesPage(20, {{-2, "filled"}, {-5, "filled"}, {-7, "filled"}, {9, "filled"}, {13, "filled"}, {16, "filled"}});
  const auto r = recognize(s.image);
  const auto geo = buildExtendedStaffGeometry(r.graph(), r.page.staves, r.page.deskew.transform, 0);
  int checked = 0;
  for (const auto* t : s.of(GtKind::kNotehead)) {
    const MusicalSymbol* h = headAt(r.graph(), *t, 20);
    ASSERT_NE(h, nullptr) << t->reference_step;
    const auto* n = geo.notehead(h->id);
    ASSERT_NE(n, nullptr);
    EXPECT_EQ(n->staff_index, 0);
    EXPECT_EQ(n->position, positionOf(t->reference_step)) << t->reference_step;
    EXPECT_NEAR(n->continuous_position, positionOf(t->reference_step), 0.35);
    EXPECT_NEAR(n->residual, n->continuous_position - n->position, 1e-9);
    EXPECT_LT(n->uncertainty, 0.7);
    if (n->position < 0) {
      EXPECT_EQ(n->required_ledgers.size(), static_cast<std::size_t>(-n->position / 2));
    }
    ++checked;
  }
  EXPECT_EQ(checked, 9);
  const std::string json = extendedStaffGeometryToJson(geo);
  auto parsed = parseJson(json);
  ASSERT_TRUE(parsed.ok());
  EXPECT_EQ((*parsed)["format"].asString(), "navasync.extended_staff_geometry/1");
  EXPECT_EQ((*parsed)["noteheads"].items().size(), 9u);
  ASSERT_FALSE((*parsed)["staves"].items().empty());
  EXPECT_LE((*parsed)["staves"].items()[0]["min_position"].asInt(), -8);
}

// --- staff assignment ---------------------------------------------------------------------

namespace {

/// Two staves 4 interlines apart (piano-like) with notes between them.
LabeledScoreBuilder closeStaves() {
  auto o = pageOptions(20, 2);
  o.staff_distance = 8 * 20;  // top line to top line: a 4-interline gap
  LabeledScoreBuilder b(o);
  for (int x : {100, 180, 260}) {
    b.note(0, x, 4, "filled", 1);
    b.note(1, x, 4, "filled", 1);
  }
  return b;
}

}  // namespace

TEST(StaffAssignment, LedgerEvidenceBeatsTheNearestStaff) {
  auto b = closeStaves();
  // Staff 0, step 14 (position -6, three ledger lines): one interline above
  // staff 1, three below staff 0.
  const int far = b.headsOf(b.note(0, 500, 14, "filled", 1)).front();
  const auto s = b.finish();
  const auto r = recognize(s.image);
  const MusicalSymbol* h = headAt(r.graph(), s.at(far), 20);
  ASSERT_NE(h, nullptr);
  EXPECT_EQ(nearestStaff(r.page.staves, h->center), 1);  // the naive answer
  EXPECT_EQ(h->staff_index, 0);
  const auto geo = buildExtendedStaffGeometry(r.graph(), r.page.staves, r.page.deskew.transform, 0);
  const auto* n = geo.notehead(h->id);
  ASSERT_NE(n, nullptr);
  EXPECT_EQ(n->staff_index, 0);
  EXPECT_EQ(n->assignment, StaffAssignmentStatus::kAutomatic);
  EXPECT_EQ(n->position, -6);
  ASSERT_GE(n->candidates.size(), 2u);
  EXPECT_EQ(n->candidates[0].staff_index, 0);
  EXPECT_EQ(n->candidates[0].ledgers_found, 3);
  EXPECT_EQ(ledgersOf(r.graph(), h->id).size(), 3u);
  for (const auto& l : ledgersOf(r.graph(), h->id)) EXPECT_EQ(r.graph().find(l)->staff_index, 0);
}

TEST(StaffAssignment, AmbiguousNoteBetweenStavesKeepsAlternatives) {
  auto b = closeStaves();
  // Midway: staff 0 position -4 = staff 1 position 12, both need two ledger
  // lines; the ledger lines are erased so no evidence decides.
  const int mid = b.headsOf(b.note(0, 500, 12, "filled", -1)).front();
  auto s = b.finish();
  eraseLedgersOutsideHeads(s);
  const auto r = recognize(s.image);
  const MusicalSymbol* h = headAt(r.graph(), s.at(mid), 20);
  ASSERT_NE(h, nullptr);
  const auto geo = buildExtendedStaffGeometry(r.graph(), r.page.staves, r.page.deskew.transform, 0);
  const auto* n = geo.notehead(h->id);
  ASSERT_NE(n, nullptr);
  EXPECT_EQ(n->assignment, StaffAssignmentStatus::kAmbiguous);
  ASSERT_GE(n->candidates.size(), 2u);
  std::set<int> staves{n->candidates[0].staff_index, n->candidates[1].staff_index};
  EXPECT_EQ(staves, (std::set<int>{0, 1}));
  EXPECT_GE(n->uncertainty, 0.5);
  const auto& amb = r.page.recognition.ledger_lines.ambiguous_noteheads;
  EXPECT_NE(std::find(amb.begin(), amb.end(), h->id), amb.end());
  auto report = parseJson(staffAssignmentReportToJson(geo));
  ASSERT_TRUE(report.ok());
  EXPECT_GE((*report)["counts"]["ambiguous"].asInt(), 1);
}

TEST(StaffAssignment, GrandStaffNotesBetweenStavesFollowTheirLedgerLines) {
  auto b = closeStaves();
  const int low = b.headsOf(b.note(0, 460, 11, "filled", 1)).front();    // staff 0 position -3 (ledger -2)
  const int high = b.headsOf(b.note(1, 620, -3, "filled", -1)).front();  // staff 1 position 11 (ledger 10)
  const auto s = b.finish();
  const auto r = recognize(s.image);
  const auto geo = buildExtendedStaffGeometry(r.graph(), r.page.staves, r.page.deskew.transform, 0);
  const MusicalSymbol* hl = headAt(r.graph(), s.at(low), 20);
  const MusicalSymbol* hh = headAt(r.graph(), s.at(high), 20);
  ASSERT_TRUE(hl && hh);
  EXPECT_EQ(geo.notehead(hl->id)->staff_index, 0);
  EXPECT_EQ(geo.notehead(hl->id)->position, -3);
  EXPECT_EQ(geo.notehead(hh->id)->staff_index, 1);
  EXPECT_EQ(geo.notehead(hh->id)->position, 11);
  for (const auto& l : geo.ledger_lines) {
    EXPECT_TRUE(l.position == -2 || l.position == 10) << l.id.str() << " " << l.position;
    EXPECT_EQ(l.staff_index, l.position == -2 ? 0 : 1);
  }
}

TEST(StaffAssignment, ManualStaffAssignmentIsRespected) {
  auto b = closeStaves();
  const int far = b.headsOf(b.note(0, 500, 14, "filled", 1)).front();
  const auto s = b.finish();
  const auto r = recognize(s.image);
  const MusicalSymbol* h = headAt(r.graph(), s.at(far), 20);
  ASSERT_NE(h, nullptr);
  CorrectionEditor ed(r.graph(), {0, r.page.deskew.transform, r.page.staves});
  const std::string req = R"({"label":"Staff","operations":[{"op":"update","id":")" + h->id.str() +
                          R"(","staff_index":1,"verified":true}]})";
  ASSERT_TRUE(applyEditRequest(ed, req).ok());
  const auto geo = buildExtendedStaffGeometry(ed.graph(), r.page.staves, r.page.deskew.transform, 0);
  const auto* n = geo.notehead(h->id);
  EXPECT_EQ(n->staff_index, 1);
  EXPECT_EQ(n->assignment, StaffAssignmentStatus::kManual);
  // A re-detection keeps the user's staff.
  auto det = LedgerLineDetector().detect(r.input, ed.graph());
  ASSERT_TRUE(det.ok());
  for (const auto& ra : det->reassignments) EXPECT_NE(ra.notehead, h->id);
}

// --- manual correction ----------------------------------------------------------------------

namespace {

struct Corrected {
  LabeledScore score;
  Run run;
};

Corrected correctionPage() {
  LabeledScoreBuilder b(pageOptions(20, 1));
  for (int x : {100, 180, 260}) b.note(0, x, 4, "filled", 1);
  Corrected c;
  b.note(0, 420, -4, "filled", -1);  // position 12
  b.note(0, 600, 11, "filled", 1);              // position -3
  c.score = b.finish();
  c.run = recognize(c.score.image);
  return c;
}

std::string addLedgerRequest(const BoundingBox& box, const SymbolId& head) {
  return R"({"label":"Add ledger line","operations":[{"op":"add","type":"ledger_line","bounds":{"x":)" +
         std::to_string(box.x) + R"(,"y":)" + std::to_string(box.y) + R"(,"width":)" + std::to_string(box.width) +
         R"(,"height":)" + std::to_string(box.height) + R"(},"staff_index":0,"allow_duplicate":true},
         {"op":"relate","from":"$0","to":")" + head.str() + R"(","kind":"ledger_line_notehead"}]})";
}

}  // namespace

TEST(LedgerCorrection, AddMoveResizeVerifyDeleteWithUndoRedo) {
  auto c = correctionPage();
  const auto& r = c.run;
  const GtSymbol* truth = nullptr;
  for (const auto* t : c.score.of(GtKind::kNotehead)) {
    if (t->reference_step == -4) truth = t;
  }
  ASSERT_NE(truth, nullptr);
  const MusicalSymbol* h = headAt(r.graph(), *truth, 20);
  ASSERT_NE(h, nullptr);
  CorrectionEditor ed(r.graph(), {0, r.page.deskew.transform, r.page.staves});
  const std::size_t before = ed.graph().count(SymbolType::kLedgerLine);
  // Forced manual addition at position 14 (no ink there).
  const Staff& st = r.page.staves.staves[0];
  const int y14 = static_cast<int>(std::lround(yForPosition(st, 14, h->center.x)));
  const BoundingBox box(h->bounds.x - 7, y14 - 1, h->bounds.width + 14, 2);
  auto added = applyEditRequest(ed, addLedgerRequest(box, h->id));
  ASSERT_TRUE(added.ok()) << added.error().describe();
  ASSERT_EQ(added->added.size(), 1u);
  const SymbolId gid = added->added[0];
  EXPECT_EQ(gid.type, SymbolType::kLedgerLine);
  EXPECT_GT(gid.index, kManualIdBase);
  const MusicalSymbol* g = ed.graph().find(gid);
  ASSERT_NE(g, nullptr);
  EXPECT_EQ(g->origin, SymbolOrigin::kManual);
  EXPECT_EQ(static_cast<int>(g->attribute("position", 0)), 14);
  EXPECT_EQ(g->subtype, "above");
  EXPECT_TRUE(ed.graph().hasRelationship(gid, h->id, RelationshipKind::kLedgerLineNotehead));
  EXPECT_EQ(ed.graph().count(SymbolType::kLedgerLine), before + 1);
  // The head (position 12) does not need a ledger line at 14: flagged.
  auto warn = ledgerLineWarnings(ed.graph(), r.page.staves, *g);
  EXPECT_TRUE(std::any_of(warn.begin(), warn.end(), [](const std::string& w) { return w.find("does not need") != std::string::npos; }));
  {
    const auto geo = buildExtendedStaffGeometry(ed.graph(), r.page.staves, r.page.deskew.transform, 0);
    EXPECT_EQ(geo.ledgerLine(gid)->evidence, LedgerEvidence::kManual);
  }
  // Move it down to position 12 (on top of the detected one) and resize it.
  const int y12 = static_cast<int>(std::lround(yForPosition(st, 12, h->center.x)));
  const std::string move = R"({"label":"Move","operations":[{"op":"update","id":")" + gid.str() +
                           R"(","bounds":{"x":)" + std::to_string(box.x - 10) + R"(,"y":)" + std::to_string(y12 - 1) +
                           R"(,"width":)" + std::to_string(box.width + 20) + R"(,"height":2}}]})";
  ASSERT_TRUE(applyEditRequest(ed, move).ok());
  g = ed.graph().find(gid);
  EXPECT_EQ(static_cast<int>(g->attribute("position", 0)), 12);
  EXPECT_NEAR(g->attribute("right_x", 0) - g->attribute("left_x", 0), box.width + 20 - 1, 1.0);
  EXPECT_TRUE(ledgerLineWarnings(ed.graph(), r.page.staves, *g).empty());
  // Verify.
  ASSERT_TRUE(applyEditRequest(ed, R"({"label":"Verify","operations":[{"op":"update","id":")" + gid.str() +
                                       R"(","verified":true}]})")
                  .ok());
  EXPECT_TRUE(ed.graph().find(gid)->verified);
  // Remove the association, then delete.
  ASSERT_TRUE(applyEditRequest(ed, R"({"label":"Unlink","operations":[{"op":"unrelate","a":")" + gid.str() +
                                       R"(","b":")" + h->id.str() + R"(","kind":"ledger_line_notehead"}]})")
                  .ok());
  EXPECT_FALSE(ed.graph().hasRelationship(gid, h->id, RelationshipKind::kLedgerLineNotehead));
  ASSERT_TRUE(applyEditRequest(ed, R"({"label":"Delete","operations":[{"op":"delete","id":")" + gid.str() + R"("}]})").ok());
  EXPECT_EQ(ed.graph().find(gid), nullptr);
  // Undo everything back to the addition, then redo.
  for (const char* label : {"Delete", "Unlink", "Verify", "Move"}) {
    auto u = ed.undo();
    ASSERT_TRUE(u.ok());
    EXPECT_EQ(*u, label);
  }
  ASSERT_NE(ed.graph().find(gid), nullptr);
  EXPECT_EQ(static_cast<int>(ed.graph().find(gid)->attribute("position", 0)), 14);
  EXPECT_TRUE(ed.graph().hasRelationship(gid, h->id, RelationshipKind::kLedgerLineNotehead));
  ASSERT_TRUE(ed.undo().ok());
  EXPECT_EQ(ed.graph().find(gid), nullptr);
  EXPECT_EQ(ed.graph().count(SymbolType::kLedgerLine), before);
  for (int i = 0; i < 5; ++i) ASSERT_TRUE(ed.redo().ok());
  EXPECT_EQ(ed.graph().find(gid), nullptr);  // deleted again
  EXPECT_TRUE(ed.graph().consistent());
}

TEST(LedgerCorrection, AssociateDetectedLedgerLineAndRefuseInvalidLinks) {
  auto c = correctionPage();
  const auto& r = c.run;
  CorrectionEditor ed(r.graph(), {0, r.page.deskew.transform, r.page.staves});
  const auto ledgers = ed.graph().ofType(SymbolType::kLedgerLine);
  ASSERT_FALSE(ledgers.empty());
  const SymbolId gid = ledgers.front()->id;
  const auto heads = headsOf(ed.graph(), gid);
  ASSERT_FALSE(heads.empty());
  // Remove and re-create the association (suggested by suggestLinks).
  ASSERT_TRUE(applyEditRequest(ed, R"({"operations":[{"op":"unrelate","a":")" + gid.str() + R"(","b":")" +
                                       heads[0].str() + R"("}]})")
                  .ok());
  auto sug = suggestLinks(r.page.staves, ed.graph(), gid);
  ASSERT_TRUE(sug.ok());
  EXPECT_TRUE(std::any_of(sug->links.begin(), sug->links.end(), [&](const ProposedLink& l) {
    return l.other == heads[0] && l.kind == RelationshipKind::kLedgerLineNotehead && l.new_is_from;
  }));
  ASSERT_TRUE(applyEditRequest(ed, R"({"operations":[{"op":"relate","from":")" + gid.str() + R"(","to":")" +
                                       heads[0].str() + R"("}]})")
                  .ok());
  const auto* rel = [&]() -> const SymbolRelationship* {
    for (const auto& x : ed.graph().relationships()) {
      if (x.from == gid && x.to == heads[0]) return &x;
    }
    return nullptr;
  }();
  ASSERT_NE(rel, nullptr);
  EXPECT_TRUE(rel->manual);
  // Duplicate and incompatible relationships are refused.
  EXPECT_FALSE(applyEditRequest(ed, R"({"operations":[{"op":"relate","from":")" + gid.str() + R"(","to":")" +
                                        heads[0].str() + R"("}]})")
                   .ok());
  const auto* stem = ed.graph().ofType(SymbolType::kStem).front();
  EXPECT_FALSE(applyEditRequest(ed, R"({"operations":[{"op":"relate","from":")" + gid.str() + R"(","to":")" +
                                        stem->id.str() + R"(","kind":"ledger_line_notehead"}]})")
                   .ok());
  EXPECT_FALSE(applyEditRequest(ed, R"({"operations":[{"op":"add","type":"ledger_line","bounds":{"x":10,"y":10,"width":30,"height":2},"staff_index":7}]})")
                   .ok());
  EXPECT_TRUE(ed.graph().consistent());
}

TEST(LedgerCorrection, AssistedProposalSnapsToInkOrForcesAddition) {
  auto c = correctionPage();
  const auto& r = c.run;
  const auto* l = r.graph().ofType(SymbolType::kLedgerLine).front();
  // A click slightly off a detected ledger line snaps to it.
  auto p = proposeLedgerLine(r.input, SymbolGraph(), Point(l->center.x + 3, l->center.y + 4),
                             Point(l->center.x + 3, l->center.y + 4));
  ASSERT_TRUE(p.ok()) << p.error().describe();
  EXPECT_EQ(p->method, "ink");
  EXPECT_NEAR(p->symbol.center.y, l->center.y, 1.5);
  EXPECT_EQ(static_cast<int>(p->symbol.attribute("position", 0)), static_cast<int>(l->attribute("position", 0)));
  // With the current graph it suggests its noteheads and reports the duplicate.
  auto q = proposeLedgerLine(r.input, r.graph(), Point(l->center.x, l->center.y), Point(l->center.x, l->center.y));
  ASSERT_TRUE(q.ok());
  EXPECT_FALSE(q->links.empty());
  EXPECT_FALSE(q->duplicates.empty());
  // Far from any ink: forced addition at the expected height.
  const Staff& st = r.page.staves.staves[0];
  const double x = 1000;
  auto f = proposeLedgerLine(r.input, r.graph(), Point(x, yForPosition(st, 12, x) + 3), Point(x + 40, yForPosition(st, 12, x) + 3));
  ASSERT_TRUE(f.ok());
  EXPECT_EQ(f->method, "none");
  EXPECT_EQ(static_cast<int>(f->symbol.attribute("position", 0)), 12);
  EXPECT_NEAR(f->symbol.center.y, yForPosition(st, 12, x + 20), 1.5);
  // Invalid input.
  EXPECT_FALSE(proposeLedgerLine(r.input, r.graph(), Point(-5, 10), Point(-5, 10)).ok());
  EXPECT_FALSE(proposeLedgerLine(r.input, r.graph(), Point(x, 100), Point(x, 100), 9).ok());
}

// --- persistence and reprocessing -------------------------------------------------------------

TEST(LedgerPersistence, CorrectionsSurviveSerialisationAndReprocessing) {
  auto c = correctionPage();
  const auto& r = c.run;
  CorrectionEditor ed(r.graph(), {0, r.page.deskew.transform, r.page.staves});
  const auto ledgers = ed.graph().ofType(SymbolType::kLedgerLine);
  ASSERT_GE(ledgers.size(), 3u);
  const SymbolId deleted = ledgers[0]->id, verified = ledgers[1]->id;
  const BoundingBox deletedBox = ledgers[0]->bounds;
  const MusicalSymbol* head = ed.graph().find(headsOf(ed.graph(), verified).front());
  ASSERT_NE(head, nullptr);
  ASSERT_TRUE(applyEditRequest(ed, R"({"label":"Delete","operations":[{"op":"delete","id":")" + deleted.str() + R"("}]})").ok());
  ASSERT_TRUE(applyEditRequest(ed, R"({"label":"Verify","operations":[{"op":"update","id":")" + verified.str() +
                                       R"(","verified":true}]})")
                  .ok());
  const Staff& st = r.page.staves.staves[0];
  const int y14 = static_cast<int>(std::lround(yForPosition(st, 14, 900)));
  auto add = applyEditRequest(ed, addLedgerRequest(BoundingBox(880, y14 - 1, 40, 2), head->id));
  ASSERT_TRUE(add.ok());
  const SymbolId manual = add->added[0];

  // Round trip through JSON.
  const CorrectionSet set = exportCorrections(ed);
  ASSERT_EQ(set.added.size(), 1u);
  ASSERT_EQ(set.deleted.size(), 1u);
  EXPECT_EQ(set.deleted[0].type, SymbolType::kLedgerLine);
  auto parsed = parseCorrectionSet(correctionSetToJson(set));
  ASSERT_TRUE(parsed.ok()) << parsed.error().describe();
  EXPECT_EQ(parsed->added[0].attribute("position", 0), 14);
  EXPECT_EQ(parsed->relationships_added.size(), set.relationships_added.size());

  // Reprocess the page (a fresh recognition run) and reconcile.
  const auto again = recognize(c.score.image);
  CorrectionEditor fresh(again.graph(), {0, again.page.deskew.transform, again.page.staves});
  const auto summary = reconcileCorrections(fresh, *parsed);
  EXPECT_EQ(summary.rejected, 1);
  EXPECT_EQ(summary.added, 1);
  const auto& g = fresh.graph();
  EXPECT_EQ(g.count(SymbolType::kLedgerLine), ed.graph().count(SymbolType::kLedgerLine));
  // The deleted detection did not reappear.
  for (const auto* l : g.ofType(SymbolType::kLedgerLine)) {
    EXPECT_LT(boxIou(l->bounds, deletedBox), 0.5) << l->id.str();
  }
  int manualCount = 0, verifiedCount = 0;
  for (const auto* l : g.ofType(SymbolType::kLedgerLine)) {
    if (l->origin == SymbolOrigin::kManual) {
      ++manualCount;
      EXPECT_EQ(static_cast<int>(l->attribute("position", 0)), 14);
      EXPECT_FALSE(headsOf(g, l->id).empty());  // its association was restored
    }
    if (l->verified) ++verifiedCount;
  }
  EXPECT_EQ(manualCount, 1);
  EXPECT_EQ(verifiedCount, 1);
  (void)manual;
}

TEST(LedgerPersistence, RecalculationUsesCorrectedNoteheadsAndKeepsDeletions) {
  auto c = correctionPage();
  const auto& r = c.run;
  CorrectionEditor ed(r.graph(), {0, r.page.deskew.transform, r.page.staves});
  const std::size_t total = ed.graph().count(SymbolType::kLedgerLine);
  ASSERT_GE(total, 3u);
  // Delete one ledger line: a redetection must not bring it back.
  const auto* first = ed.graph().ofType(SymbolType::kLedgerLine).front();
  const MusicalSymbol deletedCopy = *first;
  ASSERT_TRUE(applyEditRequest(ed, R"({"operations":[{"op":"delete","id":")" + first->id.str() + R"("}]})").ok());
  auto plan = planLedgerRecalculation(r.input, ed.graph(), {deletedCopy}, true);
  ASSERT_TRUE(plan.ok()) << plan.error().describe();
  EXPECT_EQ(plan->suppressed, 1);
  EXPECT_EQ(plan->removed.size(), total - 1);
  EXPECT_EQ(plan->added.size(), total - 1);
  // Delete a notehead below the staff: its ledger line loses its support.
  const GtSymbol* low = nullptr;
  for (const auto* t : c.score.of(GtKind::kNotehead)) {
    if (t->reference_step == 11) low = t;
  }
  const MusicalSymbol* lowHead = headAt(ed.graph(), *low, 20);
  ASSERT_NE(lowHead, nullptr);
  const MusicalSymbol lowCopy = *lowHead;
  ASSERT_TRUE(applyEditRequest(ed, R"({"operations":[{"op":"delete","id":")" + lowHead->id.str() + R"("}]})").ok());
  plan = planLedgerRecalculation(r.input, ed.graph(), {deletedCopy}, true);
  ASSERT_TRUE(plan.ok());
  // The head's ink is still on the page, so its ledger line stays as an
  // ambiguous, unassociated candidate rather than vanishing.
  ASSERT_EQ(plan->added.size(), total - 1);
  int unsupported = 0;
  for (std::size_t i = 0; i < plan->added.size(); ++i) {
    if (plan->added_noteheads[i].empty()) {
      ++unsupported;
      EXPECT_EQ(plan->added[i].status, RecognitionStatus::kAmbiguous);
      EXPECT_NEAR(plan->added[i].center.x, lowCopy.center.x, 20);
    }
  }
  EXPECT_EQ(unsupported, 1);
  // Add the notehead back by hand: the redetection finds its ledger line again.
  const std::string addHead = R"({"operations":[{"op":"add","type":"notehead","subtype":"filled","bounds":{"x":)" +
                              std::to_string(lowCopy.bounds.x) + R"(,"y":)" + std::to_string(lowCopy.bounds.y) +
                              R"(,"width":)" + std::to_string(lowCopy.bounds.width) + R"(,"height":)" +
                              std::to_string(lowCopy.bounds.height) + R"(},"staff_index":0}]})";
  auto added = applyEditRequest(ed, addHead);
  ASSERT_TRUE(added.ok()) << added.error().describe();
  plan = planLedgerRecalculation(r.input, ed.graph(), {deletedCopy}, true);
  ASSERT_TRUE(plan.ok());
  EXPECT_EQ(plan->added.size(), total - 1);
  bool linked = false;
  for (const auto& hs : plan->added_noteheads) {
    linked = linked || std::find(hs.begin(), hs.end(), added->added[0]) != hs.end();
  }
  EXPECT_TRUE(linked);
  // Association-only recalculation keeps every ledger line.
  auto assoc = planLedgerRecalculation(r.input, ed.graph(), {}, false);
  ASSERT_TRUE(assoc.ok());
  EXPECT_TRUE(assoc->removed.empty());
  EXPECT_TRUE(assoc->added.empty());
}

// --- exports and invalid input -----------------------------------------------------------------

TEST(LedgerExports, JsonDocumentsAreWellFormed) {
  auto c = correctionPage();
  const auto& r = c.run;
  const auto geo = buildExtendedStaffGeometry(r.graph(), r.page.staves, r.page.deskew.transform, 0);
  const std::vector<std::pair<std::string, std::string>> docs{
      {"navasync.ledger_lines/1", recognizedLedgerLinesToJson(geo)},
      {"navasync.ledger_line_associations/1", ledgerLineAssociationsToJson(r.graph(), geo)},
      {"navasync.extended_staff_geometry/1", extendedStaffGeometryToJson(geo)},
      {"navasync.staff_assignment/1", staffAssignmentReportToJson(geo)},
      {"navasync.ledger_line_report/1", ledgerLineReportToJson(geo, &r.page.recognition.ledger_lines)},
  };
  for (const auto& [format, text] : docs) {
    auto v = parseJson(text);
    ASSERT_TRUE(v.ok()) << format;
    EXPECT_EQ((*v)["format"].asString(), format);
  }
  auto lines = parseJson(docs[0].second);
  const auto& items = (*lines)["ledger_lines"].items();
  ASSERT_EQ(items.size(), r.graph().count(SymbolType::kLedgerLine));
  for (const auto& l : items) {
    EXPECT_EQ(l["provenance"].asString(), "automatic");
    EXPECT_EQ(l["evidence"].asString(), "detected");
    EXPECT_TRUE(l["original_bounds"].isObject());
    EXPECT_EQ(l["original_left"].items().size(), 2u);
    EXPECT_FALSE(l["noteheads"].items().empty());
    EXPECT_TRUE(l["system_index"].isNumber());
  }
  // Overlays render.
  OverlayBackground bg{r.page.deskew.gray, false};
  auto o1 = drawLedgerLineOverlay(bg, r.page.recognition, geo);
  auto o2 = drawExtendedStaffGeometryOverlay(bg, r.page.staves, geo);
  ASSERT_TRUE(o1.ok() && o2.ok());
  EXPECT_EQ(o1->size(), r.page.deskew.gray.size());
}

TEST(LedgerDetection, InvalidInputIsRejected) {
  LedgerLineDetectionConfig bad;
  bad.min_length = 0;
  EXPECT_FALSE(bad.validate().ok());
  bad = {};
  bad.max_length = 0.5;
  EXPECT_FALSE(bad.validate().ok());
  bad = {};
  bad.position_tolerance = 1.5;
  EXPECT_FALSE(bad.validate().ok());
  bad = {};
  bad.max_ledger_count = 0;
  EXPECT_FALSE(bad.validate().ok());
  EXPECT_FALSE(LedgerLineDetector(bad).detect(RecognitionInput{}, SymbolGraph()).ok());
  EXPECT_FALSE(LedgerLineDetector().detect(RecognitionInput{}, SymbolGraph()).ok());
  RecognitionConfig rc;
  rc.ledger.max_slope = -1;
  EXPECT_FALSE(rc.validate().ok());
  EXPECT_TRUE(setRecognitionParameter(rc, "ledger.max_slope", 0.1).ok());
  EXPECT_TRUE(rc.validate().ok());
  // A page without staves: nothing detected, no failure.
  cv::Mat blank(400, 600, CV_8UC1, cv::Scalar(255));
  const auto r = recognize(blank);
  EXPECT_EQ(r.graph().count(SymbolType::kLedgerLine), 0u);
  // A ledger symbol without staff derives no position.
  MusicalSymbol s;
  s.type = SymbolType::kLedgerLine;
  s.bounds = BoundingBox(10, 10, 30, 2);
  deriveLedgerLineAttributes(s, StaffDetectionResult{});
  EXPECT_EQ(s.subtype, "unknown");
  EXPECT_FALSE(std::any_of(s.attributes.begin(), s.attributes.end(), [](const auto& kv) { return kv.first == "position"; }));
  // Stage switches.
  RecognitionConfig only;
  only.enableOnly({RecognitionStage::kLedgerLines});
  EXPECT_TRUE(only.stageEnabled(RecognitionStage::kLedgerLines));
  EXPECT_TRUE(only.stageEnabled(RecognitionStage::kNoteheads));
  EXPECT_FALSE(only.stageEnabled(RecognitionStage::kBarlines));
  RecognitionStage parsed{};
  EXPECT_TRUE(parseRecognitionStage("ledger_lines", parsed));
  EXPECT_EQ(parsed, RecognitionStage::kLedgerLines);
}
