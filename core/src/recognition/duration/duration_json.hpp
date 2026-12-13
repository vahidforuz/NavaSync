#pragma once

// Internal: JSON form of a NoteDuration, shared by the step 15 note export
// (interpreted_notes.json) and the step 16 exports.

#include "navasync/io/json_writer.hpp"
#include "navasync/recognition/duration/duration_model.hpp"

namespace navasync::detail {

/// {"numerator": n, "denominator": d} or null.
void writeRational(JsonWriter& w, std::string_view key, const std::optional<Rational>& r);
/// The "duration" object (type, base, dots, written, effective, unit,
/// tuplet, full_measure, status, source, evidence ids, candidates, warnings).
void writeDuration(JsonWriter& w, const NoteDuration& d);

}  // namespace navasync::detail
