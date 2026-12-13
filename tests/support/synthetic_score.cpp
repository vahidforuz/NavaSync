#include "synthetic_score.hpp"

#include <algorithm>
#include <cmath>

#include <opencv2/imgproc.hpp>

namespace navasync::test {

namespace {

constexpr double kPi = 3.14159265358979323846;

int px(double v) { return std::max(1, static_cast<int>(std::lround(v))); }

/// Drawing context for one staff.
class StaffPainter {
 public:
  StaffPainter(SyntheticScore& score, const SyntheticStaff& staff, TestRng& rng)
      : s_(score), st_(staff), d_(staff.spacing), rng_(rng) {}

  /// y of pitch step p (0 = top line, 8 = bottom line, half spacing per step).
  [[nodiscard]] int stepY(int p) const {
    return static_cast<int>(std::lround(st_.lineCenter(0) + p * d_ / 2.0));
  }

  cv::Rect fill(const std::vector<cv::Point>& pts) {
    cv::fillConvexPoly(s_.symbol_mask, pts, 255, cv::LINE_8);
    return cv::boundingRect(pts);
  }

  cv::Rect rect(int x0, int y0, int x1, int y1) {  // inclusive corners
    cv::rectangle(s_.symbol_mask, cv::Point(x0, y0), cv::Point(x1, y1), 255, cv::FILLED, cv::LINE_8);
    return {cv::Point(x0, y0), cv::Point(x1 + 1, y1 + 1)};
  }

  cv::Rect line(cv::Point a, cv::Point b, int thickness) {
    cv::line(s_.symbol_mask, a, b, 255, thickness, cv::LINE_8);
    cv::Rect r = cv::boundingRect(std::vector<cv::Point>{a, b});
    return {r.x - thickness / 2, r.y - thickness / 2, r.width + thickness, r.height + thickness};
  }

  void ledgerLines(int cx, int p) {
    const int half = px(1.0 * d_);
    auto draw = [&](int q) {
      const int y = static_cast<int>(std::lround(st_.line_top[0] + q * d_ / 2.0));
      s_.ledger_lines.push_back(rect(cx - half, y, cx + half, y + st_.thickness - 1));
    };
    for (int q = -2; q >= p; q -= 2) draw(q);
    for (int q = 10; q <= p; q += 2) draw(q);
  }

  /// Returns the stem end point (x, y).
  cv::Point note(int cx, int p, bool filled, bool stem, bool up) {
    const int cy = stepY(p);
    ledgerLines(cx, p);
    const cv::Size axes(px(0.62 * d_), px(0.42 * d_));
    cv::Rect box(cx - axes.width - 1, cy - axes.height - 3, 2 * axes.width + 3, 2 * axes.height + 7);
    if (filled) {
      cv::ellipse(s_.symbol_mask, cv::Point(cx, cy), axes, -20, 0, 360, 255, cv::FILLED, cv::LINE_8);
      s_.noteheads.push_back(box);
    } else {
      cv::ellipse(s_.symbol_mask, cv::Point(cx, cy), axes, -20, 0, 360, 255, px(0.16 * d_), cv::LINE_8);
      s_.hollow_noteheads.push_back(box);
    }
    if (!stem) return {cx, cy};
    const int sx = up ? cx + axes.width - 1 : cx - axes.width + 1;
    const int len = px(3.4 * d_);
    const int ey = up ? cy - len : cy + len;
    const int sw = std::max(2, px(0.11 * d_));
    s_.stems.push_back(rect(up ? sx - sw + 1 : sx, std::min(cy, ey), up ? sx : sx + sw - 1, std::max(cy, ey)));
    return {up ? sx - sw / 2 : sx + sw / 2, ey};
  }

