#pragma once

// Barline recognition (phase 3, step 12).
//
// Barlines are found as vertical strokes that cover the full height of a
// staff (top line to bottom line) on the staff-free image, measured column
// by column along the modelled staff lines so that slightly tilted or curved
// staves are followed. Each stroke is traced vertically to find its true
// extent: a barline ends at the outer lines of a staff, or continues to the
// next staff of its system (a system barline or a piano barline drawn
// through both staves). Strokes that end elsewhere (stems, clef bodies,
// brackets, text), that carry a notehead, that lie inside a recognised clef
// or accidental, or that are too wide are rejected and kept as candidates
// with the reason.
//
// Accepted strokes of one staff that lie close together form one barline.
// Line thickness is compared with the page's thin barline width (heavy vs
// thin lines), and pairs of repeat dots in the second and third staff spaces
// next to the lines are searched for. The pattern of thin/heavy lines and
// the side(s) of the dots give the barline type (single, double, final,
// start/end/combined repeat); patterns that fit no type, or fit several, are
// kept as unknown/ambiguous with alternatives for manual review.

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "navasync/common/result.hpp"
#include "navasync/models/symbol.hpp"
#include "navasync/recognition/recognition_input.hpp"

namespace navasync {

/// Kind of barline. Values are serialised; never renumber.
enum class BarlineType : int {
  kUnknown = 0,
  kSingle = 1,
  kDouble = 2,          // two thin lines
  kFinal = 3,           // thin + heavy
  kStartRepeat = 4,     // heavy + thin + dots on the right
  kEndRepeat = 5,       // dots on the left + thin + heavy
  kEndStartRepeat = 6,  // dots on both sides (combined repeat)
};
/// "single", "double", "final", "start_repeat", "end_repeat",
/// "end_start_repeat", "unknown".
std::string_view toString(BarlineType type) noexcept;
bool parseBarlineType(std::string_view name, BarlineType& type);
/// The six recognised types, in enum order.
std::vector<BarlineType> barlineTypes();
/// True for the three repeat types.
bool isRepeatBarline(BarlineType type) noexcept;
/// Sides on which a barline type has repeat dots: -1 left, +1 right, both.
bool barlineHasDotsLeft(BarlineType type) noexcept;
bool barlineHasDotsRight(BarlineType type) noexcept;

/// Parameters of barline recognition (lengths in interlines of the staff).
struct BarlineRecognitionConfig {
  /// Minimum share of the staff height (top line to bottom line) a column
  /// must be inked to belong to a barline stroke.
  double min_coverage = 0.85;
  /// A barline ends within this distance of the staff's outer lines (or of
  /// the outer lines of another staff of its system).
  double end_tolerance = 0.5;
  /// Vertical interruptions bridged while tracing a stroke (scan gaps).
  double max_gap = 0.3;
  /// Maximum width of one barline stroke (heavy lines included).
  double max_line_width = 0.85;
  /// Lines closer than this (edge to edge) belong to one barline.
  double group_gap = 1.0;
  /// A line is heavy when at least this factor wider than the page's thin
  /// barline width, and at least `min_heavy_width` wide.
  double heavy_ratio = 1.8;
  double min_heavy_width = 0.28;
  /// Repeat dots: size range, and maximum distance from the barline's outer
  /// line (edge to edge).
  double dot_min_size = 0.22;
  double dot_max_size = 0.8;
  double dot_max_distance = 1.3;
  /// Vertical tolerance of a dot's centre around steps 3 and 5 (in steps).
  double dot_step_tolerance = 0.8;
  /// Margin left of the staff start / right of its end that is searched.
  double side_margin = 0.6;
  /// Minimum barline confidence.
  double min_confidence = 0.35;
  /// Best and second-best type closer than this: ambiguous.
  double ambiguity_margin = 0.15;
  /// Strokes that coincide with a stem carrying a notehead are accepted as
  /// barlines (flagged for review) only with this much more evidence:
  /// both ends on staff lines and aligned with a barline of another staff.
  bool resolve_stem_conflicts = true;
  bool keep_rejected = true;

