#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include <opencv2/core/mat.hpp>

#include "navasync/common/result.hpp"
#include "navasync/models/symbol.hpp"
#include "navasync/recognition/accidental/accidental_recognition.hpp"
#include "navasync/recognition/barline/barline_recognition.hpp"
#include "navasync/recognition/key/key_signature.hpp"
#include "navasync/recognition/ledger/ledger_lines.hpp"
#include "navasync/recognition/time/time_signature.hpp"
#include "navasync/recognition/beam/beam_flag_detection.hpp"
#include "navasync/recognition/clef/clef_recognition.hpp"
#include "navasync/recognition/dot/augmentation_dots.hpp"
#include "navasync/recognition/rest/rest_recognition.hpp"
#include "navasync/recognition/notehead/notehead_detection.hpp"
#include "navasync/recognition/recognition_input.hpp"
#include "navasync/recognition/stem/stem_detection.hpp"

namespace navasync {

/// Recognition stages in pipeline order.
enum class RecognitionStage : int {
  kNoteheads = 0,
  kStems = 1,       // requires noteheads
  kBeamsFlags = 2,  // requires stems
  kClefs = 3,
  kRests = 4,  // ignores ink recognised by the earlier stages
  kAccidentals = 5,  // requires noteheads and stems (association, ignored ink)
  kBarlines = 6,     // uses noteheads and stems (stem/barline discrimination); repeat dots
  kLedgerLines = 7,  // step 14: requires noteheads (and stems for staff assignment)
  kAugmentationDots = 8,  // step 16: requires noteheads (rests used when recognised)
};
std::string_view toString(RecognitionStage stage) noexcept;
/// Parse "noteheads", "stems", "beams_flags", "clefs", "rests", "accidentals",
/// "barlines", "ledger_lines", "augmentation_dots";
/// false if unknown.
bool parseRecognitionStage(std::string_view name, RecognitionStage& stage);
/// All stages in pipeline order.
std::vector<RecognitionStage> allRecognitionStages();

/// Configuration of the symbol recognition stages run after staff removal.
struct RecognitionConfig {
  /// Master switch (false: the pipeline stops after staff removal).
  bool enabled = true;
  /// Per-stage switches.
  bool noteheads = true;
  bool stems = true;
  bool beams_flags = true;
  bool clefs = true;
  bool rests = true;
  bool accidentals = true;
  bool barlines = true;
  bool ledger_lines = true;
  bool augmentation_dots = true;

  NoteheadDetectionConfig notehead;
  StemDetectionConfig stem;
  BeamFlagDetectionConfig beam;
  ClefRecognitionConfig clef;
  RestRecognitionConfig rest;
  AccidentalRecognitionConfig accidental;
  BarlineRecognitionConfig barline;
  /// Key signatures (step 13.1): run with the accidental stage, after all
  /// stages, on the final graph.
  KeySignatureConfig key_signature;
  /// Time signatures (step 13.2): run with the barline stage, on the final
  /// graph.
  TimeSignatureConfig time_signature;
  /// Ledger lines and staff assignment (step 14): run last, on the final graph.
  LedgerLineDetectionConfig ledger;
  /// Augmentation dots (step 16): run last, on the final graph.
  AugmentationDotConfig dot;

  [[nodiscard]] Status validate() const;
  [[nodiscard]] bool stageEnabled(RecognitionStage stage) const;
  /// Enable exactly the given stages (plus the stages they depend on).
  void enableOnly(const std::vector<RecognitionStage>& stages);
};

/// Set a numeric recognition parameter by its dotted name, e.g.
/// "notehead.opening_size" (booleans: 0/1). Used by the CLI and the future
/// C ABI so that every parameter is configurable without recompiling.
Status setRecognitionParameter(RecognitionConfig& config, std::string_view name, double value);
/// Names of all parameters accepted by setRecognitionParameter().
std::vector<std::string> recognitionParameterNames();
/// Current value of a recognition parameter (flags: 0 or 1).
Result<double> getRecognitionParameter(const RecognitionConfig& config, std::string_view name);
/// True when the parameter is a flag (0/1), false for numbers.
bool recognitionParameterIsFlag(std::string_view name);

struct StageTiming {
  std::string stage;
  double elapsed_ms = 0.0;
};

/// Everything recognised on one page.
struct SymbolRecognitionResult {
  std::size_t page_index = 0;
  bool performed = false;
  std::vector<RecognitionStage> stages_run;
  /// Page interline used for scale (global staff interline; 0 if no staff).
  double interline = 0.0;

