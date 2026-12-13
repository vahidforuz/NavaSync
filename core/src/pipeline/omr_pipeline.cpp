#include <algorithm>
#include "navasync/pipeline/omr_pipeline.hpp"

#include <chrono>

#include "navasync/common/logging.hpp"

namespace navasync {

Status PipelineConfig::validate() const {
  if (auto st = import.validate(); !st) return st;
  if (auto st = preprocessing.validate(); !st) return st;
  if (auto st = deskew.validate(); !st) return st;
  if (auto st = staff_detection.validate(); !st) return st;
  if (auto st = staff_removal.validate(); !st) return st;
  if (auto st = recognition.validate(); !st) return st;
  if (auto st = pitch.validate(); !st) return st;
  if (auto st = duration.validate(); !st) return st;
  return okStatus();
}

OmrPipeline::OmrPipeline(PipelineConfig config) : config_(std::move(config)) {}

Result<PageResult> OmrPipeline::processPage(const Page& page) const {
  if (auto st = config_.validate(); !st) return st.error();
  if (page.image.empty()) return makeError(ErrorCode::kInvalidArgument, "pipeline: page has no image");
  const auto start = std::chrono::steady_clock::now();

  PageResult out;
  out.page_index = page.metadata.index;
  out.page = page.metadata;
  out.original = page.image.clone();
  auto prefix = [](const std::string& stage, const Error& e) {
    Error err = e;
    err.message = stage + ": " + err.message;
    return err;
  };

  auto pre = Preprocessor(config_.preprocessing).run(out.original);
  if (!pre) return prefix("preprocessing", pre.error());
  out.preprocessing = std::move(pre).value();
  for (const auto& w : out.preprocessing.warnings) out.warnings.push_back("preprocessing: " + w);

  const cv::Mat color = out.original.channels() == 3 ? out.original : cv::Mat();
  if (config_.deskew_enabled && !out.preprocessing.blank_page) {
    auto desk = Deskewer(config_.deskew).run(out.preprocessing.binary, out.preprocessing.gray, color);
    if (!desk) return prefix("deskew", desk.error());
    out.deskew = std::move(desk).value();
    for (const auto& w : out.deskew.warnings) out.warnings.push_back("deskew: " + w);
  } else {
    out.deskew.transform = CoordinateTransform::identity(out.preprocessing.binary.size());
    out.deskew.binary = out.preprocessing.binary.clone();
    out.deskew.gray = out.preprocessing.gray.clone();
    if (!color.empty()) out.deskew.color = color.clone();
    out.deskew.reliable = config_.deskew_enabled ? false : true;
    if (!config_.deskew_enabled) out.deskew.warnings.push_back("deskewing disabled");
  }

  auto staves = StaffDetector(config_.staff_detection).detect(out.deskew.binary);
  if (!staves) return prefix("staff detection", staves.error());
  out.staves = std::move(staves).value();
  for (const auto& w : out.staves.warnings) out.warnings.push_back("staff detection: " + w);

  auto removal = StaffRemover(config_.staff_removal).remove(out.deskew.binary, out.staves);
  if (!removal) return prefix("staff removal", removal.error());
  out.removal = std::move(removal).value();
  for (const auto& w : out.removal.warnings) out.warnings.push_back("staff removal: " + w);

  if (config_.recognition.enabled) {
    auto symbols = SymbolRecognizer(config_.recognition).recognize(recognitionInput(out));
    if (!symbols) return prefix("recognition", symbols.error());
    out.recognition = std::move(symbols).value();
    for (const auto& w : out.recognition.warnings) out.warnings.push_back("recognition: " + w);
  }
  out.recognition.page_index = out.page_index;
  if (out.recognition.performed && config_.recognition.barlines) {
    if (auto context = recalculateMusicalContext(out); !context) return prefix("musical context", context.error());
    if (config_.pitch_enabled) {
      if (auto st = interpretPagePitches(out, config_.pitch); !st) return prefix("pitch", st.error());
      if (config_.duration_enabled) {
        if (auto st = interpretPageDurations(out, config_.duration); !st) return prefix("duration", st.error());
        for (const auto& w : out.duration.warnings) out.warnings.push_back("duration: " + w);
      }
    }
  }

  out.elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  NAVASYNC_LOG(kInfo, "pipeline", "page " << out.page_index << ": " << out.staves.staves.size() << " staves, "
                                          << out.warnings.size() << " warning(s), " << out.elapsed_ms << " ms");
  return out;
}

RecognitionInput recognitionInput(const PageResult& page) {
  RecognitionInput in;
  in.page_index = page.page_index;
  in.binary = page.deskew.binary;
  in.staff_removed = page.removal.staff_removed.empty() ? page.deskew.binary : page.removal.staff_removed;
  in.staff_mask = page.removal.staff_mask;
  in.staves = page.staves;
  in.transform = page.deskew.transform;
  return in;
}

Result<std::vector<PageResult>> OmrPipeline::processDocument(const Document& document,
                                                             const std::vector<std::size_t>& pages) const {
  std::vector<std::size_t> indexes = pages;
  if (indexes.empty()) {
    for (std::size_t i = 0; i < document.pageCount(); ++i) indexes.push_back(i);
  }
  std::vector<PageResult> results;
  results.reserve(indexes.size());
  for (std::size_t index : indexes) {
    auto page = document.loadPage(index);
    if (!page) return page.error();
    auto r = processPage(*page);
    if (!r) {
      Error e = r.error();
      e.message = "page " + std::to_string(index + 1) + ": " + e.message;
      return e;
    }
    results.push_back(std::move(r).value());
  }
  if (auto context = recalculateMusicalContexts(results); !context) return context.error();
  // Contexts now continue across pages: interpret again with them.
  if (config_.pitch_enabled && config_.recognition.barlines) {
    for (auto& r : results) {
      if (!r.recognition.performed) continue;
      if (auto st = interpretPagePitches(r, config_.pitch); !st) return st.error();
      if (config_.duration_enabled) {
        if (auto st = interpretPageDurations(r, config_.duration); !st) return st.error();
      }
    }
  }
  return results;
}

Status recalculateMusicalContexts(std::vector<PageResult>& pages, int first_measure_index) {
  if (first_measure_index < 1) return makeError(ErrorCode::kInvalidArgument, "context: first measure index must be positive");
  int next = first_measure_index;
  std::vector<MusicalContextPage> inputs;
  for (auto& page : pages) {
    page.musical_context = {};
    if (!page.recognition.performed) continue;
    page.measures = buildMeasures(page.recognition.graph, page.staves, page.deskew.transform,
                                  page.page_index, next, next == 1);
    next += static_cast<int>(page.measures.measures.size());
    inputs.push_back({&page.staves, &page.measures, &page.recognition});
  }
  auto result = MusicalContextResolver().resolve(inputs);
  if (!result) return result.error();
  for (auto& page : pages) {
    page.musical_context.warnings = result->warnings;
    for (const auto& c : result->contexts) if (c.page_index == page.page_index) page.musical_context.contexts.push_back(c);
    for (const auto& ch : result->changes) {
      if (ch.occurrence_id.rfind("P" + std::to_string(page.page_index + 1) + ":", 0) == 0)
        page.musical_context.changes.push_back(ch);
    }
    page.musical_context.rebuildIndex();
  }
  return okStatus();
}

Status recalculateMusicalContext(PageResult& page, int first_measure_index) {
  if (first_measure_index < 1) return makeError(ErrorCode::kInvalidArgument, "context: first measure index must be positive");
  page.musical_context = {};
  if (!page.recognition.performed) return okStatus();
  page.measures = buildMeasures(page.recognition.graph, page.staves, page.deskew.transform,
                                page.page_index, first_measure_index, first_measure_index == 1);
  auto result = MusicalContextResolver().resolve({{&page.staves, &page.measures, &page.recognition}});
  if (!result) return result.error();
  page.musical_context = std::move(result).value();
  return okStatus();
}

Status interpretPagePitches(PageResult& page, const PitchInterpretationConfig& config) {
  page.pitch = {};
  page.pitch.page_index = page.page_index;
  if (!page.recognition.performed) return okStatus();
  PitchInterpretationConfig cfg = config;
  const auto& run = page.recognition.stages_run;
  cfg.ledger_evidence_expected = std::find(run.begin(), run.end(), RecognitionStage::kLedgerLines) != run.end();
  auto r = interpretPitches(page.recognition.graph, page.staves, page.deskew.transform, page.page_index, page.measures,
                            &page.musical_context, cfg);
  if (!r) return r.error();
  page.pitch = std::move(r).value();
  return okStatus();
}

Status interpretPageDurations(PageResult& page, const DurationInterpretationConfig& config) {
  page.duration = {};
  page.duration.page_index = page.page_index;
  for (auto& n : page.pitch.notes) n.duration.reset();
  if (!page.recognition.performed) return okStatus();
  auto r = interpretDurations(page.recognition.graph, page.staves, page.page_index, page.measures,
                              &page.musical_context, page.pitch, config);
  if (!r) return r.error();
  page.duration = std::move(r).value();
  return okStatus();
}

Result<std::vector<PageResult>> OmrPipeline::processFile(const std::filesystem::path& path,
                                                         const std::vector<std::size_t>& pages) const {
  auto doc = DocumentImporter(config_.import).open(path);
  if (!doc) return doc.error();
  return processDocument(*doc, pages);
}

}  // namespace navasync
