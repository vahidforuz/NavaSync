#include "navasync/recognition/symbol_recognition.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>

#include "navasync/common/logging.hpp"

namespace navasync {

// --- stages -------------------------------------------------------------------

std::string_view toString(RecognitionStage stage) noexcept {
  switch (stage) {
    case RecognitionStage::kNoteheads: return "noteheads";
    case RecognitionStage::kStems: return "stems";
    case RecognitionStage::kBeamsFlags: return "beams_flags";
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

std::vector<RecognitionStage> allRecognitionStages() {
  return {RecognitionStage::kNoteheads, RecognitionStage::kStems, RecognitionStage::kBeamsFlags};
}

// --- configuration --------------------------------------------------------------

Status RecognitionConfig::validate() const {
  if (auto st = notehead.validate(); !st) return st;
  if (auto st = stem.validate(); !st) return st;
  if (auto st = beam.validate(); !st) return st;
  return okStatus();
}

bool RecognitionConfig::stageEnabled(RecognitionStage stage) const {
  if (!enabled) return false;
  switch (stage) {
    case RecognitionStage::kNoteheads: return noteheads;
    case RecognitionStage::kStems: return stems && noteheads;
    case RecognitionStage::kBeamsFlags: return beams_flags && stems && noteheads;
  }
  return false;
}

void RecognitionConfig::enableOnly(const std::vector<RecognitionStage>& stages) {
  noteheads = stems = beams_flags = false;
  for (RecognitionStage s : stages) {
    switch (s) {
      case RecognitionStage::kNoteheads: noteheads = true; break;
      case RecognitionStage::kStems: stems = noteheads = true; break;
      case RecognitionStage::kBeamsFlags: beams_flags = stems = noteheads = true; break;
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
      NAVASYNC_NUM("stem.max_width", stem.max_width),
      NAVASYNC_NUM("stem.min_segment", stem.min_segment),
      NAVASYNC_NUM("stem.min_length", stem.min_length),
      NAVASYNC_NUM("stem.max_length", stem.max_length),
      NAVASYNC_NUM("stem.max_gap", stem.max_gap),
      NAVASYNC_NUM("stem.max_slant", stem.max_slant),
      NAVASYNC_NUM("stem.head_contact", stem.head_contact),
      NAVASYNC_NUM("stem.head_end_distance", stem.head_end_distance),
      NAVASYNC_NUM("stem.barline_tolerance", stem.barline_tolerance),
      NAVASYNC_NUM("stem.width_tolerance", stem.width_tolerance),
      NAVASYNC_NUM("stem.min_confidence", stem.min_confidence),
      NAVASYNC_FLAG("stem.retype_stemmed_hollow_heads", stem.retype_stemmed_hollow_heads),
      NAVASYNC_FLAG("stem.keep_rejected", stem.keep_rejected),
      NAVASYNC_NUM("beam.min_beam_thickness", beam.min_beam_thickness),
      NAVASYNC_NUM("beam.max_beam_thickness", beam.max_beam_thickness),
      NAVASYNC_NUM("beam.min_beam_length", beam.min_beam_length),
      NAVASYNC_NUM("beam.max_hook_length", beam.max_hook_length),
      NAVASYNC_NUM("beam.max_beam_slope", beam.max_beam_slope),
      NAVASYNC_NUM("beam.max_thickness_variation", beam.max_thickness_variation),
      NAVASYNC_NUM("beam.stem_tolerance", beam.stem_tolerance),
      NAVASYNC_NUM("beam.max_beam_depth", beam.max_beam_depth),
      NAVASYNC_NUM("beam.max_beam_gap", beam.max_beam_gap),
      NAVASYNC_NUM("beam.flag_reach", beam.flag_reach),
      NAVASYNC_NUM("beam.max_flag_extent", beam.max_flag_extent),
      NAVASYNC_NUM("beam.flag_start", beam.flag_start),
      NAVASYNC_NUM("beam.min_flag_width", beam.min_flag_width),
      NAVASYNC_NUM("beam.min_confidence", beam.min_confidence),
      NAVASYNC_FLAG("beam.keep_rejected", beam.keep_rejected),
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

MusicalSymbol toSymbol(const Stem& st) {
  MusicalSymbol s;
  s.id = st.id;
  s.type = SymbolType::kStem;
  s.subtype = std::string(toString(st.direction));
  s.page_index = st.page_index;
  s.staff_index = st.staff_index;
  s.bounds = st.bounds;
  s.center = st.center;
  s.confidence = st.confidence;
  s.status = st.status;
  s.attributes = {{"length_interlines", st.length},
                  {"width_px", st.width},
                  {"slant", st.slant},
                  {"head_end_x", st.head_end.x},
                  {"head_end_y", st.head_end.y},
                  {"free_end_x", st.free_end.x},
                  {"free_end_y", st.free_end.y},
                  {"gaps", static_cast<double>(st.gaps)},
                  {"noteheads", static_cast<double>(st.noteheads.size())}};
  return s;
}

std::string flagSubtype(int count) {
  switch (count) {
    case 1: return "single";
    case 2: return "double";
    case 3: return "triple";
    case 4: return "quadruple";
    default: return "unknown";
  }
}

MusicalSymbol toSymbol(const Beam& b) {
  MusicalSymbol s;
  s.id = b.id;
  s.type = SymbolType::kBeam;
  s.subtype = b.partial ? "partial" : "full";
  s.page_index = b.page_index;
  s.staff_index = b.staff_index;
  s.bounds = b.bounds;
  s.center = b.center;
  s.confidence = b.confidence;
  s.status = b.status;
  s.attributes = {{"level", static_cast<double>(b.level)},
                  {"group", static_cast<double>(b.group)},
                  {"slope", b.slope},
                  {"thickness_px", b.thickness},
                  {"left_x", b.left.x},
                  {"left_y", b.left.y},
                  {"right_x", b.right.x},
                  {"right_y", b.right.y},
                  {"stems", static_cast<double>(b.stems.size())}};
  return s;
}

MusicalSymbol toSymbol(const Flag& f) {
  MusicalSymbol s;
  s.id = f.id;
  s.type = SymbolType::kFlag;
  s.subtype = flagSubtype(f.count);
  s.page_index = f.page_index;
  s.staff_index = f.staff_index;
  s.bounds = f.bounds;
  s.center = f.center;
  s.confidence = f.confidence;
  s.status = f.status;
  for (const auto& a : f.alternatives) {
    s.alternatives.push_back({flagSubtype(std::atoi(a.label.c_str())), a.confidence});
  }
  s.attributes = {{"count", static_cast<double>(f.count)},
                  {"stem_up", f.direction == StemDirection::kUp ? 1.0 : 0.0}};
  return s;
}

void buildGraph(SymbolRecognitionResult& r, const RecognitionInput& input) {
  r.graph = SymbolGraph();
  for (const auto& h : r.noteheads.noteheads) r.graph.add(toSymbol(h));
  for (const auto& st : r.stems.stems) r.graph.add(toSymbol(st));
  for (const auto& a : r.stems.associations) {
    r.graph.relate({a.notehead, a.stem, RelationshipKind::kNoteheadStem, a.confidence, a.ambiguous});
  }
  for (const auto& b : r.beams_flags.beams) r.graph.add(toSymbol(b));
  for (const auto& f : r.beams_flags.flags) r.graph.add(toSymbol(f));
  for (const auto& a : r.beams_flags.beam_stems) {
    r.graph.relate({a.beam, a.stem, RelationshipKind::kBeamStem, a.confidence, a.ambiguous});
  }
  for (const auto& a : r.beams_flags.flag_stems) {
    r.graph.relate({a.flag, a.stem, RelationshipKind::kFlagStem, a.confidence, false});
  }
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

  if (config_.stageEnabled(RecognitionStage::kStems)) {
    auto st = timed(r, RecognitionStage::kStems, [&] { return StemDetector(config_.stem).detect(input, r.noteheads); });
    if (!st) return prefix(RecognitionStage::kStems, st.error());
    r.stems = std::move(st).value();
    if (config_.stem.retype_stemmed_hollow_heads) r.noteheads_retyped = applyStemEvidence(r.noteheads, r.stems);
    collectWarnings(r, RecognitionStage::kStems, r.stems.warnings);
  }

  if (config_.stageEnabled(RecognitionStage::kBeamsFlags)) {
    auto bf = timed(r, RecognitionStage::kBeamsFlags,
                    [&] { return BeamFlagDetector(config_.beam).detect(input, r.noteheads, r.stems); });
    if (!bf) return prefix(RecognitionStage::kBeamsFlags, bf.error());
    r.beams_flags = std::move(bf).value();
    collectWarnings(r, RecognitionStage::kBeamsFlags, r.beams_flags.warnings);
  }

  buildGraph(r, input);
  r.elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  NAVASYNC_LOG(kInfo, "recognition", "page " << r.page_index << ": " << r.graph.symbols().size() << " symbols, "
                                             << r.graph.relationships().size() << " relationships, " << r.elapsed_ms
                                             << " ms");
  return r;
}

}  // namespace navasync
