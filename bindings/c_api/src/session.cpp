#include "session.hpp"

#include <algorithm>
#include <chrono>
#include <deque>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <thread>

#include <opencv2/imgproc.hpp>

#include "navasync/recognition/context/signature_corrections.hpp"
#include "navasync/common/logging.hpp"
#include "navasync/correction/correction_json.hpp"
#include "navasync/correction/manual_symbols.hpp"
#include "navasync/correction/music_edit.hpp"
#include "navasync/correction/region_recognition.hpp"
#include "navasync/io/json_reader.hpp"
#include "navasync/io/json_writer.hpp"
#include "navasync/navasync_c.h"
#include "navasync/recognition/measure/measure.hpp"
#include "navasync/recognition/context/musical_context.hpp"
#include "parameters.hpp"

namespace navasync::capi {

namespace {

const char* stageName(int stage) {
  switch (stage) {
    case NS_STAGE_IMPORT: return "import";
    case NS_STAGE_PREPROCESSING: return "preprocessing";
    case NS_STAGE_DESKEW: return "deskew";
    case NS_STAGE_STAFF_DETECTION: return "staff_detection";
    case NS_STAGE_STAFF_REMOVAL: return "staff_removal";
    case NS_STAGE_NOTEHEADS: return "noteheads";
    case NS_STAGE_STEMS: return "stems";
    case NS_STAGE_BEAMS_FLAGS: return "beams_flags";
    case NS_STAGE_CLEFS: return "clefs";
    case NS_STAGE_RESTS: return "rests";
    case NS_STAGE_ACCIDENTALS: return "accidentals";
    case NS_STAGE_BARLINES: return "barlines";
    case NS_STAGE_LEDGER_LINES: return "ledger_lines";
    case NS_STAGE_PITCH: return "pitch";
    case NS_STAGE_DURATION: return "duration";
    default: return "unknown";
  }
}

const char* stateName(int state) {
  switch (state) {
    case NS_STATE_NOT_STARTED: return "not_started";
    case NS_STATE_RUNNING: return "running";
    case NS_STATE_COMPLETED: return "completed";
    case NS_STATE_FAILED: return "failed";
    case NS_STATE_CANCELLED: return "cancelled";
    case NS_STATE_UNAVAILABLE: return "unavailable";
    case NS_STATE_STALE: return "stale";
    default: return "unknown";
  }
}

/// Recognition stages that running GUI stage `stage` (6..10) executes: the
/// stage itself and every earlier recognition stage, because the engine's
/// recognizer refines earlier results (e.g. stems retype noteheads, clefs
/// remove noteheads inside clefs, rests ignore recognised ink).
std::vector<RecognitionStage> recognitionStagesUpTo(int stage) {
  std::vector<RecognitionStage> out;
  for (int s = NS_STAGE_NOTEHEADS; s <= std::min(stage, static_cast<int>(NS_STAGE_LEDGER_LINES)); ++s) {
    out.push_back(static_cast<RecognitionStage>(s - NS_STAGE_NOTEHEADS));
  }
  // The pitch stage (14) detects nothing; the duration stage (15) adds the
  // augmentation dots.
  if (stage >= NS_STAGE_DURATION) out.push_back(RecognitionStage::kAugmentationDots);
  return out;
}

int requiredStageForView(int view) {
  switch (view) {
    case NS_VIEW_ORIGINAL: return NS_STAGE_IMPORT;
    case NS_VIEW_GRAYSCALE:
    case NS_VIEW_NORMALIZED:
    case NS_VIEW_BINARY: return NS_STAGE_PREPROCESSING;
    case NS_VIEW_DESKEWED:
    case NS_VIEW_DESKEWED_BINARY: return NS_STAGE_DESKEW;
    case NS_VIEW_STAFF_OVERLAY: return NS_STAGE_STAFF_DETECTION;
    case NS_VIEW_STAFF_MASK:
    case NS_VIEW_STAFF_REMOVED:
    case NS_VIEW_REMOVAL_COMPARISON: return NS_STAGE_STAFF_REMOVAL;
    case NS_VIEW_NOTEHEADS: return NS_STAGE_NOTEHEADS;
    case NS_VIEW_STEMS: return NS_STAGE_STEMS;
    case NS_VIEW_BEAMS_FLAGS: return NS_STAGE_BEAMS_FLAGS;
    case NS_VIEW_CLEFS: return NS_STAGE_CLEFS;
    case NS_VIEW_RESTS: return NS_STAGE_RESTS;
    case NS_VIEW_ACCIDENTALS: return NS_STAGE_ACCIDENTALS;
    case NS_VIEW_BARLINES:
    case NS_VIEW_MEASURES: return NS_STAGE_BARLINES;
    case NS_VIEW_LEDGER_LINES:
    case NS_VIEW_EXTENDED_STAFF: return NS_STAGE_LEDGER_LINES;
    case NS_VIEW_PITCH: return NS_STAGE_PITCH;
    case NS_VIEW_DURATION:
    case NS_VIEW_AUGMENTATION_DOTS: return NS_STAGE_DURATION;
    case NS_VIEW_ALL_SYMBOLS: return NS_STAGE_NOTEHEADS;
    default: return -1;
  }
}

/// Any 8-bit grey/BGR/BGRA image → RGBA.
Result<cv::Mat> toRgba(const cv::Mat& m) {
  if (m.empty()) return makeError(ErrorCode::kInvalidArgument, "image is empty");
  if (m.depth() != CV_8U) return makeError(ErrorCode::kInternal, "unexpected image depth");
  cv::Mat out;
  switch (m.channels()) {
    case 1: cv::cvtColor(m, out, cv::COLOR_GRAY2RGBA); break;
    case 3: cv::cvtColor(m, out, cv::COLOR_BGR2RGBA); break;
    case 4: cv::cvtColor(m, out, cv::COLOR_BGRA2RGBA); break;
    default: return makeError(ErrorCode::kInternal, "unexpected channel count");
  }
  return out;
}

/// Binary (ink = 255) → black ink on white paper.
cv::Mat printable(const cv::Mat& binary) { return binary.empty() ? cv::Mat() : cv::Mat(255 - binary); }

Status prefixed(const char* stage, const Error& e) {
  return makeError(e.code, std::string(stage) + ": " + e.message);
}

std::filesystem::path fromUtf8(const std::string& s) {
  return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

double msSince(std::chrono::steady_clock::time_point t) {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
}

}  // namespace

Error stateError(std::string message) { return makeError(kStateCode, std::move(message)); }

SymbolRecognitionResult effectiveRecognition(const PageData& d) {
  const int rs = recognitionStageOf(d);
  if (rs == 0) return {};
  SymbolRecognitionResult r = d.recognition[static_cast<std::size_t>(rs)];
  if (d.editor) r.graph = d.editor->graph();
  // Key/time signature corrections are symbols of the corrected graph: the
  // effective occurrences (and so context and exports) follow them.
  applySignatureCorrections(r, d.staves);
  // Step 16.9: events on inserted staff lines get their synthetic staff and
  // coordinates.
  if (const InsertedLayout layout = layoutInsertedSystems(r.graph, d.staves); !layout.empty() ||
      std::any_of(r.graph.symbols().begin(), r.graph.symbols().end(),
                  [](const MusicalSymbol& s) { return isBoundToInsertedSystem(s); })) {
    bindInsertedSymbols(r.graph, layout);
  }
  return r;
}

InsertedLayout insertedLayout(const PageData& d) {
  if (recognitionStageOf(d) == 0) return layoutInsertedSystems(SymbolGraph{}, d.staves);
  const SymbolGraph& g = d.editor ? d.editor->graph()
                                  : d.recognition[static_cast<std::size_t>(recognitionStageOf(d))].graph;
  return layoutInsertedSystems(g, d.staves);
}

StaffDetectionResult effectiveStaves(const PageData& d) { return withInsertedStaves(d.staves, insertedLayout(d)); }

CorrectionSet currentCorrections(const PageData& d) {
  if (d.editor) {
    if (d.editor->history().empty() && d.carried_source) return *d.carried_source;
    return exportCorrections(*d.editor);
  }
  return d.carried.value_or(CorrectionSet{});
}

int recognitionStageOf(const PageData& d) {
  // The duration stage (15) is the last recognition stage (dots); the pitch
  // stage (14) derives its results and has no recognition result.
  if (d.stages[NS_STAGE_DURATION].state == NS_STATE_COMPLETED) return NS_STAGE_DURATION;
  for (int s = NS_STAGE_LEDGER_LINES; s >= NS_STAGE_NOTEHEADS; --s) {
    if (d.stages[static_cast<std::size_t>(s)].state == NS_STATE_COMPLETED) return s;
  }
  return 0;
}

std::mutex& documentMutex() {
  static std::mutex m;
  return m;
}

Session::Session() = default;

Session::~Session() {
  // Defensive: the ABI forbids destroying a running session, but never free
  // the data under a worker that is still inside run().
  cancel_requested_ = true;
  while (run_active_) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  std::lock_guard docLock(documentMutex());
  document_.reset();
  thumbnails_.reset();
}

Status Session::open(const std::string& path) {
  if (run_active_) return stateError("busy: a recognition run is in progress");
  PipelineConfig config;
  {
    std::lock_guard lock(mutex_);
    config = config_;
  }
  std::unique_ptr<Document> doc;
  std::unique_ptr<Document> thumbs;
  {
    std::lock_guard docLock(documentMutex());
    auto opened = DocumentImporter(config.import).open(fromUtf8(path));
    if (!opened) return opened.error();
    doc = std::make_unique<Document>(std::move(opened).value());
    // Low-resolution copy for thumbnails (PDF pages rendered at 36 dpi;
    // raster images are decoded once and scaled down).
    ImportOptions low = config.import;
    low.pdf_dpi = ImportOptions::kMinDpi;
    if (auto t = DocumentImporter(low).open(fromUtf8(path))) {
      thumbs = std::make_unique<Document>(std::move(t).value());
    }
  }
  std::lock_guard lock(mutex_);
  {
    std::lock_guard docLock(documentMutex());
    document_ = std::move(doc);
    thumbnails_ = std::move(thumbs);
  }
  path_ = path;
  pages_.clear();
  pages_.resize(document_->pageCount());
  for (std::size_t i = 0; i < pages_.size(); ++i) {
    pages_[i].source = static_cast<int>(i);
    pages_[i].uid = next_uid_++;
  }
  blank_score_ = false;
  page_undo_.clear();
  page_redo_.clear();
  {
    std::lock_guard renderLock(render_mutex_);
    rendering_.reset();
    rendered_export_.reset();
  }
  NAVASYNC_LOG(kInfo, "session", "opened " << path << " (" << pages_.size() << " page(s))");
  return okStatus();
}

void Session::close() {
  cancel_requested_ = true;
  while (run_active_) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  std::lock_guard lock(mutex_);
  {
    std::lock_guard docLock(documentMutex());
    document_.reset();
    thumbnails_.reset();
  }
  path_.clear();
  pages_.clear();
  blank_score_ = false;
  page_undo_.clear();
  page_redo_.clear();
  std::lock_guard renderLock(render_mutex_);
  rendering_.reset();
  rendered_export_.reset();
}

int Session::pageCount() const {
  std::lock_guard lock(mutex_);
  return static_cast<int>(pages_.size());
}

Status Session::checkPage(int page) const {
  if (!isOpen()) return stateError("no document is open");
  if (page < 0 || page >= static_cast<int>(pages_.size())) {
    return makeError(ErrorCode::kOutOfRange, "page " + std::to_string(page) + " does not exist");
  }
  return okStatus();
}

Status Session::setParameter(const std::string& name, const std::string& value) {
  if (run_active_) return stateError("busy: parameters cannot change during a run");
  std::lock_guard lock(mutex_);
  const PipelineConfig before = config_;
  auto stage = capi::setParameter(config_, name, value);
  if (!stage) return stage.error();
  bool changed = false;
  for (const auto& p : describeParameters(before)) {
    if (p.name == name) {
      for (const auto& q : describeParameters(config_)) {
        if (q.name == name) changed = p.value != q.value;
      }
    }
  }
  if (!changed) return okStatus();
  if (*stage == NS_STAGE_IMPORT && document_) {
    // Re-render the document with the new import options.
    std::lock_guard docLock(documentMutex());
    auto reopened = DocumentImporter(config_.import).open(fromUtf8(path_));
    if (!reopened) {
      config_ = before;
      return reopened.error();
    }
    document_ = std::make_unique<Document>(std::move(reopened).value());
  }
  for (int p = 0; p < static_cast<int>(pages_.size()); ++p) invalidateLocked(p, *stage, false);
  return okStatus();
}

void Session::resetParameters() {
  std::lock_guard lock(mutex_);
  const bool importChanged = describeParameters(config_)[0].value != describeParameters(PipelineConfig{})[0].value;
  config_ = PipelineConfig{};
  if (importChanged && document_) {
    std::lock_guard docLock(documentMutex());
    if (auto reopened = DocumentImporter(config_.import).open(fromUtf8(path_))) {
      document_ = std::make_unique<Document>(std::move(reopened).value());
    }
  }
  for (int p = 0; p < static_cast<int>(pages_.size()); ++p) {
    invalidateLocked(p, importChanged ? NS_STAGE_IMPORT : NS_STAGE_PREPROCESSING, false);
  }
}

std::string Session::parametersJson() const {
  PipelineConfig config;
  {
    std::lock_guard lock(mutex_);
    config = config_;
  }
  JsonWriter w(2);
  w.beginObject();
  w.field("format", "navasync.parameters/1");
  w.key("parameters").beginArray();
  for (const ParameterInfo& p : describeParameters(config)) {
    w.beginObject();
    w.field("name", p.name).field("stage", p.stage).field("stage_name", stageName(p.stage));
    w.field("type", p.type).field("value", p.value).field("default", p.default_value);
    if (p.min != p.max) w.field("min", p.min, 10).field("max", p.max, 10);
    if (!p.options.empty()) {
      w.key("options").beginArray();
      for (const auto& o : p.options) w.value(o);
      w.endArray();
    }
    w.field("description", p.description);
    w.endObject();
  }
  w.endArray();
  w.endObject();
  return w.str();
}

std::string Session::documentJson() const {
  std::lock_guard lock(mutex_);
  JsonWriter w(2);
  w.beginObject();
  w.field("format", "navasync.document_info/1");
  w.field("open", isOpen());
  w.field("pdf_supported", DocumentImporter::pdfSupported());
  // Blank score creation: a score created in the application has no
  // document; "score_pages" lists the pages in score order (source page of
  // the document, or blank).
  w.field("blank_score", blank_score_);
  w.key("score_pages").beginArray();
  for (std::size_t i = 0; i < pages_.size(); ++i) {
    w.beginObject().field("index", static_cast<std::uint64_t>(i)).field("uid", pages_[i].uid);
    w.field("source", pages_[i].source).field("blank", pages_[i].blank()).endObject();
  }
  w.endArray();
  if (document_) {
    const DocumentMetadata& m = document_->metadata();
    w.field("path", path_);
    w.field("source_format", std::string(toString(m.format)));
    w.field("file_size_bytes", static_cast<std::uint64_t>(m.file_size_bytes));
    w.field("content_hash", m.content_hash);
    w.field("page_count", static_cast<std::uint64_t>(m.page_count));
    w.field("title", m.title).field("author", m.author).field("creator", m.creator).field("producer", m.producer);
    w.field("pdf_version", m.pdf_version);
    w.key("pages").beginArray();
    for (std::size_t i = 0; i < document_->pageCount(); ++i) {
      std::lock_guard docLock(documentMutex());
      auto pm = document_->pageMetadata(i);
      w.beginObject();
      w.field("index", static_cast<std::uint64_t>(i));
      if (pm) {
        w.field("pixel_width", pm->pixel_width).field("pixel_height", pm->pixel_height);
        w.field("dpi_x", pm->dpi_x).field("dpi_y", pm->dpi_y).field("dpi_known", pm->dpi_known);
        w.field("width_pt", pm->width_pt).field("height_pt", pm->height_pt);
      }
      w.endObject();
    }
    w.endArray();
  }
  w.endObject();
  return w.str();
}

void Session::invalidateLocked(int page, int from_stage, bool reset) {
  PageData& d = pages_[static_cast<std::size_t>(page)];
  // A blank page has no image to recognise: its (empty) results are final
  // and its musical content lives in its corrections.
  if (d.blank()) return;
  ++d.generation;
  from_stage = std::max(from_stage, 1);
  for (int s = from_stage; s <= kStageCount; ++s) {
    StageRecord& r = d.stages[static_cast<std::size_t>(s)];
    const bool hadResult = r.state == NS_STATE_COMPLETED || r.state == NS_STATE_STALE;
    if (reset || !hadResult) {
      r = StageRecord{};
    } else {
      r.state = NS_STATE_STALE;
    }
  }
  // Drop the outputs that are no longer valid.
  if (from_stage <= NS_STAGE_IMPORT) d.page.reset();
  if (from_stage <= NS_STAGE_PREPROCESSING) d.preprocessing = {};
  if (from_stage <= NS_STAGE_DESKEW) d.deskew = {};
  if (from_stage <= NS_STAGE_STAFF_DETECTION) d.staves = {};
  if (from_stage <= NS_STAGE_STAFF_REMOVAL) d.removal = {};
  for (int st = std::max(from_stage, static_cast<int>(NS_STAGE_NOTEHEADS)); st <= kStageCount; ++st) {
    d.recognition[static_cast<std::size_t>(st)] = {};
  }
  carryCorrectionsLocked(d);
}

void Session::carryCorrectionsLocked(PageData& d) {
  if (d.editor) {
    CorrectionSet set = currentCorrections(d);
    if (set.empty()) d.carried.reset();
    else d.carried = std::move(set);
  }
  d.editor.reset();
  d.carried_source.reset();
}

Status Session::invalidate(int page, int from_stage, bool reset) {
  if (run_active_) return stateError("busy: a recognition run is in progress");
  std::lock_guard lock(mutex_);
  if (!isOpen()) return stateError("no document is open");
  if (from_stage < 1 || from_stage > kStageCount) return makeError(ErrorCode::kInvalidArgument, "invalid stage");
  if (page == -1) {
    for (int p = 0; p < static_cast<int>(pages_.size()); ++p) invalidateLocked(p, from_stage, reset);
    return okStatus();
  }
  if (auto st = checkPage(page); !st) return st;
  invalidateLocked(page, from_stage, reset);
  return okStatus();
}

int Session::stageState(int page, int stage) const {
  std::lock_guard lock(mutex_);
  if (!isOpen() || page < 0 || page >= static_cast<int>(pages_.size()) || stage < 1 || stage > kStageCount) {
    return NS_STATE_UNAVAILABLE;
  }
  return pages_[static_cast<std::size_t>(page)].stages[static_cast<std::size_t>(stage)].state;
}

bool Session::progress(int& page, int& stage) const {
  page = progress_page_;
  stage = progress_stage_;
  return run_active_;
}

Status Session::run(int page, int stage, int mode) {
  bool expected = false;
  if (!run_active_.compare_exchange_strong(expected, true)) {
    return stateError("busy: another recognition run is in progress");
  }
  struct Guard {
    Session* s;
    ~Guard() {
      s->progress_page_ = -1;
      s->progress_stage_ = 0;
      s->run_active_ = false;
    }
  } guard{this};
  cancel_requested_ = false;

  PipelineConfig config;
  std::vector<int> todo;
  {
    std::lock_guard lock(mutex_);
    if (auto st = checkPage(page); !st) return st;
    if (stage < 1 || stage > kStageCount) return makeError(ErrorCode::kInvalidArgument, "invalid stage");
    if (mode != NS_RUN_UP_TO && mode != NS_RUN_SINGLE && mode != NS_RUN_RERUN) {
      return makeError(ErrorCode::kInvalidArgument, "invalid run mode");
    }
    config = config_;
    PageData& d = pages_[static_cast<std::size_t>(page)];
    // A blank page is never recognised (all of its stages are completed).
    if (d.blank()) return okStatus();
    auto completed = [&](int s) { return d.stages[static_cast<std::size_t>(s)].state == NS_STATE_COMPLETED; };
    if (mode == NS_RUN_SINGLE) {
      if (stage > 1 && !completed(stage - 1)) {
        return stateError(std::string("prerequisite stage '") + stageName(stage - 1) +
                                                          "' is not completed");
      }
      todo.push_back(stage);
    } else {
      if (mode == NS_RUN_RERUN) invalidateLocked(page, stage, false);
      for (int s = 1; s <= stage; ++s) {
        if (!completed(s)) todo.push_back(s);
      }
    }
  }

  for (int s : todo) {
    if (cancel_requested_) {
      std::lock_guard lock(mutex_);
      auto& r = pages_[static_cast<std::size_t>(page)].stages[static_cast<std::size_t>(s)];
      r.state = NS_STATE_CANCELLED;
      r.error.clear();
      NAVASYNC_LOG(kInfo, "session", "page " << page + 1 << ": cancelled before " << stageName(s));
      return makeError(kCancelledCode, "cancelled");
    }
    if (auto st = runStage(page, s, config); !st) return st;
  }
  // Corrections carried over are reconciled with the new result.
  std::lock_guard lock(mutex_);
  PageData& d = pages_[static_cast<std::size_t>(page)];
  if (d.carried && recognitionStageOf(d) != 0) (void)editorLocked(page);
  return okStatus();
}

Status Session::runStage(int page, int stage, const PipelineConfig& config) {
  progress_page_ = page;
  progress_stage_ = stage;

  // Snapshot the inputs (cv::Mat headers share data; stages never modify
  // their inputs) and mark later stages stale.
  std::uint64_t generation = 0;
  PageData in;
  int sourcePage = page;
  {
    std::lock_guard lock(mutex_);
    PageData& d = pages_[static_cast<std::size_t>(page)];
    if (d.blank()) return okStatus();
    sourcePage = d.source;
    invalidateLocked(page, stage, false);
    generation = d.generation;
    d.stages[static_cast<std::size_t>(stage)].state = NS_STATE_RUNNING;
    in.page = d.page;
    in.preprocessing = d.preprocessing;
    in.deskew = d.deskew;
    in.staves = d.staves;
    in.removal = d.removal;
  }

  const auto start = std::chrono::steady_clock::now();
  PageData out;
  std::vector<std::string> warnings;
  double stageMs = -1.0;
  Status status = okStatus();
  try {
    switch (stage) {
      case NS_STAGE_PITCH:
        break;  // derived from the corrected results below, under the lock
      case NS_STAGE_IMPORT: {
        std::lock_guard docLock(documentMutex());
        if (!document_) {
          status = stateError("no document is open");
          break;
        }
        auto p = document_->loadPage(static_cast<std::size_t>(sourcePage));
        if (!p) status = prefixed("import", p.error());
        else {
          out.page = std::move(p).value();
          out.page->metadata.index = static_cast<std::size_t>(page);  // position in the score
        }
        break;
      }
      case NS_STAGE_PREPROCESSING: {
        auto r = Preprocessor(config.preprocessing).run(in.page->image);
        if (!r) status = prefixed("preprocessing", r.error());
        else {
          out.preprocessing = std::move(r).value();
          warnings = out.preprocessing.warnings;
        }
        break;
      }
      case NS_STAGE_DESKEW: {
        // Same decisions as OmrPipeline::processPage.
        const cv::Mat& original = in.page->image;
        const cv::Mat color = original.channels() == 3 ? original : cv::Mat();
        if (config.deskew_enabled && !in.preprocessing.blank_page) {
          auto r = Deskewer(config.deskew).run(in.preprocessing.binary, in.preprocessing.gray, color);
          if (!r) {
            status = prefixed("deskew", r.error());
            break;
          }
          out.deskew = std::move(r).value();
        } else {
          out.deskew.transform = CoordinateTransform::identity(in.preprocessing.binary.size());
          out.deskew.binary = in.preprocessing.binary.clone();
          out.deskew.gray = in.preprocessing.gray.clone();
          if (!color.empty()) out.deskew.color = color.clone();
          out.deskew.reliable = !config.deskew_enabled;
          if (!config.deskew_enabled) out.deskew.warnings.push_back("deskewing disabled");
          if (in.preprocessing.blank_page) out.deskew.warnings.push_back("blank page: deskewing skipped");
        }
        warnings = out.deskew.warnings;
        break;
      }
      case NS_STAGE_STAFF_DETECTION: {
        auto r = StaffDetector(config.staff_detection).detect(in.deskew.binary);
        if (!r) status = prefixed("staff detection", r.error());
        else {
          out.staves = std::move(r).value();
          warnings = out.staves.warnings;
        }
        break;
      }
      case NS_STAGE_STAFF_REMOVAL: {
        auto r = StaffRemover(config.staff_removal).remove(in.deskew.binary, in.staves);
        if (!r) status = prefixed("staff removal", r.error());
        else {
          out.removal = std::move(r).value();
          warnings = out.removal.warnings;
        }
        break;
      }
      default: {
        RecognitionConfig rc = config.recognition;
        rc.enabled = true;
        rc.enableOnly(recognitionStagesUpTo(stage));
        PageResult pr;
        pr.page_index = static_cast<std::size_t>(page);
        pr.deskew = in.deskew;
        pr.staves = in.staves;
        pr.removal = in.removal;
        auto r = SymbolRecognizer(rc).recognize(recognitionInput(pr));
        if (!r) {
          status = prefixed(stageName(stage), r.error());
          break;
        }
        out.recognition[0] = std::move(r).value();
        out.recognition[0].page_index = static_cast<std::size_t>(page);
        const std::string name = stageName(stage);
        for (const auto& t : out.recognition[0].timings) {
          if (t.stage == name) stageMs = t.elapsed_ms;
        }
        for (const auto& w : out.recognition[0].warnings) {
          if (w.rfind(name, 0) == 0) warnings.push_back(w);
        }
        break;
      }
    }
  } catch (const std::exception& e) {
    status = makeError(ErrorCode::kInternal, std::string(stageName(stage)) + ": " + e.what());
  } catch (...) {
    status = makeError(ErrorCode::kInternal, std::string(stageName(stage)) + ": unknown exception");
  }
  const double elapsed = msSince(start);

  std::lock_guard lock(mutex_);
  if (static_cast<std::size_t>(page) >= pages_.size()) return stateError("document closed");
  PageData& d = pages_[static_cast<std::size_t>(page)];
  if (d.generation != generation) {
    return stateError("results were invalidated during the run");
  }
  if (status && stage == NS_STAGE_PITCH) {
    const auto t0 = std::chrono::steady_clock::now();
    auto pitches = pitchesLocked(page);
    if (!pitches) {
      status = prefixed("pitch", pitches.error());
    } else {
      warnings = pitches->warnings;
      stageMs = msSince(t0);
    }
  }
  StageRecord& rec = d.stages[static_cast<std::size_t>(stage)];
  rec.elapsed_ms = stageMs >= 0 ? stageMs : elapsed;
  rec.total_ms = elapsed;
  rec.warnings = std::move(warnings);
  if (!status) {
    rec.state = NS_STATE_FAILED;
    rec.error = status.error().message;
    NAVASYNC_LOG(kError, "session", "page " << page + 1 << ": " << rec.error);
    return status;
  }
  rec.state = NS_STATE_COMPLETED;
  rec.error.clear();
  switch (stage) {
    case NS_STAGE_IMPORT: d.page = std::move(out.page); break;
    case NS_STAGE_PREPROCESSING: d.preprocessing = std::move(out.preprocessing); break;
    case NS_STAGE_DESKEW: d.deskew = std::move(out.deskew); break;
    case NS_STAGE_STAFF_DETECTION: d.staves = std::move(out.staves); break;
    case NS_STAGE_STAFF_REMOVAL: d.removal = std::move(out.removal); break;
    case NS_STAGE_PITCH: break;  // derived on every read; corrections stay
    default:
      d.recognition[static_cast<std::size_t>(stage)] = std::move(out.recognition[0]);
      carryCorrectionsLocked(d);  // the current recognition result changed
      break;
  }
  if (stage == NS_STAGE_DURATION) {
    // Durations are derived from the corrected graph (carried corrections
    // reconciled first) on every read; record the stage summary now.
    if (d.carried) (void)editorLocked(page);
    const auto t0 = std::chrono::steady_clock::now();
    auto durations = durationsLocked(page);
    if (!durations) {
      rec.state = NS_STATE_FAILED;
      rec.error = durations.error().message;
      return prefixed("duration", durations.error());
    }
    for (const auto& w : durations->second.warnings) rec.warnings.push_back(w);
    rec.elapsed_ms += msSince(t0);
  }
  NAVASYNC_LOG(kInfo, "session", "page " << page + 1 << ": " << stageName(stage) << " completed in "
                                         << rec.elapsed_ms << " ms");
  return okStatus();
}

PageResult Session::assemble(const PageData& d) const {
  PageResult p;
  if (d.page) {
    p.page_index = d.page->metadata.index;
    p.page = d.page->metadata;
    p.original = d.page->image;
  }
  p.preprocessing = d.preprocessing;
  p.deskew = d.deskew;
  p.staves = d.staves;
  p.removal = d.removal;
  if (recognitionStageOf(d) != 0) p.recognition = effectiveRecognition(d);
  for (int s = 1; s <= kStageCount; ++s) {
    const auto& r = d.stages[static_cast<std::size_t>(s)];
    if (r.state != NS_STATE_COMPLETED) continue;
    p.elapsed_ms += r.total_ms;
    for (const auto& w : r.warnings) p.warnings.push_back(std::string(stageName(s)) + ": " + w);
  }
  return p;
}

MeasureStructure Session::measuresLocked(int page) const {
  // Logical numbering continues from the measures of earlier pages; pages
  // whose barlines are not known yet make it provisional.
  int first = 1;
  bool provisional = false;
  for (int p = 0; p < page; ++p) {
    const PageData& e = pages_[static_cast<std::size_t>(p)];
    if (e.stages[NS_STAGE_BARLINES].state != NS_STATE_COMPLETED) {
      provisional = true;
      continue;
    }
    first += static_cast<int>(buildMeasures(effectiveRecognition(e).graph, effectiveStaves(e), e.deskew.transform,
                                            static_cast<std::size_t>(p), first, p == 0)
                                  .measures.size());
  }
  const PageData& d = pages_[static_cast<std::size_t>(page)];
  MeasureStructure ms = buildMeasures(effectiveRecognition(d).graph, effectiveStaves(d), d.deskew.transform,
                                      static_cast<std::size_t>(page), first, page == 0);
  ms.numbering_provisional = provisional;
  return ms;
}

Result<MusicalContextResolutionResult> Session::contextLocked(int page) const {
  if (auto st = checkPage(page); !st) return st.error();
  if (pages_[static_cast<std::size_t>(page)].stages[NS_STAGE_BARLINES].state != NS_STATE_COMPLETED)
    return stateError("musical context needs the 'barlines' stage");
  int start = page;
  while (start > 0 && pages_[static_cast<std::size_t>(start - 1)].stages[NS_STAGE_BARLINES].state == NS_STATE_COMPLETED)
    --start;
  std::vector<PageResult> snapshots;
  snapshots.reserve(static_cast<std::size_t>(page - start + 1));
  for (int i = start; i <= page; ++i) {
    snapshots.push_back(assemble(pages_[static_cast<std::size_t>(i)]));
    snapshots.back().staves = effectiveStaves(pages_[static_cast<std::size_t>(i)]);
    snapshots.back().measures = measuresLocked(i);
  }
  std::vector<MusicalContextPage> inputs;
  for (const auto& p : snapshots) inputs.push_back({&p.staves, &p.measures, &p.recognition});
  return MusicalContextResolver().resolve(inputs);
}

namespace {
MusicalContextResolutionResult pageContext(const MusicalContextResolutionResult& all, std::size_t page) {
  MusicalContextResolutionResult out;
  out.warnings = all.warnings;
  for (const auto& c : all.contexts) if (c.page_index == page) out.contexts.push_back(c);
  const std::string prefix = "P" + std::to_string(page + 1) + ":";
  for (const auto& change : all.changes)
    if (change.occurrence_id.rfind(prefix, 0) == 0) out.changes.push_back(change);
  out.rebuildIndex();
  return out;
}
}  // namespace

Result<std::string> Session::json(int page, int kind) const {
  if (kind == NS_JSON_DOCUMENT) return documentJson();
  if (kind == NS_JSON_PARAMETERS) return parametersJson();
  std::lock_guard lock(mutex_);
  if (auto st = checkPage(page); !st) return st.error();
  const PageData& d = pages_[static_cast<std::size_t>(page)];
  auto completed = [&](int s) { return d.stages[static_cast<std::size_t>(s)].state == NS_STATE_COMPLETED; };
  switch (kind) {
    case NS_JSON_STATUS: {
      JsonWriter w(2);
      w.beginObject();
      w.field("format", "navasync.page_status/1");
      w.field("page_index", page);
      w.field("recognition_stage", recognitionStageOf(d));
      if (d.page) {
        w.key("original_size").beginObject().field("width", d.page->image.cols).field("height", d.page->image.rows)
            .endObject();
      }
      if (!d.deskew.binary.empty()) {
        w.key("processed_size").beginObject().field("width", d.deskew.binary.cols)
            .field("height", d.deskew.binary.rows).endObject();
      }
      w.key("stages").beginArray();
      for (int s = 1; s <= kStageCount; ++s) {
        const auto& r = d.stages[static_cast<std::size_t>(s)];
        w.beginObject();
        w.field("stage", s).field("name", stageName(s)).field("state", stateName(r.state));
        w.field("elapsed_ms", r.elapsed_ms, 2).field("total_ms", r.total_ms, 2);
        w.field("error", r.error);
        w.key("warnings").beginArray();
        for (const auto& x : r.warnings) w.value(x);
        w.endArray();
        w.endObject();
      }
      w.endArray();
      w.endObject();
      return w.str();
    }
    case NS_JSON_PAGE:
      if (!completed(NS_STAGE_DESKEW)) {
        return stateError("page geometry needs the deskew stage");
      }
      return pageResultToJson(assemble(d));
    case NS_JSON_SYMBOLS:
    case NS_JSON_RELATIONSHIPS:
    case NS_JSON_REPORT:
      if (recognitionStageOf(d) == 0) {
        return stateError("no recognition stage is completed on this page");
      }
      {
        const SymbolRecognitionResult rec = effectiveRecognition(d);
        if (kind == NS_JSON_SYMBOLS) return recognizedSymbolsToJson(rec);
        if (kind == NS_JSON_RELATIONSHIPS) return symbolRelationshipsToJson(rec);
        return recognitionReportToJson(rec);
      }
    case NS_JSON_CORRECTIONS: {
      if (recognitionStageOf(d) == 0) return stateError("no recognition stage is completed on this page");
      if (d.editor) return correctionStatusToJson(*d.editor);
      // No correction yet: report the automatic result (with the pending
      // corrections, if any, as they would be restored).
      const int rs = recognitionStageOf(d);
      CorrectionEditor fresh(d.recognition[static_cast<std::size_t>(rs)].graph,
                             CorrectionContext{static_cast<std::size_t>(page), d.deskew.transform, d.staves});
      if (d.carried) (void)reconcileCorrections(fresh, *d.carried);
      return correctionStatusToJson(fresh);
    }
    case NS_JSON_CORRECTION_SET: return correctionSetToJson(currentCorrections(d));
    case NS_JSON_ACCIDENTALS:
    case NS_JSON_ACCIDENTAL_ASSOCIATIONS:
    case NS_JSON_ACCIDENTAL_REPORT: {
      if (!completed(NS_STAGE_ACCIDENTALS)) return stateError("accidental results need the 'accidentals' stage");
      const SymbolRecognitionResult rec = effectiveRecognition(d);
      if (kind == NS_JSON_ACCIDENTALS) return recognizedAccidentalsToJson(rec);
      if (kind == NS_JSON_ACCIDENTAL_ASSOCIATIONS) return accidentalAssociationsToJson(rec);
      return accidentalReportToJson(rec);
    }
    case NS_JSON_BARLINES:
    case NS_JSON_MEASURES:
    case NS_JSON_SYMBOL_MEASURES:
    case NS_JSON_BARLINE_REPORT: {
      if (!completed(NS_STAGE_BARLINES)) return stateError("barline results need the 'barlines' stage");
      const SymbolRecognitionResult rec = effectiveRecognition(d);
      if (kind == NS_JSON_BARLINES) return recognizedBarlinesToJson(rec.graph, static_cast<std::size_t>(page));
      const MeasureStructure ms = measuresLocked(page);
      if (kind == NS_JSON_MEASURES) return recognizedMeasuresToJson(ms);
      if (kind == NS_JSON_SYMBOL_MEASURES) return symbolMeasureAssociationsToJson(ms);
      return barlineReportToJson(rec.graph, &d.recognition[NS_STAGE_BARLINES].barlines, ms,
                                 d.stages[NS_STAGE_BARLINES].elapsed_ms);
    }
    case NS_JSON_KEY_SIGNATURES:
    case NS_JSON_TIME_SIGNATURES:
    case NS_JSON_MUSICAL_CONTEXT:
    case NS_JSON_SIGNATURE_REPORT:
    case NS_JSON_CONTEXT_ISSUES: {
      if (kind == NS_JSON_KEY_SIGNATURES) {
        if (!completed(NS_STAGE_ACCIDENTALS)) return stateError("key signatures need the 'accidentals' stage");
      } else if (!completed(NS_STAGE_BARLINES)) {
        return stateError("time signatures and context need the 'barlines' stage");
      }
      const SymbolRecognitionResult rec = effectiveRecognition(d);
      const MeasureStructure ms = measuresLocked(page);
      const StaffDetectionResult staves = effectiveStaves(d);
      const MusicalContextPage input{&staves, &ms, &rec, &d.deskew.transform};
      if (kind == NS_JSON_KEY_SIGNATURES) return recognizedKeySignaturesToJson(input);
      if (kind == NS_JSON_TIME_SIGNATURES) return recognizedTimeSignaturesToJson(input);
      auto result = contextLocked(page);
      if (!result) return result.error();
      auto local = pageContext(*result, static_cast<std::size_t>(page));
      if (kind == NS_JSON_MUSICAL_CONTEXT) return musicalContextToJson(local);
      if (kind == NS_JSON_SIGNATURE_REPORT) return signatureRecognitionReportToJson(input, local);
      local.contexts.erase(std::remove_if(local.contexts.begin(), local.contexts.end(), [](const auto& c) {
        return c.status == ContextStatus::kResolved || c.status == ContextStatus::kInherited;
      }), local.contexts.end());
      local.changes.clear();
      return musicalContextToJson(local);
    }
    case NS_JSON_LEDGER_LINES:
    case NS_JSON_LEDGER_ASSOCIATIONS:
    case NS_JSON_EXTENDED_STAFF_GEOMETRY:
    case NS_JSON_STAFF_ASSIGNMENT:
    case NS_JSON_LEDGER_REPORT: {
      if (!completed(NS_STAGE_LEDGER_LINES)) return stateError("ledger line results need the 'ledger_lines' stage");
      // Derived from the corrected graph on every read.
      const SymbolRecognitionResult rec = effectiveRecognition(d);
      const ExtendedStaffGeometry geo = buildExtendedStaffGeometry(rec.graph, d.staves, d.deskew.transform,
                                                                   static_cast<std::size_t>(page), config_.recognition.ledger);
      if (kind == NS_JSON_LEDGER_LINES) return recognizedLedgerLinesToJson(geo);
      if (kind == NS_JSON_LEDGER_ASSOCIATIONS) return ledgerLineAssociationsToJson(rec.graph, geo);
      if (kind == NS_JSON_EXTENDED_STAFF_GEOMETRY) return extendedStaffGeometryToJson(geo);
      if (kind == NS_JSON_STAFF_ASSIGNMENT) return staffAssignmentReportToJson(geo);
      return ledgerLineReportToJson(geo, &d.recognition[NS_STAGE_LEDGER_LINES].ledger_lines);
    }
    case NS_JSON_INTERPRETED_NOTES:
    case NS_JSON_PITCH_CANDIDATES:
    case NS_JSON_PITCH_REPORT:
    case NS_JSON_INTERPRETATION_REPORT: {
      if (!completed(NS_STAGE_PITCH)) return stateError("pitch results need the 'pitch' stage");
      // With the duration stage, the notes carry their durations (step 16).
      Result<PitchInterpretation> p = makeError(ErrorCode::kInternal, "unset");
      if (completed(NS_STAGE_DURATION)) {
        auto both = durationsLocked(page);
        if (!both) return both.error();
        p = std::move(both->first);
      } else {
        p = pitchesLocked(page);
      }
      if (!p) return p.error();
      if (kind == NS_JSON_INTERPRETED_NOTES) return interpretedNotesToJson(*p);
      if (kind == NS_JSON_PITCH_CANDIDATES) return pitchCandidatesToJson(*p);
      if (kind == NS_JSON_PITCH_REPORT) return pitchReportToJson(*p);
      auto all = contextLocked(page);
      if (!all) return all.error();
      return interpretationReportToJson(*p, &*all);
    }
    case NS_JSON_AUGMENTATION_DOTS:
    case NS_JSON_INTERPRETED_RESTS:
    case NS_JSON_DURATION_CANDIDATES:
    case NS_JSON_DURATION_REPORT:
    case NS_JSON_MEASURE_RHYTHM:
    case NS_JSON_MUSICAL_DATA: {
      if (!completed(NS_STAGE_DURATION)) return stateError("duration results need the 'duration' stage");
      if (kind == NS_JSON_AUGMENTATION_DOTS) {
        const SymbolRecognitionResult rec = effectiveRecognition(d);
        return augmentationDotsToJson(rec.graph, static_cast<std::size_t>(page),
                                      &d.recognition[NS_STAGE_DURATION].augmentation_dots);
      }
      auto r = durationsLocked(page);
      if (!r) return r.error();
      const auto& [notes, du] = *r;
      if (kind == NS_JSON_INTERPRETED_RESTS) return interpretedRestsToJson(du);
      if (kind == NS_JSON_DURATION_CANDIDATES) return durationCandidatesToJson(notes, du);
      if (kind == NS_JSON_DURATION_REPORT) return durationReportToJson(notes, du);
      if (kind == NS_JSON_MEASURE_RHYTHM) return measureRhythmReportToJson(du);
      auto all = contextLocked(page);
      if (!all) return all.error();
      return musicalDataToJson(effectiveStaves(d), measuresLocked(page), &*all, notes, du);
    }
    default: return makeError(ErrorCode::kInvalidArgument, "unknown JSON kind");
  }
}

Result<std::string> Session::contextAt(int page, int staff, const std::string& measure_id, double x) const {
  if (staff < 0 || measure_id.empty() || !std::isfinite(x))
    return makeError(ErrorCode::kInvalidArgument, "invalid context position or identifier");
  std::lock_guard lock(mutex_);
  auto all = contextLocked(page);
  if (!all) return all.error();
  const auto* c = all->contextAt(static_cast<std::size_t>(page), staff, measure_id, x);
  if (!c) return makeError(ErrorCode::kInvalidArgument, "no context at the requested staff, measure and position");
  MusicalContextResolutionResult one;
  one.contexts.push_back(*c);
  return musicalContextToJson(one);
}

Result<PitchInterpretation> Session::pitchesLocked(int page) const {
  if (auto st = checkPage(page); !st) return st.error();
  const PageData& d = pages_[static_cast<std::size_t>(page)];
  if (d.stages[NS_STAGE_BARLINES].state != NS_STATE_COMPLETED) {
    return stateError("pitch interpretation needs the 'barlines' stage (measures and musical context)");
  }
  auto context = contextLocked(page);
  if (!context) return context.error();
  const SymbolRecognitionResult rec = effectiveRecognition(d);
  const MeasureStructure measures = measuresLocked(page);
  PitchInterpretationConfig cfg = config_.pitch;
  cfg.ledger_evidence_expected = d.stages[NS_STAGE_LEDGER_LINES].state == NS_STATE_COMPLETED;
  const StaffDetectionResult staves = effectiveStaves(d);
  auto notes = interpretPitches(rec.graph, staves, d.deskew.transform, static_cast<std::size_t>(page), measures,
                                &*context, cfg);
  if (!notes) return notes;
  // Step 16.6: notes inserted in the digital score, and requested accidentals.
  appendInsertedNotes(rec.graph, staves, static_cast<std::size_t>(page), measures, &*context, *notes);
  return notes;
}

Result<std::string> Session::notePitch(int page, const std::string& id) const {
  std::lock_guard lock(mutex_);
  if (auto st = checkPage(page); !st) return st.error();
  if (pages_[static_cast<std::size_t>(page)].stages[NS_STAGE_PITCH].state != NS_STATE_COMPLETED) {
    return stateError("pitch results need the 'pitch' stage");
  }
  const bool timed = pages_[static_cast<std::size_t>(page)].stages[NS_STAGE_DURATION].state == NS_STATE_COMPLETED;
  Result<PitchInterpretation> all = makeError(ErrorCode::kInternal, "unset");
  if (timed) {
    auto both = durationsLocked(page);
    if (!both) return both.error();
    all = std::move(both->first);
  } else {
    all = pitchesLocked(page);
  }
  if (!all) return all.error();
  const InterpretedNote* n = all->find(std::string_view(id));
  if (!n) {
    if (auto sid = SymbolId::parse(id)) n = all->find(*sid);
  }
  if (!n) return makeError(ErrorCode::kInvalidArgument, "no interpreted note '" + id + "'");
  PitchInterpretation one;
  one.page_index = all->page_index;
  one.notes.push_back(*n);
  return std::string("{\"format\":\"navasync.note_pitch/1\",\"interpreted\":") + interpretedNotesToJson(one, 0) +
         ",\"candidates\":" + pitchCandidatesToJson(one, 0) + "}";
}

Result<std::string> Session::pitchCorrection(int page, const std::string& request) {
  auto parsed = parseJson(request);
  if (!parsed) return makeError(ErrorCode::kInvalidArgument, "pitch correction: " + parsed.error().message);
  const JsonValue& req = *parsed;
  const std::string action = req["action"].asString();
  const auto head = SymbolId::parse(req["notehead"].asString());
  if (!head || head->type != SymbolType::kNotehead) {
    return makeError(ErrorCode::kInvalidArgument, "pitch correction: \"notehead\" must be a notehead id");
  }
  std::vector<std::pair<std::string, double>> attrs;
  std::string label;
  {
    std::lock_guard lock(mutex_);
    if (auto st = checkPage(page); !st) return st.error();
    const PageData& d = pages_[static_cast<std::size_t>(page)];
    if (d.stages[NS_STAGE_PITCH].state != NS_STATE_COMPLETED) return stateError("pitch correction needs the 'pitch' stage");
    if (action == "set") {
      const std::string step = req["step"].asString();
      const auto st = step.size() == 1 ? parseStepLetter(step[0]) : std::nullopt;
      if (!st || !req["octave"].isNumber() || !req["alter"].isNumber()) {
        return makeError(ErrorCode::kInvalidArgument, "pitch correction: \"set\" needs step (A-G), octave and alter");
      }
      const int octave = req["octave"].asInt(0), alter = req["alter"].asInt(0);
      if (octave < -1 || octave > 10 || alter < -2 || alter > 2) {
        return makeError(ErrorCode::kInvalidArgument, "pitch correction: octave must be -1..10 and alter -2..2");
      }
      attrs = pitchOverrideAttributes(*st, octave, alter, false);
      label = "Set pitch of " + head->str() + " to " + pitchName(*st, octave, alter);
    } else if (action == "verify") {
      auto all = pitchesLocked(page);
      if (!all) return all.error();
      const InterpretedNote* n = all->find(*head);
      if (!n) return makeError(ErrorCode::kInvalidArgument, "pitch correction: unknown notehead " + head->str());
      if (!n->step || !n->octave || !n->alter) {
        return makeError(ErrorCode::kInvalidArgument,
                         "pitch correction: the pitch of " + head->str() + " is not determined; set it instead");
      }
      // Keep an explicit override an override (it is verified already).
      attrs = pitchOverrideAttributes(*n->step, *n->octave, *n->alter, !n->manual_override);
      label = "Verify pitch of " + head->str();
    } else if (action == "clear") {
      label = "Restore automatic pitch of " + head->str();
    } else {
      return makeError(ErrorCode::kInvalidArgument, "pitch correction: action must be set, verify or clear");
    }
  }
  std::string ops = "{\"label\":\"" + label + "\",\"operations\":[{\"op\":\"update\",\"id\":\"" + head->str() +
                    "\",\"attributes\":{";
  if (action == "clear") {
    bool first = true;
    for (auto key : {kPitchStepAttr, kPitchOctaveAttr, kPitchAlterAttr, kPitchOverrideAttr, kPitchVerifiedAttr}) {
      ops += std::string(first ? "" : ",") + "\"" + std::string(key) + "\":null";
      first = false;
    }
  } else {
    for (std::size_t i = 0; i < attrs.size(); ++i) {
      ops += std::string(i ? "," : "") + "\"" + attrs[i].first + "\":" + std::to_string(attrs[i].second);
    }
  }
  ops += "}}]}";
  return edit(page, ops);
}

Result<std::string> Session::recalculatePitches(int page) {
  std::lock_guard lock(mutex_);
  if (auto st = checkPage(page); !st) return st.error();
  PageData& d = pages_[static_cast<std::size_t>(page)];
  if (d.stages[NS_STAGE_PITCH].state != NS_STATE_COMPLETED) return stateError("pitch recalculation needs the 'pitch' stage");
  auto p = pitchesLocked(page);
  if (!p) return p.error();
  d.stages[NS_STAGE_PITCH].warnings = p->warnings;
  int manual = 0;
  for (const auto& n : p->notes) manual += n.manual_override || n.verified ? 1 : 0;
  return "{\"resolved\":" + std::to_string(p->count(PitchStatus::kResolved)) +
         ",\"ambiguous\":" + std::to_string(p->count(PitchStatus::kAmbiguous)) +
         ",\"unresolved\":" + std::to_string(p->count(PitchStatus::kUnresolved)) +
         ",\"manual\":" + std::to_string(manual) + "}";
}

Result<std::pair<PitchInterpretation, DurationInterpretation>> Session::durationsLocked(int page) const {
  auto p = pitchesLocked(page);
  if (!p) return p.error();
  auto context = contextLocked(page);
  if (!context) return context.error();
  const PageData& d = pages_[static_cast<std::size_t>(page)];
  const SymbolRecognitionResult rec = effectiveRecognition(d);
  PitchInterpretation notes = std::move(p).value();
  auto du = interpretDurations(rec.graph, effectiveStaves(d), static_cast<std::size_t>(page), measuresLocked(page), &*context,
                               notes, config_.duration);
  if (!du) return du.error();
  return std::make_pair(std::move(notes), std::move(du).value());
}

namespace {

std::string jsonString(const std::string& s) {
  std::string out = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') out += '\\';
    out += c;
  }
  return out + "\"";
}

}  // namespace

Result<std::string> Session::eventDuration(int page, const std::string& id) const {
  std::lock_guard lock(mutex_);
  if (auto st = checkPage(page); !st) return st.error();
  if (pages_[static_cast<std::size_t>(page)].stages[NS_STAGE_DURATION].state != NS_STATE_COMPLETED) {
    return stateError("duration results need the 'duration' stage");
  }
  auto all = durationsLocked(page);
  if (!all) return all.error();
  std::string key = id;
  for (const char* prefix : {"note_", "rest_"}) {
    if (key.rfind(prefix, 0) == 0) key = key.substr(5);
  }
  const auto sid = SymbolId::parse(key);
  if (!sid) return makeError(ErrorCode::kInvalidArgument, "invalid note or rest id '" + id + "'");
  if (const InterpretedNote* n = all->first.find(*sid); n && n->duration) {
    PitchInterpretation one;
    one.page_index = all->first.page_index;
    one.notes.push_back(*n);
    return std::string("{\"format\":\"navasync.event_duration/1\",\"kind\":\"note\",\"id\":") + jsonString(n->id) +
           ",\"display_name\":" + jsonString(n->name) + ",\"candidates\":" +
           durationCandidatesToJson(one, DurationInterpretation{}, 0) + ",\"interpreted\":" + interpretedNotesToJson(one, 0) +
           "}";
  }
  if (const InterpretedRest* r = all->second.findRest(*sid)) {
    DurationInterpretation one;
    one.page_index = all->second.page_index;
    one.rests.push_back(*r);
    return std::string("{\"format\":\"navasync.event_duration/1\",\"kind\":\"rest\",\"id\":") + jsonString(r->id) +
           ",\"interpreted\":" + interpretedRestsToJson(one, 0) + "}";
  }
  return makeError(ErrorCode::kInvalidArgument, "no interpreted note or rest '" + id + "'");
}

Result<std::string> Session::durationCorrection(int page, const std::string& request) {
  auto parsed = parseJson(request);
  if (!parsed) return makeError(ErrorCode::kInvalidArgument, "duration correction: " + parsed.error().message);
  const JsonValue& req = *parsed;
  const std::string action = req["action"].asString();
  auto bad = [](const std::string& m) { return makeError(ErrorCode::kInvalidArgument, "duration correction: " + m); };
  std::string ops, label;
  {
    std::lock_guard lock(mutex_);
    if (auto st = checkPage(page); !st) return st.error();
    const PageData& d = pages_[static_cast<std::size_t>(page)];
    if (d.stages[NS_STAGE_DURATION].state != NS_STATE_COMPLETED) {
      return stateError("duration correction needs the 'duration' stage");
    }
    const SymbolRecognitionResult rec = effectiveRecognition(d);
    const SymbolGraph& g = rec.graph;
    auto target = [&]() -> Result<const MusicalSymbol*> {
      const auto id = SymbolId::parse(req["symbol"].asString());
      if (!id || (id->type != SymbolType::kNotehead && id->type != SymbolType::kRest)) {
        return bad("\"symbol\" must be a notehead (N..) or rest (R..) id");
      }
      const MusicalSymbol* s = g.find(*id);
      if (!s || s->attribute("deleted", 0.0) != 0.0) return bad("unknown symbol " + id->str());
      return s;
    };
    auto dot = [&]() -> Result<const MusicalSymbol*> {
      const auto id = SymbolId::parse(req["dot"].asString());
      if (!id || id->type != SymbolType::kAugmentationDot) return bad("\"dot\" must be an augmentation dot id (P..)");
      const MusicalSymbol* s = g.find(*id);
      if (!s || s->attribute("deleted", 0.0) != 0.0) return bad("unknown augmentation dot " + id->str());
      return s;
    };
    auto update = [](const SymbolId& id, const std::vector<std::pair<std::string, double>>& attrs) {
      std::string o = "{\"op\":\"update\",\"id\":\"" + id.str() + "\",\"attributes\":{";
      for (std::size_t i = 0; i < attrs.size(); ++i) {
        o += std::string(i ? "," : "") + "\"" + attrs[i].first + "\":" + std::to_string(attrs[i].second);
      }
      return o + "}}";
    };
    if (action == "set") {
      auto s = target();
      if (!s) return s.error();
      const auto type = parseNoteType(req["type"].asString());
      if (!type) return bad("\"type\" must be breve, whole, half, quarter, eighth, 16th, 32nd, 64th or 128th");
      const JsonValue& dv = req["dots"];
      if (!dv.isNull() && !dv.isNumber()) return bad("\"dots\" must be a number");
      const double dots = dv.asNumber(0.0);
      if (dots < 0 || dots > kMaxDots || dots != std::floor(dots)) return bad("\"dots\" must be 0..3");
      std::optional<TupletRatio> tuplet;
      if (req.has("tuplet") && !req["tuplet"].isNull()) {
        TupletRatio t{req["tuplet"]["actual"].asInt(0), req["tuplet"]["normal"].asInt(0)};
        if (!t.valid()) return bad("tuplet needs actual and normal in 1..64");
        tuplet = t;
      }
      const bool full = req["full_measure"].asBool(false);
      const int multi = req["multi_measure"].asInt(0);
      if (multi != 0 && (multi < 2 || multi > 999 || (*s)->type != SymbolType::kRest)) {
        return bad("\"multi_measure\" must be 2..999 on a rest");
      }
      if (full && (*s)->type != SymbolType::kRest) return bad("only a rest can fill a measure");
      ops = update((*s)->id, durationOverrideAttributes(*type, static_cast<int>(dots), tuplet, full, false, multi));
      label = "Set duration of " + (*s)->id.str() + " to " +
              (full ? std::string("full measure") : durationLabel(*type, static_cast<int>(dots)));
    } else if (action == "verify") {
      auto s = target();
      if (!s) return s.error();
      auto all = durationsLocked(page);
      if (!all) return all.error();
      const NoteDuration* du = nullptr;
      if (const auto* n = all->first.find((*s)->id); n && n->duration) du = &*n->duration;
      if (const auto* r = all->second.findRest((*s)->id)) du = &r->duration;
      if (!du || !du->type || du->dots > kMaxDots) {
        return bad("the duration of " + (*s)->id.str() + " is not determined; set it instead");
      }
      ops = update((*s)->id, durationOverrideAttributes(*du->type, du->dots, du->tuplet, du->full_measure,
                                                       !du->manual_override, du->multi_measure_count.value_or(0)));
      label = "Verify duration of " + (*s)->id.str();
    } else if (action == "clear") {
      auto s = target();
      if (!s) return s.error();
      ops = "{\"op\":\"update\",\"id\":\"" + (*s)->id.str() + "\",\"attributes\":{";
      bool first = true;
      for (const auto& k : durationOverrideKeys()) {
        ops += std::string(first ? "" : ",") + "\"" + k + "\":null";
        first = false;
      }
      ops += "}}";
      label = "Restore automatic duration of " + (*s)->id.str();
    } else if (action == "add_dot") {
      auto s = target();
      if (!s) return s.error();
      // After the note or its last dot, at the head's height (a space up
      // for a line note is the user's call: they can move it).
      const double il = d.staves.global_interline > 0 ? d.staves.global_interline : 20.0;
      const int size = std::max(3, static_cast<int>(std::lround(il * 0.4)));
      double x = (*s)->bounds.x + (*s)->bounds.width + il * 0.4;
      for (const auto& r : g.relationships()) {
        if (r.to != (*s)->id || r.from.type != SymbolType::kAugmentationDot) continue;
        if (const auto* dd = g.find(r.from); dd && dd->attribute("deleted", 0.0) == 0.0) {
          x = std::max(x, dd->bounds.x + dd->bounds.width + il * 0.4);
        }
      }
      const int y = static_cast<int>(std::lround((*s)->center.y - size / 2.0));
      ops = "{\"op\":\"add\",\"type\":\"augmentation_dot\",\"subtype\":\"augmentation\",\"space\":\"processed\","
            "\"bounds\":{\"x\":" + std::to_string(static_cast<int>(std::lround(x))) + ",\"y\":" + std::to_string(y) +
            ",\"width\":" + std::to_string(size) + ",\"height\":" + std::to_string(size) + "}},"
            "{\"op\":\"relate\",\"from\":\"$0\",\"to\":\"" + (*s)->id.str() + "\"}";
      label = "Add augmentation dot to " + (*s)->id.str();
    } else if (action == "delete_dot") {
      auto p = dot();
      if (!p) return p.error();
      ops = "{\"op\":\"delete\",\"id\":\"" + (*p)->id.str() + "\"}";
      label = "Delete augmentation dot " + (*p)->id.str();
    } else if (action == "associate_dot") {
      auto p = dot();
      if (!p) return p.error();
      auto s = target();
      if (!s) return s.error();
      bool first = true;
      for (const auto& r : g.relationships()) {
        if (r.from != (*p)->id) continue;
        ops += std::string(first ? "" : ",") + "{\"op\":\"unrelate\",\"from\":\"" + r.from.str() + "\",\"to\":\"" +
               r.to.str() + "\",\"kind\":\"" + std::string(toString(r.kind)) + "\"}";
        first = false;
      }
      ops += std::string(first ? "" : ",") + "{\"op\":\"relate\",\"from\":\"" + (*p)->id.str() + "\",\"to\":\"" +
             (*s)->id.str() + "\"}";
      label = "Link augmentation dot " + (*p)->id.str() + " to " + (*s)->id.str();
    } else {
      return bad("action must be set, verify, clear, add_dot, delete_dot or associate_dot");
    }
  }
  return edit(page, "{\"label\":" + jsonString(label) + ",\"operations\":[" + ops + "]}");
}

Result<std::string> Session::recalculateDurations(int page) {
  std::lock_guard lock(mutex_);
  if (auto st = checkPage(page); !st) return st.error();
  PageData& d = pages_[static_cast<std::size_t>(page)];
  if (d.stages[NS_STAGE_DURATION].state != NS_STATE_COMPLETED) {
    return stateError("duration recalculation needs the 'duration' stage");
  }
  auto r = durationsLocked(page);
  if (!r) return r.error();
  d.stages[NS_STAGE_DURATION].warnings = r->second.warnings;
  std::map<std::string, int> notes, rests, measures;
  int manual = 0;
  for (const auto& n : r->first.notes) {
    if (!n.duration) continue;
    ++notes[std::string(toString(n.duration->status))];
    manual += n.duration->manual_override || n.duration->verified ? 1 : 0;
  }
  for (const auto& x : r->second.rests) {
    ++rests[std::string(toString(x.duration.status))];
    manual += x.duration.manual_override || x.duration.verified ? 1 : 0;
  }
  for (const auto& m : r->second.measures) ++measures[m.status];
  auto obj = [](const std::map<std::string, int>& m, bool statuses) {
    std::map<std::string, int> all = m;
    if (statuses) {
      for (const char* k : {"resolved", "ambiguous", "unresolved", "unsupported"}) all.try_emplace(k, 0);
    }
    std::string o = "{";
    bool first = true;
    for (const auto& [k, v] : all) {
      o += std::string(first ? "" : ",") + "\"" + k + "\":" + std::to_string(v);
      first = false;
    }
    return o + "}";
  };
  return "{\"notes\":" + obj(notes, true) + ",\"rests\":" + obj(rests, true) + ",\"manual\":" + std::to_string(manual) +
         ",\"measures\":" + obj(measures, false) + "}";
}

Status Session::recalculateContext(int page) const {
  std::lock_guard lock(mutex_);
  auto result = contextLocked(page);
  return result ? okStatus() : Status(result.error());
}

Result<cv::Mat> Session::image(int page, int view) const {
  const int need = requiredStageForView(view);
  if (need < 0) return makeError(ErrorCode::kInvalidArgument, "unknown view");
  PageData d;
  SymbolRecognitionResult recognition;
  MeasureStructure measures;
  LedgerLineDetectionConfig ledgerConfig;
  PitchInterpretation pitches;
  DurationInterpretation durations;
  AugmentationDotResult dotDetection;
  int recognitionStage = 0;
  {
    std::lock_guard lock(mutex_);
    if (auto st = checkPage(page); !st) return st.error();
    const PageData& live = pages_[static_cast<std::size_t>(page)];
    if (live.stages[static_cast<std::size_t>(need)].state != NS_STATE_COMPLETED) {
      return stateError(std::string("this view needs the '") + stageName(need) + "' stage to be completed");
    }
    // Shallow copies: stored matrices are replaced, never modified in place.
    d.page = live.page;
    d.preprocessing = live.preprocessing;
    d.deskew = live.deskew;
    d.staves = live.staves;
    d.removal = live.removal;
    recognitionStage = recognitionStageOf(live);
    if (recognitionStage != 0) recognition = effectiveRecognition(live);
    if (view == NS_VIEW_MEASURES) measures = measuresLocked(page);
    ledgerConfig = config_.recognition.ledger;
    if (view == NS_VIEW_PITCH) {
      auto p = pitchesLocked(page);
      if (!p) return p.error();
      pitches = std::move(p).value();
    }
    if (view == NS_VIEW_DURATION) {
      auto p = durationsLocked(page);
      if (!p) return p.error();
      pitches = std::move(p->first);
      durations = std::move(p->second);
    }
    if (view == NS_VIEW_AUGMENTATION_DOTS) dotDetection = live.recognition[NS_STAGE_DURATION].augmentation_dots;
  }
  OverlayBackground bg;
  bg.image = d.deskew.gray.empty() ? d.deskew.binary : d.deskew.gray;
  bg.is_binary = d.deskew.gray.empty();
  Result<cv::Mat> m = cv::Mat();
  switch (view) {
    case NS_VIEW_ORIGINAL: m = d.page->image; break;
    case NS_VIEW_GRAYSCALE: m = d.preprocessing.gray; break;
    case NS_VIEW_NORMALIZED: m = d.preprocessing.normalized; break;
    case NS_VIEW_BINARY: m = printable(d.preprocessing.binary); break;
    case NS_VIEW_DESKEWED: m = d.deskew.color.empty() ? d.deskew.gray : d.deskew.color; break;
    case NS_VIEW_DESKEWED_BINARY: m = printable(d.deskew.binary); break;
    case NS_VIEW_STAFF_OVERLAY: m = drawStaffOverlay(bg.image, d.staves, bg.is_binary); break;
    case NS_VIEW_STAFF_MASK: m = printable(d.removal.staff_mask); break;
    case NS_VIEW_STAFF_REMOVED: m = printable(d.removal.staff_removed); break;
    case NS_VIEW_REMOVAL_COMPARISON: m = drawRemovalComparison(d.deskew.binary, d.removal); break;
    case NS_VIEW_NOTEHEADS: m = drawNoteheadOverlay(bg, recognition); break;
    case NS_VIEW_STEMS: m = drawStemOverlay(bg, recognition); break;
    case NS_VIEW_BEAMS_FLAGS: m = drawBeamFlagOverlay(bg, recognition); break;
    case NS_VIEW_CLEFS: m = drawClefOverlay(bg, recognition); break;
    case NS_VIEW_RESTS: m = drawRestOverlay(bg, recognition); break;
    case NS_VIEW_ACCIDENTALS: m = drawAccidentalOverlay(bg, recognition); break;
    case NS_VIEW_BARLINES: m = drawBarlineOverlay(bg, recognition); break;
    case NS_VIEW_MEASURES: m = drawMeasureOverlay(bg, recognition.graph, measures, recognition.interline); break;
    case NS_VIEW_LEDGER_LINES:
    case NS_VIEW_EXTENDED_STAFF: {
      const ExtendedStaffGeometry geo = buildExtendedStaffGeometry(recognition.graph, d.staves, d.deskew.transform,
                                                                   static_cast<std::size_t>(page), ledgerConfig);
      m = view == NS_VIEW_LEDGER_LINES ? drawLedgerLineOverlay(bg, recognition, geo)
                                       : drawExtendedStaffGeometryOverlay(bg, d.staves, geo);
      break;
    }
    case NS_VIEW_PITCH: m = drawPitchOverlay(bg, pitches, recognition.interline); break;
    case NS_VIEW_DURATION: m = drawDurationOverlay(bg, pitches, durations, recognition.interline); break;
    case NS_VIEW_AUGMENTATION_DOTS: m = drawAugmentationDotOverlay(bg, recognition.graph, &dotDetection); break;
    case NS_VIEW_ALL_SYMBOLS:
      if (recognitionStage == 0) return stateError("no recognition result");
      m = drawSymbolOverlay(bg, recognition);
      break;
    default: return makeError(ErrorCode::kInvalidArgument, "unknown view");
  }
  if (!m) return m.error();
  if (m->empty()) {
    return stateError("this image is not available (e.g. staff removal disabled)");
  }
  return toRgba(*m);
}

Result<cv::Mat> Session::thumbnail(int page) const {
  int sourcePage = page;
  {
    std::lock_guard lock(mutex_);
    if (auto st = checkPage(page); !st) return st.error();
    const PageData& d = pages_[static_cast<std::size_t>(page)];
    if (d.blank()) {
      // A blank page: plain paper of its proportions (36 dpi, as PDF thumbnails).
      const int w = std::max(1, static_cast<int>(std::lround(d.paper_width_mm / 25.4 * 36.0)));
      const int h = std::max(1, static_cast<int>(std::lround(d.paper_height_mm / 25.4 * 36.0)));
      return toRgba(cv::Mat(h, w, CV_8UC1, cv::Scalar(255)));
    }
    sourcePage = d.source;
  }
  std::lock_guard docLock(documentMutex());
  const Document* source = thumbnails_ ? thumbnails_.get() : document_.get();
  if (!source) return stateError("no document is open");
  NAVASYNC_LOG(kDebug, "thumbnail", "page " << page << " from the "
                                            << (thumbnails_ ? "low-resolution copy" : "full document"));
  auto p = source->loadPage(static_cast<std::size_t>(sourcePage));
  if (!p) return p.error();
  NAVASYNC_LOG(kDebug, "thumbnail", "page " << page << " decoded: " << p->image.cols << "x" << p->image.rows
                                            << ", " << p->image.channels() << " channel(s)");
  try {
    return toRgba(p->image);
  } catch (const cv::Exception& e) {
    // OpenCV failures become an ordinary error for the caller.
    NAVASYNC_LOG(kError, "thumbnail", "OpenCV failed on page " << page << ": " << e.what());
    return makeError(ErrorCode::kProcessingFailed, std::string("thumbnail: image conversion failed: ") + e.what());
  }
}

Status Session::exportArtifacts(int page, const std::string& directory, bool debug, bool overlays) const {
  PageResult p;
  CorrectionSet corrections;
  MusicalContextResolutionResult context;
  int firstMeasure = 1;
  bool pitched = false;
  bool timed = false;
  {
    std::lock_guard lock(mutex_);
    if (auto st = checkPage(page); !st) return st;
    const PageData& d = pages_[static_cast<std::size_t>(page)];
    if (d.stages[NS_STAGE_STAFF_REMOVAL].state != NS_STATE_COMPLETED) {
      return stateError("export needs the staff removal stage to be completed");
    }
    p = assemble(d);  // recognition results include the manual corrections
    pitched = d.stages[NS_STAGE_PITCH].state == NS_STATE_COMPLETED;
    timed = pitched && d.stages[NS_STAGE_DURATION].state == NS_STATE_COMPLETED;
    corrections = currentCorrections(d);
    firstMeasure = measuresLocked(page).first_logical_index;
    if (d.stages[NS_STAGE_BARLINES].state == NS_STATE_COMPLETED) {
      auto resolved = contextLocked(page);
      if (!resolved) return resolved.error();
      context = pageContext(*resolved, static_cast<std::size_t>(page));
    }
  }
  const auto dir = fromUtf8(directory);
  auto written = writePageArtifacts(p, dir, debug, overlays, firstMeasure,
                                    context.contexts.empty() ? nullptr : &context, pitched, timed);
  if (!written) return written.error();
  if (!corrections.empty()) {
    // What was corrected by hand, relative to the automatic result.
    std::ofstream out(dir / "recognition" / "manual_corrections.json", std::ios::binary);
    out << correctionSetToJson(corrections, 1);
    if (!out) return makeError(ErrorCode::kIoError, "cannot write manual_corrections.json");
  }
  return okStatus();
}

Status Session::exportDocument(const std::string& directory, bool debug, bool overlays) const {
  std::vector<PageResult> snapshots;
  MusicalContextResolutionResult context;
  std::map<std::size_t, bool> pitchedPages, timedPages;
  std::optional<MusicXmlExport> preview;
  {
    std::lock_guard lock(mutex_);
    if (pages_.empty()) return stateError("no document is open");
    for (const auto& page : pages_)
      if (page.stages[NS_STAGE_BARLINES].state != NS_STATE_COMPLETED)
        return stateError("document export needs the 'barlines' stage on every page");
    auto resolved = contextLocked(static_cast<int>(pages_.size() - 1));
    if (!resolved) return resolved.error();
    context = std::move(resolved).value();
    snapshots.reserve(pages_.size());
    for (std::size_t i = 0; i < pages_.size(); ++i) {
      pitchedPages[i] = pages_[i].stages[NS_STAGE_PITCH].state == NS_STATE_COMPLETED;
      timedPages[i] = pitchedPages[i] && pages_[i].stages[NS_STAGE_DURATION].state == NS_STATE_COMPLETED;
      snapshots.push_back(assemble(pages_[i]));
      snapshots.back().staves = effectiveStaves(pages_[i]);  // with inserted staff lines (16.9)
      snapshots.back().measures = measuresLocked(static_cast<int>(i));
    }
    // Step 16.5: draft MusicXML preview of the pages with durations.
    std::vector<int> timed;
    for (const auto& [i, t] : timedPages)
      if (t) timed.push_back(static_cast<int>(i));
    if (!timed.empty()) {
      auto r = previewLocked(timed, MusicXmlOptions{});
      if (!r) return r.error();
      preview = std::move(r).value();
    }
  }
  const auto root = fromUtf8(directory);
  std::error_code ec;
  std::filesystem::create_directories(root, ec);
  if (ec) return makeError(ErrorCode::kIoError, "cannot create document export: " + ec.message());
  std::vector<std::string> keys, times, reports;
  for (const auto& page : snapshots) {
    const auto input = MusicalContextPage{&page.staves, &page.measures, &page.recognition, &page.deskew.transform};
    auto local = pageContext(context, page.page_index);
    std::ostringstream name;
    name << "page-" << std::setw(3) << std::setfill('0') << page.page_index + 1;
    auto written = writePageArtifacts(page, root / name.str(), debug, overlays,
                                      page.measures.first_logical_index, &local,
                                      pitchedPages[page.page_index], timedPages[page.page_index]);
    if (!written) return written.error();
    keys.push_back(recognizedKeySignaturesToJson(input, 0));
    times.push_back(recognizedTimeSignaturesToJson(input, 0));
    reports.push_back(signatureRecognitionReportToJson(input, local, 0));
  }
  auto write = [&](const std::string& name, const std::string& body) -> Status {
    std::ofstream out(root / name, std::ios::binary);
    out << body << '\n';
    if (!out) return makeError(ErrorCode::kIoError, "cannot write " + name);
    return okStatus();
  };
  auto combined = [](const char* format, const std::vector<std::string>& pages) {
    std::string out = std::string("{\"format\":\"") + format + "\",\"pages\":[";
    for (std::size_t i = 0; i < pages.size(); ++i) {
      if (i) out += ',';
      out += pages[i];
    }
    return out + "]}";
  };
  if (auto st = write("recognized_key_signatures.json", combined("navasync.document_key_signatures/1", keys)); !st) return st;
  if (auto st = write("recognized_time_signatures.json", combined("navasync.document_time_signatures/1", times)); !st) return st;
  if (auto st = write("musical_context.json", musicalContextToJson(context)); !st) return st;
  if (preview) {
    if (auto st = write("preview_score.musicxml", preview->musicxml); !st) return st;
    if (auto st = write("preview_source_map.json", preview->source_map_json); !st) return st;
    if (auto st = write("preview_export_report.json", preview->report_json); !st) return st;
  }
  return write("signature_recognition_report.json", combined("navasync.document_signature_report/1", reports));
}

}  // namespace navasync::capi

