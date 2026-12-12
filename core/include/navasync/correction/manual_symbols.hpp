// Manual addition of stems, beams, flags, clefs and rests.
//
// The user gives rough geometry (a line, a box, a stem); the engine turns it
// into a complete native symbol, with the same attributes as the automatic
// recognisers produce, and suggests the relationships it should have. It
// never invents relationships silently: suggestions are returned to the user,
// who decides which ones to create.

#pragma once

#include <optional>
#include <set>
#include <string>
#include <vector>

#include "navasync/common/result.hpp"
#include "navasync/correction/local_recognition.hpp"
#include "navasync/correction/symbol_editor.hpp"
#include "navasync/recognition/recognition_input.hpp"

namespace navasync {

/// Recomputes the attributes of `s` that follow from its geometry, class and
/// staff (deskewed coordinates), except those named in `keep`:
///  * noteheads, rests: staff_step (removed when there is no staff);
///  * rests: line_step for whole (hanging) and half (sitting) rests;
///  * clefs: shape, reference_step, reference_line, measured_step, change;
///  * flags: count (from the class);
///  * stems: length_interlines, width_px.
void deriveAttributes(MusicalSymbol& s, const StaffDetectionResult& staves, const std::set<std::string>& keep = {});

/// Points stored as attributes (stem ends, beam ends: keys "*_x"/"*_y")
/// follow a box moved or resized from `from` to `s.bounds`; the beam slope
/// is recomputed. Keys in `keep` are left alone.
void remapPointAttributes(MusicalSymbol& s, const BoundingBox& from, const std::set<std::string>& keep = {});

/// Attribute helpers.
void setSymbolAttribute(MusicalSymbol& s, const std::string& key, double value);
bool hasSymbolAttribute(const MusicalSymbol& s, std::string_view key);
void eraseSymbolAttribute(MusicalSymbol& s, std::string_view key);

/// A stem from a line drawn by the user from `a` to `b` (a click when a == b).
/// With `snap`, the line moves to the nearest vertical ink (within half an
/// interline) and follows that ink to the stem's ends. The direction comes
/// from the noteheads touching one end; those noteheads are suggested as
/// notehead–stem links (several for a chord).
Result<SymbolProposal> proposeStem(const RecognitionInput& input, const SymbolGraph& graph, Point a, Point b,
                                   bool snap);

/// A beam from a line drawn by the user (`stems` empty), or joining the free
/// ends of `stems` (the line is then optional). The beam level counts the
/// beams already on those stems nearer their free ends; inner levels are
/// placed towards the heads. Stems the beam crosses are suggested as
/// beam–stem links. One stem gives a partial beam.
Result<SymbolProposal> proposeBeam(const RecognitionInput& input, const SymbolGraph& graph,
                                   std::optional<std::pair<Point, Point>> line, const std::vector<SymbolId>& stems);

/// A flag on a stem: `stem`, or the stem whose free end is nearest to
/// `point`. `count` 1..4 (single .. quadruple). The flag hangs from the free
/// end on the right of the stem; the box is fitted to the ink when there is
/// some.
Result<SymbolProposal> proposeFlag(const RecognitionInput& input, const SymbolGraph& graph,
                                   std::optional<SymbolId> stem, std::optional<Point> point, int count);

/// A symbol whose box (deskewed) the user drew: nearest staff (with
/// alternatives), duplicates, derived attributes, and a class suggestion
/// when `symbol.subtype` is empty (noteheads: filled/hollow from the ink;
/// clefs and rests: the recogniser run on the box with some context; else
/// the first class, to be chosen by the user).
Result<SymbolProposal> describeSymbol(const RecognitionInput& input, const RecognitionConfig& config,
                                      const SymbolGraph& graph, MusicalSymbol symbol);

/// Relationships the geometry supports for an existing symbol (`links`:
/// the symbol is `from` when `new_is_from`), nearest first, excluding those
/// that exist already; and its nearest staff. Suggestions only: nothing is
/// changed, and only geometrically plausible pairs are proposed
///  * notehead ↔ stem: the head touches the stem near its head end (several
///    heads may share a stem: chords);
///  * beam ↔ stem: the beam's line crosses the stem;
///  * flag ↔ stem: the flag starts at the stem's free end.
struct LinkSuggestions {
  SymbolId id;
  std::vector<ProposedLink> links;
  StaffAssociation staff;
};
Result<LinkSuggestions> suggestLinks(const StaffDetectionResult& staves, const SymbolGraph& graph, const SymbolId& id);

/// Free (beam/flag) end and head end of a stem, from its attributes, else
/// its class (up: free end at the top).
std::pair<Point, Point> stemEnds(const MusicalSymbol& stem);

}  // namespace navasync
