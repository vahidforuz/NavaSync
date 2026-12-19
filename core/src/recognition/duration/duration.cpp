#include "navasync/recognition/duration/duration.hpp"
#include "navasync/correction/music_edit.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>
#include <set>
#include <tuple>

namespace navasync {

// --- rational arithmetic -----------------------------------------------------------------

namespace {

constexpr std::int64_t kMin = std::numeric_limits<std::int64_t>::min();

std::optional<std::int64_t> mul(std::int64_t a, std::int64_t b) noexcept {
  std::int64_t r = 0;
  if (__builtin_mul_overflow(a, b, &r)) return std::nullopt;
  return r;
}
std::optional<std::int64_t> add(std::int64_t a, std::int64_t b) noexcept {
  std::int64_t r = 0;
  if (__builtin_add_overflow(a, b, &r)) return std::nullopt;
  return r;
}

}  // namespace

std::optional<Rational> Rational::make(std::int64_t n, std::int64_t d) noexcept {
  if (d == 0 || n == kMin || d == kMin) return std::nullopt;
  if (d < 0) {
    n = -n;
    d = -d;
  }
  const std::int64_t g = std::gcd(n < 0 ? -n : n, d);
  return Rational{n / g, d / g};
}

std::optional<Rational> Rational::plus(const Rational& o) const noexcept {
  const std::int64_t g = std::gcd(den, o.den);
  const auto a = mul(num, o.den / g), b = mul(o.num, den / g), d = mul(den, o.den / g);
  if (!a || !b || !d) return std::nullopt;
  const auto n = add(*a, *b);
  if (!n) return std::nullopt;
  return make(*n, *d);
}

std::optional<Rational> Rational::minus(const Rational& o) const noexcept {
  if (o.num == kMin) return std::nullopt;
  return plus(Rational{-o.num, o.den});
}

std::optional<Rational> Rational::times(const Rational& o) const noexcept {
  const std::int64_t g1 = std::gcd(num < 0 ? -num : num, o.den), g2 = std::gcd(o.num < 0 ? -o.num : o.num, den);
  const std::int64_t a = g1 ? num / g1 : num, d2 = g1 ? o.den / g1 : o.den;
  const std::int64_t c = g2 ? o.num / g2 : o.num, d1 = g2 ? den / g2 : den;
  const auto n = mul(a, c), d = mul(d1, d2);
  if (!n || !d) return std::nullopt;
  return make(*n, *d);
}

std::optional<Rational> Rational::dividedBy(const Rational& o) const noexcept {
  if (o.num == 0 || o.num == kMin) return std::nullopt;
  const auto inv = make(o.den, o.num);
  return inv ? times(*inv) : std::nullopt;
}

std::string Rational::str() const { return den == 1 ? std::to_string(num) : std::to_string(num) + "/" + std::to_string(den); }

#if !defined(__SIZEOF_INT128__)
namespace {
// Exact signed 64 x 64 -> 128 bit product for targets without __int128
// (32-bit ARM / x86 Android ABIs): sign plus unsigned magnitude (hi, lo).
struct Wide128 {
  int sign;  // -1, 0, +1
  std::uint64_t hi, lo;
};
std::uint64_t magnitude(std::int64_t v) noexcept {
  return v < 0 ? ~static_cast<std::uint64_t>(v) + 1 : static_cast<std::uint64_t>(v);
}
Wide128 wideProduct(std::int64_t a, std::int64_t b) noexcept {
  if (a == 0 || b == 0) return {0, 0, 0};
  const std::uint64_t x = magnitude(a), y = magnitude(b);
  const std::uint64_t x0 = x & 0xffffffffu, x1 = x >> 32, y0 = y & 0xffffffffu, y1 = y >> 32;
  const std::uint64_t p00 = x0 * y0, p01 = x0 * y1, p10 = x1 * y0, p11 = x1 * y1;
  const std::uint64_t mid = (p00 >> 32) + (p01 & 0xffffffffu) + (p10 & 0xffffffffu);
  return {(a < 0) != (b < 0) ? -1 : 1, p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32),
          (mid << 32) | (p00 & 0xffffffffu)};
}
std::strong_ordering compareWide(const Wide128& l, const Wide128& r) noexcept {
  if (l.sign != r.sign) return l.sign < r.sign ? std::strong_ordering::less : std::strong_ordering::greater;
  if (l.sign == 0) return std::strong_ordering::equal;
  const auto magnitudes = l.hi != r.hi ? l.hi <=> r.hi : l.lo <=> r.lo;
  return l.sign > 0 ? magnitudes : 0 <=> magnitudes;  // negative: larger magnitude is smaller
}
}  // namespace
#endif

std::strong_ordering Rational::operator<=>(const Rational& o) const noexcept {
  // Exact cross-multiplication (both products fit in 128 bits).
#if defined(__SIZEOF_INT128__)
  __extension__ typedef __int128 Wide;
  const Wide l = static_cast<Wide>(num) * o.den, r = static_cast<Wide>(o.num) * den;
  return l < r ? std::strong_ordering::less : (l > r ? std::strong_ordering::greater : std::strong_ordering::equal);
#else
  return compareWide(wideProduct(num, o.den), wideProduct(o.num, den));
#endif
}

// --- note types ----------------------------------------------------------------------------

std::string_view toString(NoteType t) noexcept {
  switch (t) {
    case NoteType::kBreve: return "breve";
    case NoteType::kWhole: return "whole";
    case NoteType::kHalf: return "half";
    case NoteType::kQuarter: return "quarter";
    case NoteType::kEighth: return "eighth";
    case NoteType::k16th: return "16th";
    case NoteType::k32nd: return "32nd";
    case NoteType::k64th: return "64th";
    case NoteType::k128th: return "128th";
  }
  return "unknown";
}

