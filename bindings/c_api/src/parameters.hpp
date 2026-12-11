#pragma once

// Every engine parameter the C ABI exposes, by dotted name, with the stage it
// belongs to. Only fields that exist in PipelineConfig are listed; the
// recognition parameters come from the engine's own registry.

#include <string>
#include <vector>

#include "navasync/common/result.hpp"
#include "navasync/pipeline/omr_pipeline.hpp"

namespace navasync::capi {

struct ParameterInfo {
  std::string name;
  int stage = 0;             // NS_STAGE_*
  std::string type;          // "number", "integer", "bool", "enum"
  std::string value;         // current value as text
  std::string default_value;
  double min = 0.0, max = 0.0;  // number/integer ranges (min == max: unbounded)
  std::vector<std::string> options;  // enum options
  std::string description;
};

/// All parameters with their current values in `config`.
std::vector<ParameterInfo> describeParameters(const PipelineConfig& config);

/// Set a parameter from text; returns the stage it affects.
Result<int> setParameter(PipelineConfig& config, const std::string& name, const std::string& value);

}  // namespace navasync::capi
