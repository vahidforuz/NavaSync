// navasync-evaluate: measures phase-2 symbol recognition on labelled
// synthetic pages that were NOT used for tuning (tuning used seeds 1-4 and
// the fixed unit-test pages; evaluation seeds start at 1001 by default).
//
// For every page: phase 1 (preprocessing, staves, deskew, staff removal) and
// symbol recognition run on the rendered image; detections are matched to
// the ground truth one-to-one (centre distance + IoU, Hungarian-free greedy
// by cost, see symbol_metrics.hpp).
//
// Usage: navasync-evaluate [--first-seed N] [--pages-per-config N]
//                          [--spacings 12,16,20,26] [--styles 0,1,2]
//                          [--noise] [--json out.json]
//        navasync-evaluate --real IMAGE --truth ANNOTATION.json
//        navasync-evaluate --real IMAGE --barline-truth ANNOTATION.json
//
// --real evaluates the accidental stage on a real page against a manual
// annotation (format navasync.accidental_truth/1, e.g.
// example/BachInvention5.accidentals.json): local accidentals are matched by
// centre distance (at most one interline); detections inside the annotated
// key-signature zones are counted as key-signature members.

#include <sys/resource.h>

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include <opencv2/imgcodecs.hpp>

#include "fixtures.hpp"
#include "navasync/document/document.hpp"
#include "navasync/io/json_reader.hpp"
#include "navasync/pipeline/omr_pipeline.hpp"
#include "navasync/recognition/measure/measure.hpp"
#include "navasync/recognition/symbol_recognition.hpp"
#include "recognition_fixture.hpp"

using namespace navasync;
using namespace navasync::test;

