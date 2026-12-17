// Step 16.7: score layout (measures per system, manual breaks, overrides),
// rendered-system extraction and inserted-chord keys.

#include <gtest/gtest.h>

#include "navasync/correction/music_edit.hpp"
#include "navasync/notation/musicxml.hpp"
#include "navasync/notation/score_renderer.hpp"

namespace navasync {
namespace {

std::vector<int> startsOf(const std::vector<bool>& v) {
  std::vector<int> out;
  for (std::size_t i = 0; i < v.size(); ++i) {
    if (v[i]) out.push_back(static_cast<int>(i) + 1);
  }
  return out;
}

std::vector<std::string> keys(int n) {
  std::vector<std::string> k;
  for (int i = 1; i <= n; ++i) k.push_back(measureLayoutKey(0, "ML" + std::to_string(i)));
  return k;
}

TEST(ScoreLayout, KeysAreStableMeasureIds) {
  EXPECT_EQ(measureLayoutKey(2, "ML7"), "p2:ML7");
}

TEST(ScoreLayout, FixedMeasuresPerSystem) {
  ScoreLayout l;
  l.measures_per_system = 4;
  EXPECT_EQ(startsOf(layoutSystemStarts(keys(10), l)), (std::vector<int>{1, 5, 9}));  // last system shorter
  l.measures_per_system = 1;
  EXPECT_EQ(startsOf(layoutSystemStarts(keys(3), l)), (std::vector<int>{1, 2, 3}));
  l.measures_per_system = 8;
  EXPECT_EQ(startsOf(layoutSystemStarts(keys(3), l)), (std::vector<int>{1}));
  EXPECT_TRUE(layoutSystemStarts({}, l).empty());
}

TEST(ScoreLayout, AutomaticHasOnlyTheFirstAndManualBreaks) {
  ScoreLayout l;
  EXPECT_FALSE(l.fixedBreaks());
  EXPECT_EQ(startsOf(layoutSystemStarts(keys(6), l)), (std::vector<int>{1}));
  l.breaks = {"p0:ML4"};
  EXPECT_TRUE(l.fixedBreaks());
  EXPECT_EQ(startsOf(layoutSystemStarts(keys(6), l)), (std::vector<int>{1, 4}));
}

TEST(ScoreLayout, PrecedenceBreaksThenOverridesThenCount) {
  ScoreLayout l;
  l.measures_per_system = 4;
  l.breaks = {"p0:ML3", "p0:ML1"};          // a break at the first measure changes nothing
  l.system_overrides = {{"p0:ML3", 2}, {"p0:ML9", 1}};
  // [1,2] (break at 3), [3,4] (override 2), [5..8] (count 4), [9] (override 1), [10..12]
  EXPECT_EQ(startsOf(layoutSystemStarts(keys(12), l)), (std::vector<int>{1, 3, 5, 9, 10}));
  // A manual break inside an overridden system still starts a system; the
  // following systems shift, and an override applies only to a system that
  // starts at its measure (ML9 no longer does).
  l.breaks.push_back("p0:ML4");
  EXPECT_EQ(startsOf(layoutSystemStarts(keys(12), l)), (std::vector<int>{1, 3, 4, 8, 12}));
  // Measures without a stable key (padding) never start a system by key.
  auto k = keys(4);
  k[2] = "";
  ScoreLayout b;
  b.breaks = {""};
  EXPECT_EQ(startsOf(layoutSystemStarts(k, b)), (std::vector<int>{1}));
}

TEST(ScoreLayout, Validation) {
  ScoreLayout l;
  EXPECT_TRUE(l.validate().ok());
  l.measures_per_system = kMaxMeasuresPerSystem;
  EXPECT_TRUE(l.validate().ok());
  l.measures_per_system = -1;
  EXPECT_FALSE(l.validate().ok());
  l.measures_per_system = kMaxMeasuresPerSystem + 1;
  EXPECT_FALSE(l.validate().ok());
  l.measures_per_system = 3;
  l.system_overrides = {{"p0:ML1", 0}};
  EXPECT_FALSE(l.validate().ok());
  l.system_overrides = {{"", 2}};
  EXPECT_FALSE(l.validate().ok());
  l.system_overrides.clear();
  l.breaks = {""};
  EXPECT_FALSE(l.validate().ok());
}

TEST(ScoreLayout, RenderedSystemsFromSvgAndAchievement) {
  RenderedPage p1{1, R"(<svg><g id="s1" class="system"><g id="P1-m1" class="measure"></g><g id="P1-m2" class="measure">)"
                     R"(</g></g><g class="system"><g class="measure" id="P1-m3"></g></g></svg>)",
                  0, 0, ""};
  RenderedPage p2{2, R"(<svg><g class="system"><g id="P1-m4" class="measure"></g><g id="other" class="measure"></g></g></svg>)",
                  0, 0, ""};
  const auto s = renderedSystems({p1, p2});
  ASSERT_EQ(s.size(), 3u);
  EXPECT_EQ(s[0].measures, (std::vector<int>{1, 2}));
  EXPECT_EQ(s[1].measures, (std::vector<int>{3}));
  EXPECT_EQ(s[2].page, 2);
  EXPECT_EQ(s[2].measures, (std::vector<int>{4}));
  EXPECT_TRUE(layoutAchieved({}, true, {1, 3}));
  EXPECT_TRUE(layoutAchieved({1, 3}, true, {1, 3}));
  EXPECT_FALSE(layoutAchieved({1, 3}, true, {1, 2, 3}));  // an extra wrap breaks a fixed count
  EXPECT_TRUE(layoutAchieved({1, 3}, false, {1, 2, 3}));  // automatic: breaks honoured
  EXPECT_FALSE(layoutAchieved({1, 4}, false, {1, 2, 3}));
}

TEST(ScoreLayout, InsertedChordKeys) {
  SymbolGraph g;
  MusicalSymbol a;
  a.type = SymbolType::kMusicalEvent;
  a.id = SymbolId{SymbolType::kMusicalEvent, 100001};
  a.attributes.emplace_back(std::string(kEventChordAttr), 7.0);
  MusicalSymbol b = a;
  b.id = SymbolId{SymbolType::kMusicalEvent, 100002};
  b.attributes.clear();
  MusicalSymbol h;
  h.type = SymbolType::kNotehead;
  h.id = SymbolId{SymbolType::kNotehead, 3};
  h.attributes.emplace_back(std::string(kEventChordAttr), 7.0);
  g.add(a);
  g.add(b);
  g.add(h);
  const auto k = eventChordKey(g, a.id);
  ASSERT_TRUE(k);
  EXPECT_EQ(k->type, SymbolType::kMusicalEvent);
  EXPECT_EQ(k->index, 7u);
  EXPECT_FALSE(eventChordKey(g, b.id));   // no chord attribute
  EXPECT_FALSE(eventChordKey(g, h.id));   // recognised noteheads chord through stems
  EXPECT_FALSE(eventChordKey(g, SymbolId{SymbolType::kMusicalEvent, 5}));
}

}  // namespace
}  // namespace navasync
