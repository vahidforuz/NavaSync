#pragma once

// Step 16: augmentation dot detection.
//
// Candidates are small, round connected components of the staff-removed
// image that are not part of an already recognised symbol. A candidate is an
// augmentation dot only when it lies to the right of a notehead or rest, at
// its height (a note on a line has its dot in the space above or below), or
// continues another dot of the same note (double and triple dots). Dots
// centred over a notehead (staccato, fermata), repeat dots beside barlines,
// and components without such a note or rest are rejected with a reason.
// All sizes are relative to the local interline (resolution independent).
//
// Accepted dots become kAugmentationDot symbols ("P<n>") linked to their
// note or rest (kAugmentationDotNotehead / kAugmentationDotRest); a dot
// that fits several notes nearly equally well is linked to each of them
// with `ambiguous` set.

#include <string>
#include <vector>

#include <opencv2/core/mat.hpp>

#include "navasync/common/result.hpp"
#include "navasync/models/symbol.hpp"
#include "navasync/recognition/recognition_input.hpp"

namespace navasync {

struct AugmentationDotConfig {
  /// Dot diameter range, in interlines.
  double min_size = 0.2;
  double max_size = 0.7;
  /// Maximum width/height ratio.
  double max_aspect = 1.7;
  /// Minimum ink fraction of the bounding box (a disc fills ~0.79).
  double min_fill = 0.5;
  /// Horizontal gap from the note's or rest's right edge to the first dot,
  /// in interlines.
  double min_gap = -0.15;
  double max_gap = 2.0;
  /// Maximum vertical offset from the notehead centre (interlines); a note
  /// on a line has its dot half an interline above or below.
  double max_vertical = 0.8;
  /// Next dot of the same note: horizontal gap and height tolerance.
  double chain_gap = 1.2;
  double chain_vertical = 0.3;
  /// Score margin below which two notes are equally plausible.
  double ambiguity_margin = 0.2;
  /// Keep rejected candidates in the result (debug overlay).
  bool keep_rejected = true;

  [[nodiscard]] Status validate() const;
};

struct DotAnchor {
  SymbolId symbol;  // notehead or rest
  double score = 0.0;  // lower is better
};

struct AugmentationDot {
  SymbolId id;
  std::size_t page_index = 0;
  int staff_index = -1;
  BoundingBox bounds;
  Point center;
  double diameter = 0.0;  // pixels
  double fill = 0.0;
  /// The note(s) or rest(s) lengthened, best first; several = ambiguous.
  std::vector<DotAnchor> anchors;
  /// 1 for the first dot after the note, 2 for the second, ...
  int order = 1;
  bool ambiguous = false;
  double confidence = 0.0;
};

struct RejectedDot {
  BoundingBox bounds;
  std::string reason;  // part_of_symbol, staccato_or_fermata, repeat_dot, no_note, shape
};

struct AugmentationDotResult {
  std::vector<AugmentationDot> dots;
  std::vector<RejectedDot> rejected;
  int candidates = 0;
  std::vector<std::string> warnings;
};

class AugmentationDotDetector {
 public:
  explicit AugmentationDotDetector(AugmentationDotConfig config = {}) : config_(config) {}
  /// `graph`: the recognised symbols (noteheads, rests and everything that
  /// must not be mistaken for a dot). Ids are "P1", "P2", ... in x order.
  [[nodiscard]] Result<AugmentationDotResult> detect(const RecognitionInput& input, const SymbolGraph& graph) const;

 private:
  AugmentationDotConfig config_;
};

/// Adds the dots and their relationships to the graph.
void applyAugmentationDots(SymbolGraph& graph, const AugmentationDotResult& result, const CoordinateTransform& transform);

/// 16_augmentation_dots.png: accepted dots (violet) linked to their notes,
/// ambiguous links dashed orange, rejected candidates grey with a reason.
struct OverlayBackground;
Result<cv::Mat> drawAugmentationDotOverlay(const OverlayBackground& background, const SymbolGraph& graph,
                                           const AugmentationDotResult* detection);

}  // namespace navasync