namespace {

struct Ratio {
  long ok = 0, n = 0;
  void add(bool good) {
    ++n;
    ok += good ? 1 : 0;
  }
  [[nodiscard]] double value() const { return n ? static_cast<double>(ok) / n : 1.0; }
};

struct Totals {
  std::map<std::string, DetectionScore> classes;
  std::map<std::string, Ratio> associations;
  std::vector<double> phase1_ms, recognition_ms, accidental_ms, barline_ms;
  int pages = 0;
};

std::vector<int> parseList(const std::string& s) {
  std::vector<int> v;
  std::stringstream ss(s);
  std::string item;
  while (std::getline(ss, item, ',')) v.push_back(std::stoi(item));
  return v;
}

bool supportedClef(const std::string& t) { return t == "treble" || t == "bass" || t == "alto" || t == "tenor"; }

const MusicalSymbol& det(const SymbolGraph& g, int i) { return g.symbols()[static_cast<std::size_t>(i)]; }

bool related(const SymbolGraph& g, const SymbolId& from, const SymbolId& to) {
  for (const auto& rel : g.relationshipsOf(to)) {
    if (rel.from == from && rel.to == to) return true;
  }
  return false;
}

void evaluatePage(const LabeledScore& s, const SymbolRecognitionResult& r, Totals& t) {
  const SymbolGraph& g = r.graph;
  const double d = s.staves[0].spacing;

  // Detection and classification per class.
  const auto heads = matchObjects(truthOf(s, GtKind::kNotehead), detectedOf(g, SymbolType::kNotehead), 0.4 * d);
  const auto stems = matchObjects(truthOf(s, GtKind::kStem), detectedOf(g, SymbolType::kStem), 0.6 * d, 0.3);
  std::vector<LabeledBox> beamTruth, beamDet, flagTruth, flagDet, clefTruth, restTruth;
  for (const auto* b : s.of(GtKind::kBeam)) beamTruth.push_back({b->box, b->center, b->hook ? "partial" : "full", b->id});
  for (std::size_t i = 0; i < g.symbols().size(); ++i) {
    const auto& sym = g.symbols()[i];
    if (sym.type == SymbolType::kBeam) beamDet.push_back({sym.bounds, sym.center, sym.subtype, static_cast<int>(i)});
    if (sym.type == SymbolType::kFlag) {
      flagDet.push_back({sym.bounds, sym.center, std::to_string(static_cast<int>(sym.attribute("count"))),
                         static_cast<int>(i)});
    }
  }
  for (const auto* f : s.of(GtKind::kFlag)) flagTruth.push_back({f->box, f->center, std::to_string(f->level), f->id});
  for (const auto* c : s.of(GtKind::kClef)) {
    clefTruth.push_back({c->box, c->center, supportedClef(c->subtype) ? c->subtype : "unknown", c->id});
  }
  for (const auto* rs : s.of(GtKind::kRest)) restTruth.push_back({rs->box, rs->center, rs->subtype, rs->id});
  const auto beams = matchObjects(beamTruth, beamDet, 0.8 * d, 0.3);
  const auto flags = matchObjects(flagTruth, flagDet, 0.8 * d, 0.3);
  const auto clefs = matchObjects(clefTruth, detectedOf(g, SymbolType::kClef), d, 0.4);
  const auto rests = matchObjects(restTruth, detectedOf(g, SymbolType::kRest), 0.6 * d, 0.4);
  const auto accidentals = matchObjects(truthOf(s, GtKind::kAccidental), detectedOf(g, SymbolType::kAccidental), 0.6 * d, 0.4);
  t.classes["accidental"] += accidentals;
  t.classes["notehead"] += heads;
  t.classes["stem"] += stems;
  t.classes["beam"] += beams;
  t.classes["flag"] += flags;
  t.classes["clef"] += clefs;
  t.classes["rest"] += rests;
  // Barlines (step 12): every barline the page generator drew, typed or not
  // (plain ones are single barlines); centres within 0.8 interline.
  std::vector<LabeledBox> barTruth;
  for (const auto* b : s.of(GtKind::kOther, "barline")) {
    barTruth.push_back({b->box, b->center, b->barline_type.empty() ? "single" : b->barline_type, b->id});
  }
  const auto barScore = matchObjects(barTruth, detectedOf(g, SymbolType::kBarline), 0.8 * d, 0.3);
  t.classes["barline"] += barScore;
  if (std::getenv("NAVASYNC_EVAL_VERBOSE")) {
    for (int i : barScore.unmatched_detections) {
      const auto& x = det(g, i);
      std::cerr << "barline false positive " << x.id.str() << " " << x.subtype << " " << x.bounds << " staves "
                << x.attribute("first_staff", -1) << "-" << x.attribute("last_staff", -1) << "\n";
    }
    for (int i : barScore.unmatched_truth) std::cerr << "barline missed " << s.at(i).box << "\n";
    if (!barScore.unmatched_detections.empty() && std::getenv("NAVASYNC_EVAL_DUMP")) {
      static int n = 0;
      cv::imwrite(std::string(std::getenv("NAVASYNC_EVAL_DUMP")) + "/fp_" + std::to_string(n++) + ".png", s.image);
    }
  }
  const auto dotTruth = [&] {
    std::vector<LabeledBox> v;
    for (const auto* b : s.of(GtKind::kOther, "repeat_dot")) v.push_back({b->box, b->center, "dot", b->id});
    return v;
  }();
  if (!dotTruth.empty()) t.classes["repeat_dot"] += matchObjects(dotTruth, detectedOf(g, SymbolType::kRepeatDot), 0.4 * d, 0.3);

  // Associations: ground-truth links whose two ends were both detected.
  std::map<int, SymbolId> found;  // ground-truth id -> detected id
  for (const auto* sc : {&heads, &stems, &beams, &flags, &clefs, &rests, &accidentals}) {
    for (auto [ti, di] : sc->matches) found[ti] = det(g, di).id;
  }
  auto linkCheck = [&](const DetectionScore& sc, const char* name) {
    for (auto [ti, di] : sc.matches) {
      for (int other : s.at(ti).links) {
        auto it = found.find(other);
        if (it == found.end()) continue;
        // Relationships point at the stem.
        const SymbolId self = det(g, di).id;
        const bool toStem = s.at(ti).kind != GtKind::kStem;
        t.associations[name].add(toStem ? related(g, self, it->second) : related(g, it->second, self));
      }
    }
  };
  linkCheck(stems, "notehead-stem");
  linkCheck(beams, "beam-stem");
  linkCheck(flags, "flag-stem");
  for (auto [ti, di] : clefs.matches) {
    t.associations["clef-staff"].add(det(g, di).staff_index == s.at(ti).staff);
    t.associations["clef-reference-line"].add(static_cast<int>(det(g, di).attribute("reference_step")) ==
                                              s.at(ti).reference_step);
  }
  for (auto [ti, di] : rests.matches) {
    t.associations["rest-staff"].add(det(g, di).staff_index == s.at(ti).staff);
    const std::string& type = s.at(ti).subtype;
    if (type == "whole" || type == "half") {
      t.associations["rest-line"].add(static_cast<int>(det(g, di).attribute("line_step")) == s.at(ti).reference_step);
    }
  }
  for (auto [ti, di] : heads.matches) {
    t.associations["notehead-staff"].add(det(g, di).staff_index == s.at(ti).staff);
  }
  for (auto [ti, di] : accidentals.matches) {
    const auto& truth = s.at(ti);
    const auto& acc = det(g, di);
    t.associations["accidental-staff"].add(acc.staff_index == truth.staff);
    const bool key = accidentalContextOf(acc) == AccidentalContext::kKeySignature;
    t.associations[truth.key_signature ? "accidental-key-signature (true members found)"
                                       : "accidental-local (not taken for key signature)"]
        .add(truth.key_signature == key);
    // The linked notehead (first link) when both ends were detected; an
    // ambiguous relationship does not count as correct.
    if (truth.links.empty()) continue;
    auto it = found.find(truth.links.front());
    if (it == found.end()) continue;
    bool ok = false;
    for (const auto& rel : g.relationshipsOf(acc.id)) {
      ok = ok || (rel.kind == RelationshipKind::kAccidentalNotehead && rel.from == acc.id && rel.to == it->second &&
                  !rel.ambiguous);
    }
    t.associations["accidental-notehead"].add(ok);
  }
}

double percentile(std::vector<double> v, double p) {
  if (v.empty()) return 0;
  std::sort(v.begin(), v.end());
  return v[static_cast<std::size_t>(std::min<double>(v.size() - 1, std::floor(p * (v.size() - 1) + 0.5)))];
}

double mean(const std::vector<double>& v) {
  double s = 0;
  for (double x : v) s += x;
  return v.empty() ? 0 : s / v.size();
}

int evaluateReal(const std::string& imagePath, const std::string& truthPath) {
  std::ifstream in(truthPath);
  if (!in) {
    std::cerr << "cannot read " << truthPath << "\n";
    return 1;
  }
  std::stringstream text;
  text << in.rdbuf();
  auto truth = parseJson(text.str());
  if (!truth) {
    std::cerr << truthPath << ": " << truth.error().describe() << "\n";
    return 1;
  }
  auto doc = DocumentImporter().open(imagePath);
  if (!doc) {
    std::cerr << imagePath << ": " << doc.error().describe() << "\n";
    return 1;
  }
  auto page = doc->loadPage(0);
  if (!page) {
    std::cerr << imagePath << ": " << page.error().describe() << "\n";
    return 1;
  }
  const auto t0 = std::chrono::steady_clock::now();
  auto result = OmrPipeline().processPage(*page);
  const auto t1 = std::chrono::steady_clock::now();
  if (!result) {
    std::cerr << imagePath << ": " << result.error().describe() << "\n";
    return 1;
  }
  const SymbolGraph& g = result->recognition.graph;
  const double d = result->staves.global_interline;
  double accidentalMs = 0;
  for (const auto& st : result->recognition.timings) {
    if (st.stage == "accidentals") accidentalMs = st.elapsed_ms;
  }
  const auto& ks = (*truth)["key_signature"];
  auto inKeyZone = [&](const cv::Point2d& c) {
    for (const auto& z : ks["zones"].items()) {
      if (c.y >= z["y_min"].asNumber() && c.y < z["y_max"].asNumber() && c.x <= z["x_max"].asNumber()) return true;
    }
    return false;
  };
  struct Truth {
    cv::Point2d c;
    std::string type;
    int measure;
  };
  std::vector<Truth> local;
  for (const auto& a : (*truth)["local_accidentals"].items()) {
    local.push_back({{a["x"].asNumber(), a["y"].asNumber()}, a["type"].asString(), static_cast<int>(a["measure"].asNumber())});
  }
  std::vector<const MusicalSymbol*> dets = g.ofType(SymbolType::kAccidental);
  // Greedy one-to-one matching by centre distance.
  std::vector<std::tuple<double, std::size_t, std::size_t>> pairs;
  for (std::size_t t = 0; t < local.size(); ++t) {
    for (std::size_t k = 0; k < dets.size(); ++k) {
      const double dist = cv::norm(local[t].c - cv::Point2d(dets[k]->center.x, dets[k]->center.y));
      if (dist <= d) pairs.emplace_back(dist, t, k);
    }
  }
  std::sort(pairs.begin(), pairs.end());
  std::vector<int> truthMatch(local.size(), -1), detMatch(dets.size(), -1);
  for (auto [dist, t, k] : pairs) {
    if (truthMatch[t] >= 0 || detMatch[k] >= 0) continue;
    truthMatch[t] = static_cast<int>(k);
    detMatch[k] = static_cast<int>(t);
  }
  int tp = 0, correctType = 0, keyMembers = 0, keyFlats = 0, keyLabelled = 0, fp = 0, associated = 0, localContext = 0;
  std::map<std::string, int> confusion;
  for (std::size_t t = 0; t < local.size(); ++t) {
    if (truthMatch[t] < 0) {
      std::cout << "missed: measure " << local[t].measure << " " << local[t].type << " at (" << local[t].c.x << ", "
                << local[t].c.y << ")\n";
      continue;
    }
    const MusicalSymbol& a = *dets[static_cast<std::size_t>(truthMatch[t])];
    ++tp;
    if (a.subtype == local[t].type) ++correctType;
    else ++confusion[local[t].type + " -> " + a.subtype];
    if (accidentalContextOf(a) != AccidentalContext::kKeySignature) ++localContext;
    if (accidentalAssociationStatus(g, a) == AccidentalAssociation::kAssociated) ++associated;
  }
  for (std::size_t k = 0; k < dets.size(); ++k) {
    if (detMatch[k] >= 0) continue;
    const MusicalSymbol& a = *dets[k];
    if (inKeyZone({a.center.x, a.center.y})) {
      ++keyMembers;
      keyFlats += a.subtype == ks["type"].asString() ? 1 : 0;
      keyLabelled += accidentalContextOf(a) == AccidentalContext::kKeySignature ? 1 : 0;
      continue;
    }
    ++fp;
    std::cout << "false positive: " << a.id.str() << " " << a.subtype << " at " << a.bounds << "\n";
  }
  const int fn = static_cast<int>(local.size()) - tp;
  const double precision = tp + fp ? static_cast<double>(tp) / (tp + fp) : 1.0;
  const double recall = local.empty() ? 1.0 : static_cast<double>(tp) / local.size();
  const double f1 = precision + recall > 0 ? 2 * precision * recall / (precision + recall) : 0.0;
  const int keyTotal = static_cast<int>(ks["members_per_staff"].asNumber() * ks["staves"].asNumber());
  rusage usage{};
  getrusage(RUSAGE_SELF, &usage);
  std::cout << std::fixed << std::setprecision(3) << "\n" << imagePath << " (interline " << d << " px)\n\n";
  std::cout << "| local accidentals | value |\n|---|---:|\n";
  std::cout << "| annotated | " << local.size() << " |\n| detected (TP) | " << tp << " |\n| false positives | " << fp
            << " |\n| missed (FN) | " << fn << " |\n| precision | " << precision << " |\n| recall | " << recall
            << " |\n| F1 | " << f1 << " |\n| type accuracy (of TP) | "
            << (tp ? static_cast<double>(correctType) / tp : 1.0) << " |\n| not taken for key signature (of TP) | "
            << localContext << " / " << tp << " |\n| associated with a notehead (of TP) | " << associated << " / " << tp
            << " |\n";
  for (const auto& [k, v] : confusion) std::cout << "| confusion " << k << " | " << v << " |\n";
  std::cout << "\n| key signature | value |\n|---|---:|\n| annotated members | " << keyTotal
            << " |\n| detections in key zones | " << keyMembers << " |\n| of which classified "
            << ks["type"].asString() << " | " << keyFlats << " |\n| of which labelled key signature | " << keyLabelled
            << " |\n";
  std::cout << std::setprecision(1) << "\n| time | ms |\n|---|---:|\n| whole page pipeline | "
            << std::chrono::duration<double, std::milli>(t1 - t0).count() << " |\n| accidental stage | " << accidentalMs
            << " |\n\npeak resident memory of the process: " << usage.ru_maxrss / 1024.0 << " MiB\n";
  return 0;
}

/// Barlines and measures of a real page against a navasync.barline_truth/1
/// annotation: barlines are matched one-to-one by original-image centre
/// (same vertical extent, x within one interline); measures are compared per
/// system (count and logical index of the first measure).
int evaluateBarlinesReal(const std::string& imagePath, const std::string& truthPath) {
  std::ifstream in(truthPath);
  if (!in) {
    std::cerr << "cannot read " << truthPath << "\n";
    return 1;
  }
  std::stringstream text;
  text << in.rdbuf();
  auto truth = parseJson(text.str());
  if (!truth || (*truth)["format"].asString() != "navasync.barline_truth/1") {
    std::cerr << truthPath << ": not a navasync.barline_truth/1 document\n";
    return 1;
  }
  auto doc = DocumentImporter().open(imagePath);
  if (!doc) {
    std::cerr << imagePath << ": " << doc.error().describe() << "\n";
    return 1;
  }
  auto page = doc->loadPage(0);
  if (!page) return 1;
  const auto t0 = std::chrono::steady_clock::now();
  auto result = OmrPipeline().processPage(*page);
  const auto t1 = std::chrono::steady_clock::now();
  if (!result) {
    std::cerr << imagePath << ": " << result.error().describe() << "\n";
    return 1;
  }
  const SymbolGraph& g = result->recognition.graph;
  const double d = result->staves.global_interline;
  struct T {
    int system;
    std::string type;
    double x, top, bottom;
  };
  std::vector<T> bars;
  for (const auto& b : (*truth)["barlines"].items()) {
    bars.push_back({b["system"].asInt(), b["type"].asString(), b["x"].asNumber(), b["y_top"].asNumber(),
                    b["y_bottom"].asNumber()});
  }
  std::vector<const MusicalSymbol*> det = g.ofType(SymbolType::kBarline);
  std::vector<bool> used(det.size(), false);
  int tp = 0, typed = 0;
  for (const auto& t : bars) {
    int best = -1;
    double bestD = d;
    for (std::size_t i = 0; i < det.size(); ++i) {
      if (used[i]) continue;
      const auto& c = det[i]->original_center;
      if (c.y < t.top || c.y > t.bottom) continue;
      if (std::abs(c.x - t.x) < bestD) {
        bestD = std::abs(c.x - t.x);
        best = static_cast<int>(i);
      }
    }
    if (best < 0) {
      std::cout << "missed: system " << t.system << " barline at x " << t.x << "\n";
      continue;
    }
    used[static_cast<std::size_t>(best)] = true;
    ++tp;
    if (det[static_cast<std::size_t>(best)]->subtype == t.type) ++typed;
    else std::cout << "type: system " << t.system << " x " << t.x << " read as " << det[static_cast<std::size_t>(best)]->subtype << "\n";
  }
  int fp = 0;
  for (std::size_t i = 0; i < det.size(); ++i) {
    if (used[i]) continue;
    ++fp;
    std::cout << "false positive: " << det[i]->id.str() << " " << det[i]->subtype << " at " << det[i]->original_bounds << "\n";
  }
  const int fn = static_cast<int>(bars.size()) - tp;
  const MeasureStructure ms =
      buildMeasures(g, result->staves, result->deskew.transform, 0, 1, true);
  // Measures per system (systems in page order).
  std::map<int, std::pair<int, int>> perSystem;  // system -> (count, first logical index)
  for (const auto& m : ms.measures) {
    auto& e = perSystem[m.system_index + 1];
    if (e.first == 0) e.second = m.logical_index;
    ++e.first;
  }
  int systemsOk = 0, numbersOk = 0, measuresTruth = 0;
  for (const auto& sy : (*truth)["systems"].items()) {
    const int s = sy["system"].asInt();
    measuresTruth += sy["measures"].asInt();
    const auto it = perSystem.find(s);
    const bool countOk = it != perSystem.end() && it->second.first == sy["measures"].asInt();
    const bool firstOk = it != perSystem.end() && it->second.second == sy["first_measure"].asInt();
    systemsOk += countOk ? 1 : 0;
    numbersOk += firstOk ? 1 : 0;
    if (!countOk || !firstOk) {
      std::cout << "system " << s << ": " << (it == perSystem.end() ? 0 : it->second.first) << " measures from "
                << (it == perSystem.end() ? 0 : it->second.second) << " (truth " << sy["measures"].asInt()
                << " from " << sy["first_measure"].asInt() << ")\n";
    }
  }
  int inferred = 0;
  for (const auto& m : ms.measures) inferred += m.status != BoundaryStatus::kResolved ? 1 : 0;
  double barMs = 0;
  for (const auto& st : result->recognition.timings) {
    if (st.stage == "barlines") barMs = st.elapsed_ms;
  }
  const double p = tp + fp ? tp / static_cast<double>(tp + fp) : 1.0, r = tp + fn ? tp / static_cast<double>(tp + fn) : 1.0;
  std::cout << std::fixed << std::setprecision(3) << "\n" << imagePath << " (interline " << d << " px)\n\n";
  std::cout << "| barlines | value |\n|---|---:|\n| annotated | " << bars.size() << " |\n| detected (TP) | " << tp
            << " |\n| false positives | " << fp << " |\n| missed | " << fn << " |\n| precision | " << p
            << " |\n| recall | " << r << " |\n| F1 | " << (p + r > 0 ? 2 * p * r / (p + r) : 0.0)
            << " |\n| type accuracy (matched) | " << (tp ? typed / static_cast<double>(tp) : 1.0) << " |\n";
  std::cout << "\n| measures | value |\n|---|---:|\n| annotated | " << measuresTruth << " |\n| reconstructed | "
            << ms.measures.size() << " |\n| systems with the right measure count | " << systemsOk << " / "
            << (*truth)["systems"].items().size() << " |\n| systems whose first logical index matches | "
            << numbersOk << " / " << (*truth)["systems"].items().size()
            << " |\n| measures with an inferred or uncertain boundary | " << inferred << " |\n";
  std::cout << std::setprecision(1) << "\n| time | ms |\n|---|---:|\n| whole page pipeline | "
            << std::chrono::duration<double, std::milli>(t1 - t0).count() << " |\n| barline stage | " << barMs
            << " |\n";
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  std::uint32_t firstSeed = 1001;
  int perConfig = 2;
  std::vector<int> spacings{12, 16, 20, 26}, styles{0, 1, 2};
  bool noise = false;
  std::string json, realImage, realTruth, barlineTruth;
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto next = [&]() -> std::string {
      if (i + 1 >= argc) {
        std::cerr << "missing value for " << a << "\n";
        std::exit(2);
      }
      return argv[++i];
    };
    if (a == "--first-seed") firstSeed = static_cast<std::uint32_t>(std::stoul(next()));
    else if (a == "--pages-per-config") perConfig = std::stoi(next());
    else if (a == "--spacings") spacings = parseList(next());
    else if (a == "--styles") styles = parseList(next());
    else if (a == "--noise") noise = true;
    else if (a == "--json") json = next();
    else if (a == "--real") realImage = next();
    else if (a == "--truth") realTruth = next();
    else if (a == "--barline-truth") barlineTruth = next();
    else {
      std::cerr << "usage: navasync-evaluate [--first-seed N] [--pages-per-config N] [--spacings a,b] "
                   "[--styles a,b] [--noise] [--json file]\n"
                   "       navasync-evaluate --real IMAGE --truth ANNOTATION.json\n"
                   "       navasync-evaluate --real IMAGE --barline-truth ANNOTATION.json\n";
      return a == "--help" || a == "-h" ? 0 : 2;
    }
  }
  if (!barlineTruth.empty()) {
    if (realImage.empty()) {
      std::cerr << "--barline-truth needs --real IMAGE\n";
      return 2;
    }
    return evaluateBarlinesReal(realImage, barlineTruth);
  }
  if (!realImage.empty() || !realTruth.empty()) {
    if (realImage.empty() || realTruth.empty()) {
      std::cerr << "--real and --truth go together\n";
      return 2;
    }
    return evaluateReal(realImage, realTruth);
  }
  if (firstSeed <= 4) std::cerr << "warning: seeds 1-4 were used for tuning\n";

