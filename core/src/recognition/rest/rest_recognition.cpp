#include "navasync/recognition/rest/rest_recognition.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>

#include <opencv2/imgproc.hpp>

#include "navasync/common/logging.hpp"
#include "recognition/detail/shape_utils.hpp"

namespace navasync {

using detail::bell;
using detail::geometricMean;
using detail::ramp;

std::string_view toString(RestType type) noexcept {
  switch (type) {
    case RestType::kUnknown: return "unknown";
    case RestType::kWhole: return "whole";
    case RestType::kHalf: return "half";
    case RestType::kQuarter: return "quarter";
    case RestType::kEighth: return "eighth";
    case RestType::kSixteenth: return "sixteenth";
    case RestType::kThirtySecond: return "thirty_second";
  }
  return "unknown";
}

Status RestRecognitionConfig::validate() const {
  auto bad = [](const std::string& m) { return makeError(ErrorCode::kInvalidArgument, "rest recognition: " + m); };
  if (!(rect_min_width > 0 && rect_min_width < rect_max_width)) return bad("invalid rectangle width range");
  if (!(rect_min_height > 0 && rect_min_height < rect_max_height)) return bad("invalid rectangle height range");
  if (!(rect_min_fill > 0.5 && rect_min_fill <= 1)) return bad("rect_min_fill must be in (0.5, 1]");
  if (!(max_line_contact > 0 && max_line_contact < 1)) return bad("max_line_contact must be in (0, 1)");
  if (!(min_height > 0 && min_height < max_height)) return bad("invalid height range");
  if (!(min_width > 0 && min_width < max_width)) return bad("invalid width range");
  if (!(zigzag_amplitude > 0 && zigzag_amplitude < 1)) return bad("zigzag_amplitude must be in (0, 1)");
  if (!(max_staff_distance >= 0)) return bad("max_staff_distance must be >= 0");
  if (!(min_confidence >= 0 && min_confidence < 1)) return bad("min_confidence must be in [0, 1)");
  if (!(ambiguity_margin >= 0 && ambiguity_margin < 1)) return bad("ambiguity_margin must be in [0, 1)");
  return okStatus();
}

RestRecognizer::RestRecognizer(RestRecognitionConfig config) : config_(config) {}

namespace {

RestType flaggedType(int hooks) {
  switch (hooks) {
    case 1: return RestType::kEighth;
    case 2: return RestType::kSixteenth;
    case 3: return RestType::kThirtySecond;
    default: return RestType::kUnknown;
  }
}

std::string flaggedName(int hooks) {
  if (hooks >= 1 && hooks <= 3) return std::string(toString(flaggedType(hooks)));
  if (hooks == 4) return "sixty_fourth";
  if (hooks == 5) return "hundred_twenty_eighth";
  return "unknown";
}

class Recognizer {
 public:
  Recognizer(const RestRecognitionConfig& cfg, const RecognitionInput& in, const std::vector<BoundingBox>& occupied)
      : cfg_(cfg), in_(in) {
    occupied_ = cv::Mat::zeros(in.staff_removed.size(), CV_8UC1);
    for (const auto& b : occupied) occupied_(detail::clip(b, occupied_.size())).setTo(255);
  }

  RestRecognitionResult run() {
    RestRecognitionResult result;
    healed_ = in_.staff_mask.empty() ? in_.staff_removed : healStaffGaps(in_.staff_removed, in_.staff_mask);
    d_ = in_.staves.global_interline > 0 ? in_.staves.global_interline : 20.0;
    std::vector<Rest> rests;
    rectangles(result, rests);
    shapes(result, rests);
    std::sort(rests.begin(), rests.end(), [](const Rest& p, const Rest& q) {
      if (p.staff_index != q.staff_index) return p.staff_index < q.staff_index;
      return p.center.x < q.center.x;
    });
    for (std::size_t k = 0; k < rests.size(); ++k) rests[k].id = {SymbolType::kRest, static_cast<std::uint32_t>(k + 1)};
    result.rests = std::move(rests);
    if (!cfg_.keep_rejected) {
      std::erase_if(result.candidates, [](const RestCandidate& c) { return !c.accepted; });
    }
    return result;
  }

