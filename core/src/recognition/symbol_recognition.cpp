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
    case RecognitionStage::kClefs: return "clefs";
    case RecognitionStage::kRests: return "rests";
    case RecognitionStage::kAccidentals: return "accidentals";
    case RecognitionStage::kBarlines: return "barlines";
    case RecognitionStage::kLedgerLines: return "ledger_lines";
    case RecognitionStage::kAugmentationDots: return "augmentation_dots";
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
  return {RecognitionStage::kNoteheads, RecognitionStage::kStems, RecognitionStage::kBeamsFlags,
          RecognitionStage::kClefs, RecognitionStage::kRests, RecognitionStage::kAccidentals,
          RecognitionStage::kBarlines, RecognitionStage::kLedgerLines, RecognitionStage::kAugmentationDots};
}

// --- configuration --------------------------------------------------------------

Status RecognitionConfig::validate() const {
  if (auto st = notehead.validate(); !st) return st;
  if (auto st = stem.validate(); !st) return st;
  if (auto st = beam.validate(); !st) return st;
  if (auto st = clef.validate(); !st) return st;
  if (auto st = rest.validate(); !st) return st;
  if (auto st = accidental.validate(); !st) return st;
  if (auto st = barline.validate(); !st) return st;
  if (auto st = key_signature.validate(); !st) return st;
  if (auto st = time_signature.validate(); !st) return st;
  if (auto st = ledger.validate(); !st) return st;
  if (auto st = dot.validate(); !st) return st;
  return okStatus();
}

bool RecognitionConfig::stageEnabled(RecognitionStage stage) const {
  if (!enabled) return false;
  switch (stage) {
    case RecognitionStage::kNoteheads: return noteheads;
    case RecognitionStage::kStems: return stems && noteheads;
    case RecognitionStage::kBeamsFlags: return beams_flags && stems && noteheads;
    case RecognitionStage::kClefs: return clefs;
    case RecognitionStage::kRests: return rests;
    case RecognitionStage::kAccidentals: return accidentals;
    case RecognitionStage::kBarlines: return barlines;
    case RecognitionStage::kLedgerLines: return ledger_lines && noteheads;
    case RecognitionStage::kAugmentationDots: return augmentation_dots && noteheads;
  }
  return false;
}

