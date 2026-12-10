#include "navasync/recognition/symbol_recognition.hpp"

#include <algorithm>
#include <chrono>

#include "navasync/common/logging.hpp"

namespace navasync {

// --- stages -------------------------------------------------------------------

std::string_view toString(RecognitionStage stage) noexcept {
  switch (stage) {
    case RecognitionStage::kNoteheads: return "noteheads";
  }
  return "unknown";
}

bool parseRecognitionStage(std::string_view name, RecognitionStage& stage) {
  for (RecognitionStage s : allRecognitionStages()) {
    if (toString(s) == name) {
      stage = s;
      return true;
    }
  }
  return false;
}

std::vector<RecognitionStage> allRecognitionStages() { return {RecognitionStage::kNoteheads}; }

// --- configuration --------------------------------------------------------------

Status RecognitionConfig::validate() const {
  if (auto st = notehead.validate(); !st) return st;
  return okStatus();
}

bool RecognitionConfig::stageEnabled(RecognitionStage stage) const {
  if (!enabled) return false;
  switch (stage) {
    case RecognitionStage::kNoteheads: return noteheads;
  }
  return false;
}

void RecognitionConfig::enableOnly(const std::vector<RecognitionStage>& stages) {
  noteheads = false;
  for (RecognitionStage s : stages) {
    switch (s) {
      case RecognitionStage::kNoteheads: noteheads = true; break;
    }
  }
}

namespace {

struct Parameter {
  const char* name;
  double* (*number)(RecognitionConfig&);
  bool* (*flag)(RecognitionConfig&);
};

#define NAVASYNC_NUM(key, member) \
  Parameter { key, [](RecognitionConfig& c) -> double* { return &c.member; }, nullptr }
#define NAVASYNC_FLAG(key, member) \
  Parameter { key, nullptr, [](RecognitionConfig& c) -> bool* { return &c.member; } }

const std::vector<Parameter>& parameters() {
  static const std::vector<Parameter> table{
      NAVASYNC_NUM("notehead.opening_size", notehead.opening_size),
      NAVASYNC_NUM("notehead.min_width", notehead.min_width),
      NAVASYNC_NUM("notehead.max_width", notehead.max_width),
      NAVASYNC_NUM("notehead.min_height", notehead.min_height),
      NAVASYNC_NUM("notehead.max_height", notehead.max_height),
      NAVASYNC_NUM("notehead.min_aspect", notehead.min_aspect),
      NAVASYNC_NUM("notehead.max_aspect", notehead.max_aspect),
      NAVASYNC_NUM("notehead.max_single_width", notehead.max_single_width),
      NAVASYNC_NUM("notehead.max_single_height", notehead.max_single_height),
      NAVASYNC_NUM("notehead.min_hole_area", notehead.min_hole_area),
      NAVASYNC_NUM("notehead.max_hole_area", notehead.max_hole_area),
      NAVASYNC_NUM("notehead.ring_closing", notehead.ring_closing),
      NAVASYNC_NUM("notehead.max_side_coverage", notehead.max_side_coverage),
      NAVASYNC_NUM("notehead.text_gap", notehead.text_gap),
      NAVASYNC_NUM("notehead.min_ellipse_fit", notehead.min_ellipse_fit),
      NAVASYNC_NUM("notehead.min_solidity", notehead.min_solidity),
      NAVASYNC_NUM("notehead.max_bbox_fill", notehead.max_bbox_fill),
      NAVASYNC_NUM("notehead.filled_max_hole", notehead.filled_max_hole),
      NAVASYNC_NUM("notehead.hollow_min_hole", notehead.hollow_min_hole),
      NAVASYNC_NUM("notehead.stem_evidence_length", notehead.stem_evidence_length),
      NAVASYNC_NUM("notehead.whole_min_aspect", notehead.whole_min_aspect),
      NAVASYNC_NUM("notehead.min_hole_fit", notehead.min_hole_fit),
      NAVASYNC_NUM("notehead.max_hole_offset", notehead.max_hole_offset),
      NAVASYNC_NUM("notehead.split_min_coverage", notehead.split_min_coverage),
      NAVASYNC_NUM("notehead.max_cluster_contact", notehead.max_cluster_contact),
      NAVASYNC_NUM("notehead.max_staff_distance", notehead.max_staff_distance),
      NAVASYNC_NUM("notehead.size_tolerance", notehead.size_tolerance),
      NAVASYNC_NUM("notehead.min_confidence", notehead.min_confidence),
      NAVASYNC_NUM("notehead.ambiguity_margin", notehead.ambiguity_margin),
      NAVASYNC_NUM("notehead.duplicate_iou", notehead.duplicate_iou),
      NAVASYNC_FLAG("notehead.keep_rejected", notehead.keep_rejected),
      NAVASYNC_FLAG("notehead.trim_line_contacts", notehead.trim_line_contacts),
      NAVASYNC_FLAG("notehead.require_stem_for_filled", notehead.require_stem_for_filled),
  };
  return table;
}

#undef NAVASYNC_NUM
#undef NAVASYNC_FLAG

}  // namespace

Status setRecognitionParameter(RecognitionConfig& config, std::string_view name, double value) {
  for (const Parameter& p : parameters()) {
    if (name != p.name) continue;
    if (p.number) {
      *p.number(config) = value;
    } else {
      if (value != 0.0 && value != 1.0) {
        return makeError(ErrorCode::kInvalidArgument, std::string(name) + " is a flag: use 0 or 1");
      }
      *p.flag(config) = value != 0.0;
    }
    return okStatus();
  }
  return makeError(ErrorCode::kInvalidArgument, "unknown recognition parameter '" + std::string(name) + "'");
}

std::vector<std::string> recognitionParameterNames() {
  std::vector<std::string> names;
  for (const Parameter& p : parameters()) names.emplace_back(p.name);
  return names;
}

// --- recogniser ---------------------------------------------------------------------

SymbolRecognizer::SymbolRecognizer(RecognitionConfig config) : config_(std::move(config)) {}

namespace {

MusicalSymbol toSymbol(const Notehead& h) {
  MusicalSymbol s;
  s.id = h.id;
  s.type = SymbolType::kNotehead;
  s.subtype = std::string(toString(h.type));
  s.page_index = h.page_index;
  s.staff_index = h.staff_index;
  s.bounds = h.bounds;
  s.center = h.center;
  s.confidence = h.confidence;
  s.status = h.status;
  s.alternatives = h.alternatives;
  s.attributes = {{"staff_step", h.staff_step},
                  {"hole_ratio", h.hole_ratio},
                  {"stem_evidence", h.stem_evidence ? 1.0 : 0.0},
                  {"from_cluster", h.from_cluster ? 1.0 : 0.0}};
  return s;
}

void buildGraph(SymbolRecognitionResult& r, const RecognitionInput& input) {
  r.graph = SymbolGraph();
  for (const auto& h : r.noteheads.noteheads) r.graph.add(toSymbol(h));
  r.graph.mapToOriginal(input.transform);
}

template <typename F>
auto timed(SymbolRecognitionResult& r, RecognitionStage stage, F&& f) {
  const auto start = std::chrono::steady_clock::now();
  auto out = f();
  r.timings.push_back(
      {std::string(toString(stage)),
       std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count()});
  r.stages_run.push_back(stage);
  return out;
}

void collectWarnings(SymbolRecognitionResult& r, RecognitionStage stage, const std::vector<std::string>& warnings) {
  for (const auto& w : warnings) r.warnings.push_back(std::string(toString(stage)) + ": " + w);
}

}  // namespace

Result<SymbolRecognitionResult> SymbolRecognizer::recognize(const RecognitionInput& input) const {
  if (auto st = config_.validate(); !st) return st.error();
  if (auto st = input.validate(); !st) return st.error();
  const auto start = std::chrono::steady_clock::now();
  SymbolRecognitionResult r;
  r.page_index = input.page_index;
  r.interline = input.staves.global_interline;
  if (!config_.enabled) return r;
  r.performed = true;
  auto prefix = [](RecognitionStage stage, const Error& e) {
    Error err = e;
    err.message = std::string(toString(stage)) + ": " + err.message;
    return err;
  };

  if (config_.stageEnabled(RecognitionStage::kNoteheads)) {
    auto nh = timed(r, RecognitionStage::kNoteheads, [&] { return NoteheadDetector(config_.notehead).detect(input); });
    if (!nh) return prefix(RecognitionStage::kNoteheads, nh.error());
    r.noteheads = std::move(nh).value();
    collectWarnings(r, RecognitionStage::kNoteheads, r.noteheads.warnings);
  }

  buildGraph(r, input);
  r.elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  NAVASYNC_LOG(kInfo, "recognition", "page " << r.page_index << ": " << r.graph.symbols().size() << " symbols, "
                                             << r.graph.relationships().size() << " relationships, " << r.elapsed_ms
                                             << " ms");
  return r;
}

}  // namespace navasync
