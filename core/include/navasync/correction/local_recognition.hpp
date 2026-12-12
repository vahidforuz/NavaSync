#pragma once

// Recognition restricted to part of a page, for manual correction: the
// existing recognisers run on a copy of the page in which everything outside
// a window is blank. The window includes a margin of surrounding context, and
// staff geometry, scale and the deskew transform remain those of the whole
// page, so results are in page coordinates and use the same algorithms and
// parameters as a full run.

#include <string>
#include <vector>

#include "navasync/common/result.hpp"
#include "navasync/correction/symbol_editor.hpp"
#include "navasync/recognition/recognition_input.hpp"
#include "navasync/recognition/symbol_recognition.hpp"

namespace navasync {

/// `input` with its images blanked outside `window` (deskewed coordinates).
RecognitionInput maskedRecognitionInput(const RecognitionInput& input, const cv::Rect& window);

/// Runs the given recognition stages (and those they depend on) inside
/// `window` only.
Result<SymbolRecognitionResult> recognizeWindow(const RecognitionInput& input, const RecognitionConfig& config,
                                                const cv::Rect& window, const std::vector<RecognitionStage>& stages);

/// A symbol proposed for manual addition, for the user to confirm, adjust or
/// reject. Its id is not set; geometry is complete in both coordinate sets.
/// A relationship suggested for a proposed symbol; the proposed symbol is
/// `from` when `new_is_from`, else `to`.
struct ProposedLink {
  SymbolId other;
  RelationshipKind kind = RelationshipKind::kNoteheadStem;
  bool new_is_from = true;
  std::string reason;
  /// Geometric distance of the fit, in interlines (smaller is better).
  double distance = 0.0;
};

struct SymbolProposal {
  /// How the geometry was found:
  ///  "detector"  — the notehead detector accepted a head at this place;
  ///  "candidate" — the detector examined a candidate here but rejected it
  ///                (`message` gives its reason);
  ///  "ink"       — estimated from the ink around the point (no candidate);
  ///  "none"      — no ink found: a default-sized box centred on the point.
  std::string method;
  std::string message;
  MusicalSymbol symbol;
  StaffAssociation staff;
  /// Existing symbols this proposal probably duplicates (nearest first).
  std::vector<SymbolId> duplicates;
  /// Detector confidence of the head ("detector"), for information only:
  /// confirmed manual symbols carry no confidence.
  double detector_confidence = 0.0;
  /// Suggested relationships (the user decides which to create).
  std::vector<ProposedLink> links;
  /// Further symbols found with it, each linked to the proposed symbol by
  /// `extra_kind` (from the extra symbol to the proposed one), e.g. the
  /// repeat dots of a detected repeat barline.
  std::vector<MusicalSymbol> extras;
  RelationshipKind extra_kind = RelationshipKind::kRepeatDotBarline;
};

/// Single-click assisted notehead detection around `point` (deskewed page):
/// runs the notehead recogniser in a window sized from the local staff
/// spacing, picks the head nearest the point, and otherwise refines the
/// position and filled/hollow class from the ink. Never fails for lack of a
/// detection: the user can always force an addition.
Result<SymbolProposal> proposeNotehead(const RecognitionInput& input, const RecognitionConfig& config,
                                       const SymbolGraph& current, Point point);

/// Filled or hollow from the ink inside an elliptical head box (staff-removed
/// image): the share of ink in the inner ellipse, where hollow heads have
/// their hole. Returns "filled" or "hollow" and the measured share.
std::pair<std::string, double> estimateNoteheadFill(const cv::Mat& ink, const BoundingBox& box);

}  // namespace navasync
