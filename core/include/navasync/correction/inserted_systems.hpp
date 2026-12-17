#pragma once

// Step 16.9: empty staff lines (systems) inserted anywhere in the digital
// score.
//
// An inserted system is a manual symbol of the page's corrected graph:
// SymbolType::kMusicalEvent, subtype "system" ("E" id). It is edited,
// undone, persisted and carried across recognition reruns exactly like every
// other correction; no second musical model exists. Its attributes:
//
//   system_order        place among the page's systems: detected systems
//                       have the orders 0, 1, 2... (top to bottom); an
//                       inserted system has any value (fractions between
//                       neighbours; below 0 before the first system)
//   system_staves       staves in the system (1..kMaxInsertedStaves)
//   system_measures     number of measures (1..kMaxInsertedMeasures)
//   system_measure_<k>  stable serial of its k-th measure (measure id
//                       "ME<system>m<serial>": inserting or removing a
//                       measure never renames the others)
//   system_next_measure next free serial
//   system_clef_<k>     clef of staff k (1 treble, 2 bass, 3 alto, 4 tenor);
//                       absent: inherited from the preceding system
//   system_fifths       key (-7..7); absent: inherited
//   system_beats, system_beat_type, system_time_symbol (0 numeric, 1 common,
//                       2 cut): time; absent: inherited
//
// Notes and rests on an inserted system are ordinary inserted events (16.6)
// bound to it: they are stored with staff_index -1 and an empty box at the
// origin, and with
//   inserted_system (the system's id index), inserted_staff (staff in the
//   system), inserted_measure (measure serial), inserted_position (0..1
//   ordering place in the measure).
// Their staff index and coordinates are derived when the page is read
// (bindInsertedSymbols), so neither a rerun of staff detection, nor a change
// of the deskew, nor the deletion of another inserted system moves them.
//
// Inserted systems have no image evidence. They get synthetic staves after
// the detected ones (withInsertedStaves), in a virtual area below the page
// image, so that measures, musical context, pitches, durations and the
// MusicXML export treat them as real staves. They are never drawn on the
// scan, and the imported document is never modified.

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "navasync/models/staff.hpp"
#include "navasync/models/symbol.hpp"
#include "navasync/recognition/time/time_signature.hpp"

namespace navasync {

inline constexpr std::string_view kInsertedSystemSubtype = "system";

inline constexpr std::string_view kSystemOrderAttr = "system_order";
inline constexpr std::string_view kSystemStavesAttr = "system_staves";
inline constexpr std::string_view kSystemMeasuresAttr = "system_measures";
inline constexpr std::string_view kSystemNextMeasureAttr = "system_next_measure";
inline constexpr std::string_view kSystemMeasurePrefix = "system_measure_";
inline constexpr std::string_view kSystemClefPrefix = "system_clef_";
inline constexpr std::string_view kSystemFifthsAttr = "system_fifths";
inline constexpr std::string_view kSystemBeatsAttr = "system_beats";
inline constexpr std::string_view kSystemBeatTypeAttr = "system_beat_type";
inline constexpr std::string_view kSystemTimeSymbolAttr = "system_time_symbol";

inline constexpr std::string_view kInsertedSystemAttr = "inserted_system";
inline constexpr std::string_view kInsertedStaffAttr = "inserted_staff";
inline constexpr std::string_view kInsertedMeasureAttr = "inserted_measure";
inline constexpr std::string_view kInsertedPositionAttr = "inserted_position";

inline constexpr int kMaxInsertedStaves = 8;
/// Synthetic geometry, in interlines: clef/key/time area before the first
/// measure, and the width of one measure.
inline constexpr double kInsertedHeaderInterlines = 8.0;
inline constexpr double kInsertedMeasureInterlines = 24.0;
inline constexpr int kMaxInsertedMeasures = 64;
/// Systems inserted by one request.
inline constexpr int kMaxInsertedSystemsPerRequest = 32;

/// One inserted system as stored, plus its place in the page's geometry
/// (first_staff, system_index: filled by layoutInsertedSystems).
struct InsertedSystem {
  SymbolId id;
  double order = 0.0;
  int staves = 1;
  /// Measure serials, left to right.
  std::vector<int> measures;
  int next_serial = 1;
  /// Per staff; nullopt: inherited.
  std::vector<std::optional<std::string>> clefs;
  std::optional<int> fifths;
  std::optional<Meter> meter;
  TimeSignatureDisplay display = TimeSignatureDisplay::kNumeric;

