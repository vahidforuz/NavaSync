#include "navasync/correction/music_edit.hpp"

#include <algorithm>
#include <cmath>

namespace navasync {

namespace {

bool alive(const MusicalSymbol& s) { return s.attribute("deleted", 0.0) == 0.0; }

std::optional<int> attrInt(const MusicalSymbol& s, std::string_view key) {
  for (const auto& [k, v] : s.attributes) {
    if (k == key) return static_cast<int>(std::lround(v));
  }
  return std::nullopt;
}

int floorDiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

}  // namespace

DiatonicPitch shiftDiatonic(int step, int octave, int steps) noexcept {
  const int di = diatonicIndex(step, octave) + steps;
  const int oct = floorDiv(di, 7);
  return {di - 7 * oct, oct};
}

std::optional<SpelledPitch> shiftChromatic(int step, int octave, int alter, int semitones,
                                           std::optional<int> fifths) noexcept {
  const int m = midiValue(step, octave, alter) + semitones;
  if (m < 0 || m > 127) return std::nullopt;
  static constexpr int kNatural[12] = {0, -1, 1, -1, 2, 3, -1, 4, -1, 5, -1, 6};  // pitch class → step
  const int pc = m % 12, oct = m / 12 - 1;
  if (kNatural[pc] >= 0) return SpelledPitch{kNatural[pc], oct, 0};
  const bool sharps = fifths && *fifths != 0 ? *fifths > 0 : semitones > 0;
  if (sharps) return SpelledPitch{kNatural[pc - 1], oct, 1};
  return SpelledPitch{kNatural[pc + 1], oct, -1};
}

std::optional<int> contextualAlteration(const PitchInterpretation& notes, int staff, std::string_view measure_id,
                                        double x, int step, int octave, std::optional<int> fifths,
                                        const SymbolId& exclude) {
  const InterpretedNote* last = nullptr;
  for (const auto& n : notes.notes) {
    if (n.notehead == exclude || n.staff_index != staff || n.measure_id != measure_id || n.center.x >= x) continue;
    if (!n.step || !n.octave || !n.alter || *n.step != step || *n.octave != octave) continue;
    if (!last || n.center.x > last->center.x) last = &n;
  }
  if (last) return *last->alter;
  if (fifths) return keyAlteration(*fifths, step);
  return std::nullopt;
}

std::optional<int> positionOfPitch(std::string_view clef, int step, int octave) noexcept {
  const auto bottom = clefBottomLineIndex(clef);
  if (!bottom) return std::nullopt;
  return diatonicIndex(step, octave) - *bottom;
}

std::optional<DiatonicPitch> pitchOfPosition(std::string_view clef, int position) noexcept {
  const auto bottom = clefBottomLineIndex(clef);
  if (!bottom) return std::nullopt;
  return pitchAtPosition(*bottom, position);
}

bool pitchSupported(int step, int octave, int alter) noexcept {
  return step >= 0 && step <= 6 && alter >= -2 && alter <= 2 && midiNote(step, octave, alter).has_value();
}

double insertionX(double measure_left, double measure_right, std::vector<double> xs, std::optional<double> anchor,
                  bool before) {
  std::sort(xs.begin(), xs.end());
  if (xs.empty()) return (measure_left + measure_right) / 2;
  if (!anchor) return (xs.back() + measure_right) / 2;
  if (before) {
    double prev = measure_left;
    for (double v : xs) {
      if (v < *anchor) prev = v;
    }
    return (prev + *anchor) / 2;
  }
  double next = measure_right;
  for (double v : xs) {
    if (v > *anchor) {
      next = v;
      break;
    }
  }
  return (*anchor + next) / 2;
}

void appendInsertedNotes(const SymbolGraph& graph, const StaffDetectionResult& staves, std::size_t page_index,
                         const MeasureStructure& measures, const MusicalContextResolutionResult* context,
                         PitchInterpretation& notes) {
  // Written accidentals requested on recognised noteheads.
  for (auto& n : notes.notes) {
    if (const MusicalSymbol* h = graph.find(n.notehead)) n.written_accidental = attrInt(*h, kWrittenAccidentalAttr);
  }
  for (const auto* e : graph.ofType(SymbolType::kMusicalEvent)) {
    if (e->subtype != "note" || !alive(*e)) continue;
    InterpretedNote n;
    n.id = "note_" + e->id.str();
    n.notehead = e->id;
    n.inserted = true;
    n.page_index = page_index;
    n.staff_index = e->staff_index;
    for (const auto& st : staves.staves) {
      if (st.index == e->staff_index) n.system_index = st.system_index;
    }
    n.staff_assignment = StaffAssignmentStatus::kManual;
    n.bounds = e->bounds;
    n.original_bounds = e->original_bounds;
    n.center = e->center;
    n.original_center = e->original_center;
    if (const Measure* m = measures.measureOf(e->id)) {
      n.measure_id = m->id;
      n.logical_measure_index = m->logical_index;
      const auto stored = attrInt(*e, kEventMeasureAttr);
      if (stored && *stored != m->logical_index) {
        n.warnings.push_back("inserted in measure " + std::to_string(*stored) + "; the measures changed and it now " +
                             "falls in measure " + std::to_string(m->logical_index) + ": check its place");
      }
    } else {
      n.warnings.push_back("inserted note without a measure (the measures changed): check its place");
    }
    if (context) {
      if (const MusicalContext* c = context->contextAt(page_index, n.staff_index, n.measure_id, n.center.x)) {
        n.context_id = c->id;
        n.clef = c->clef;
        n.clef_source = c->clef_source;
        n.fifths = c->fifths;
        n.key_source = c->key_source;
      }
    }
    n.step = attrInt(*e, kPitchStepAttr);
    n.octave = attrInt(*e, kPitchOctaveAttr);
    n.alter = attrInt(*e, kPitchAlterAttr);
    n.written_accidental = attrInt(*e, kWrittenAccidentalAttr);
    n.manual_override = true;
    n.verified = e->verified;
    n.source = PitchSource::kManualOverride;
    n.confidence = 0.0;
    if (n.step && n.octave && n.alter && pitchSupported(*n.step, *n.octave, *n.alter)) {
      n.midi = midiNote(*n.step, *n.octave, *n.alter);
      n.name = pitchName(*n.step, *n.octave, *n.alter);
      n.status = PitchStatus::kResolved;
      if (n.clef) {
        if (auto p = positionOfPitch(*n.clef, *n.step, *n.octave)) n.position = *p;
      }
      n.continuous_position = n.position;
    } else {
      n.name = "unknown";
      n.status = PitchStatus::kUnresolved;
      n.warnings.push_back("inserted note without a valid pitch");
    }
    notes.notes.push_back(std::move(n));
  }
  std::stable_sort(notes.notes.begin(), notes.notes.end(), [](const InterpretedNote& a, const InterpretedNote& b) {
    if (a.staff_index != b.staff_index) return a.staff_index < b.staff_index;
    return a.center.x < b.center.x;
  });
}

std::optional<SymbolId> eventChordKey(const SymbolGraph& graph, const SymbolId& notehead) {
  if (notehead.type != SymbolType::kMusicalEvent) return std::nullopt;
  const MusicalSymbol* s = graph.find(notehead);
  if (!s) return std::nullopt;
  const auto v = attrInt(*s, kEventChordAttr);
  if (!v || *v <= 0) return std::nullopt;
  return SymbolId{SymbolType::kMusicalEvent, static_cast<std::uint32_t>(*v)};
}

}  // namespace navasync
