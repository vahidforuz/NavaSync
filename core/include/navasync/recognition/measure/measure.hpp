#pragma once

// Measure reconstruction (phase 3, step 12).
//
// Measures are derived from the symbol graph (barlines included, manual
// corrections applied) and the staff geometry, never stored on their own:
// adding a barline splits a measure, deleting one combines two, and undoing
// either restores the earlier measures, because they are recomputed from the
// corrected graph.
//
// Per system (staves sharing `system_index`), barlines are aligned across
// staves into boundaries; a barline drawn through several staves is one
// boundary, separate barlines at the same position on the staves of a piano
// system (interrupted barlines) form one boundary too. A boundary found on
// some staves only is kept but marked partial. When boundaries rarely agree
// across the staves of a system, the grouping is treated as uncertain and
// each staff gets its own measure sequence instead of forcing them together.
// System starts and ends without a barline are inferred boundaries (never
// graphical detections). Measures are numbered sequentially (logical index)
// over systems and pages; printed measure numbers are not read.
//
// Symbols are assigned to measures through their structure: noteheads, rests
// and clefs by position on their staff, stems through their noteheads, beams
// and flags through their stems, local accidentals through the notehead they
// alter. A symbol whose evidence points to several measures (e.g. a beam
// over a barline) is assigned to the first and reported as ambiguous. A user
// can pin a symbol to a measure (attribute "measure_anchor", see below).

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "navasync/models/staff.hpp"
#include "navasync/models/symbol.hpp"
#include "navasync/recognition/barline/barline_recognition.hpp"
#include "navasync/recognition/symbol_recognition.hpp"

namespace navasync {

/// Attribute of a symbol pinning it to the measure containing this x
/// (deskewed coordinates) on its staff: a manual symbol-to-measure
/// association. Stored on the symbol so that it is undoable and persisted
/// like every other correction.
inline constexpr std::string_view kMeasureAnchorAttribute = "measure_anchor";

/// How a boundary is known.
enum class BoundarySource : int {
  kObserved = 0,  // a barline (recognised or manual)
  kInferred = 1,  // the start or end of a system without a barline
};
/// "observed", "inferred".
std::string_view toString(BoundarySource source) noexcept;

/// State of a measure's boundaries.
enum class BoundaryStatus : int {
  kResolved = 0,   // barlines on both sides on every staff (or a system start)
  kPartial = 1,    // a boundary misses some staves of the system
  kInferred = 2,   // a side is an inferred system end (no barline found)
  kAmbiguous = 3,  // a boundary barline is ambiguous or unclassified
};
/// "resolved", "partial", "inferred", "ambiguous".
std::string_view toString(BoundaryStatus status) noexcept;

/// A measure boundary of one system: one or more aligned barlines, or the
/// inferred start/end of the system.
struct MeasureBoundary {
  /// Stable key: the first barline's id ("L12"), or "P<page>S<system>start"
  /// / "...end" for an inferred system start/end (pages, systems 1-based).
  std::string key;
  BoundarySource source = BoundarySource::kObserved;
  /// Barlines forming the boundary (one per staff when interrupted).
  std::vector<SymbolId> barlines;
  /// Staves of the system on which a barline was observed.
  std::vector<int> staves;
  /// Horizontal extent (deskewed): left and right edges of the barlines.
  double left = 0.0;
  double right = 0.0;
  BarlineType type = BarlineType::kUnknown;
  /// Covers every staff of the (sub)system.
  bool complete = true;
  /// Barline(s) all verified by a user.
  bool verified = false;
  /// 0 (certain) .. 1.
  double uncertainty = 0.0;
  std::vector<std::string> warnings;

