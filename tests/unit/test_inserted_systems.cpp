// Step 16.9: inserted staff lines — stored attributes, synthetic geometry,
// binding of events, measures and page order.

#include <gtest/gtest.h>

#include "navasync/correction/inserted_systems.hpp"
#include "navasync/recognition/measure/measure.hpp"

using namespace navasync;

namespace {

Staff detectedStaff(int index, int system, double top) {
  Staff s;
  s.index = index;
  s.system_index = system;
  for (int l = 0; l < Staff::kLineCount; ++l) {
    auto& line = s.lines[static_cast<std::size_t>(l)];
    line.points = {{100.0, top + 20.0 * l}, {1500.0, top + 20.0 * l}};
    line.observed = {1, 1};
    line.left = 100;
    line.right = 1500;
  }
  s.geometry.interline = 20;
  s.geometry.left = 100;
  s.geometry.right = 1500;
  s.geometry.top = top;
  s.geometry.bottom = top + 80;
  s.bounds = cv::Rect(100, static_cast<int>(top) - 1, 1401, 83);
  return s;
}

MusicalSymbol systemSymbol(std::uint32_t index, double order, int staves, int measures) {
  MusicalSymbol s;
  s.id = SymbolId{SymbolType::kMusicalEvent, index};
  s.type = SymbolType::kMusicalEvent;
  s.subtype = std::string(kInsertedSystemSubtype);
  s.origin = SymbolOrigin::kManual;
  InsertedSystem sys;
  sys.id = s.id;
  sys.order = order;
  sys.staves = staves;
  for (int k = 1; k <= measures; ++k) sys.measures.push_back(k);
  sys.next_serial = measures + 1;
  sys.clefs.assign(static_cast<std::size_t>(staves), std::nullopt);
  writeInsertedSystem(s, sys);
  return s;
}

}  // namespace

TEST(InsertedSystems, StoredAttributesRoundTrip) {
  MusicalSymbol s = systemSymbol(100001, 0.5, 2, 3);
  InsertedSystem sys = *readInsertedSystem(s);
  EXPECT_EQ(sys.staves, 2);
  EXPECT_EQ(sys.measures, (std::vector<int>{1, 2, 3}));
  EXPECT_FALSE(sys.fifths);
  EXPECT_FALSE(sys.clefs[0]);
  sys.clefs = {std::string("alto"), std::nullopt};
  sys.fifths = -3;
  sys.meter = Meter{6, 8};
  sys.measures = {4, 2};
  sys.next_serial = 5;
  writeInsertedSystem(s, sys);
  const InsertedSystem back = *readInsertedSystem(s);
  EXPECT_EQ(back.measures, (std::vector<int>{4, 2}));
  EXPECT_EQ(back.clefs[0], std::optional<std::string>("alto"));
  EXPECT_FALSE(back.clefs[1]);
  EXPECT_EQ(back.fifths, std::optional<int>(-3));
  EXPECT_EQ(back.meter, std::optional<Meter>(Meter{6, 8}));
  EXPECT_EQ(back.measureId(4), "ME100001m4");
  EXPECT_EQ(back.measureIndex(2), 1);
  // Unsupported values are refused.
  InsertedSystem badSys = back;
  badSys.meter = Meter{3, 5};
  EXPECT_FALSE(checkInsertedSystem(badSys).empty());
  badSys = back;
  badSys.measures.clear();
  EXPECT_FALSE(checkInsertedSystem(badSys).empty());
  EXPECT_TRUE(checkInsertedSystem(back).empty());
}

