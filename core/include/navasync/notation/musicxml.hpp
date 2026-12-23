#pragma once

// Step 16.5.1: basic MusicXML 4.0 (score-partwise) export of the corrected
// recognition result, for the early digital score preview.
//
// Input is the native corrected data of each page (staves, measures,
// effective musical context, interpreted notes with durations, rests, and
// the graph for shared-stem chords); no JSON is re-parsed. Output: the
// MusicXML document, a source map (MusicXML id → native ids) and an export
// report. Nothing is invented: unknown pitches, durations and contexts are
// omitted and reported, never defaulted (no implicit treble clef, C major
// or 4/4).
//
// Parts: one per staff position in the systems ("Staff 1", "Staff 2", ...);
// staves are not merged into instruments or grand staves (staff grouping is
// not recognised), so no <backup> is needed. Events of a staff-measure are
// written in graphical (left-to-right) order with voice 1: this is a
// provisional sequence, not a verified onset. Heads on one firm stem are a
// chord. Durations use integer divisions derived exactly (least common
// multiple of the denominators of all exported durations).
//
// Policies:
//   strict — only staff-measures whose rhythm is complete (step 16) and whose
//            events are all resolved; everything else is omitted and listed;
//   draft  — every event with a known pitch (notes) and duration; measures
//            that are incomplete, overfilled, non-sequential (probably
//            polyphonic), with unknown meter or with omitted events are
//            marked provisional, and their notes coloured.

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "navasync/common/result.hpp"
#include "navasync/models/staff.hpp"
#include "navasync/models/symbol.hpp"
#include "navasync/recognition/context/musical_context.hpp"
#include "navasync/recognition/duration/duration.hpp"
#include "navasync/recognition/measure/measure.hpp"
#include "navasync/recognition/pitch/pitch.hpp"

namespace navasync {

enum class MusicXmlPolicy : int { kStrict = 0, kDraft = 1 };
std::string_view toString(MusicXmlPolicy p) noexcept;

/// One page of corrected data (all pointers required except `graph`; without
/// a graph no chords are formed).
struct MusicXmlPageInput {
  std::size_t page_index = 0;
  const StaffDetectionResult* staves = nullptr;
  const MeasureStructure* measures = nullptr;
  const MusicalContextResolutionResult* context = nullptr;
  const PitchInterpretation* notes = nullptr;  // with durations (step 16)
  const DurationInterpretation* durations = nullptr;
  const SymbolGraph* graph = nullptr;
  /// Blank score creation: the page's music starts a new page of the score
  /// (<print new-page="yes"/> before its first measure). Set for pages
  /// created in the application and for the page that follows one.
  bool starts_page = false;
};

/// Step 16.7: presentation layout of the rendered score (never musical
/// data). Measures are named by stable keys "p<page>:<measure_id>"
/// (measureLayoutKey). Precedence, per system: a manual break always starts
/// a system; a system's own override (keyed by its first measure) sets how
/// many measures it holds; otherwise measures_per_system; 0 = automatic (the
/// renderer fills the system and wraps it where it overflows).
struct ScoreLayout {
  int measures_per_system = 0;
  std::vector<std::string> breaks;
  std::map<std::string, int> system_overrides;
  bool measure_numbers = true;

