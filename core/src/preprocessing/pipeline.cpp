#include "navasync/preprocessing/pipeline.hpp"

#include <opencv2/core.hpp>

#include "navasync/common/logging.hpp"

namespace navasync {

ImagePipeline& ImagePipeline::addStage(std::string name, StageFn fn) {
  stages_.push_back({std::move(name), std::move(fn)});
  return *this;
}

std::vector<std::string> ImagePipeline::stageNames() const {
  std::vector<std::string> names;
  names.reserve(stages_.size());
  for (const auto& s : stages_) names.push_back(s.name);
  return names;
}

Result<std::vector<PipelineStageOutput>> ImagePipeline::run(const cv::Mat& input) const {
  std::vector<PipelineStageOutput> outputs;
  outputs.reserve(stages_.size());
  const cv::Mat* current = &input;
  for (const auto& stage : stages_) {
    Result<cv::Mat> out = makeError(ErrorCode::kInternal, "stage did not run");
    try {
      out = stage.fn(*current);
    } catch (const cv::Exception& e) {
      out = makeError(ErrorCode::kProcessingFailed, e.what());
    } catch (const std::exception& e) {
      out = makeError(ErrorCode::kInternal, e.what());
    }
    if (!out) {
      Error err = out.error();
      err.message = "stage '" + stage.name + "': " + err.message;
      return err;
    }
    NAVASYNC_LOG(kTrace, "pipeline", "stage '" << stage.name << "' done");
    outputs.push_back({stage.name, std::move(out).value()});
    current = &outputs.back().image;
  }
  return outputs;
}

}  // namespace navasync