std::optional<NoteType> parseNoteType(std::string_view name) noexcept {
  for (int i = 0; i < kNoteTypeCount; ++i) {
    if (toString(static_cast<NoteType>(i)) == name) return static_cast<NoteType>(i);
  }
  return std::nullopt;
}

std::string_view noteTypeLabel(NoteType t) noexcept {
  switch (t) {
    case NoteType::kBreve: return "Breve";
    case NoteType::kWhole: return "Whole";
    case NoteType::kHalf: return "Half";
    case NoteType::kQuarter: return "Quarter";
    case NoteType::kEighth: return "Eighth";
    case NoteType::k16th: return "Sixteenth";
    case NoteType::k32nd: return "Thirty-second";
    case NoteType::k64th: return "Sixty-fourth";
    case NoteType::k128th: return "128th";
  }
  return "Unknown";
}

Rational baseDuration(NoteType t) noexcept {
  const int i = static_cast<int>(t);  // breve 0 → 8 quarters
  return i <= 3 ? Rational{std::int64_t{1} << (3 - i), 1} : Rational{1, std::int64_t{1} << (i - 3)};
}

std::optional<NoteType> noteTypeForLevels(int levels) noexcept {
  if (levels < 0 || levels > 5) return std::nullopt;
  return static_cast<NoteType>(static_cast<int>(NoteType::kQuarter) + levels);
}

std::optional<NoteType> noteTypeOfRestClass(std::string_view c) noexcept {
  if (c == "breve") return NoteType::kBreve;
  if (c == "whole") return NoteType::kWhole;
  if (c == "half") return NoteType::kHalf;
  if (c == "quarter") return NoteType::kQuarter;
  if (c == "eighth") return NoteType::kEighth;
  if (c == "sixteenth") return NoteType::k16th;
  if (c == "thirty_second") return NoteType::k32nd;
  if (c == "sixty_fourth") return NoteType::k64th;
  if (c == "hundred_twenty_eighth") return NoteType::k128th;
  return std::nullopt;
}

std::optional<Rational> dottedDuration(const Rational& base, int dots) noexcept {
  if (dots < 0 || dots > kMaxDots) return std::nullopt;
  const std::int64_t p = std::int64_t{1} << dots;
  const auto factor = Rational::make(2 * p - 1, p);  // 1, 3/2, 7/4, 15/8
  return factor ? base.times(*factor) : std::nullopt;
}

std::optional<Rational> tupletDuration(const Rational& written, const TupletRatio& ratio) noexcept {
  if (!ratio.valid()) return std::nullopt;
  const auto f = Rational::make(ratio.normal, ratio.actual);
  return f ? written.times(*f) : std::nullopt;
}

std::optional<Rational> measureCapacity(int numerator, int denominator) noexcept {
  if (numerator <= 0 || denominator <= 0) return std::nullopt;
  return Rational::make(static_cast<std::int64_t>(numerator) * 4, denominator);
}

std::string durationLabel(std::optional<NoteType> type, int dots) {
  if (!type) return "Unknown";
  std::string base(noteTypeLabel(*type));
  if (dots == 0) return base;
  base[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(base[0])));
  static const char* kDots[] = {"", "Dotted ", "Double-dotted ", "Triple-dotted "};
  return (dots <= 3 ? std::string(kDots[dots]) : std::to_string(dots) + "-dotted ") + base;
}

std::string_view toString(DurationStatus s) noexcept {
  switch (s) {
    case DurationStatus::kResolved: return "resolved";
    case DurationStatus::kAmbiguous: return "ambiguous";
    case DurationStatus::kUnresolved: return "unresolved";
    case DurationStatus::kUnsupported: return "unsupported";
  }
  return "unresolved";
}

std::string_view toString(DurationSource s) noexcept {
  switch (s) {
    case DurationSource::kAutomatic: return "automatic";
    case DurationSource::kManualOverride: return "manual_override";
    case DurationSource::kVerified: return "verified";
  }
  return "automatic";
}

// --- manual corrections -------------------------------------------------------------------

std::vector<std::pair<std::string, double>> durationOverrideAttributes(NoteType type, int dots,
                                                                       std::optional<TupletRatio> tuplet,
                                                                       bool full_measure, bool verified_only,
                                                                       int multi_measure) {
  return {{std::string(kDurationMultiMeasureAttr), static_cast<double>(multi_measure >= 2 ? multi_measure : 0)},
          {std::string(kDurationTypeAttr), static_cast<double>(static_cast<int>(type))},
          {std::string(kDurationDotsAttr), static_cast<double>(dots)},
          {std::string(kDurationTupletActualAttr), tuplet ? static_cast<double>(tuplet->actual) : 0.0},
          {std::string(kDurationTupletNormalAttr), tuplet ? static_cast<double>(tuplet->normal) : 0.0},
          {std::string(kDurationFullMeasureAttr), full_measure ? 1.0 : 0.0},
          {std::string(kDurationOverrideAttr), verified_only ? 0.0 : 1.0},
          {std::string(kDurationVerifiedAttr), 1.0}};
}

std::vector<std::string> durationOverrideKeys() {
  return {std::string(kDurationTypeAttr),         std::string(kDurationDotsAttr),
          std::string(kDurationTupletActualAttr), std::string(kDurationTupletNormalAttr),
          std::string(kDurationFullMeasureAttr),  std::string(kDurationOverrideAttr),
          std::string(kDurationVerifiedAttr),     std::string(kDurationMultiMeasureAttr)};
}

