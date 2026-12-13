// navasync-cli: run the OMR pipeline on a PDF or image from the command line
// (no Flutter needed) and write the processed images, staff geometry,
// recognised symbols and, with --debug, every intermediate stage.

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "navasync/common/logging.hpp"
#include "navasync/pipeline/omr_pipeline.hpp"
#include "navasync/recognition/measure/measure.hpp"

namespace fs = std::filesystem;
using namespace navasync;

namespace {

constexpr int kExitOk = 0;
constexpr int kExitUsage = 1;
constexpr int kExitInput = 2;
constexpr int kExitProcessing = 3;

void printUsage(std::ostream& os) {
  os << R"(Usage: navasync-cli <input.(pdf|png|jpg|tif)> [options]

Runs: import -> preprocessing -> deskew/orientation -> staff detection -> staff removal
      -> symbol recognition (noteheads, stems, beams and flags, clefs, rests)

Output:
  -o, --output DIR          output directory (default: navasync-out)
      --pages LIST          1-based pages, e.g. 1,3-5 (default: all)
      --debug               write every intermediate image and recognition overlay
      --overlays            write recognition overlays without the other debug images

Import:
      --dpi N               PDF rendering resolution (36-1200, default 300)
      --image-dpi N         resolution assumed for images without density

Preprocessing:
      --binarization M      otsu | adaptive-mean | adaptive-gaussian | sauvola (default otsu)
      --contrast M          none | percentile | clahe (default percentile)
      --denoise M           none | median | gaussian | bilateral (default none)
      --window N            local window for adaptive/sauvola (odd, 0 = auto)
      --adaptive-c X        constant subtracted by adaptive methods (default 10)
      --sauvola-k X         Sauvola k (default 0.2)
      --despeckle N         remove ink specks up to N pixels (default 4, 0 = off)

Deskew:
      --no-deskew           disable skew and orientation correction
      --no-orientation      only correct small skew, never 90/180/270 turns
      --max-skew DEG        skew search range (default 10)

Staff lines:
      --no-staff-removal    detect staves but keep the lines in the image
      --trim-contacts       also remove line stubs under notes touching a line

Symbol recognition:
      --no-recognition      stop after staff removal
      --stages LIST         stages to run, comma separated: noteheads, stems,
                            beams_flags, clefs, rests, accidentals, barlines,
                            ledger_lines | all
                            (a stage also runs the stages it depends on)
                            (stages a selected stage depends on are added; default all)
      --min-confidence X    minimum confidence of every recognition stage
      --param NAME=VALUE    set a recognition parameter (repeatable), e.g.
                            --param notehead.opening_size=0.6
      --list-params         list all recognition parameter names and exit

Other:
      --log-level L         trace | debug | info | warning | error | off (default warning)
  -h, --help                show this help
      --version             show the version
)";
}

std::optional<std::vector<std::size_t>> parsePages(const std::string& spec) {
  std::vector<std::size_t> pages;
  std::stringstream ss(spec);
  std::string part;
  while (std::getline(ss, part, ',')) {
    if (part.empty()) return std::nullopt;
    const auto dash = part.find('-');
    try {
      if (dash == std::string::npos) {
        const long v = std::stol(part);
        if (v < 1) return std::nullopt;
        pages.push_back(static_cast<std::size_t>(v - 1));
      } else {
        const long a = std::stol(part.substr(0, dash));
        const long b = std::stol(part.substr(dash + 1));
        if (a < 1 || b < a) return std::nullopt;
        for (long v = a; v <= b; ++v) pages.push_back(static_cast<std::size_t>(v - 1));
      }
    } catch (const std::exception&) {
      return std::nullopt;
    }
  }
  if (pages.empty()) return std::nullopt;
  return pages;
}

struct Options {
  fs::path input;
  fs::path output = "navasync-out";
  std::vector<std::size_t> pages;
  bool debug = false;
  bool overlays = false;
  PipelineConfig config;
};

