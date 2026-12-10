#include "navasync/staff/staff_removal.hpp"

#include <algorithm>
#include <cmath>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "navasync/common/logging.hpp"

namespace navasync {

Status StaffRemovalConfig::validate() const {
  auto bad = [](const std::string& m) { return Status(makeError(ErrorCode::kInvalidArgument, m)); };
  if (run_factor < 1.0) return bad("run_factor must be >= 1");
  if (run_extra < 0) return bad("run_extra must be >= 0");
  if (band_tolerance < 0) return bad("band_tolerance must be >= 0");
  if (end_extension_interlines < 0) return bad("end_extension_interlines must be >= 0");
  if (min_contact_body_interlines < 0 || min_contact_width_interlines < 0) {
    return bad("contact trimming thresholds must be >= 0");
  }
  return okStatus();
}

namespace {

struct RunRemoval {
  int x;
  int y0;
  int y1;
};

/// Vertical ink run through a staff line band in one column.
struct ColumnRun {
  bool found = false;
  int y0 = 0;
  int y1 = 0;
  [[nodiscard]] int length() const { return y1 - y0 + 1; }
};

/// A stroke leaves the line band at row `y` (direction `dy`) along an
/// 8-connected path of two pixels that belong neither to a long (protected)
/// run — stems and barlines next to the column — nor to the line runs of the
/// neighbouring columns (staircase steps of the line itself).
bool strokeLeaves(const cv::Mat& bin, int x, int y, int dy, const std::vector<ColumnRun>& runs,
                  const std::vector<unsigned char>& longRun, int xFrom) {
  const int ya = y + dy, yb = y + 2 * dy;
  if (ya < 0 || yb < 0 || ya >= bin.rows || yb >= bin.rows) return false;
  auto foreign = [&](int xx, int yy) {
    if (bin.at<unsigned char>(yy, xx) == 0) return false;
    const int i = xx - xFrom;
    if (i < 0 || i >= static_cast<int>(runs.size())) return true;
    if (longRun[static_cast<std::size_t>(i)] != 0) return false;
    const ColumnRun& r = runs[static_cast<std::size_t>(i)];
    return !(r.found && yy >= r.y0 && yy <= r.y1);
  };
  for (int xa = std::max(0, x - 1); xa <= std::min(bin.cols - 1, x + 1); ++xa) {
    if (!foreign(xa, ya)) continue;
    for (int xb = std::max(0, xa - 1); xb <= std::min(bin.cols - 1, xa + 1); ++xb) {
      if (foreign(xb, yb)) return true;
    }
  }
  return false;
}

}  // namespace

StaffRemover::StaffRemover(StaffRemovalConfig config) : config_(std::move(config)) {}

Result<StaffRemovalResult> StaffRemover::remove(const cv::Mat& binary, const StaffDetectionResult& staves) const {
  if (binary.empty()) return makeError(ErrorCode::kInvalidArgument, "staff removal: empty image");
  if (binary.type() != CV_8UC1) return makeError(ErrorCode::kInvalidArgument, "staff removal: expected CV_8UC1 binary");
  if (auto st = config_.validate(); !st) return st.error();
  if (!staves.image_size.empty() && staves.image_size != binary.size()) {
    return makeError(ErrorCode::kInvalidArgument, "staff removal: staff geometry was detected on an image of another size");
  }

  StaffRemovalResult r;
  r.staff_mask = cv::Mat::zeros(binary.size(), CV_8UC1);
  r.protected_mask = cv::Mat::zeros(binary.size(), CV_8UC1);
  if (!config_.enabled) {
    r.staff_removed = binary.clone();
    r.warnings.push_back("staff line removal disabled");
    return r;
  }
  r.performed = true;
  if (staves.staves.empty()) r.warnings.push_back("no staves to remove");

  cv::Mat band = cv::Mat::zeros(binary.size(), CV_8UC1);  // all line bands (for residues)
  std::vector<RunRemoval> removals;
  for (const Staff& staff : staves.staves) {
    const int ext = static_cast<int>(std::lround(config_.end_extension_interlines * staff.geometry.interline));
    for (const StaffLine& line : staff.lines) {
      const double t = std::max(1.0, line.thickness);
      const int maxRun = std::max(static_cast<int>(std::lround(t)) + config_.run_extra,
                                  static_cast<int>(std::lround(config_.run_factor * t)));
      const double half = t / 2.0 + config_.band_tolerance;
      const int minBody = std::max(2, static_cast<int>(std::lround(config_.min_contact_body_interlines *
                                                                   staff.geometry.interline)));
      const int minWidth = std::max(3, static_cast<int>(std::lround(config_.min_contact_width_interlines *
                                                                    staff.geometry.interline)));
      const int xFrom = std::max(0, line.left - ext);
      const int xTo = std::min(binary.cols - 1, line.right + ext);
      // Pass 1: the run through the band in every column.
      const int count = std::max(0, xTo - xFrom + 1);
      std::vector<ColumnRun> runs(static_cast<std::size_t>(count));
      std::vector<unsigned char> longRun(static_cast<std::size_t>(count), 0);
      for (int x = xFrom; x <= xTo; ++x) {
        const double yc = line.yAt(x);
        const int yLo = std::max(0, static_cast<int>(std::floor(yc - half)));
        const int yHi = std::min(binary.rows - 1, static_cast<int>(std::ceil(yc + half)));
        if (yLo > yHi) continue;
        for (int y = yLo; y <= yHi; ++y) band.at<unsigned char>(y, x) = 255;
        int best = -1;
        double bestDist = 1e300;
        for (int y = yLo; y <= yHi; ++y) {
          if (binary.at<unsigned char>(y, x) != 0 && std::abs(y - yc) < bestDist) {
            bestDist = std::abs(y - yc);
            best = y;
          }
        }
        if (best < 0) continue;  // gap in the line
        ColumnRun& run = runs[static_cast<std::size_t>(x - xFrom)];
        run.found = true;
        run.y0 = run.y1 = best;
        while (run.y0 > 0 && binary.at<unsigned char>(run.y0 - 1, x) != 0) --run.y0;
        while (run.y1 + 1 < binary.rows && binary.at<unsigned char>(run.y1 + 1, x) != 0) ++run.y1;
        longRun[static_cast<std::size_t>(x - xFrom)] = run.length() > maxRun ? 1 : 0;
      }
      // Pass 2: short runs are pure line; long runs carry a symbol.
      std::vector<unsigned char> removable(static_cast<std::size_t>(count), 0);
      std::vector<unsigned char> leavesUp(static_cast<std::size_t>(count), 0);
      std::vector<unsigned char> leavesDown(static_cast<std::size_t>(count), 0);
      // One-sided solid contact: +1 symbol above the line, -1 below, 0 none.
      std::vector<signed char> contact(static_cast<std::size_t>(count), 0);
      std::vector<std::pair<int, int>> lineRows(static_cast<std::size_t>(count), {0, -1});
      for (int i = 0; i < count; ++i) {
        const ColumnRun& run = runs[static_cast<std::size_t>(i)];
        if (!run.found) continue;
        if (longRun[static_cast<std::size_t>(i)] == 0) {
          removable[static_cast<std::size_t>(i)] = 1;
          if (config_.reconstruct_crossings) {
            leavesUp[static_cast<std::size_t>(i)] = strokeLeaves(binary, xFrom + i, run.y0, -1, runs, longRun, xFrom);
            leavesDown[static_cast<std::size_t>(i)] = strokeLeaves(binary, xFrom + i, run.y1, +1, runs, longRun, xFrom);
          }
        } else {
          const double yc = line.yAt(xFrom + i);
          const int lineTop = static_cast<int>(std::lround(yc - (t - 1) / 2.0));
          const int lineBottom = lineTop + static_cast<int>(std::lround(t)) - 1;
          const int above = lineTop - run.y0;     // symbol pixels above the line rows
          const int below = run.y1 - lineBottom;  // symbol pixels below the line rows
          const bool oneSided = (above > 0) != (below > 0);
          if (config_.trim_one_sided_contacts && oneSided && std::max(above, below) >= minBody) {
            contact[static_cast<std::size_t>(i)] = above > 0 ? 1 : -1;
            lineRows[static_cast<std::size_t>(i)] = {std::max(run.y0, lineTop), std::min(run.y1, lineBottom)};
            continue;  // decided below, once the contact width is known
          }
          // A symbol crosses the line (or a thin one touches it): keep the
          // run and record its line part as a protected intersection.
          const int p0 = std::max(run.y0, lineTop);
          const int p1 = std::min(run.y1, lineBottom);
          for (int y = p0; y <= p1; ++y) r.protected_mask.at<unsigned char>(y, xFrom + i) = 255;
        }
      }
      // Wide one-sided contacts (noteheads, rests) lose their line rows;
      // narrow ones (stem and barline ends) are protected.
      for (int i = 0; i < count;) {
        const signed char side = contact[static_cast<std::size_t>(i)];
        if (side == 0) { ++i; continue; }
        int j = i;
        while (j < count && contact[static_cast<std::size_t>(j)] == side) ++j;
        const bool wide = j - i >= minWidth;
        for (int k = i; k < j; ++k) {
          const auto [y0, y1] = lineRows[static_cast<std::size_t>(k)];
          if (wide && y0 <= y1) {
            removals.push_back({xFrom + k, y0, y1});
            ++r.trimmed_contacts;
          } else {
            for (int y = y0; y <= y1; ++y) r.protected_mask.at<unsigned char>(y, xFrom + k) = 255;
          }
        }
        i = j;
      }
      // Pass 3: a thin stroke crossing the line enters on one side and leaves
      // on the other within a few columns; keep the runs in between.
      std::vector<unsigned char> keep(static_cast<std::size_t>(count), 0);
      if (config_.reconstruct_crossings) {
        const int window = std::max(3, static_cast<int>(std::lround(2 * t + 2)));
        for (int i = 0; i < count; ++i) {
          if (!leavesUp[static_cast<std::size_t>(i)]) continue;
          for (int j = std::max(0, i - window); j <= std::min(count - 1, i + window); ++j) {
            if (!leavesDown[static_cast<std::size_t>(j)]) continue;
            bool contiguous = true;  // the crossing must not span a gap in the line
            for (int k = std::min(i, j); k <= std::max(i, j); ++k) contiguous &= removable[static_cast<std::size_t>(k)] != 0;
            if (!contiguous) continue;
            for (int k = std::min(i, j); k <= std::max(i, j); ++k) keep[static_cast<std::size_t>(k)] = 1;
          }
        }
      }
      for (int i = 0; i < count; ++i) {
        if (!removable[static_cast<std::size_t>(i)]) continue;
        if (keep[static_cast<std::size_t>(i)]) {
          ++r.reconstructed_runs;
          continue;
        }
        const ColumnRun& run = runs[static_cast<std::size_t>(i)];
        removals.push_back({xFrom + i, run.y0, run.y1});
      }
    }
  }
  for (const auto& rm : removals) {
    for (int y = rm.y0; y <= rm.y1; ++y) r.staff_mask.at<unsigned char>(y, rm.x) = 255;
  }
  cv::bitwise_and(binary, ~r.staff_mask, r.staff_removed);

  if (config_.remove_residues && !staves.staves.empty()) {
    // Components lying entirely inside line bands are line leftovers.
    cv::Mat labels, stats, centroids;
    const int n = cv::connectedComponentsWithStats(r.staff_removed, labels, stats, centroids, 8, CV_32S);
    std::vector<int> inBand(static_cast<std::size_t>(n), 0);
    for (int y = 0; y < labels.rows; ++y) {
      const int* l = labels.ptr<int>(y);
      const auto* b = band.ptr<unsigned char>(y);
      for (int x = 0; x < labels.cols; ++x) {
        if (l[x] > 0 && b[x] != 0) ++inBand[static_cast<std::size_t>(l[x])];
      }
    }
    std::vector<unsigned char> residue(static_cast<std::size_t>(n), 0);
    for (int i = 1; i < n; ++i) {
      residue[static_cast<std::size_t>(i)] = inBand[static_cast<std::size_t>(i)] == stats.at<int>(i, cv::CC_STAT_AREA);
    }
    for (int y = 0; y < labels.rows; ++y) {
      const int* l = labels.ptr<int>(y);
      auto* m = r.staff_mask.ptr<unsigned char>(y);
      auto* o = r.staff_removed.ptr<unsigned char>(y);
      for (int x = 0; x < labels.cols; ++x) {
        if (l[x] > 0 && residue[static_cast<std::size_t>(l[x])]) {
          m[x] = 255;
          o[x] = 0;
          ++r.residue_pixels;
        }
      }
    }
  }

  r.removed_pixels = static_cast<std::size_t>(cv::countNonZero(r.staff_mask));
  r.protected_pixels = static_cast<std::size_t>(cv::countNonZero(r.protected_mask));
  NAVASYNC_LOG(kInfo, "staff", "removed " << r.removed_pixels << " staff pixels (" << r.residue_pixels
                                          << " residue), protected " << r.protected_pixels << ", reconstructed "
                                          << r.reconstructed_runs << " crossings");
  return r;
}

Result<cv::Mat> drawRemovalComparison(const cv::Mat& binary, const StaffRemovalResult& result) {
  if (binary.empty() || binary.type() != CV_8UC1) {
    return makeError(ErrorCode::kInvalidArgument, "comparison: expected a CV_8UC1 binary image");
  }
  if (result.staff_removed.size() != binary.size()) {
    return makeError(ErrorCode::kInvalidArgument, "comparison: removal result does not match the image");
  }
  cv::Mat canvas(binary.size(), CV_8UC3, cv::Scalar(255, 255, 255));
  canvas.setTo(cv::Scalar(0, 0, 0), result.staff_removed);
  canvas.setTo(cv::Scalar(40, 40, 230), result.staff_mask);
  canvas.setTo(cv::Scalar(30, 170, 30), result.protected_mask);
  return canvas;
}

}  // namespace navasync
