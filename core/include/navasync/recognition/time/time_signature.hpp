#pragma once

#include "navasync/recognition/key/key_signature.hpp"

// Time signature recognition (step 13.2).
//
// Time signatures are recognised from the page image (the staff-removed
// image, gaps healed): numeric signatures as two stacked digit groups
// filling the upper and lower halves of the staff (each digit classified by
// normalised correlation with rendered digit prototypes and a hole-count
// check; multi-digit numbers are split by column gaps), common time (C)
// and cut time (C with a vertical stroke) by shape. Candidates must stand
// at a measure start (nothing but clefs, accidentals and barlines between
// the previous barline or the staff start and them); small numbers
// (fingerings, tuplets, measure numbers) and text fail the size and
// position tests. Failures are kept as ambiguous or unknown signatures:
// 4/4 is never assumed.
//
// Like key signatures, time signatures are not stored in the symbol graph;
// the graph is not modified.

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "navasync/common/result.hpp"
#include "navasync/models/staff.hpp"
#include "navasync/models/symbol.hpp"
#include "navasync/recognition/recognition_input.hpp"

namespace navasync {

struct MeasureStructure;

/// How the signature is written (kept even when the meter is known).
enum class TimeSignatureDisplay : int { kNumeric = 0, kCommon = 1, kCut = 2 };
/// "numeric", "common", "cut".
std::string_view toString(TimeSignatureDisplay d) noexcept;

enum class TimeSignatureStatus : int { kRecognized = 0, kAmbiguous = 1, kUnknown = 2 };
/// "recognized", "ambiguous", "unknown".
std::string_view toString(TimeSignatureStatus s) noexcept;

enum class TimeSignatureRole : int { kInitial = 0, kChange = 1, kRepeated = 2, kCourtesy = 3 };
/// "initial", "change", "repeated", "courtesy".
std::string_view toString(TimeSignatureRole r) noexcept;

/// A meter, e.g. {6, 8}.
struct Meter {
  int numerator = 0;
  int denominator = 0;
  bool operator==(const Meter&) const = default;
  [[nodiscard]] std::string str() const { return std::to_string(numerator) + "/" + std::to_string(denominator); }
};

/// One classified digit of a numeric signature.
struct TimeDigit {
  BoundingBox bounds;
  bool upper = true;  // numerator
  std::optional<int> value;
  double score = 0.0;              // correlation with the best prototype
  std::vector<std::pair<int, double>> alternatives;  // other digits, by score
};

struct TimeSignature {
  std::string id;  // "T1", ... in reading order
  int staff_index = -1;
  int system_index = 0;
  BoundingBox bounds;
  TimeSignatureDisplay display = TimeSignatureDisplay::kNumeric;
  /// Unset when unresolved (never defaulted).
  std::optional<Meter> meter;
  TimeSignatureStatus status = TimeSignatureStatus::kUnknown;
  TimeSignatureRole role = TimeSignatureRole::kInitial;
  double score = 0.0;
  std::vector<TimeDigit> digits;
  /// Other readings ("3/8"), by score.
  std::vector<std::pair<Meter, double>> alternatives;
  /// Automatic symbols overlapping it (probably misread parts of it).
  std::vector<SymbolId> conflicts;
  /// Set by associateTimeSignatures().
  std::string measure_id;
  int measure_index = 0;
  std::vector<std::string> warnings;

  // --- manual correction (step 13.4.3, see signature_corrections.hpp) ---
  /// "automatic", "manual" or "verified".
  std::string provenance = "automatic";
  /// Confirmed by a user.
  bool user_confirmed = false;
  std::string correction_id;
  std::vector<std::string> replaces;
  /// A value entered by the user that is not a supported meter (kept as
  /// entered; `meter` is then unset and the status unknown).
  std::optional<Meter> unsupported;
  /// Corrected effective position (deskewed x).
  std::optional<double> effective_x;
};

/// Meter in effect on a staff from x on.
struct TimeSegment {
  int staff_index = -1;
  double x_from = 0.0;
  std::optional<Meter> meter;
  std::string signature_id;
};

/// Rejected candidate (diagnostics).
struct TimeCandidate {
  int staff_index = -1;
  BoundingBox bounds;
  std::string rejection;
};

struct TimeSignatureConfig {
  /// Digit height range (interlines); each digit fills half the staff.
  double min_digit_height = 1.35;
  double max_digit_height = 2.7;
  /// Tolerance on a digit's top/bottom vs the staff line it should reach.
  double edge_tolerance = 0.75;
  /// Components closer than this (interlines) form one glyph cluster.
  double cluster_gap = 0.25;
  /// Digit correlation needed for recognised / ambiguous digits.
  double min_digit_score = 0.62;
  double min_ambiguous_digit_score = 0.45;
  /// A digit whose best and second-best scores differ less is ambiguous.
  double min_digit_margin = 0.03;
  /// Common/cut time shape score needed.
  double min_shape_score = 0.6;
  /// Meter in effect before the page (carried from the previous page).
  std::optional<Meter> initial;
  /// Drop uncertain readings that no other staff of their system supports.
  /// Off for localized recognition in a region drawn by the user, where the
  /// other staves are outside the input and the user asserts a signature.
  bool require_system_support = true;
  bool keep_rejected = true;

  [[nodiscard]] Status validate() const;
};

struct TimeSignatureResult {
  std::vector<TimeSignature> signatures;
  std::vector<TimeSegment> segments;
  std::vector<TimeCandidate> rejected;
  std::vector<std::string> warnings;
  double elapsed_ms = 0.0;

  [[nodiscard]] const TimeSignature* find(std::string_view id) const;
  /// Meter in effect at (staff, x); nullopt when unknown (no default).
  [[nodiscard]] std::optional<Meter> meterAt(int staff_index, double x) const;
  /// Deleted by the user (step 13.4.3).
  std::vector<DeletedSignature> deleted;
  /// Automatic occurrences replaced or suppressed by corrections.
  std::vector<TimeSignature> overridden;
};

/// Classifies a binary glyph image (ink = non-zero) as a digit: scores of
/// the ten digits, best first.
std::vector<std::pair<int, double>> classifyDigit(const cv::Mat& glyph);

/// Recognises the time signatures of a page. `graph` provides the symbols
/// already recognised (barlines, clefs, notes) for the position tests and
/// the manual work to respect.
Result<TimeSignatureResult> recognizeTimeSignatures(const RecognitionInput& input, const SymbolGraph& graph,
                                                    const TimeSignatureConfig& config = {});

/// Fills measure_id / measure_index of each signature from the measures of
/// its page (the measure starting at or containing it).
void associateTimeSignatures(TimeSignatureResult& result, const MeasureStructure& measures);

}  // namespace navasync
