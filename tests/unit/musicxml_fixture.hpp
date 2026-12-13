#pragma once

// Fixture for the step 16.5 MusicXML / rendering tests: corrected native data
// of one page built by hand (no image recognition).

#include <array>
#include <optional>
#include <string>

#include "navasync/notation/musicxml.hpp"

namespace navasync::test {

inline int count(const std::string& s, const std::string& what) {
  int n = 0;
  for (auto p = s.find(what); p != std::string::npos; p = s.find(what, p + what.size())) ++n;
  return n;
}

/// One page with staves (one system unless stated) and measures.
struct Page {
  StaffDetectionResult staves;
  MeasureStructure measures;
  MusicalContextResolutionResult context;
  PitchInterpretation notes;
  DurationInterpretation durations;
  SymbolGraph graph;
  std::uint32_t next = 1;

  explicit Page(int staffCount = 1, int systems = 1) {
    for (int s = 0; s < staffCount * systems; ++s) {
      Staff st;
      st.index = s;
      st.system_index = s / staffCount;
      staves.staves.push_back(st);
    }
  }

  Measure& measure(const std::string& id, int staff, double left, double right, int system = 0,
                   const std::string& rhythm = "complete") {
    Measure m;
    m.id = id;
    m.logical_index = static_cast<int>(measures.measures.size()) + 1;
    m.system_index = system;
    m.staves = {staff};
    m.left.right = left;
    m.right.left = right;
    measures.measures.push_back(m);
    MeasureRhythm r;
    r.measure_id = id;
    r.staff_index = staff;
    r.status = rhythm;
    durations.measures.push_back(r);
    return measures.measures.back();
  }

  void ctx(int staff, const std::string& measure, double x, std::optional<std::string> clef, std::optional<int> fifths,
           std::optional<Meter> meter, TimeSignatureDisplay display = TimeSignatureDisplay::kNumeric) {
    MusicalContext c;
    c.id = "C" + std::to_string(context.contexts.size());
    c.staff_index = staff;
    c.measure_id = measure;
    c.x = x;
    c.clef = std::move(clef);
    c.fifths = fifths;
    c.meter = meter;
    if (meter) c.display = display;
    context.contexts.push_back(c);
    context.rebuildIndex();
  }

  static NoteDuration dur(NoteType t, int dots = 0, std::optional<TupletRatio> tuplet = std::nullopt,
                          DurationStatus status = DurationStatus::kResolved) {
    NoteDuration d;
    d.type = t;
    d.dots = dots;
    d.base = baseDuration(t);
    const Rational w = *dottedDuration(*d.base, dots);
    d.written = w;
    d.effective = tuplet ? *w.times(*Rational::make(tuplet->normal, tuplet->actual)) : w;
    d.tuplet = tuplet;
    d.status = status;
    return d;
  }

  InterpretedNote& note(int staff, const std::string& measure, double x, int step, int alter, int octave,
                        std::optional<NoteDuration> d, bool accidental = false) {
    InterpretedNote n;
    n.notehead = {SymbolType::kNotehead, next++};
    n.id = "note_" + n.notehead.str();
    n.staff_index = staff;
    n.measure_id = measure;
    n.center = {x, 0};
    n.step = step;
    n.alter = alter;
    n.octave = octave;
    n.midi = 12 * (octave + 1) + std::array{0, 2, 4, 5, 7, 9, 11}[static_cast<std::size_t>(step)] + alter;
    n.name = std::string(1, stepLetter(step)) + (alter > 0 ? "#" : alter < 0 ? "b" : "") + std::to_string(octave);
    n.status = PitchStatus::kResolved;
    n.staff_assignment = StaffAssignmentStatus::kAutomatic;
    if (accidental) n.accidental = SymbolId{SymbolType::kAccidental, next++};
    n.duration = std::move(d);
    notes.notes.push_back(n);
    return notes.notes.back();
  }

  InterpretedRest& rest(int staff, const std::string& measure, double x, NoteDuration d) {
    InterpretedRest r;
    r.rest = {SymbolType::kRest, next++};
    r.id = "rest_" + r.rest.str();
    r.staff_index = staff;
    r.measure_id = measure;
    r.center = {x, 0};
    r.duration = std::move(d);
    durations.rests.push_back(r);
    return durations.rests.back();
  }

  MusicXmlPageInput input(std::size_t index = 0) {
    measures.page_index = index;
    for (auto& c : context.contexts) c.page_index = index;
    context.rebuildIndex();
    return {index, &staves, &measures, &context, &notes, &durations, &graph};
  }
};

}  // namespace navasync::test
