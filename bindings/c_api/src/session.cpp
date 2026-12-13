#include "session.hpp"

#include <algorithm>
#include <chrono>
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
  for (int s = NS_STAGE_NOTEHEADS; s <= stage; ++s) out.push_back(static_cast<RecognitionStage>(s - NS_STAGE_NOTEHEADS));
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
  return r;
}

CorrectionSet currentCorrections(const PageData& d) {
  if (d.editor) {
    if (d.editor->history().empty() && d.carried_source) return *d.carried_source;
    return exportCorrections(*d.editor);
  }
  return d.carried.value_or(CorrectionSet{});
}

int recognitionStageOf(const PageData& d) {
  for (int s = kStageCount; s >= NS_STAGE_NOTEHEADS; --s) {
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
}

int Session::pageCount() const {
  std::lock_guard lock(mutex_);
  return static_cast<int>(pages_.size());
}

Status Session::checkPage(int page) const {
  if (!document_) return stateError("no document is open");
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
  w.field("open", document_ != nullptr);
  w.field("pdf_supported", DocumentImporter::pdfSupported());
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
  if (!document_) return stateError("no document is open");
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
  if (!document_ || page < 0 || page >= static_cast<int>(pages_.size()) || stage < 1 || stage > kStageCount) {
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
  {
    std::lock_guard lock(mutex_);
    PageData& d = pages_[static_cast<std::size_t>(page)];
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
      case NS_STAGE_IMPORT: {
        std::lock_guard docLock(documentMutex());
        if (!document_) {
          status = stateError("no document is open");
          break;
        }
        auto p = document_->loadPage(static_cast<std::size_t>(page));
        if (!p) status = prefixed("import", p.error());
        else out.page = std::move(p).value();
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
    default:
      d.recognition[static_cast<std::size_t>(stage)] = std::move(out.recognition[0]);
      carryCorrectionsLocked(d);  // the current recognition result changed
      break;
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
    first += static_cast<int>(buildMeasures(effectiveRecognition(e).graph, e.staves, e.deskew.transform,
                                            static_cast<std::size_t>(p), first, p == 0)
                                  .measures.size());
  }
  const PageData& d = pages_[static_cast<std::size_t>(page)];
  MeasureStructure ms = buildMeasures(effectiveRecognition(d).graph, d.staves, d.deskew.transform,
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
      const MusicalContextPage input{&d.staves, &ms, &rec, &d.deskew.transform};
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
  {
    std::lock_guard lock(mutex_);
    if (auto st = checkPage(page); !st) return st.error();
  }
  std::lock_guard docLock(documentMutex());
  const Document* source = thumbnails_ ? thumbnails_.get() : document_.get();
  if (!source) return stateError("no document is open");
  auto p = source->loadPage(static_cast<std::size_t>(page));
  if (!p) return p.error();
  return toRgba(p->image);
}

Status Session::exportArtifacts(int page, const std::string& directory, bool debug, bool overlays) const {
  PageResult p;
  CorrectionSet corrections;
  MusicalContextResolutionResult context;
  int firstMeasure = 1;
  {
    std::lock_guard lock(mutex_);
    if (auto st = checkPage(page); !st) return st;
    const PageData& d = pages_[static_cast<std::size_t>(page)];
    if (d.stages[NS_STAGE_STAFF_REMOVAL].state != NS_STATE_COMPLETED) {
      return stateError("export needs the staff removal stage to be completed");
    }
    p = assemble(d);  // recognition results include the manual corrections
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
                                    context.contexts.empty() ? nullptr : &context);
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
      snapshots.push_back(assemble(pages_[i]));
      snapshots.back().measures = measuresLocked(static_cast<int>(i));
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
                                      page.measures.first_logical_index, &local);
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
  if (!document_) return stateError("no document is open");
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
  if (!document_) return stateError("no document is open");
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
  if (!document_) return stateError("no document is open");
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
  if (!document_) return stateError("no document is open");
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
  if (!document_) return stateError("no document is open");
  auto e = editorLocked(page);
  if (!e) return e.error();
  auto r = (*e)->undo();
  if (r) NAVASYNC_LOG(kInfo, "correction", "page " << page + 1 << ": undo " << *r);
  return r;
}

Result<std::string> Session::redo(int page) {
  if (run_active_) return stateError("busy: a recognition run is in progress");
  std::lock_guard lock(mutex_);
  if (!document_) return stateError("no document is open");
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
    if (!document_) return stateError("no document is open");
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