namespace navasync::capi {

Result<CorrectionEditor*> Session::editorLocked(int page) {
  if (auto st = checkPage(page); !st) return st.error();
  PageData& d = pages_[static_cast<std::size_t>(page)];
  const int rs = recognitionStageOf(d);
  if (rs == 0) return stateError("corrections need recognition results: run a recognition stage on this page first");
  if (!d.editor) {
    d.editor = std::make_shared<CorrectionEditor>(
        d.recognition[static_cast<std::size_t>(rs)].graph,
        CorrectionContext{static_cast<std::size_t>(page), d.deskew.transform, d.staves});
    if (d.carried) {
      const ReconcileSummary r = reconcileCorrections(*d.editor, *d.carried);
      NAVASYNC_LOG(kInfo, "correction", "page " << page + 1 << ": corrections restored after reprocessing ("
                                                << r.added << " added, " << r.modified << " corrected, " << r.rejected
                                                << " rejected detections removed, " << r.kept << " kept without a match, "
                                                << r.duplicates << " duplicates dropped, " << r.relationships
                                                << " relationships; " << r.review.size() << " to review)");
      d.carried_source = std::move(d.carried);
      d.carried.reset();
    }
  }
  return d.editor.get();
}

Result<std::string> Session::recalculateLedgerLines(int page, bool redetect) {
  if (run_active_) return stateError("busy: corrections are not possible while a recognition run is in progress");
  std::lock_guard lock(mutex_);
  if (!isOpen()) return stateError("no document is open");
  if (auto st = checkPage(page); !st) return st.error();
  PageData& d = pages_[static_cast<std::size_t>(page)];
  if (d.stages[NS_STAGE_LEDGER_LINES].state != NS_STATE_COMPLETED) {
    return stateError("ledger line recalculation needs the 'ledger_lines' stage");
  }
  auto e = editorLocked(page);
  if (!e) return e.error();
  CorrectionEditor& editor = **e;
  PageResult pr;
  pr.page_index = static_cast<std::size_t>(page);
  pr.deskew = d.deskew;
  pr.staves = d.staves;
  pr.removal = d.removal;
  const RecognitionInput input = recognitionInput(pr);
  // Ledger lines the user deleted must not come back.
  std::vector<MusicalSymbol> deleted;
  for (const auto& x : currentCorrections(d).deleted) {
    if (x.type == SymbolType::kLedgerLine) deleted.push_back(x);
  }
  auto plan = planLedgerRecalculation(input, editor.graph(), deleted, redetect, config_.recognition.ledger);
  if (!plan) return plan.error();
  CorrectionDraft draft = editor.begin(redetect ? "Recalculate ledger lines" : "Recalculate ledger line associations");
  for (const auto& id : plan->removed) {
    if (auto st = draft.remove(id); !st) return st.error();
  }
  for (const auto& r : plan->unrelated) {
    if (auto st = draft.unrelate(r.from, r.to, r.kind); !st) return st.error();
  }
  for (std::size_t i = 0; i < plan->added.size(); ++i) {
    auto id = draft.add(plan->added[i], /*allow_duplicate=*/true, /*detected=*/true);
    if (!id) return id.error();
    for (const auto& h : plan->added_noteheads[i]) {
      if (!draft.graph().find(h)) continue;
      if (auto st = draft.relate({*id, h, RelationshipKind::kLedgerLineNotehead, plan->added[i].confidence, false, false});
          !st) {
        return st.error();
      }
    }
  }
  for (const auto& r : plan->related) {
    if (draft.graph().hasRelationship(r.from, r.to, r.kind)) continue;
    if (auto st = draft.relate(r); !st) return st.error();
  }
  JsonWriter w(0);
  w.beginObject();
  w.field("removed", static_cast<std::uint64_t>(plan->removed.size()));
  w.field("added", static_cast<std::uint64_t>(plan->added.size()));
  w.field("related", static_cast<std::uint64_t>(plan->related.size()));
  w.field("unrelated", static_cast<std::uint64_t>(plan->unrelated.size()));
  w.field("suppressed", plan->suppressed);
  w.key("edit");
  std::string edit = "null";
  if (!draft.empty()) {
    auto r = editor.commit(std::move(draft));
    if (!r) return r.error();
    edit = commitResultToJson(*r);
    NAVASYNC_LOG(kInfo, "correction", "page " << page + 1 << ": " << r->label);
  }
  w.null();
  w.endObject();
  std::string out = w.str();
  // Embed the edit result (already JSON) in place of the null placeholder.
  const auto pos = out.rfind("null");
  if (pos != std::string::npos) out.replace(pos, 4, edit);
  return out;
}

Status Session::importCorrections(int page, const std::string& json) {
  if (run_active_) return stateError("busy: a recognition run is in progress");
  auto set = parseCorrectionSet(json);
  if (!set) return set.error();
  std::lock_guard lock(mutex_);
  if (!isOpen()) return stateError("no document is open");
  if (auto st = checkPage(page); !st) return st;
  PageData& d = pages_[static_cast<std::size_t>(page)];
  d.editor.reset();
  d.carried_source.reset();
  if (set->empty() && set->history.empty()) d.carried.reset();
  else d.carried = std::move(*set);
  if (d.carried && recognitionStageOf(d) != 0) {
    if (auto e = editorLocked(page); !e) return e.error();
  }
  return okStatus();
}

Status Session::discardCorrections(int page) {
  if (run_active_) return stateError("busy: a recognition run is in progress");
  std::lock_guard lock(mutex_);
  if (!isOpen()) return stateError("no document is open");
  if (auto st = checkPage(page); !st) return st;
  PageData& d = pages_[static_cast<std::size_t>(page)];
  d.editor.reset();
  d.carried.reset();
  d.carried_source.reset();
  NAVASYNC_LOG(kInfo, "correction", "page " << page + 1 << ": corrections discarded");
  return okStatus();
}

Result<std::string> Session::edit(int page, const std::string& request) {
  if (run_active_) return stateError("busy: corrections are not possible while a recognition run is in progress");
  std::lock_guard lock(mutex_);
  if (!isOpen()) return stateError("no document is open");
  auto e = editorLocked(page);
  if (!e) return e.error();
  auto r = applyEditRequest(**e, request);
  if (!r) return r.error();
  NAVASYNC_LOG(kInfo, "correction", "page " << page + 1 << ": " << r->label);
  return commitResultToJson(*r);
}

Result<std::string> Session::undo(int page) {
  if (run_active_) return stateError("busy: a recognition run is in progress");
  std::lock_guard lock(mutex_);
  if (!isOpen()) return stateError("no document is open");
  auto e = editorLocked(page);
  if (!e) return e.error();
  auto r = (*e)->undo();
  if (r) NAVASYNC_LOG(kInfo, "correction", "page " << page + 1 << ": undo " << *r);
  return r;
}

Result<std::string> Session::redo(int page) {
  if (run_active_) return stateError("busy: a recognition run is in progress");
  std::lock_guard lock(mutex_);
  if (!isOpen()) return stateError("no document is open");
  auto e = editorLocked(page);
  if (!e) return e.error();
  auto r = (*e)->redo();
  if (r) NAVASYNC_LOG(kInfo, "correction", "page " << page + 1 << ": redo " << *r);
  return r;
}

Result<std::string> Session::assist(int page, const std::string& request) const {
  if (run_active_) return stateError("busy: a recognition run is in progress");
  auto parsed = parseJson(request);
  if (!parsed) return parsed.error();
  const JsonValue& req = *parsed;
  // Copy what the computation needs, then work without the lock.
  RecognitionInput input;
  RecognitionConfig config;
  SymbolGraph graph;
  SymbolGraph rejected;  // automatic detections the user deleted
  {
    std::lock_guard lock(mutex_);
    if (!isOpen()) return stateError("no document is open");
    if (auto st = checkPage(page); !st) return st.error();
    const PageData& d = pages_[static_cast<std::size_t>(page)];
    if (d.stages[NS_STAGE_STAFF_REMOVAL].state != NS_STATE_COMPLETED) {
      return stateError("assisted correction needs staff removal to be completed on this page");
    }
    PageResult pr;
    pr.page_index = static_cast<std::size_t>(page);
    pr.deskew = d.deskew;
    pr.staves = d.staves;
    pr.removal = d.removal;
    input = recognitionInput(pr);
    config = config_.recognition;
    graph = effectiveRecognition(d).graph;
    for (const auto& x : currentCorrections(d).deleted) rejected.add(x);
  }
  auto pointOf = [&](const JsonValue& v) -> Result<Point> {
    const auto& xy = v.items();
    if (xy.size() != 2 || !xy[0].isNumber() || !xy[1].isNumber()) {
      return makeError(ErrorCode::kInvalidArgument, "point must be [x, y]");
    }
    Point p(xy[0].asNumber(), xy[1].asNumber());
    CoordinateSpace sp = CoordinateSpace::kProcessed;
    if (req.has("space") && !parseCoordinateSpace(req["space"].asString(), sp)) {
      return makeError(ErrorCode::kInvalidArgument, "space must be \"original\" or \"processed\"");
    }
    return sp == CoordinateSpace::kOriginal ? input.transform.toTarget(p) : p;
  };
  const std::string action = req["action"].asString();
  if (action == "notehead") {
    auto p = pointOf(req["point"]);
    if (!p) return p.error();
    auto r = proposeNotehead(input, config, graph, *p);
    if (!r) return r.error();
    return proposalToJson(*r);
  }
  if (action == "accidental") {
    auto p = pointOf(req["point"]);
    if (!p) return p.error();
    auto r = proposeAccidental(input, config, graph, *p);
    if (!r) return r.error();
    return proposalToJson(*r);
  }
  if (action == "key_signature" || action == "time_signature") {
    // Localized recognition in a region drawn by the user (step 13.4.3).
    const JsonValue& b = req["bounds"];
    if (!b.isObject()) return makeError(ErrorCode::kInvalidArgument, "bounds {x, y, width, height} are required");
    CoordinateSpace sp = CoordinateSpace::kProcessed;
    if (req.has("space") && !parseCoordinateSpace(req["space"].asString(), sp))
      return makeError(ErrorCode::kInvalidArgument, "space must be \"original\" or \"processed\"");
    BoundingBox box(b["x"].asInt(), b["y"].asInt(), b["width"].asInt(), b["height"].asInt());
    if (sp == CoordinateSpace::kOriginal) {
      MusicalSymbol tmp;
      placeSymbol(tmp, box, sp, input.transform);
      box = tmp.bounds;
    }
    int staff = req["staff_index"].asInt(-1);
    if (staff < 0) {
      // The staff whose band contains the region's centre (nearest otherwise).
      const Point c(box.x + box.width / 2.0, box.y + box.height / 2.0);
      double best = 1e18;
      for (std::size_t i = 0; i < input.staves.staves.size(); ++i) {
        const auto& sb = input.staves.staves[i].bounds;
        const double dy = c.y < sb.y ? sb.y - c.y : c.y > sb.y + sb.height ? c.y - sb.y - sb.height : 0.0;
        if (dy < best) {
          best = dy;
          staff = static_cast<int>(i);
        }
      }
    }
    auto r = action == "time_signature" ? proposeTimeSignature(input, graph, staff, box)
                                        : proposeKeySignature(graph, input.staves, staff, box);
    if (!r) return r.error();
    return proposalToJson(*r);
  }
  if (action == "ledger_line") {
    // A click (point) or a line drawn along the ledger line (from, to).
    auto a = pointOf(req.has("from") ? req["from"] : req["point"]);
    if (!a) return a.error();
    auto b = req.has("to") ? pointOf(req["to"]) : a;
    if (!b) return b.error();
    std::optional<int> staff;
    if (req["staff_index"].isNumber()) staff = req["staff_index"].asInt(-1);
    auto r = proposeLedgerLine(input, graph, *a, *b, staff);
    if (!r) return r.error();
    return proposalToJson(*r);
  }
  if (action == "barline") {
    // A click (point) or a line drawn along the barline (from, to).
    auto a = pointOf(req.has("from") ? req["from"] : req["point"]);
    if (!a) return a.error();
    auto b = req.has("to") ? pointOf(req["to"]) : a;
    if (!b) return b.error();
    auto r = proposeBarline(input, config, graph, *a, *b);
    if (!r) return r.error();
    return proposalToJson(*r);
  }
  auto idList = [&](const JsonValue& v) -> Result<std::vector<SymbolId>> {
    std::vector<SymbolId> ids;
    for (const auto& x : v.items()) {
      auto id = SymbolId::parse(x.asString());
      if (!id) return makeError(ErrorCode::kInvalidArgument, "malformed symbol id '" + x.asString() + "'");
      ids.push_back(*id);
    }
    return ids;
  };
  if (action == "stem") {
    // A line (from, to) or a click (point); snap to vertical ink by default.
    auto a = pointOf(req.has("from") ? req["from"] : req["point"]);
    if (!a) return a.error();
    auto b = req.has("to") ? pointOf(req["to"]) : a;
    if (!b) return b.error();
    auto r = proposeStem(input, graph, *a, *b, req["snap"].asBool(true));
    if (!r) return r.error();
    return proposalToJson(*r);
  }
  if (action == "beam") {
    std::optional<std::pair<Point, Point>> line;
    if (req.has("from")) {
      auto a = pointOf(req["from"]);
      if (!a) return a.error();
      auto b = pointOf(req["to"]);
      if (!b) return b.error();
      line = std::make_pair(*a, *b);
    }
    auto stems = idList(req["stems"]);
    if (!stems) return stems.error();
    auto r = proposeBeam(input, graph, line, *stems);
    if (!r) return r.error();
    return proposalToJson(*r);
  }
  if (action == "flag") {
    std::optional<SymbolId> stem;
    std::optional<Point> point;
    if (req.has("stem")) {
      stem = SymbolId::parse(req["stem"].asString());
      if (!stem) return makeError(ErrorCode::kInvalidArgument, "malformed stem id");
    }
    if (req.has("point")) {
      auto p = pointOf(req["point"]);
      if (!p) return p.error();
      point = *p;
    }
    auto r = proposeFlag(input, graph, stem, point, req["count"].asInt(1));
    if (!r) return r.error();
    return proposalToJson(*r);
  }
  if (action == "region") {
    // Re-recognition of a region: candidates to accept or reject.
    const JsonValue& b = req["bounds"];
    const double w = b["width"].asNumber(0), h = b["height"].asNumber(0);
    if (!(w > 0 && h > 0)) return makeError(ErrorCode::kInvalidArgument, "bounds need a positive size");
    CoordinateSpace sp = CoordinateSpace::kProcessed;
    if (req.has("space") && !parseCoordinateSpace(req["space"].asString(), sp)) {
      return makeError(ErrorCode::kInvalidArgument, "space must be \"original\" or \"processed\"");
    }
    const double x = b["x"].asNumber(), y = b["y"].asNumber();
    cv::Rect region(static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y)), static_cast<int>(std::ceil(w)),
                    static_cast<int>(std::ceil(h)));
    if (sp == CoordinateSpace::kOriginal) {
      // A region keeps covering what the user framed: the deskewed box of
      // its four mapped corners.
      double x0 = 1e18, y0 = 1e18, x1 = -1e18, y1 = -1e18;
      for (const Point p : {Point(x, y), Point(x + w, y), Point(x, y + h), Point(x + w, y + h)}) {
        const Point q = input.transform.toTarget(p);
        x0 = std::min(x0, q.x);
        y0 = std::min(y0, q.y);
        x1 = std::max(x1, q.x);
        y1 = std::max(y1, q.y);
      }
      region = cv::Rect(static_cast<int>(std::floor(x0)), static_cast<int>(std::floor(y0)),
                        static_cast<int>(std::ceil(x1 - x0)), static_cast<int>(std::ceil(y1 - y0)));
    }
    std::vector<RecognitionStage> stages;
    if (!req.has("stages")) stages = allRecognitionStages();
    for (const auto& v : req["stages"].items()) {
      RecognitionStage st{};
      if (v.asString() == "all") {
        stages = allRecognitionStages();
        break;
      }
      if (!parseRecognitionStage(v.asString(), st)) {
        return makeError(ErrorCode::kInvalidArgument, "unknown recognition stage '" + v.asString() + "'");
      }
      stages.push_back(st);
    }
    auto r = recognizeRegion(input, config, graph, region, stages, 3.0, &rejected);
    if (!r) return r.error();
    return regionRecognitionToJson(*r);
  }
  if (action == "links") {
    auto id = SymbolId::parse(req["id"].asString());
    if (!id) return makeError(ErrorCode::kInvalidArgument, "links: a symbol id is required");
    auto r = suggestLinks(input.staves, graph, *id);
    if (!r) return r.error();
    return linkSuggestionsToJson(*r);
  }
  if (action == "describe") {
    // A box drawn by the user: staff association, duplicates, derived
    // attributes, and a class suggestion (noteheads: filled/hollow from the
    // ink; clefs and rests: the recogniser run inside the box).
    MusicalSymbol sym;
    if (!parseSymbolType(req["type"].asString(), sym.type)) {
      return makeError(ErrorCode::kInvalidArgument, "unknown symbol type");
    }
    const JsonValue& b = req["bounds"];
    const double w = b["width"].asNumber(0), h = b["height"].asNumber(0);
    if (!(w > 0 && h > 0)) return makeError(ErrorCode::kInvalidArgument, "bounds need a positive size");
    CoordinateSpace sp = CoordinateSpace::kProcessed;
    if (req.has("space") && !parseCoordinateSpace(req["space"].asString(), sp)) {
      return makeError(ErrorCode::kInvalidArgument, "space must be \"original\" or \"processed\"");
    }
    placeSymbol(sym,
                BoundingBox(static_cast<int>(std::lround(b["x"].asNumber())), static_cast<int>(std::lround(b["y"].asNumber())),
                            static_cast<int>(std::lround(w)), static_cast<int>(std::lround(h))),
                sp, input.transform);
    sym.subtype = req["subtype"].asString();
    auto r = describeSymbol(input, config, graph, std::move(sym));
    if (!r) return r.error();
    return proposalToJson(*r);
  }
  return makeError(ErrorCode::kInvalidArgument, "unknown assist action '" + action + "'");
}

}  // namespace navasync::capi

