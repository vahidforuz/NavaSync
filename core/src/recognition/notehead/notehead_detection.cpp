#include "navasync/recognition/notehead/notehead_detection.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

#include <opencv2/imgproc.hpp>

#include "navasync/common/logging.hpp"
#include "navasync/staff/staff_removal.hpp"
#include "recognition/detail/shape_utils.hpp"

namespace navasync {

using detail::bell;
using detail::geometricMean;
using detail::ramp;

std::string_view toString(NoteheadType type) noexcept {
  switch (type) {
    case NoteheadType::kFilled: return "filled";
    case NoteheadType::kHalf: return "half";
    case NoteheadType::kWhole: return "whole";
    case NoteheadType::kHollow: return "hollow";
  }
  return "hollow";
}

Status NoteheadDetectionConfig::validate() const {
  auto bad = [](const std::string& m) { return makeError(ErrorCode::kInvalidArgument, "notehead detection: " + m); };
  if (!(opening_size > 0.1 && opening_size < 1.5)) return bad("opening_size must be in (0.1, 1.5)");
  if (!(min_width > 0 && min_width < max_width)) return bad("min_width must be in (0, max_width)");
  if (!(min_height > 0 && min_height < max_height)) return bad("min_height must be in (0, max_height)");
  if (!(min_aspect > 0 && min_aspect < max_aspect)) return bad("need 0 < min_aspect < max_aspect");
  if (!(max_single_width > min_width && max_single_height > min_height)) return bad("invalid cluster limits");
  if (!(min_hole_area >= 0 && min_hole_area < max_hole_area)) return bad("invalid hole area range");
  if (!(filled_max_hole >= 0 && filled_max_hole < hollow_min_hole && hollow_min_hole < 1)) {
    return bad("need 0 <= filled_max_hole < hollow_min_hole < 1");
  }
  if (!(stem_evidence_length > 0 && whole_min_aspect > 0)) return bad("invalid stem evidence / whole aspect");
  if (!(split_min_coverage > 0.5 && split_min_coverage <= 1)) return bad("split_min_coverage must be in (0.5, 1]");
  if (!(min_confidence >= 0 && min_confidence < 1)) return bad("min_confidence must be in [0, 1)");
  if (!(ambiguity_margin >= 0 && ambiguity_margin < 1)) return bad("ambiguity_margin must be in [0, 1)");
  if (!(duplicate_iou > 0 && duplicate_iou <= 1)) return bad("duplicate_iou must be in (0, 1]");
  if (!(size_tolerance >= 0 && size_tolerance < 0.5)) return bad("size_tolerance must be in [0, 0.5)");
  if (!(max_staff_distance >= 0)) return bad("max_staff_distance must be >= 0");
  return okStatus();
}

NoteheadDetector::NoteheadDetector(NoteheadDetectionConfig config) : config_(config) {}

namespace {

struct Evaluated {
  NoteheadCandidate c;
  NoteheadType type = NoteheadType::kFilled;
  RecognitionStatus status = RecognitionStatus::kRecognized;
  std::vector<AlternativeClassification> alternatives;
  cv::Mat mask;  // candidate pixels (bounds-sized)
};

class Detector {
 public:
  Detector(const NoteheadDetectionConfig& cfg, const RecognitionInput& in, const cv::Mat& healed)
      : cfg_(cfg), in_(in), healed_(healed), holes_(cv::Mat::zeros(healed.size(), CV_8UC1)) {
    // Stem evidence follows ink through a 3-pixel-wide band so that inclined
    // stems (whose single columns are short) still count.
    cv::dilate(healed_, wide_, cv::getStructuringElement(cv::MORPH_RECT, cv::Size(3, 1)));
  }