Status DurationInterpretationConfig::validate() const {
  if (!(simultaneous_overlap > 0.0 && simultaneous_overlap <= 1.0)) {
    return makeError(ErrorCode::kInvalidArgument, "duration: simultaneous_overlap must be in (0, 1]");
  }
  if (!(beam_level_tolerance > 0.05 && beam_level_tolerance <= 1.5)) {
    return makeError(ErrorCode::kInvalidArgument, "duration: beam_level_tolerance must be in (0.05, 1.5]");
  }
  if (!(voices.simultaneous_overlap > 0.0 && voices.simultaneous_overlap <= 1.0) ||
      !(voices.stemless_chord_overlap > 0.0 && voices.stemless_chord_overlap <= 1.0)) {
    return makeError(ErrorCode::kInvalidArgument, "duration: voice overlaps must be in (0, 1]");
  }
  return okStatus();
}

const InterpretedRest* DurationInterpretation::findRest(const SymbolId& rest) const {
  for (const auto& r : rests) {
    if (r.rest == rest) return &r;
  }
  return nullptr;
}

// --- interpretation ------------------------------------------------------------------------

namespace {

bool alive(const MusicalSymbol* s) { return s && s->attribute("deleted", 0.0) == 0.0; }

std::optional<double> attr(const MusicalSymbol& s, std::string_view key) {
  for (const auto& [k, v] : s.attributes) {
    if (k == key) return v;
  }
  return std::nullopt;
}

double interlineAt(const StaffDetectionResult& staves, int staff, double x) {
  if (staff >= 0 && staff < static_cast<int>(staves.staves.size())) {
    const double il = staves.staves[static_cast<std::size_t>(staff)].interlineAt(x);
    if (il > 0) return il;
  }
  return staves.global_interline > 0 ? staves.global_interline : 20.0;
}

const MusicalContext* contextAt(const MusicalContextResolutionResult* ctx, std::size_t page, int staff,
                                const std::string& measure, double x) {
  if (!ctx || staff < 0) return nullptr;
  if (!measure.empty()) {
    if (const auto* c = ctx->contextAt(page, staff, measure, x)) return c;
  }
  const MusicalContext* best = nullptr;
  for (const auto& c : ctx->contexts) {
    if (c.page_index != page || c.staff_index != staff || c.x > x) continue;
    if (!best || c.x >= best->x) best = &c;
  }
  return best;
}

/// Rhythmic levels carried by one stem.
struct StemLevels {
  std::vector<SymbolId> beams, flags;
  int beam_levels = 0, flag_levels = 0;
  int levels = 0;
  std::optional<int> alternative;  // a second count when beams and flags disagree
  bool flag_unknown = false;
  std::vector<std::string> warnings;
};

int flagCount(const MusicalSymbol& f) {
  if (auto c = attr(f, "count"); c && *c >= 1) return static_cast<int>(std::lround(*c));
  if (f.subtype == "single") return 1;
  if (f.subtype == "double") return 2;
  if (f.subtype == "triple") return 3;
  if (f.subtype == "quadruple") return 4;
  return 0;
}

double beamYAt(const MusicalSymbol& b, double x) {
  const auto lx = attr(b, "left_x"), ly = attr(b, "left_y"), rx = attr(b, "right_x"), ry = attr(b, "right_y");
  if (lx && ly && rx && ry && *rx > *lx) {
    const double t = std::clamp((x - *lx) / (*rx - *lx), 0.0, 1.0);
    return *ly + t * (*ry - *ly);
  }
  return b.center.y;
}

double overlapShare(const BoundingBox& a, const BoundingBox& b) {
  const BoundingBox i = a & b;
  const int m = std::min(a.area(), b.area());
  return m > 0 ? static_cast<double>(i.area()) / m : 0.0;
}

StemLevels levelsOf(const SymbolGraph& g, const MusicalSymbol& stem, double il, double tolerance) {
  StemLevels out;
  std::vector<std::pair<double, SymbolId>> ys;
  std::vector<const MusicalSymbol*> flags, beams;
  for (const auto& r : g.relationships()) {
    if (r.to != stem.id) continue;
    const auto* s = g.find(r.from);
    if (!alive(s)) continue;
    if (r.kind == RelationshipKind::kBeamStem) {
      beams.push_back(s);
      ys.emplace_back(beamYAt(*s, stem.center.x), s->id);
      out.beams.push_back(s->id);
    } else if (r.kind == RelationshipKind::kFlagStem) {
      flags.push_back(s);
      out.flags.push_back(s->id);
    }
  }
  // Beams at the same height at this stem are one level (split detections).
  std::sort(ys.begin(), ys.end());
  for (std::size_t i = 0; i < ys.size(); ++i) {
    if (i == 0 || ys[i].first - ys[i - 1].first > tolerance * il) ++out.beam_levels;
  }
  if (ys.size() > static_cast<std::size_t>(out.beam_levels)) {
    out.warnings.push_back("beams at the same height counted once");
  }
  // Flags: overlapping detections are one flag; separate flags add up.
  std::vector<const MusicalSymbol*> distinct;
  for (const auto* f : flags) {
    bool dup = false;
    for (auto*& d : distinct) {
      if (overlapShare(f->bounds, d->bounds) > 0.3) {
        dup = true;
        if (flagCount(*f) > flagCount(*d)) d = f;
      }
    }
    if (!dup) distinct.push_back(f);
  }
  if (distinct.size() < flags.size()) out.warnings.push_back("overlapping flag detections counted once");
  for (const auto* f : distinct) {
    const int c = flagCount(*f);
    if (c == 0) out.flag_unknown = true;
    out.flag_levels += c;
  }
  out.levels = std::max(out.beam_levels, out.flag_levels);
  if (out.beam_levels > 0 && out.flag_levels > 0) {
    bool overlap = false;
    for (const auto* f : distinct) {
      for (const auto* b : beams) overlap |= overlapShare(f->bounds, b->bounds) > 0.2;
    }
    if (overlap) {
      out.warnings.push_back("flag overlaps a beam: the same level is counted once");
    } else {
      out.warnings.push_back("stem has both beams and a flag");
      out.alternative = out.beam_levels + out.flag_levels;
    }
  }
  return out;
}

DurationCandidate candidate(std::optional<NoteType> t, int dots, std::string reason) {
  DurationCandidate c;
  c.type = t;
  c.dots = dots;
  if (t) c.written = dottedDuration(baseDuration(*t), dots);
  c.reason = std::move(reason);
  return c;
}

/// Fills base / written / effective from type, dots and tuplet.
void computeDurations(NoteDuration& d) {
  d.base.reset();
  d.written.reset();
  d.effective.reset();
  if (!d.type) return;
  d.base = baseDuration(*d.type);
  if (d.dots > kMaxDots) {
    d.status = DurationStatus::kUnsupported;
    d.warnings.push_back(std::to_string(d.dots) + " dots are not supported");
    return;
  }
  d.written = dottedDuration(*d.base, d.dots);
  if (!d.written) return;
  if (d.tuplet) d.effective = tupletDuration(*d.written, *d.tuplet);
  else d.effective = d.written;
}

/// Manual duration on a notehead or rest.
struct ManualDuration {
  NoteType type = NoteType::kQuarter;
  int dots = 0;
  std::optional<TupletRatio> tuplet;
  bool full_measure = false;
  int multi_measure = 0;
  bool changed = false;  // explicit override (else verification)
};

std::optional<ManualDuration> manualOf(const MusicalSymbol& s, std::vector<std::string>& warnings) {
  const auto t = attr(s, kDurationTypeAttr);
  const auto v = attr(s, kDurationVerifiedAttr), o = attr(s, kDurationOverrideAttr);
  if (!t && !v && !o) return std::nullopt;
  if (!t) {
    warnings.push_back("incomplete manual duration ignored");
    return std::nullopt;
  }
  ManualDuration m;
  const int ti = static_cast<int>(std::lround(*t));
  m.dots = static_cast<int>(std::lround(attr(s, kDurationDotsAttr).value_or(0.0)));
  if (ti < 0 || ti >= kNoteTypeCount || m.dots < 0 || m.dots > kMaxDots) {
    warnings.push_back("invalid manual duration ignored");
    return std::nullopt;
  }
  m.type = static_cast<NoteType>(ti);
  const int a = static_cast<int>(std::lround(attr(s, kDurationTupletActualAttr).value_or(0.0)));
  const int n = static_cast<int>(std::lround(attr(s, kDurationTupletNormalAttr).value_or(0.0)));
  if (a > 0 || n > 0) {
    TupletRatio r{a, n};
    if (!r.valid()) {
      warnings.push_back("invalid manual tuplet ratio ignored");
      return std::nullopt;
    }
    m.tuplet = r;
  }
  m.full_measure = attr(s, kDurationFullMeasureAttr).value_or(0.0) > 0.5;
  m.multi_measure = static_cast<int>(std::lround(attr(s, kDurationMultiMeasureAttr).value_or(0.0)));
  if (m.multi_measure == 1 || m.multi_measure < 0 || m.multi_measure > 999) {
    warnings.push_back("invalid multi-measure count ignored");
    return std::nullopt;
  }
  if (m.multi_measure >= 2 && s.type != SymbolType::kRest) {
    warnings.push_back("multi-measure count on a note ignored");
    return std::nullopt;
  }
  m.changed = o.value_or(0.0) > 0.5;
  return m;
}

/// Applies a manual duration; keeps the automatic reading for comparison.
void applyManual(NoteDuration& d, const ManualDuration& m, const MusicalSymbol& s, const std::optional<Rational>& capacity) {
  const std::string automatic = d.full_measure ? "Full measure" : d.label();
  const bool sameAuto = d.type == m.type && d.dots == m.dots && d.tuplet == m.tuplet &&
                        d.full_measure == m.full_measure && d.multi_measure_count.value_or(0) == m.multi_measure;
  if (!sameAuto) d.automatic_label = automatic;
  d.type = m.type;
  d.dots = m.dots;
  d.tuplet = m.tuplet;
  d.full_measure = m.full_measure || m.multi_measure >= 2;
  if (m.multi_measure >= 2) d.multi_measure_count = m.multi_measure;
  else d.multi_measure_count.reset();
  d.candidates.clear();
  d.status = DurationStatus::kResolved;
  d.verified = s.attribute(kDurationVerifiedAttr, 0.0) > 0.5;
  if (m.changed) {
    d.manual_override = true;
    d.source = DurationSource::kManualOverride;
  } else {
    d.source = DurationSource::kVerified;
    if (!sameAuto) d.warnings.push_back("verified as " + durationLabel(m.type, m.dots) + "; the automatic interpretation now gives " + automatic);
  }
  computeDurations(d);
  if (d.full_measure) {
    std::optional<Rational> total = capacity;
    if (capacity && d.multi_measure_count) total = capacity->times(Rational::integer(*d.multi_measure_count));
    if (total) {
      d.written = total;
      d.effective = total;
    } else {
      d.written.reset();
      d.effective.reset();
      d.status = DurationStatus::kUnresolved;
      d.warnings.push_back(std::string(d.multi_measure_count ? "multi-measure" : "full-measure") +
                           " rest: time signature unknown, duration unresolved");
    }
  }
}

/// Dots linked to a symbol: firm ones, and ambiguous ones (with their other anchors).
struct DotLinks {
  std::vector<SymbolId> firm;
  std::vector<std::pair<SymbolId, std::vector<SymbolId>>> loose;  // dot, other anchors
};

DotLinks dotsOf(const SymbolGraph& g, const SymbolId& target) {
  DotLinks out;
  for (const auto& r : g.relationships()) {
    if (r.to != target || (r.kind != RelationshipKind::kAugmentationDotNotehead &&
                           r.kind != RelationshipKind::kAugmentationDotRest)) {
      continue;
    }
    if (!alive(g.find(r.from))) continue;
    if (!r.ambiguous) {
      out.firm.push_back(r.from);
      continue;
    }
    std::vector<SymbolId> others;
    for (const auto& q : g.relationships()) {
      if (q.from == r.from && q.to != target &&
          (q.kind == RelationshipKind::kAugmentationDotNotehead || q.kind == RelationshipKind::kAugmentationDotRest)) {
        others.push_back(q.to);
      }
    }
    out.loose.emplace_back(r.from, std::move(others));
  }
  return out;
}

/// Firm (and ambiguous) stems of a notehead.
std::pair<std::vector<const MusicalSymbol*>, std::vector<const MusicalSymbol*>> stemsOf(const SymbolGraph& g,
                                                                                        const SymbolId& head) {
  std::vector<const MusicalSymbol*> firm, loose;
  for (const auto& r : g.relationships()) {
    if (r.kind != RelationshipKind::kNoteheadStem || r.from != head) continue;
    const auto* s = g.find(r.to);
    if (!alive(s)) continue;
    (r.ambiguous ? loose : firm).push_back(s);
  }
  return {firm, loose};
}

/// The type a notehead class gives with or without a stem carrying `levels`.
struct HeadReading {
  std::optional<NoteType> type;
  DurationStatus status = DurationStatus::kResolved;
  std::vector<DurationCandidate> candidates;
  std::vector<std::string> warnings;
};

HeadReading readHead(std::string_view head, bool stem, int levels) {
  HeadReading r;
  if (head == "filled") {
    if (!stem) {
      r.status = DurationStatus::kUnresolved;
      r.candidates.push_back(candidate(NoteType::kQuarter, 0, "filled head without a stem (stem missed?)"));
      r.warnings.push_back("filled notehead without a stem: duration unresolved");
      return r;
    }
    r.type = noteTypeForLevels(levels);
    if (!r.type) {
      r.status = DurationStatus::kUnsupported;
      r.warnings.push_back(std::to_string(levels) + " beams/flags are not supported");
    }
    return r;
  }
  if (head == "half" || head == "hollow") {
    if (stem) {
      r.type = NoteType::kHalf;
      if (levels > 0) {
        r.status = DurationStatus::kUnsupported;
        r.warnings.push_back("beams or flags on a hollow notehead (tremolo?) are not interpreted");
      }
      return r;
    }
    if (head == "half") {
      r.status = DurationStatus::kUnresolved;
      r.candidates.push_back(candidate(NoteType::kHalf, 0, "half-note head without a stem (stem missed?)"));
      r.candidates.push_back(candidate(NoteType::kWhole, 0, "stemless hollow head"));
      r.warnings.push_back("half-note head without a stem: duration unresolved");
      return r;
    }
    r.type = NoteType::kWhole;
    r.status = DurationStatus::kAmbiguous;
    r.candidates.push_back(candidate(NoteType::kHalf, 0, "hollow head of undecided shape (stem missed?)"));
    return r;
  }
  if (head == "whole") {
    r.type = stem ? NoteType::kHalf : NoteType::kWhole;
    if (stem) {
      r.status = DurationStatus::kAmbiguous;
      r.candidates.push_back(candidate(NoteType::kWhole, 0, "whole-note head shape"));
      r.warnings.push_back("whole-note head with a stem");
    }
    return r;
  }
  r.status = DurationStatus::kUnresolved;
  r.warnings.push_back("notehead class '" + std::string(head) + "' gives no duration");
  return r;
}

}  // namespace

