#include "parameters.hpp"

#include <charconv>
#include <cmath>
#include <functional>
#include <sstream>

#include "navasync/navasync_c.h"

namespace navasync::capi {
namespace {

std::string number(double v) {
  std::ostringstream os;
  os.precision(10);
  os << v;
  return os.str();
}

bool parseNumber(const std::string& text, double& out) {
  if (text.empty()) return false;
  try {
    std::size_t used = 0;
    out = std::stod(text, &used);
    return used == text.size() && std::isfinite(out);
  } catch (...) {
    return false;
  }
}

struct Def {
  std::string name;
  int stage;
  std::string type;
  double min, max;
  std::vector<std::string> options;
  std::string description;
  std::function<std::string(const PipelineConfig&)> get;
  std::function<Status(PipelineConfig&, const std::string&)> set;
};

Status bad(const std::string& name, const std::string& why) {
  return makeError(ErrorCode::kInvalidArgument, "parameter " + name + ": " + why);
}

Def num(std::string name, int stage, double min, double max, std::string description,
        std::function<double&(PipelineConfig&)> field) {
  Def d{name, stage, "number", min, max, {}, std::move(description), nullptr, nullptr};
  d.get = [field](const PipelineConfig& c) { return number(field(const_cast<PipelineConfig&>(c))); };
  d.set = [field, name, min, max](PipelineConfig& c, const std::string& v) -> Status {
    double x = 0;
    if (!parseNumber(v, x)) return bad(name, "'" + v + "' is not a number");
    if (x < min || x > max) return bad(name, "must be in [" + number(min) + ", " + number(max) + "]");
    field(c) = x;
    return okStatus();
  };
  return d;
}

Def integer(std::string name, int stage, int min, int max, std::string description,
            std::function<int&(PipelineConfig&)> field) {
  Def d{name, stage, "integer", static_cast<double>(min), static_cast<double>(max), {}, std::move(description),
        nullptr, nullptr};
  d.get = [field](const PipelineConfig& c) { return std::to_string(field(const_cast<PipelineConfig&>(c))); };
  d.set = [field, name, min, max](PipelineConfig& c, const std::string& v) -> Status {
    double x = 0;
    if (!parseNumber(v, x) || x != std::floor(x)) return bad(name, "'" + v + "' is not an integer");
    if (x < min || x > max) return bad(name, "must be in [" + std::to_string(min) + ", " + std::to_string(max) + "]");
    field(c) = static_cast<int>(x);
    return okStatus();
  };
  return d;
}

Def flag(std::string name, int stage, std::string description, std::function<bool&(PipelineConfig&)> field) {
  Def d{name, stage, "bool", 0, 1, {}, std::move(description), nullptr, nullptr};
  d.get = [field](const PipelineConfig& c) { return field(const_cast<PipelineConfig&>(c)) ? "1" : "0"; };
  d.set = [field, name](PipelineConfig& c, const std::string& v) -> Status {
    if (v == "1" || v == "true") field(c) = true;
    else if (v == "0" || v == "false") field(c) = false;
    else return bad(name, "use 0 or 1");
    return okStatus();
  };
  return d;
}

template <typename E>
Def enumeration(std::string name, int stage, std::vector<std::string> options, std::string description,
                std::function<E&(PipelineConfig&)> field) {
  Def d{name, stage, "enum", 0, 0, options, std::move(description), nullptr, nullptr};
  d.get = [field, options](const PipelineConfig& c) {
    const int i = static_cast<int>(field(const_cast<PipelineConfig&>(c)));
    return i >= 0 && i < static_cast<int>(options.size()) ? options[static_cast<std::size_t>(i)] : std::string();
  };
  d.set = [field, name, options](PipelineConfig& c, const std::string& v) -> Status {
    for (std::size_t i = 0; i < options.size(); ++i) {
      if (options[i] == v) {
        field(c) = static_cast<E>(i);
        return okStatus();
      }
    }
    return bad(name, "unknown option '" + v + "'");
  };
  return d;
}

int recognitionStage(const std::string& name) {
  if (name.rfind("notehead.", 0) == 0) return NS_STAGE_NOTEHEADS;
  if (name.rfind("stem.", 0) == 0) return NS_STAGE_STEMS;
  if (name.rfind("beam.", 0) == 0) return NS_STAGE_BEAMS_FLAGS;
  if (name.rfind("clef.", 0) == 0) return NS_STAGE_CLEFS;
  if (name.rfind("accidental.", 0) == 0) return NS_STAGE_ACCIDENTALS;
  if (name.rfind("barline.", 0) == 0) return NS_STAGE_BARLINES;
  if (name.rfind("ledger.", 0) == 0) return NS_STAGE_LEDGER_LINES;
  if (name.rfind("dot.", 0) == 0) return NS_STAGE_DURATION;
  return NS_STAGE_RESTS;
}

const std::vector<Def>& definitions() {
  static const std::vector<Def> defs = [] {
    std::vector<Def> d;
    // Import.
    d.push_back(num("import.pdf_dpi", NS_STAGE_IMPORT, ImportOptions::kMinDpi, ImportOptions::kMaxDpi,
                    "PDF rendering resolution (dots per inch)",
                    [](PipelineConfig& c) -> double& { return c.import.pdf_dpi; }));
    // Preprocessing (enum option order = enum values).
    d.push_back(enumeration<ContrastMethod>(
        "preprocessing.contrast", NS_STAGE_PREPROCESSING, {"none", "percentile", "clahe"},
        "Contrast normalisation", [](PipelineConfig& c) -> ContrastMethod& { return c.preprocessing.contrast; }));
    d.push_back(num("preprocessing.low_percentile", NS_STAGE_PREPROCESSING, 0, 50,
                    "Percentile stretch: grey level mapped to black (%)",
                    [](PipelineConfig& c) -> double& { return c.preprocessing.low_percentile; }));
    d.push_back(num("preprocessing.high_percentile", NS_STAGE_PREPROCESSING, 50, 100,
                    "Percentile stretch: grey level mapped to white (%)",
                    [](PipelineConfig& c) -> double& { return c.preprocessing.high_percentile; }));
    d.push_back(num("preprocessing.clahe_clip_limit", NS_STAGE_PREPROCESSING, 0.1, 40, "CLAHE clip limit",
                    [](PipelineConfig& c) -> double& { return c.preprocessing.clahe_clip_limit; }));
    d.push_back(integer("preprocessing.clahe_tile_grid", NS_STAGE_PREPROCESSING, 1, 64, "CLAHE tiles per side",
                        [](PipelineConfig& c) -> int& { return c.preprocessing.clahe_tile_grid; }));
    d.push_back(enumeration<DenoiseMethod>(
        "preprocessing.denoise", NS_STAGE_PREPROCESSING, {"none", "median", "gaussian", "bilateral"},
        "Grey-level noise reduction", [](PipelineConfig& c) -> DenoiseMethod& { return c.preprocessing.denoise; }));
    d.push_back(integer("preprocessing.median_kernel", NS_STAGE_PREPROCESSING, 3, 15, "Median kernel (odd)",
                        [](PipelineConfig& c) -> int& { return c.preprocessing.median_kernel; }));
    d.push_back(num("preprocessing.gaussian_sigma", NS_STAGE_PREPROCESSING, 0.1, 10, "Gaussian blur sigma",
                    [](PipelineConfig& c) -> double& { return c.preprocessing.gaussian_sigma; }));
    d.push_back(integer("preprocessing.bilateral_diameter", NS_STAGE_PREPROCESSING, 3, 25,
                        "Bilateral filter diameter",
                        [](PipelineConfig& c) -> int& { return c.preprocessing.bilateral_diameter; }));
    d.push_back(enumeration<BinarizationMethod>(
        "preprocessing.binarization", NS_STAGE_PREPROCESSING,
        {"otsu", "adaptive-mean", "adaptive-gaussian", "sauvola"}, "Binarisation method",
        [](PipelineConfig& c) -> BinarizationMethod& { return c.preprocessing.binarization; }));
    d.push_back(integer("preprocessing.window_size", NS_STAGE_PREPROCESSING, 0, 501,
                        "Local window for adaptive/Sauvola (odd, 0 = automatic)",
                        [](PipelineConfig& c) -> int& { return c.preprocessing.window_size; }));
    d.push_back(num("preprocessing.adaptive_c", NS_STAGE_PREPROCESSING, -100, 100,
                    "Adaptive threshold offset (grey levels)",
                    [](PipelineConfig& c) -> double& { return c.preprocessing.adaptive_c; }));
    d.push_back(num("preprocessing.sauvola_k", NS_STAGE_PREPROCESSING, 0.01, 1, "Sauvola k",
                    [](PipelineConfig& c) -> double& { return c.preprocessing.sauvola_k; }));
    d.push_back(num("preprocessing.sauvola_r", NS_STAGE_PREPROCESSING, 1, 255, "Sauvola dynamic range R",
                    [](PipelineConfig& c) -> double& { return c.preprocessing.sauvola_r; }));
    d.push_back(integer("preprocessing.despeckle_max_area", NS_STAGE_PREPROCESSING, 0, 1000,
                        "Remove ink specks up to this area (pixels)",
                        [](PipelineConfig& c) -> int& { return c.preprocessing.despeckle_max_area; }));
    d.push_back(integer("preprocessing.fill_holes_max_area", NS_STAGE_PREPROCESSING, 0, 1000,
                        "Fill holes up to this area (pixels)",
                        [](PipelineConfig& c) -> int& { return c.preprocessing.fill_holes_max_area; }));
    // Deskew.
    d.push_back(flag("deskew.enabled", NS_STAGE_DESKEW, "Correct skew and orientation",
                     [](PipelineConfig& c) -> bool& { return c.deskew_enabled; }));
    d.push_back(num("deskew.max_skew_deg", NS_STAGE_DESKEW, 0.5, 45, "Largest skew searched (degrees)",
                    [](PipelineConfig& c) -> double& { return c.deskew.max_skew_deg; }));
    d.push_back(num("deskew.min_correction_deg", NS_STAGE_DESKEW, 0, 5, "Smaller skews are not corrected (degrees)",
                    [](PipelineConfig& c) -> double& { return c.deskew.min_correction_deg; }));
    d.push_back(num("deskew.min_confidence", NS_STAGE_DESKEW, 0, 1, "Minimum confidence to correct skew",
                    [](PipelineConfig& c) -> double& { return c.deskew.min_confidence; }));
    d.push_back(flag("deskew.detect_orientation", NS_STAGE_DESKEW, "Detect 90/180/270 degree rotations",
                     [](PipelineConfig& c) -> bool& { return c.deskew.detect_orientation; }));
    d.push_back(num("deskew.upside_down_min_ratio", NS_STAGE_DESKEW, 1, 10,
                    "Evidence ratio needed to turn a page upside down",
                    [](PipelineConfig& c) -> double& { return c.deskew.upside_down_min_ratio; }));
    // Staff detection.
    d.push_back(integer("staff.min_interline", NS_STAGE_STAFF_DETECTION, 0, 500,
                        "Smallest interline in pixels (0 = automatic)",
                        [](PipelineConfig& c) -> int& { return c.staff_detection.min_interline; }));
    d.push_back(integer("staff.max_interline", NS_STAGE_STAFF_DETECTION, 0, 500,
                        "Largest interline in pixels (0 = automatic)",
                        [](PipelineConfig& c) -> int& { return c.staff_detection.max_interline; }));
    d.push_back(num("staff.min_row_fill", NS_STAGE_STAFF_DETECTION, 0.05, 1, "Minimum ink fill of a line row",
                    [](PipelineConfig& c) -> double& { return c.staff_detection.min_row_fill; }));
    d.push_back(num("staff.spacing_tolerance", NS_STAGE_STAFF_DETECTION, 0.01, 1,
                    "Tolerated deviation of line spacing (fraction)",
                    [](PipelineConfig& c) -> double& { return c.staff_detection.spacing_tolerance; }));
    d.push_back(num("staff.min_staff_length_interlines", NS_STAGE_STAFF_DETECTION, 0.5, 200,
                    "Shortest staff (interlines)",
                    [](PipelineConfig& c) -> double& { return c.staff_detection.min_staff_length_interlines; }));
    d.push_back(num("staff.min_confidence", NS_STAGE_STAFF_DETECTION, 0, 1, "Minimum staff confidence",
                    [](PipelineConfig& c) -> double& { return c.staff_detection.min_confidence; }));
    // Staff removal.
    d.push_back(flag("staff_removal.enabled", NS_STAGE_STAFF_REMOVAL, "Remove staff lines",
                     [](PipelineConfig& c) -> bool& { return c.staff_removal.enabled; }));
    d.push_back(num("staff_removal.band_tolerance", NS_STAGE_STAFF_REMOVAL, 0, 10,
                    "Vertical tolerance around a line (pixels)",
                    [](PipelineConfig& c) -> double& { return c.staff_removal.band_tolerance; }));
    d.push_back(flag("staff_removal.reconstruct_crossings", NS_STAGE_STAFF_REMOVAL,
                     "Keep line pixels where symbols cross the line",
                     [](PipelineConfig& c) -> bool& { return c.staff_removal.reconstruct_crossings; }));
    d.push_back(flag("staff_removal.remove_residues", NS_STAGE_STAFF_REMOVAL, "Remove small line residues",
                     [](PipelineConfig& c) -> bool& { return c.staff_removal.remove_residues; }));
    // Symbol recognition: the engine's registry.
    for (const std::string& name : recognitionParameterNames()) {
      Def r{name, recognitionStage(name), recognitionParameterIsFlag(name) ? "bool" : "number", 0, 0, {},
            "Symbol recognition parameter (interline units where applicable)", nullptr, nullptr};
      r.get = [name](const PipelineConfig& c) {
        auto v = getRecognitionParameter(c.recognition, name);
        return v ? number(*v) : std::string();
      };
      r.set = [name, isFlag = r.type == "bool"](PipelineConfig& c, const std::string& v) -> Status {
        double x = 0;
        if (isFlag && (v == "true" || v == "false")) x = v == "true" ? 1 : 0;
        else if (!parseNumber(v, x)) return bad(name, "'" + v + "' is not a number");
        return setRecognitionParameter(c.recognition, name, x);
      };
      d.push_back(std::move(r));
    }
    d.push_back(integer("ledger.max_ledger_count", NS_STAGE_LEDGER_LINES, 1, 12,
                        "Ledger lines searched on each side of a staff",
                        [](PipelineConfig& c) -> int& { return c.recognition.ledger.max_ledger_count; }));
    d.push_back(num("pitch.ambiguous_residual", NS_STAGE_PITCH, 0.05, 0.5,
                    "Distance from a staff position (in positions) beyond which the neighbouring pitch is kept "
                    "as an alternative",
                    [](PipelineConfig& c) -> double& { return c.pitch.ambiguous_residual; }));
    d.push_back(num("pitch.simultaneous_overlap", NS_STAGE_PITCH, 0.05, 1.0,
                    "Horizontal overlap of two noteheads (fraction of the narrower) making them simultaneous "
                    "for accidental ordering",
                    [](PipelineConfig& c) -> double& { return c.pitch.simultaneous_overlap; }));
    d.push_back(num("duration.simultaneous_overlap", NS_STAGE_DURATION, 0.05, 1.0,
                    "Horizontal overlap of two events (fraction of the narrower) making a measure non-sequential "
                    "(no rhythm total)",
                    [](PipelineConfig& c) -> double& { return c.duration.simultaneous_overlap; }));
    d.push_back(num("duration.beam_level_tolerance", NS_STAGE_DURATION, 0.1, 1.5,
                    "Beams closer than this at a stem (interlines) count as one rhythmic level",
                    [](PipelineConfig& c) -> double& { return c.duration.beam_level_tolerance; }));
    return d;
  }();
  return defs;
}

}  // namespace

std::vector<ParameterInfo> describeParameters(const PipelineConfig& config) {
  static const PipelineConfig defaults;
  std::vector<ParameterInfo> out;
  for (const Def& d : definitions()) {
    ParameterInfo p;
    p.name = d.name;
    p.stage = d.stage;
    p.type = d.type;
    p.value = d.get(config);
    p.default_value = d.get(defaults);
    p.min = d.min;
    p.max = d.max;
    p.options = d.options;
    p.description = d.description;
    out.push_back(std::move(p));
  }
  return out;
}

Result<int> setParameter(PipelineConfig& config, const std::string& name, const std::string& value) {
  for (const Def& d : definitions()) {
    if (d.name != name) continue;
    PipelineConfig candidate = config;
    if (auto st = d.set(candidate, value); !st) return st.error();
    if (auto st = candidate.validate(); !st) return st.error();
    config = std::move(candidate);
    return d.stage;
  }
  return makeError(ErrorCode::kInvalidArgument, "unknown parameter '" + name + "'");
}

}  // namespace navasync::capi