/// Applies the minimum confidence to every recognition stage.
void setMinConfidence(RecognitionConfig& r, double value) {
  r.notehead.min_confidence = value;
  r.stem.min_confidence = value;
  r.beam.min_confidence = value;
  r.clef.min_confidence = value;
  r.rest.min_confidence = value;
  r.accidental.min_confidence = value;
  r.barline.min_confidence = value;
  r.ledger.min_confidence = value;
}

/// Returns an exit code when the program should stop (help, version, error).
std::optional<int> parseArgs(int argc, char** argv, Options& opt) {
  std::vector<std::string> args(argv + 1, argv + argc);
  auto fail = [](const std::string& msg) {
    std::cerr << "navasync-cli: " << msg << "\nTry 'navasync-cli --help'.\n";
    return std::optional<int>(kExitUsage);
  };
  for (std::size_t i = 0; i < args.size(); ++i) {
    const std::string& a = args[i];
    auto next = [&](std::string& out) {
      if (i + 1 >= args.size()) return false;
      out = args[++i];
      return true;
    };
    std::string v;
    auto number = [&](double& out) {
      if (!next(v)) return false;
      try {
        std::size_t used = 0;
        out = std::stod(v, &used);
        return used == v.size();
      } catch (const std::exception&) {
        return false;
      }
    };
    double num = 0;
    if (a == "-h" || a == "--help") {
      printUsage(std::cout);
      return kExitOk;
    } else if (a == "--version") {
      std::cout << "navasync-cli 0.2.0 (phase 2)\n";
      return kExitOk;
    } else if (a == "-o" || a == "--output") {
      if (!next(v)) return fail("missing value for " + a);
      opt.output = v;
    } else if (a == "--pages") {
      if (!next(v)) return fail("missing value for --pages");
      auto pages = parsePages(v);
      if (!pages) return fail("invalid page list '" + v + "'");
      opt.pages = *pages;
    } else if (a == "--debug") {
      opt.debug = true;
    } else if (a == "--dpi") {
      if (!number(num)) return fail("--dpi needs a number");
      opt.config.import.pdf_dpi = num;
    } else if (a == "--image-dpi") {
      if (!number(num)) return fail("--image-dpi needs a number");
      opt.config.import.fallback_image_dpi = num;
    } else if (a == "--binarization") {
      if (!next(v)) return fail("missing value for --binarization");
      auto& b = opt.config.preprocessing.binarization;
      if (v == "otsu") b = BinarizationMethod::kOtsu;
      else if (v == "adaptive-mean") b = BinarizationMethod::kAdaptiveMean;
      else if (v == "adaptive-gaussian") b = BinarizationMethod::kAdaptiveGaussian;
      else if (v == "sauvola") b = BinarizationMethod::kSauvola;
      else return fail("unknown binarization '" + v + "'");
    } else if (a == "--contrast") {
      if (!next(v)) return fail("missing value for --contrast");
      auto& c = opt.config.preprocessing.contrast;
      if (v == "none") c = ContrastMethod::kNone;
      else if (v == "percentile") c = ContrastMethod::kPercentileStretch;
      else if (v == "clahe") c = ContrastMethod::kClahe;
      else return fail("unknown contrast method '" + v + "'");
    } else if (a == "--denoise") {
      if (!next(v)) return fail("missing value for --denoise");
      auto& d = opt.config.preprocessing.denoise;
      if (v == "none") d = DenoiseMethod::kNone;
      else if (v == "median") d = DenoiseMethod::kMedian;
      else if (v == "gaussian") d = DenoiseMethod::kGaussian;
      else if (v == "bilateral") d = DenoiseMethod::kBilateral;
      else return fail("unknown denoise method '" + v + "'");
    } else if (a == "--window") {
      if (!number(num)) return fail("--window needs a number");
      opt.config.preprocessing.window_size = static_cast<int>(num);
    } else if (a == "--adaptive-c") {
      if (!number(num)) return fail("--adaptive-c needs a number");
      opt.config.preprocessing.adaptive_c = num;
    } else if (a == "--sauvola-k") {
      if (!number(num)) return fail("--sauvola-k needs a number");
      opt.config.preprocessing.sauvola_k = num;
    } else if (a == "--despeckle") {
      if (!number(num)) return fail("--despeckle needs a number");
      opt.config.preprocessing.despeckle_max_area = static_cast<int>(num);
    } else if (a == "--no-deskew") {
      opt.config.deskew_enabled = false;
    } else if (a == "--no-orientation") {
      opt.config.deskew.detect_orientation = false;
    } else if (a == "--max-skew") {
      if (!number(num)) return fail("--max-skew needs a number");
      opt.config.deskew.max_skew_deg = num;
    } else if (a == "--no-staff-removal") {
      opt.config.staff_removal.enabled = false;
    } else if (a == "--trim-contacts") {
      opt.config.staff_removal.trim_one_sided_contacts = true;
    } else if (a == "--overlays") {
      opt.overlays = true;
    } else if (a == "--no-recognition") {
      opt.config.recognition.enabled = false;
    } else if (a == "--stages") {
      if (!next(v)) return fail("missing value for --stages");
      if (v == "all") {
        opt.config.recognition.enableOnly(allRecognitionStages());
      } else {
        std::vector<RecognitionStage> stages;
        std::stringstream ss(v);
        std::string name;
        while (std::getline(ss, name, ',')) {
          RecognitionStage stage{};
          if (!parseRecognitionStage(name, stage)) return fail("unknown recognition stage '" + name + "'");
          stages.push_back(stage);
        }
        if (stages.empty()) return fail("empty stage list");
        opt.config.recognition.enableOnly(stages);
      }
    } else if (a == "--min-confidence") {
      if (!number(num)) return fail("--min-confidence needs a number");
      setMinConfidence(opt.config.recognition, num);
    } else if (a == "--param") {
      if (!next(v)) return fail("missing value for --param");
      const auto eq = v.find('=');
      if (eq == std::string::npos) return fail("--param needs NAME=VALUE");
      double value = 0;
      try {
        std::size_t used = 0;
        value = std::stod(v.substr(eq + 1), &used);
        if (used != v.size() - eq - 1) return fail("invalid value in --param " + v);
      } catch (const std::exception&) {
        return fail("invalid value in --param " + v);
      }
      if (auto st = setRecognitionParameter(opt.config.recognition, v.substr(0, eq), value); !st) {
        return fail(st.error().message);
      }
    } else if (a == "--list-params") {
      for (const auto& n : recognitionParameterNames()) std::cout << n << '\n';
      return kExitOk;
    } else if (a == "--log-level") {
      if (!next(v)) return fail("missing value for --log-level");
      if (v == "trace") setLogLevel(LogLevel::kTrace);
      else if (v == "debug") setLogLevel(LogLevel::kDebug);
      else if (v == "info") setLogLevel(LogLevel::kInfo);
      else if (v == "warning") setLogLevel(LogLevel::kWarning);
      else if (v == "error") setLogLevel(LogLevel::kError);
      else if (v == "off") setLogLevel(LogLevel::kOff);
      else return fail("unknown log level '" + v + "'");
    } else if (!a.empty() && a[0] == '-') {
      return fail("unknown option '" + a + "'");
    } else if (opt.input.empty()) {
      opt.input = a;
    } else {
      return fail("more than one input file given");
    }
  }
  if (opt.input.empty()) return fail("no input file given");
  if (auto st = opt.config.validate(); !st) return fail(st.error().message);
  return std::nullopt;
}

}  // namespace