// --- Step 16.5: MusicXML preview ----------------------------------------------------------

namespace navasync::capi {

namespace {

std::string jsonText(const std::string& s) {
  JsonWriter w(0);
  w.value(s);
  return w.str();
}

}  // namespace

Result<std::pair<std::vector<int>, MusicXmlOptions>> Session::previewRequest(int page,
                                                                             const std::string& request) const {
  MusicXmlOptions options;
  if (!request.empty()) {
    auto parsed = parseJson(request);
    if (!parsed) return makeError(ErrorCode::kInvalidArgument, "preview: " + parsed.error().message);
    const std::string policy = (*parsed)["policy"].asString("draft");
    if (policy == "strict") options.policy = MusicXmlPolicy::kStrict;
    else if (policy != "draft") return makeError(ErrorCode::kInvalidArgument, "preview: policy must be draft or strict");
    if (parsed->has("title")) options.title = (*parsed)["title"].asString();
    if (parsed->has("composer")) options.composer = (*parsed)["composer"].asString();
    options.part_names = (*parsed)["part_names"].asBool(true);
    options.omission_marks = (*parsed)["omission_marks"].asBool(true);
    if (!(*parsed)["color_provisional"].asBool(true)) options.provisional_color.clear();
    options.voice_colors = (*parsed)["color_voices"].asBool(false);  // step 17 editing aid
    // Blank score creation: one instrument over several staves (piano).
    if (parsed->has("staff_group")) {
      options.staff_group = (*parsed)["staff_group"].asString();
      if (options.staff_group == "none") options.staff_group.clear();
      if (!options.staff_group.empty() && options.staff_group != "brace") {
        return makeError(ErrorCode::kInvalidArgument, "preview: staff_group must be brace or none");
      }
    } else {
      // A score made only of blank grand-staff pages is a piano score.
      bool piano = !pages_.empty();
      for (const auto& d : pages_) {
        if (!d.blank() || d.blank_spec.find("\"staff_type\":\"grand_staff\"") == std::string::npos) piano = false;
      }
      if (piano) options.staff_group = "brace";
    }
    options.merge_parts = (*parsed)["merge_parts"].asBool(false);
    if (parsed->has("instrument_name")) options.instrument_name = (*parsed)["instrument_name"].asString();
    // Step 16.7: score layout (presentation only).
    if (const JsonValue& l = (*parsed)["layout"]; l.isObject()) {
      ScoreLayout layout;
      const JsonValue& mps = l["measures_per_system"];
      if (l.has("measures_per_system") && (!mps.isNumber() || mps.asNumber() != std::floor(mps.asNumber()))) {
        return makeError(ErrorCode::kInvalidArgument, "layout: measures_per_system must be an integer");
      }
      layout.measures_per_system = mps.asInt(0);
      for (const auto& b : l["breaks"].items()) layout.breaks.push_back(b.asString());
      for (const auto& [key, v] : l["system_overrides"].members()) {
        if (!v.isNumber()) return makeError(ErrorCode::kInvalidArgument, "layout: system override must be a number");
        layout.system_overrides[key] = v.asInt(0);
      }
      layout.measure_numbers = l["measure_numbers"].asBool(true);
      if (auto st = layout.validate(); !st) return st.error();
      options.layout = std::move(layout);
    } else if (parsed->has("layout") && !(*parsed)["layout"].isNull()) {
      return makeError(ErrorCode::kInvalidArgument, "layout: must be an object");
    }
  }
  std::vector<int> pages;
  if (page == -1) {
    for (int p = 0; p < static_cast<int>(pages_.size()); ++p) {
      if (pages_[static_cast<std::size_t>(p)].stages[NS_STAGE_DURATION].state == NS_STATE_COMPLETED) pages.push_back(p);
    }
    if (pages.empty()) return stateError("the preview needs the 'duration' stage on at least one page");
  } else {
    if (auto st = checkPage(page); !st) return st.error();
    if (pages_[static_cast<std::size_t>(page)].stages[NS_STAGE_DURATION].state != NS_STATE_COMPLETED) {
      return stateError("the preview needs the 'duration' stage");
    }
    pages.push_back(page);
  }
  return std::make_pair(std::move(pages), std::move(options));
}

Result<MusicXmlExport> Session::previewLocked(const std::vector<int>& pages, const MusicXmlOptions& options) const {
  // Owned per-page data; the inputs point into it (deques keep addresses stable).
  std::deque<MeasureStructure> measures;
  std::deque<MusicalContextResolutionResult> contexts;
  std::deque<std::pair<PitchInterpretation, DurationInterpretation>> durations;
  std::deque<SymbolRecognitionResult> recognitions;
  std::deque<StaffDetectionResult> staves;
  std::vector<MusicXmlPageInput> inputs;
  std::vector<std::string> skipped;
  for (int p : pages) {
    const PageData& d = pages_[static_cast<std::size_t>(p)];
    auto du = durationsLocked(p);
    if (!du) return du.error();
    auto ctx = contextLocked(p);
    if (!ctx) return ctx.error();
    measures.push_back(measuresLocked(p));
    contexts.push_back(std::move(ctx).value());
    durations.push_back(std::move(du).value());
    recognitions.push_back(effectiveRecognition(d));
    staves.push_back(effectiveStaves(d));
    inputs.push_back({static_cast<std::size_t>(p), &staves.back(), &measures.back(), &contexts.back(),
                      &durations.back().first, &durations.back().second, &recognitions.back().graph});
    // A page created in the application starts a new page, and so does the
    // page after it: blank pages keep their own page in the rendered score.
    inputs.back().starts_page = d.blank() || (p > 0 && pages_[static_cast<std::size_t>(p - 1)].blank());
  }
  auto out = exportMusicXml(inputs, options);
  if (!out) return out.error();
  if (pages.size() > 1 || pages_.size() > 1) {
    for (int p = 0; p < static_cast<int>(pages_.size()); ++p) {
      if (std::find(pages.begin(), pages.end(), p) == pages.end()) {
        out->warnings.push_back("page " + std::to_string(p + 1) + " not in the preview (duration stage not completed)");
      }
    }
  }
  return out;
}

Result<std::string> Session::previewMusicXml(int page, const std::string& request) const {
  std::lock_guard lock(mutex_);
  auto req = previewRequest(page, request);
  if (!req) return req.error();
  auto out = previewLocked(req->first, req->second);
  if (!out) return out.error();
  return std::string("{\"format\":\"navasync.preview/1\",\"status\":") + jsonString(out->status) +
         ",\"musicxml\":" + jsonText(out->musicxml) + ",\"source_map\":" + out->source_map_json +
         ",\"report\":" + out->report_json + "}";
}

Status Session::exportPreview(int page, const std::string& request, const std::string& directory) const {
  MusicXmlExport out;
  {
    std::lock_guard lock(mutex_);
    auto req = previewRequest(page, request);
    if (!req) return req.error();
    auto r = previewLocked(req->first, req->second);
    if (!r) return r.error();
    out = std::move(r).value();
  }
  const auto root = fromUtf8(directory);
  std::error_code ec;
  std::filesystem::create_directories(root, ec);
  if (ec) return makeError(ErrorCode::kIoError, "cannot create preview export directory: " + ec.message());
  for (const auto& [name, text] : {std::pair{"preview_score.musicxml", &out.musicxml},
                                   std::pair{"preview_source_map.json", &out.source_map_json},
                                   std::pair{"preview_export_report.json", &out.report_json}}) {
    std::ofstream file(root / name, std::ios::binary);
    file << *text;
    if (!file) return makeError(ErrorCode::kIoError, std::string("cannot write ") + name);
  }
  return okStatus();
}

}  // namespace navasync::capi

