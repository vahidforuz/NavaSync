#include "navasync/models/symbol.hpp"

#include <algorithm>
#include <cmath>
#include <set>

namespace navasync {

std::string_view toString(SymbolType type) noexcept {
  switch (type) {
    case SymbolType::kNotehead: return "notehead";
    case SymbolType::kStem: return "stem";
    case SymbolType::kBeam: return "beam";
    case SymbolType::kFlag: return "flag";
    case SymbolType::kClef: return "clef";
    case SymbolType::kRest: return "rest";
    case SymbolType::kAccidental: return "accidental";
    case SymbolType::kBarline: return "barline";
    case SymbolType::kKeySignature: return "key_signature";
    case SymbolType::kTimeSignature: return "time_signature";
    case SymbolType::kLedgerLine: return "ledger_line";
    case SymbolType::kRepeatDot: return "repeat_dot";
    case SymbolType::kAugmentationDot: return "augmentation_dot";
    case SymbolType::kMusicalEvent: return "musical_event";
    case SymbolType::kUnknown: break;
  }
  return "unknown";
}

char idPrefix(SymbolType type) noexcept {
  switch (type) {
    case SymbolType::kNotehead: return 'N';
    case SymbolType::kStem: return 'S';
    case SymbolType::kBeam: return 'B';
    case SymbolType::kFlag: return 'F';
    case SymbolType::kClef: return 'C';
    case SymbolType::kRest: return 'R';
    case SymbolType::kAccidental: return 'A';
    case SymbolType::kBarline: return 'L';
    case SymbolType::kKeySignature: return 'K';
    case SymbolType::kTimeSignature: return 'T';
    case SymbolType::kLedgerLine: return 'G';
    case SymbolType::kRepeatDot: return 'D';
    case SymbolType::kAugmentationDot: return 'P';
    case SymbolType::kMusicalEvent: return 'E';
    case SymbolType::kUnknown: break;
  }
  return 'U';
}

std::string SymbolId::str() const { return std::string(1, idPrefix(type)) + std::to_string(index); }

std::optional<SymbolId> SymbolId::parse(std::string_view text) {
  if (text.size() < 2) return std::nullopt;
  SymbolType type = SymbolType::kUnknown;
  bool found = false;
  for (int t = 0; t <= static_cast<int>(kLastSymbolType); ++t) {
    if (idPrefix(static_cast<SymbolType>(t)) == text[0]) {
      type = static_cast<SymbolType>(t);
      found = true;
      break;
    }
  }
  if (!found) return std::nullopt;
  std::uint64_t value = 0;
  for (char c : text.substr(1)) {
    if (c < '0' || c > '9') return std::nullopt;
    value = value * 10 + static_cast<std::uint64_t>(c - '0');
    if (value > 0xFFFFFFFFull) return std::nullopt;
  }
  if (value == 0) return std::nullopt;
  return SymbolId{type, static_cast<std::uint32_t>(value)};
}

RecognitionConfidence clampConfidence(double value) noexcept {
  if (!(value > 0.0)) return 0.0;  // also NaN
  return std::min(1.0, value);
}

std::string_view toString(RecognitionStatus status) noexcept {
  switch (status) {
    case RecognitionStatus::kRecognized: return "recognized";
    case RecognitionStatus::kAmbiguous: return "ambiguous";
    case RecognitionStatus::kUnresolved: return "unresolved";
  }
  return "unresolved";
}

std::string_view toString(RelationshipKind kind) noexcept {
  switch (kind) {
    case RelationshipKind::kNoteheadStem: return "notehead_stem";
    case RelationshipKind::kBeamStem: return "beam_stem";
    case RelationshipKind::kFlagStem: return "flag_stem";
    case RelationshipKind::kClefStaff: return "clef_staff";
    case RelationshipKind::kAccidentalNotehead: return "accidental_notehead";
    case RelationshipKind::kRepeatDotBarline: return "repeat_dot_barline";
    case RelationshipKind::kLedgerLineNotehead: return "ledger_line_notehead";
    case RelationshipKind::kAugmentationDotNotehead: return "augmentation_dot_notehead";
    case RelationshipKind::kAugmentationDotRest: return "augmentation_dot_rest";
  }
  return "unknown";
}

double MusicalSymbol::attribute(std::string_view key, double fallback) const {
  for (const auto& [k, v] : attributes) {
    if (k == key) return v;
  }
  return fallback;
}

const MusicalSymbol* SymbolGraph::find(const SymbolId& id) const {
  for (const auto& s : symbols_) {
    if (s.id == id) return &s;
  }
  return nullptr;
}

std::vector<SymbolRelationship> SymbolGraph::relationshipsOf(const SymbolId& id) const {
  std::vector<SymbolRelationship> out;
  for (const auto& r : relationships_) {
    if (r.from == id || r.to == id) out.push_back(r);
  }
  return out;
}

std::vector<const MusicalSymbol*> SymbolGraph::ofType(SymbolType type) const {
  std::vector<const MusicalSymbol*> out;
  for (const auto& s : symbols_) {
    if (s.type == type) out.push_back(&s);
  }
  return out;
}

std::size_t SymbolGraph::count(SymbolType type) const {
  return static_cast<std::size_t>(
      std::count_if(symbols_.begin(), symbols_.end(), [type](const MusicalSymbol& s) { return s.type == type; }));
}

bool SymbolGraph::remove(const SymbolId& id) {
  const auto it = std::find_if(symbols_.begin(), symbols_.end(), [&](const MusicalSymbol& s) { return s.id == id; });
  if (it == symbols_.end()) return false;
  symbols_.erase(it);
  std::erase_if(relationships_, [&](const SymbolRelationship& r) { return r.from == id || r.to == id; });
  return true;
}

std::string_view toString(SymbolOrigin origin) noexcept {
  switch (origin) {
    case SymbolOrigin::kAutomatic: return "automatic";
    case SymbolOrigin::kManual: return "manual";
  }
  return "automatic";
}

bool parseSymbolOrigin(std::string_view text, SymbolOrigin& origin) {
  if (text == "automatic") origin = SymbolOrigin::kAutomatic;
  else if (text == "manual") origin = SymbolOrigin::kManual;
  else return false;
  return true;
}

bool SymbolGraph::replace(const MusicalSymbol& symbol) {
  for (auto& s : symbols_) {
    if (s.id == symbol.id) {
      s = symbol;
      return true;
    }
  }
  return false;
}

bool SymbolGraph::erase(const SymbolId& id) {
  const auto it = std::find_if(symbols_.begin(), symbols_.end(), [&](const MusicalSymbol& s) { return s.id == id; });
  if (it == symbols_.end()) return false;
  symbols_.erase(it);
  return true;
}

bool SymbolGraph::unrelate(const SymbolRelationship& r) {
  const auto it = std::find_if(relationships_.begin(), relationships_.end(), [&](const SymbolRelationship& x) {
    return x.from == r.from && x.to == r.to && x.kind == r.kind;
  });
  if (it == relationships_.end()) return false;
  relationships_.erase(it);
  return true;
}

bool SymbolGraph::hasRelationship(const SymbolId& from, const SymbolId& to, RelationshipKind kind) const {
  return std::any_of(relationships_.begin(), relationships_.end(), [&](const SymbolRelationship& x) {
    return x.from == from && x.to == to && x.kind == kind;
  });
}

BoundingBox mapRectToSource(const CoordinateTransform& t, const BoundingBox& r) {
  if (t.isIdentity()) return r;
  const cv::Point2d corners[4] = {{static_cast<double>(r.x), static_cast<double>(r.y)},
                                  {static_cast<double>(r.x + r.width), static_cast<double>(r.y)},
                                  {static_cast<double>(r.x), static_cast<double>(r.y + r.height)},
                                  {static_cast<double>(r.x + r.width), static_cast<double>(r.y + r.height)}};
  double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
  for (const auto& c : corners) {
    const cv::Point2d p = t.toSource(c);
    x0 = std::min(x0, p.x);
    y0 = std::min(y0, p.y);
    x1 = std::max(x1, p.x);
    y1 = std::max(y1, p.y);
  }
  const int ix0 = static_cast<int>(std::floor(x0));
  const int iy0 = static_cast<int>(std::floor(y0));
  return {ix0, iy0, static_cast<int>(std::ceil(x1)) - ix0, static_cast<int>(std::ceil(y1)) - iy0};
}

void SymbolGraph::mapToOriginal(const CoordinateTransform& transform) {
  for (auto& s : symbols_) {
    s.original_bounds = mapRectToSource(transform, s.bounds);
    s.original_center = transform.toSource(s.center);
  }
}

bool SymbolGraph::consistent() const {
  std::set<SymbolId> ids;
  for (const auto& s : symbols_) {
    if (!s.id.valid() || s.id.type != s.type || !ids.insert(s.id).second) return false;
  }
  return std::all_of(relationships_.begin(), relationships_.end(),
                     [&](const SymbolRelationship& r) { return ids.count(r.from) && ids.count(r.to); });
}

}  // namespace navasync