  int first_staff = -1;
  int system_index = -1;

  /// "ME12m3": id of the measure with this serial.
  [[nodiscard]] std::string measureId(int serial) const;
  /// Index of a serial in `measures`, -1 if absent.
  [[nodiscard]] int measureIndex(int serial) const;
  [[nodiscard]] bool hasStaff(int staff) const noexcept {
    return first_staff >= 0 && staff >= first_staff && staff < first_staff + staves;
  }
};

/// Clef code of the stored attribute (1 treble, 2 bass, 3 alto, 4 tenor).
std::optional<std::string> insertedClefName(int code) noexcept;
std::optional<int> insertedClefCode(std::string_view name) noexcept;

bool isInsertedSystemSymbol(const MusicalSymbol& s) noexcept;
/// A note or rest stored on an inserted system.
bool isBoundToInsertedSystem(const MusicalSymbol& s) noexcept;
/// Index (the "E" id's number) of the system a symbol is bound to.
std::optional<std::uint32_t> boundSystemIndex(const MusicalSymbol& s) noexcept;

/// Reads a system symbol (nullopt: not a valid system symbol).
std::optional<InsertedSystem> readInsertedSystem(const MusicalSymbol& s);
/// Writes the stored attributes of `system` on `s` (other attributes kept;
/// stale measure and clef keys removed).
void writeInsertedSystem(MusicalSymbol& s, const InsertedSystem& system);
/// Checks stored values; "" when valid.
std::string checkInsertedSystem(const InsertedSystem& system);

/// Synthetic geometry and the page's inserted systems.
struct InsertedLayout {
  /// Alive systems, in page order (order, then id), with geometry.
  std::vector<InsertedSystem> systems;
  int detected_staves = 0;
  double interline = 20.0;
  double header = 0.0;          // x of the first measure (clef, key, time before it)
  double measure_width = 0.0;
  /// Top line y of every synthetic staff, by staff index - detected_staves.
  std::vector<double> staff_tops;

  [[nodiscard]] const InsertedSystem* find(const SymbolId& id) const;
  [[nodiscard]] const InsertedSystem* systemOfStaff(int staff) const;
  [[nodiscard]] double measureLeft(int k) const { return header + k * measure_width; }
  [[nodiscard]] double staffRight(const InsertedSystem& s) const {
    return measureLeft(static_cast<int>(s.measures.size()));
  }
  /// y of the middle line of a synthetic staff.
  [[nodiscard]] double middleY(int staff) const;
  [[nodiscard]] bool empty() const noexcept { return systems.empty(); }
};

/// The alive systems of a graph, in page order (no geometry).
std::vector<InsertedSystem> insertedSystems(const SymbolGraph& graph);

/// Geometry of the inserted systems after the detected staves (`detected`
/// must not contain synthetic staves).
InsertedLayout layoutInsertedSystems(const SymbolGraph& graph, const StaffDetectionResult& detected);

/// Detected staves followed by one synthetic staff per inserted staff
/// (Staff::inserted_system set). Detected staves are copied unchanged.
StaffDetectionResult withInsertedStaves(const StaffDetectionResult& detected, const InsertedLayout& layout);

/// Gives every symbol bound to an inserted system its staff index and
/// synthetic coordinates. Symbols of a system that no longer exists keep
/// staff -1. Returns the number of such orphans.
int bindInsertedSymbols(SymbolGraph& graph, const InsertedLayout& layout);

/// Binds a new event placed at (staff, x) in the effective geometry to its
/// inserted system: sets the binding attributes, staff_index -1 and an empty
/// box at the origin (what is stored). False when the staff is not an
/// inserted one (the symbol is left unchanged).
bool bindToInsertedStaff(MusicalSymbol& s, const InsertedLayout& layout, int staff, double x);

/// Order key of the systems of a page (detected and inserted): detected
/// systems get the rank of their top staff (0, 1, ...), inserted ones their
/// stored order. Keys: system_index.
std::vector<std::pair<int, double>> systemOrders(const StaffDetectionResult& effective, const SymbolGraph& graph);

}  // namespace navasync