  /// Noteheads after refinement by later stages (a hollow head with a stem
  /// is a half note).
  NoteheadDetectionResult noteheads;
  StemDetectionResult stems;
  BeamFlagDetectionResult beams_flags;
  ClefRecognitionResult clefs;
  RestRecognitionResult rests;
  AccidentalRecognitionResult accidentals;
  /// Barlines and repeat dots (step 12). Measures are derived from the graph
  /// (see navasync/recognition/measure/measure.hpp).
  BarlineDetectionResult barlines;
  /// Key signatures of the page (step 13.1); the accidentals' "context"
  /// attribute in the graph follows them.
  KeySignatureResult key_signatures;
  /// Time signatures of the page (step 13.2); the graph is not modified.
  TimeSignatureResult time_signatures;
  /// Ledger lines (step 14) with candidates and staff reassignments; the
  /// accepted lines and their notehead relationships are in the graph.
  LedgerLineDetectionResult ledger_lines;
  /// Augmentation dots (step 16) with rejected candidates; the accepted dots
  /// and their note/rest relationships are in the graph.
  AugmentationDotResult augmentation_dots;
  /// Noteheads re-classified from stem evidence.
  std::size_t noteheads_retyped = 0;
  /// Noteheads removed because they lie inside a recognised clef (with the
  /// stems, beams and flags that only depended on them). Ids are not
  /// reused, so removed ids leave gaps.
  std::size_t noteheads_removed = 0;
  /// Hollow noteheads removed after stem detection because a single stroke
  /// runs through them on both sides with no other head along it (the
  /// closed part of a digit such as "4"; a note's stem leaves its head in
  /// one direction).
  std::size_t noteheads_on_strokes = 0;
  /// Noteheads removed because they lie inside a recognised accidental (a
  /// flat's bowl or a natural's centre).
  std::size_t noteheads_in_accidentals = 0;

  /// Common representation of every recognised symbol and relationship
  /// (deskewed coordinates plus original-page coordinates).
  SymbolGraph graph;
  /// Warnings of every stage, prefixed with the stage name.
  std::vector<std::string> warnings;
  std::vector<StageTiming> timings;
  double elapsed_ms = 0.0;
};

/// Runs the enabled recognition stages in order and assembles the symbol
/// graph. Stages only read the input images.
class SymbolRecognizer {
 public:
  explicit SymbolRecognizer(RecognitionConfig config = {});
  [[nodiscard]] const RecognitionConfig& config() const noexcept { return config_; }
  [[nodiscard]] Result<SymbolRecognitionResult> recognize(const RecognitionInput& input) const;

