#pragma once

// Step 14: ledger line detection and extended staff geometry.
//
// Ledger lines are symbols of the graph (SymbolType::kLedgerLine, ids
// "G<n>") joined to the noteheads they support by kLedgerLineNotehead
// relationships (ledger line → notehead, many-to-many: a chord shares
// ledger lines, a high note needs several). Manual correction, undo/redo
// and persistence therefore work as for every other symbol.
//
// Extended staff geometry is *derived* from the current (corrected) graph
// and the staff geometry: staff-relative positions of noteheads and ledger
// lines, the ledger positions each notehead requires (observed or only
// inferred), and staff assignment candidates. It is rebuilt whenever it is
// read, so it always reflects the latest corrections.
//
// Staff-relative diatonic positions (step 14 convention, used by every
// field named `position`): bottom staff line 0, first space 1, middle line
// 4, top line 8, first space above 9, first ledger line above 10, second
// ledger line above 12; first space below -1, first ledger line below -2,
// second -4, and so on. (Staff::stepAt uses the opposite, top-down "step":
// position = 8 - step.) No pitch or octave is derived here.

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "navasync/common/result.hpp"
#include "navasync/models/staff.hpp"
#include "navasync/models/symbol.hpp"
#include "navasync/recognition/recognition_input.hpp"

namespace navasync {

// --- staff-relative positions -----------------------------------------------------

/// Continuous staff-relative position of `p` on `staff` (local geometry at
/// p.x: curved lines and spacing variation are followed inside the staff;
/// outside it the local interline is extrapolated).
double staffPosition(const Staff& staff, Point p);
/// y of integer position `position` at column x.
double yForPosition(const Staff& staff, int position, double x);
/// Nearest integer position.
int quantizePosition(double position);
/// True for the even positions outside the staff (10, 12, ... and -2, -4, ...).
bool isLedgerPosition(int position);
/// Ledger positions a notehead at `position` needs, from the staff outwards
/// (11 → {10}; 12 → {10, 12}; -3 → {-2}; inside the staff → {}).
std::vector<int> requiredLedgerPositions(int position);

// --- configuration -----------------------------------------------------------------

struct LedgerLineDetectionConfig {
  /// Maximum stroke thickness (interlines); also at most
  /// `thickness_factor` × the staff's line thickness (+1 px).
  double max_thickness = 0.4;
  double thickness_factor = 3.0;
  /// Extent of a ledger line (interlines), noteheads it crosses included.
  double min_length = 0.9;
  double max_length = 4.5;
  /// Thin horizontal fragments shorter than this (interlines) are ignored.
  double min_segment = 0.2;
  /// Largest gap (interlines) bridged between two fragments at one height
  /// when the gap is filled with ink (a notehead or stem crossing the line).
  double merge_gap = 1.8;
  /// Maximum slope relative to the local staff lines (dy/dx).
  double max_slope = 0.08;
  /// Maximum distance (positions, i.e. half interlines) from an even
  /// ledger position.
  double position_tolerance = 0.45;
  /// Ledger lines searched on each side of a staff.
  int max_ledger_count = 6;
  /// A ledger line may extend this far (interlines) beyond the noteheads it
  /// supports on each side.
  double max_overhang = 1.3;
  /// Fraction of a notehead's width that a ledger line must cover.
  double min_head_overlap = 0.5;
  /// A candidate without notehead is kept as ambiguous when an unrecognised
  /// head-sized blob touches it (a missed notehead); otherwise rejected.
  bool keep_unassociated_with_blob = true;
  /// Staff assignment: score margin below which two staves are ambiguous.
  double assignment_margin = 0.5;
  /// Noteheads further than this (interlines) outside a staff are not
  /// assigned to it.
  double max_staff_distance = 8.0;
  double min_confidence = 0.3;
  /// Keep rejected candidates (with reasons) in the result.
  bool keep_rejected = true;

