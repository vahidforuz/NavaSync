// Key signature recognition (step 13.1). See key_signature.hpp.

#include "navasync/recognition/key/key_signature.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "navasync/common/logging.hpp"

namespace navasync {

namespace {

using Steps = std::array<int, 7>;

// Staff steps (0 = top line, + downwards) of the members in standard order.
// Sharps F C G D A E B, flats B E A D G C F.
constexpr Steps kTrebleSharps{0, 3, -1, 2, 5, 1, 4};
constexpr Steps kTrebleFlats{4, 1, 5, 2, 6, 3, 7};
constexpr Steps kBassSharps{2, 5, 1, 4, 7, 3, 6};
constexpr Steps kBassFlats{6, 3, 7, 4, 8, 5, 9};
constexpr Steps kAltoSharps{1, 4, 0, 3, 6, 2, 5};
constexpr Steps kAltoFlats{5, 2, 6, 3, 7, 4, 8};
// Tenor sharps are written low (F on the 2nd line), not a shifted treble.
constexpr Steps kTenorSharps{6, 2, 5, 1, 4, 0, 3};
constexpr Steps kTenorFlats{3, 0, 4, 1, 5, 2, 6};

enum class Glyph { kSharp, kFlat, kNatural, kOther };

Glyph glyphOf(const MusicalSymbol& s) {
  if (s.subtype == "sharp") return Glyph::kSharp;
  if (s.subtype == "flat") return Glyph::kFlat;
  if (s.subtype == "natural") return Glyph::kNatural;
  return Glyph::kOther;
}

int firstStaffOf(const MusicalSymbol& b) {
  return static_cast<int>(std::lround(b.attribute("first_staff", b.staff_index)));
}
int lastStaffOf(const MusicalSymbol& b) {
  return static_cast<int>(std::lround(b.attribute("last_staff", firstStaffOf(b))));
}

void setAttr(MusicalSymbol& s, const std::string& key, double value) {
  for (auto& [k, v] : s.attributes) {
    if (k == key) {
      v = value;
      return;
    }
  }
  s.attributes.emplace_back(key, value);
}

/// Credit of one member at step `step` for standard position `want`:
/// 1 at the position, 0.6 an octave away (same pitch class), else 0.
double memberCredit(double step, int want, double tol) {
  const double d = std::abs(step - want);
  if (d <= tol) return 1.0;
  const double oct = std::abs(d - 7.0 * std::round(d / 7.0));
  return std::round(d / 7.0) >= 1 && oct <= tol ? 0.6 : 0.0;
}

double patternScore(const std::vector<double>& steps, const Steps& p, double tol, std::size_t offset = 0) {
  if (steps.empty() || steps.size() + offset > p.size()) return 0.0;
  double sum = 0;
  for (std::size_t i = 0; i < steps.size(); ++i) sum += memberCredit(steps[i], p[i + offset], tol);
  return sum / static_cast<double>(steps.size());
}

/// Best in-order alignment of the members with the standard positions when
/// some members were not detected: member i takes position j_i (strictly
/// increasing). Returns (score, number of positions spanned = |fifths|).
std::pair<double, int> gappedScore(const std::vector<double>& steps, const Steps& p, double tol) {
  const std::size_t m = steps.size();
  if (m == 0 || m > p.size()) return {0.0, 0};
  // best[i][j]: best credit with member i at position j.
  std::vector<std::array<double, 7>> best(m);
  for (auto& row : best) row.fill(-1.0);
  for (std::size_t j = 0; j < p.size(); ++j) best[0][j] = memberCredit(steps[0], p[j], tol) - 0.0;
  for (std::size_t i = 1; i < m; ++i) {
    for (std::size_t j = i; j < p.size(); ++j) {
      double prev = -1.0;
      for (std::size_t k = i - 1; k < j; ++k) prev = std::max(prev, best[i - 1][k]);
      if (prev >= 0) best[i][j] = prev + memberCredit(steps[i], p[j], tol);
    }
  }
  double top = -1.0;
  int span = 0;
  for (std::size_t j = m - 1; j < p.size(); ++j) {
    // Positions skipped before the last member each cost a little.
    const double v = best[m - 1][j] - 0.25 * static_cast<double>(j + 1 - m);
    if (v > top) {
      top = v;
      span = static_cast<int>(j + 1);
    }
  }
  return {std::max(0.0, top) / static_cast<double>(m), span};
}

/// Same pitch classes as the first n standard members, in any order.
bool samePitchClasses(const std::vector<double>& steps, const Steps& p) {
  std::multiset<int> a, b;
  for (std::size_t i = 0; i < steps.size(); ++i) {
    a.insert(((static_cast<int>(std::lround(steps[i])) % 7) + 7) % 7);
    b.insert(((p[i] % 7) + 7) % 7);
  }
  return a == b;
}

struct StaffCtx {
  const Staff* staff = nullptr;
  int index = -1;
  int slot = 0;  // position within its system
  std::vector<const MusicalSymbol*> accidentals, clefs, heads, content;
  std::vector<const MusicalSymbol*> barlines;
};

struct Group {
  std::vector<const MusicalSymbol*> naturals, members;
  std::string anchor;
  const MusicalSymbol* barline = nullptr;
};

}  // namespace

std::optional<KeyClef> keyClefOf(std::string_view c) noexcept {
  if (c == "treble") return KeyClef::kTreble;
  if (c == "bass") return KeyClef::kBass;
  if (c == "alto") return KeyClef::kAlto;
  if (c == "tenor") return KeyClef::kTenor;
  return std::nullopt;
}

const std::array<int, 7>& keySignatureSteps(KeyClef clef, bool sharps) noexcept {
  switch (clef) {
    case KeyClef::kBass: return sharps ? kBassSharps : kBassFlats;
    case KeyClef::kAlto: return sharps ? kAltoSharps : kAltoFlats;
    case KeyClef::kTenor: return sharps ? kTenorSharps : kTenorFlats;
    case KeyClef::kTreble: break;
  }
  return sharps ? kTrebleSharps : kTrebleFlats;
}

std::string_view toString(KeySignatureStatus s) noexcept {
  switch (s) {
    case KeySignatureStatus::kRecognized: return "recognized";
    case KeySignatureStatus::kAmbiguous: return "ambiguous";
    case KeySignatureStatus::kUnknown: return "unknown";
  }
  return "unknown";
}

std::string_view toString(KeySignatureRole r) noexcept {
  switch (r) {
    case KeySignatureRole::kInitial: return "initial";
    case KeySignatureRole::kRestatement: return "restatement";
    case KeySignatureRole::kChange: return "change";
    case KeySignatureRole::kCourtesy: return "courtesy";
    case KeySignatureRole::kRepeated: return "repeated";
  }
  return "initial";
}

Status KeySignatureConfig::validate() const {
  auto bad = [](const std::string& m) { return makeError(ErrorCode::kInvalidArgument, "key_signature: " + m); };
  if (!(reach > 0 && reach <= 10)) return bad("reach must be in (0, 10]");
  if (!(max_gap > 0 && max_gap <= 4)) return bad("max_gap must be in (0, 4]");
  if (!(step_tolerance > 0 && step_tolerance < 2)) return bad("step_tolerance must be in (0, 2)");
  if (!(min_ambiguous_score >= 0 && min_score >= min_ambiguous_score && min_score <= 1)) {
    return bad("need 0 <= min_ambiguous_score <= min_score <= 1");
  }
  if (!(local_gap >= 0)) return bad("local_gap must be >= 0");
  if (initial_fifths && (*initial_fifths < -7 || *initial_fifths > 7)) return bad("initial_fifths must be in [-7, 7]");
  return okStatus();
}

const KeySignature* KeySignatureResult::find(std::string_view id) const {
  for (const auto& k : signatures) {
    if (k.id == id) return &k;
  }
  return nullptr;
}

std::optional<int> KeySignatureResult::keyAt(int staff_index, double x) const {
  std::optional<int> key;
  bool found = false;
  for (const auto& s : segments) {
    if (s.staff_index != staff_index || s.x_from > x) continue;
    key = s.fifths;
    found = true;
  }
  return found ? key : std::nullopt;
}

Result<KeySignatureResult> recognizeKeySignatures(const SymbolGraph& graph, const StaffDetectionResult& staves,
                                                  const KeySignatureConfig& cfg) {
  if (auto st = cfg.validate(); !st) return st.error();
  KeySignatureResult out;
  const int n = static_cast<int>(staves.staves.size());
  if (n == 0) {
    out.warnings.push_back("no staves: key signatures not searched");
    return out;
  }

  // --- per-staff context ------------------------------------------------------
  std::vector<StaffCtx> ctx(static_cast<std::size_t>(n));
  std::map<int, std::vector<int>> systems;  // system → staves (page order)
  for (int i = 0; i < n; ++i) {
    ctx[static_cast<std::size_t>(i)].staff = &staves.staves[static_cast<std::size_t>(i)];
    ctx[static_cast<std::size_t>(i)].index = i;
    systems[staves.staves[static_cast<std::size_t>(i)].system_index].push_back(i);
  }
  for (auto& [sys, list] : systems) {
    std::sort(list.begin(), list.end(), [&](int a, int b) {
      return staves.staves[static_cast<std::size_t>(a)].bounds.y < staves.staves[static_cast<std::size_t>(b)].bounds.y;
    });
    for (std::size_t k = 0; k < list.size(); ++k) ctx[static_cast<std::size_t>(list[k])].slot = static_cast<int>(k);
  }
  for (const auto& s : graph.symbols()) {
    if (s.type == SymbolType::kBarline) {
      for (int i = std::max(0, firstStaffOf(s)); i <= std::min(n - 1, lastStaffOf(s)); ++i) {
        ctx[static_cast<std::size_t>(i)].barlines.push_back(&s);
      }
      continue;
    }
    if (s.staff_index < 0 || s.staff_index >= n) continue;
    auto& c = ctx[static_cast<std::size_t>(s.staff_index)];
    switch (s.type) {
      case SymbolType::kAccidental: c.accidentals.push_back(&s); break;
      case SymbolType::kClef: c.clefs.push_back(&s); break;
      case SymbolType::kNotehead:
        c.heads.push_back(&s);
        c.content.push_back(&s);
        break;
      case SymbolType::kRest: c.content.push_back(&s); break;
      default: break;
    }
  }
  auto byX = [](const MusicalSymbol* a, const MusicalSymbol* b) { return a->bounds.x < b->bounds.x; };
  for (auto& c : ctx) {
    std::sort(c.accidentals.begin(), c.accidentals.end(), byX);
    std::sort(c.clefs.begin(), c.clefs.end(), byX);
    std::sort(c.barlines.begin(), c.barlines.end(), byX);
    std::sort(c.content.begin(), c.content.end(), byX);
  }

  // Accidentals that must stay local: verified/edited as local, or with a
  // manual notehead link.
  std::set<SymbolId> manualLocal;
  for (const auto& r : graph.relationships()) {
    if (r.kind == RelationshipKind::kAccidentalNotehead && r.manual) manualLocal.insert(r.from);
  }
  for (const auto& s : graph.symbols()) {
    if (s.type == SymbolType::kAccidental && (s.verified || s.user_edited) &&
        std::lround(s.attribute("context", 0)) == 0) {
      manualLocal.insert(s.id);
    }
  }

  // Clef in effect at x (the last clef before x; else the clef of the same
  // staff slot in the previous system).
  std::map<int, std::string> slotClef;  // carried between systems
  auto clefAt = [&](const StaffCtx& c, double x) -> std::string {
    std::string name;
    for (const auto* cl : c.clefs) {
      if (cl->center.x < x) name = cl->subtype;
    }
    if (name.empty()) {
      if (auto it = slotClef.find(c.slot); it != slotClef.end()) name = it->second;
    }
    return name;
  };

  // --- groups -------------------------------------------------------------------
  std::set<SymbolId> claimed;
  struct Event {
    KeySignature sig;
    bool at_start = false;  // before any note of the staff (system start)
    bool at_end = false;    // after the last note of the staff (courtesy position)
  };
  std::vector<std::vector<Event>> events(static_cast<std::size_t>(n));

  // Process systems in page order so clefs carry over.
  std::vector<int> order;
  for (const auto& [sys, list] : systems) order.insert(order.end(), list.begin(), list.end());
  std::sort(order.begin(), order.end(), [&](int a, int b) {
    const Staff& sa = staves.staves[static_cast<std::size_t>(a)];
    const Staff& sb = staves.staves[static_cast<std::size_t>(b)];
    if (sa.system_index != sb.system_index) return sa.system_index < sb.system_index;
    return sa.bounds.y < sb.bounds.y;
  });

  for (int si : order) {
    auto& c = ctx[static_cast<std::size_t>(si)];
    const Staff& st = *c.staff;
    struct Anchor {
      double x;
      std::string kind;
      const MusicalSymbol* barline;
      double reach;
    };
    std::vector<Anchor> anchors;
    const double d0 = std::max(1.0, st.interlineAt(st.bounds.x + 4.0 * st.geometry.interline));
    bool clefAtStart = false;
    for (const auto* cl : c.clefs) clefAtStart = clefAtStart || cl->bounds.x <= st.bounds.x + 4.0 * d0;
    anchors.push_back({static_cast<double>(st.bounds.x), "staff_start", nullptr, cfg.reach + (clefAtStart ? 0 : 4.0)});
    for (const auto* cl : c.clefs) anchors.push_back({static_cast<double>(cl->bounds.br().x), "clef", nullptr, cfg.reach});
    for (const auto* b : c.barlines) anchors.push_back({static_cast<double>(b->bounds.br().x), "barline", b, cfg.reach});
    std::sort(anchors.begin(), anchors.end(), [](const Anchor& a, const Anchor& b) { return a.x < b.x; });

    for (const auto& an : anchors) {
      const double d = std::max(1.0, st.interlineAt(an.x));
      // First unclaimed accidental within reach, with nothing (clef, note)
      // between the anchor and it.
      const MusicalSymbol* first = nullptr;
      for (const auto* a : c.accidentals) {
        if (claimed.count(a->id) || a->bounds.x < an.x - 0.3 * d) continue;
        if (a->bounds.x > an.x + an.reach * d) break;
        first = a;
        break;
      }
      if (!first) continue;
      bool blocked = manualLocal.count(first->id) > 0;
      for (const auto* cl : c.clefs) blocked = blocked || (cl->center.x > an.x && cl->center.x < first->bounds.x);
      for (const auto* h : c.heads) blocked = blocked || (h->center.x > an.x && h->center.x < first->bounds.x);
      if (blocked) continue;

      Group g;
      g.anchor = an.kind;
      g.barline = an.barline;
      const MusicalSymbol* prev = nullptr;
      Glyph mainGlyph = Glyph::kOther;
      for (const auto* a : c.accidentals) {
        if (a->bounds.x < first->bounds.x || claimed.count(a->id)) continue;
        if (prev) {
          const double gap = a->bounds.x - prev->bounds.br().x;
          if (gap > cfg.max_gap * d) break;
          bool between = false;
          for (const auto* h : c.heads) between = between || (h->center.x > prev->center.x && h->center.x < a->center.x);
          if (between) break;
        }
        if (manualLocal.count(a->id)) break;
        const Glyph gl = glyphOf(*a);
        if (gl == Glyph::kOther) break;
        if (gl == Glyph::kNatural) {
          if (!g.members.empty()) break;  // naturals only before the new key
          g.naturals.push_back(a);
        } else {
          if (mainGlyph == Glyph::kOther) mainGlyph = gl;
          if (gl != mainGlyph) break;
          g.members.push_back(a);
        }
        prev = a;
        if (g.members.size() > 7 || g.naturals.size() > 7) break;
      }
      // A trailing accidental right before a notehead at its height alters
      // that note (local), not the key.
      const std::string groupClef = clefAt(c, first->center.x);
      auto fitsPosition = [&](const MusicalSymbol* a, std::size_t idx) {
        const Glyph gl = glyphOf(*a);
        if (gl == Glyph::kNatural || gl == Glyph::kOther) return false;
        const auto kc = keyClefOf(groupClef);
        for (KeyClef cl : {KeyClef::kTreble, KeyClef::kBass, KeyClef::kAlto, KeyClef::kTenor}) {
          if (kc && cl != *kc) continue;
          const Steps& p = keySignatureSteps(cl, gl == Glyph::kSharp);
          for (std::size_t j = idx; j <= idx + 1 && j < p.size(); ++j) {
            if (std::abs(a->attribute("staff_step") - p[j]) <= cfg.step_tolerance) return true;
          }
        }
        return false;
      };
      auto isLocal = [&](const MusicalSymbol* a) {
        // Step 11 linked it to a notehead close behind it at its height, and
        // it is not where the signature's next member goes.
        const bool fits = fitsPosition(a, g.members.empty() ? 0 : g.members.size() - 1);
        for (const auto& r : graph.relationshipsOf(a->id)) {
          if (fits) break;
          if (r.kind != RelationshipKind::kAccidentalNotehead || r.from != a->id || r.ambiguous) continue;
          const MusicalSymbol* h = graph.find(r.to);
          if (h && h->bounds.x - a->bounds.br().x <= 2.0 * d &&
              std::abs(h->attribute("staff_step", 99) - a->attribute("staff_step", -99)) <= 1.0) {
            return true;
          }
        }
        for (const auto* h : c.heads) {
          const double gap = h->bounds.x - a->bounds.br().x;
          if (gap >= -0.3 * d && gap <= cfg.local_gap * d &&
              std::abs(h->attribute("staff_step", 99) - a->attribute("staff_step", -99)) <= 1.0) {
            return true;
          }
        }
        return false;
      };
      while (!g.members.empty() && isLocal(g.members.back())) g.members.pop_back();
      if (g.members.empty()) {
        while (!g.naturals.empty() && isLocal(g.naturals.back())) g.naturals.pop_back();
      }
      if (g.members.empty() && g.naturals.empty()) continue;

      // Mid-staff after a plain barline, a lone accidental is local.
      const std::size_t total = g.members.size() + g.naturals.size();
      if (an.kind == "barline" && total < 2 && (!an.barline || an.barline->subtype == "single")) continue;

      KeySignature k;
      k.staff_index = si;
      k.system_index = st.system_index;
      k.anchor = an.kind;
      k.clef = clefAt(c, first->center.x);
      double x0 = 1e18, x1 = -1e18;
      for (const auto* a : g.naturals) {
        k.cancellations.push_back(a->id);
        x0 = std::min<double>(x0, a->bounds.x);
        x1 = std::max<double>(x1, a->bounds.br().x);
      }
      for (const auto* a : g.members) {
        k.members.push_back(a->id);
        x0 = std::min<double>(x0, a->bounds.x);
        x1 = std::max<double>(x1, a->bounds.br().x);
      }
      k.x_left = x0;
      k.x_right = x1;
      bool weakMember = false;
      for (const auto* gs : {&g.naturals, &g.members}) {
        for (const auto* a : *gs) {
          k.user_confirmed = k.user_confirmed || a->verified || a->user_edited;
          weakMember = weakMember || (a->status != RecognitionStatus::kRecognized && !a->verified);
        }
      }
      Event ev;
      ev.at_start = true;
      for (const auto* m : c.content) ev.at_start = ev.at_start && m->center.x > x0;
      ev.at_end = true;
      for (const auto* m : c.content) ev.at_end = ev.at_end && m->center.x < x1;
      if (c.content.empty()) ev.at_end = false;
      ev.sig = std::move(k);
      // Members are scored later (they depend on the key before them).
      ev.sig.score = weakMember ? -1.0 : 0.0;
      for (const auto* a : g.naturals) claimed.insert(a->id);
      for (const auto* a : g.members) claimed.insert(a->id);
      events[static_cast<std::size_t>(si)].push_back(std::move(ev));
    }
    if (!c.clefs.empty()) slotClef[c.slot] = c.clefs.back()->subtype;
  }

  // --- classification and roles, staff by staff in reading order -------------
  std::map<int, std::optional<int>> current;   // staff slot → key in effect
  std::map<int, bool> known;                    // slot has a key yet
  std::map<int, std::optional<int>> courtesy;   // pending courtesy per slot
  std::map<int, int> lastSystem;                // slot → system of the last staff seen
  auto stepsOf = [&](const std::vector<SymbolId>& ids) {
    std::vector<double> v;
    for (const auto& id : ids) v.push_back(graph.find(id)->attribute("staff_step"));
    return v;
  };
  std::vector<KeySignature> all;
  for (int si : order) {
    auto& c = ctx[static_cast<std::size_t>(si)];
    const Staff& st = *c.staff;
    auto& evs = events[static_cast<std::size_t>(si)];
    std::sort(evs.begin(), evs.end(), [](const Event& a, const Event& b) { return a.sig.x_left < b.sig.x_left; });
    const int slot = c.slot;
    if (!known[slot] && cfg.initial_fifths) {
      current[slot] = cfg.initial_fifths;
      known[slot] = true;
    }
    const bool hasStartSig = !evs.empty() && evs.front().at_start;
    if (!hasStartSig) {
      // Nothing written at the start of this staff.
      if (!known[slot]) {
        KeySignature k;
        k.staff_index = si;
        k.system_index = st.system_index;
        k.x_left = k.x_right = st.bounds.x;
        k.fifths = 0;
        k.implicit = true;
        k.anchor = "staff_start";
        k.clef = clefAt(c, st.bounds.x + 1);
        k.score = 1.0;
        k.role = KeySignatureRole::kInitial;
        current[slot] = 0;
        known[slot] = true;
        out.segments.push_back({si, static_cast<double>(st.bounds.x), 0, ""});
        all.push_back(std::move(k));
      } else {
        if (auto it = courtesy.find(slot); it != courtesy.end() && it->second) {
          current[slot] = it->second;  // the courtesy announced it
          out.warnings.push_back("staff " + std::to_string(si) +
                                 ": key change announced at the previous system end is not restated");
        } else if (current[slot] && *current[slot] != 0) {
          out.warnings.push_back("staff " + std::to_string(si) + ": no key signature at the system start, key " +
                                 std::to_string(*current[slot]) + " carried over");
        }
        out.segments.push_back({si, static_cast<double>(st.bounds.x), current[slot], ""});
      }
      courtesy.erase(slot);
    }
    for (auto& ev : evs) {
      KeySignature& k = ev.sig;
      const bool weak = k.score < 0;
      const auto clef = keyClefOf(k.clef);
      if (!clef) k.warnings.push_back(k.clef.empty() ? "no clef found: treble positions assumed"
                                                     : "clef " + k.clef + " has no known key positions: treble assumed");
      KeyClef kc = clef.value_or(KeyClef::kTreble);
      const auto mSteps = stepsOf(k.members);
      if (!clef && !k.members.empty()) {
        // Clef not recognised: the clef whose positions fit best.
        const bool sharp = glyphOf(*graph.find(k.members.front())) == Glyph::kSharp;
        double bestFit = -1;
        for (KeyClef cl : {KeyClef::kTreble, KeyClef::kBass, KeyClef::kAlto, KeyClef::kTenor}) {
          const double f = std::max(patternScore(mSteps, keySignatureSteps(cl, sharp), cfg.step_tolerance),
                                    mSteps.size() >= 2
                                        ? gappedScore(mSteps, keySignatureSteps(cl, sharp), cfg.step_tolerance).first - 0.01
                                        : 0.0);
          if (f > bestFit + 1e-9) {
            bestFit = f;
            kc = cl;
          }
        }
        static constexpr const char* kNames[] = {"treble", "bass", "alto", "tenor"};
        k.warnings.back() = std::string("clef not recognised: ") + kNames[static_cast<int>(kc)] + " positions fit best";
      }
      const auto nSteps = stepsOf(k.cancellations);
      const std::optional<int> before = known[slot] ? current[slot] : std::nullopt;
      // The key before it: at a system start, a pending courtesy counts.
      std::optional<int> prevKey = before;
      if (ev.at_start) {
        if (auto it = courtesy.find(slot); it != courtesy.end() && it->second) prevKey = before;
      }
      double score = 1.0;
      std::optional<int> fifths;
      if (!k.members.empty()) {
        const bool sharp = glyphOf(*graph.find(k.members.front())) == Glyph::kSharp;
        const Steps& p = keySignatureSteps(kc, sharp);
        const int count = static_cast<int>(k.members.size());
        score = count <= 7 ? patternScore(mSteps, p, cfg.step_tolerance) : 0.0;
        // Trailing members that do not fit (local accidentals right after
        // the signature) are released when a shorter signature fits.
        while (score < cfg.min_score && k.members.size() > 1) {
          std::vector<double> shorter(mSteps.begin(), mSteps.begin() + static_cast<std::ptrdiff_t>(k.members.size() - 1));
          const double s2 = patternScore(shorter, p, cfg.step_tolerance);
          if (s2 < cfg.min_score) break;
          claimed.erase(k.members.back());
          k.warnings.push_back(k.members.back().str() + " does not fit the signature: left as a local accidental");
          k.members.pop_back();
          score = s2;
        }
        int m = static_cast<int>(k.members.size());
        int span = m;
        // Undetected members: an in-order alignment with gaps.
        if (score < cfg.min_score && m >= 2) {
          const auto [gs, gspan] = gappedScore(mSteps, p, cfg.step_tolerance);
          if (gs > score + 0.2 && gs >= cfg.min_ambiguous_score) {
            score = std::min(gs, cfg.min_score - 0.01);
            span = gspan;
            k.warnings.push_back(std::to_string(span - m) + " member(s) of the signature not detected");
          }
        }
        fifths = sharp ? span : -span;
        if (score < cfg.min_score && m <= 7 &&
            samePitchClasses(std::vector<double>(mSteps.begin(), mSteps.begin() + m), p)) {
          k.warnings.push_back("accidentals not in the standard order");
          score = std::max(score, cfg.min_ambiguous_score);
        }
        // Alternative: the other glyph type at these positions.
        const double other = patternScore(std::vector<double>(mSteps.begin(), mSteps.begin() + m),
                                          keySignatureSteps(kc, !sharp), cfg.step_tolerance);
        if (other > 0) k.alternatives.emplace_back(sharp ? -m : m, 0.5 * other);
        if (span != m) k.alternatives.emplace_back(sharp ? m : -m, 0.5 * score);
        m = span;
        if (m > 7) {
          k.warnings.push_back("more than seven accidentals");
          score = 0;
        }
      } else {
        fifths = 0;
      }
      if (!k.cancellations.empty()) {
        // Naturals cancel members of the key before.
        double best = 0;
        std::optional<int> from = prevKey;
        for (bool sharp : {true, false}) {
          if (prevKey && *prevKey != 0 && (*prevKey > 0) != sharp) continue;
          const Steps& p = keySignatureSteps(kc, sharp);
          // Cancelled members are the first ones, or (same accidental type,
          // fewer of them) those after the new key's members.
          std::size_t offset = 0;
          if (fifths && *fifths != 0 && ((*fifths > 0) == sharp)) offset = static_cast<std::size_t>(std::abs(*fifths));
          for (std::size_t off : {offset, std::size_t{0}}) {
            best = std::max(best, patternScore(nSteps, p, cfg.step_tolerance, off));
          }
        }
        const int cancelled = static_cast<int>(k.cancellations.size());
        k.cancelled = cancelled;
        if (!prevKey) k.warnings.push_back("cancellation naturals without a known previous key");
        if (from && *from != 0 && cancelled > std::abs(*from)) k.warnings.push_back("more naturals than the previous key has accidentals");
        score = k.members.empty() ? best : std::min(score, 0.5 * (score + best));
      }
      k.score = std::clamp(score, 0.0, 1.0);
      if (k.score >= cfg.min_score) {
        k.status = KeySignatureStatus::kRecognized;
      } else if (k.score >= cfg.min_ambiguous_score) {
        k.status = KeySignatureStatus::kAmbiguous;
      } else {
        k.status = KeySignatureStatus::kUnknown;
        if (fifths) k.alternatives.insert(k.alternatives.begin(), {*fifths, k.score});
        fifths.reset();
      }
      // One or two accidentals fitting no signature are local accidentals
      // (e.g. a sharp before the first note), not an unknown key.
      if (k.status == KeySignatureStatus::kUnknown && k.members.size() + k.cancellations.size() <= 2) continue;
      if (weak && k.status == KeySignatureStatus::kRecognized) {
        k.status = KeySignatureStatus::kAmbiguous;
        k.warnings.push_back("a member's class is uncertain");
      }
      if (!clef && k.status == KeySignatureStatus::kRecognized) k.status = KeySignatureStatus::kAmbiguous;
      k.fifths = fifths;
      std::sort(k.alternatives.begin(), k.alternatives.end(),
                [](const auto& a, const auto& b) { return a.second > b.second; });

      // Role.
      if (!known[slot]) {
        k.role = KeySignatureRole::kInitial;
      } else if (ev.at_start) {
        auto pending = courtesy.find(slot);
        if (fifths == before) {
          k.role = KeySignatureRole::kRestatement;
        } else {
          k.role = KeySignatureRole::kChange;
          if (pending != courtesy.end() && pending->second && pending->second != fifths) {
            k.warnings.push_back("differs from the courtesy signature at the end of the previous system");
          }
        }
      } else if (fifths == before && k.cancellations.empty()) {
        k.role = KeySignatureRole::kRepeated;
      } else if (ev.at_end) {
        k.role = KeySignatureRole::kCourtesy;
      } else {
        k.role = KeySignatureRole::kChange;
      }
      if (ev.at_start) courtesy.erase(slot);
      if (k.role == KeySignatureRole::kCourtesy) {
        courtesy[slot] = fifths;
      } else if (k.role != KeySignatureRole::kRepeated) {
        current[slot] = fifths;
        known[slot] = true;
      }
      if (k.role != KeySignatureRole::kCourtesy && k.role != KeySignatureRole::kRepeated) {
        out.segments.push_back({si, ev.at_start ? static_cast<double>(st.bounds.x) : k.x_right, fifths, ""});
        out.segments.back().signature_id = std::to_string(all.size());  // fixed below
      }
      all.push_back(k);
    }
    lastSystem[slot] = st.system_index;
  }

  // Ids in reading order (system, staff, x); segment ids follow.
  std::vector<std::size_t> idx(all.size());
  for (std::size_t i = 0; i < idx.size(); ++i) idx[i] = i;
  std::stable_sort(idx.begin(), idx.end(), [&](std::size_t a, std::size_t b) {
    if (all[a].staff_index != all[b].staff_index) return all[a].staff_index < all[b].staff_index;
    return all[a].x_left < all[b].x_left;
  });
  std::vector<std::string> newId(all.size());
  for (std::size_t k = 0; k < idx.size(); ++k) {
    newId[idx[k]] = "K" + std::to_string(k + 1);
    all[idx[k]].id = newId[idx[k]];
  }
  for (auto& s : out.segments) {
    if (!s.signature_id.empty()) s.signature_id = newId[static_cast<std::size_t>(std::stoul(s.signature_id))];
  }
  for (std::size_t k : idx) out.signatures.push_back(all[k]);
  // Implicit initial signatures carry their own segment (created above with
  // an empty id): give them their id.
  for (auto& s : out.segments) {
    if (!s.signature_id.empty()) continue;
    for (const auto& k : out.signatures) {
      if (k.implicit && k.staff_index == s.staff_index && k.x_left == s.x_from) s.signature_id = k.id;
    }
  }
  std::stable_sort(out.segments.begin(), out.segments.end(), [](const KeySegment& a, const KeySegment& b) {
    return a.staff_index != b.staff_index ? a.staff_index < b.staff_index : a.x_from < b.x_from;
  });

  // Staves of one system should start in the same key (warning only:
  // transposing instruments legitimately differ).
  for (const auto& [sys, list] : systems) {
    std::set<std::optional<int>> starts;
    for (int si : list) starts.insert(out.keyAt(si, staves.staves[static_cast<std::size_t>(si)].bounds.x + 1));
    if (starts.size() > 1) {
      out.warnings.push_back("system " + std::to_string(sys + 1) + ": staves start in different keys");
    }
  }
  for (const auto& k : out.signatures) {
    for (const auto& id : k.members) out.signature_accidentals.push_back(id);
    for (const auto& id : k.cancellations) out.signature_accidentals.push_back(id);
  }
  NAVASYNC_LOG(kDebug, "key", out.signatures.size() << " key signatures, " << out.signature_accidentals.size()
                                                     << " accidentals in signatures");
  return out;
}

int applyKeySignatureContexts(SymbolGraph& graph, const KeySignatureResult& result) {
  const std::set<SymbolId> members(result.signature_accidentals.begin(), result.signature_accidentals.end());
  std::set<SymbolId> manualLink, linked;
  std::vector<SymbolRelationship> automaticLinks;
  for (const auto& r : graph.relationships()) {
    if (r.kind != RelationshipKind::kAccidentalNotehead) continue;
    linked.insert(r.from);
    if (r.manual) manualLink.insert(r.from);
    else if (members.count(r.from)) automaticLinks.push_back(r);
  }
  int changed = 0;
  std::vector<MusicalSymbol> updates;
  for (const auto& s : graph.symbols()) {
    if (s.type != SymbolType::kAccidental || s.verified || s.user_edited || manualLink.count(s.id)) continue;
    const long ctx = std::lround(s.attribute("context", 0));
    long want = ctx;
    if (members.count(s.id)) {
      want = 1;
    } else if (ctx == 1) {
      want = linked.count(s.id) ? 0 : 2;
    }
    if (want == ctx) continue;
    MusicalSymbol u = s;
    setAttr(u, "context", static_cast<double>(want));
    updates.push_back(std::move(u));
  }
  for (const auto& u : updates) {
    graph.replace(u);
    ++changed;
  }
  for (const auto& r : automaticLinks) {
    const MusicalSymbol* a = graph.find(r.from);
    if (a && !a->verified && !a->user_edited) graph.unrelate(r);
  }
  return changed;
}

}  // namespace navasync