 private:
  RecognitionConfig config_;
};

// --- serialisation --------------------------------------------------------------

/// `navasync.symbols/1`: every symbol of the graph (id, type, subtype,
/// status, staff, bounds and centre in deskewed and original coordinates,
/// confidence, alternatives, attributes).
std::string recognizedSymbolsToJson(const SymbolRecognitionResult& result, int indent = 2);
class JsonWriter;
/// One symbol object as written in `navasync.symbols/1` (for embedding in
/// other documents, e.g. correction sets).
void writeSymbolJson(JsonWriter& writer, const MusicalSymbol& symbol);
/// `navasync.relationships/1`: the relationships of the graph.
std::string symbolRelationshipsToJson(const SymbolRecognitionResult& result, int indent = 2);
/// `navasync.recognition_report/1`: stages, timings, counts per type,
/// subtype and status, confidence statistics, rejected-candidate reasons and
/// warnings.
std::string recognitionReportToJson(const SymbolRecognitionResult& result, int indent = 2);

// --- debug overlays ---------------------------------------------------------------

/// Background for overlays: a grey or BGR image, or a binary image (ink =
/// 255, shown as black on white) when `background_is_binary`.
struct OverlayBackground {
  cv::Mat image;
  bool is_binary = false;
};

/// Noteheads: ellipse-fitting boxes coloured by type with "<id> <type> <conf>".
Result<cv::Mat> drawNoteheadOverlay(const OverlayBackground& background, const SymbolRecognitionResult& result);
/// Stems as centre lines (green up, blue down, orange ambiguous) with ids
/// and confidence, linked to their noteheads; rejected candidates in grey
/// when `show_rejected`.
Result<cv::Mat> drawStemOverlay(const OverlayBackground& background, const SymbolRecognitionResult& result,
                                bool show_rejected = true);
/// Beams (centre band coloured by level, partial beams dashed) and flags
/// (box with count) with their stem links and ids.
Result<cv::Mat> drawBeamFlagOverlay(const OverlayBackground& background, const SymbolRecognitionResult& result);
/// Clefs: box, type and reference line (a horizontal mark across the staff),
/// unsupported clefs dashed with their alternative name.
Result<cv::Mat> drawClefOverlay(const OverlayBackground& background, const SymbolRecognitionResult& result);
/// Rests: box with type, confidence and (whole/half) the touching line.
Result<cv::Mat> drawRestOverlay(const OverlayBackground& background, const SymbolRecognitionResult& result);
/// Accidentals (from the symbol graph, so manual corrections show): box
/// coloured by context (local / potential key signature / unknown), class,
/// id and score, a line to each associated notehead (dashed when ambiguous,
/// thick when manual), unassociated local accidentals in red.
Result<cv::Mat> drawAccidentalOverlay(const OverlayBackground& background, const SymbolRecognitionResult& result);

// --- accidental exports (step 11) ------------------------------------------------

/// `navasync.accidentals/1`: every accidental of the graph (corrections
/// included) with class, alteration, staff, notehead, association status,
/// context, provenance, verification, alternatives and warnings.
std::string recognizedAccidentalsToJson(const SymbolRecognitionResult& result, int indent = 2);
/// recognized_clefs.json (navasync.clefs/1): the graph's clefs and the step 9
/// candidates with their features and rejection reasons.
std::string recognizedClefsToJson(const SymbolRecognitionResult& result, int indent = 2);
/// `navasync.accidental_associations/1`: accidental → notehead links with
/// their geometry and status.
std::string accidentalAssociationsToJson(const SymbolRecognitionResult& result, int indent = 2);
/// `navasync.accidental_report/1`: counts per class, context and status,
/// candidate rejections, removed noteheads, timings and warnings.
std::string accidentalReportToJson(const SymbolRecognitionResult& result, int indent = 2);
/// Interpretation warnings of one accidental symbol of the graph.
std::vector<std::string> accidentalWarnings(const SymbolGraph& graph, const MusicalSymbol& accidental);
/// Ledger lines (step 14) from the extended geometry of the current graph:
/// detected (green), manual (blue), ambiguous (orange), with warnings (red),
/// their notehead links, and inferred-only ledger positions (dashed magenta).
Result<cv::Mat> drawLedgerLineOverlay(const OverlayBackground& background, const SymbolRecognitionResult& result,
                                      const ExtendedStaffGeometry& geometry);
/// Extended staff geometry: ledger positions above/below each staff
/// (observed green, inferred magenta), and each notehead's position coloured
/// by staff assignment (automatic, ambiguous, manual, unassigned).
Result<cv::Mat> drawExtendedStaffGeometryOverlay(const OverlayBackground& background, const StaffDetectionResult& staves,
                                                 const ExtendedStaffGeometry& geometry);
/// Every symbol of the graph, coloured by type, with its relationships.
Result<cv::Mat> drawSymbolOverlay(const OverlayBackground& background, const SymbolRecognitionResult& result);

}  // namespace navasync