  [[nodiscard]] bool fixedBreaks() const noexcept {
    return measures_per_system > 0 || !breaks.empty() || !system_overrides.empty();
  }
  [[nodiscard]] Status validate() const;
};

/// Upper bound of measures per system (fixed or override).
inline constexpr int kMaxMeasuresPerSystem = 64;

std::string measureLayoutKey(std::size_t page_index, const std::string& measure_id);

/// Which of the measures (score order, stable keys; "" = none) start a
/// system under `layout`; the first one always does.
std::vector<bool> layoutSystemStarts(const std::vector<std::string>& keys, const ScoreLayout& layout);

struct MusicXmlOptions {
  MusicXmlPolicy policy = MusicXmlPolicy::kDraft;
  std::string title = "MaestroVision preview";
  /// Step 21.5: composer credit (<creator type="composer">); empty = none.
  std::string composer;
  /// Step 21.5: print the "Staff N" part names (off for clean exports).
  bool part_names = true;
  /// Largest divisions per quarter note accepted (events needing more are omitted).
  std::int64_t max_divisions = 1'000'000;
  /// Colour of provisional notes in draft mode ("" = none).
  std::string provisional_color = "#E65100";
  /// Draft: write "N omitted" above staff-measures that lost events. The
  /// omissions stay in the report either way.
  bool omission_marks = true;
  /// Step 16.7: layout directives (<print new-system>, measure numbering).
  /// Unset: the scanned systems are written as before (and the renderer
  /// lays out automatically).
  std::optional<ScoreLayout> layout;
  /// Step 17: colour notes and rests by voice (editing aid; off for exports).
  /// Replaces the provisional colour when set.
  bool voice_colors = false;
  /// Blank score creation: the staff positions form one instrument (piano
  /// grand staff). "brace" joins the parts with a brace and shared barlines
  /// (<part-group>); "" = no group.
  std::string staff_group;
  /// Writes every staff position as a staff of one part (<staves>N</staves>,
  /// <staff> on each note, <backup> between the staves) instead of one part
  /// per position: the MusicXML file of a piano score. The source map keeps
  /// describing the per-position measures (P1, P2...), which the merged
  /// file does not contain; use it for files, not for the editor's render.
  bool merge_parts = false;
  /// Name of the merged part ("" = "Staff 1").
  std::string instrument_name;
};

/// Step 17: colour of a voice in the voice-colour mode (1, 2, ... cycling).
std::string voiceColor(int voice);

/// Why an event or staff-measure was not exported.
struct MusicXmlOmission {
  std::string id;          // interpreted note / rest id, or measure id
  std::string kind;        // note | rest | measure
  std::size_t page_index = 0;
  int staff_index = -1;
  std::string measure_id;
  std::string reason;
};

struct MusicXmlExport {
  MusicXmlPolicy policy = MusicXmlPolicy::kDraft;
  std::string musicxml;         // preview_score.musicxml
  std::string source_map_json;  // preview_source_map.json (navasync.preview_source_map/1)
  std::string report_json;      // preview_export_report.json (navasync.preview_export_report/1)
  /// "complete" (nothing omitted or provisional), "partial", "empty".
  std::string status;
  std::int64_t divisions = 1;
  int parts = 0;
  int measures = 0;  // per part
  int notes = 0;
  int rests = 0;
  /// Full-measure rests written for empty measures of inserted staff lines
  /// (not counted in `rests`, which are recognised or entered rests).
  int measure_rests = 0;
  std::vector<MusicXmlOmission> omitted;
  std::vector<std::string> provisional_measures;  // "page:staff:measure_id"
  std::vector<std::string> missing_context;
  std::vector<std::string> warnings;
  /// Step 16.7: 1-based measure numbers (column order) starting a system
  /// as requested by the layout (empty without a fixed layout).
  std::vector<int> requested_system_starts;
  /// Step 16.9: 1-based measure numbers (column order) where an inserted
  /// staff line starts or the music after one resumes. These always start a
  /// system (<print new-system>), whatever the layout.
  std::vector<int> inserted_system_starts;
  /// True with a fixed measures-per-system count: the rendered system starts
  /// must equal the requested ones; otherwise (automatic with manual breaks)
  /// they must only include them.
  bool requested_exact = false;
};

/// Builds the preview from the pages, in order. Fails only on invalid input
/// (null pointers); musical problems are reported, not errors.
Result<MusicXmlExport> exportMusicXml(const std::vector<MusicXmlPageInput>& pages, const MusicXmlOptions& options = {});

/// Least common multiple of the denominators, nullopt beyond `limit`.
std::optional<std::int64_t> divisionsFor(const std::vector<Rational>& durations, std::int64_t limit);
/// Duration × divisions as an exact positive integer, nullopt otherwise.
std::optional<std::int64_t> toDivisions(const Rational& quarters, std::int64_t divisions);

}  // namespace navasync