  void flag(cv::Point end, bool up) {
    const int dir = up ? 1 : -1;
    std::vector<cv::Point> pts{end,
                               {end.x + px(0.5 * d_), end.y + dir * px(0.8 * d_)},
                               {end.x + px(0.65 * d_), end.y + dir * px(1.6 * d_)},
                               {end.x + px(0.35 * d_), end.y + dir * px(2.4 * d_)}};
    cv::polylines(s_.symbol_mask, pts, false, 255, px(0.28 * d_), cv::LINE_8);
    s_.flags.push_back(cv::boundingRect(pts));
  }

  void beam(cv::Point a, cv::Point b, bool up) {
    const int bt = px(0.5 * d_);
    const int off = up ? bt : -bt;
    s_.beams.push_back(fill({a, b, {b.x, b.y + off}, {a.x, a.y + off}}));
  }

  void sharp(int cx, int p) {
    const int y = stepY(p);
    const int t = std::max(2, px(0.1 * d_));
    cv::Rect r = line({cx - px(0.22 * d_), y - px(1.3 * d_)}, {cx - px(0.22 * d_), y + px(1.4 * d_)}, t);
    r |= line({cx + px(0.22 * d_), y - px(1.4 * d_)}, {cx + px(0.22 * d_), y + px(1.3 * d_)}, t);
    const int bt = px(0.3 * d_);
    for (double oy : {-0.4, 0.45}) {
      r |= fill({{cx - px(0.55 * d_), y + px(oy * d_) + px(0.15 * d_)},
                 {cx + px(0.55 * d_), y + px(oy * d_) - px(0.15 * d_)},
                 {cx + px(0.55 * d_), y + px(oy * d_) - px(0.15 * d_) + bt},
                 {cx - px(0.55 * d_), y + px(oy * d_) + px(0.15 * d_) + bt}});
    }
    s_.accidentals.push_back(r);
  }

  void flat(int cx, int p) {
    const int y = stepY(p);
    cv::Rect r = line({cx - px(0.3 * d_), y - px(2.0 * d_)}, {cx - px(0.3 * d_), y + px(0.4 * d_)},
                      std::max(2, px(0.1 * d_)));
    cv::ellipse(s_.symbol_mask, cv::Point(cx - px(0.3 * d_), y), cv::Size(px(0.55 * d_), px(0.38 * d_)), -30, -110,
                110, 255, px(0.2 * d_), cv::LINE_8);
    r |= cv::Rect(cx - px(0.3 * d_), y - px(0.5 * d_), px(0.7 * d_), px(d_));
    s_.accidentals.push_back(r);
  }

  void quarterRest(int cx) {
    const int m = stepY(4);
    std::vector<cv::Point> pts{{cx - px(0.3 * d_), m - px(1.4 * d_)},
                               {cx + px(0.3 * d_), m - px(0.6 * d_)},
                               {cx - px(0.3 * d_), m + px(0.1 * d_)},
                               {cx + px(0.3 * d_), m + px(0.8 * d_)},
                               {cx - px(0.2 * d_), m + px(1.3 * d_)}};
    cv::polylines(s_.symbol_mask, pts, false, 255, px(0.3 * d_), cv::LINE_8);
    s_.rests.push_back(cv::boundingRect(pts));
  }

  void wholeRest(int cx) {
    const int y0 = st_.line_top[1] + st_.thickness;
    s_.rests.push_back(rect(cx - px(0.6 * d_), y0, cx + px(0.6 * d_), y0 + px(0.5 * d_)));
  }

  void barline(int x, int width) {
    s_.barlines.push_back(rect(x, st_.top(), x + width - 1, st_.bottom()));
  }

