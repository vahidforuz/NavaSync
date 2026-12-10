#pragma once

#include <functional>
#include <string>
#include <vector>

#include <opencv2/core/mat.hpp>

#include "navasync/common/result.hpp"

namespace navasync {

/// Output of one pipeline stage.
struct PipelineStageOutput {
  std::string name;
  cv::Mat image;
};

/// A linear sequence of named image transformations. Each stage receives the
/// previous stage's output by const reference and must return a new image;
/// the pipeline stops at the first failing stage.
class ImagePipeline {
 public:
  using StageFn = std::function<Result<cv::Mat>(const cv::Mat&)>;

  ImagePipeline& addStage(std::string name, StageFn fn);
  [[nodiscard]] std::size_t size() const noexcept { return stages_.size(); }
  [[nodiscard]] std::vector<std::string> stageNames() const;

  /// Run all stages. On success returns one output per stage, in order. On
  /// failure the error message is prefixed with the failing stage's name.
  [[nodiscard]] Result<std::vector<PipelineStageOutput>> run(const cv::Mat& input) const;

 private:
  struct Stage {
    std::string name;
    StageFn fn;
  };
  std::vector<Stage> stages_;
};

}  // namespace navasync
