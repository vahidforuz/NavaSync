#pragma once

// Helpers for symbol recognition tests: run the phase-1 pipeline on a
// labelled synthetic page and compare recognised symbols with ground truth.

#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "labeled_score.hpp"
#include "navasync/pipeline/omr_pipeline.hpp"
#include "symbol_metrics.hpp"

namespace navasync::test {

/// Phase-1 pipeline (recognition disabled) on an image.
inline PageResult runPhase1(const cv::Mat& image, PipelineConfig config = {}) {
  config.recognition.enabled = false;
  Page page;
  page.image = image;
  page.metadata.pixel_width = image.cols;
  page.metadata.pixel_height = image.rows;
  auto r = OmrPipeline(config).processPage(page);
  if (!r) {
    ADD_FAILURE() << r.error().describe();
    return {};
  }
  return std::move(r).value();
}

/// Ground-truth symbols of one kind as LabeledBox (label = subtype, ref = id).
inline std::vector<LabeledBox> truthOf(const LabeledScore& s, GtKind kind) {
  std::vector<LabeledBox> out;
  for (const auto* g : s.of(kind)) out.push_back({g->box, g->center, g->subtype, g->id});
  return out;
}

/// Recognised symbols of one type as LabeledBox (label = subtype, ref = index
/// in the graph's symbol list).
inline std::vector<LabeledBox> detectedOf(const SymbolGraph& g, SymbolType type) {
  std::vector<LabeledBox> out;
  const auto& all = g.symbols();
  for (std::size_t i = 0; i < all.size(); ++i) {
    if (all[i].type == type) out.push_back({all[i].bounds, all[i].center, all[i].subtype, static_cast<int>(i)});
  }
  return out;
}

/// A page of the given geometry with no content (callers add symbols).
inline LabeledScoreOptions pageOptions(int spacing = 20, int staves = 3, int style = 0) {
  LabeledScoreOptions o;
  o.spacing = spacing;
  o.thickness = std::max(1, spacing / 10);
  o.staves = staves;
  o.style = style;
  o.width = spacing * 70;
  o.first_staff_top = spacing * 8;
  o.height = o.first_staff_top + staves * 11 * spacing + 6 * spacing;
  o.margin_left = spacing * 4;
  o.margin_right = spacing * 4;
  return o;
}

/// Random page options with sizes scaled to the interline.
inline RandomPageOptions randomPage(std::uint32_t seed, int spacing = 20, int style = 0, int staves = 5) {
  RandomPageOptions o;
  o.page = pageOptions(spacing, staves, style);
  o.page.width = spacing * 80;
  o.page.seed = seed;
  o.c_clefs = true;
  return o;
}

inline std::string describe(const DetectionScore& s) {
  return "tp=" + std::to_string(s.tp) + " fp=" + std::to_string(s.fp) + " fn=" + std::to_string(s.fn) +
         " P=" + std::to_string(s.precision()) + " R=" + std::to_string(s.recall()) +
         " acc=" + std::to_string(s.accuracy());
}

}  // namespace navasync::test