 private:
  bool mostlyOccupied(const cv::Mat& mask, const cv::Rect& box) const {
    const int area = cv::countNonZero(mask);
    return area > 0 && cv::countNonZero(mask & occupied_(box)) > 0.3 * area;
  }

  // --- whole and half rests -------------------------------------------------------

  void rectangles(RestRecognitionResult& result, std::vector<Rest>& rests) {
    // Keep only blobs ≥ 0.2 d tall and ≥ 0.5 d wide (drops ledger lines,
    // stems and thin strokes attached to a rectangle).
    const int kv = std::max(2, static_cast<int>(std::lround(0.2 * d_)));
    const int kh = std::max(3, static_cast<int>(std::lround(0.5 * d_)));
    cv::Mat opened;
    cv::morphologyEx(healed_, opened, cv::MORPH_OPEN, cv::getStructuringElement(cv::MORPH_RECT, cv::Size(1, kv)));
    cv::morphologyEx(opened, opened, cv::MORPH_OPEN, cv::getStructuringElement(cv::MORPH_RECT, cv::Size(kh, 1)));
    cv::Mat labels, stats, centroids, full, fullStats, fullCentroids;
    const int n = cv::connectedComponentsWithStats(opened, labels, stats, centroids, 8, CV_32S);
    cv::connectedComponentsWithStats(healed_, full, fullStats, fullCentroids, 8, CV_32S);
    for (int i = 1; i < n; ++i) {
      const cv::Rect box(stats.at<int>(i, cv::CC_STAT_LEFT), stats.at<int>(i, cv::CC_STAT_TOP),
                         stats.at<int>(i, cv::CC_STAT_WIDTH), stats.at<int>(i, cv::CC_STAT_HEIGHT));
      const cv::Point2d centre = detail::rectCenter(box);
      const int si = nearestStaff(in_.staves, centre, cfg_.max_staff_distance);
      if (si < 0) continue;
      const Staff& staff = in_.staves.staves[static_cast<std::size_t>(si)];
      const double d = staff.interlineAt(centre.x);
      const double w = box.width / d, h = box.height / d;
      // Only plausible sizes become candidates (heads, beams and other
      // blobs are not reported).
      if (w < 0.6 * cfg_.rect_min_width || w > 1.3 * cfg_.rect_max_width || h < 0.6 * cfg_.rect_min_height ||
          h > 1.3 * cfg_.rect_max_height) {
        continue;
      }
      const cv::Mat mask = labels(box) == i;
      if (mostlyOccupied(mask, box)) continue;
      // The rectangle must be (nearly) its whole component: bars cut out of
      // digits, naturals or letters by the opening are not rests. A ledger
      // line may extend it sideways.
      {
        cv::Point seed(-1, -1);
        for (int y = 0; y < mask.rows && seed.x < 0; ++y) {
          for (int x = 0; x < mask.cols; ++x) {
            if (mask.at<unsigned char>(y, x)) {
              seed = {box.x + x, box.y + y};
              break;
            }
          }
        }
        const int wl = full.at<int>(seed);
        const int wh = fullStats.at<int>(wl, cv::CC_STAT_HEIGHT), ww = fullStats.at<int>(wl, cv::CC_STAT_WIDTH);
        if (wh > box.height + std::max(2.0, 0.25 * d) || ww > box.width + 1.2 * d) continue;
      }
      RestCandidate c;
      c.rectangle = true;
      c.bounds = box;
      c.staff_index = si;
      c.width = w;
      c.height = h;
      c.fill = stats.at<int>(i, cv::CC_STAT_AREA) / static_cast<double>(box.area());
      auto reject = [&](const std::string& why) {
        if (c.rejection.empty()) c.rejection = why;
      };
      if (w < cfg_.rect_min_width || w > cfg_.rect_max_width) reject("rectangle width");
      if (h < cfg_.rect_min_height || h > cfg_.rect_max_height) reject("rectangle height");
      if (c.fill < cfg_.rect_min_fill) reject("not a filled rectangle");

      // Distances of the upper edge to the underside of a line (whole rest
      // hangs) and of the lower edge to the top of a line (half rest sits),
      // over staff and ledger line positions.
      const double t = staff.geometry.line_thickness;
      const double yTop = box.y - 0.5, yBottom = box.br().y - 0.5;
      double bestTop = 1e9, bestBottom = 1e9;
      int stepTop = 0, stepBottom = 0;
      for (int step = -12; step <= 20; step += 2) {
        const double yl = staff.yForStep(step, centre.x);
        const double dt = std::abs(yTop - (yl + t / 2)), db = std::abs(yBottom - (yl - t / 2));
        if (dt < bestTop) {
          bestTop = dt;
          stepTop = step;
        }
        if (db < bestBottom) {
          bestBottom = db;
          stepBottom = step;
        }
      }
      c.top_contact = bestTop / d;
      c.bottom_contact = bestBottom / d;
      const double contact = std::min(c.top_contact, c.bottom_contact);
      if (contact > cfg_.max_line_contact) reject("not touching a line");
      const bool whole = c.top_contact <= c.bottom_contact;
      const double margin = std::abs(c.top_contact - c.bottom_contact);
      c.score = geometricMean({std::max(1e-3, ramp(c.fill, cfg_.rect_min_fill - 0.05, 0.95)),
                               bell(w, 1.2, 0.35), bell(h, 0.5, 0.15),
                               std::max(1e-3, 1.0 - ramp(contact, 0.08, cfg_.max_line_contact)),
                               0.5 + 0.5 * ramp(margin, 0.05, 0.3)});
      if (c.rejection.empty() && c.score < cfg_.min_confidence) reject("low confidence");
      c.accepted = c.rejection.empty();
      if (c.accepted) {
        Rest r;
        r.page_index = in_.page_index;
        r.staff_index = si;
        r.bounds = box;
        r.center = centre;
        r.type = whole ? RestType::kWhole : RestType::kHalf;
        r.line_step = whole ? stepTop : stepBottom;
        r.staff_step = staff.stepAt(centre.y, centre.x);
        r.confidence = clampConfidence(c.score);
        if (margin < cfg_.ambiguity_margin) r.status = RecognitionStatus::kAmbiguous;
        r.alternatives.push_back({whole ? "half" : "whole", clampConfidence(c.score * (1.0 - ramp(margin, 0.0, 0.3)))});
        rests.push_back(r);
      }
      result.candidates.push_back(std::move(c));
    }
  }