  [[nodiscard]] Status validate() const;
};

/// One vertical line of a barline (deskewed coordinates).
struct BarlineLine {
  double x = 0.0;      // centre column
  double width = 0.0;  // pixels
  double top = 0.0;    // traced extent (rows)
  double bottom = 0.0;
  bool heavy = false;
};

/// A recognised barline. One barline may span several staves of a system
/// (drawn through the gaps between them); a barline interrupted between
/// staves is one barline per staff, aligned later by measure reconstruction.
struct Barline {
  SymbolId id;
  std::size_t page_index = 0;
  /// Staves the barline covers (contiguous, top to bottom).
  int first_staff = -1;
  int last_staff = -1;
  BoundingBox bounds;
  Point center;
  BarlineType type = BarlineType::kUnknown;
  std::vector<BarlineLine> lines;  // left to right
  /// Repeat dots found on the left / right of the lines.
  std::vector<SymbolId> dots;
  int dots_left = 0;
  int dots_right = 0;
  RecognitionConfidence confidence = 0.0;
  RecognitionStatus status = RecognitionStatus::kRecognized;
  std::vector<AlternativeClassification> alternatives;
  /// At the start of the staff (the line joining a system's staves).
  bool system_start = false;
  /// Drawn continuously through the gaps between the staves it spans.
  bool connected = true;
  /// Stems the barline geometrically coincides with (left for review).
  std::vector<SymbolId> conflicting_stems;
  std::vector<std::string> warnings;
};

/// A dot of a repeat sign.
struct RepeatDot {
  SymbolId id;
  std::size_t page_index = 0;
  int staff_index = -1;
  BoundingBox bounds;
  Point center;
  double staff_step = 0.0;
  SymbolId barline;
  int side = 0;  // -1 left of the barline, +1 right
  RecognitionConfidence confidence = 0.0;
};

/// Every examined vertical stroke (accepted or rejected).
struct BarlineCandidate {
  BoundingBox bounds;
  int staff_index = -1;
  double width = 0.0;     // pixels
  double coverage = 0.0;  // share of the staff height inked
  double top = 0.0, bottom = 0.0;
  /// Distance of the ends from the staff lines they should meet (interlines;
  /// negative = beyond the line).
  double top_offset = 0.0, bottom_offset = 0.0;
  int first_staff = -1, last_staff = -1;
  double score = 0.0;
  bool accepted = false;
  std::string rejection;
  /// Overlapping symbols that explain the stroke otherwise.
  std::vector<SymbolId> conflicts;
};

struct BarlineDetectionResult {
  std::vector<Barline> barlines;
  std::vector<RepeatDot> dots;
  std::vector<BarlineCandidate> candidates;
  /// Page thin-line width (pixels) used to tell heavy lines.
  double thin_width = 0.0;
  /// Dot-like components examined and rejected (reason per box).
  std::vector<std::pair<BoundingBox, std::string>> rejected_dots;
  std::vector<std::string> warnings;
  double elapsed_ms = 0.0;
};

/// Recognised symbols the barline detector takes into account (from the
/// earlier stages or from a corrected graph).
struct BarlineContext {
  struct Item {
    SymbolId id;
    BoundingBox bounds;
    Point center;
    double confidence = 0.0;
    bool verified = false;
    bool manual = false;
  };
  std::vector<Item> noteheads;
  std::vector<Item> stems;
  std::vector<Item> clefs;
  std::vector<Item> accidentals;
  std::vector<Item> rests;
  /// Barlines already present (for localized detection: duplicates).
  std::vector<Item> barlines;
};
/// The context of a symbol graph.
BarlineContext barlineContextOf(const SymbolGraph& graph);

class BarlineRecognizer {
 public:
  explicit BarlineRecognizer(BarlineRecognitionConfig config = {});
  [[nodiscard]] const BarlineRecognitionConfig& config() const noexcept { return config_; }
  /// Finds barlines and repeat dots on the page. Ids are assigned in reading
  /// order (first staff, then x).
  [[nodiscard]] Result<BarlineDetectionResult> recognize(const RecognitionInput& input,
                                                         const BarlineContext& context) const;

 private:
  BarlineRecognitionConfig config_;
};

// --- symbol helpers (pipeline, correction, exports) ------------------------------

/// Barline symbol of the graph model: subtype = type, staff_index = first
/// staff, attributes first_staff, last_staff, lines, line<i>_x, line<i>_width,
/// line<i>_top_y, line<i>_bottom_y, line<i>_heavy, system_start, connected,
/// interline.
MusicalSymbol toSymbol(const Barline& barline, const StaffDetectionResult& staves);
MusicalSymbol toSymbol(const RepeatDot& dot);

/// Lines of a barline symbol (from its attributes; synthesised from its
/// type and box when the attributes are missing).
std::vector<BarlineLine> barlineLines(const MusicalSymbol& barline);
/// Writes `lines` into the symbol's attributes (replacing earlier ones).
void setBarlineLines(MusicalSymbol& barline, const std::vector<BarlineLine>& lines);
/// Lines a barline of `type` would have inside `box` (thin width `thin`).
std::vector<BarlineLine> synthesizeBarlineLines(BarlineType type, const BoundingBox& box, double thin, double interline);
/// Staves covered by a barline symbol: [first_staff, last_staff] from its
/// attributes, else from staff_index.
std::pair<int, int> barlineStaffRange(const MusicalSymbol& barline);
/// Staves whose top-to-bottom line extent the box covers (at least 60 %);
/// {-1, -1} when none.
std::pair<int, int> stavesCoveredBy(const StaffDetectionResult& staves, const BoundingBox& box);
/// Repeat dots linked to a barline symbol, and on which side.
struct BarlineDots {
  std::vector<SymbolId> left;
  std::vector<SymbolId> right;
};
BarlineDots barlineDots(const SymbolGraph& graph, const MusicalSymbol& barline);
/// Type that a barline's lines and dots support (dots from the graph).
BarlineType inferBarlineType(const std::vector<BarlineLine>& lines, int dots_left, int dots_right,
                             std::vector<AlternativeClassification>* alternatives = nullptr, double* certainty = nullptr);
/// Interpretation warnings of a barline symbol in a graph.
std::vector<std::string> barlineWarnings(const SymbolGraph& graph, const MusicalSymbol& barline);

}  // namespace navasync