  void clefKeyTime(int x0, bool time = true) {
    // Clef: a G-clef-like glyph (spine, loop, curl, ball).
    const int spineX = x0 + px(1.0 * d_);
    const int t = px(0.22 * d_);
    line({spineX, st_.top() - px(1.6 * d_)}, {spineX, st_.bottom() + px(1.1 * d_)}, t);
    cv::ellipse(s_.symbol_mask, cv::Point(spineX, stepY(5)), cv::Size(px(0.95 * d_), px(1.2 * d_)), 0, 0, 360, 255,
                px(0.3 * d_), cv::LINE_8);
    cv::ellipse(s_.symbol_mask, cv::Point(spineX + px(0.35 * d_), st_.top() - px(1.0 * d_)),
                cv::Size(px(0.4 * d_), px(0.6 * d_)), 0, 180, 450, 255, px(0.25 * d_), cv::LINE_8);
    cv::circle(s_.symbol_mask, cv::Point(spineX - px(0.4 * d_), st_.bottom() + px(1.0 * d_)), px(0.35 * d_), 255,
               cv::FILLED, cv::LINE_8);
    // Key signature: two sharps.
    sharp(x0 + px(3.0 * d_), 0);
    sharp(x0 + px(4.1 * d_), 3);
    if (!time) return;
    // Time signature 4/4.
    const double scale = 1.9 * d_ / 22.0;
    const int tt = std::max(2, px(0.22 * d_));
    const int tx = x0 + px(5.2 * d_);
    cv::putText(s_.symbol_mask, "4", {tx, stepY(4) - px(0.1 * d_)}, cv::FONT_HERSHEY_SIMPLEX, scale, 255, tt,
                cv::LINE_8);
    cv::putText(s_.symbol_mask, "4", {tx, stepY(8) - px(0.1 * d_)}, cv::FONT_HERSHEY_SIMPLEX, scale, 255, tt,
                cv::LINE_8);
  }

  void content(bool clefs, bool symbols, bool time = true) {
    const int x0 = st_.left + px(0.4 * d_);
    if (clefs) clefKeyTime(x0, time);
    if (!symbols) return;
    int x = st_.left + px(clefs ? 7.5 * d_ : 2.0 * d_);
    const int xEnd = st_.right - px(2.5 * d_);
    const int step = px(3.0 * d_);
    int events = 0;
    while (x + step < xEnd) {
      const int kind = rng_.uniform(0, 9);
      const int p = rng_.uniform(-4, 12);
      const bool up = p > 4;
      switch (kind) {
        case 0: case 1: case 2: note(x, p, true, true, up); break;
        case 3: note(x, p, false, true, up); break;
        case 4: note(x, p, false, false, false); break;
        case 5: {
          if (x + 2 * step >= xEnd) { note(x, p, true, true, up); break; }
          const int p2 = std::clamp(p + rng_.uniform(-2, 2), -3, 11);
          const bool dirUp = (p + p2) / 2 > 4;
          cv::Point a = note(x, p, true, true, dirUp);
          cv::Point b = note(x + step, p2, true, true, dirUp);
          // Align stem ends to the beam line.
          const int ey = dirUp ? std::min(a.y, b.y) : std::max(a.y, b.y);
          const int sw = std::max(2, px(0.11 * d_));
          for (cv::Point* e : {&a, &b}) {
            const int top = std::min(e->y, ey), bot = std::max(e->y, ey);
            rect(e->x - sw / 2, top, e->x - sw / 2 + sw - 1, bot);
            e->y = ey;
          }
          beam(a, b, dirUp);
          x += step;
          break;
        }
        case 6: flag(note(x, p, true, true, up), up); break;
        case 7: quarterRest(x); break;
        case 8: {
          const int pp = std::clamp(p, 1, 9);
          if (rng_.uniform(0, 1) == 0) sharp(x - px(1.4 * d_), pp); else flat(x - px(1.3 * d_), pp);
          note(x, pp, true, true, pp > 4);
          break;
        }
        default: wholeRest(x); break;
      }
      x += step;
      if (++events % 4 == 0 && x + step < xEnd) {
        barline(x - px(1.2 * d_), std::max(2, px(0.12 * d_)));
        x += px(0.4 * d_);
      }
    }
    // Final double barline.
    barline(st_.right - px(0.9 * d_), std::max(2, px(0.12 * d_)));
    barline(st_.right - px(0.5 * d_) + 1, px(0.5 * d_));
  }