  [[nodiscard]] double center() const { return (left + right) / 2.0; }
};

/// The part of a measure on one staff.
struct StaffMeasure {
  int staff_index = -1;
  /// Region between the boundaries over the staff (deskewed), with half a
  /// staff height of margin above and below.
  BoundingBox region;
  BoundingBox original_region;
  /// Symbols of the measure on this staff.
  std::vector<SymbolId> symbols;
};

/// A logical measure (shared by every staff of its system, e.g. both staves
/// of a piano system).
struct Measure {
  /// Stable identifier: "M" + the left boundary's key ("ML12", "MP1S2start").
  std::string id;
  /// 1-based sequential index over systems and pages.
  int logical_index = 0;
  /// Printed measure number when known (not read from the score yet).
  std::optional<int> displayed_number;
  std::size_t page_index = 0;
  int system_index = 0;
  /// Index of the measure's (sub)system in MeasureStructure::systems.
  int system_slot = 0;
  std::vector<int> staves;
  MeasureBoundary left;
  MeasureBoundary right;
  std::vector<StaffMeasure> staff_measures;
  /// Every symbol of the measure (all staves), and by kind.
  std::vector<SymbolId> symbols;
  BoundaryStatus status = BoundaryStatus::kResolved;
  double uncertainty = 0.0;
  /// Both boundaries verified by a user (or inferred from verified ones).
  bool verified = false;
  /// The first measure of the document is narrower than its system's
  /// typical measure: possibly an anacrusis (pickup).
  bool possible_pickup = false;
  /// No notehead or rest in it.
  bool empty = false;
  std::vector<std::string> warnings;
};

/// The measures of one system (or of one staff when the grouping of the
/// system's staves is uncertain).
struct SystemMeasures {
  int system_index = 0;
  std::vector<int> staves;
  std::vector<MeasureBoundary> boundaries;  // left to right
  /// Indices into MeasureStructure::measures.
  std::vector<std::size_t> measures;
  /// The staves' barlines rarely align: measures are per staff.
  bool grouping_uncertain = false;
};

/// How a symbol was assigned to its measure.
struct SymbolMeasureAssociation {
  SymbolId symbol;
  std::string measure_id;
  int logical_index = 0;
  int staff_index = -1;
  /// "position", "notehead", "stem", "header" (before the first barline of
  /// a system), "manual".
  std::string method;
  /// Evidence points to several measures; `candidates` holds them.
  bool ambiguous = false;
  std::vector<std::string> candidates;
  /// The symbol's box overlaps a boundary.
  bool crosses_boundary = false;
};

struct MeasureStructure {
  std::size_t page_index = 0;
  /// Logical index of the page's first measure.
  int first_logical_index = 1;
  /// True when the numbering depends on earlier pages whose measures are
  /// not known yet (the indices may shift once they are processed).
  bool numbering_provisional = false;
  std::vector<SystemMeasures> systems;
  std::vector<Measure> measures;
  std::vector<SymbolMeasureAssociation> associations;
  /// Symbols that could not be assigned (no staff, outside every system).
  std::vector<SymbolId> unassigned;
  std::vector<std::string> warnings;

  [[nodiscard]] const Measure* find(std::string_view id) const;
  [[nodiscard]] const Measure* measureOf(const SymbolId& symbol) const;
  [[nodiscard]] const SymbolMeasureAssociation* associationOf(const SymbolId& symbol) const;
};

struct MeasureConfig {
  /// Barlines of different staves at most this far apart (interlines,
  /// centre to centre) are the same boundary.
  double alignment_tolerance = 1.0;
  /// A barline whose right edge is within this distance of the staff end
  /// closes the system.
  double end_tolerance = 1.5;
  /// Grouping is uncertain when fewer than this share of a multi-staff
  /// system's boundaries cover all its staves.
  double min_complete_share = 0.5;
  /// First measure narrower than this share of the median width: possible
  /// pickup.
  double pickup_ratio = 0.6;
};

/// Reconstructs the measures of one page. `first_logical_index` continues
/// the numbering of earlier pages; `is_first_page` enables the pickup check.
MeasureStructure buildMeasures(const SymbolGraph& graph, const StaffDetectionResult& staves,
                               const CoordinateTransform& transform, std::size_t page_index,
                               int first_logical_index = 1, bool is_first_page = true,
                               const MeasureConfig& config = {});

/// x (deskewed) at the middle of a measure on one of its staves: the value
/// of kMeasureAnchorAttribute that pins a symbol to it.
double measureAnchor(const Measure& measure);

// --- exports --------------------------------------------------------------------

class JsonWriter;
/// `navasync.barlines/1`: barlines (type, staves, lines, repeat dots,
/// provenance, verification, alternatives, warnings) and repeat dots.
std::string recognizedBarlinesToJson(const SymbolGraph& graph, std::size_t page_index, int indent = 2);
/// `navasync.measures/1`: systems, boundaries and measures.
std::string recognizedMeasuresToJson(const MeasureStructure& measures, int indent = 2);
/// `navasync.symbol_measures/1`: symbol → measure associations.
std::string symbolMeasureAssociationsToJson(const MeasureStructure& measures, int indent = 2);
/// `navasync.barline_report/1`: counts per type, candidate rejections,
/// measures and boundary states, timings and warnings.
std::string barlineReportToJson(const SymbolGraph& graph, const BarlineDetectionResult* detection,
                                const MeasureStructure& measures, double elapsed_ms, int indent = 2);

// --- overlays ---------------------------------------------------------------------

/// Barlines (from the graph, corrections included): lines drawn by
/// thickness, box and "<id> <type> <score>" label coloured by provenance
/// (automatic blue, ambiguous orange, manual or corrected green), repeat
/// dots and their links; rejected candidates in grey.
Result<cv::Mat> drawBarlineOverlay(const OverlayBackground& background, const SymbolRecognitionResult& result);
/// Measures: alternating tinted regions per staff, logical numbers, observed
/// boundaries solid and inferred boundaries dashed, partial boundaries red.
Result<cv::Mat> drawMeasureOverlay(const OverlayBackground& background, const SymbolGraph& graph,
                                   const MeasureStructure& measures, double interline);

}  // namespace navasync
