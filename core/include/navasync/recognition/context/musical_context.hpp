#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "navasync/recognition/measure/measure.hpp"

namespace navasync {

/// A page's current, corrected inputs. Pointers need only live through resolve().
struct MusicalContextPage {
  const StaffDetectionResult* staves = nullptr;
  const MeasureStructure* measures = nullptr;
  const SymbolRecognitionResult* recognition = nullptr;
  const CoordinateTransform* transform = nullptr;
};

enum class ContextStatus { kResolved, kInherited, kPartial, kUnknown, kAmbiguous, kConflicting };
std::string_view toString(ContextStatus status) noexcept;

/// A value and its graphical source are separate: an occurrence may be a
/// repeat or a courtesy without changing the value in effect.
struct MusicalContext {
  std::string id;
  std::size_t page_index = 0;
  int system_index = -1;
  int staff_index = -1;
  std::string measure_id;
  int logical_measure_index = 0;
  double x = 0.0;  // deskewed position from which this context applies
  std::optional<std::string> clef;
  std::optional<int> fifths;  // mode deliberately unresolved
  std::optional<Meter> meter;
  std::optional<TimeSignatureDisplay> display;
  std::string clef_source, key_source, time_source;  // page-qualified IDs
  std::string clef_provenance, key_provenance, time_provenance;
  ContextStatus status = ContextStatus::kUnknown;
  /// Per field: resolved, inherited (carried from an earlier measure),
  /// partially_resolved (inferred from a grouped staff), ambiguous,
  /// conflicting or unknown. `status` summarises the three.
  ContextStatus clef_status = ContextStatus::kUnknown;
  ContextStatus key_status = ContextStatus::kUnknown;
  ContextStatus time_status = ContextStatus::kUnknown;
  std::vector<std::string> conflicts;
  std::vector<std::string> warnings;
};

struct MusicalContextChange {
  std::string context_id;
  std::string kind;  // clef, key, time
  std::string occurrence_id;
  std::string role;  // initial, change, repeated, courtesy, restatement
  double graphical_x = 0.0;
  double effective_x = 0.0;
  bool applied = false;
  std::vector<std::string> warnings;
};

struct MusicalContextResolutionResult {
  std::vector<MusicalContext> contexts;
  std::vector<MusicalContextChange> changes;
  std::vector<std::string> warnings;

  /// O(log n) lookup within a logical measure. Returns nullptr if absent.
  [[nodiscard]] const MusicalContext* contextAt(std::size_t page, int staff, std::string_view measure_id,
                                                double x) const;
  void rebuildIndex();

 private:
  std::map<std::tuple<std::size_t, int, std::string>, std::vector<std::size_t>> index_;
};

/// Rebuilds from current inputs; does not mutate recognitions or corrections.
class MusicalContextResolver {
 public:
  [[nodiscard]] Result<MusicalContextResolutionResult> resolve(const std::vector<MusicalContextPage>& pages) const;
};

/// Native exports. The recognized files contain graphical occurrences; the
/// context file contains effective states at measure starts and changes.
std::string recognizedKeySignaturesToJson(const MusicalContextPage& page, int indent = 2);
std::string recognizedTimeSignaturesToJson(const MusicalContextPage& page, int indent = 2);
std::string musicalContextToJson(const MusicalContextResolutionResult& result, int indent = 2);
std::string signatureRecognitionReportToJson(const MusicalContextPage& page,
                                             const MusicalContextResolutionResult& result, int indent = 2);

}  // namespace navasync