 private:
  SyntheticScore& s_;
  const SyntheticStaff& st_;
  int d_;
  TestRng& rng_;
};

}  // namespace

SyntheticScore generateScore(const SyntheticScoreOptions& o) {
  SyntheticScore s;
  s.staff_mask = cv::Mat::zeros(o.height, o.width, CV_8UC1);
  s.symbol_mask = cv::Mat::zeros(o.height, o.width, CV_8UC1);
  TestRng rng(o.seed);

  int top = o.first_staff_top;
  for (int i = 0; i < o.staves; ++i) {
    const int d = i < static_cast<int>(o.per_staff_spacing.size()) ? o.per_staff_spacing[static_cast<std::size_t>(i)]
                                                                    : o.spacing;
    SyntheticStaff st;
    st.spacing = d;
    st.thickness = o.thickness;
    st.left = o.margin_left;
    st.right = o.width - o.margin_right - 1;
    for (int l = 0; l < 5; ++l) st.line_top[static_cast<std::size_t>(l)] = top + l * d;
    s.staves.push_back(st);
    const int dist = o.staff_distance > 0 ? o.staff_distance : 10 * d;
    top += dist;
    if (o.grand_staff && i % 2 == 1) top += 3 * d;  // extra space between systems
  }

  // Staff lines.
  for (const auto& st : s.staves) {
    for (int l = 0; l < 5; ++l) {
      std::vector<std::pair<int, int>> gaps;
      for (int g = 0; g < o.gaps_per_line; ++g) {
        const int span = st.right - st.left - o.gap_length;
        const int gx = st.left + (span * (g + 1)) / (o.gaps_per_line + 1) + rng.uniform(-st.spacing, st.spacing);
        gaps.emplace_back(gx, gx + o.gap_length - 1);
      }
      for (int x = st.left; x <= st.right; ++x) {
        bool inGap = false;
        for (auto [a, b] : gaps) inGap |= (x >= a && x <= b);
        if (inGap) continue;
        const int dy = o.waviness > 0 ? static_cast<int>(std::lround(o.waviness * std::sin(2 * kPi * x / 700.0))) : 0;
        const int y0 = st.line_top[static_cast<std::size_t>(l)] + dy;
        for (int y = y0; y < y0 + st.thickness; ++y) {
          if (y >= 0 && y < o.height) s.staff_mask.at<unsigned char>(y, x) = 255;
        }
      }
    }
  }

  if (o.with_title) {
    cv::putText(s.symbol_mask, "Synthetic Etude", {o.width / 2 - 260, std::max(60, o.first_staff_top / 2)},
                cv::FONT_HERSHEY_TRIPLEX, 1.6, 255, 3, cv::LINE_8);
  }

  for (std::size_t i = 0; i < s.staves.size(); ++i) {
    StaffPainter painter(s, s.staves[i], rng);
    painter.content(o.with_clefs, o.with_symbols, o.with_time_signature);
  }

  if (o.grand_staff) {
    for (std::size_t i = 0; i + 1 < s.staves.size(); i += 2) {
      const auto& a = s.staves[i];
      const auto& b = s.staves[i + 1];
      const int d = a.spacing;
      // System barline at the left edge connecting both staves.
      cv::rectangle(s.symbol_mask, cv::Point(a.left, a.top()), cv::Point(a.left + std::max(1, d / 8), b.bottom()), 255,
                    cv::FILLED);
      s.barlines.emplace_back(cv::Point(a.left, a.top()), cv::Point(a.left + std::max(1, d / 8) + 1, b.bottom() + 1));
      // Brace: thick arc left of the system.
      const int mid = (a.top() + b.bottom()) / 2;
      const int half = (b.bottom() - a.top()) / 2;
      cv::ellipse(s.symbol_mask, cv::Point(a.left - d / 2, mid - half / 2), cv::Size(d / 2, half / 2), 0, 90, 270, 255,
                  std::max(2, d / 4));
      cv::ellipse(s.symbol_mask, cv::Point(a.left - d / 2, mid + half / 2), cv::Size(d / 2, half / 2), 0, 90, 270, 255,
                  std::max(2, d / 4));
      // Final system barline spanning both staves.
      cv::rectangle(s.symbol_mask, cv::Point(a.right - std::max(2, d / 8) + 1 - d / 2 - 1, a.top()),
                    cv::Point(a.right - d / 2 - 1, b.bottom()), 255, cv::FILLED);
    }
  }

  cv::Mat ink = s.staff_mask | s.symbol_mask;
  s.image = cv::Mat(o.height, o.width, CV_8UC1, cv::Scalar(255));
  s.image.setTo(0, ink);
  return s;
}

cv::Mat addSaltPepper(const cv::Mat& gray, double fraction, std::uint32_t seed) {
  cv::Mat out = gray.clone();
  TestRng rng(seed);
  const auto n = static_cast<std::size_t>(fraction * static_cast<double>(gray.total()));
  for (std::size_t i = 0; i < n; ++i) {
    const int x = static_cast<int>(rng.next() % static_cast<std::uint32_t>(gray.cols));
    const int y = static_cast<int>(rng.next() % static_cast<std::uint32_t>(gray.rows));
    out.at<unsigned char>(y, x) = (rng.next() & 1) ? 255 : 0;
  }
  return out;
}

cv::Mat addGaussianNoise(const cv::Mat& gray, double sigma, std::uint32_t seed) {
  cv::Mat out(gray.size(), CV_8UC1);
  TestRng rng(seed);
  for (int y = 0; y < gray.rows; ++y) {
    for (int x = 0; x < gray.cols; ++x) {
      // Irwin–Hall approximation of N(0,1): sum of 12 uniforms minus 6.
      double n = -6.0;
      for (int k = 0; k < 12; ++k) n += rng.unit();
      out.at<unsigned char>(y, x) = cv::saturate_cast<unsigned char>(gray.at<unsigned char>(y, x) + sigma * n);
    }
  }
  return out;
}

cv::Mat reduceContrast(const cv::Mat& gray, int ink, int paper) {
  cv::Mat out;
  gray.convertTo(out, CV_8U, (paper - ink) / 255.0, ink);
  return out;
}

cv::Mat addIlluminationGradient(const cv::Mat& gray, int left_paper, int right_paper) {
  cv::Mat out(gray.size(), CV_8UC1);
  for (int x = 0; x < gray.cols; ++x) {
    const double paper = left_paper + (right_paper - left_paper) * x / std::max(1.0, gray.cols - 1.0);
    for (int y = 0; y < gray.rows; ++y) {
      out.at<unsigned char>(y, x) = cv::saturate_cast<unsigned char>(gray.at<unsigned char>(y, x) * paper / 255.0);
    }
  }
  return out;
}

cv::Mat rotateExpand(const cv::Mat& img, double degrees, bool nearest, cv::Scalar border) {
  const cv::Point2f c((img.cols - 1) / 2.0f, (img.rows - 1) / 2.0f);
  cv::Mat m = cv::getRotationMatrix2D(c, degrees, 1.0);
  const cv::Rect2f bbox = cv::RotatedRect(c, cv::Size2f(static_cast<float>(img.cols), static_cast<float>(img.rows)),
                                          static_cast<float>(degrees))
                              .boundingRect2f();
  m.at<double>(0, 2) += bbox.width / 2.0 - c.x;
  m.at<double>(1, 2) += bbox.height / 2.0 - c.y;
  cv::Mat out;
  cv::warpAffine(img, out, m, cv::Size(static_cast<int>(std::ceil(bbox.width)), static_cast<int>(std::ceil(bbox.height))),
                 nearest ? cv::INTER_NEAREST : cv::INTER_LINEAR, cv::BORDER_CONSTANT, border);
  return out;
}

}  // namespace navasync::test
