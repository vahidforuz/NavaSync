#include "navasync/deskewing/deskew.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <sstream>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include "binary_ops.hpp"
#include "navasync/common/logging.hpp"

namespace navasync {

namespace {

constexpr double kDegToRad = 3.14159265358979323846 / 180.0;
/// Binary images are re-thresholded at this level after linear
/// interpolation (50 %: no systematic thickening).
constexpr double kBinaryRethreshold = 128.0;

Status requireBinary(const cv::Mat& m, const char* what) {
  if (m.empty()) return makeError(ErrorCode::kInvalidArgument, std::string(what) + ": empty image");
  if (m.type() != CV_8UC1) {
    return makeError(ErrorCode::kInvalidArgument, std::string(what) + ": expected a CV_8UC1 binary image");
  }
  return okStatus();
}

/// Pixels that belong to horizontal ink runs of at least `min_run` pixels,
/// deterministically subsampled to at most `max_points`.
std::vector<cv::Point> collectRunPoints(const cv::Mat& bin, int min_run, int max_points) {
  auto forEachRunPixel = [&](auto&& fn) {
    for (int y = 0; y < bin.rows; ++y) {
      const auto* row = bin.ptr<unsigned char>(y);
      int x = 0;
      while (x < bin.cols) {
        if (row[x] == 0) { ++x; continue; }
        const int start = x;
        while (x < bin.cols && row[x] != 0) ++x;
        if (x - start >= min_run) {
          for (int i = start; i < x; ++i) fn(i, y);
        }
      }
    }
  };
  std::size_t total = 0;
  forEachRunPixel([&](int, int) { ++total; });
  const std::size_t stride = std::max<std::size_t>(1, (total + static_cast<std::size_t>(max_points) - 1) /
                                                          static_cast<std::size_t>(max_points));
  std::vector<cv::Point> pts;
  pts.reserve(total / stride + 1);
  std::size_t k = 0;
  forEachRunPixel([&](int x, int y) {
    if (k++ % stride == 0) pts.emplace_back(x, y);
  });
  return pts;
}

/// Sum of squared bin counts of the projection perpendicular to angle `deg`
/// (rows of the image rotated by -deg). Also returns the normalised
/// peakiness (1 for uniformly spread points).
double projectionScore(const std::vector<cv::Point>& pts, double deg, cv::Size size, std::vector<int>& bins,
                       double* peakiness) {
  const double c = std::cos(deg * kDegToRad);
  const double s = std::sin(deg * kDegToRad);
  const double offset = s < 0 ? -(size.width - 1) * s : 0.0;
  const auto nbins = static_cast<std::size_t>(std::ceil(size.height * c + size.width * std::abs(s))) + 3;
  bins.assign(nbins, 0);
  int lo = static_cast<int>(nbins), hi = -1;
  for (const auto& p : pts) {
    const int k = static_cast<int>(std::lround(p.y * c + p.x * s + offset));
    ++bins[static_cast<std::size_t>(k)];
    lo = std::min(lo, k);
    hi = std::max(hi, k);
  }
  double sum = 0;
  for (int b : bins) sum += static_cast<double>(b) * b;
  if (peakiness != nullptr) {
    const double n = static_cast<double>(pts.size());
    *peakiness = n > 0 ? sum * (hi - lo + 1) / (n * n) : 0.0;
  }
  return sum;
}

struct UpsideDownEvidence {
  bool has_staff_structure = false;
  double left_right_ratio = 1.0;
};

/// Clefs, key and time signatures make the left end of staves denser than
/// the right end. Measured on an upright-candidate, deskewed binary image.
UpsideDownEvidence upsideDownEvidence(const cv::Mat& binary) {
  UpsideDownEvidence ev;
  cv::Mat small = binary;
  const double scale = std::min(1.0, 1200.0 / std::max(binary.cols, binary.rows));
  if (scale < 1.0) {
    cv::resize(binary, small, cv::Size(), scale, scale, cv::INTER_AREA);
    cv::threshold(small, small, 40, 255, cv::THRESH_BINARY);
  }
  const int kernel = std::max(15, small.cols / 25);
  cv::Mat lines;
  cv::morphologyEx(small, lines, cv::MORPH_OPEN, cv::getStructuringElement(cv::MORPH_RECT, {kernel, 1}));

  cv::Mat colProfile;
  cv::reduce(lines / 255, colProfile, 0, cv::REDUCE_SUM, CV_32S);
  double maxCol = 0;
  cv::minMaxLoc(colProfile, nullptr, &maxCol);
  if (maxCol < 3) return ev;
  int xl = -1, xr = -1;
  for (int x = 0; x < colProfile.cols; ++x) {
    if (colProfile.at<int>(0, x) >= 0.3 * maxCol) {
      if (xl < 0) xl = x;
      xr = x;
    }
  }
  if (xr - xl < small.cols / 5) return ev;

  // Rows that carry staff lines, widened to cover symbols around them.
  cv::Mat rowProfile;
  cv::reduce(lines(cv::Range::all(), cv::Range(xl, xr + 1)) / 255, rowProfile, 1, cv::REDUCE_SUM, CV_32S);
  std::vector<unsigned char> staffRow(static_cast<std::size_t>(small.rows), 0);
  const int margin = std::max(2, small.rows / 60);
  for (int y = 0; y < small.rows; ++y) {
    if (rowProfile.at<int>(y, 0) >= 0.3 * (xr - xl)) {
      for (int k = std::max(0, y - margin); k <= std::min(small.rows - 1, y + margin); ++k) {
        staffRow[static_cast<std::size_t>(k)] = 1;
      }
    }
  }

  cv::Mat lineFringe, symbols;
  cv::dilate(lines, lineFringe, cv::getStructuringElement(cv::MORPH_RECT, {3, 3}));
  cv::bitwise_and(small, ~lineFringe, symbols);
  const int band = std::max(3, (xr - xl) / 10);
  double left = 0, right = 0;
  for (int y = 0; y < small.rows; ++y) {
    if (!staffRow[static_cast<std::size_t>(y)]) continue;
    const auto* row = symbols.ptr<unsigned char>(y);
    for (int x = xl; x < xl + band; ++x) left += row[x] != 0;
    for (int x = xr - band + 1; x <= xr; ++x) right += row[x] != 0;
  }
  ev.has_staff_structure = true;
  ev.left_right_ratio = (left + 1.0) / (right + 1.0);
  NAVASYNC_LOG(kDebug, "deskew", "upside-down evidence: left " << left << " right " << right);
  return ev;
}

cv::Mat rotateQuarter(const cv::Mat& image, int orientation_deg) {
  cv::Mat out;
  switch (orientation_deg) {
    case 90: cv::rotate(image, out, cv::ROTATE_90_COUNTERCLOCKWISE); break;
    case 180: cv::rotate(image, out, cv::ROTATE_180); break;
    case 270: cv::rotate(image, out, cv::ROTATE_90_CLOCKWISE); break;
    default: out = image; break;
  }
  return out;
}

double clamp01(double v) { return std::clamp(v, 0.0, 1.0); }

}  // namespace

// ---------------------------------------------------------------- config

Status DeskewConfig::validate() const {
  auto bad = [](const std::string& m) { return Status(makeError(ErrorCode::kInvalidArgument, m)); };
  if (!(max_skew_deg > 0 && max_skew_deg <= 45)) return bad("max_skew_deg must be in (0, 45]");
  if (!(coarse_step_deg > 0 && coarse_step_deg <= max_skew_deg)) return bad("invalid coarse_step_deg");
  if (!(fine_step_deg > 0 && fine_step_deg <= coarse_step_deg)) return bad("invalid fine_step_deg");
  if (min_correction_deg < 0) return bad("min_correction_deg must be >= 0");
  if (min_confidence < 0 || min_confidence > 1) return bad("min_confidence must be in [0, 1]");
  if (min_run_length < 0) return bad("min_run_length must be >= 0");
  if (max_sample_points < 100) return bad("max_sample_points must be >= 100");
  if (strong_peakiness <= 1) return bad("strong_peakiness must be > 1");
  if (quarter_turn_min_ratio < 1 || upside_down_min_ratio < 1) return bad("orientation ratios must be >= 1");
  return okStatus();
}

// ---------------------------------------------------------------- skew

Result<SkewEstimate> estimateSkew(const cv::Mat& binary, const DeskewConfig& config) {
  if (auto st = requireBinary(binary, "skew"); !st) return st.error();
  if (auto st = config.validate(); !st) return st.error();

  const int minRun = config.min_run_length > 0 ? config.min_run_length : std::max(8, binary.cols / 150);
  const auto pts = collectRunPoints(binary, minRun, config.max_sample_points);
  SkewEstimate est;
  est.evidence_points = pts.size();
  if (pts.size() < 50) return est;  // no line evidence: angle 0, confidence 0

  std::vector<int> bins;
  const int steps = static_cast<int>(std::lround(config.max_skew_deg / config.coarse_step_deg));
  double bestScore = -1, bestAngle = 0;
  std::vector<double> scores;
  for (int i = -steps; i <= steps; ++i) {
    const double a = i * config.coarse_step_deg;
    const double s = projectionScore(pts, a, binary.size(), bins, nullptr);
    est.profile.emplace_back(a, s);
    scores.push_back(s);
    if (s > bestScore) { bestScore = s; bestAngle = a; }
  }
  // Fine search around the coarse maximum.
  const int fine = static_cast<int>(std::lround(config.coarse_step_deg / config.fine_step_deg));
  double refined = bestAngle;
  for (int i = -fine; i <= fine; ++i) {
    const double a = bestAngle + i * config.fine_step_deg;
    if (std::abs(a) > config.max_skew_deg + 1e-9) continue;
    const double s = projectionScore(pts, a, binary.size(), bins, nullptr);
    if (s > bestScore) { bestScore = s; refined = a; }
  }
  double peak = 0;
  projectionScore(pts, refined, binary.size(), bins, &peak);

  std::nth_element(scores.begin(), scores.begin() + static_cast<std::ptrdiff_t>(scores.size() / 2), scores.end());
  const double median = scores[scores.size() / 2];
  const double prominence = bestScore > 0 ? clamp01(1.0 - median / bestScore) : 0.0;
  const double strength = clamp01((peak - 1.0) / (config.strong_peakiness - 1.0));
  est.angle_deg = std::abs(refined) < 1e-12 ? 0.0 : refined;
  est.peakiness = peak;
  est.confidence = prominence * strength;
  est.at_search_limit = std::abs(refined) >= config.max_skew_deg - config.coarse_step_deg;
  return est;
}

// ---------------------------------------------------------------- transform

CoordinateTransform Deskewer::correctionTransform(cv::Size source, int orientation_deg, double skew_deg) {
  const double W = source.width, H = source.height;
  cv::Matx23d q(1, 0, 0, 0, 1, 0);
  cv::Size qs = source;
  switch (((orientation_deg % 360) + 360) % 360) {
    case 90: q = {0, 1, 0, -1, 0, W - 1}; qs = {source.height, source.width}; break;   // rotate CCW
    case 180: q = {-1, 0, W - 1, 0, -1, H - 1}; break;
    case 270: q = {0, -1, H - 1, 1, 0, 0}; qs = {source.height, source.width}; break;  // rotate CW
    default: break;
  }
  CoordinateTransform t = CoordinateTransform::fromForward(q, source, qs);
  if (skew_deg == 0.0) return t;

  const cv::Point2f centre(static_cast<float>((qs.width - 1) / 2.0), static_cast<float>((qs.height - 1) / 2.0));
  const cv::Mat r = cv::getRotationMatrix2D(centre, -skew_deg, 1.0);  // undo a CCW skew
  cv::Matx23d rot(r.ptr<double>(0)[0], r.ptr<double>(0)[1], r.ptr<double>(0)[2], r.ptr<double>(1)[0],
                  r.ptr<double>(1)[1], r.ptr<double>(1)[2]);
  double minX = 1e300, minY = 1e300, maxX = -1e300, maxY = -1e300;
  for (cv::Point2d c : {cv::Point2d(0, 0), cv::Point2d(qs.width - 1, 0), cv::Point2d(0, qs.height - 1),
                        cv::Point2d(qs.width - 1, qs.height - 1)}) {
    const double x = rot(0, 0) * c.x + rot(0, 1) * c.y + rot(0, 2);
    const double y = rot(1, 0) * c.x + rot(1, 1) * c.y + rot(1, 2);
    minX = std::min(minX, x); maxX = std::max(maxX, x);
    minY = std::min(minY, y); maxY = std::max(maxY, y);
  }
  rot(0, 2) -= minX;
  rot(1, 2) -= minY;
  const cv::Size target(static_cast<int>(std::ceil(maxX - minX - 1e-9)) + 1,
                        static_cast<int>(std::ceil(maxY - minY - 1e-9)) + 1);
  return t.then(CoordinateTransform::fromForward(rot, qs, target));
}

Result<cv::Mat> Deskewer::warp(const cv::Mat& image, const CoordinateTransform& transform, bool is_binary) {
  if (image.empty()) return makeError(ErrorCode::kInvalidArgument, "warp: empty image");
  if (image.size() != transform.source_size) {
    return makeError(ErrorCode::kInvalidArgument, "warp: image size does not match the transform source size");
  }
  if (is_binary && image.type() != CV_8UC1) return makeError(ErrorCode::kInvalidArgument, "warp: binary must be CV_8UC1");
  if (transform.isIdentity()) return image.clone();

  // Exact quarter turns are applied losslessly.
  const auto& m = transform.forward;
  auto near = [](double a, double b) { return std::abs(a - b) < 1e-9; };
  const bool integral = near(m(0, 2), std::round(m(0, 2))) && near(m(1, 2), std::round(m(1, 2)));
  if (integral) {
    int quarter = -1;
    if (near(m(0, 0), -1) && near(m(1, 1), -1) && near(m(0, 1), 0) && near(m(1, 0), 0)) quarter = 180;
    if (near(m(0, 1), 1) && near(m(1, 0), -1) && near(m(0, 0), 0) && near(m(1, 1), 0)) quarter = 90;
    if (near(m(0, 1), -1) && near(m(1, 0), 1) && near(m(0, 0), 0) && near(m(1, 1), 0)) quarter = 270;
    if (quarter > 0) {
      cv::Mat out = rotateQuarter(image, quarter);
      if (out.size() == transform.target_size) return out;
    }
  }
  cv::Mat out;
  try {
    const cv::Scalar border = is_binary ? cv::Scalar::all(0) : cv::Scalar::all(255);
    if (is_binary) {
      // Nearest-neighbour sampling keeps 1-pixel lines 8-connected (bilinear
      // spreads a staircase line over four pixels and breaks it); the union
      // with the re-thresholded bilinear result restores smooth edges.
      cv::Mat nearest, linear;
      cv::warpAffine(image, nearest, cv::Mat(transform.forward), transform.target_size, cv::INTER_NEAREST,
                     cv::BORDER_CONSTANT, border);
      cv::warpAffine(image, linear, cv::Mat(transform.forward), transform.target_size, cv::INTER_LINEAR,
                     cv::BORDER_CONSTANT, border);
      cv::threshold(linear, linear, kBinaryRethreshold, 255, cv::THRESH_BINARY);
      cv::bitwise_or(nearest, linear, out);
      out = detail::bridgeSinglePixelGaps(out);
    } else {
      cv::warpAffine(image, out, cv::Mat(transform.forward), transform.target_size, cv::INTER_LINEAR,
                     cv::BORDER_CONSTANT, border);
    }
  } catch (const cv::Exception& e) {
    return makeError(ErrorCode::kProcessingFailed, std::string("warp failed: ") + e.what());
  }
  return out;
}

// ---------------------------------------------------------------- deskewer

Deskewer::Deskewer(DeskewConfig config) : config_(std::move(config)) {}

Result<DeskewResult> Deskewer::estimate(const cv::Mat& binary) const {
  if (auto st = requireBinary(binary, "deskew"); !st) return st.error();
  if (auto st = config_.validate(); !st) return st.error();

  DeskewResult r;
  r.transform = CoordinateTransform::identity(binary.size());

  auto horizontal = estimateSkew(binary, config_);
  if (!horizontal) return horizontal.error();
  SkewEstimate skew = *horizontal;
  int quarter = 0;
  double quarterConfidence = 1.0;

  if (config_.detect_orientation) {
    cv::Mat transposed;
    cv::transpose(binary, transposed);
    auto vertical = estimateSkew(transposed, config_);
    if (!vertical) return vertical.error();
    const double h = horizontal->peakiness, v = vertical->peakiness;
    const bool hStrong = horizontal->confidence >= config_.min_confidence;
    const bool vStrong = vertical->confidence >= config_.min_confidence;
    NAVASYNC_LOG(kDebug, "deskew", "line evidence: horizontal " << h << " (conf " << horizontal->confidence
                                                                 << "), vertical " << v << " (conf "
                                                                 << vertical->confidence << ")");
    if (!hStrong && !vStrong) {
      r.reliable = false;
      r.warnings.push_back("no reliable staff line structure found; orientation and skew left unchanged");
      r.skew_angle_deg = horizontal->angle_deg;
      r.skew_confidence = horizontal->confidence;
      r.orientation_confidence = 0.0;
      return r;
    }
    if (vStrong && v > config_.quarter_turn_min_ratio * h) {
      quarter = 90;
      auto rotated = estimateSkew(rotateQuarter(binary, 90), config_);
      if (!rotated) return rotated.error();
      skew = *rotated;
      quarterConfidence = clamp01(std::log(v / std::max(h, 1e-9)) / std::log(2.0 * config_.quarter_turn_min_ratio));
    } else if (!(h > config_.quarter_turn_min_ratio * v) || !hStrong) {
      quarterConfidence = clamp01(std::log(std::max(h, 1e-9) / std::max(v, 1e-9)) /
                                  std::log(2.0 * config_.quarter_turn_min_ratio));
      r.reliable = false;
      r.warnings.push_back("horizontal and vertical line evidence are similar; quarter-turn orientation uncertain");
    } else {
      quarterConfidence = clamp01(std::log(h / std::max(v, 1e-9)) / std::log(2.0 * config_.quarter_turn_min_ratio));
    }
  }

  const bool skewTrusted = skew.confidence >= config_.min_confidence;
  const bool applySkew = skewTrusted && std::abs(skew.angle_deg) >= config_.min_correction_deg;
  if (!skewTrusted) {
    r.reliable = false;
    std::ostringstream w;
    w << "skew estimate " << skew.angle_deg << " deg has low confidence (" << skew.confidence << "); not corrected";
    r.warnings.push_back(w.str());
  }
  if (skew.at_search_limit && skewTrusted) {
    r.reliable = false;
    r.warnings.push_back("skew angle is at the search limit; the page may be rotated more than max_skew_deg");
  }

  int orientation = quarter;
  double orientationConfidence = config_.detect_orientation ? quarterConfidence : 0.0;
  if (config_.detect_orientation) {
    // Up/down decision on the upright candidate with skew removed.
    const CoordinateTransform probe = correctionTransform(binary.size(), quarter, applySkew ? skew.angle_deg : 0.0);
    auto upright = warp(binary, probe, true);
    if (!upright) return upright.error();
    const auto ev = upsideDownEvidence(*upright);
    const double ratio = ev.left_right_ratio;
    const double strong = std::log(1.5 * config_.upside_down_min_ratio);
    if (ev.has_staff_structure && ratio <= 1.0 / config_.upside_down_min_ratio) {
      orientation = (quarter + 180) % 360;
      orientationConfidence = std::min(orientationConfidence, clamp01(std::log(1.0 / ratio) / strong));
    } else if (ev.has_staff_structure && ratio >= config_.upside_down_min_ratio) {
      orientationConfidence = std::min(orientationConfidence, clamp01(std::log(ratio) / strong));
    } else {
      orientationConfidence = std::min(orientationConfidence, 0.25);
      r.reliable = false;
      std::ostringstream w;
      w << "up/down orientation could not be verified (left/right symbol density ratio " << ratio
        << "); assumed " << (quarter == 0 ? "upright" : "90 degrees");
      r.warnings.push_back(w.str());
    }
    NAVASYNC_LOG(kDebug, "deskew", "left/right density ratio " << ratio);
  }

  r.orientation_deg = orientation;
  r.orientation_confidence = orientationConfidence;
  r.orientation_corrected = orientation != 0;
  r.skew_angle_deg = skew.angle_deg;
  r.skew_confidence = skew.confidence;
  r.skew_corrected = applySkew;
  r.transform = correctionTransform(binary.size(), orientation, applySkew ? skew.angle_deg : 0.0);
  for (const auto& w : r.warnings) NAVASYNC_LOG(kWarning, "deskew", w);
  NAVASYNC_LOG(kInfo, "deskew", "orientation " << orientation << " deg, skew " << skew.angle_deg << " deg (confidence "
                                               << skew.confidence << ")" << (applySkew ? ", corrected" : ""));
  return r;
}

Result<DeskewResult> Deskewer::run(const cv::Mat& binary, const cv::Mat& gray, const cv::Mat& color) const {
  if (!gray.empty() && gray.size() != binary.size()) {
    return makeError(ErrorCode::kInvalidArgument, "deskew: gray image size differs from binary image size");
  }
  if (!color.empty() && color.size() != binary.size()) {
    return makeError(ErrorCode::kInvalidArgument, "deskew: colour image size differs from binary image size");
  }
  auto r = estimate(binary);
  if (!r) return r;
  auto b = warp(binary, r->transform, true);
  if (!b) return b.error();
  r->binary = std::move(b).value();
  if (!gray.empty()) {
    auto g = warp(gray, r->transform, false);
    if (!g) return g.error();
    r->gray = std::move(g).value();
  }
  if (!color.empty()) {
    auto c = warp(color, r->transform, false);
    if (!c) return c.error();
    r->color = std::move(c).value();
  }
  return r;
}

}  // namespace navasync
