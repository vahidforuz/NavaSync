#include "navasync/correction/local_recognition.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include <opencv2/imgproc.hpp>

namespace navasync {

namespace {

cv::Mat blankOutside(const cv::Mat& image, const cv::Rect& window) {
  if (image.empty()) return image;
  cv::Mat out = cv::Mat::zeros(image.size(), image.type());
  const cv::Rect w = window & cv::Rect(0, 0, image.cols, image.rows);
  if (w.area() > 0) image(w).copyTo(out(w));
  return out;
}

cv::Rect around(Point p, double half_w, double half_h, cv::Size size) {
  const cv::Rect r(static_cast<int>(std::floor(p.x - half_w)), static_cast<int>(std::floor(p.y - half_h)),
                   static_cast<int>(std::ceil(2 * half_w)), static_cast<int>(std::ceil(2 * half_h)));
  return r & cv::Rect(0, 0, size.width, size.height);
}

}  // namespace

RecognitionInput maskedRecognitionInput(const RecognitionInput& input, const cv::Rect& window) {
  RecognitionInput m = input;
  m.binary = blankOutside(input.binary, window);
  m.staff_removed = blankOutside(input.staff_removed, window);
  m.staff_mask = blankOutside(input.staff_mask, window);
  return m;
}

Result<SymbolRecognitionResult> recognizeWindow(const RecognitionInput& input, const RecognitionConfig& config,
                                                const cv::Rect& window, const std::vector<RecognitionStage>& stages) {
  if (auto st = input.validate(); !st) return st.error();
  const cv::Rect w = window & cv::Rect(0, 0, input.binary.cols, input.binary.rows);
  if (w.area() <= 0) return makeError(ErrorCode::kInvalidArgument, "the region lies outside the page");
  RecognitionConfig rc = config;
  rc.enabled = true;
  rc.enableOnly(stages);
  return SymbolRecognizer(rc).recognize(maskedRecognitionInput(input, w));
}

std::pair<std::string, double> estimateNoteheadFill(const cv::Mat& ink, const BoundingBox& box) {
  const cv::Rect b = box & cv::Rect(0, 0, ink.cols, ink.rows);
  if (b.area() <= 0) return {"filled", 0.0};
  const cv::Point2d c(b.x + b.width / 2.0, b.y + b.height / 2.0);
  // Inner ellipse: where a hollow head has its hole (axes ~40% of the box).
  const double ax = std::max(1.0, 0.22 * b.width), ay = std::max(1.0, 0.2 * b.height);
  int inside = 0, inked = 0;
  for (int y = b.y; y < b.y + b.height; ++y) {
    const auto* row = ink.ptr<unsigned char>(y);
    for (int x = b.x; x < b.x + b.width; ++x) {
      const double dx = (x - c.x) / ax, dy = (y - c.y) / ay;
      if (dx * dx + dy * dy > 1.0) continue;
      ++inside;
      if (row[x] != 0) ++inked;
    }
  }
  const double share = inside > 0 ? static_cast<double>(inked) / inside : 0.0;
  return {share >= 0.5 ? "filled" : "hollow", share};
}

Result<SymbolProposal> proposeNotehead(const RecognitionInput& input, const RecognitionConfig& config,
                                       const SymbolGraph& current, Point p) {
  if (auto st = input.validate(); !st) return st.error();
  const cv::Size size = input.binary.size();
  if (p.x < 0 || p.y < 0 || p.x >= size.width || p.y >= size.height) {
    return makeError(ErrorCode::kInvalidArgument, "the point lies outside the page");
  }
  const double il = interlineNear(input.staves, p, 20.0);
  SymbolProposal out;
  MusicalSymbol& s = out.symbol;
  s.type = SymbolType::kNotehead;
  s.page_index = input.page_index;
  s.origin = SymbolOrigin::kManual;

  // 1. The notehead recogniser in a window of a few interlines (heads are
  //    about 1.3 × 1 interline; the margin gives the detector its context).
  const cv::Rect window = around(p, 3.0 * il, 3.0 * il, size);
  auto r = recognizeWindow(input, config, window, {RecognitionStage::kNoteheads});
  if (!r) return r.error();
  const MusicalSymbol* best = nullptr;
  double bestD = std::numeric_limits<double>::max();
  for (const auto& h : r->graph.symbols()) {
    if (h.type != SymbolType::kNotehead) continue;
    const double d = std::hypot(h.center.x - p.x, h.center.y - p.y);
    const bool hit = h.bounds.contains(cv::Point(static_cast<int>(p.x), static_cast<int>(p.y)));
    if ((hit || d < 0.9 * il) && d < bestD) {
      best = &h;
      bestD = d;
    }
  }
  if (best) {
    s.bounds = best->bounds;
    s.center = best->center;
    s.subtype = best->subtype;
    s.attributes = best->attributes;
    out.method = "detector";
    out.detector_confidence = best->confidence;
    out.message = "The notehead detector found a " + best->subtype + " head here.";
  } else {
    // 2. A candidate the detector examined and rejected.
    const NoteheadCandidate* cand = nullptr;
    double candD = std::numeric_limits<double>::max();
    for (const auto& c : r->noteheads.candidates) {
      const double d = std::hypot(c.center.x - p.x, c.center.y - p.y);
      const bool hit = c.bounds.contains(cv::Point(static_cast<int>(p.x), static_cast<int>(p.y)));
      // Candidates far larger than a head (beams, clusters) are no use.
      const bool headSized = c.width < 2.2 && c.height < 1.8 && c.width > 0.5 && c.height > 0.4;
      if ((hit || d < 0.8 * il) && headSized && d < candD) {
        cand = &c;
        candD = d;
      }
    }
    const cv::Mat healed = input.staff_mask.empty() ? input.staff_removed
                                                    : healStaffGaps(input.staff_removed, input.staff_mask);
    if (cand) {
      s.bounds = cand->bounds;
      s.center = cand->center;
      s.subtype = cand->hole_ratio > 0.08 ? "hollow" : estimateNoteheadFill(healed, cand->bounds).first;
      out.method = "candidate";
      out.message = "The detector examined a candidate here but rejected it (" + cand->rejection +
                    "). Check the box before adding.";
    } else {
      // 3. Ink around the point: the connected ink nearest the point, limited
      //    to a head-sized box and centred on its ink.
      const cv::Rect search = around(p, 1.0 * il, 0.8 * il, size);
      cv::Mat roi = healed(search);
      cv::Mat labels, stats, centroids;
      const int n = cv::connectedComponentsWithStats(roi, labels, stats, centroids, 8, CV_32S);
      int pick = -1;
      double pickD = std::numeric_limits<double>::max();
      for (int k = 1; k < n; ++k) {
        if (stats.at<int>(k, cv::CC_STAT_AREA) < std::max(4.0, 0.05 * il * il)) continue;
        const double d = std::hypot(centroids.at<double>(k, 0) + search.x - p.x,
                                    centroids.at<double>(k, 1) + search.y - p.y);
        if (d < pickD) {
          pickD = d;
          pick = k;
        }
      }
      const int w = static_cast<int>(std::lround(1.25 * il)), h = static_cast<int>(std::lround(1.0 * il));
      if (pick > 0) {
        // Centre of the component's ink inside a head-sized box at the point.
        cv::Rect box = around(p, w / 2.0, h / 2.0, size);
        double sx = 0, sy = 0, cnt = 0;
        for (int y = box.y; y < box.y + box.height; ++y) {
          for (int x = box.x; x < box.x + box.width; ++x) {
            const int lx = x - search.x, ly = y - search.y;
            if (lx < 0 || ly < 0 || lx >= labels.cols || ly >= labels.rows) continue;
            if (labels.at<int>(ly, lx) != pick) continue;
            sx += x;
            sy += y;
            ++cnt;
          }
        }
        const Point c = cnt > 0 ? Point(sx / cnt, sy / cnt) : p;
        s.bounds = around(c, w / 2.0, h / 2.0, size);
        s.center = Point(s.bounds.x + s.bounds.width / 2.0, s.bounds.y + s.bounds.height / 2.0);
        const auto [fill, share] = estimateNoteheadFill(healed, s.bounds);
        s.subtype = fill;
        out.method = "ink";
        out.message = "No notehead was detected here; the box is centred on the ink (" + fill +
                      ", inner ink " + std::to_string(static_cast<int>(std::lround(share * 100))) +
                      "%). Adjust it if needed.";
      } else {
        s.bounds = around(p, w / 2.0, h / 2.0, size);
        s.center = Point(s.bounds.x + s.bounds.width / 2.0, s.bounds.y + s.bounds.height / 2.0);
        s.subtype = "filled";
        out.method = "none";
        out.message = "No ink was found here; a default-sized box is proposed.";
      }
    }
  }
  s.original_bounds = mapRectToSource(input.transform, s.bounds);
  s.original_center = input.transform.toSource(s.center);
  out.staff = associateStaff(input.staves, s.center);
  s.staff_index = out.staff.staff_index;
  // staff_step: geometric position on the staff (pitch comes later).
  std::erase_if(s.attributes, [](const auto& a) { return a.first == "staff_step"; });
  if (s.staff_index >= 0) s.attributes.emplace(s.attributes.begin(), "staff_step", out.staff.staff_step);
  out.duplicates = findDuplicates(current, SymbolType::kNotehead, s.bounds);
  return out;
}

}  // namespace navasync
