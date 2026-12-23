#pragma once

// C++ implementation behind the C ABI: one open document, the pipeline
// configuration and, per page, the results of every stage.
//
// Concurrency: a single run at a time (run_active_). Stage computations run
// without holding the data mutex, so images, JSON and progress can be read
// while a run is in progress; results are stored under the mutex only if the
// page was not invalidated meanwhile (generation counter).

#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include <opencv2/core/mat.hpp>

#include "navasync/common/result.hpp"
#include "navasync/correction/correction_persistence.hpp"
#include "navasync/correction/inserted_systems.hpp"
#include "navasync/correction/symbol_editor.hpp"
#include "navasync/document/document.hpp"
#include "navasync/notation/musicxml.hpp"
#include "navasync/notation/score_renderer.hpp"
#include "navasync/pipeline/omr_pipeline.hpp"
#include "navasync/recognition/measure/measure.hpp"
#include "navasync/io/json_reader.hpp"

namespace navasync::capi {

constexpr int kStageCount = 15;

struct StageRecord {
  int state = 0;  // NS_STATE_*
  double elapsed_ms = 0.0;  // the stage's own computation (engine timing)
  double total_ms = 0.0;    // wall time of the call that produced it
  std::string error;
  std::vector<std::string> warnings;
};

struct PageData {
  std::array<StageRecord, kStageCount + 1> stages{};  // index 1..15
  std::uint64_t generation = 0;
  // Stage outputs (valid when the stage is COMPLETED).
  std::optional<Page> page;
  PreprocessingResult preprocessing;
  DeskewResult deskew;
  StaffDetectionResult staves;
  StaffRemovalResult removal;
  /// Recognition result produced by running stage s (6..13): the engine
  /// runs every recognition stage up to s, so each entry is self-contained.
  std::array<SymbolRecognitionResult, kStageCount + 1> recognition{};
  /// Manual corrections of the current recognition result (created on the
  /// first correction request; null while the page has no recognition).
  std::shared_ptr<CorrectionEditor> editor;
  /// Corrections waiting for a recognition result to be reconciled with
  /// (after invalidation, a re-run or an import).
  std::optional<CorrectionSet> carried;
  /// The set the current editor was reconciled from: carried again verbatim
  /// while the user has not changed anything since (so that a partial run
  /// does not lose what it could not place yet).
  std::optional<CorrectionSet> carried_source;

  // --- Blank score creation and page insertion ----------------------------------
  /// Page of the imported document shown here; -1: a blank page created in
  /// the application (no source image, never recognised).
  int source = -1;
  /// Stable identity of the page while pages are inserted, moved, duplicated
  /// and deleted (never reused within a session).
  std::uint64_t uid = 0;
  /// Blank pages: the settings they were created with (navasync.blank_page/1
  /// JSON, normalised) and their paper size in millimetres.
  std::string blank_spec;
  double paper_width_mm = 0.0, paper_height_mm = 0.0;

  [[nodiscard]] bool blank() const noexcept { return source < 0; }
};

/// The page's corrections now: the editor's (or the set it was reconciled
/// from, if unchanged since), else the pending set; empty if none.
CorrectionSet currentCorrections(const PageData& d);

/// The page's current recognition result with manual corrections applied:
/// what JSON, overlays and exports show.
SymbolRecognitionResult effectiveRecognition(const PageData& d);

/// Step 16.9: the page's inserted staff lines and their synthetic geometry
/// (from its corrected graph).
InsertedLayout insertedLayout(const PageData& d);
/// Detected staves followed by the synthetic staves of inserted staff lines:
/// what measures, context, pitches, durations and exports use (image views
/// and overlays use the detected staves only).
StaffDetectionResult effectiveStaves(const PageData& d);

/// Highest completed recognition stage of a page (0 if none); its entry in
/// PageData::recognition is the page's current recognition result.
int recognitionStageOf(const PageData& d);

/// True for the staff line operations handled by Session::staffLines.
bool isStaffLineOp(const std::string& op);

/// Error codes private to the C ABI layer (outside navasync::ErrorCode's
/// range): mapped to NS_ERR_STATE and NS_ERR_CANCELLED.
inline constexpr ErrorCode kStateCode = static_cast<ErrorCode>(1000);
inline constexpr ErrorCode kCancelledCode = static_cast<ErrorCode>(1001);
Error stateError(std::string message);

class Session {
 public:
  Session();
  ~Session();