  // --- quarter and flagged rests --------------------------------------------------

  void shapes(RestRecognitionResult& result, std::vector<Rest>& rests) {
    cv::Mat labels, stats, centroids;
    const int n = cv::connectedComponentsWithStats(healed_, labels, stats, centroids, 8, CV_32S);
    for (int i = 1; i < n; ++i) {
      const cv::Rect box(stats.at<int>(i, cv::CC_STAT_LEFT), stats.at<int>(i, cv::CC_STAT_TOP),
                         stats.at<int>(i, cv::CC_STAT_WIDTH), stats.at<int>(i, cv::CC_STAT_HEIGHT));
      const cv::Point2d centre = detail::rectCenter(box);
      const int si = nearestStaff(in_.staves, centre, 1.5);
      if (si < 0) continue;
      const Staff& staff = in_.staves.staves[static_cast<std::size_t>(si)];
      const double d = staff.interlineAt(centre.x);
      const double w = box.width / d, h = box.height / d;
      if (h < cfg_.min_height || h > cfg_.max_height || w < cfg_.min_width || w > cfg_.max_width) continue;
      const cv::Mat mask = labels(box) == i;
      if (mostlyOccupied(mask, box)) continue;
      bool overlapsRest = false;
      for (const auto& r : rests) overlapsRest = overlapsRest || (r.bounds & box).area() > 0;
      if (overlapsRest) continue;
      RestCandidate c;
      c.bounds = box;
      c.staff_index = si;
      c.width = w;
      c.height = h;
      c.fill = stats.at<int>(i, cv::CC_STAT_AREA) / static_cast<double>(box.area());
      std::optional<Rest> r = classifyShape(mask, box, staff, d, c);
      if (r) rests.push_back(std::move(*r));
      result.candidates.push_back(std::move(c));
    }
  }

