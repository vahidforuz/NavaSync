#pragma once

// Key signature recognition (phase 3, step 13.1).
//
// Works on the symbol graph after accidentals, clefs and barlines: the
// accidentals near the start of every staff, after a clef and after a
// barline are grouped, the group's line pattern is validated against the
// standard order and clef-relative positions of the 15 key signatures
// (7 flats .. 7 sharps), cancellation naturals are recognised, and every
// signature gets a role (initial, restatement, change, courtesy, repeated)
// along the page. The mode (major/minor) is never inferred.

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "navasync/common/result.hpp"
#include "navasync/models/staff.hpp"
#include "navasync/models/symbol.hpp"

namespace navasync {

/// Clefs whose key signature patterns are known.
enum class KeyClef : int { kTreble = 0, kBass = 1, kAlto = 2, kTenor = 3 };

/// "treble", "bass", "alto", "tenor" (unknown names give nullopt).
std::optional<KeyClef> keyClefOf(std::string_view clef_subtype) noexcept;

/// Staff steps (0 = top line, downwards) of the standard sharp (`sharps` true)
/// or flat signature members in order, for a clef. Seven entries.
const std::array<int, 7>& keySignatureSteps(KeyClef clef, bool sharps) noexcept;

enum class KeySignatureStatus : int {
  kRecognized = 0,
  kAmbiguous = 1,  // a best reading exists but another is close, or the pattern is irregular
  kUnknown = 2,    // accidentals found but no standard signature fits
};
std::string_view toString(KeySignatureStatus s) noexcept;

enum class KeySignatureRole : int {
  kInitial = 0,      // first signature of the staff on the page
  kRestatement = 1,  // same key restated at a system start
  kChange = 2,       // an effective key change
  kCourtesy = 3,     // cautionary change at the end of a system (takes effect on the next)
  kRepeated = 4,     // the current key written again mid-system (no change)
};
std::string_view toString(KeySignatureRole r) noexcept;

struct KeySignature {
  std::string id;  // "K1", "K2"... in reading order
  int staff_index = -1;
  int system_index = -1;
  /// Horizontal extent (deskewed), members included; for an implicit
  /// signature the anchor position.
  double x_left = 0.0, x_right = 0.0;
  /// -7 (7 flats) .. +7 (7 sharps); nullopt when unknown.
  std::optional<int> fifths;
  /// Naturals cancelling the previous key (written before the new one).
  int cancelled = 0;
  KeySignatureStatus status = KeySignatureStatus::kRecognized;
  KeySignatureRole role = KeySignatureRole::kInitial;
  /// No accidentals written: the staff starts in C (or carries the key over).
  bool implicit = false;
  /// What precedes it: "staff_start", "clef" or "barline".
  std::string anchor;
  std::string clef;  // clef subtype used for the pattern ("" = assumed treble)
  double score = 0.0;
  std::vector<SymbolId> members;       // sharps / flats, left to right
  std::vector<SymbolId> cancellations; // naturals, left to right
  /// Other readings (fifths, score), best first.
  std::vector<std::pair<int, double>> alternatives;
  /// A member was verified or edited by the user.
  bool user_confirmed = false;
  std::vector<std::string> warnings;

  // --- manual correction (step 13.4.3, see signature_corrections.hpp) ---
  /// "automatic", "manual" (added or changed by a user) or "verified"
  /// (the automatic reading confirmed by a user).
  std::string provenance = "automatic";
  /// Correction symbol that produced this occurrence ("K100001"); empty for
  /// an automatic reading.
  std::string correction_id;
  /// Automatic occurrences the correction replaced.
  std::vector<std::string> replaces;
  /// Region drawn by the user (deskewed), when it has no members.
  std::optional<BoundingBox> region;
  /// Position (deskewed x) at which the signature takes effect, when the
  /// user corrected it (otherwise derived from its graphical position).
  std::optional<double> effective_x;
};

/// The key in effect on a staff from x onwards.
struct KeySegment {
  int staff_index = -1;
  double x_from = 0.0;
  std::optional<int> fifths;
  std::string signature_id;
};

/// A signature (key or time) deleted by a user: the correction symbol that
/// suppresses the automatic occurrences found at its place.
struct DeletedSignature {
  std::string correction_id;
  int staff_index = -1;
  BoundingBox bounds;
  std::vector<std::string> replaces;
};

struct KeySignatureConfig {
  /// The first member starts within this distance (interlines) after the
  /// anchor (staff start, clef, barline).
  double reach = 2.6;
  /// Maximum edge-to-edge gap between consecutive members.
  double max_gap = 1.1;
  /// Step tolerance of a member around its standard position.
  double step_tolerance = 0.65;
  /// Scores for recognised / ambiguous signatures.
  double min_score = 0.75;
  double min_ambiguous_score = 0.45;
  /// A notehead starting closer than this (interlines) right of the last
  /// member at its height makes that member a local accidental.
  double local_gap = 0.6;
  /// Key at the start of the page (from previous pages), if known.
  std::optional<int> initial_fifths;

  [[nodiscard]] Status validate() const;
};

struct KeySignatureResult {
  std::vector<KeySignature> signatures;  // reading order
  std::vector<KeySegment> segments;      // per staff, x order
  /// Accidentals assigned to signatures (members and cancellations).
  std::vector<SymbolId> signature_accidentals;
  std::vector<std::string> warnings;

  [[nodiscard]] const KeySignature* find(std::string_view id) const;
  /// Key in effect at x on a staff (nullopt: unknown).
  [[nodiscard]] std::optional<int> keyAt(int staff_index, double x) const;
  /// Deleted by the user (step 13.4.3).
  std::vector<DeletedSignature> deleted;
  /// Automatic occurrences replaced or suppressed by corrections (kept so
  /// that corrections can be applied again, e.g. after an undo).
  std::vector<KeySignature> overridden;
};

/// Recognises the key signatures of a page from its symbol graph.
Result<KeySignatureResult> recognizeKeySignatures(const SymbolGraph& graph, const StaffDetectionResult& staves,
                                                  const KeySignatureConfig& config = {});

/// Writes the outcome into the accidentals' "context" attribute: members
/// and cancellations become key-signature accidentals (automatic links to
/// noteheads are removed); accidentals the step-11 heuristic marked as key
/// signature but that belong to no signature become local (linked) or
/// unknown. Accidentals verified or edited by the user, and accidentals with
/// a manual notehead link, are never changed. Returns the number changed.
int applyKeySignatureContexts(SymbolGraph& graph, const KeySignatureResult& result);

}  // namespace navasync
