#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <opencv2/core/types.hpp>

#include "navasync/models/geometry.hpp"

namespace navasync {

/// Kind of a recognised musical symbol. Values are part of the serialised
/// format and the future C ABI: never renumber, only append. Kinds that no
/// recogniser produces yet are reserved for later phases.
enum class SymbolType : int {
  kUnknown = 0,
  kNotehead = 1,
  kStem = 2,
  kBeam = 3,
  kFlag = 4,
  kClef = 5,
  kRest = 6,
  kAccidental = 7,  // step 11
  kBarline = 8,     // step 12 (single, double, final and repeat barlines)
  // Key/time signature corrections (step 13; recognised signatures are not symbols).
  kKeySignature = 9,
  kTimeSignature = 10,
  kLedgerLine = 11,  // step 14: a ledger line ("G" ids), linked to the noteheads it supports
  kRepeatDot = 12,  // step 12: a dot of a repeat sign, linked to its barline
  kAugmentationDot = 13,  // step 16: a dot lengthening a note or rest ("P" ids)
  // Step 16.6: a note or rest inserted by the user in the digital score
  // ("E" ids; subtype "note" or "rest"). It has no image evidence: its box is
  // empty and its centre only orders it within its staff and measure.
  kMusicalEvent = 14,
};
/// Highest SymbolType value (for iteration over every kind).
inline constexpr SymbolType kLastSymbolType = SymbolType::kMusicalEvent;

/// "notehead", "stem", ... (stable, used in JSON).
std::string_view toString(SymbolType type) noexcept;
/// One-letter prefix used in symbol identifiers ("N", "S", "B", ...).
char idPrefix(SymbolType type) noexcept;

/// Identifier of a symbol, unique and stable within one recognition result
/// of one page: the symbol type plus a 1-based index assigned in a
/// deterministic reading order (staff, then x, then y). Serialised as
/// "<prefix><index>", e.g. "N12" (notehead 12) or "S3" (stem 3).
struct SymbolId {
  SymbolType type = SymbolType::kUnknown;
  std::uint32_t index = 0;  // 0 = invalid

  [[nodiscard]] bool valid() const noexcept { return index != 0; }
  [[nodiscard]] std::string str() const;
  /// Parse "N12" etc.; nullopt if malformed.
  static std::optional<SymbolId> parse(std::string_view text);

  friend bool operator==(const SymbolId&, const SymbolId&) = default;
  friend auto operator<=>(const SymbolId&, const SymbolId&) = default;
};

/// Axis-aligned pixel rectangle (x, y, width, height).
using BoundingBox = cv::Rect;
/// Sub-pixel point.
using Point = cv::Point2d;

/// Recognition confidence in [0, 1].
using RecognitionConfidence = double;

/// Clamp to [0, 1] (NaN → 0).
RecognitionConfidence clampConfidence(double value) noexcept;

/// An alternative interpretation of a symbol, e.g. {"whole", 0.31} for a
/// hollow notehead classified as "half". Labels are the stable subtype
/// strings of the symbol kind.
struct AlternativeClassification {
  std::string label;
  RecognitionConfidence confidence = 0.0;
};

/// Recognition state of a symbol.
enum class RecognitionStatus : int {
  kRecognized = 0,  // classified with sufficient confidence and margin
  kAmbiguous = 1,   // plausible, but alternatives score close; see alternatives
  kUnresolved = 2,  // a candidate whose class could not be decided (unknown)
};
std::string_view toString(RecognitionStatus status) noexcept;

/// Where a symbol comes from. Values are serialised ("automatic", "manual");
/// never renumber.
enum class SymbolOrigin : int {
  kAutomatic = 0,  // produced by a recogniser (possibly corrected since: user_edited)
  kManual = 1,     // added by a user during manual correction
};
std::string_view toString(SymbolOrigin origin) noexcept;
/// Parse "automatic"/"manual"; false if unknown.
bool parseSymbolOrigin(std::string_view text, SymbolOrigin& origin);

/// A symbol in the common, recogniser-independent representation consumed by
/// later stages (pitch, rhythm, MusicXML) and by future editing tools.
///
/// Geometry is in the coordinates of the processed (deskewed) page that the
/// recognisers ran on; `original_bounds`/`original_center` are the same
/// geometry mapped back onto the imported page through the deskew transform
/// (the bounding box of the mapped corners), so a symbol can be displayed and
/// selected on the original scan.
struct MusicalSymbol {
  SymbolId id;
  SymbolType type = SymbolType::kUnknown;
  /// Stable kind-specific class label ("filled", "up", "treble", "quarter", ...).
  std::string subtype;
  std::size_t page_index = 0;
  /// Index of the associated staff on the page, -1 when none.
  int staff_index = -1;
  BoundingBox bounds;
  Point center;
  BoundingBox original_bounds;
  Point original_center;
  RecognitionConfidence confidence = 0.0;
  RecognitionStatus status = RecognitionStatus::kRecognized;
  std::vector<AlternativeClassification> alternatives;
  /// Kind-specific measurements (e.g. "staff_step", "length", "level"),
  /// numeric; booleans are 0/1. Kept generic so that later stages and
  /// editing tools can read them without knowing every recogniser.
  std::vector<std::pair<std::string, double>> attributes;
  /// True when the symbol was created or changed by a user during manual
  /// correction; recognisers always set false.
  bool user_edited = false;
  /// Automatic detection or manual addition. Manual symbols carry no
  /// recognition confidence (`confidence` is 0 and serialised as null).
  SymbolOrigin origin = SymbolOrigin::kAutomatic;
  /// Confirmed as correct by a user.
  bool verified = false;