  void processStaff(int staffIndex) {
    const Staff& staff = in_.staves.staves[static_cast<std::size_t>(staffIndex)];
    const double d = std::max(4.0, staff.geometry.interline);
    const double margin = cfg_.max_staff_distance + 0.6;
    const cv::Rect roi = detail::clip(
        cv::Rect(cv::Point(static_cast<int>(staff.geometry.left - 1.5 * d), static_cast<int>(staff.bounds.y - margin * d)),
                 cv::Point(static_cast<int>(staff.geometry.right + 1.5 * d),
                           static_cast<int>(staff.bounds.br().y + margin * d))),
        healed_.size());
    if (roi.area() <= 0) return;

    // 1. Fill notehead-sized interior holes (hollow heads become solid).
    //    Holes are searched after a small closing so that rings broken by
    //    thin strokes or by staff removal still enclose their hole.
    cv::Mat filled = healed_(roi).clone();
    {
      cv::Mat closed = healed_(roi).clone();
      const int ck = static_cast<int>(std::lround(cfg_.ring_closing * d));
      if (ck >= 2) cv::morphologyEx(closed, closed, cv::MORPH_CLOSE, detail::ellipseKernel(ck, ck));
      std::vector<std::vector<cv::Point>> contours;
      std::vector<cv::Vec4i> hierarchy;
      cv::findContours(closed, contours, hierarchy, cv::RETR_CCOMP, cv::CHAIN_APPROX_NONE);
      for (std::size_t i = 0; i < contours.size(); ++i) {
        if (hierarchy[i][3] < 0) continue;  // outer boundary
        const cv::Rect b = cv::boundingRect(contours[i]);
        const double area = cv::contourArea(contours[i]);
        if (area < cfg_.min_hole_area * d * d || area > cfg_.max_hole_area * d * d) continue;
        if (b.width > cfg_.max_hole_width * d || b.height > cfg_.max_hole_height * d) continue;
        cv::drawContours(filled, contours, static_cast<int>(i), 255, cv::FILLED);
        cv::Mat region = cv::Mat::zeros(roi.size(), CV_8UC1);
        cv::drawContours(region, contours, static_cast<int>(i), 255, cv::FILLED);
        cv::Mat dst = holes_(roi);
        dst |= region & (healed_(roi) == 0);
      }
      // Bridges created by the closing around filled holes.
      cv::Mat bridges = closed & ~healed_(roi);
      cv::Mat grown;
      cv::dilate(filled & ~healed_(roi), grown, detail::ellipseKernel(ck + 2, ck + 2));
      filled |= bridges & grown;
    }
    // 2. Elliptical opening: keeps solid blobs at least opening_size thick.
    const int k = std::max(3, static_cast<int>(std::lround(cfg_.opening_size * d)));
    cv::Mat opened;
    cv::morphologyEx(filled, opened, cv::MORPH_OPEN, detail::ellipseKernel(k, k));

    // 3. Components: single heads now, clusters after the template is known.
    cv::Mat labels, stats, centroids;
    const int n = cv::connectedComponentsWithStats(opened, labels, stats, centroids, 8, CV_32S);
    std::vector<std::pair<cv::Rect, cv::Mat>> clusters;
    std::vector<Evaluated> singles;
    for (int i = 1; i < n; ++i) {
      const cv::Rect b(stats.at<int>(i, cv::CC_STAT_LEFT), stats.at<int>(i, cv::CC_STAT_TOP),
                       stats.at<int>(i, cv::CC_STAT_WIDTH), stats.at<int>(i, cv::CC_STAT_HEIGHT));
      if (b.width < 0.5 * cfg_.min_width * d || b.height < 0.5 * cfg_.min_height * d) continue;  // debris
      cv::Mat mask = labels(b) == i;
      const cv::Rect page = b + roi.tl();
      if (b.width > cfg_.max_single_width * d || b.height > cfg_.max_single_height * d) {
        clusters.emplace_back(page, mask);
        continue;
      }
      singles.push_back(evaluate(page, mask, d, false));
    }

    // 4. Template: the best single filled head of this staff (adapts to the
    //    engraving), else a generic tilted ellipse.
    cv::Mat tmpl;
    double bestScore = 0.6;
    for (const auto& e : singles) {
      if (e.c.accepted && e.type == NoteheadType::kFilled && e.c.score > bestScore) {
        bestScore = e.c.score;
        tmpl = e.mask.clone();
      }
    }
    if (tmpl.empty()) {
      const int a = static_cast<int>(std::lround(0.6 * d)), bb = static_cast<int>(std::lround(0.43 * d));
      tmpl = cv::Mat::zeros(2 * a + 5, 2 * a + 5, CV_8UC1);
      cv::ellipse(tmpl, cv::Point(tmpl.cols / 2, tmpl.rows / 2), cv::Size(a, bb), -20, 0, 360, 255, cv::FILLED);
      tmpl = tmpl(detail::nonZeroBounds(tmpl, cv::Rect(0, 0, tmpl.cols, tmpl.rows))).clone();
    }
    for (auto& e : singles) out_.push_back(std::move(e));

    // 5. Split clusters by greedy template matching.
    for (const auto& [page, mask] : clusters) split(page, mask, tmpl, d);
  }