  [[nodiscard]] Status validate() const;
};

// --- detection ---------------------------------------------------------------------

/// A detected ledger line (deskewed coordinates).
struct LedgerLine {
  SymbolId id;
  std::size_t page_index = 0;
  int staff_index = -1;
  int system_index = -1;
  BoundingBox bounds;
  Point left;   // centre-line end points
  Point right;
  double thickness = 0.0;     // pixels
  double length = 0.0;        // interlines
  double interline = 0.0;     // local interline of its staff
  double continuous_position = 0.0;
  int position = 0;           // even, outside 0..8
  double residual = 0.0;      // continuous - position
  RecognitionConfidence confidence = 0.0;
  RecognitionStatus status = RecognitionStatus::kRecognized;
  /// Supported noteheads (also as relationships in the graph).
  std::vector<SymbolId> noteheads;
  /// Between the two staves of a system (the staff is decided by its notes).
  bool between_staves = false;
  /// Another staff on which the line also fits (between staves), or -1.
  int alternative_staff = -1;
  std::vector<std::string> warnings;
};

/// Every examined candidate, for debugging and the recognition report.
struct LedgerLineCandidate {
  BoundingBox bounds;
  Point left, right;
  int staff_index = -1;
  double thickness = 0.0;  // pixels
  double length = 0.0;     // interlines
  double slope = 0.0;      // relative to the staff lines
  double continuous_position = 0.0;
  int position = 0;
  double score = 0.0;
  bool accepted = false;
  /// "too_thick", "too_short", "too_long", "sloped", "inside_staff",
  /// "off_position", "too_far", "no_notehead", "beam", "accidental", "rest",
  /// "clef", "duplicate", "low_confidence"; empty when accepted.
  std::string rejection;
};

/// A notehead whose staff changed because of ledger evidence.
struct StaffReassignment {
  SymbolId notehead;
  int from_staff = -1;
  int to_staff = -1;
};

struct LedgerLineDetectionResult {
  std::vector<LedgerLine> ledger_lines;  // ids G1.. in reading order
  std::vector<LedgerLineCandidate> candidates;
  std::vector<StaffReassignment> reassignments;
  /// Noteheads whose staff assignment stays ambiguous (alternatives kept).
  std::vector<SymbolId> ambiguous_noteheads;
  std::vector<std::string> warnings;
  double elapsed_ms = 0.0;
};

/// Detects ledger lines on the staff-removed page: thin horizontal strokes
/// are isolated by a vertical run-length filter (noteheads, stems, beams and
/// text strokes are thicker or vertical), assembled into lines across the
/// noteheads and stems that cross them, and validated by thickness, length,
/// slope, staff-relative position and the noteheads they support. All
/// thresholds scale with the local interline and staff line thickness.
class LedgerLineDetector {
 public:
  explicit LedgerLineDetector(LedgerLineDetectionConfig config = {});
  [[nodiscard]] const LedgerLineDetectionConfig& config() const noexcept { return config_; }

  /// `graph` supplies the noteheads (and beams, accidentals, rests, clefs to
  /// exclude, stems for staff assignment); it is only read. Ledger lines of
  /// the graph are ignored (pass a graph without them for a fresh run).
  [[nodiscard]] Result<LedgerLineDetectionResult> detect(const RecognitionInput& input, const SymbolGraph& graph) const;