  /// Value of an attribute, or `fallback` when absent.
  [[nodiscard]] double attribute(std::string_view key, double fallback = 0.0) const;
};

/// Kind of a relationship between two symbols. Never renumber.
enum class RelationshipKind : int {
  kNoteheadStem = 0,  // from notehead to the stem attached to it
  kBeamStem = 1,      // from beam to a stem it joins
  kFlagStem = 2,      // from flag to the stem carrying it
  kClefStaff = 3,     // reserved: clef applies to a staff (staff_index holds it)
  kAccidentalNotehead = 4,  // from accidental to the notehead it alters
  kRepeatDotBarline = 5,    // from a repeat dot to the barline whose repeat sign it completes
  kLedgerLineNotehead = 6,  // step 14: from a ledger line to a notehead it supports (many-to-many)
  kAugmentationDotNotehead = 7,  // step 16: from an augmentation dot to the notehead it lengthens
  kAugmentationDotRest = 8,      // step 16: from an augmentation dot to the rest it lengthens
};
/// Highest RelationshipKind value (for iteration over every kind).
inline constexpr RelationshipKind kLastRelationshipKind = RelationshipKind::kAugmentationDotRest;
std::string_view toString(RelationshipKind kind) noexcept;

/// A directed relationship ("from" belongs to / attaches to "to").
struct SymbolRelationship {
  SymbolId from;
  SymbolId to;
  RelationshipKind kind = RelationshipKind::kNoteheadStem;
  RecognitionConfidence confidence = 0.0;
  /// True when another candidate relationship for `from` scored nearly as
  /// well; all such candidates are kept so a later stage (or the user) can
  /// resolve them.
  bool ambiguous = false;
  /// Created by a user during manual correction (as opposed to a recogniser).
  bool manual = false;
};

/// All symbols of a page and their relationships.
class SymbolGraph {
 public:
  void add(MusicalSymbol symbol) { symbols_.push_back(std::move(symbol)); }
  void relate(SymbolRelationship relationship) { relationships_.push_back(relationship); }

  [[nodiscard]] const std::vector<MusicalSymbol>& symbols() const noexcept { return symbols_; }
  [[nodiscard]] const std::vector<SymbolRelationship>& relationships() const noexcept { return relationships_; }

  [[nodiscard]] const MusicalSymbol* find(const SymbolId& id) const;
  /// Relationships in which `id` takes part (either end).
  [[nodiscard]] std::vector<SymbolRelationship> relationshipsOf(const SymbolId& id) const;
  [[nodiscard]] std::vector<const MusicalSymbol*> ofType(SymbolType type) const;
  [[nodiscard]] std::size_t count(SymbolType type) const;

  /// Remove a symbol and every relationship that refers to it. Returns false
  /// if the id is unknown. (Used for consolidation and future editing.)
  bool remove(const SymbolId& id);

  // Primitive edits used by manual correction (no consistency checks; see
  // CorrectionEditor for validated, undoable editing).
  /// Replace the symbol with the same id; false if unknown.
  bool replace(const MusicalSymbol& symbol);
  /// Remove only the symbol (relationships are left untouched).
  bool erase(const SymbolId& id);
  /// Remove the first relationship with the same ends and kind.
  bool unrelate(const SymbolRelationship& relationship);
  [[nodiscard]] bool hasRelationship(const SymbolId& from, const SymbolId& to, RelationshipKind kind) const;

  /// Fill original_bounds/original_center from bounds/center through the
  /// inverse of `transform` (processed → original page).
  void mapToOriginal(const CoordinateTransform& transform);

  /// True when all ids are unique and every relationship refers to existing
  /// symbols.
  [[nodiscard]] bool consistent() const;

 private:
  std::vector<MusicalSymbol> symbols_;
  std::vector<SymbolRelationship> relationships_;
};

/// Map a processed-image rectangle back to the source image (bounding box of
/// the four mapped corners).
BoundingBox mapRectToSource(const CoordinateTransform& transform, const BoundingBox& rect);

}  // namespace navasync