  Status open(const std::string& path);
  void close();
  int pageCount() const;

  Status setParameter(const std::string& name, const std::string& value);
  void resetParameters();
  std::string parametersJson() const;
  std::string documentJson() const;

  Status run(int page, int stage, int mode);
  void cancel() { cancel_requested_ = true; }
  bool running() const { return run_active_; }
  Status invalidate(int page, int from_stage, bool reset);
  int stageState(int page, int stage) const;
  bool progress(int& page, int& stage) const;

  Result<std::string> json(int page, int kind) const;
  Result<std::string> contextAt(int page, int staff, const std::string& measure_id, double x) const;
  Status recalculateContext(int page) const;
  Result<cv::Mat> image(int page, int view) const;  // RGBA
  Result<cv::Mat> thumbnail(int page) const;         // RGBA, low resolution
  Status exportArtifacts(int page, const std::string& directory, bool debug, bool overlays) const;
  Status exportDocument(const std::string& directory, bool debug, bool overlays) const;

  // Manual correction (see navasync/correction/correction_json.hpp).
  Result<std::string> edit(int page, const std::string& request);
  Result<std::string> undo(int page);
  Result<std::string> redo(int page);
  /// Proposals computed from the page images (e.g. single-click notehead
  /// detection); changes nothing.
  Result<std::string> assist(int page, const std::string& request) const;
  /// Step 14: ledger lines recalculated on the corrected graph as one
  /// undoable transaction (see ns_session_recalculate_ledger_lines).
  Result<std::string> recalculateLedgerLines(int page, bool redetect);
  // Step 15.
  Result<std::string> notePitch(int page, const std::string& id) const;
  Result<std::string> pitchCorrection(int page, const std::string& request);
  Result<std::string> recalculatePitches(int page);
  Result<std::string> eventDuration(int page, const std::string& id) const;
  Result<std::string> durationCorrection(int page, const std::string& request);
  /// Step 16.6: musical editing of notes and rests (one transaction per
  /// request; "list" returns the editable events). See navasync_c.h.
  Result<std::string> musicEdit(int page, const std::string& request);
  /// Step 16.7: copy / cut / paste / duplicate / validate_clipboard (called
  /// by musicEdit; see music_clipboard_session.cpp).
  Result<std::string> musicClipboard(int page, const JsonValue& request);
  /// Step 16.9: inserted staff lines — list_systems / insert_system /
  /// delete_system / set_system_measures / insert_measure / delete_measure /
  /// set_system_context (called by musicEdit; see staff_line_session.cpp).
  Result<std::string> staffLines(int page, const JsonValue& request);
  Result<std::string> recalculateDurations(int page);
  // Step 16.5: MusicXML preview of one page (page >= 0) or of every page
  // whose 'duration' stage completed (page == -1). Request: {"policy":
  // "draft"|"strict", "title": "..."} (both optional).
  Result<std::string> previewMusicXml(int page, const std::string& request) const;
  Status exportPreview(int page, const std::string& request, const std::string& directory) const;
  // Step 16.5.2: renders the preview (same page/request plus render options)
  // to SVG and keeps the result until the next render, open or close.
  Result<std::string> renderPreview(int page, const std::string& request);
  /// Step 21.5: renders for export (paper size, clean colours) without
  /// replacing the kept render; the result carries the SVG pages.
  Result<std::string> renderExport(int page, const std::string& request);
  int renderedPageCount() const;  // -1 when nothing was rendered
  Result<std::string> renderedSvg(int page_number) const;
  Result<std::string> renderedJson(int kind) const;  // 0 manifest, 1 map, 2 report
  Status exportRenderedPreview(int page, const std::string& request, const std::string& directory);
  Status importCorrections(int page, const std::string& json);
  Status discardCorrections(int page);
  /// Blank score creation and page management (see ns_session_pages):
  /// new_score, restore, list, insert_blank, duplicate, delete, move, undo,
  /// redo.
  Result<std::string> pages(const std::string& request);