  Totals t;
  std::uint32_t seed = firstSeed;
  for (int spacing : spacings) {
    for (int style : styles) {
      for (int k = 0; k < perConfig; ++k, ++seed) {
        auto o = randomPage(seed, spacing, style, 5);
        o.c_clefs = seed % 2 == 0;
        o.page.grand_staff = seed % 3 == 0;
        const auto s = composeRandomPage(o);
        cv::Mat image = s.image;
        if (noise) {
          image = addSaltPepper(addGaussianNoise(reduceContrast(image, 40, 225), 10, seed), 0.001, seed + 1);
        }
        const auto t0 = std::chrono::steady_clock::now();
        PipelineConfig cfg;
        cfg.recognition.enabled = false;
        const PageResult page = runPhase1(image, cfg);
        const auto t1 = std::chrono::steady_clock::now();
        auto rec = SymbolRecognizer().recognize(recognitionInput(page));
        const auto t2 = std::chrono::steady_clock::now();
        if (!rec) {
          std::cerr << "seed " << seed << ": " << rec.error().describe() << "\n";
          return 1;
        }
        t.phase1_ms.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
        t.recognition_ms.push_back(std::chrono::duration<double, std::milli>(t2 - t1).count());
        for (const auto& st : rec->timings) {
          if (st.stage == "accidentals") t.accidental_ms.push_back(st.elapsed_ms);
          if (st.stage == "barlines") t.barline_ms.push_back(st.elapsed_ms);
        }
        evaluatePage(s, *rec, t);
        ++t.pages;
      }
    }
  }
  rusage usage{};
  getrusage(RUSAGE_SELF, &usage);
  const double peakMb = usage.ru_maxrss / 1024.0;  // Linux: kilobytes

