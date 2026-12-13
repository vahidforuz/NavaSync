#pragma once

// Step 16: written musical duration — exact rational arithmetic in
// quarter-note units, note types, dots, tuplet ratios and the duration
// record attached to interpreted notes and rests. Written duration only:
// no tempo, no elapsed time.

#include <compare>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "navasync/models/symbol.hpp"

namespace navasync {

/// A normalised fraction (denominator > 0, gcd 1). Arithmetic returns
/// nullopt on overflow or a zero denominator instead of wrapping.
struct Rational {
  std::int64_t num = 0;
  std::int64_t den = 1;

  /// nullopt when `d` is 0 or normalisation overflows.
  static std::optional<Rational> make(std::int64_t n, std::int64_t d) noexcept;
  static Rational integer(std::int64_t n) noexcept { return {n, 1}; }

  [[nodiscard]] std::optional<Rational> plus(const Rational& o) const noexcept;
  [[nodiscard]] std::optional<Rational> minus(const Rational& o) const noexcept;
  [[nodiscard]] std::optional<Rational> times(const Rational& o) const noexcept;
  [[nodiscard]] std::optional<Rational> dividedBy(const Rational& o) const noexcept;
  [[nodiscard]] double value() const noexcept { return static_cast<double>(num) / static_cast<double>(den); }
  /// "3/2", or "4" for an integer.
  [[nodiscard]] std::string str() const;

  bool operator==(const Rational& o) const noexcept = default;  // both normalised
  std::strong_ordering operator<=>(const Rational& o) const noexcept;
};

/// Written note (or rest) types, longest first; values are stable.
enum class NoteType : int {
  kBreve = 0,
  kWhole = 1,
  kHalf = 2,
  kQuarter = 3,
  kEighth = 4,
  k16th = 5,
  k32nd = 6,
  k64th = 7,
  k128th = 8,
};
inline constexpr int kNoteTypeCount = 9;

/// MusicXML-style names: "breve", "whole", "half", "quarter", "eighth",
/// "16th", "32nd", "64th", "128th".
std::string_view toString(NoteType type) noexcept;
std::optional<NoteType> parseNoteType(std::string_view name) noexcept;
/// "Breve", "Whole", ..., "Sixteenth", "Thirty-second", ...
std::string_view noteTypeLabel(NoteType type) noexcept;
/// Duration of the undotted type in quarter notes (breve 8 ... 128th 1/32).
Rational baseDuration(NoteType type) noexcept;
/// Quarter plus `levels` beams/flags (1 eighth ... 5 128th); nullopt beyond.
std::optional<NoteType> noteTypeForLevels(int levels) noexcept;
/// Rest symbol class of step 10 ("whole", ..., "thirty_second").
std::optional<NoteType> noteTypeOfRestClass(std::string_view rest_class) noexcept;

inline constexpr int kMaxDots = 3;
/// base × (2 − 1/2^dots): one dot ×3/2, two ×7/4, three ×15/8. nullopt for
/// dots outside 0..kMaxDots.
std::optional<Rational> dottedDuration(const Rational& base, int dots) noexcept;

/// `actual` notes in the time of `normal` (a triplet is 3:2).
struct TupletRatio {
  int actual = 0;
  int normal = 0;
  bool operator==(const TupletRatio&) const = default;
  [[nodiscard]] bool valid() const noexcept { return actual > 0 && normal > 0 && actual <= 64 && normal <= 64; }
};
/// written × normal / actual (an eighth in a triplet: 1/3).
std::optional<Rational> tupletDuration(const Rational& written, const TupletRatio& ratio) noexcept;

/// Expected content of a measure: numerator × 4 / denominator quarters.
std::optional<Rational> measureCapacity(int numerator, int denominator) noexcept;

/// "Dotted quarter", "Double-dotted eighth", "Whole", "Unknown".
std::string durationLabel(std::optional<NoteType> type, int dots);

enum class DurationStatus : int {
  kResolved = 0,
  kAmbiguous = 1,    // a best reading with alternatives
  kUnresolved = 2,   // critical evidence missing: no definitive duration
  kUnsupported = 3,  // evidence of a structure not interpreted (too many beams or dots, tremolo, ...)
};
std::string_view toString(DurationStatus s) noexcept;

enum class DurationSource : int {
  kAutomatic = 0,
  kManualOverride = 1,
  kVerified = 2,
};
std::string_view toString(DurationSource s) noexcept;

struct DurationCandidate {
  std::optional<NoteType> type;
  int dots = 0;
  std::optional<Rational> written;
  std::string reason;
};

/// Duration of one interpreted note or rest. Base type and dot count are
/// kept apart from the calculated durations (for MusicXML).
struct NoteDuration {
  std::optional<NoteType> type;
  int dots = 0;
  std::optional<Rational> base;
  std::optional<Rational> written;    // base with dots
  std::optional<Rational> effective;  // written within a tuplet (= written without)
  std::optional<TupletRatio> tuplet;
  /// Rest filling its measure (written = the measure capacity).
  bool full_measure = false;
  /// Multi-measure rest (count of measures) — not recognised yet; settable by hand.
  std::optional<int> multi_measure_count;

  // Graphical evidence.
  std::optional<SymbolId> stem;
  std::vector<SymbolId> beams;
  std::vector<SymbolId> flags;
  std::vector<SymbolId> dot_symbols;
  int beam_levels = 0;
  int flag_levels = 0;

  DurationStatus status = DurationStatus::kUnresolved;
  DurationSource source = DurationSource::kAutomatic;
  bool manual_override = false;
  bool verified = false;
  /// The automatic reading when a manual one replaces or contradicts it.
  std::optional<std::string> automatic_label;
  std::vector<DurationCandidate> candidates;
  std::vector<std::string> warnings;

  [[nodiscard]] std::string label() const { return durationLabel(type, dots); }
};

}  // namespace navasync