  std::optional<Rest> classifyShape(const cv::Mat& mask, const cv::Rect& box, const Staff& staff, double d,
                                    RestCandidate& c) const {
    // Row profiles.
    std::vector<double> left(mask.rows, -1), right(mask.rows, -1), centre(mask.rows, -1);
    int split = 0;
    for (int y = 0; y < mask.rows; ++y) {
      const auto* row = mask.ptr<unsigned char>(y);
      int l = -1, r = -1, runs = 0;
      for (int x = 0; x < mask.cols; ++x) {
        if (!row[x]) continue;
        if (x == 0 || !row[x - 1]) ++runs;
        if (l < 0) l = x;
        r = x;
      }
      split += runs >= 2 ? 1 : 0;
      left[y] = l;
      right[y] = r;
      centre[y] = l < 0 ? -1 : (l + r) / 2.0;
    }
    c.split_rows = mask.rows ? split / static_cast<double>(mask.rows) : 0.0;
    // Zigzag: reversals of the centre line by at least the amplitude
    // (hysteresis), counted from top to bottom.
    {
      const double amp = cfg_.zigzag_amplitude * d;
      int dir = 0;
      double ext = 0, lo = 1e9, hi = -1e9;
      for (int y = 0; y < mask.rows; ++y) {
        const double v = centre[y];
        if (v < 0) continue;
        if (dir == 0) {
          lo = std::min(lo, v);
          hi = std::max(hi, v);
          if (v - lo >= amp) dir = 1, ext = v;
          else if (hi - v >= amp) dir = -1, ext = v;
        } else if (dir > 0) {
          if (v > ext) ext = v;
          else if (ext - v >= amp) ++c.turns, dir = -1, ext = v;
        } else {
          if (v < ext) ext = v;
          else if (v - ext >= amp) ++c.turns, dir = 1, ext = v;
        }
      }
    }
    // Spine: straight right edge, leaning left downwards.
    {
      double sy = 0, sx = 0, syy = 0, sxy = 0;
      int k = 0;
      for (int y = 0; y < mask.rows; ++y) {
        if (right[y] < 0) continue;
        sy += y;
        sx += right[y];
        syy += static_cast<double>(y) * y;
        sxy += right[y] * y;
        ++k;
      }
      const double den = k * syy - sy * sy;
      const double b = den != 0 ? (k * sxy - sx * sy) / den : 0.0;
      const double a = k ? (sx - b * sy) / k : 0.0;
      double err = 0;
      for (int y = 0; y < mask.rows; ++y) {
        if (right[y] >= 0) err += (right[y] - (a + b * y)) * (right[y] - (a + b * y));
      }
      c.spine_slope = b;
      c.spine_rms = k ? std::sqrt(err / k) / d : 1.0;
      // Hooks: runs of rows with ink clearly left of the spine.
      const double off = 0.35 * d;
      int run = 0, gap = 0;
      const int minRun = std::max(2, static_cast<int>(std::lround(0.15 * d)));
      const int maxGap = std::max(1, static_cast<int>(std::lround(0.1 * d)));
      bool counted = false;
      for (int y = 0; y < mask.rows; ++y) {
        const bool ink = left[y] >= 0 && left[y] < a + b * y - off;
        if (ink) {
          ++run;
          gap = 0;
          if (run >= minRun && !counted) {
            ++c.hooks;
            counted = true;
          }
        } else if (++gap > maxGap) {
          run = 0;
          counted = false;
        }
      }
      c.hooks_from_height = std::clamp(static_cast<int>(std::lround(c.height - 1.3)), 1, 5);
    }

    // Holes: rests are open strokes (sharps, naturals, digits are not).
    {
      std::vector<std::vector<cv::Point>> contours;
      std::vector<cv::Vec4i> hierarchy;
      cv::Mat padded;
      cv::copyMakeBorder(mask, padded, 1, 1, 1, 1, cv::BORDER_CONSTANT, 0);
      cv::findContours(padded, contours, hierarchy, cv::RETR_CCOMP, cv::CHAIN_APPROX_NONE);
      for (std::size_t k = 0; k < contours.size(); ++k) {
        if (hierarchy[k][3] >= 0 && cv::contourArea(contours[k]) >= 0.03 * d * d) ++c.holes;
      }
    }
    auto reject = [&](const std::string& why) {
      if (c.rejection.empty()) c.rejection = why;
    };
    // Holes exclude quarter rests (sharps, naturals); the small hooks of
    // flagged rests may close into holes at low resolution.
    // Two strokes side by side over most rows: sharps, naturals.
    const double quarter = (c.holes > 0 ? 0.0 : 1.0) * (1.0 - ramp(c.split_rows, 0.35, 0.55)) * geometricMean({std::max(1e-3, ramp(c.turns, 1.5, 3.0)), bell(c.height, 3.0, 0.8),
                                          bell(c.width, 0.8, 0.35), std::max(0.03, ramp(c.spine_rms, 0.08, 0.2))});
    const bool straight = c.spine_rms < 0.12;
    // The spine leans left downwards (≈ 1/4); a vertical stroke with a flag
    // is a note stem.
    const double flagged =
        std::sqrt(bell(c.spine_slope, -0.25, 0.1)) *
        geometricMean({std::max(1e-3, 1.0 - ramp(c.spine_rms, 0.06, 0.15)),
                       c.hooks >= 1 ? 1.0 : 0.15, c.hooks == c.hooks_from_height ? 1.0 : 0.7,
                       std::max(0.2, 1.0 - ramp(c.turns, 1.5, 3.0))});
    c.score = std::max(quarter, flagged);
    if (c.score < cfg_.min_confidence) {
      reject("not a rest shape");
      return std::nullopt;
    }
    Rest r;
    r.page_index = in_.page_index;
    r.staff_index = c.staff_index;
    r.bounds = box;
    r.center = detail::rectCenter(box);
    r.staff_step = staff.stepAt(r.center.y, r.center.x);
    r.confidence = clampConfidence(c.score);
    if (quarter >= flagged) {
      r.type = RestType::kQuarter;
      if (quarter - flagged < cfg_.ambiguity_margin) r.status = RecognitionStatus::kAmbiguous;
      if (flagged > 0.1) r.alternatives.push_back({flaggedName(std::max(1, c.hooks)), clampConfidence(flagged)});
    } else {
      if (!straight) reject("curved spine");
      if (c.hooks == 0) reject("no hook");
      if (!c.rejection.empty()) return std::nullopt;
      r.hooks = c.hooks;
      r.type = flaggedType(c.hooks);
      if (r.type == RestType::kUnknown) {
        r.status = RecognitionStatus::kUnresolved;  // 64th and shorter: not supported
        r.alternatives.push_back({flaggedName(c.hooks), clampConfidence(flagged)});
      } else if (c.hooks != c.hooks_from_height) {
        r.status = RecognitionStatus::kAmbiguous;
        r.alternatives.push_back({flaggedName(c.hooks_from_height), clampConfidence(0.7 * flagged)});
      } else if (flagged - quarter < cfg_.ambiguity_margin) {
        r.status = RecognitionStatus::kAmbiguous;
      }
      if (quarter > 0.1) r.alternatives.push_back({"quarter", clampConfidence(quarter)});
    }
    c.accepted = true;
    return r;
  }

  const RestRecognitionConfig& cfg_;
  const RecognitionInput& in_;
  cv::Mat occupied_, healed_;
  double d_ = 20.0;
};

}  // namespace

Result<RestRecognitionResult> RestRecognizer::recognize(const RecognitionInput& input,
                                                        const std::vector<BoundingBox>& occupied) const {
  if (auto st = config_.validate(); !st) return st.error();
  if (auto st = input.validate(); !st) return st.error();
  const auto start = std::chrono::steady_clock::now();
  RestRecognitionResult result;
  if (input.staves.staves.empty()) {
    result.warnings.push_back("no staves: rest recognition skipped");
    return result;
  }
  try {
    result = Recognizer(config_, input, occupied).run();
  } catch (const cv::Exception& e) {
    return makeError(ErrorCode::kProcessingFailed, std::string("rest recognition failed: ") + e.what());
  }
  result.elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  NAVASYNC_LOG(kDebug, "rest", result.rests.size() << " rests, " << result.candidates.size() << " candidates");
  return result;
}

}  // namespace navasync
