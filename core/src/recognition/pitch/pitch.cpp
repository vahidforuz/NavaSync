#include "navasync/recognition/pitch/pitch.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "navasync/recognition/accidental/accidental_recognition.hpp"

namespace navasync {

// --- pitch arithmetic ----------------------------------------------------------------

char stepLetter(int step) noexcept {
  static constexpr char kLetters[] = {'C', 'D', 'E', 'F', 'G', 'A', 'B'};
  return step >= 0 && step < 7 ? kLetters[step] : '?';
}

std::optional<int> parseStepLetter(char letter) noexcept {
  switch (letter) {
    case 'C': case 'c': return 0;
    case 'D': case 'd': return 1;
    case 'E': case 'e': return 2;
    case 'F': case 'f': return 3;
    case 'G': case 'g': return 4;
    case 'A': case 'a': return 5;
    case 'B': case 'b': return 6;
    default: return std::nullopt;
  }
}

std::optional<int> clefBottomLineIndex(std::string_view clef) noexcept {
  if (clef == "treble") return diatonicIndex(2, 4);  // E4
  if (clef == "bass") return diatonicIndex(4, 2);    // G2
  if (clef == "alto") return diatonicIndex(3, 3);    // F3
  if (clef == "tenor") return diatonicIndex(1, 3);   // D3
  return std::nullopt;
}

DiatonicPitch pitchAtPosition(int bottom_line_index, int position) noexcept {
  const int idx = bottom_line_index + position;
  // Floor division (negative indices are below C0).
  const int octave = idx >= 0 ? idx / 7 : -((-idx + 6) / 7);
  return {idx - 7 * octave, octave};
}

int keyAlteration(int fifths, int step) noexcept {
  // Order of sharps F C G D A E B; flats the reverse.
  static constexpr int kSharps[] = {3, 0, 4, 1, 5, 2, 6};
  const int n = std::clamp(std::abs(fifths), 0, 7);
  for (int i = 0; i < n; ++i) {
    const int s = fifths > 0 ? kSharps[i] : kSharps[6 - i];
    if (s == step) return fifths > 0 ? 1 : -1;
  }
  return 0;
}

int midiValue(int step, int octave, int alter) noexcept {
  static constexpr int kClass[] = {0, 2, 4, 5, 7, 9, 11};
  return 12 * (octave + 1) + kClass[std::clamp(step, 0, 6)] + alter;
}

std::optional<int> midiNote(int step, int octave, int alter) noexcept {
  const int m = midiValue(step, octave, alter);
  if (m < 0 || m > 127) return std::nullopt;
  return m;
}

std::string pitchName(int step, int octave, std::optional<int> alter) {
  std::string s(1, stepLetter(step));
  if (!alter) {
    s += '?';
  } else if (*alter > 0) {
    s += std::string(static_cast<std::size_t>(*alter), '#');
  } else if (*alter < 0) {
    s += std::string(static_cast<std::size_t>(-*alter), 'b');
  }
  return s + std::to_string(octave);
}

std::string_view toString(PitchStatus s) noexcept {
  switch (s) {
    case PitchStatus::kResolved: return "resolved";
    case PitchStatus::kAmbiguous: return "ambiguous";
    case PitchStatus::kUnresolved: return "unresolved";
  }
  return "unresolved";
}

std::string_view toString(PitchSource s) noexcept {
  switch (s) {
    case PitchSource::kManualOverride: return "manual_override";
    case PitchSource::kVerified: return "verified";
    case PitchSource::kLocalAccidental: return "local_accidental";
    case PitchSource::kMeasureAccidental: return "measure_accidental";
    case PitchSource::kKeySignature: return "key_signature";
    case PitchSource::kNatural: return "natural";
    case PitchSource::kUnknown: return "unknown";
  }
  return "unknown";
}

std::string_view toString(PositionEvidence e) noexcept {
  switch (e) {
    case PositionEvidence::kStaffLines: return "staff_lines";
    case PositionEvidence::kLedgerLines: return "ledger_lines";
    case PositionEvidence::kStaffGeometry: return "staff_geometry";
    case PositionEvidence::kNone: return "none";
  }
  return "none";
}

Status PitchInterpretationConfig::validate() const {
  if (!(ambiguous_residual > 0.0 && ambiguous_residual <= 0.5)) {
    return makeError(ErrorCode::kInvalidArgument, "pitch: ambiguous_residual must be in (0, 0.5]");
  }
  if (!(simultaneous_overlap > 0.0 && simultaneous_overlap <= 1.0)) {
    return makeError(ErrorCode::kInvalidArgument, "pitch: simultaneous_overlap must be in (0, 1]");
  }
  return okStatus();
}

const InterpretedNote* PitchInterpretation::find(const SymbolId& notehead) const {
  for (const auto& n : notes) {
    if (n.notehead == notehead) return &n;
  }
  return nullptr;
}

const InterpretedNote* PitchInterpretation::find(std::string_view note_id) const {
  for (const auto& n : notes) {
    if (n.id == note_id) return &n;
  }
  return nullptr;
}

int PitchInterpretation::count(PitchStatus status) const {
  return static_cast<int>(std::count_if(notes.begin(), notes.end(), [&](const auto& n) { return n.status == status; }));
}

std::vector<std::pair<std::string, double>> pitchOverrideAttributes(int step, int octave, int alter, bool verified_only) {
  return {{std::string(kPitchStepAttr), static_cast<double>(step)},
          {std::string(kPitchOctaveAttr), static_cast<double>(octave)},
          {std::string(kPitchAlterAttr), static_cast<double>(alter)},
          {std::string(kPitchOverrideAttr), verified_only ? 0.0 : 1.0},
          {std::string(kPitchVerifiedAttr), 1.0}};
}

// --- interpretation ------------------------------------------------------------------

namespace {

std::optional<double> attr(const MusicalSymbol& s, std::string_view key) {
  for (const auto& [k, v] : s.attributes) {
    if (k == key) return v;
  }
  return std::nullopt;
}

/// Manual pitch stored on a notehead (all three parts present and valid).
struct Override {
  int step = 0, octave = 0, alter = 0;
  bool changed = false;  // an explicit override (else a verification)
};

std::optional<Override> overrideOf(const MusicalSymbol& h, std::vector<std::string>& warnings) {
  const auto s = attr(h, kPitchStepAttr), o = attr(h, kPitchOctaveAttr), a = attr(h, kPitchAlterAttr);
  if (!s && !o && !a) return std::nullopt;
  if (!s || !o || !a) {
    warnings.push_back("incomplete manual pitch override ignored");
    return std::nullopt;
  }
  Override ov{static_cast<int>(std::lround(*s)), static_cast<int>(std::lround(*o)), static_cast<int>(std::lround(*a)),
              attr(h, kPitchOverrideAttr).value_or(0.0) > 0.5};
  if (ov.step < 0 || ov.step > 6 || ov.alter < -2 || ov.alter > 2 || ov.octave < -1 || ov.octave > 10) {
    warnings.push_back("invalid manual pitch override ignored");
    return std::nullopt;
  }
  return ov;
}

/// Effective context at a note: by measure, else the latest context of the
/// staff on the page before x (when the notehead has no measure).
const MusicalContext* contextFor(const MusicalContextResolutionResult* ctx, std::size_t page, int staff,
                                 const std::string& measure, double x, bool& by_position) {
  by_position = false;
  if (!ctx || staff < 0) return nullptr;
  if (!measure.empty()) {
    if (const auto* c = ctx->contextAt(page, staff, measure, x)) return c;
  }
  const MusicalContext* best = nullptr;
  for (const auto& c : ctx->contexts) {
    if (c.page_index != page || c.staff_index != staff || c.x > x) continue;
    if (!best || c.x >= best->x) best = &c;
  }
  by_position = best != nullptr;
  return best;
}

/// An accidental linked to a notehead.
struct Link {
  const MusicalSymbol* accidental = nullptr;
  int alter = 0;
  bool firm = false;  // not ambiguous
};

std::vector<Link> accidentalsOf(const SymbolGraph& g, const SymbolId& head) {
  std::vector<Link> out;
  for (const auto& r : g.relationships()) {
    if (r.kind != RelationshipKind::kAccidentalNotehead || r.to != head) continue;
    const auto* a = g.find(r.from);
    if (!a || a->type != SymbolType::kAccidental) continue;
    if (accidentalContextOf(*a) == AccidentalContext::kKeySignature) continue;
    AccidentalType t{};
    if (!parseAccidentalType(a->subtype, t)) continue;  // class unknown
    out.push_back({a, semitoneAlteration(t), !r.ambiguous});
  }
  std::sort(out.begin(), out.end(), [](const Link& a, const Link& b) { return a.firm > b.firm; });
  return out;
}

/// Working record of one note.
struct Work {
  InterpretedNote note;
  const MusicalSymbol* head = nullptr;
  std::optional<DiatonicPitch> base;  // step and octave from clef and position
  std::vector<Link> links;
  std::optional<Override> override_;
  // Alteration decided by the sweep (before overrides).
  std::optional<int> alter;
  PitchSource source = PitchSource::kUnknown;
  bool ambiguous = false;
  // The context's key or clef is conflicting.
  bool key_uncertain = false;
  bool clef_uncertain = false;
};

double overlapFraction(const BoundingBox& a, const BoundingBox& b) {
  const int lo = std::max(a.x, b.x), hi = std::min(a.x + a.width, b.x + b.width);
  const int w = std::min(a.width, b.width);
  return w > 0 ? std::max(0, hi - lo) / static_cast<double>(w) : 0.0;
}

PitchCandidate candidate(int staff, int position, const std::optional<std::string>& clef, DiatonicPitch p,
                         std::optional<int> alter, std::string reason, double score) {
  PitchCandidate c;
  c.staff_index = staff;
  c.position = position;
  c.clef = clef;
  c.step = p.step;
  c.octave = p.octave;
  c.alter = alter;
  c.midi = alter ? midiNote(p.step, p.octave, *alter) : std::nullopt;
  c.name = pitchName(p.step, p.octave, alter);
  c.reason = std::move(reason);
  c.score = score;
  return c;
}

}  // namespace

Result<PitchInterpretation> interpretPitches(const SymbolGraph& graph, const StaffDetectionResult& staves,
                                             const CoordinateTransform& transform, std::size_t page_index,
                                             const MeasureStructure& measures,
                                             const MusicalContextResolutionResult* context,
                                             const PitchInterpretationConfig& config) {
  if (auto st = config.validate(); !st) return st.error();
  PitchInterpretation out;
  out.page_index = page_index;
  if (!context) out.warnings.push_back("no musical context: clefs and keys unknown, pitches unresolved");
  const ExtendedStaffGeometry geo = buildExtendedStaffGeometry(graph, staves, transform, page_index);

  std::vector<Work> work;
  for (const auto* h : graph.ofType(SymbolType::kNotehead)) {
    if (h->attribute("deleted", 0.0) != 0.0) continue;
    Work w;
    w.head = h;
    InterpretedNote& n = w.note;
    n.id = "note_" + h->id.str();
    n.notehead = h->id;
    n.page_index = page_index;
    n.bounds = h->bounds;
    n.original_bounds = h->original_bounds;
    n.center = h->center;
    n.original_center = h->original_center;
    w.override_ = overrideOf(*h, n.warnings);
    w.links = accidentalsOf(graph, h->id);
    const NoteheadGeometry* g = geo.notehead(h->id);
    if (!g || g->staff_index < 0 || g->staff_index >= static_cast<int>(staves.staves.size())) {
      n.position_evidence = PositionEvidence::kNone;
      n.position_uncertainty = 1.0;
      n.warnings.push_back("not assigned to a staff: staff-relative position unknown");
      work.push_back(std::move(w));
      continue;
    }
    const Staff& st = staves.staves[static_cast<std::size_t>(g->staff_index)];
    n.staff_index = g->staff_index;
    n.system_index = st.system_index;
    n.staff_assignment = g->assignment;
    n.continuous_position = g->continuous_position;
    n.position = g->position;
    n.residual = g->residual;
    n.ledger_lines = g->ledger_lines;
    bool missing = false;
    for (const auto& rl : g->required_ledgers) {
      if (rl.evidence == LedgerEvidence::kInferred) {
        n.inferred_ledger_positions.push_back(rl.position);
        missing = true;
      }
    }
    if (g->required_ledgers.empty()) {
      n.position_evidence = PositionEvidence::kStaffLines;
    } else {
      n.position_evidence = missing ? PositionEvidence::kStaffGeometry : PositionEvidence::kLedgerLines;
    }
    double u = std::min(1.0, 2.0 * std::abs(n.residual));
    if (missing && config.ledger_evidence_expected) {
      u = std::max(u, 0.3);
      std::string list;
      for (int p : n.inferred_ledger_positions) list += (list.empty() ? "" : ", ") + std::to_string(p);
      n.warnings.push_back("ledger line(s) at position " + list +
                           " not found: position measured from the staff geometry");
    }
    if (n.staff_assignment == StaffAssignmentStatus::kAmbiguous) u = std::max(u, 0.5);
    n.position_uncertainty = u;
    // Measure (accidental scope) and context.
    if (const auto* m = measures.measureOf(h->id)) {
      n.measure_id = m->id;
      n.logical_measure_index = m->logical_index;
    } else {
      n.warnings.push_back("not assigned to a measure: accidentals of other notes are not applied to it");
    }
    bool byPosition = false;
    const MusicalContext* c = contextFor(context, page_index, n.staff_index, n.measure_id, h->center.x, byPosition);
    if (byPosition) n.warnings.push_back("context taken from the staff position (no measure)");
    if (c) {
      n.context_id = c->id;
      n.clef = c->clef;
      n.clef_source = c->clef_source;
      n.fifths = c->fifths;
      n.key_source = c->key_source;
      if (c->status == ContextStatus::kConflicting || c->status == ContextStatus::kAmbiguous) {
        n.warnings.push_back("musical context " + std::string(toString(c->status)));
      }
      // Contradictory evidence (not an uncertain implicit zero, which the
      // context already reports as ambiguous and is kept as a reading).
      w.key_uncertain = c->key_status == ContextStatus::kConflicting;
      w.clef_uncertain = c->clef_status == ContextStatus::kConflicting;
    } else if (context) {
      n.warnings.push_back("no musical context at this notehead");
    }
    if (!n.clef) {
      n.warnings.push_back("clef unknown: step and octave cannot be determined");
    } else if (auto ref = clefBottomLineIndex(*n.clef)) {
      w.base = pitchAtPosition(*ref, n.position);
    } else {
      n.warnings.push_back("clef '" + *n.clef + "' is not supported for pitch calculation");
    }
    work.push_back(std::move(w));
  }

  // Alteration: local accidentals, accidental state per staff and measure,
  // key signature.
  std::map<std::pair<int, std::string>, std::vector<std::size_t>> groups;
  for (std::size_t i = 0; i < work.size(); ++i) {
    if (work[i].base) groups[{work[i].note.staff_index, work[i].note.measure_id}].push_back(i);
  }
  for (auto& [key, ids] : groups) {
    std::sort(ids.begin(), ids.end(),
              [&](std::size_t a, std::size_t b) { return work[a].head->center.x < work[b].head->center.x; });
    for (std::size_t i : ids) {
      Work& w = work[i];
      InterpretedNote& n = w.note;
      const DiatonicPitch p = *w.base;
      const std::optional<int> keyAlter = n.fifths ? std::optional<int>(keyAlteration(*n.fifths, p.step)) : std::nullopt;
      // 1. An accidental written on this notehead.
      std::vector<Link> firm, loose;
      for (const auto& l : w.links) (l.firm ? firm : loose).push_back(l);
      if (!firm.empty()) {
        const Link& l = firm.front();
        w.alter = l.alter;
        w.source = PitchSource::kLocalAccidental;
        n.accidental = l.accidental->id;
        n.courtesy_accidental = l.accidental->attribute("courtesy", 0.0) > 0.5;
        for (std::size_t k = 1; k < firm.size(); ++k) {
          if (firm[k].alter == l.alter) continue;
          w.ambiguous = true;
          n.warnings.push_back("conflicting accidentals " + l.accidental->id.str() + " and " +
                               firm[k].accidental->id.str());
          n.alternatives.push_back(candidate(n.staff_index, n.position, n.clef, p, firm[k].alter, "accidental", 0.5));
        }
        continue;
      }
      // 2. An earlier accidental of the measure on the same step and octave.
      if (!n.measure_id.empty()) {
        const Work* before = nullptr;
        const Work* simultaneous = nullptr;
        for (std::size_t j : ids) {
          if (j == i) continue;
          const Work& o = work[j];
          if (o.base->step != p.step || o.base->octave != p.octave) continue;
          if (o.links.empty() || !o.links.front().firm) continue;
          if (overlapFraction(o.head->bounds, w.head->bounds) >= config.simultaneous_overlap) {
            simultaneous = &o;
          } else if (o.head->center.x < w.head->center.x) {
            if (!before || o.head->center.x > before->head->center.x) before = &o;
          }
        }
        if (before) {
          w.alter = before->links.front().alter;
          w.source = PitchSource::kMeasureAccidental;
          n.carried_from = before->head->id;
        }
        if (simultaneous) {
          const int other = simultaneous->links.front().alter;
          const std::optional<int> mine = w.alter ? w.alter : keyAlter;
          if (!mine || *mine != other) {
            w.ambiguous = true;
            n.warnings.push_back("a simultaneous notehead " + simultaneous->head->id.str() +
                                 " on the same pitch carries an accidental: order undetermined");
            n.alternatives.push_back(
                candidate(n.staff_index, n.position, n.clef, p, other, "simultaneous_accidental", 0.4));
          }
        }
        if (before) {
          if (!loose.empty()) n.warnings.push_back("an uncertain accidental may also apply");
          continue;
        }
      }
      // 3. Key signature.
      if (keyAlter) {
        w.alter = keyAlter;
        w.source = *keyAlter != 0 ? PitchSource::kKeySignature : PitchSource::kNatural;
        // A key the context could not establish does not give a resolved
        // alteration (a written accidental, above, still does).
        if (w.key_uncertain) {
          w.ambiguous = true;
          n.warnings.push_back("key signature conflicting in the musical context: alteration uncertain");
        }
      } else {
        w.alter.reset();
        w.source = PitchSource::kUnknown;
        w.ambiguous = true;
        n.warnings.push_back("key signature unknown: alteration not determined");
        for (int a : {0, 1, -1}) n.alternatives.push_back(candidate(n.staff_index, n.position, n.clef, p, a, "key_signature", 0.3));
      }
      // Accidentals linked only ambiguously: the alternative reading.
      for (const auto& l : loose) {
        if (w.alter && l.alter == *w.alter) continue;
        w.ambiguous = true;
        n.warnings.push_back("accidental " + l.accidental->id.str() + " may belong to this notehead");
        n.alternatives.push_back(candidate(n.staff_index, n.position, n.clef, p, l.alter, "accidental", 0.5));
      }
    }
  }

  // Position and staff alternatives, overrides, final fields.
  for (auto& w : work) {
    InterpretedNote& n = w.note;
    if (w.base) {
      const DiatonicPitch p = *w.base;
      n.step = p.step;
      n.octave = p.octave;
      n.alter = w.alter;
      n.source = w.source;
      if (std::abs(n.residual) > config.ambiguous_residual) {
        const int alt = n.position + (n.residual > 0 ? 1 : -1);
        const DiatonicPitch q = pitchAtPosition(*clefBottomLineIndex(*n.clef), alt);
        const std::optional<int> a =
            w.source == PitchSource::kLocalAccidental ? w.alter
                                                      : (n.fifths ? std::optional<int>(keyAlteration(*n.fifths, q.step))
                                                                  : std::nullopt);
        n.alternatives.push_back(candidate(n.staff_index, alt, n.clef, q, a, "position", std::abs(n.residual)));
        n.warnings.push_back("notehead lies between positions " + std::to_string(n.position) + " and " +
                             std::to_string(alt));
        w.ambiguous = true;
      }
    }
    // Other staves when the assignment is ambiguous.
    if (n.staff_assignment == StaffAssignmentStatus::kAmbiguous && w.head) {
      if (const auto* g = geo.notehead(n.notehead)) {
        for (const auto& c : g->candidates) {
          if (c.staff_index == n.staff_index) continue;
          bool byPos = false;
          const MusicalContext* ctx = contextFor(context, page_index, c.staff_index, n.measure_id, w.head->center.x, byPos);
          if (!ctx || !ctx->clef) continue;
          const auto ref = clefBottomLineIndex(*ctx->clef);
          if (!ref) continue;
          const DiatonicPitch q = pitchAtPosition(*ref, c.position);
          const std::optional<int> a =
              w.source == PitchSource::kLocalAccidental
                  ? w.alter
                  : (ctx->fifths ? std::optional<int>(keyAlteration(*ctx->fifths, q.step)) : std::nullopt);
          n.alternatives.push_back(candidate(c.staff_index, c.position, ctx->clef, q, a, "staff", 0.5));
        }
        n.warnings.push_back("staff assignment ambiguous");
        w.ambiguous = true;
      }
    }
    if (w.base && w.clef_uncertain) {
      w.ambiguous = true;
      n.warnings.push_back("clef conflicting in the musical context: step and octave uncertain");
    }
    // Status before overrides.
    if (!n.step) {
      n.status = PitchStatus::kUnresolved;
    } else {
      n.status = w.ambiguous ? PitchStatus::kAmbiguous : PitchStatus::kResolved;
    }
    if (n.step && n.octave) {
      n.name = pitchName(*n.step, *n.octave, n.alter);
      // A courtesy accidental restates what applies anyway.
      if (n.courtesy_accidental && n.fifths && n.alter && *n.alter != keyAlteration(*n.fifths, *n.step) &&
          !n.carried_from) {
        n.warnings.push_back("courtesy accidental changes the pitch from the key signature");
      }
    } else {
      n.name = "unknown";
    }
    // Manual override / verification.
    if (w.override_) {
      const Override& ov = *w.override_;
      const std::string manualName = pitchName(ov.step, ov.octave, ov.alter);
      if (n.name != manualName) n.automatic_name = n.name;
      if (ov.changed) {
        n.manual_override = true;
        n.source = PitchSource::kManualOverride;
      } else {
        n.source = PitchSource::kVerified;
        if (n.automatic_name) {
          n.warnings.push_back("verified as " + manualName + "; the automatic interpretation now gives " +
                               *n.automatic_name);
        }
      }
      n.verified = w.head->attribute(kPitchVerifiedAttr, 0.0) > 0.5;
      n.step = ov.step;
      n.octave = ov.octave;
      n.alter = ov.alter;
      n.name = manualName;
      n.status = PitchStatus::kResolved;
    }
    if (n.step && n.octave && n.alter) {
      n.midi = midiNote(*n.step, *n.octave, *n.alter);
      n.midi_out_of_range = !n.midi;
      if (n.midi_out_of_range) n.warnings.push_back("outside the MIDI range 0..127");
    }
    // Confidence: notehead recognition × position certainty × completeness.
    if (n.source == PitchSource::kManualOverride || n.source == PitchSource::kVerified) {
      n.confidence = 1.0;
    } else if (n.status == PitchStatus::kUnresolved) {
      n.confidence = 0.0;
    } else {
      const double head = w.head->origin == SymbolOrigin::kManual || w.head->verified ? 1.0 : w.head->confidence;
      n.confidence = std::clamp(head * (1.0 - 0.6 * n.position_uncertainty) *
                                    (n.status == PitchStatus::kAmbiguous ? 0.6 : 1.0),
                                0.0, 1.0);
    }
    std::sort(n.alternatives.begin(), n.alternatives.end(),
              [](const PitchCandidate& a, const PitchCandidate& b) { return a.score > b.score; });
  }

  for (auto& w : work) out.notes.push_back(std::move(w.note));
  std::sort(out.notes.begin(), out.notes.end(), [](const InterpretedNote& a, const InterpretedNote& b) {
    const int sa = a.staff_index < 0 ? 1 << 20 : a.staff_index, sb = b.staff_index < 0 ? 1 << 20 : b.staff_index;
    if (sa != sb) return sa < sb;
    if (a.center.x != b.center.x) return a.center.x < b.center.x;
    return a.center.y < b.center.y;
  });
  const int unresolved = out.count(PitchStatus::kUnresolved), ambiguous = out.count(PitchStatus::kAmbiguous);
  if (unresolved > 0) out.warnings.push_back(std::to_string(unresolved) + " pitch(es) unresolved");
  if (ambiguous > 0) out.warnings.push_back(std::to_string(ambiguous) + " pitch(es) ambiguous");
  return out;
}

}  // namespace navasync