int main(int argc, char** argv) {
  Options opt;
  if (auto code = parseArgs(argc, argv, opt)) return *code;

  auto doc = DocumentImporter(opt.config.import).open(opt.input);
  if (!doc) {
    std::cerr << "navasync-cli: " << doc.error().describe() << '\n';
    return kExitInput;
  }
  for (std::size_t p : opt.pages) {
    if (p >= doc->pageCount()) {
      std::cerr << "navasync-cli: page " << p + 1 << " does not exist (document has " << doc->pageCount()
                << " page(s))\n";
      return kExitUsage;
    }
  }
  const auto& meta = doc->metadata();
  std::cout << "Input:  " << opt.input.string() << " (" << toString(meta.format) << ", " << meta.page_count
            << " page(s))\nOutput: " << opt.output.string() << "\n";

  std::vector<std::size_t> pages = opt.pages;
  if (pages.empty()) {
    for (std::size_t i = 0; i < doc->pageCount(); ++i) pages.push_back(i);
  }
  const OmrPipeline pipeline(opt.config);
  std::vector<PageResult> results;
  int exitCode = kExitOk;
  int nextMeasure = 1;
  for (std::size_t index : pages) {
    auto page = doc->loadPage(index);
    Result<PageResult> result = page ? pipeline.processPage(*page) : Result<PageResult>(page.error());
    if (!result) {
      std::cerr << "page " << index + 1 << ": " << result.error().describe() << '\n';
      exitCode = kExitProcessing;
      continue;
    }
    std::ostringstream dirName;
    dirName << "page-" << std::setw(3) << std::setfill('0') << index + 1;
    // Measures are numbered over the whole document.
    auto written = writePageArtifacts(*result, opt.output / dirName.str(), opt.debug, opt.overlays, nextMeasure);
    std::size_t measureCount = 0;
    if (result->recognition.performed && result->recognition.graph.count(SymbolType::kBarline) > 0) {
      measureCount = buildMeasures(result->recognition.graph, result->staves, result->deskew.transform, index,
                                   nextMeasure, nextMeasure == 1)
                         .measures.size();
      nextMeasure += static_cast<int>(measureCount);
    }
    if (!written) {
      std::cerr << "page " << index + 1 << ": " << written.error().describe() << '\n';
      return kExitProcessing;
    }
    const auto& r = *result;
    std::cout << std::fixed << std::setprecision(2) << "page " << index + 1 << ": " << r.staves.staves.size()
              << " staves in " << r.staves.system_count << " system(s), interline " << r.staves.global_interline
              << " px, skew " << r.deskew.skew_angle_deg << " deg"
              << (r.deskew.skew_corrected ? " (corrected)" : "") << ", orientation " << r.deskew.orientation_deg
              << " deg, staff confidence " << r.staves.confidence << ", " << written->size() << " file(s), "
              << std::setprecision(0) << r.elapsed_ms << " ms\n";
    if (r.recognition.performed) {
      std::cout << "  symbols: " << r.recognition.graph.symbols().size();
      for (RecognitionStage stage : r.recognition.stages_run) {
        switch (stage) {
          case RecognitionStage::kNoteheads:
            std::cout << ", noteheads " << r.recognition.noteheads.noteheads.size();
            break;
          case RecognitionStage::kStems:
            std::cout << ", stems " << r.recognition.stems.stems.size();
            break;
          case RecognitionStage::kBeamsFlags:
            std::cout << ", beams " << r.recognition.beams_flags.beams.size() << ", flags "
                      << r.recognition.beams_flags.flags.size();
            break;
          case RecognitionStage::kClefs:
            std::cout << ", clefs " << r.recognition.clefs.clefs.size();
            break;
          case RecognitionStage::kRests:
            std::cout << ", rests " << r.recognition.rests.rests.size();
            break;
          case RecognitionStage::kAccidentals:
            std::cout << ", accidentals " << r.recognition.accidentals.accidentals.size() << " ("
                      << r.recognition.accidentals.associations.size() << " notehead links)";
            break;
          case RecognitionStage::kBarlines:
            std::cout << ", barlines " << r.recognition.barlines.barlines.size() << " ("
                      << r.recognition.barlines.dots.size() << " repeat dots), measures " << measureCount;
            break;
          case RecognitionStage::kLedgerLines:
            std::cout << ", ledger lines " << r.recognition.ledger_lines.ledger_lines.size() << " ("
                      << r.recognition.ledger_lines.reassignments.size() << " staff reassignments, "
                      << r.recognition.ledger_lines.ambiguous_noteheads.size() << " ambiguous)";
            break;
        }
      }
      std::cout << ", relationships " << r.recognition.graph.relationships().size() << std::setprecision(0) << ", "
                << r.recognition.elapsed_ms << " ms\n";
    }
    for (const auto& w : r.warnings) std::cout << "  warning: " << w << '\n';
    results.push_back(std::move(result).value());
  }

  std::error_code ec;
  fs::create_directories(opt.output, ec);
  // Once every page has been processed, replace the isolated context files
  // with the document-level resolution (including previous-page sources).
  if (exitCode == kExitOk && results.size() == doc->pageCount() &&
      std::all_of(results.begin(), results.end(), [](const PageResult& p) {
        return std::find(p.recognition.stages_run.begin(), p.recognition.stages_run.end(),
                         RecognitionStage::kBarlines) != p.recognition.stages_run.end();
      })) {
    if (auto st = recalculateMusicalContexts(results); !st) {
      std::cerr << "navasync-cli: " << st.error().describe() << '\n';
      return kExitProcessing;
    }
    std::vector<std::string> keys, times, reports;
    MusicalContextResolutionResult all;
    for (const auto& p : results) {
      std::ostringstream name;
      name << "page-" << std::setw(3) << std::setfill('0') << p.page_index + 1;
      const auto dir = opt.output / name.str() / "recognition";
      const MusicalContextPage input{&p.staves, &p.measures, &p.recognition, &p.deskew.transform};
      std::ofstream localContext(dir / "musical_context.json", std::ios::binary);
      localContext << musicalContextToJson(p.musical_context) << '\n';
      std::ofstream localReport(dir / "signature_recognition_report.json", std::ios::binary);
      localReport << signatureRecognitionReportToJson(input, p.musical_context) << '\n';
      if (!localContext || !localReport) return kExitProcessing;
      keys.push_back(recognizedKeySignaturesToJson(input, 0));
      times.push_back(recognizedTimeSignaturesToJson(input, 0));
      reports.push_back(signatureRecognitionReportToJson(input, p.musical_context, 0));
      all.contexts.insert(all.contexts.end(), p.musical_context.contexts.begin(), p.musical_context.contexts.end());
      all.changes.insert(all.changes.end(), p.musical_context.changes.begin(), p.musical_context.changes.end());
    }
    auto combined = [](const char* format, const std::vector<std::string>& entries) {
      std::string out = std::string("{\"format\":\"") + format + "\",\"pages\":[";
      for (std::size_t i = 0; i < entries.size(); ++i) { if (i) out += ','; out += entries[i]; }
      return out + "]}";
    };
    auto write = [&](const char* file, const std::string& body) {
      std::ofstream stream(opt.output / file, std::ios::binary);
      stream << body << '\n';
      return static_cast<bool>(stream);
    };
    if (!write("recognized_key_signatures.json", combined("navasync.document_key_signatures/1", keys)) ||
        !write("recognized_time_signatures.json", combined("navasync.document_time_signatures/1", times)) ||
        !write("musical_context.json", musicalContextToJson(all)) ||
        !write("signature_recognition_report.json", combined("navasync.document_signature_report/1", reports))) {
      return kExitProcessing;
    }
  }
  std::ofstream summary(opt.output / "document.json", std::ios::binary);
  summary << documentSummaryToJson(meta, results) << '\n';
  if (!summary) {
    std::cerr << "navasync-cli: cannot write " << (opt.output / "document.json").string() << '\n';
    return kExitProcessing;
  }
  return exitCode;
}