void RecognitionConfig::enableOnly(const std::vector<RecognitionStage>& stages) {
  noteheads = stems = beams_flags = clefs = rests = accidentals = barlines = ledger_lines = augmentation_dots = false;
  for (RecognitionStage s : stages) {
    switch (s) {
      case RecognitionStage::kNoteheads: noteheads = true; break;
      case RecognitionStage::kStems: stems = noteheads = true; break;
      case RecognitionStage::kBeamsFlags: beams_flags = stems = noteheads = true; break;
      case RecognitionStage::kClefs: clefs = true; break;
      case RecognitionStage::kRests: rests = true; break;
      case RecognitionStage::kAccidentals: accidentals = stems = noteheads = true; break;
      case RecognitionStage::kBarlines: barlines = stems = noteheads = true; break;
      case RecognitionStage::kLedgerLines: ledger_lines = stems = noteheads = true; break;
      case RecognitionStage::kAugmentationDots: augmentation_dots = noteheads = true; break;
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
      NAVASYNC_NUM("clef.min_part_height", clef.min_part_height),
      NAVASYNC_NUM("clef.group_gap", clef.group_gap),
      NAVASYNC_NUM("clef.dot_reach", clef.dot_reach),
      NAVASYNC_NUM("clef.min_confidence", clef.min_confidence),
      NAVASYNC_NUM("clef.ambiguity_margin", clef.ambiguity_margin),
      NAVASYNC_NUM("clef.max_line_offset", clef.max_line_offset),
      NAVASYNC_FLAG("clef.keep_rejected", clef.keep_rejected),
      NAVASYNC_NUM("rest.rect_min_width", rest.rect_min_width),
      NAVASYNC_NUM("rest.rect_max_width", rest.rect_max_width),
      NAVASYNC_NUM("rest.rect_min_height", rest.rect_min_height),
      NAVASYNC_NUM("rest.rect_max_height", rest.rect_max_height),
      NAVASYNC_NUM("rest.rect_min_fill", rest.rect_min_fill),
      NAVASYNC_NUM("rest.max_line_contact", rest.max_line_contact),
      NAVASYNC_NUM("rest.min_height", rest.min_height),
      NAVASYNC_NUM("rest.max_height", rest.max_height),
      NAVASYNC_NUM("rest.min_width", rest.min_width),
      NAVASYNC_NUM("rest.max_width", rest.max_width),
      NAVASYNC_NUM("rest.zigzag_amplitude", rest.zigzag_amplitude),
      NAVASYNC_NUM("rest.max_staff_distance", rest.max_staff_distance),
      NAVASYNC_NUM("rest.min_confidence", rest.min_confidence),
      NAVASYNC_NUM("rest.ambiguity_margin", rest.ambiguity_margin),
      NAVASYNC_FLAG("rest.keep_rejected", rest.keep_rejected),
      NAVASYNC_NUM("accidental.min_height", accidental.min_height),
      NAVASYNC_NUM("accidental.max_height", accidental.max_height),
      NAVASYNC_NUM("accidental.min_width", accidental.min_width),
      NAVASYNC_NUM("accidental.max_width", accidental.max_width),
      NAVASYNC_NUM("accidental.max_staff_distance", accidental.max_staff_distance),
      NAVASYNC_NUM("accidental.min_confidence", accidental.min_confidence),
      NAVASYNC_NUM("accidental.ambiguity_margin", accidental.ambiguity_margin),
      NAVASYNC_NUM("accidental.template_weight", accidental.template_weight),
      NAVASYNC_NUM("accidental.max_association_gap", accidental.max_association_gap),
      NAVASYNC_NUM("accidental.max_association_dy", accidental.max_association_dy),
      NAVASYNC_NUM("accidental.association_ambiguity", accidental.association_ambiguity),
      NAVASYNC_NUM("accidental.key_signature_reach", accidental.key_signature_reach),
      NAVASYNC_NUM("accidental.key_signature_spacing", accidental.key_signature_spacing),
      NAVASYNC_FLAG("accidental.detect_parentheses", accidental.detect_parentheses),
      NAVASYNC_FLAG("accidental.keep_rejected", accidental.keep_rejected),
      NAVASYNC_NUM("barline.min_coverage", barline.min_coverage),
      NAVASYNC_NUM("barline.end_tolerance", barline.end_tolerance),
      NAVASYNC_NUM("barline.max_gap", barline.max_gap),
      NAVASYNC_NUM("barline.max_line_width", barline.max_line_width),
      NAVASYNC_NUM("barline.group_gap", barline.group_gap),
      NAVASYNC_NUM("barline.heavy_ratio", barline.heavy_ratio),
      NAVASYNC_NUM("barline.min_heavy_width", barline.min_heavy_width),
      NAVASYNC_NUM("barline.dot_min_size", barline.dot_min_size),
      NAVASYNC_NUM("barline.dot_max_size", barline.dot_max_size),
      NAVASYNC_NUM("barline.dot_max_distance", barline.dot_max_distance),
      NAVASYNC_NUM("barline.dot_step_tolerance", barline.dot_step_tolerance),
      NAVASYNC_NUM("barline.side_margin", barline.side_margin),
      NAVASYNC_NUM("barline.min_confidence", barline.min_confidence),
      NAVASYNC_NUM("barline.ambiguity_margin", barline.ambiguity_margin),
      NAVASYNC_FLAG("barline.resolve_stem_conflicts", barline.resolve_stem_conflicts),
      NAVASYNC_FLAG("barline.keep_rejected", barline.keep_rejected),
      NAVASYNC_NUM("ledger.max_thickness", ledger.max_thickness),
      NAVASYNC_NUM("ledger.thickness_factor", ledger.thickness_factor),
      NAVASYNC_NUM("ledger.min_length", ledger.min_length),
      NAVASYNC_NUM("ledger.max_length", ledger.max_length),
      NAVASYNC_NUM("ledger.min_segment", ledger.min_segment),
      NAVASYNC_NUM("ledger.merge_gap", ledger.merge_gap),
      NAVASYNC_NUM("ledger.max_slope", ledger.max_slope),
      NAVASYNC_NUM("ledger.position_tolerance", ledger.position_tolerance),
      NAVASYNC_NUM("ledger.max_overhang", ledger.max_overhang),
      NAVASYNC_NUM("ledger.min_head_overlap", ledger.min_head_overlap),
      NAVASYNC_NUM("ledger.assignment_margin", ledger.assignment_margin),
      NAVASYNC_NUM("ledger.max_staff_distance", ledger.max_staff_distance),
      NAVASYNC_NUM("ledger.min_confidence", ledger.min_confidence),
      NAVASYNC_FLAG("ledger.keep_unassociated_with_blob", ledger.keep_unassociated_with_blob),
      NAVASYNC_FLAG("ledger.keep_rejected", ledger.keep_rejected),
      NAVASYNC_NUM("dot.min_size", dot.min_size),
      NAVASYNC_NUM("dot.max_size", dot.max_size),
      NAVASYNC_NUM("dot.max_aspect", dot.max_aspect),
      NAVASYNC_NUM("dot.min_fill", dot.min_fill),
      NAVASYNC_NUM("dot.min_gap", dot.min_gap),
      NAVASYNC_NUM("dot.max_gap", dot.max_gap),
      NAVASYNC_NUM("dot.max_vertical", dot.max_vertical),
      NAVASYNC_NUM("dot.chain_gap", dot.chain_gap),
      NAVASYNC_NUM("dot.chain_vertical", dot.chain_vertical),
      NAVASYNC_NUM("dot.ambiguity_margin", dot.ambiguity_margin),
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

Result<double> getRecognitionParameter(const RecognitionConfig& config, std::string_view name) {
  RecognitionConfig copy = config;  // the accessors take a mutable config
  for (const Parameter& p : parameters()) {
    if (name != p.name) continue;
    return p.number ? *p.number(copy) : (*p.flag(copy) ? 1.0 : 0.0);
  }
  return makeError(ErrorCode::kInvalidArgument, "unknown recognition parameter '" + std::string(name) + "'");
}

bool recognitionParameterIsFlag(std::string_view name) {
  for (const Parameter& p : parameters()) {
    if (name == p.name) return p.flag != nullptr;
  }
  return false;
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

MusicalSymbol toSymbol(const Clef& c) {
  MusicalSymbol s;
  s.id = c.id;
  s.type = SymbolType::kClef;
  s.subtype = std::string(toString(c.type));
  s.page_index = c.page_index;
  s.staff_index = c.staff_index;
  s.bounds = c.bounds;
  s.center = c.center;
  s.confidence = c.confidence;
  s.status = c.status;
  s.alternatives = c.alternatives;
  s.attributes = {{"shape", static_cast<double>(static_cast<int>(c.shape))},
                  {"reference_step", static_cast<double>(c.reference_step)},
                  {"reference_line", static_cast<double>(c.reference_line)},
                  {"measured_step", c.measured_step},
                  {"small", c.small ? 1.0 : 0.0},
                  {"change", c.change ? 1.0 : 0.0}};
  return s;
}

MusicalSymbol toSymbol(const Rest& rest) {
  MusicalSymbol s;
  s.id = rest.id;
  s.type = SymbolType::kRest;
  s.subtype = std::string(toString(rest.type));
  s.page_index = rest.page_index;
  s.staff_index = rest.staff_index;
  s.bounds = rest.bounds;
  s.center = rest.center;
  s.confidence = rest.confidence;
  s.status = rest.status;
  s.alternatives = rest.alternatives;
  s.attributes = {{"staff_step", rest.staff_step}};
  if (rest.type == RestType::kWhole || rest.type == RestType::kHalf) {
    s.attributes.emplace_back("line_step", static_cast<double>(rest.line_step));
  }
  if (rest.hooks > 0) s.attributes.emplace_back("hooks", static_cast<double>(rest.hooks));
  return s;
}

MusicalSymbol toSymbol(const Accidental& a, const StaffDetectionResult& staves) {
  MusicalSymbol s;
  s.id = a.id;
  s.type = SymbolType::kAccidental;
  s.subtype = std::string(toString(a.type));
  s.page_index = a.page_index;
  s.staff_index = a.staff_index;
  s.bounds = a.bounds;
  s.center = a.center;
  s.confidence = a.confidence;
  s.status = a.type == AccidentalType::kUnknown ? RecognitionStatus::kUnresolved : a.status;
  s.alternatives = a.alternatives;
  s.attributes = {{"semitones", static_cast<double>(semitoneAlteration(a.type))},
                  {"staff_step", a.staff_step},
                  {"reference_x", a.reference.x},
                  {"reference_y", a.reference.y},
                  {"interline", interlineNear(staves, a.center, 20.0)},
                  {"context", static_cast<double>(static_cast<int>(a.context))},
                  {"key_signature_score", a.key_signature_score},
                  {"courtesy", a.courtesy ? 1.0 : 0.0},
                  {"parenthesized", a.parenthesized ? 1.0 : 0.0}};
  return s;
}

/// Boxes of everything recognised so far (rests ignore that ink).
std::vector<BoundingBox> occupiedBoxes(const SymbolRecognitionResult& r) {
  std::vector<BoundingBox> boxes;
  for (const auto& h : r.noteheads.noteheads) boxes.push_back(h.bounds);
  for (const auto& s : r.stems.stems) boxes.push_back(s.bounds);
  for (const auto& b : r.beams_flags.beams) boxes.push_back(b.bounds);
  for (const auto& f : r.beams_flags.flags) boxes.push_back(f.bounds);
  for (const auto& c : r.clefs.clefs) boxes.push_back(c.bounds);
  return boxes;
}

/// Removes noteheads (clef parts taken for heads) and everything that only
/// depended on them.
std::size_t removeNoteheads(SymbolRecognitionResult& r, const std::vector<SymbolId>& ids) {
  if (ids.empty()) return 0;
  auto listed = [](const std::vector<SymbolId>& v, const SymbolId& id) {
    return std::find(v.begin(), v.end(), id) != v.end();
  };
  const std::size_t before = r.noteheads.noteheads.size();
  std::erase_if(r.noteheads.noteheads, [&](const Notehead& h) { return listed(ids, h.id); });
  auto& st = r.stems;
  std::erase_if(st.associations, [&](const NoteheadStemAssociation& a) { return listed(ids, a.notehead); });
  std::vector<SymbolId> deadStems;
  for (auto& s : st.stems) {
    std::erase_if(s.noteheads, [&](const SymbolId& id) { return listed(ids, id); });
    if (s.noteheads.empty()) deadStems.push_back(s.id);
  }
  std::erase_if(st.stems, [&](const Stem& s) { return listed(deadStems, s.id); });
  auto& bf = r.beams_flags;
  std::erase_if(bf.beam_stems, [&](const BeamStemAssociation& a) { return listed(deadStems, a.stem); });
  std::erase_if(bf.flags, [&](const Flag& f) { return listed(deadStems, f.stem); });
  std::erase_if(bf.flag_stems, [&](const FlagStemAssociation& a) { return listed(deadStems, a.stem); });
  for (auto& b : bf.beams) std::erase_if(b.stems, [&](const SymbolId& id) { return listed(deadStems, id); });
  std::erase_if(bf.beams, [](const Beam& b) { return b.stems.empty(); });
  return before - r.noteheads.noteheads.size();
}

/// Hollow heads without a stem that sit on a rejected stroke which extends
/// only a little (0.4–1.5 interline) beyond the outermost of them on both
/// sides: the closed parts of a glyph such as the digit "4". A note's stem
/// has a free end well beyond its heads.
std::vector<SymbolId> headsOnStrokes(const SymbolRecognitionResult& r, double d) {
  std::vector<SymbolId> ids;
  for (const auto& c : r.stems.candidates) {
    if (c.accepted || c.heads < 1) continue;
    std::vector<const Notehead*> along;
    for (const auto& h : r.noteheads.noteheads) {
      const bool beside = c.bounds.x <= h.bounds.br().x + 2 && c.bounds.br().x >= h.bounds.x - 2;
      if (!beside || h.center.y < c.top || h.center.y > c.bottom) continue;
      bool stemmed = false;
      for (const auto& a : r.stems.associations) stemmed = stemmed || a.notehead == h.id;
      if (stemmed || h.type == NoteheadType::kFilled) {
        along.clear();
        break;
      }
      along.push_back(&h);
    }
    if (static_cast<int>(along.size()) != c.heads) continue;
    double top = 1e9, bottom = -1e9;
    for (const auto* h : along) {
      top = std::min(top, static_cast<double>(h->bounds.y));
      bottom = std::max(bottom, static_cast<double>(h->bounds.br().y));
    }
    const double above = (top - c.top) / d, below = (c.bottom - bottom) / d;
    if (above >= 0.4 && above <= 1.5 && below >= 0.4 && below <= 1.5) {
      for (const auto* h : along) ids.push_back(h->id);
    }
  }
  return ids;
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
  for (const auto& c : r.clefs.clefs) r.graph.add(toSymbol(c));
  for (const auto& rest : r.rests.rests) r.graph.add(toSymbol(rest));
  for (const auto& a : r.accidentals.accidentals) r.graph.add(toSymbol(a, input.staves));
  for (const auto& a : r.accidentals.associations) {
    if (r.graph.find(a.notehead)) {
      r.graph.relate({a.accidental, a.notehead, RelationshipKind::kAccidentalNotehead, a.confidence, a.ambiguous});
    }
  }
  for (const auto& b : r.barlines.barlines) r.graph.add(toSymbol(b, input.staves));
  for (const auto& d : r.barlines.dots) {
    r.graph.add(toSymbol(d));
    r.graph.relate({d.id, d.barline, RelationshipKind::kRepeatDotBarline, d.confidence, false});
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
    r.noteheads_on_strokes = removeNoteheads(r, headsOnStrokes(r, input.staves.global_interline));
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

  if (config_.stageEnabled(RecognitionStage::kClefs)) {
    auto cl = timed(r, RecognitionStage::kClefs, [&] { return ClefRecognizer(config_.clef).recognize(input, r.noteheads, r.stems); });
    if (!cl) return prefix(RecognitionStage::kClefs, cl.error());
    r.clefs = std::move(cl).value();
    r.noteheads_removed = removeNoteheads(r, r.clefs.noteheads_inside);
    collectWarnings(r, RecognitionStage::kClefs, r.clefs.warnings);
  }

  if (config_.stageEnabled(RecognitionStage::kRests)) {
    auto rs = timed(r, RecognitionStage::kRests,
                    [&] { return RestRecognizer(config_.rest).recognize(input, occupiedBoxes(r)); });
    if (!rs) return prefix(RecognitionStage::kRests, rs.error());
    r.rests = std::move(rs).value();
    collectWarnings(r, RecognitionStage::kRests, r.rests.warnings);
  }

  if (config_.stageEnabled(RecognitionStage::kAccidentals)) {
    std::vector<BoundingBox> occupied;
    for (const auto& b : r.beams_flags.beams) {
      // The beam's band, as short boxes along its centre line (a slanted
      // beam's box covers the space below it, where accidentals may be).
      const double len = std::max(1.0, b.right.x - b.left.x);
      const double seg = std::max(2.0, 0.5 * std::max(1.0, r.interline));
      const int half = static_cast<int>(std::ceil(b.thickness / 2.0)) + 1;
      for (double x = b.left.x; x < b.right.x; x += seg) {
        const double x1 = std::min(b.right.x, x + seg);
        const double y0 = b.left.y + (x - b.left.x) / len * (b.right.y - b.left.y);
        const double y1 = b.left.y + (x1 - b.left.x) / len * (b.right.y - b.left.y);
        const int top = static_cast<int>(std::floor(std::min(y0, y1))) - half;
        const int bottom = static_cast<int>(std::ceil(std::max(y0, y1))) + half;
        occupied.emplace_back(static_cast<int>(std::floor(x)), top, static_cast<int>(std::ceil(x1 - x)) + 1, bottom - top + 1);
      }
    }
    for (const auto& f : r.beams_flags.flags) occupied.push_back(f.bounds);
    for (const auto& rest : r.rests.rests) occupied.push_back(rest.bounds);
    auto ac = timed(r, RecognitionStage::kAccidentals, [&] {
      return AccidentalRecognizer(config_.accidental).recognize(input, r.noteheads, r.stems, r.clefs, occupied);
    });
    if (!ac) return prefix(RecognitionStage::kAccidentals, ac.error());
    r.accidentals = std::move(ac).value();
    r.noteheads_in_accidentals = removeNoteheads(r, r.accidentals.noteheads_inside);
    collectWarnings(r, RecognitionStage::kAccidentals, r.accidentals.warnings);
  }

  if (config_.stageEnabled(RecognitionStage::kBarlines)) {
    // The symbols recognised so far tell stems, clefs and accidentals from
    // barlines.
    buildGraph(r, input);
    const BarlineContext context = barlineContextOf(r.graph);
    auto bl = timed(r, RecognitionStage::kBarlines, [&] { return BarlineRecognizer(config_.barline).recognize(input, context); });
    if (!bl) return prefix(RecognitionStage::kBarlines, bl.error());
    r.barlines = std::move(bl).value();
    collectWarnings(r, RecognitionStage::kBarlines, r.barlines.warnings);
  }

  buildGraph(r, input);
  if (config_.stageEnabled(RecognitionStage::kAccidentals)) {
    // Key signatures from the accidentals, clefs and barlines; the
    // accidentals' context follows them.
    auto keys = recognizeKeySignatures(r.graph, input.staves, config_.key_signature);
    if (!keys) return keys.error();
    r.key_signatures = std::move(keys).value();
    applyKeySignatureContexts(r.graph, r.key_signatures);
    collectWarnings(r, RecognitionStage::kAccidentals, r.key_signatures.warnings);
  }
  if (config_.stageEnabled(RecognitionStage::kBarlines)) {
    // Time signatures from the image, placed with the barlines and notes.
    auto times = recognizeTimeSignatures(input, r.graph, config_.time_signature);
    if (!times) return times.error();
    r.time_signatures = std::move(times).value();
    collectWarnings(r, RecognitionStage::kBarlines, r.time_signatures.warnings);
  }
  if (config_.stageEnabled(RecognitionStage::kLedgerLines)) {
    // Ledger lines from the image, validated by the final noteheads; the
    // noteheads' staff assignment follows the ledger evidence.
    auto ledger = timed(r, RecognitionStage::kLedgerLines,
                        [&] { return LedgerLineDetector(config_.ledger).detect(input, r.graph); });
    if (!ledger) return prefix(RecognitionStage::kLedgerLines, ledger.error());
    r.ledger_lines = std::move(ledger).value();
    applyLedgerLines(r.graph, r.ledger_lines, input.staves, input.transform);
    for (const auto& ra : r.ledger_lines.reassignments) {
      for (auto& h : r.noteheads.noteheads) {
        if (h.id != ra.notehead || ra.to_staff < 0) continue;
        h.staff_index = ra.to_staff;
        h.staff_step = input.staves.staves[static_cast<std::size_t>(ra.to_staff)].stepAt(h.center.y, h.center.x);
      }
    }
    collectWarnings(r, RecognitionStage::kLedgerLines, r.ledger_lines.warnings);
  }
  if (config_.stageEnabled(RecognitionStage::kAugmentationDots)) {
    // Dots after every other symbol, so their ink is never mistaken for one.
    auto dots = timed(r, RecognitionStage::kAugmentationDots,
                      [&] { return AugmentationDotDetector(config_.dot).detect(input, r.graph); });
    if (!dots) return prefix(RecognitionStage::kAugmentationDots, dots.error());
    r.augmentation_dots = std::move(dots).value();
    applyAugmentationDots(r.graph, r.augmentation_dots, input.transform);
    collectWarnings(r, RecognitionStage::kAugmentationDots, r.augmentation_dots.warnings);
  }
  r.elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  NAVASYNC_LOG(kInfo, "recognition", "page " << r.page_index << ": " << r.graph.symbols().size() << " symbols, "
                                             << r.graph.relationships().size() << " relationships, " << r.elapsed_ms
                                             << " ms");
  return r;
}

}  // namespace navasync