 private:
  LedgerLineDetectionConfig config_;
};

/// The graph symbol of a detected ledger line (original coordinates through
/// `transform`).
MusicalSymbol toSymbol(const LedgerLine& ledger, const CoordinateTransform& transform);

/// Adds the detected ledger lines and their notehead relationships to the
/// graph and applies the staff reassignments to automatic noteheads that no
/// user edited or verified.
void applyLedgerLines(SymbolGraph& graph, const LedgerLineDetectionResult& result, const StaffDetectionResult& staves,
                      const CoordinateTransform& transform);

/// Fills the derived attributes of a ledger line symbol from its geometry
/// and staff (end points default to the box's horizontal centre line):
/// position, position_continuous, residual, side (+1 above, -1 below),
/// interline, length_interlines, thickness_px; subtype "above"/"below"
/// ("unknown" without staff).
void deriveLedgerLineAttributes(MusicalSymbol& symbol, const StaffDetectionResult& staves);

// --- staff assignment --------------------------------------------------------------

/// One staff a notehead may belong to.
struct StaffCandidate {
  int staff_index = -1;
  double score = 0.0;
  double continuous_position = 0.0;
  int position = 0;
  int ledgers_required = 0;
  int ledgers_found = 0;  // ledger lines of the graph at the required positions
  bool stem_support = false;  // shares a stem with noteheads of this staff
};

/// Staff candidates of a notehead, best first, from its position, the
/// ledger lines of `graph` at the positions each staff would require, and
/// the noteheads sharing its stem. Empty when no staff is near.
std::vector<StaffCandidate> staffCandidates(const SymbolGraph& graph, const StaffDetectionResult& staves,
                                            const MusicalSymbol& notehead, double max_distance = 8.0);

/// Noteheads of `graph` that `ledger` (a ledger line symbol) geometrically
/// supports: on its staff, at a position needing a ledger line at the line's
/// position, and covered horizontally. Pairs of notehead id and horizontal
/// distance (interlines), nearest first. Existing relationships are not
/// consulted.
std::vector<std::pair<SymbolId, double>> ledgerLineSupportedNoteheads(const SymbolGraph& graph,
                                                                      const StaffDetectionResult& staves,
                                                                      const MusicalSymbol& ledger);

// --- extended staff geometry -------------------------------------------------------

/// Where the evidence for a ledger position comes from. Never renumber.
enum class LedgerEvidence : int {
  kDetected = 0,  // a recognised ledger line (physically observed)
  kManual = 1,    // a ledger line added by the user
  kInferred = 2,  // expected from the geometry; no line observed
};
std::string_view toString(LedgerEvidence evidence) noexcept;

/// A ledger position a notehead requires.
struct RequiredLedger {
  int position = 0;
  double y = 0.0;  // expected centre at the notehead's x
  LedgerEvidence evidence = LedgerEvidence::kInferred;
  std::optional<SymbolId> ledger;  // the observed line, if any
};

/// How a notehead's staff was decided.
enum class StaffAssignmentStatus : int {
  kAutomatic = 0,   // clear from the geometry
  kAmbiguous = 1,   // alternatives score nearly as well
  kManual = 2,      // set or verified by a user (never changed automatically)
  kUnassigned = 3,  // no staff near
};
std::string_view toString(StaffAssignmentStatus status) noexcept;

struct NoteheadGeometry {
  SymbolId notehead;
  std::size_t page_index = 0;
  int staff_index = -1;
  int system_index = -1;
  /// Staff index stored in the graph (differs from `staff_index` when the
  /// evidence changed after recognition and the head is automatic).
  int graph_staff_index = -1;
  StaffAssignmentStatus assignment = StaffAssignmentStatus::kUnassigned;
  std::vector<StaffCandidate> candidates;
  Point center;           // deskewed
  Point original_center;  // imported page
  double continuous_position = 0.0;
  int position = 0;
  double residual = 0.0;     // continuous - position
  /// 0 (certain) .. 1: residual, staff ambiguity and missing ledger evidence.
  double uncertainty = 0.0;
  /// "staff_lines" (inside the staff), "ledger_line" (measured from the
  /// nearest observed ledger line) or "extrapolated" (local interline).
  std::string reference;
  std::optional<SymbolId> reference_ledger;
  std::vector<RequiredLedger> required_ledgers;
  /// Ledger lines associated in the graph.
  std::vector<SymbolId> ledger_lines;
  std::vector<std::string> warnings;
};

struct LedgerLineGeometry {
  SymbolId id;
  std::size_t page_index = 0;
  int staff_index = -1;
  int system_index = -1;
  LedgerEvidence evidence = LedgerEvidence::kDetected;
  bool verified = false;
  bool user_edited = false;
  RecognitionConfidence confidence = 0.0;
  RecognitionStatus status = RecognitionStatus::kRecognized;
  BoundingBox bounds, original_bounds;
  Point left, right, original_left, original_right;
  double continuous_position = 0.0;
  int position = 0;
  double residual = 0.0;
  std::vector<SymbolId> noteheads;
  std::vector<std::string> warnings;
};

/// Extent of one staff including its ledger positions.
struct ExtendedStaff {
  int staff_index = -1;
  int system_index = -1;
  double interline = 0.0;
  double line_thickness = 0.0;
  /// Lowest and highest position used by a notehead or ledger line (0..8 at least).
  int min_position = 0;
  int max_position = 8;
  /// Observed ledger positions (detected or manual) and those only inferred.
  std::vector<int> observed_ledger_positions;
  std::vector<int> inferred_ledger_positions;
  int notehead_count = 0;
  int ambiguous_noteheads = 0;
};

struct ExtendedStaffGeometry {
  std::size_t page_index = 0;
  std::vector<ExtendedStaff> staves;
  std::vector<NoteheadGeometry> noteheads;
  std::vector<LedgerLineGeometry> ledger_lines;
  std::vector<std::string> warnings;