TEST(InsertedSystems, GeometryBindingMeasuresAndOrder) {
  StaffDetectionResult detected;
  detected.staves = {detectedStaff(0, 0, 200), detectedStaff(1, 1, 500)};
  detected.system_count = 2;
  detected.global_interline = 20;
  detected.image_size = cv::Size(1600, 900);
  SymbolGraph graph;
  graph.add(systemSymbol(100002, 1.5, 1, 2));   // after both detected systems
  graph.add(systemSymbol(100001, 0.5, 2, 3));   // between them (created first)
  // An event stored on the first created system, staff 1, measure 3.
  MusicalSymbol e;
  e.id = SymbolId{SymbolType::kMusicalEvent, 100003};
  e.type = SymbolType::kMusicalEvent;
  e.subtype = "note";
  e.origin = SymbolOrigin::kManual;
  graph.add(e);

  const InsertedLayout layout = layoutInsertedSystems(graph, detected);
  ASSERT_EQ(layout.systems.size(), 2u);
  EXPECT_EQ(layout.systems[0].id.index, 100001u);  // page order
  // Staff indices follow creation order: stable.
  EXPECT_EQ(layout.systems[0].first_staff, 2);
  EXPECT_EQ(layout.systems[1].first_staff, 4);
  const StaffDetectionResult staves = withInsertedStaves(detected, layout);
  ASSERT_EQ(staves.staves.size(), 5u);
  for (std::size_t i = 0; i < staves.staves.size(); ++i) EXPECT_EQ(staves.staves[i].index, static_cast<int>(i));
  EXPECT_TRUE(staves.staves[1].inserted_system.empty());
  EXPECT_EQ(staves.staves[2].inserted_system, "E100001");
  EXPECT_EQ(staves.staves[2].system_index, staves.staves[3].system_index);
  // Below the image, and the page-order first one above the later one.
  EXPECT_GT(staves.staves[2].bounds.y, 900);
  EXPECT_LT(staves.staves[3].bounds.y, staves.staves[4].bounds.y);

  MusicalSymbol stored = *graph.find(e.id);
  ASSERT_TRUE(bindToInsertedStaff(stored, layout, 3, layout.measureLeft(2) + 0.25 * layout.measure_width));
  EXPECT_EQ(stored.staff_index, -1);
  EXPECT_TRUE(isBoundToInsertedSystem(stored));
  EXPECT_FALSE(bindToInsertedStaff(stored, layout, 1, 300));  // a detected staff
  graph.replace(stored);
  EXPECT_EQ(bindInsertedSymbols(graph, layout), 0);
  const MusicalSymbol* bound = graph.find(e.id);
  EXPECT_EQ(bound->staff_index, 3);
  EXPECT_NEAR(bound->center.x, layout.measureLeft(2) + 0.25 * layout.measure_width, 1e-6);

  // Measures: detected (inferred) first, then the inserted line between
  // the detected systems, then the last one; the event is in measure 3.
  const MeasureStructure ms = buildMeasures(graph, staves, CoordinateTransform{}, 0);
  ASSERT_EQ(ms.systems.size(), 4u);
  EXPECT_EQ(ms.systems[1].system_index, staves.staves[2].system_index);
  EXPECT_EQ(ms.systems[3].system_index, staves.staves[4].system_index);
  ASSERT_EQ(ms.systems[1].measures.size(), 3u);
  const Measure* m = ms.measureOf(e.id);
  ASSERT_NE(m, nullptr);
  EXPECT_EQ(m->id, "ME100001m3");
  EXPECT_EQ(m->logical_index, ms.measures[ms.systems[1].measures[2]].logical_index);
  // Logical numbering in page order.
  for (std::size_t i = 1; i < ms.measures.size(); ++i) {
    EXPECT_EQ(ms.measures[i].logical_index, ms.measures[i - 1].logical_index + 1);
  }
  // The system symbols themselves are not assigned to a measure.
  EXPECT_EQ(ms.measureOf(SymbolId{SymbolType::kMusicalEvent, 100001}), nullptr);

  // Deleting the system leaves its event orphaned (no staff), not misplaced.
  graph.remove(SymbolId{SymbolType::kMusicalEvent, 100001});
  const InsertedLayout after = layoutInsertedSystems(graph, detected);
  EXPECT_EQ(after.systems.size(), 1u);
  EXPECT_EQ(bindInsertedSymbols(graph, after), 1);
  EXPECT_EQ(graph.find(e.id)->staff_index, -1);
}
