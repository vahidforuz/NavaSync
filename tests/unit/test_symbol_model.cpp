// Shared musical symbol model (phase 2).

#include <gtest/gtest.h>

#include "navasync/models/symbol.hpp"
#include "navasync/recognition/symbol_recognition.hpp"

using namespace navasync;

TEST(SymbolModel, IdsFormatAndParse) {
  const SymbolId id{SymbolType::kNotehead, 12};
  EXPECT_EQ(id.str(), "N12");
  EXPECT_EQ(SymbolId::parse("N12"), id);
  EXPECT_EQ(SymbolId::parse("S3")->type, SymbolType::kStem);
  EXPECT_EQ(SymbolId::parse("R7")->type, SymbolType::kRest);
  EXPECT_FALSE(SymbolId::parse("N0").has_value());
  EXPECT_FALSE(SymbolId::parse("X1").has_value());
  EXPECT_FALSE(SymbolId::parse("N1a").has_value());
  EXPECT_FALSE(SymbolId::parse("N").has_value());
  EXPECT_FALSE(SymbolId{}.valid());
  for (int t = 0; t <= static_cast<int>(SymbolType::kLedgerLine); ++t) {
    const SymbolId x{static_cast<SymbolType>(t), 5};
    EXPECT_EQ(SymbolId::parse(x.str()), x) << x.str();
  }
}

TEST(SymbolModel, StableNames) {
  EXPECT_EQ(toString(SymbolType::kNotehead), "notehead");
  EXPECT_EQ(toString(SymbolType::kClef), "clef");
  EXPECT_EQ(toString(RecognitionStatus::kAmbiguous), "ambiguous");
  EXPECT_EQ(toString(RelationshipKind::kNoteheadStem), "notehead_stem");
  EXPECT_DOUBLE_EQ(clampConfidence(1.7), 1.0);
  EXPECT_DOUBLE_EQ(clampConfidence(-1), 0.0);
  EXPECT_DOUBLE_EQ(clampConfidence(std::nan("")), 0.0);
}

TEST(SymbolModel, GraphQueriesRemovalAndConsistency) {
  SymbolGraph g;
  MusicalSymbol a;
  a.id = {SymbolType::kNotehead, 1};
  a.type = SymbolType::kNotehead;
  a.attributes = {{"staff_step", 3.0}};
  MusicalSymbol b = a;
  b.id = {SymbolType::kStem, 1};
  b.type = SymbolType::kStem;
  g.add(a);
  g.add(b);
  g.relate({a.id, b.id, RelationshipKind::kNoteheadStem, 0.9, false});
  EXPECT_TRUE(g.consistent());
  EXPECT_EQ(g.count(SymbolType::kNotehead), 1u);
  EXPECT_EQ(g.relationshipsOf(b.id).size(), 1u);
  ASSERT_NE(g.find(a.id), nullptr);
  EXPECT_DOUBLE_EQ(g.find(a.id)->attribute("staff_step"), 3.0);
  EXPECT_DOUBLE_EQ(g.find(a.id)->attribute("missing", -1), -1.0);

  EXPECT_TRUE(g.remove(b.id));
  EXPECT_FALSE(g.remove(b.id));
  EXPECT_TRUE(g.relationships().empty());
  EXPECT_TRUE(g.consistent());

  g.add(a);  // duplicate id
  EXPECT_FALSE(g.consistent());
}

TEST(SymbolModel, OriginalCoordinatesFollowTheDeskewTransform) {
  // Forward = translation by (+10, -5): original → processed.
  const auto t = CoordinateTransform::fromForward(cv::Matx23d(1, 0, 10, 0, 1, -5), {200, 200}, {210, 200});
  SymbolGraph g;
  MusicalSymbol s;
  s.id = {SymbolType::kRest, 1};
  s.type = SymbolType::kRest;
  s.bounds = {50, 60, 20, 10};
  s.center = {60, 65};
  g.add(s);
  g.mapToOriginal(t);
  EXPECT_EQ(g.symbols()[0].original_bounds, cv::Rect(40, 65, 20, 10));
  EXPECT_NEAR(g.symbols()[0].original_center.x, 50, 1e-9);
  EXPECT_NEAR(g.symbols()[0].original_center.y, 70, 1e-9);
}

TEST(RecognitionConfig, ParametersAreSettableByName) {
  RecognitionConfig c;
  EXPECT_TRUE(setRecognitionParameter(c, "notehead.opening_size", 0.6).ok());
  EXPECT_DOUBLE_EQ(c.notehead.opening_size, 0.6);
  EXPECT_TRUE(setRecognitionParameter(c, "notehead.keep_rejected", 0).ok());
  EXPECT_FALSE(c.notehead.keep_rejected);
  EXPECT_FALSE(setRecognitionParameter(c, "notehead.keep_rejected", 0.5).ok());
  EXPECT_FALSE(setRecognitionParameter(c, "notehead.nonexistent", 1).ok());
  const auto names = recognitionParameterNames();
  EXPECT_GT(names.size(), 20u);
  for (const auto& n : names) {
    RecognitionConfig probe;
    // Every listed name must be accepted (flags accept 0).
    EXPECT_TRUE(setRecognitionParameter(probe, n, 0).ok()) << n;
  }
  c.notehead.min_width = -1;
  EXPECT_FALSE(c.validate().ok());
}

TEST(RecognitionConfig, StageSelection) {
  RecognitionStage s{};
  EXPECT_TRUE(parseRecognitionStage("noteheads", s));
  EXPECT_EQ(s, RecognitionStage::kNoteheads);
  EXPECT_FALSE(parseRecognitionStage("lyrics", s));
  RecognitionConfig c;
  c.enableOnly({RecognitionStage::kNoteheads});
  EXPECT_TRUE(c.stageEnabled(RecognitionStage::kNoteheads));
  c.enabled = false;
  EXPECT_FALSE(c.stageEnabled(RecognitionStage::kNoteheads));
}

TEST(SymbolModel, ProvenanceIsSerialised) {
  SymbolRecognitionResult r;
  MusicalSymbol automatic;
  automatic.id = {SymbolType::kNotehead, 1};
  automatic.type = SymbolType::kNotehead;
  automatic.confidence = 0.8;
  MusicalSymbol manual = automatic;
  manual.id = {SymbolType::kNotehead, 2};
  manual.origin = SymbolOrigin::kManual;
  manual.user_edited = true;
  manual.verified = true;
  manual.confidence = 0.0;
  r.graph.add(automatic);
  r.graph.add(manual);
  const std::string json = recognizedSymbolsToJson(r, 0);
  EXPECT_NE(json.find(R"("confidence":0.8)"), std::string::npos) << json;
  EXPECT_NE(json.find(R"("origin":"automatic","verified":false)"), std::string::npos) << json;
  // No artificial confidence for manual symbols.
  EXPECT_NE(json.find(R"("confidence":null)"), std::string::npos) << json;
  EXPECT_NE(json.find(R"("user_edited":true,"origin":"manual","verified":true)"), std::string::npos) << json;

  SymbolOrigin o = SymbolOrigin::kAutomatic;
  EXPECT_TRUE(parseSymbolOrigin("manual", o));
  EXPECT_EQ(o, SymbolOrigin::kManual);
  EXPECT_FALSE(parseSymbolOrigin("other", o));
}
