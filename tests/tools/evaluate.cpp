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

#include "fixtures.hpp"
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
  std::vector<double> phase1_ms, recognition_ms;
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
  t.classes["notehead"] += heads;
  t.classes["stem"] += stems;
  t.classes["beam"] += beams;
  t.classes["flag"] += flags;
  t.classes["clef"] += clefs;
  t.classes["rest"] += rests;

  // Associations: ground-truth links whose two ends were both detected.
  std::map<int, SymbolId> found;  // ground-truth id -> detected id
  for (const auto* sc : {&heads, &stems, &beams, &flags, &clefs, &rests}) {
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

}  // namespace

int main(int argc, char** argv) {
  std::uint32_t firstSeed = 1001;
  int perConfig = 2;
  std::vector<int> spacings{12, 16, 20, 26}, styles{0, 1, 2};
  bool noise = false;
  std::string json;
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
    else {
      std::cerr << "usage: navasync-evaluate [--first-seed N] [--pages-per-config N] [--spacings a,b] "
                   "[--styles a,b] [--noise] [--json file]\n";
      return a == "--help" || a == "-h" ? 0 : 2;
    }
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
        << ", \"recognition_p95\": " << percentile(t.recognition_ms, 0.95) << "},\n  \"peak_rss_mib\": " << peakMb
        << "\n}\n";
  }
  return 0;
}
