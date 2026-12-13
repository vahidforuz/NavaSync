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
};

struct MusicXmlOptions {
  MusicXmlPolicy policy = MusicXmlPolicy::kDraft;
  std::string title = "NavaSync preview";
  /// Largest divisions per quarter note accepted (events needing more are omitted).
  std::int64_t max_divisions = 1'000'000;
  /// Colour of provisional notes in draft mode ("" = none).
  std::string provisional_color = "#E65100";
  /// Draft: write "N omitted" above staff-measures that lost events. The
  /// omissions stay in the report either way.
  bool omission_marks = true;
};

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
  std::vector<MusicXmlOmission> omitted;
  std::vector<std::string> provisional_measures;  // "page:staff:measure_id"
  std::vector<std::string> missing_context;
  std::vector<std::string> warnings;
};

/// Builds the preview from the pages, in order. Fails only on invalid input
/// (null pointers); musical problems are reported, not errors.
Result<MusicXmlExport> exportMusicXml(const std::vector<MusicXmlPageInput>& pages, const MusicXmlOptions& options = {});

/// Least common multiple of the denominators, nullopt beyond `limit`.
std::optional<std::int64_t> divisionsFor(const std::vector<Rational>& durations, std::int64_t limit);
/// Duration × divisions as an exact positive integer, nullopt otherwise.
std::optional<std::int64_t> toDivisions(const Rational& quarters, std::int64_t divisions);

}  // namespace navasync
