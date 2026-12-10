#pragma once

// Rest detection and classification (phase 2, step 10).

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "navasync/common/result.hpp"
#include "navasync/models/symbol.hpp"
#include "navasync/recognition/recognition_input.hpp"

namespace navasync {

enum class RestType : int {
  kUnknown = 0,
  kWhole = 1,
  kHalf = 2,
  kQuarter = 3,
  kEighth = 4,
  kSixteenth = 5,
  kThirtySecond = 6,
};
std::string_view toString(RestType type) noexcept;

/// Parameters of rest recognition (lengths in interlines).
struct RestRecognitionConfig {
  // Whole/half rests: filled rectangles touching a (staff or ledger) line.
  double rect_min_width = 0.7;
  double rect_max_width = 1.8;
  double rect_min_height = 0.28;
  double rect_max_height = 0.75;
  double rect_min_fill = 0.85;
  /// Distance of the touching edge from the line centre.
  double max_line_contact = 0.2;
  // Quarter and flagged rests.
  double min_height = 1.6;
  double max_height = 5.2;
  double min_width = 0.4;
  double max_width = 1.7;
  /// Minimum horizontal swing of the quarter-rest zigzag.
  double zigzag_amplitude = 0.2;
  /// Rests must lie within this distance of a staff (outside its lines).
  double max_staff_distance = 4.0;
  double min_confidence = 0.4;
  double ambiguity_margin = 0.15;
  bool keep_rejected = true;

  [[nodiscard]] Status validate() const;
};

struct Rest {
  SymbolId id;
  std::size_t page_index = 0;
  int staff_index = -1;
  BoundingBox bounds;
  Point center;
  RestType type = RestType::kUnknown;
  /// Continuous staff step of the glyph centre.
  double staff_step = 0.0;
  /// Whole/half rests: the step of the line they hang from / sit on.
  int line_step = 0;
  /// Flagged rests: number of hooks found (0 for other rests).
  int hooks = 0;
  RecognitionConfidence confidence = 0.0;
  RecognitionStatus status = RecognitionStatus::kRecognized;
  std::vector<AlternativeClassification> alternatives;
};

struct RestCandidate {
  BoundingBox bounds;
  int staff_index = -1;
  bool rectangle = false;
  double width = 0.0, height = 0.0;  // interlines
  double fill = 0.0;
  double top_contact = 0.0, bottom_contact = 0.0;  // distance of edges to lines (interlines)
  int turns = 0;            // zigzag turns of the centre line
  int holes = 0;            // enclosed holes (rests have none)
  double split_rows = 0.0;  // fraction of rows with two or more ink runs
  int hooks = 0;            // hooks left of the spine
  int hooks_from_height = 0;
  double spine_rms = 0.0;   // residual of the right-edge line fit (interlines)
  double spine_slope = 0.0; // dx/dy of the right edge
  double score = 0.0;
  bool accepted = false;
  std::string rejection;
};

struct RestRecognitionResult {
  std::vector<Rest> rests;
  std::vector<RestCandidate> candidates;
  std::vector<std::string> warnings;
  double elapsed_ms = 0.0;
};

/// Finds rests among the page's remaining components: whole/half rests as
/// filled rectangles whose upper (whole) or lower (half) edge touches a
/// line; quarter rests as a zigzag stroke; eighth to 32nd rests as a slanted
/// spine with hooks on its left (counted, and cross-checked with the
/// glyph's height). Ink already recognised as noteheads, stems, beams,
/// flags or clefs (`occupied`, may be empty) is ignored.
class RestRecognizer {
 public:
  explicit RestRecognizer(RestRecognitionConfig config = {});
  [[nodiscard]] const RestRecognitionConfig& config() const noexcept { return config_; }
  [[nodiscard]] Result<RestRecognitionResult> recognize(const RecognitionInput& input,
                                                        const std::vector<BoundingBox>& occupied = {}) const;

 private:
  RestRecognitionConfig config_;
};

}  // namespace navasync