  std::cout << std::fixed << std::setprecision(3);
  std::cout << "pages " << t.pages << " (seeds " << firstSeed << "-" << seed - 1 << ", spacings";
  for (int sp : spacings) std::cout << " " << sp;
  std::cout << ", styles";
  for (int st : styles) std::cout << " " << st;
  std::cout << (noise ? ", noisy scans" : ", clean") << ")\n\n";
  std::cout << "| class | TP | FP | FN | precision | recall | F1 | type accuracy | mean IoU |\n";
  std::cout << "|---|---:|---:|---:|---:|---:|---:|---:|---:|\n";
  for (const auto& [name, sc] : t.classes) {
    std::cout << "| " << name << " | " << sc.tp << " | " << sc.fp << " | " << sc.fn << " | " << sc.precision()
              << " | " << sc.recall() << " | " << sc.f1() << " | " << sc.accuracy() << " | " << sc.mean_iou << " |\n";
  }
  std::cout << "\n| association | correct / checked | accuracy |\n|---|---:|---:|\n";
  for (const auto& [name, r] : t.associations) {
    std::cout << "| " << name << " | " << r.ok << " / " << r.n << " | " << r.value() << " |\n";
  }
  std::cout << std::setprecision(1);
  std::cout << "\n| time per page (ms) | mean | median | p95 |\n|---|---:|---:|---:|\n";
  std::cout << "| phase 1 | " << mean(t.phase1_ms) << " | " << percentile(t.phase1_ms, 0.5) << " | "
            << percentile(t.phase1_ms, 0.95) << " |\n";
  std::cout << "| recognition | " << mean(t.recognition_ms) << " | " << percentile(t.recognition_ms, 0.5) << " | "
            << percentile(t.recognition_ms, 0.95) << " |\n";
  std::cout << "| accidental stage | " << mean(t.accidental_ms) << " | " << percentile(t.accidental_ms, 0.5) << " | "
            << percentile(t.accidental_ms, 0.95) << " |\n";
  std::cout << "| barline stage | " << mean(t.barline_ms) << " | " << percentile(t.barline_ms, 0.5) << " | "
            << percentile(t.barline_ms, 0.95) << " |\n";
  std::cout << "\npeak resident memory of the process: " << peakMb << " MiB\n";