 private:
  /// A document or a blank score is open. Caller holds mutex_.
  [[nodiscard]] bool isOpen() const noexcept { return document_ != nullptr || blank_score_; }
  /// Makes `d` a blank page: every stage completed without recognition,
  /// empty results, a shared white placeholder of the paper size for the
  /// image views. Caller holds mutex_.
  void makeBlankLocked(PageData& d, int index, const std::string& spec, double width_mm, double height_mm);
  /// Inserts the staff lines a blank page was created with (one engine
  /// transaction, then made the page's baseline: not undoable).
  Status populateBlankPage(int page, const JsonValue& spec);
  /// Page indices stored in the per-page data follow the page's position.
  void renumberLocked();
  std::string pagesJsonLocked() const;

  /// One page operation, undone / redone by the page history.
  struct PageOp {
    enum Kind { kInsert, kRemove, kMove } kind = kInsert;
    int index = 0;  // inserted / removed position, or move source
    int to = 0;     // move destination
    std::optional<PageData> data;  // inserted page (redo of an insert, undo of a remove)
    std::string label;
  };
  /// Applies `op` (insert / remove / move) and returns its inverse.
  PageOp applyPageOpLocked(PageOp op);
  std::vector<PageOp> page_undo_, page_redo_;
  bool blank_score_ = false;
  std::uint64_t next_uid_ = 1;
  Status checkPage(int page) const;
  void invalidateLocked(int page, int from_stage, bool reset);
  Status runStage(int page, int stage, const PipelineConfig& config);
  PageResult assemble(const PageData& d) const;  // caller holds mutex_
  /// Measures of the page (with its corrections), numbered after those of
  /// the earlier pages. Caller holds mutex_.
  MeasureStructure measuresLocked(int page) const;
  /// Pitch interpretation of a page from its corrected graph and the
  /// document context (contexts continue from earlier pages).
  Result<PitchInterpretation> pitchesLocked(int page) const;
  /// Pitches with their durations (step 16), the rests and the measure rhythm.
  Result<std::pair<PitchInterpretation, DurationInterpretation>> durationsLocked(int page) const;
  /// Step 16.5 export of the given pages (see previewMusicXml); caller holds mutex_.
  Result<MusicXmlExport> previewLocked(const std::vector<int>& pages, const MusicXmlOptions& options) const;
  Result<std::pair<std::vector<int>, MusicXmlOptions>> previewRequest(int page, const std::string& request) const;
  /// Resolves a contiguous run of completed pages ending at page; caller holds mutex_.
  Result<MusicalContextResolutionResult> contextLocked(int page) const;
  /// The page's correction editor, created from its current recognition
  /// result on first use. Caller holds mutex_.
  Result<CorrectionEditor*> editorLocked(int page);
  /// Keeps the page's corrections pending and drops its editor (its
  /// recognition result is about to change). Caller holds mutex_.
  void carryCorrectionsLocked(PageData& d);

  mutable std::mutex mutex_;
  // Step 16.5.2 (render_mutex_ is never taken while waiting for mutex_ after it).
  mutable std::mutex render_mutex_;
  /// Renders the preview of `page` (-1: all) as `request` asks; nothing is kept.
  Result<std::pair<PreviewRendering, MusicXmlExport>> renderScore(int page, const std::string& request);
  std::unique_ptr<ScoreRenderer> renderer_;
  std::optional<PreviewRendering> rendering_;
  std::optional<MusicXmlExport> rendered_export_;
  PipelineConfig config_;
  std::unique_ptr<Document> document_;
  mutable std::unique_ptr<Document> thumbnails_;  // low-resolution copy for previews
  std::string path_;
  std::vector<PageData> pages_;

  std::atomic<bool> run_active_{false};
  std::atomic<bool> cancel_requested_{false};
  std::atomic<int> progress_page_{-1};
  std::atomic<int> progress_stage_{0};
};

/// Serialises every use of document sources (PDFium is not thread-safe).
std::mutex& documentMutex();

}  // namespace navasync::capi