  std::vector<Evaluated>& results() { return out_; }
  std::size_t clustersSplit() const { return clusters_split_; }

 private:
  void split(const cv::Rect& page, const cv::Mat& mask, const cv::Mat& tmpl, double d) {
    // Pad so that the template can be placed anywhere over the cluster, even
    // when the cluster is narrower than the template.
    const int px = tmpl.cols / 2 + 3, py = tmpl.rows / 2 + 3;
    cv::Mat padded;
    cv::copyMakeBorder(mask, padded, py, py, px, px, cv::BORDER_CONSTANT, 0);
    const cv::Rect paddedPage(page.x - px, page.y - py, padded.cols, padded.rows);
    cv::Mat remaining, original;
    padded.convertTo(original, CV_32F, 1.0 / 255);
    remaining = original.clone();
    // Coverage template (head pixels) and placement template: head pixels
    // minus a penalty for ink in a 2-pixel ring around the head, so that the
    // best placement inside a merged cluster is on an actual head and not in
    // the middle of the union.
    constexpr int kRing = 2;
    cv::Mat tmplPad;
    cv::copyMakeBorder(tmpl, tmplPad, kRing, kRing, kRing, kRing, cv::BORDER_CONSTANT, 0);
    cv::Mat ringMask;
    cv::dilate(tmplPad, ringMask, cv::getStructuringElement(cv::MORPH_ELLIPSE, cv::Size(2 * kRing + 1, 2 * kRing + 1)));
    ringMask &= ~tmplPad;
    cv::Mat t, place;
    tmplPad.convertTo(t, CV_32F, 1.0 / 255);
    place = t.clone();
    place.setTo(-0.5, ringMask);
    const double tArea = cv::sum(t)[0];
    // Footprint erased after each match: the template grown by one pixel, so
    // that rim pixels of a matched head do not count as unexplained.
    cv::Mat eraseMask;
    cv::dilate(tmpl > 0, eraseMask, cv::getStructuringElement(cv::MORPH_RECT, cv::Size(3, 3)));
    int found = 0;
    std::vector<std::pair<std::size_t, cv::Rect>> pieces;  // (out_ index, local rect in padded)
    // A placement must fit the cluster's shape (coverage of the original
    // cluster) and explain mostly new ink (coverage of what is left), so that
    // overlapping heads (seconds) are all found but none twice.
    cv::Mat fits;
    cv::matchTemplate(original, t, fits, cv::TM_CCORR);
    for (int iter = 0; iter < 16; ++iter) {
      cv::Mat fresh, score;
      cv::matchTemplate(remaining, t, fresh, cv::TM_CCORR);
      cv::matchTemplate(remaining, place, score, cv::TM_CCORR);
      score.setTo(-1e9, fits < cfg_.split_min_coverage * tArea);
      score.setTo(-1e9, fresh < 0.55 * tArea);
      double maxV = 0;
      cv::Point at;
      cv::minMaxLoc(score, nullptr, &maxV, nullptr, &at);
      if (maxV < -1e8) break;
      at += cv::Point(kRing, kRing);
      const cv::Rect local(at, tmpl.size());
      cv::Mat headMask = (padded(local) > 0) & (tmpl > 0);
      const cv::Rect headPage(paddedPage.tl() + at, tmpl.size());
      const cv::Rect inImage = detail::clip(headPage, healed_.size());
      if (inImage.area() > 0) {
        Evaluated e = evaluate(inImage, headMask(inImage - headPage.tl()), d, true);
        pieces.emplace_back(out_.size(), local);
        out_.push_back(std::move(e));
        ++found;
      }
      remaining(local).setTo(0, eraseMask);
    }
    // Each matched head must be a head of its own: carved out of a larger
    // solid shape (clef, accidental, ...) it touches unexplained ink along
    // much of its outline. Heads touching each other are explained.
    for (const auto& [index, local] : pieces) {
      const cv::Rect grown = detail::clip(cv::Rect(local.x - 2, local.y - 2, local.width + 4, local.height + 4),
                                          remaining.size());
      cv::Mat foot = cv::Mat::zeros(grown.size(), CV_8UC1);
      tmpl.copyTo(foot(cv::Rect(local.tl() - grown.tl(), local.size())), tmpl);
      cv::Mat ring;
      cv::dilate(foot, ring, cv::getStructuringElement(cv::MORPH_RECT, cv::Size(5, 5)));
      ring &= ~foot;
      const double contact =
          cv::countNonZero(ring & (remaining(grown) > 0.5)) / std::max(1.0, cv::countNonZero(ring) * 1.0);
      if (contact > cfg_.max_cluster_contact && out_[index].c.accepted) {
        out_[index].c.accepted = false;
        out_[index].c.rejection = "part of a larger shape";
        --found;
      }
    }
    if (found > 1) ++clusters_split_;
    if (found == 0) {
      Evaluated e = evaluate(page, mask, d, false);
      if (e.c.accepted) {
        e.c.accepted = false;
        e.c.rejection = "oversized blob";
      }
      if (pieces.empty()) out_.push_back(std::move(e));
    }
  }