  [[nodiscard]] const NoteheadGeometry* notehead(const SymbolId& id) const;
  [[nodiscard]] const LedgerLineGeometry* ledgerLine(const SymbolId& id) const;
};

/// Rebuilds the extended geometry from the current graph (corrections
/// included). Reads only; recognition results are not modified.
ExtendedStaffGeometry buildExtendedStaffGeometry(const SymbolGraph& graph, const StaffDetectionResult& staves,
                                                 const CoordinateTransform& transform, std::size_t page_index,
                                                 const LedgerLineDetectionConfig& config = {});

/// Interpretation warnings of one ledger line of the graph (codes as in
/// validateGraph: ledger_line_without_notehead, ledger_line_off_position,
/// ledger_line_inside_staff, ledger_association_implausible).
std::vector<std::string> ledgerLineWarnings(const SymbolGraph& graph, const StaffDetectionResult& staves,
                                            const MusicalSymbol& ledger);

// --- recalculation after corrections -----------------------------------------------

/// What a recalculation changed (applied by the caller, e.g. as one
/// undoable correction transaction).
struct LedgerRecalculation {
  /// Automatic ledger lines (never edited or verified by a user) to remove.
  std::vector<SymbolId> removed;
  /// New detections to add (origin automatic), each with the indexes of
  /// `noteheads` it supports.
  std::vector<MusicalSymbol> added;
  std::vector<std::vector<SymbolId>> added_noteheads;
  /// Automatic relationships to remove / add for ledger lines that stay.
  std::vector<SymbolRelationship> unrelated;
  std::vector<SymbolRelationship> related;
  /// Detections suppressed because the user deleted that ledger line.
  int suppressed = 0;
};

/// Plans a recalculation on the corrected graph. With `redetect`, automatic
/// ledger lines are detected again from the image using the corrected
/// noteheads (user-made, edited or verified ledger lines are kept; new
/// detections matching one in `deleted` — ledger lines the user removed —
/// are suppressed). Associations of kept ledger lines are recomputed;
/// manual (user-made) relationships are never removed.
Result<LedgerRecalculation> planLedgerRecalculation(const RecognitionInput& input, const SymbolGraph& corrected,
                                                    const std::vector<MusicalSymbol>& deleted, bool redetect,
                                                    const LedgerLineDetectionConfig& config = {});

// --- exports -----------------------------------------------------------------------

/// `navasync.ledger_lines/1`: every ledger line of the graph with ids, page,
/// system, staff, bounds and end points (deskewed and original), positions,
/// noteheads, confidence, provenance, verification, status and warnings.
std::string recognizedLedgerLinesToJson(const ExtendedStaffGeometry& geometry, int indent = 2);
/// `navasync.ledger_line_associations/1`: ledger line ↔ notehead links
/// (with provenance) and, per notehead, required positions and evidence.
std::string ledgerLineAssociationsToJson(const SymbolGraph& graph, const ExtendedStaffGeometry& geometry,
                                         int indent = 2);
/// `navasync.extended_staff_geometry/1`: per staff extent and ledger
/// positions; per notehead continuous/quantised position, residual,
/// uncertainty, reference and required ledgers (detected/manual/inferred).
std::string extendedStaffGeometryToJson(const ExtendedStaffGeometry& geometry, int indent = 2);
/// `navasync.staff_assignment/1`: notehead staff assignments with status
/// and candidates.
std::string staffAssignmentReportToJson(const ExtendedStaffGeometry& geometry, int indent = 2);
/// `navasync.ledger_line_report/1`: counts by provenance, position and
/// status, candidate rejections, missing evidence, timings and warnings.
std::string ledgerLineReportToJson(const ExtendedStaffGeometry& geometry, const LedgerLineDetectionResult* detection,
                                   int indent = 2);

}  // namespace navasync
