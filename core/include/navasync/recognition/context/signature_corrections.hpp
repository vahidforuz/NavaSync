#pragma once

// Manual correction of key and time signatures (step 13.4.3).
//
// A correction is a symbol of the corrected symbol graph, of type
// kKeySignature or kTimeSignature, edited with the ordinary correction
// editor. Undo/redo, project persistence (correction sets) and the
// protection of corrections when a page is processed again are therefore
// those of every other manual correction.
//
// Each correction symbol stands at the place of a signature (its bounds, on
// its staff) and overrides every automatic occurrence found there:
//   * a value correction or an added signature: the occurrence is replaced
//     by the user's value (provenance "manual");
//   * a verification: the same value, confirmed (provenance "verified");
//   * a deletion ("deleted" = 1): the automatic occurrences there are
//     suppressed and listed as deleted. Because the match is geometric,
//     a deleted detection does not come back when recognition runs again.
//
// Attributes of a correction symbol (numbers; booleans 0/1):
//   key:  "fifths" (-7..7), "unknown", "cancelled" (naturals)
//   time: "numerator", "denominator", "unknown"; subtype numeric|common|cut
//   both: "deleted", "courtesy", "repeated", "effective_x" (deskewed x at
//         which it takes effect; e.g. a corrected measure association),
//         "verification" (the automatic value confirmed unchanged: provenance
//         "verified" instead of "manual")
// Members of a corrected key signature are the sharps/flats (and naturals)
// of its staff inside its bounds: correcting the region corrects them.
//
// applySignatureCorrections() turns the automatic occurrences plus the
// correction symbols into the effective occurrences that context
// reconstruction and every export use. It never changes the graph.

#include <string>
#include <vector>

#include "navasync/correction/local_recognition.hpp"
#include "navasync/recognition/recognition_input.hpp"
#include "navasync/recognition/symbol_recognition.hpp"

namespace navasync {

/// Correction symbol types.
inline bool isSignatureCorrection(SymbolType type) noexcept {
  return type == SymbolType::kKeySignature || type == SymbolType::kTimeSignature;
}

/// A problem in one correction symbol ("" when valid). Errors refuse the
/// edit; `warning` is set for values that are kept but unsupported.
struct SignatureCorrectionCheck {
  std::string error;
  std::string warning;
};
SignatureCorrectionCheck checkSignatureCorrection(const MusicalSymbol& symbol);

/// Replaces `result.key_signatures` / `result.time_signatures` by the
/// effective occurrences (automatic ones overridden by the correction
/// symbols of `result.graph`), recomputes roles of corrected staves and the
/// per-staff segments. Idempotent.
void applySignatureCorrections(SymbolRecognitionResult& result, const StaffDetectionResult& staves);

/// Localized recognition in a region drawn by the user (deskewed), on one
/// staff: a proposed correction symbol (type kKeySignature/kTimeSignature,
/// region as bounds) to add, edit or discard. Never invents a value: when
/// nothing is read the proposal is "unknown" (attribute unknown = 1) and
/// `message` says why; method is "detector" (a reading), "ambiguous" (a
/// reading with doubts) or "none".
///  * time: the time-signature recogniser runs on the region's ink only,
///    ignoring automatic symbols inside the region (the user says it is a
///    signature);
///  * key: the sharps/flats of the staff inside the region are matched to
///    the standard pattern of the clef in effect (assumed treble, with a
///    warning, when no clef is recognised).
Result<SymbolProposal> proposeTimeSignature(const RecognitionInput& input, const SymbolGraph& graph, int staff,
                                            const BoundingBox& region);
Result<SymbolProposal> proposeKeySignature(const SymbolGraph& graph, const StaffDetectionResult& staves, int staff,
                                           const BoundingBox& region);

}  // namespace navasync
