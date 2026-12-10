#include "raster_normalize.hpp"

#include <vector>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

namespace navasync::detail {

namespace {

cv::Mat to8Bit(const cv::Mat& src) {
  cv::Mat out;
  switch (src.depth()) {
    case CV_8U: return src;
    case CV_16U: src.convertTo(out, CV_8U, 1.0 / 257.0); return out;
    case CV_32F:
    case CV_64F: src.convertTo(out, CV_8U, 255.0); return out;
    default: {
      // Signed/unusual depths: stretch the observed range per channel set.
      cv::Mat flat = src.reshape(1);
      double lo = 0, hi = 0;
      cv::minMaxLoc(flat, &lo, &hi);
      const double scale = hi > lo ? 255.0 / (hi - lo) : 1.0;
      src.convertTo(out, CV_8U, scale, -lo * scale);
      return out;
    }
  }
}

/// Composite colour (or grey) + alpha onto a white background.
cv::Mat compositeOnWhite(const cv::Mat& color, const cv::Mat& alpha) {
  cv::Mat colorF, alphaF;
  color.convertTo(colorF, CV_32F);
  alpha.convertTo(alphaF, CV_32F, 1.0 / 255.0);
  if (colorF.channels() == 3) cv::cvtColor(alphaF, alphaF, cv::COLOR_GRAY2BGR);
  cv::Mat ones(alphaF.size(), alphaF.type(), cv::Scalar::all(1.0));
  cv::Mat white(colorF.size(), colorF.type(), cv::Scalar::all(255.0));
  cv::Mat outF = colorF.mul(alphaF) + white.mul(ones - alphaF);
  cv::Mat out;
  outF.convertTo(out, CV_8U);
  return out;
}

}  // namespace

Result<cv::Mat> normalizeRaster(const cv::Mat& src) {
  if (src.empty()) return makeError(ErrorCode::kInvalidArgument, "empty raster");
  try {
    cv::Mat m8 = to8Bit(src);
    std::vector<cv::Mat> ch;
    switch (m8.channels()) {
      case 1: return m8.clone();
      case 3: return m8.clone();
      case 2:  // grey + alpha
        cv::split(m8, ch);
        return compositeOnWhite(ch[0], ch[1]);
      case 4: {  // BGRA
        cv::split(m8, ch);
        cv::Mat bgr;
        cv::merge(std::vector<cv::Mat>{ch[0], ch[1], ch[2]}, bgr);
        return compositeOnWhite(bgr, ch[3]);
      }
      default:
        return makeError(ErrorCode::kUnsupportedFormat,
                         "unsupported channel count " + std::to_string(m8.channels()));
    }
  } catch (const cv::Exception& e) {
    return makeError(ErrorCode::kInternal, std::string("raster normalisation failed: ") + e.what());
  }
}

}  // namespace navasync::detail