// --- Step 16.5.2: SVG rendering of the preview -------------------------------------------

namespace navasync::capi {

namespace {

Result<RenderOptions> renderOptionsOf(const std::string& request) {
  RenderOptions o;
  if (request.empty()) return o;
  auto parsed = parseJson(request);
  if (!parsed) return makeError(ErrorCode::kInvalidArgument, "render: " + parsed.error().message);
  const JsonValue& r = *parsed;
  auto integer = [&](const char* key, int& out) -> Status {
    if (!r.has(key)) return okStatus();
    const JsonValue& v = r[key];
    if (!v.isNumber() || v.asNumber() != std::floor(v.asNumber())) {
      return makeError(ErrorCode::kInvalidArgument, std::string("render: ") + key + " must be an integer");
    }
    out = v.asInt();
    return okStatus();
  };
  for (auto [key, field] : {std::pair{"page_width", &o.page_width}, std::pair{"page_height", &o.page_height},
                            std::pair{"scale", &o.scale}, std::pair{"margin_top", &o.margin_top},
                            std::pair{"margin_bottom", &o.margin_bottom}, std::pair{"margin_left", &o.margin_left},
                            std::pair{"margin_right", &o.margin_right}}) {
    if (auto st = integer(key, *field); !st) return st.error();
  }
  for (auto [key, field] : {std::pair{"spacing_staff", &o.spacing_staff}, std::pair{"spacing_system", &o.spacing_system}}) {
    if (r.has(key) && !r[key].isNull()) {
      int v = 0;
      if (auto st = integer(key, v); !st) return st.error();
      *field = v;
    }
  }
  if (r.has("adjust_page_height")) o.adjust_page_height = r["adjust_page_height"].asBool();
  if (r.has("font")) o.font = r["font"].asString();
  if (r.has("header")) o.header = r["header"].asString();
  if (r.has("footer")) o.footer = r["footer"].asString();
  if (auto st = o.validate(); !st) return st.error();
  return o;
}

}  // namespace

Result<std::pair<PreviewRendering, MusicXmlExport>> Session::renderScore(int page, const std::string& request) {
  auto options = renderOptionsOf(request);
  if (!options) return options.error();
  std::string resources;
  if (!request.empty()) {
    if (auto parsed = parseJson(request)) resources = (*parsed)["resource_path"].asString();
  }
  MusicXmlExport preview;
  bool fitScale = true;
  {
    std::lock_guard lock(mutex_);
    auto req = previewRequest(page, request);
    if (!req) return req.error();
    if (req->second.layout && req->second.layout->fixedBreaks()) options->breaks = "smart";
    if (auto parsed = parseJson(request); parsed && (*parsed)["layout"]["fit"].asString("scale") == "none") {
      fitScale = false;
    }
    auto out = previewLocked(req->first, req->second);
    if (!out) return out.error();
    preview = std::move(out).value();
    // Step 16.9: inserted staff lines are encoded as system breaks.
    if (!preview.inserted_system_starts.empty()) options->breaks = "smart";
    // A score made only of blank pages is laid out as created: each staff
    // line is a system and each page a page ("encoded" honours both).
    // A page whose staff lines cannot fit the paper (estimated height of a
    // system: 230 units per staff + 30, as measured with the renderer's
    // default spacing) falls back to the automatic page layout.
    {
      bool allBlank = !req->first.empty();
      bool fits = true;
      for (int p : req->first) {
        const PageData& d = pages_[static_cast<std::size_t>(p)];
        allBlank = allBlank && d.blank();
        if (!allBlank) break;
        const InsertedLayout layout = insertedLayout(d);
        int height = 0;
        for (const auto& sys : layout.systems) height += sys.staves * 230 + 30;
        if (height > options->page_height + 150) fits = false;
      }
      if (allBlank && fits &&
          (*parseJson(request.empty() ? "{}" : request))["page_breaks"].asString("encoded") == "encoded") {
        options->breaks = "encoded";
      }
    }
  }
  std::lock_guard renderLock(render_mutex_);
  if (!renderer_ || !resources.empty()) {
    auto r = makeScoreRenderer(resources);
    if (!r) return r.error();
    renderer_ = std::move(r).value();
  }
  auto rendered = navasync::renderPreview(preview, *renderer_, *options);
  if (!rendered) return rendered.error();
  // Step 16.7: a fixed layout whose systems do not fit the page width wraps.
  // Widen the layout page (width and height together, up to twice the
  // requested size: the notation is drawn smaller when fitted to the view)
  // until the requested systems are rendered; the report gives the size
  // used and always the actual systems.
  if (fitScale && !preview.requested_system_starts.empty()) {
    const int requestedWidth = options->page_width, requestedHeight = options->page_height;
    for (int attempt = 0; attempt < 4; ++attempt) {
      std::vector<int> actual;
      for (const auto& s : renderedSystems(rendered->output.pages)) {
        if (!s.measures.empty()) actual.push_back(s.measures.front());
      }
      if (layoutAchieved(preview.requested_system_starts, preview.requested_exact, actual)) break;
      const int next = options->page_width * 5 / 4;
      if (next > 2 * requestedWidth || next > 100000) break;
      options->page_width = next;
      options->page_height = std::min(60000, static_cast<int>(static_cast<long long>(requestedHeight) * next / requestedWidth));
      options->requested_page_width = requestedWidth;
      auto again = navasync::renderPreview(preview, *renderer_, *options);
      if (!again) return again.error();
      rendered = std::move(again);
    }
  }
  return std::pair{std::move(rendered).value(), std::move(preview)};
}

namespace {

std::string renderJson(const PreviewRendering& r, bool withSvg) {
  std::string out = std::string("{\"format\":\"") +
                    (withSvg ? "navasync.export_render/1" : "navasync.preview_render/1") +
                    "\",\"status\":" + jsonText(r.status) + ",\"revision\":" + jsonText(r.revision) +
                    ",\"page_count\":" + std::to_string(r.output.pages.size()) + ",\"manifest\":" + r.manifest_json +
                    ",\"map\":" + r.map_json + ",\"report\":" + r.report_json;
  if (withSvg) {
    out += ",\"svg\":[";
    for (std::size_t i = 0; i < r.output.pages.size(); ++i) {
      if (i) out += ",";
      out += jsonText(r.output.pages[i].svg);
    }
    out += "]";
  }
  return out + "}";
}

}  // namespace

Result<std::string> Session::renderPreview(int page, const std::string& request) {
  auto rendered = renderScore(page, request);
  if (!rendered) return rendered.error();
  std::lock_guard renderLock(render_mutex_);
  rendering_ = std::move(rendered->first);
  rendered_export_ = std::move(rendered->second);
  return renderJson(*rendering_, false);
}

Result<std::string> Session::renderExport(int page, const std::string& request) {
  // Step 21.5: the same render, returned with its SVG pages and not kept:
  // the editor's render (hit testing, staff slots) is left as it is.
  auto rendered = renderScore(page, request);
  if (!rendered) return rendered.error();
  return renderJson(rendered->first, true);
}

int Session::renderedPageCount() const {
  std::lock_guard renderLock(render_mutex_);
  return rendering_ ? static_cast<int>(rendering_->output.pages.size()) : -1;
}

Result<std::string> Session::renderedSvg(int page_number) const {
  std::lock_guard renderLock(render_mutex_);
  if (!rendering_) return stateError("no rendered preview: call ns_session_render_preview first");
  const auto& pages = rendering_->output.pages;
  if (page_number < 1 || page_number > static_cast<int>(pages.size())) {
    return makeError(ErrorCode::kOutOfRange, "rendered page " + std::to_string(page_number) + " out of range (1.." +
                                                 std::to_string(pages.size()) + ")");
  }
  return pages[static_cast<std::size_t>(page_number - 1)].svg;
}

Result<std::string> Session::renderedJson(int kind) const {
  std::lock_guard renderLock(render_mutex_);
  if (!rendering_) return stateError("no rendered preview: call ns_session_render_preview first");
  switch (kind) {
    case 0: return rendering_->manifest_json;
    case 1: return rendering_->map_json;
    case 2: return rendering_->report_json;
    default: return makeError(ErrorCode::kInvalidArgument, "unknown rendered JSON kind");
  }
}

Status Session::exportRenderedPreview(int page, const std::string& request, const std::string& directory) {
  if (auto r = renderPreview(page, request); !r) return r.error();
  std::vector<std::pair<std::string, std::string>> files;
  {
    std::lock_guard renderLock(render_mutex_);
    if (!rendering_ || !rendered_export_) return stateError("rendering was discarded");
    files = {{"preview_score.musicxml", rendered_export_->musicxml},
             {"preview_source_map.json", rendered_export_->source_map_json},
             {"preview_export_report.json", rendered_export_->report_json},
             {"preview_render_manifest.json", rendering_->manifest_json},
             {"preview_render_map.json", rendering_->map_json},
             {"preview_render_report.json", rendering_->report_json}};
    for (const auto& p : rendering_->output.pages) {
      char name[32];
      std::snprintf(name, sizeof name, "preview_page_%03d.svg", p.number);
      files.emplace_back(name, p.svg);
    }
  }
  const auto root = fromUtf8(directory);
  std::error_code ec;
  std::filesystem::create_directories(root, ec);
  if (ec) return makeError(ErrorCode::kIoError, "cannot create preview export directory: " + ec.message());
  for (const auto& [name, text] : files) {
    std::ofstream file(root / name, std::ios::binary);
    file << text;
    if (!file) return makeError(ErrorCode::kIoError, "cannot write " + name);
  }
  return okStatus();
}

}  // namespace navasync::capi
