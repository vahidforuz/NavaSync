#pragma once

// Object-level detection metrics for symbol recognition (phase 2).

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

#include <opencv2/core.hpp>

namespace navasync::test {

/// One ground-truth or detected object.
struct LabeledBox {
  cv::Rect box;
  cv::Point2d center;
  std::string label;
  int ref = -1;  // caller's index (ground-truth id or detection index)
};

struct DetectionScore {
  int tp = 0;
  int fp = 0;
  int fn = 0;
  int correct_label = 0;  // matched pairs with identical labels
  double mean_iou = 0;    // over matched pairs
  std::vector<std::pair<int, int>> matches;  // (truth.ref, detection.ref)
  std::vector<int> unmatched_truth;          // truth.ref
  std::vector<int> unmatched_detections;     // detection.ref

  [[nodiscard]] double precision() const { return tp + fp > 0 ? static_cast<double>(tp) / (tp + fp) : 1.0; }
  [[nodiscard]] double recall() const { return tp + fn > 0 ? static_cast<double>(tp) / (tp + fn) : 1.0; }
  [[nodiscard]] double f1() const {
    const double p = precision(), r = recall();
    return p + r > 0 ? 2 * p * r / (p + r) : 0.0;
  }
  /// Classification accuracy over matched pairs.
  [[nodiscard]] double accuracy() const { return tp > 0 ? static_cast<double>(correct_label) / tp : 1.0; }

  DetectionScore& operator+=(const DetectionScore& o) {
    const double iouSum = mean_iou * tp + o.mean_iou * o.tp;
    tp += o.tp;
    fp += o.fp;
    fn += o.fn;
    correct_label += o.correct_label;
    mean_iou = tp > 0 ? iouSum / tp : 0.0;
    return *this;
  }
};

inline double boxIou(const cv::Rect& a, const cv::Rect& b) {
  const double inter = (a & b).area();
  const double uni = a.area() + b.area() - inter;
  return uni > 0 ? inter / uni : 0.0;
}

/// Greedy one-to-one matching by centre distance (closest pairs first). A
/// pair matches when the centres are closer than `max_center_distance` or
/// the boxes overlap with IoU ≥ `min_iou`.
inline DetectionScore matchObjects(const std::vector<LabeledBox>& truth, const std::vector<LabeledBox>& detected,
                                   double max_center_distance, double min_iou = 0.5) {
  struct Pair {
    double cost;
    std::size_t t, d;
  };
  std::vector<Pair> pairs;
  for (std::size_t i = 0; i < truth.size(); ++i) {
    for (std::size_t j = 0; j < detected.size(); ++j) {
      const double dist = cv::norm(truth[i].center - detected[j].center);
      const double ov = boxIou(truth[i].box, detected[j].box);
      if (dist <= max_center_distance || ov >= min_iou) pairs.push_back({dist - 1000.0 * (ov >= min_iou ? ov : 0), i, j});
    }
  }
  std::sort(pairs.begin(), pairs.end(), [](const Pair& a, const Pair& b) { return a.cost < b.cost; });
  std::vector<bool> usedT(truth.size()), usedD(detected.size());
  DetectionScore s;
  double iouSum = 0;
  for (const auto& p : pairs) {
    if (usedT[p.t] || usedD[p.d]) continue;
    usedT[p.t] = usedD[p.d] = true;
    ++s.tp;
    iouSum += boxIou(truth[p.t].box, detected[p.d].box);
    if (truth[p.t].label == detected[p.d].label) ++s.correct_label;
    s.matches.emplace_back(truth[p.t].ref, detected[p.d].ref);
  }
  for (std::size_t i = 0; i < truth.size(); ++i) {
    if (!usedT[i]) {
      ++s.fn;
      s.unmatched_truth.push_back(truth[i].ref);
    }
  }
  for (std::size_t j = 0; j < detected.size(); ++j) {
    if (!usedD[j]) {
      ++s.fp;
      s.unmatched_detections.push_back(detected[j].ref);
    }
  }
  s.mean_iou = s.tp > 0 ? iouSum / s.tp : 0.0;
  return s;
}

}  // namespace navasync::test
