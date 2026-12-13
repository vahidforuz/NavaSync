#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

#include <opencv2/core/mat.hpp>

#include "navasync/common/result.hpp"
#include "navasync/deskewing/deskew.hpp"
#include "navasync/document/document.hpp"
#include "navasync/models/staff.hpp"
#include "navasync/preprocessing/preprocessing.hpp"
#include "navasync/recognition/symbol_recognition.hpp"
#include "navasync/recognition/context/musical_context.hpp"
#include "navasync/recognition/duration/duration.hpp"
#include "navasync/recognition/pitch/pitch.hpp"
#include "navasync/staff/staff_detection.hpp"
#include "navasync/staff/staff_removal.hpp"

namespace navasync {

/// Configuration of the complete pipeline:
/// import → preprocess → deskew → detect staves → remove staff lines →
/// symbol recognition (noteheads, ...).
struct PipelineConfig {
  ImportOptions import;
  PreprocessingConfig preprocessing;
  bool deskew_enabled = true;
  DeskewConfig deskew;
  StaffDetectionConfig staff_detection;
  StaffRemovalConfig staff_removal;
  RecognitionConfig recognition;
  /// Step 15: pitch interpretation after the musical context (needs barlines).
  bool pitch_enabled = true;
  PitchInterpretationConfig pitch;
  /// Step 16: durations of the interpreted notes and of the rests (needs pitch_enabled).
  bool duration_enabled = true;
  DurationInterpretationConfig duration;

  [[nodiscard]] Status validate() const;
};

/// Everything produced for one page. All images are independent copies; the
/// imported page (`original`) is never modified.
struct PageResult {
  std::size_t page_index = 0;
  PageMetadata page;
  cv::Mat original;
  PreprocessingResult preprocessing;
  /// Deskew decision and the corrected binary/grey/colour images (identity
  /// transform and plain copies when deskewing is disabled).
  DeskewResult deskew;
  /// Staff geometry in deskewed-image coordinates.
  StaffDetectionResult staves;
  StaffRemovalResult removal;
  /// Recognised symbols (deskewed coordinates; original coordinates in each
  /// symbol). `recognition.performed` is false when recognition is disabled.
  SymbolRecognitionResult recognition;
  /// Derived from the corrected graph; may be recalculated without rerunning recognition.
  MeasureStructure measures;
  MusicalContextResolutionResult musical_context;
  /// Step 15, derived like the context (see interpretPagePitches()).
  PitchInterpretation pitch;
  /// Step 16 rests and measure rhythm (note durations are in pitch.notes).
  DurationInterpretation duration;
  /// Warnings of every stage, prefixed with the stage name.
  std::vector<std::string> warnings;
  double elapsed_ms = 0.0;
};

class OmrPipeline {
 public:
  explicit OmrPipeline(PipelineConfig config = {});
  [[nodiscard]] const PipelineConfig& config() const noexcept { return config_; }

  /// Process one imported page.
  [[nodiscard]] Result<PageResult> processPage(const Page& page) const;

  /// Process selected pages (0-based indexes; empty = all) in order.
  [[nodiscard]] Result<std::vector<PageResult>> processDocument(const Document& document,
                                                                const std::vector<std::size_t>& pages = {}) const;

  /// open() + processDocument().
  [[nodiscard]] Result<std::vector<PageResult>> processFile(const std::filesystem::path& path,
                                                            const std::vector<std::size_t>& pages = {}) const;

 private:
  PipelineConfig config_;
};

/// Rebuild measures and context from corrected page inputs. Recognition
/// results and user corrections are read only; pages are processed in order.
Status recalculateMusicalContexts(std::vector<PageResult>& pages, int first_measure_index = 1);
Status recalculateMusicalContext(PageResult& page, int first_measure_index = 1);

/// Step 15: interprets the pitches of a page from its corrected graph,
/// measures and musical context (call after recalculateMusicalContext(s)).
/// Ledger evidence is expected when the ledger line stage ran.
Status interpretPagePitches(PageResult& page, const PitchInterpretationConfig& config = {});

/// Step 16: fills the durations of page.pitch.notes and interprets the rests
/// and measure rhythm (call after interpretPagePitches()).
Status interpretPageDurations(PageResult& page, const DurationInterpretationConfig& config = {});

/// JSON description of a processed page: page metadata, preprocessing and
/// deskew summary (with the coordinate transform), staff geometry (every
/// line's samples) and removal statistics.
std::string pageResultToJson(const PageResult& page, int indent = 2);

/// JSON summary of a processed document (metadata + per-page summary).
std::string documentSummaryToJson(const DocumentMetadata& metadata, const std::vector<PageResult>& pages,
                                  int indent = 2);

/// Write the artifacts of one page into `directory` (created if needed).
///
/// Always: processed.png (staff-removed binary) and staff_geometry.json.
/// With `debug`: 01_original.png, 02_grayscale.png, 03_normalized.png,
/// 04_binary.png, 05_deskewed.png, 06_deskewed_binary.png,
/// 07_staff_overlay.png, 08_staff_mask.png, 09_staff_removed.png and
/// 10_removal_comparison.png. Binary images are written as black ink on
/// white.
///
/// When symbol recognition ran, `recognition/` additionally receives
/// recognized_symbols.json, symbol_relationships.json and
/// recognition_report.json, and (with `debug` or `overlays`) one overlay per
/// stage (06_noteheads.png, ...) plus all_detected_symbols.png.
/// When barlines were recognised (step 12): recognized_barlines.json,
/// recognized_measures.json, symbol_measure_associations.json and
/// barline_recognition_report.json, with overlays 12_barlines.png and
/// 12_measures.png. Measures are numbered from `first_measure_index`
/// (continuing earlier pages; 1 = first page of the document).
/// When ledger lines were recognised or added (step 14):
/// recognized_ledger_lines.json, ledger_line_associations.json,
/// extended_staff_geometry.json, staff_assignment_report.json and
/// ledger_line_recognition_report.json (derived from the current graph, so
/// corrections are reflected), with overlays 14_ledger_lines.png and
/// 14_extended_staff_geometry.png.
/// When the musical context is available (step 12 ran) and `pitches` is
/// set (step 15): interpreted_notes.json, pitch_candidates.json,
/// pitch_recognition_report.json and interpretation_report.json, with the
/// overlay 15_pitch_interpretation.png.
/// Returns the written paths.
Result<std::vector<std::filesystem::path>> writePageArtifacts(const PageResult& page,
                                                              const std::filesystem::path& directory, bool debug,
                                                              bool overlays = false, int first_measure_index = 1,
                                                              const MusicalContextResolutionResult* context = nullptr,
                                                              bool pitches = true, bool durations = true);

/// Builds the recognition input of a processed page (deskewed binary,
/// staff-removed image, staff mask, staves and deskew transform).
RecognitionInput recognitionInput(const PageResult& page);

}  // namespace navasync