  /// `mask` is the candidate's pixels inside `page` (same size).
  Evaluated evaluate(const cv::Rect& pageBox, const cv::Mat& mask, double d, bool fromCluster) {
    Evaluated e;
    // Tighten to the mask's own bounds.
    const cv::Rect tight = detail::nonZeroBounds(mask, cv::Rect(0, 0, mask.cols, mask.rows));
    cv::Rect page = tight.area() > 0 ? tight + pageBox.tl() : pageBox;
    e.mask = tight.area() > 0 ? mask(tight).clone() : mask.clone();
    NoteheadCandidate& c = e.c;
    c.bounds = page;
    c.from_cluster = fromCluster;
    const detail::ShapeStats sh = detail::measureShape(e.mask);
    c.center = {page.x + sh.centroid.x, page.y + sh.centroid.y};
    c.width = page.width / d;
    c.height = page.height / d;
    c.ellipse_fit = sh.ellipse_fit;
    c.solidity = sh.solidity;
    c.bbox_fill = sh.bbox_fill;
    const cv::Mat ink = healed_(page);
    const cv::Mat hole = e.mask & holes_(page);
    c.hole_ratio = sh.area > 0 ? cv::countNonZero(hole) / sh.area : 0.0;
    if (c.hole_ratio > 0) {
      // Measured on the convex hull of the hole pixels, so that a ledger
      // line crossing the hole (splitting it in two) does not matter.
      std::vector<cv::Point> pts, hull;
      cv::findNonZero(hole, pts);
      cv::convexHull(pts, hull);
      cv::Mat hullMask = cv::Mat::zeros(hole.size(), CV_8UC1);
      cv::fillConvexPoly(hullMask, hull, 255);
      const detail::ShapeStats hs = detail::measureShape(hullMask);
      c.hole_fit = hs.ellipse_fit;
      c.hole_offset = cv::norm(hs.centroid - sh.centroid) / d;
    }

    // Stem evidence: a long vertical stroke at the left or right edge. Long
    // strokes at both edges (sharps, naturals) are not notehead stems.
    const int band = std::max(1, static_cast<int>(std::lround(0.25 * d)));
    const int reach = static_cast<int>(std::lround(4 * d));
    // Small interruptions of a stem (scan gaps) are bridged.
    const int stemGap = static_cast<int>(std::lround(0.3 * d));
    auto edgeStroke = [&](int xFrom, int xTo, int gap = 0) {
      const cv::Mat& img = gap > 0 ? wide_ : healed_;
      for (int x = xFrom; x <= xTo; ++x) {
        const auto [top, bottom] = detail::verticalRunThrough(img, x, page.y, page.br().y - 1, reach, gap);
        if (bottom < top) continue;
        const double ext = std::max(page.y - top, bottom - (page.br().y - 1));
        if (ext >= cfg_.stem_evidence_length * d) return true;
      }
      return false;
    };
    c.stem_evidence =
        edgeStroke(page.x - 1, page.x + band, stemGap) || edgeStroke(page.br().x - 1 - band, page.br().x, stemGap);
    // Accidentals whose closed centre looks like a hollow head: long strokes
    // cross the box near both edges.
    const int wide = std::max(band + 1, static_cast<int>(std::lround(0.45 * d)));
    const bool twoStrokes = c.hole_ratio > 0.5 * (cfg_.filled_max_hole + cfg_.hollow_min_hole) && edgeStroke(page.x - 1, page.x + wide) &&
                            edgeStroke(page.br().x - 1 - wide, page.br().x);

    // Embedding: ink on both sides of the box over most of its height means
    // the blob is part of a longer thick stroke (a beam), not a head.
    auto sideCoverage = [&](int x) {
      if (x < 0 || x >= healed_.cols) return 0.0;
      return cv::countNonZero(healed_(cv::Rect(x, page.y, 1, page.height))) / static_cast<double>(page.height);
    };
    const double leftCov = std::max(sideCoverage(page.x - 1), sideCoverage(page.x - 2));
    const double rightCov = std::max(sideCoverage(page.br().x), sideCoverage(page.br().x + 1));
    const bool embedded = std::min(leftCov, rightCov) >= cfg_.max_side_coverage &&
                          std::min(sideCoverage(page.x - 3), sideCoverage(page.br().x + 2)) >= cfg_.max_side_coverage;

    // Text: letters (o, e, d, b, p, ...) have other glyphs right next to
    // them on both sides at the same height. Stems (long vertical runs) and
    // ledger lines (thin) are ignored.
    // Returns the tallest neighbouring glyph (pixels) when the side is
    // crowded, 0 otherwise.
    auto crowded = [&](int dir) {
      const int start = dir < 0 ? page.x - 2 : page.br().x + 1;
      const int span = std::max(3, static_cast<int>(std::lround(cfg_.text_gap * d)));
      const int y0 = page.y + page.height / 4, y1 = page.br().y - 1 - page.height / 4;
      const int minRows = std::max(3, static_cast<int>(std::lround(0.25 * page.height)));
      int x = start, skipped = 0, inked = 0, tallest = 0;
      for (int k = 0; k < span + skipped && x >= 0 && x < healed_.cols; ++k, x += dir) {
        const auto [top, bottom] = detail::verticalRunThrough(healed_, x, y0, y1, reach);
        if (bottom >= top && bottom - top + 1 >= 1.2 * d) {  // a stem column
          if (++skipped > band + 2) break;
          continue;
        }
        if (cv::countNonZero(healed_(cv::Rect(x, y0, 1, std::max(1, y1 - y0 + 1)))) >= minRows) {
          ++inked;
          tallest = std::max(tallest, bottom - top + 1);
        }
      }
      return inked >= 2 ? std::max(1, tallest) : 0;
    };
    const int leftGlyph = cfg_.text_gap > 0 ? crowded(-1) : 0;
    const int rightGlyph = cfg_.text_gap > 0 ? crowded(+1) : 0;
    // Letters inside a word: glyphs on both sides. A stemless hollow "head"
    // (o, e, a) next to a glyph of about its own height is a letter too;
    // accidentals beside whole notes are much taller and do not count.
    const auto letterSized = [&](int h) { return h > 0 && h <= 1.6 * page.height; };
    const bool textLike = (leftGlyph > 0 && rightGlyph > 0) ||
                          (!c.stem_evidence && c.hole_ratio > cfg_.filled_max_hole &&
                           (letterSized(leftGlyph) || letterSized(rightGlyph)));

    c.staff_index = nearestStaff(in_.staves, c.center, cfg_.max_staff_distance);
    if (c.staff_index >= 0) {
      c.staff_step = in_.staves.staves[static_cast<std::size_t>(c.staff_index)].stepAt(c.center.y, c.center.x);
    }

    // Classification: filled vs hollow from the hole fraction.
    const double filledScore = ramp(c.hole_ratio, cfg_.hollow_min_hole, cfg_.filled_max_hole);
    const double hollowScore = 1.0 - filledScore;
    double typeCertainty = std::max(filledScore, hollowScore);
    if (filledScore >= 0.5) {
      e.type = NoteheadType::kFilled;
      if (hollowScore > 0.05) e.alternatives.push_back({"hollow", hollowScore});
      if (filledScore - hollowScore < cfg_.ambiguity_margin) e.status = RecognitionStatus::kAmbiguous;
    } else {
      // Hollow: stem evidence → half; otherwise wide, untilted → whole.
      const double aspect = c.width / std::max(1e-6, c.height);
      const double pWhole = c.stem_evidence ? 0.1 : 0.55 + 0.4 * ramp(aspect, 1.3, 1.6);
      const double pHalf = 1.0 - pWhole;
      const double margin = std::abs(pWhole - pHalf);
      if (margin < cfg_.ambiguity_margin) {
        e.type = NoteheadType::kHollow;
        e.status = RecognitionStatus::kAmbiguous;
      } else {
        e.type = pWhole > pHalf ? NoteheadType::kWhole : NoteheadType::kHalf;
      }
      e.alternatives.push_back({"half", pHalf * hollowScore});
      e.alternatives.push_back({"whole", pWhole * hollowScore});
      if (filledScore > 0.05) e.alternatives.push_back({"filled", filledScore});
      if (hollowScore - filledScore < cfg_.ambiguity_margin) e.status = RecognitionStatus::kAmbiguous;
      // Keep only the alternatives that differ from the chosen type.
      std::erase_if(e.alternatives, [&](const AlternativeClassification& a) { return a.label == toString(e.type); });
    }

    // Confidence from size, shape, staff position and type certainty.
    const double size = bell(c.width, 1.3, 0.4) * bell(c.height, 0.95, 0.25);
    const double shape = ramp(c.ellipse_fit, 0.76, 0.92) * ramp(c.solidity, 0.78, 0.92);
    double position = 1.0;
    if (c.staff_index >= 0) {
      const double dev = std::abs(c.staff_step - std::round(c.staff_step));
      position = 1.0 - 0.5 * ramp(dev, 0.2, 0.45);
    }
    c.score = clampConfidence(geometricMean({std::max(1e-3, size), std::max(1e-3, shape), position,
                                             std::max(1e-3, typeCertainty)}));

    // Hard limits.
    auto reject = [&](const char* why) {
      if (c.rejection.empty()) c.rejection = why;
    };
    if (c.width < cfg_.min_width) reject("too narrow");
    if (c.width > cfg_.max_width) reject("too wide");
    if (c.height < cfg_.min_height) reject("too short");
    if (c.height > cfg_.max_height) reject("too tall");
    const double aspect = c.width / std::max(1e-6, c.height);
    if (aspect < cfg_.min_aspect) reject("taller than wide");
    if (aspect > cfg_.max_aspect) reject("elongated");
    if (c.ellipse_fit < cfg_.min_ellipse_fit) reject("not elliptical");
    if (c.solidity < cfg_.min_solidity) reject("not convex");
    if (c.bbox_fill > cfg_.max_bbox_fill) reject("rectangular");
    if (embedded) reject("part of a longer stroke");
    if (twoStrokes) reject("vertical strokes on both sides");
    if (textLike) reject("glyphs on both sides (text)");
    // Tiny holes (low resolution) are too pixelated for a shape test.
    const double holeArea = c.hole_ratio * sh.area;
    const bool measurableHole = holeArea >= 20;
    const double minHoleFit = holeArea >= 60 ? cfg_.min_hole_fit : 0.6 * cfg_.min_hole_fit;
    if (e.type != NoteheadType::kFilled &&
        ((measurableHole && c.hole_fit < minHoleFit) || c.hole_offset > cfg_.max_hole_offset + (measurableHole ? 0.0 : 1.0 / d))) {
      reject("irregular or off-centre hole");
    }
    if (e.type != NoteheadType::kFilled && c.hole_ratio < cfg_.hollow_min_hole) reject("weak hole");
    if (e.type == NoteheadType::kFilled && cfg_.require_stem_for_filled && !c.stem_evidence) {
      reject("filled head without stem");
    }
    if (e.type != NoteheadType::kFilled && !c.stem_evidence && aspect < cfg_.whole_min_aspect) {
      reject("narrow hollow blob without stem");
    }
    if (c.staff_index < 0) reject("far from every staff");
    if (c.score < cfg_.min_confidence) reject("low confidence");
    c.accepted = c.rejection.empty();
    return e;
  }

