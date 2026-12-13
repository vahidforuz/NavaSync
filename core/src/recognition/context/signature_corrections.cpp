#include "navasync/recognition/context/signature_corrections.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <set>

#include "navasync/recognition/key/key_signature.hpp"
#include "navasync/recognition/time/time_signature.hpp"

namespace navasync {
namespace {

bool has(const MusicalSymbol& s, std::string_view key) {
  return std::any_of(s.attributes.begin(), s.attributes.end(), [&](const auto& a) { return a.first == key; });
}
bool flag(const MusicalSymbol& s, std::string_view key) { return s.attribute(key, 0.0) != 0.0; }
std::optional<double> optAttr(const MusicalSymbol& s, std::string_view key) {
  if (!has(s, key) || !std::isfinite(s.attribute(key))) return std::nullopt;
  return s.attribute(key);
}
bool integral(double v) { return std::isfinite(v) && std::abs(v - std::round(v)) < 1e-6; }
bool powerOfTwo(int v) { return v >= 1 && (v & (v - 1)) == 0; }

std::string provenanceOf(const MusicalSymbol& s) {
  // "verification" = 1: the automatic reading confirmed unchanged by the
  // user. Anything else the user entered is manual.
  return flag(s, "verification") ? "verified" : "manual";
}

bool overlaps(double a0, double a1, double b0, double b1) { return std::max(a0, b0) <= std::min(a1, b1); }

// Matching tolerance: half an interline, so that a detection shifted a
// little by reprocessing is still recognised as the corrected one.
double toleranceOf(const StaffDetectionResult& staves, int staff) {
  if (staff < 0 || static_cast<std::size_t>(staff) >= staves.staves.size()) return 0.0;
  return 0.5 * staves.staves[static_cast<std::size_t>(staff)].geometry.interline;
}

int systemOf(const StaffDetectionResult& staves, int staff) {
  if (staff < 0 || static_cast<std::size_t>(staff) >= staves.staves.size()) return -1;
  return staves.staves[static_cast<std::size_t>(staff)].system_index;
}

}  // namespace

SignatureCorrectionCheck checkSignatureCorrection(const MusicalSymbol& s) {
  SignatureCorrectionCheck out;
  if (!isSignatureCorrection(s.type)) return out;
  const std::string what = s.type == SymbolType::kKeySignature ? "key signature " : "time signature ";
  if (s.staff_index < 0) {
    out.error = what + s.id.str() + " has no staff";
    return out;
  }
  if (flag(s, "deleted") || flag(s, "unknown")) return out;
  if (s.type == SymbolType::kKeySignature) {
    const auto f = optAttr(s, "fifths");
    if (!f || !integral(*f) || *f < -7 || *f > 7) out.error = what + s.id.str() + ": fifths must be an integer from -7 to 7";
    const double c = s.attribute("cancelled", 0);
    if (!integral(c) || c < 0 || c > 7) out.error = what + s.id.str() + ": cancelled must be 0..7";
    return out;
  }
  const std::string& d = s.subtype;
  if (d != "numeric" && d != "common" && d != "cut") {
    out.error = what + s.id.str() + ": display must be numeric, common or cut";
    return out;
  }
  if (d != "numeric" && !has(s, "numerator")) return out;  // C and cut imply their meter
  const auto n = optAttr(s, "numerator"), q = optAttr(s, "denominator");
  if (!n || !q || !integral(*n) || !integral(*q) || *n < 1 || *q < 1 || *n > 99 || *q > 99) {
    out.error = what + s.id.str() + ": numerator and denominator must be integers from 1 to 99";
    return out;
  }
  if (*n > 32 || !powerOfTwo(static_cast<int>(*q))) {
    out.warning = what + s.id.str() + ": " + std::to_string(static_cast<int>(*n)) + "/" +
                  std::to_string(static_cast<int>(*q)) + " is not a supported meter (kept as entered)";
  }
  return out;
}

void applySignatureCorrections(SymbolRecognitionResult& r, const StaffDetectionResult& staves) {
  // Idempotent: drop what an earlier application produced.
  auto& keys = r.key_signatures.signatures;
  auto& times = r.time_signatures.signatures;
  const bool hadCorrections =
      std::any_of(keys.begin(), keys.end(), [](const KeySignature& k) { return !k.correction_id.empty(); }) ||
      std::any_of(times.begin(), times.end(), [](const TimeSignature& t) { return !t.correction_id.empty(); });
  keys.erase(std::remove_if(keys.begin(), keys.end(), [](const KeySignature& k) { return !k.correction_id.empty(); }),
             keys.end());
  times.erase(std::remove_if(times.begin(), times.end(), [](const TimeSignature& t) { return !t.correction_id.empty(); }),
              times.end());
  r.key_signatures.deleted.clear();
  r.time_signatures.deleted.clear();
  const bool restored = !r.key_signatures.overridden.empty() || !r.time_signatures.overridden.empty() || hadCorrections;
  for (auto& k : r.key_signatures.overridden) keys.push_back(std::move(k));
  for (auto& t : r.time_signatures.overridden) times.push_back(std::move(t));
  r.key_signatures.overridden.clear();
  r.time_signatures.overridden.clear();
  {
    // Members claimed by earlier corrections are recomputed below.
    std::set<SymbolId> automatic;
    for (const auto& k : keys) {
      automatic.insert(k.members.begin(), k.members.end());
      automatic.insert(k.cancellations.begin(), k.cancellations.end());
    }
    auto& claimed = r.key_signatures.signature_accidentals;
    claimed.erase(std::remove_if(claimed.begin(), claimed.end(), [&](const SymbolId& id) { return !automatic.contains(id); }),
                  claimed.end());
  }

  std::vector<const MusicalSymbol*> keyFixes, timeFixes;
  for (const auto& s : r.graph.symbols()) {
    if (s.type == SymbolType::kKeySignature) keyFixes.push_back(&s);
    if (s.type == SymbolType::kTimeSignature) timeFixes.push_back(&s);
  }
  // Nothing to do on an uncorrected result (automatic segments untouched).
  if (keyFixes.empty() && timeFixes.empty() && !restored) return;

  // --- key signatures -------------------------------------------------------
  std::vector<KeySignature> addedKeys;
  for (const auto* s : keyFixes) {
    if (!checkSignatureCorrection(*s).error.empty()) continue;  // never committed; defensive
    const double tol = toleranceOf(staves, s->staff_index);
    const double l = s->bounds.x - tol, rr = s->bounds.x + s->bounds.width + tol;
    std::vector<std::string> replaced;
    keys.erase(std::remove_if(keys.begin(), keys.end(), [&](const KeySignature& k) {
                 const bool hit = k.staff_index == s->staff_index && overlaps(k.x_left, std::max(k.x_right, k.x_left + 1), l, rr);
                 if (hit) {
                   replaced.push_back(k.id);
                   r.key_signatures.overridden.push_back(k);
                 }
                 return hit;
               }),
               keys.end());
    if (flag(*s, "deleted")) {
      r.key_signatures.deleted.push_back({s->id.str(), s->staff_index, s->bounds, replaced});
      continue;
    }
    KeySignature k;
    k.id = s->id.str();
    k.correction_id = k.id;
    k.replaces = replaced;
    k.staff_index = s->staff_index;
    k.system_index = systemOf(staves, s->staff_index);
    k.x_left = s->bounds.x;
    k.x_right = s->bounds.x + s->bounds.width;
    k.region = s->bounds;
    k.anchor = "manual";
    k.score = 1.0;
    k.user_confirmed = s->verified;
    k.provenance = provenanceOf(*s);
    k.effective_x = optAttr(*s, "effective_x");
    k.cancelled = static_cast<int>(s->attribute("cancelled", 0));
    if (flag(*s, "unknown")) {
      k.status = KeySignatureStatus::kUnknown;
    } else {
      k.fifths = static_cast<int>(std::lround(s->attribute("fifths")));
      k.status = KeySignatureStatus::kRecognized;
    }
    // Members: sharps/flats/naturals of the staff inside the region.
    std::vector<const MusicalSymbol*> inside;
    for (const auto* a : r.graph.ofType(SymbolType::kAccidental)) {
      if (a->staff_index == s->staff_index && s->bounds.contains(cv::Point(static_cast<int>(a->center.x),
                                                                           static_cast<int>(a->center.y))))
        inside.push_back(a);
    }
    std::sort(inside.begin(), inside.end(), [](const auto* a, const auto* b) { return a->center.x < b->center.x; });
    for (const auto* a : inside) (a->subtype == "natural" ? k.cancellations : k.members).push_back(a->id);
    if (k.fifths && !k.members.empty() && static_cast<int>(k.members.size()) != std::abs(*k.fifths)) {
      k.warnings.push_back(std::to_string(k.members.size()) + " accidental(s) in the region, the value has " +
                           std::to_string(std::abs(*k.fifths)));
    }
    if (flag(*s, "courtesy")) k.role = KeySignatureRole::kCourtesy;
    else if (flag(*s, "repeated")) k.role = KeySignatureRole::kRepeated;
    else k.role = KeySignatureRole::kChange;  // refined below
    for (const auto& id : k.members) r.key_signatures.signature_accidentals.push_back(id);
    for (const auto& id : k.cancellations) r.key_signatures.signature_accidentals.push_back(id);
    addedKeys.push_back(std::move(k));
  }
  keys.insert(keys.end(), addedKeys.begin(), addedKeys.end());

  // --- time signatures ------------------------------------------------------
  std::vector<TimeSignature> addedTimes;
  for (const auto* s : timeFixes) {
    const auto check = checkSignatureCorrection(*s);
    if (!check.error.empty()) continue;
    const double tol = toleranceOf(staves, s->staff_index);
    const double l = s->bounds.x - tol, rr = s->bounds.x + s->bounds.width + tol;
    std::vector<std::string> replaced;
    times.erase(std::remove_if(times.begin(), times.end(), [&](const TimeSignature& t) {
                  const bool hit = t.staff_index == s->staff_index &&
                                   overlaps(t.bounds.x, t.bounds.x + std::max(1, t.bounds.width), l, rr);
                  if (hit) {
                    replaced.push_back(t.id);
                    r.time_signatures.overridden.push_back(t);
                  }
                  return hit;
                }),
                times.end());
    if (flag(*s, "deleted")) {
      r.time_signatures.deleted.push_back({s->id.str(), s->staff_index, s->bounds, replaced});
      continue;
    }
    TimeSignature t;
    t.id = s->id.str();
    t.correction_id = t.id;
    t.replaces = replaced;
    t.staff_index = s->staff_index;
    t.system_index = systemOf(staves, s->staff_index);
    t.bounds = s->bounds;
    t.score = 1.0;
    t.provenance = provenanceOf(*s);
    t.user_confirmed = s->verified;
    t.effective_x = optAttr(*s, "effective_x");
    t.display = s->subtype == "common" ? TimeSignatureDisplay::kCommon
                : s->subtype == "cut"  ? TimeSignatureDisplay::kCut
                                       : TimeSignatureDisplay::kNumeric;
    if (flag(*s, "unknown")) {
      t.status = TimeSignatureStatus::kUnknown;
    } else {
      Meter m = t.display == TimeSignatureDisplay::kCommon ? Meter{4, 4}
                : t.display == TimeSignatureDisplay::kCut  ? Meter{2, 2}
                                                           : Meter{};
      if (has(*s, "numerator")) {
        m = {static_cast<int>(std::lround(s->attribute("numerator"))),
             static_cast<int>(std::lround(s->attribute("denominator")))};
      }
      if (check.warning.empty()) {
        t.meter = m;
        t.status = TimeSignatureStatus::kRecognized;
      } else {
        t.unsupported = m;
        t.status = TimeSignatureStatus::kUnknown;
        t.warnings.push_back(check.warning);
      }
    }
    if (flag(*s, "courtesy")) t.role = TimeSignatureRole::kCourtesy;
    else if (flag(*s, "repeated")) t.role = TimeSignatureRole::kRepeated;
    else t.role = TimeSignatureRole::kChange;  // refined below
    addedTimes.push_back(std::move(t));
  }
  times.insert(times.end(), addedTimes.begin(), addedTimes.end());

  // --- conflicting corrections ---------------------------------------------
  // Two kept corrections of one place with different values: neither is
  // chosen silently. Both become ambiguous (context: unresolved) with a
  // warning naming the other, until the user removes one.
  auto overlapX = [](double a0, double a1, double b0, double b1) { return std::max(a0, b0) <= std::min(a1, b1); };
  for (std::size_t i = 0; i < keys.size(); ++i) {
    for (std::size_t j = i + 1; j < keys.size(); ++j) {
      auto& a = keys[i];
      auto& b = keys[j];
      if (a.correction_id.empty() || b.correction_id.empty() || a.staff_index != b.staff_index) continue;
      if (!overlapX(a.x_left, a.x_right, b.x_left, b.x_right) || (a.fifths == b.fifths && a.status == b.status)) continue;
      a.status = b.status = KeySignatureStatus::kAmbiguous;
      a.warnings.push_back("conflicts with correction " + b.id + " at the same place");
      b.warnings.push_back("conflicts with correction " + a.id + " at the same place");
    }
  }
  for (std::size_t i = 0; i < times.size(); ++i) {
    for (std::size_t j = i + 1; j < times.size(); ++j) {
      auto& a = times[i];
      auto& b = times[j];
      if (a.correction_id.empty() || b.correction_id.empty() || a.staff_index != b.staff_index) continue;
      if (!overlapX(a.bounds.x, a.bounds.br().x, b.bounds.x, b.bounds.br().x) ||
          (a.meter == b.meter && a.display == b.display && a.status == b.status))
        continue;
      a.status = b.status = TimeSignatureStatus::kAmbiguous;
      a.warnings.push_back("conflicts with correction " + b.id + " at the same place");
      b.warnings.push_back("conflicts with correction " + a.id + " at the same place");
    }
  }

  // --- order, roles of corrected occurrences, segments ----------------------
  std::stable_sort(keys.begin(), keys.end(), [](const KeySignature& a, const KeySignature& b) {
    return a.staff_index != b.staff_index ? a.staff_index < b.staff_index : a.x_left < b.x_left;
  });
  std::stable_sort(times.begin(), times.end(), [](const TimeSignature& a, const TimeSignature& b) {
    return a.staff_index != b.staff_index ? a.staff_index < b.staff_index : a.bounds.x < b.bounds.x;
  });
  {
    std::map<int, std::optional<int>> current;
    std::map<int, bool> seen;
    for (auto& k : keys) {
      const bool known = seen[k.staff_index];
      if (!k.correction_id.empty() && k.role != KeySignatureRole::kCourtesy && k.role != KeySignatureRole::kRepeated) {
        k.role = !known ? KeySignatureRole::kInitial
                 : current[k.staff_index] == k.fifths ? KeySignatureRole::kRestatement
                                                      : KeySignatureRole::kChange;
      }
      if (k.role != KeySignatureRole::kCourtesy && k.role != KeySignatureRole::kRepeated) {
        current[k.staff_index] = k.fifths;
        seen[k.staff_index] = true;
      }
    }
    std::map<int, std::optional<Meter>> meter;
    std::map<int, bool> seenT;
    for (auto& t : times) {
      if (!t.correction_id.empty() && t.role != TimeSignatureRole::kCourtesy && t.role != TimeSignatureRole::kRepeated) {
        t.role = !seenT[t.staff_index] ? TimeSignatureRole::kInitial
                 : (meter[t.staff_index] == t.meter && t.meter) ? TimeSignatureRole::kRepeated
                                                                 : TimeSignatureRole::kChange;
      }
      if (t.role != TimeSignatureRole::kCourtesy && t.role != TimeSignatureRole::kRepeated) {
        meter[t.staff_index] = t.meter;
        seenT[t.staff_index] = true;
      }
    }
  }
  r.key_signatures.segments.clear();
  for (const auto& k : keys) {
    if (k.role == KeySignatureRole::kCourtesy || k.role == KeySignatureRole::kRepeated) continue;
    double from = k.effective_x.value_or(k.x_right);
    if (k.role == KeySignatureRole::kInitial && k.staff_index >= 0 &&
        static_cast<std::size_t>(k.staff_index) < staves.staves.size() && !k.effective_x)
      from = staves.staves[static_cast<std::size_t>(k.staff_index)].bounds.x;
    r.key_signatures.segments.push_back({k.staff_index, from, k.fifths, k.id});
  }
  r.time_signatures.segments.clear();
  for (const auto& t : times) {
    if (t.role == TimeSignatureRole::kCourtesy || t.role == TimeSignatureRole::kRepeated) continue;
    r.time_signatures.segments.push_back(
        {t.staff_index, t.effective_x.value_or(static_cast<double>(t.bounds.x)), t.meter, t.id});
  }
}

namespace {
Status checkRegion(const StaffDetectionResult& staves, int staff, const BoundingBox& region) {
  if (staff < 0 || static_cast<std::size_t>(staff) >= staves.staves.size())
    return makeError(ErrorCode::kInvalidArgument, "the region needs a valid staff");
  if (region.width < 2 || region.height < 2) return makeError(ErrorCode::kInvalidArgument, "the region is empty");
  return okStatus();
}
bool inside(const BoundingBox& r, const MusicalSymbol& s) {
  return s.center.x >= r.x && s.center.x <= r.x + r.width && s.center.y >= r.y && s.center.y <= r.y + r.height;
}
MusicalSymbol regionSymbol(SymbolType type, int staff, const BoundingBox& region) {
  MusicalSymbol m;
  m.type = type;
  m.staff_index = staff;
  m.bounds = region;
  m.center = Point(region.x + region.width / 2.0, region.y + region.height / 2.0);
  m.origin = SymbolOrigin::kManual;
  return m;
}
void attr(MusicalSymbol& s, const std::string& k, double v) {
  for (auto& [key, value] : s.attributes) {
    if (key == k) {
      value = v;
      return;
    }
  }
  s.attributes.emplace_back(k, v);
}
}  // namespace

Result<SymbolProposal> proposeTimeSignature(const RecognitionInput& input, const SymbolGraph& graph, int staff,
                                            const BoundingBox& region) {
  if (auto st = checkRegion(input.staves, staff, region); !st) return st.error();
  RecognitionInput local = input;
  const cv::Rect page(0, 0, input.staff_removed.cols, input.staff_removed.rows);
  const cv::Rect roi = cv::Rect(region) & page;
  if (roi.area() <= 0) return makeError(ErrorCode::kInvalidArgument, "the region is outside the page");
  auto keep = [&](const cv::Mat& m) {
    if (m.empty()) return m;
    cv::Mat out = cv::Mat::zeros(m.size(), m.type());
    m(roi).copyTo(out(roi));
    return out;
  };
  local.binary = keep(input.binary);
  local.staff_removed = keep(input.staff_removed);
  local.staff_mask = keep(input.staff_mask);
  SymbolGraph g;
  for (const auto& s : graph.symbols()) {
    if (isSignatureCorrection(s.type)) continue;
    if (s.type != SymbolType::kBarline && s.type != SymbolType::kClef && inside(region, s)) continue;
    g.add(s);
  }
  TimeSignatureConfig cfg;
  cfg.keep_rejected = true;
  cfg.require_system_support = false;  // the other staves are masked out
  auto r = recognizeTimeSignatures(local, g, cfg);
  if (!r) return r.error();
  SymbolProposal p;
  p.symbol = regionSymbol(SymbolType::kTimeSignature, staff, region);
  p.symbol.subtype = "numeric";
  p.staff.staff_index = staff;
  const TimeSignature* best = nullptr;
  int bestArea = 0;
  for (const auto& t : r->signatures) {
    const int a = t.staff_index == staff ? (cv::Rect(t.bounds) & roi).area() : 0;
    if (a > bestArea) {
      best = &t;
      bestArea = a;
    }
  }
  if (best) {
    p.symbol.subtype = std::string(toString(best->display));
    p.detector_confidence = best->score;
    if (best->meter) {
      attr(p.symbol, "numerator", best->meter->numerator);
      attr(p.symbol, "denominator", best->meter->denominator);
      p.method = best->status == TimeSignatureStatus::kRecognized ? "detector" : "ambiguous";
      p.message = std::to_string(best->meter->numerator) + "/" + std::to_string(best->meter->denominator) + " (" +
                  std::string(toString(best->status)) + ")";
      for (const auto& [m, sc] : best->alternatives)
        p.message += "; alternative " + std::to_string(m.numerator) + "/" + std::to_string(m.denominator);
    } else {
      attr(p.symbol, "unknown", 1);
      p.method = "ambiguous";
      p.message = "a time signature shape was found but its value could not be read";
    }
    return p;
  }
  attr(p.symbol, "unknown", 1);
  p.method = "none";
  p.message = "no time signature read in the region";
  for (const auto& c : r->rejected) {
    if (c.staff_index == staff && (cv::Rect(c.bounds) & roi).area() > 0) {
      p.message += ": " + c.rejection;
      break;
    }
  }
  return p;
}

Result<SymbolProposal> proposeKeySignature(const SymbolGraph& graph, const StaffDetectionResult& staves, int staff,
                                           const BoundingBox& region) {
  if (auto st = checkRegion(staves, staff, region); !st) return st.error();
  SymbolProposal p;
  p.symbol = regionSymbol(SymbolType::kKeySignature, staff, region);
  p.symbol.subtype = "key";
  p.staff.staff_index = staff;
  std::vector<const MusicalSymbol*> acc;
  int naturals = 0;
  for (const auto* a : graph.ofType(SymbolType::kAccidental)) {
    if (a->staff_index != staff || !inside(region, *a)) continue;
    if (a->subtype == "natural") ++naturals;
    else acc.push_back(a);
  }
  std::sort(acc.begin(), acc.end(), [](const auto* a, const auto* b) { return a->center.x < b->center.x; });
  std::string clef;
  for (const auto* c : graph.ofType(SymbolType::kClef)) {
    if (c->staff_index == staff && c->center.x < region.x + region.width / 2.0) clef = c->subtype;
  }
  const auto kc = keyClefOf(clef);
  std::vector<std::string> notes;
  if (!kc) notes.push_back("no recognised clef: treble positions assumed");
  if (naturals) attr(p.symbol, "cancelled", std::min(naturals, 7));
  if (acc.empty()) {
    if (naturals) {
      attr(p.symbol, "fifths", 0);
      p.method = "ambiguous";
      p.message = std::to_string(naturals) + " natural(s), no sharp or flat: a cancellation to C major / A minor?";
    } else {
      attr(p.symbol, "unknown", 1);
      p.method = "none";
      p.message = "no sharp or flat recognised in the region (enter the value, or add the accidentals first)";
    }
    return p;
  }
  const bool sharps = acc.front()->subtype == "sharp";
  const bool mixed = std::any_of(acc.begin(), acc.end(), [&](const auto* a) { return (a->subtype == "sharp") != sharps; });
  const auto& steps = keySignatureSteps(kc.value_or(KeyClef::kTreble), sharps);
  int fit = 0;
  for (std::size_t i = 0; i < acc.size() && i < steps.size(); ++i)
    if (std::abs(acc[i]->attribute("staff_step") - steps[i]) <= 0.75) ++fit;
  const int n = static_cast<int>(std::min<std::size_t>(acc.size(), 7));
  attr(p.symbol, "fifths", sharps ? n : -n);
  p.detector_confidence = static_cast<double>(fit) / static_cast<double>(acc.size());
  p.method = !mixed && fit == static_cast<int>(acc.size()) && acc.size() <= 7 ? "detector" : "ambiguous";
  p.message = std::to_string(n) + (sharps ? " sharp(s)" : " flat(s)");
  if (mixed) notes.push_back("sharps and flats mixed");
  if (fit != static_cast<int>(acc.size()))
    notes.push_back(std::to_string(acc.size() - static_cast<std::size_t>(fit)) + " accidental(s) off the standard positions");
  for (const auto& note : notes) p.message += "; " + note;
  return p;
}

}  // namespace navasync