Result<DurationInterpretation> interpretDurations(const SymbolGraph& graph, const StaffDetectionResult& staves,
                                                  std::size_t page_index, const MeasureStructure& measures,
                                                  const MusicalContextResolutionResult* context,
                                                  PitchInterpretation& notes,
                                                  const DurationInterpretationConfig& config) {
  if (auto st = config.validate(); !st) return st.error();
  DurationInterpretation out;
  out.page_index = page_index;

  // Stems shared by noteheads (chords).
  std::map<SymbolId, std::vector<SymbolId>> headsOfStem;
  for (const auto& r : graph.relationships()) {
    if (r.kind == RelationshipKind::kNoteheadStem && !r.ambiguous && alive(graph.find(r.from)) && alive(graph.find(r.to))) {
      headsOfStem[r.to].push_back(r.from);
    }
  }

  // Notes.
  for (auto& n : notes.notes) {
    const MusicalSymbol* h = graph.find(n.notehead);
    if (!h) continue;
    NoteDuration d;
    const double il = interlineAt(staves, n.staff_index, h->center.x);
    const auto [firm, loose] = stemsOf(graph, h->id);
    const MusicalSymbol* stem = !firm.empty() ? firm.front() : (!loose.empty() ? loose.front() : nullptr);
    StemLevels lv;
    if (stem) {
      d.stem = stem->id;
      lv = levelsOf(graph, *stem, il, config.beam_level_tolerance);
      d.beams = lv.beams;
      d.flags = lv.flags;
      d.beam_levels = lv.beam_levels;
      d.flag_levels = lv.flag_levels;
      for (const auto& w : lv.warnings) d.warnings.push_back(w);
    }
    HeadReading hr = readHead(h->subtype, stem != nullptr, lv.levels);
    d.type = hr.type;
    d.status = hr.status;
    d.candidates = hr.candidates;
    for (const auto& w : hr.warnings) d.warnings.push_back(w);
    auto weaken = [&] {
      if (d.status == DurationStatus::kResolved) d.status = DurationStatus::kAmbiguous;
    };
    if (stem && lv.flag_unknown) {
      weaken();
      d.warnings.push_back("flag with an unknown number of hooks");
    }
    if (stem && lv.alternative && h->subtype == "filled") {
      weaken();
      d.candidates.push_back(candidate(noteTypeForLevels(*lv.alternative), 0, "beams and flag counted separately"));
    }
    if (firm.size() > 1) {
      // Several firm stems: compare their readings.
      for (std::size_t i = 1; i < firm.size(); ++i) {
        const StemLevels other = levelsOf(graph, *firm[i], il, config.beam_level_tolerance);
        if (other.levels != lv.levels) {
          weaken();
          d.warnings.push_back("stems " + firm.front()->id.str() + " and " + firm[i]->id.str() + " disagree");
          d.candidates.push_back(candidate(readHead(h->subtype, true, other.levels).type, 0, "other stem"));
        }
      }
    } else if (firm.empty() && stem) {
      weaken();
      d.warnings.push_back("stem association uncertain");
      d.candidates.push_back(candidate(readHead(h->subtype, false, 0).type, 0, "without the uncertain stem"));
    }
    if (h->status == RecognitionStatus::kAmbiguous) {
      for (const auto& a : h->alternatives) {
        const HeadReading alt = readHead(a.label, stem != nullptr, lv.levels);
        if (alt.type && alt.type != d.type) {
          weaken();
          d.candidates.push_back(candidate(alt.type, 0, "notehead may be " + a.label));
        }
      }
    }
    // Chord on one stem: same notehead class expected.
    if (stem && !firm.empty()) {
      for (const auto& other : headsOfStem[stem->id]) {
        const auto* o = graph.find(other);
        if (o && o->id != h->id && (o->subtype == "filled") != (h->subtype == "filled")) {
          weaken();
          d.warnings.push_back("noteheads on stem " + stem->id.str() + " differ (filled and hollow)");
          break;
        }
      }
    }
    // Dots (own; else shared by the chord on the same stem).
    const DotLinks dl = dotsOf(graph, h->id);
    d.dot_symbols = dl.firm;
    int dots = static_cast<int>(dl.firm.size());
    const std::set<SymbolId> chord = stem && !firm.empty()
                                         ? std::set<SymbolId>(headsOfStem[stem->id].begin(), headsOfStem[stem->id].end())
                                         : std::set<SymbolId>{};
    for (const auto& [dot, others] : dl.loose) {
      // Ambiguous between heads of the same chord: the chord is dotted anyway.
      const bool sameChord = !others.empty() && std::all_of(others.begin(), others.end(),
                                                            [&](const SymbolId& o) { return chord.contains(o); });
      if (sameChord) {
        ++dots;
        d.dot_symbols.push_back(dot);
      } else {
        weaken();
        d.warnings.push_back("augmentation dot " + dot.str() + " may belong to another note");
        d.candidates.push_back(candidate(d.type, dots + 1, "uncertain augmentation dot"));
      }
    }
    if (dots == 0 && !chord.empty()) {
      int mate = 0;
      for (const auto& o : chord) {
        if (o != h->id) mate = std::max(mate, static_cast<int>(dotsOf(graph, o).firm.size()));
      }
      if (mate > 0) {
        dots = mate;
        d.warnings.push_back("dots taken from another notehead of the chord");
      }
    }
    d.dots = dots;
    if (d.dots > kMaxDots) {
      d.status = DurationStatus::kUnsupported;
      d.warnings.push_back(std::to_string(d.dots) + " augmentation dots are not supported");
    }
    // Candidates carry the note's dots.
    for (auto& c : d.candidates) {
      if (c.reason != "uncertain augmentation dot") {
        c.dots = std::min(d.dots, kMaxDots);
        if (c.type) c.written = dottedDuration(baseDuration(*c.type), c.dots);
      }
    }
    if (d.status != DurationStatus::kUnsupported) computeDurations(d);
    if (!d.type) d.status = d.status == DurationStatus::kUnsupported ? d.status : DurationStatus::kUnresolved;
    // Manual.
    std::vector<std::string> mw;
    if (auto m = manualOf(*h, mw)) applyManual(d, *m, *h, std::nullopt);
    for (auto& w : mw) d.warnings.push_back(std::move(w));
    n.duration = std::move(d);
  }

  // Rests (recognised, and rests inserted in the digital score, step 16.6).
  std::vector<const MusicalSymbol*> restSymbols = graph.ofType(SymbolType::kRest);
  for (const auto* e : graph.ofType(SymbolType::kMusicalEvent)) {
    if (e->subtype == "rest") restSymbols.push_back(e);
  }
  for (const auto* r : restSymbols) {
    if (!alive(r)) continue;
    InterpretedRest ir;
    ir.id = "rest_" + r->id.str();
    ir.rest = r->id;
    ir.page_index = page_index;
    ir.staff_index = r->staff_index;
    if (r->staff_index >= 0 && r->staff_index < static_cast<int>(staves.staves.size())) {
      ir.system_index = staves.staves[static_cast<std::size_t>(r->staff_index)].system_index;
    }
    ir.bounds = r->bounds;
    ir.original_bounds = r->original_bounds;
    ir.center = r->center;
    ir.original_center = r->original_center;
    ir.rest_class = r->subtype;
    ir.confidence = r->confidence;
    const Measure* m = measures.measureOf(r->id);
    if (m) {
      ir.measure_id = m->id;
      ir.logical_measure_index = m->logical_index;
    }
    const MusicalContext* c = contextAt(context, page_index, r->staff_index, ir.measure_id, r->center.x);
    if (c) {
      ir.context_id = c->id;
      ir.meter = c->meter;
    }
    const std::optional<Rational> capacity = ir.meter ? measureCapacity(ir.meter->numerator, ir.meter->denominator)
                                                      : std::nullopt;
    NoteDuration& d = ir.duration;
    d.type = noteTypeOfRestClass(r->subtype);
    d.status = d.type ? DurationStatus::kResolved : DurationStatus::kUnresolved;
    if (!d.type && r->type == SymbolType::kRest) d.warnings.push_back("rest class '" + r->subtype + "' gives no duration");
    if (r->status == RecognitionStatus::kAmbiguous) {
      for (const auto& a : r->alternatives) {
        if (auto t = noteTypeOfRestClass(a.label); t && t != d.type) {
          d.candidates.push_back(candidate(t, 0, "rest may be " + a.label));
          if (d.status == DurationStatus::kResolved) d.status = DurationStatus::kAmbiguous;
        }
      }
    }
    const DotLinks dl = dotsOf(graph, r->id);
    d.dot_symbols = dl.firm;
    d.dots = static_cast<int>(dl.firm.size());
    for (const auto& lo : dl.loose) {
      d.warnings.push_back("augmentation dot " + lo.first.str() + " may belong to another symbol");
      d.candidates.push_back(candidate(d.type, d.dots + 1, "uncertain augmentation dot"));
      if (d.status == DurationStatus::kResolved) d.status = DurationStatus::kAmbiguous;
    }
    // Full-measure rest: an undotted whole rest alone on its staff in the measure.
    if (d.type == NoteType::kWhole && d.dots == 0 && m) {
      bool alone = true;
      for (const auto& s : graph.symbols()) {
        if ((s.type != SymbolType::kNotehead && s.type != SymbolType::kRest) || s.id == r->id || !alive(&s)) continue;
        if (s.staff_index != r->staff_index) continue;
        const Measure* sm = measures.measureOf(s.id);
        if (sm && sm->id == m->id) {
          alone = false;
          break;
        }
      }
      if (alone) {
        d.full_measure = true;
        const double left = m->left.right, right = m->right.left, width = std::max(1.0, right - left);
        const double rel = (r->center.x - left) / width;
        if (rel < 0.2 || rel > 0.8) {
          d.status = DurationStatus::kAmbiguous;
          d.warnings.push_back("whole rest alone in the measure but off-centre");
          d.candidates.push_back(candidate(NoteType::kWhole, 0, "ordinary whole rest"));
        }
      }
    }
    if (d.dots > kMaxDots) {
      d.status = DurationStatus::kUnsupported;
      d.warnings.push_back(std::to_string(d.dots) + " augmentation dots are not supported");
    } else {
      computeDurations(d);
    }
    if (d.full_measure) {
      if (capacity) {
        d.written = capacity;
        d.effective = capacity;
      } else {
        d.written.reset();
        d.effective.reset();
        d.status = DurationStatus::kUnresolved;
        d.warnings.push_back("full-measure rest: time signature unknown, duration unresolved");
        d.candidates.push_back(candidate(NoteType::kWhole, 0, "whole rest (4 quarters) if not a measure rest"));
      }
    }
    std::vector<std::string> mw;
    if (auto mm = manualOf(*r, mw)) applyManual(d, *mm, *r, capacity);
    for (auto& w : mw) d.warnings.push_back(std::move(w));
    out.rests.push_back(std::move(ir));
  }
  std::sort(out.rests.begin(), out.rests.end(), [](const InterpretedRest& a, const InterpretedRest& b) {
    if (a.staff_index != b.staff_index) return a.staff_index < b.staff_index;
    return a.center.x < b.center.x;
  });

  // Measure diagnostics per staff and measure.
  struct Event {
    double left = 0, right = 0;
    std::optional<Rational> duration;
    bool unresolved = false;
    int direction = 0;  // stem: +1 up, -1 down, 0 none / rest
  };
  std::map<std::pair<std::string, int>, std::vector<Event>> events;
  std::map<std::pair<std::string, int>, std::pair<int, int>> counts;  // notes, rests
  std::map<std::tuple<std::string, int, SymbolId>, std::size_t> chordEvent;
  for (const auto& n : notes.notes) {
    if (n.measure_id.empty() || n.staff_index < 0 || !n.duration) continue;
    const auto key = std::make_pair(n.measure_id, n.staff_index);
    ++counts[key].first;
    const auto& d = *n.duration;
    // Firm stems, inserted (16.7) and manual (17) chord groups; a separated
    // notehead is its own event.
    const std::optional<SymbolId> chordKey = chordKeyOf(graph, n, headsOfStem);
    auto& list = events[key];
    const bool ok = d.effective && (d.status == DurationStatus::kResolved);
    if (chordKey) {
      const auto ck = std::make_tuple(n.measure_id, n.staff_index, *chordKey);
      if (auto it = chordEvent.find(ck); it != chordEvent.end()) {
        Event& e = list[it->second];
        e.left = std::min<double>(e.left, n.bounds.x);
        e.right = std::max<double>(e.right, n.bounds.x + n.bounds.width);
        if (!ok || !e.duration || *e.duration != *d.effective) e.unresolved = true;
        continue;
      }
      chordEvent[ck] = list.size();
    }
    int direction = 0;
    if (d.stem) {
      if (const auto* st = graph.find(*d.stem)) direction = st->subtype == "up" ? 1 : (st->subtype == "down" ? -1 : 0);
    }
    list.push_back({static_cast<double>(n.bounds.x), static_cast<double>(n.bounds.x + n.bounds.width),
                    ok ? d.effective : std::nullopt, !ok, direction});
  }
  for (const auto& r : out.rests) {
    if (r.measure_id.empty() || r.staff_index < 0) continue;
    const auto key = std::make_pair(r.measure_id, r.staff_index);
    ++counts[key].second;
    const bool ok = r.duration.effective && r.duration.status == DurationStatus::kResolved;
    if (r.duration.multi_measure_count) {
      // Fills this and the following measures: its own measure is complete.
      events[key].push_back({static_cast<double>(r.bounds.x), static_cast<double>(r.bounds.x + r.bounds.width),
                             ok ? std::optional<Rational>(
                                      r.meter ? measureCapacity(r.meter->numerator, r.meter->denominator) : std::nullopt)
                                : std::nullopt,
                             !ok || !r.meter, 0});
      continue;
    }
    events[key].push_back({static_cast<double>(r.bounds.x), static_cast<double>(r.bounds.x + r.bounds.width),
                           ok ? r.duration.effective : std::nullopt, !ok, 0});
  }
  for (const auto& m : measures.measures) {
    for (int staff : m.staves) {
      MeasureRhythm mr;
      mr.measure_id = m.id;
      mr.logical_index = m.logical_index;
      mr.staff_index = staff;
      mr.system_index = m.system_index;
      mr.possible_pickup = m.possible_pickup;
      const MusicalContext* c = contextAt(context, page_index, staff, m.id, (m.left.right + m.right.left) / 2.0);
      if (c) mr.meter = c->meter;
      if (mr.meter) mr.capacity = measureCapacity(mr.meter->numerator, mr.meter->denominator);
      const auto key = std::make_pair(m.id, staff);
      mr.notes = counts[key].first;
      mr.rests = counts[key].second;
      auto list = events[key];
      std::sort(list.begin(), list.end(), [](const Event& a, const Event& b) { return a.left < b.left; });
      mr.events = static_cast<int>(list.size());
      for (std::size_t i = 0; i < list.size(); ++i) {
        mr.unresolved += list[i].unresolved ? 1 : 0;
        for (std::size_t j = i + 1; j < list.size(); ++j) {
          const double ov = std::min(list[i].right, list[j].right) - std::max(list[i].left, list[j].left);
          const double w = std::min(list[i].right - list[i].left, list[j].right - list[j].left);
          if (w > 0 && ov / w >= config.simultaneous_overlap) mr.simultaneous = true;
        }
      }
      if (list.empty()) {
        mr.status = "empty";
      } else if (mr.unresolved > 0) {
        mr.status = "unresolved_events";
        mr.warnings.push_back(std::to_string(mr.unresolved) + " event(s) without a resolved duration: no total");
      } else if (mr.simultaneous) {
        mr.status = "not_sequential";
        mr.warnings.push_back("simultaneous events (voices or chords without a shared stem): no total before voice "
                              "reconstruction");
      } else {
        Rational total{0, 1};
        bool overflow = false;
        for (const auto& e : list) {
          auto t = total.plus(*e.duration);
          if (!t) {
            overflow = true;
            break;
          }
          total = *t;
        }
        if (!overflow) mr.total = total;
        if (!mr.total) {
          mr.status = "unresolved_events";
        } else if (!mr.capacity) {
          mr.status = "unknown_meter";
          mr.warnings.push_back("time signature unknown: capacity not checked");
        } else if (*mr.total == *mr.capacity) {
          mr.status = "complete";
        } else if (*mr.total < *mr.capacity) {
          mr.status = "incomplete";
          mr.warnings.push_back("potentially incomplete: " + mr.total->str() + " of " + mr.capacity->str() + " quarters" +
                                (mr.possible_pickup ? " (possible pickup measure)" : ""));
        } else if (std::any_of(list.begin(), list.end(), [](const Event& e) { return e.direction > 0; }) &&
                   std::any_of(list.begin(), list.end(), [](const Event& e) { return e.direction < 0; })) {
          // Stems both ways and more content than the measure holds: most
          // likely several voices; a sequential total would be meaningless.
          mr.status = "not_sequential";
          mr.total.reset();
          mr.warnings.push_back("content exceeds the measure with stems in both directions: probably several voices; "
                                "no total before voice reconstruction");
        } else {
          mr.status = "overfilled";
          mr.warnings.push_back("potentially overfilled: " + mr.total->str() + " of " + mr.capacity->str() + " quarters");
        }
      }
      out.measures.push_back(std::move(mr));
    }
  }

  // Step 17: chords, voices and onsets; staff-measures with several voices
  // are checked per voice.
  reconstructVoices(graph, staves, notes, out, headsOfStem, config.voices);

  int unresolved = 0, ambiguous = 0;
  for (const auto& n : notes.notes) {
    if (!n.duration) continue;
    unresolved += n.duration->status == DurationStatus::kUnresolved || n.duration->status == DurationStatus::kUnsupported;
    ambiguous += n.duration->status == DurationStatus::kAmbiguous;
  }
  for (const auto& r : out.rests) {
    unresolved += r.duration.status == DurationStatus::kUnresolved || r.duration.status == DurationStatus::kUnsupported;
    ambiguous += r.duration.status == DurationStatus::kAmbiguous;
  }
  if (unresolved > 0) out.warnings.push_back(std::to_string(unresolved) + " duration(s) unresolved or unsupported");
  if (ambiguous > 0) out.warnings.push_back(std::to_string(ambiguous) + " duration(s) ambiguous");
  return out;
}

}  // namespace navasync