  if (!json.empty()) {
    std::ofstream out(json);
    out << std::setprecision(6) << "{\n  \"pages\": " << t.pages << ",\n  \"first_seed\": " << firstSeed
        << ",\n  \"noise\": " << (noise ? "true" : "false") << ",\n  \"classes\": {\n";
    bool first = true;
    for (const auto& [name, sc] : t.classes) {
      out << (first ? "" : ",\n") << "    \"" << name << "\": {\"tp\": " << sc.tp << ", \"fp\": " << sc.fp
          << ", \"fn\": " << sc.fn << ", \"precision\": " << sc.precision() << ", \"recall\": " << sc.recall()
          << ", \"f1\": " << sc.f1() << ", \"accuracy\": " << sc.accuracy() << ", \"mean_iou\": " << sc.mean_iou
          << "}";
      first = false;
    }
    out << "\n  },\n  \"associations\": {\n";
    first = true;
    for (const auto& [name, r] : t.associations) {
      out << (first ? "" : ",\n") << "    \"" << name << "\": {\"correct\": " << r.ok << ", \"checked\": " << r.n
          << ", \"accuracy\": " << r.value() << "}";
      first = false;
    }
    out << "\n  },\n  \"time_ms\": {\"phase1_mean\": " << mean(t.phase1_ms)
        << ", \"recognition_mean\": " << mean(t.recognition_ms)
        << ", \"recognition_p95\": " << percentile(t.recognition_ms, 0.95)
        << ", \"accidental_stage_mean\": " << mean(t.accidental_ms)
        << ", \"barline_stage_mean\": " << mean(t.barline_ms) << "},\n  \"peak_rss_mib\": " << peakMb
        << "\n}\n";
  }
  return 0;
}
