#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

#include <opencv2/core/mat.hpp>

#include "navasync/common/result.hpp"
#include "navasync/deskewing/deskew.hpp"
#include "navasync/document/document.hpp"
#include "navasync/models/staff.hpp"
#include "navasync/preprocessing/preprocessing.hpp"
#include "navasync/staff/staff_detection.hpp"
#include "navasync/staff/staff_removal.hpp"

namespace navasync {

/// Configuration of the complete phase-1 pipeline:
/// import → preprocess → deskew → detect staves → remove staff lines.
struct PipelineConfig {
  ImportOptions import;
  PreprocessingConfig preprocessing;
  bool deskew_enabled = true;
  DeskewConfig deskew;
  StaffDetectionConfig staff_detection;
  StaffRemovalConfig staff_removal;

  [[nodiscard]] Status validate() const;
};

/// Everything produced for one page. All images are independent copies; the
/// imported page (`original`) is never modified.
struct PageResult {
  std::size_t page_index = 0;
  PageMetadata page;
  cv::Mat original;
  PreprocessingResult preprocessing;
  /// Deskew decision and the corrected binary/grey/colour images (identity
  /// transform and plain copies when deskewing is disabled).
  DeskewResult deskew;
  /// Staff geometry in deskewed-image coordinates.
  StaffDetectionResult staves;
  StaffRemovalResult removal;
  /// Warnings of every stage, prefixed with the stage name.
  std::vector<std::string> warnings;
  double elapsed_ms = 0.0;
};

class OmrPipeline {
 public:
  explicit OmrPipeline(PipelineConfig config = {});
  [[nodiscard]] const PipelineConfig& config() const noexcept { return config_; }

  /// Process one imported page.
  [[nodiscard]] Result<PageResult> processPage(const Page& page) const;

  /// Process selected pages (0-based indexes; empty = all) in order.
  [[nodiscard]] Result<std::vector<PageResult>> processDocument(const Document& document,
                                                                const std::vector<std::size_t>& pages = {}) const;

  /// open() + processDocument().
  [[nodiscard]] Result<std::vector<PageResult>> processFile(const std::filesystem::path& path,
                                                            const std::vector<std::size_t>& pages = {}) const;

 private:
  PipelineConfig config_;
};

/// JSON description of a processed page: page metadata, preprocessing and
/// deskew summary (with the coordinate transform), staff geometry (every
/// line's samples) and removal statistics.
std::string pageResultToJson(const PageResult& page, int indent = 2);

/// JSON summary of a processed document (metadata + per-page summary).
std::string documentSummaryToJson(const DocumentMetadata& metadata, const std::vector<PageResult>& pages,
                                  int indent = 2);

/// Write the artifacts of one page into `directory` (created if needed).
///
/// Always: processed.png (staff-removed binary) and staff_geometry.json.
/// With `debug`: 01_original.png, 02_grayscale.png, 03_normalized.png,
/// 04_binary.png, 05_deskewed.png, 06_deskewed_binary.png,
/// 07_staff_overlay.png, 08_staff_mask.png, 09_staff_removed.png and
/// 10_removal_comparison.png. Binary images are written as black ink on
/// white. Returns the written paths.
Result<std::vector<std::filesystem::path>> writePageArtifacts(const PageResult& page,
                                                              const std::filesystem::path& directory, bool debug);

}  // namespace navasync