  const NoteheadDetectionConfig& cfg_;
  const RecognitionInput& in_;
  const cv::Mat& healed_;
  cv::Mat wide_;   // healed_ dilated horizontally by one pixel
  cv::Mat holes_;  // paper pixels inside filled holes (page coordinates)
  std::vector<Evaluated> out_;
  std::size_t clusters_split_ = 0;
};

}  // namespace

Result<NoteheadDetectionResult> NoteheadDetector::detect(const RecognitionInput& input) const {
  if (auto st = config_.validate(); !st) return st.error();
  if (auto st = input.validate(); !st) return st.error();
  const auto start = std::chrono::steady_clock::now();
  NoteheadDetectionResult result;
  if (input.staves.staves.empty()) {
    result.warnings.push_back("no staves: notehead detection skipped");
    return result;
  }
  // Heads sitting in a space touch both neighbouring lines; the default
  // (conservative) staff removal keeps those line stubs, which distort the
  // head shape. Re-run removal with one-sided contacts trimmed for this stage.
  cv::Mat staffRemoved = input.staff_removed, staffMask = input.staff_mask;
  if (config_.trim_line_contacts && !input.staff_mask.empty()) {
    StaffRemovalConfig rc;
    rc.trim_one_sided_contacts = true;
    auto trimmed = StaffRemover(rc).remove(input.binary, input.staves);
    if (trimmed) {
      staffRemoved = trimmed->staff_removed;
      staffMask = trimmed->staff_mask;
    } else {
      result.warnings.push_back("line contact trimming failed: " + trimmed.error().message);
    }
  }
  const cv::Mat healed = healStaffGaps(staffRemoved, staffMask);
  Detector det(config_, input, healed);
  try {
    for (std::size_t s = 0; s < input.staves.staves.size(); ++s) det.processStaff(static_cast<int>(s));
  } catch (const cv::Exception& e) {
    return makeError(ErrorCode::kProcessingFailed, std::string("notehead detection: ") + e.what());
  }
  result.clusters_split = det.clustersSplit();

  auto& all = det.results();
  // Size consistency: noteheads of one page share the engraving's head size.
  // The reference is the median size of confident filled heads; candidates
  // that deviate (digits, clef parts, round blobs) are rejected.
  if (config_.size_tolerance > 0) {
    std::vector<double> ws, hs;
    for (const auto& e : all) {
      if (e.c.accepted && e.type == NoteheadType::kFilled && e.c.score >= 0.7 && !e.c.from_cluster) {
        ws.push_back(e.c.width);
        hs.push_back(e.c.height);
      }
    }
    if (ws.size() >= 3) {
      auto median = [](std::vector<double> v) {
        std::nth_element(v.begin(), v.begin() + static_cast<long>(v.size() / 2), v.end());
        return v[v.size() / 2];
      };
      const double mw = median(ws), mh = median(hs);
      result.reference_width = mw;
      result.reference_height = mh;
      const double tol = config_.size_tolerance;
      for (auto& e : all) {
        if (!e.c.accepted) continue;
        const double rw = e.c.width / mw, rh = e.c.height / mh;
        const bool whole = e.type == NoteheadType::kWhole;
        const double maxW = whole ? 1.0 + 4.5 * tol : 1.0 + 2 * tol;
        if (rw < 1.0 - tol || rw > maxW || rh < 1.0 - tol || rh > 1.0 + 2 * tol) {
          e.c.accepted = false;
          e.c.rejection = "size differs from the page's noteheads";
        }
      }
    }
  }

  // Duplicate suppression (overlapping staff regions, repeated matches).
  std::stable_sort(all.begin(), all.end(), [](const Evaluated& a, const Evaluated& b) {
    if (a.c.accepted != b.c.accepted) return a.c.accepted;
    return a.c.score > b.c.score;
  });
  std::vector<const Evaluated*> kept;
  for (auto& e : all) {
    if (!e.c.accepted) {
      if (config_.keep_rejected) result.candidates.push_back(e.c);
      continue;
    }
    bool dup = false;
    for (const Evaluated* k : kept) {
      const double dd = interlineNear(input.staves, k->c.center);
      if (detail::iou(e.c.bounds, k->c.bounds) > config_.duplicate_iou ||
          cv::norm(e.c.center - k->c.center) < 0.35 * dd) {
        dup = true;
        break;
      }
    }
    if (dup) {
      ++result.duplicates_removed;
      e.c.accepted = false;
      e.c.rejection = "duplicate";
      if (config_.keep_rejected) result.candidates.push_back(e.c);
      continue;
    }
    kept.push_back(&e);
    result.candidates.push_back(e.c);
  }

  // Reading order: staff, then x, then y.
  std::sort(kept.begin(), kept.end(), [](const Evaluated* a, const Evaluated* b) {
    const int sa = a->c.staff_index < 0 ? 1 << 30 : a->c.staff_index;
    const int sb = b->c.staff_index < 0 ? 1 << 30 : b->c.staff_index;
    if (sa != sb) return sa < sb;
    if (std::abs(a->c.center.x - b->c.center.x) > 0.5) return a->c.center.x < b->c.center.x;
    return a->c.center.y < b->c.center.y;
  });
  std::uint32_t next = 1;
  for (const Evaluated* e : kept) {
    Notehead h;
    h.id = {SymbolType::kNotehead, next++};
    h.page_index = input.page_index;
    h.staff_index = e->c.staff_index;
    h.bounds = e->c.bounds;
    h.center = e->c.center;
    h.staff_step = e->c.staff_step;
    h.type = e->type;
    h.confidence = e->c.score;
    h.status = e->status;
    h.alternatives = e->alternatives;
    h.hole_ratio = e->c.hole_ratio;
    h.stem_evidence = e->c.stem_evidence;
    h.from_cluster = e->c.from_cluster;
    result.noteheads.push_back(std::move(h));
  }
  result.elapsed_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  NAVASYNC_LOG(kDebug, "notehead", result.noteheads.size() << " noteheads, " << result.clusters_split
                                                           << " clusters split, " << result.elapsed_ms << " ms");
  return result;
}

}  // namespace navasync
