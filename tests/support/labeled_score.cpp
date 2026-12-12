#include "labeled_score.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include <opencv2/imgproc.hpp>

namespace navasync::test {

namespace {

int iround(double v) { return static_cast<int>(std::lround(v)); }

/// Catmull-Rom interpolation through control points (smooth glyph outlines).
std::vector<cv::Point2d> smooth(const std::vector<cv::Point2d>& p, int samples = 8) {
  if (p.size() < 3) return p;
  std::vector<cv::Point2d> out;
  for (std::size_t i = 0; i + 1 < p.size(); ++i) {
    const cv::Point2d p0 = p[i == 0 ? 0 : i - 1];
    const cv::Point2d p1 = p[i];
    const cv::Point2d p2 = p[i + 1];
    const cv::Point2d p3 = p[std::min(p.size() - 1, i + 2)];
    for (int k = 0; k < samples; ++k) {
      const double t = k / static_cast<double>(samples);
      const double t2 = t * t, t3 = t2 * t;
      out.push_back(0.5 * ((2 * p1) + (-p0 + p2) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t2 +
                           (-p0 + 3 * p1 - 3 * p2 + p3) * t3));
    }
  }
  out.push_back(p.back());
  return out;
}

}  // namespace

// --- styles -------------------------------------------------------------------

GlyphStyle glyphStyle(int variant) {
  GlyphStyle s;
  s.variant = variant;
  if (variant == 1) {  // rounder, heavier engraving
    s.head_a = 0.6;
    s.head_b = 0.45;
    s.head_angle = -14;
    s.whole_a = 0.88;
    s.whole_b = 0.5;
    s.stem_w = 0.13;
    s.stem_len = 3.5;
    s.beam_t = 0.55;
    s.beam_gap = 0.22;
    s.flag_t = 0.3;
    s.clef_stroke = 0.26;
    s.rest_stroke = 0.34;
    s.rest_w = 1.3;
  } else if (variant == 2) {  // narrow, slanted, lighter engraving
    s.head_a = 0.66;
    s.head_b = 0.39;
    s.head_angle = -27;
    s.whole_a = 0.78;
    s.whole_b = 0.44;
    s.stem_w = 0.09;
    s.stem_len = 3.25;
    s.beam_t = 0.46;
    s.beam_gap = 0.28;
    s.flag_t = 0.23;
    s.clef_stroke = 0.18;
    s.rest_stroke = 0.26;
    s.rest_w = 1.1;
  }
  return s;
}

std::vector<const GtSymbol*> LabeledScore::of(GtKind kind, std::string_view subtype) const {
  std::vector<const GtSymbol*> out;
  for (const auto& s : symbols) {
    if (s.kind == kind && (subtype.empty() || s.subtype == subtype)) out.push_back(&s);
  }
  return out;
}

// --- local drawing canvas -----------------------------------------------------

/// Draws one symbol into a local canvas so that its exact pixel bounding box
/// is known before it is merged into the page.
struct LabeledScoreBuilder::Ink {
  cv::Mat m;
  cv::Point off;

  Ink(cv::Point2d anchor, int radius)
      : m(cv::Mat::zeros(2 * radius + 1, 2 * radius + 1, CV_8UC1)),
        off(iround(anchor.x) - radius, iround(anchor.y) - radius) {}

  [[nodiscard]] cv::Point L(cv::Point2d p) const { return {iround(p.x) - off.x, iround(p.y) - off.y}; }
  std::vector<cv::Point> L(const std::vector<cv::Point2d>& pts) const {
    std::vector<cv::Point> out;
    for (const auto& p : pts) out.push_back(L(p));
    return out;
  }
  void ellipse(cv::Point2d c, double a, double b, double angle, int value = 255) {
    cv::ellipse(m, L(c), cv::Size(std::max(1, iround(a)), std::max(1, iround(b))), angle, 0, 360, value, cv::FILLED,
                cv::LINE_8);
  }
  void rect(double x0, double y0, double x1, double y1) {  // inclusive
    cv::rectangle(m, L({x0, y0}), L({x1, y1}), 255, cv::FILLED, cv::LINE_8);
  }
  void line(cv::Point2d a, cv::Point2d b, double t) {
    cv::line(m, L(a), L(b), 255, std::max(1, iround(t)), cv::LINE_8);
  }
  void poly(const std::vector<cv::Point2d>& pts, double t) {
    cv::polylines(m, L(pts), false, 255, std::max(1, iround(t)), cv::LINE_8);
  }
  void fill(const std::vector<cv::Point2d>& pts) {
    std::vector<std::vector<cv::Point>> polys{L(pts)};
    cv::fillPoly(m, polys, 255, cv::LINE_8);
  }
  void circle(cv::Point2d c, double r) { cv::circle(m, L(c), std::max(1, iround(r)), 255, cv::FILLED, cv::LINE_8); }
};

// --- builder ------------------------------------------------------------------

LabeledScoreBuilder::LabeledScoreBuilder(const LabeledScoreOptions& o) : o_(o), style_(glyphStyle(o.style)) {
  symbol_mask_ = cv::Mat::zeros(o.height, o.width, CV_8UC1);
  int top = o.first_staff_top;
  for (int i = 0; i < o.staves; ++i) {
    SyntheticStaff st;
    st.spacing = o.spacing;
    st.thickness = o.thickness;
    st.left = o.margin_left;
    st.right = o.width - o.margin_right - 1;
    for (int l = 0; l < 5; ++l) st.line_top[static_cast<std::size_t>(l)] = top + l * o.spacing;
    staves_.push_back(st);
    top += o.staff_distance > 0 ? o.staff_distance : 11 * o.spacing;
    if (o.grand_staff && i % 2 == 1) top += 3 * o.spacing;
  }
}

double LabeledScoreBuilder::stepY(int staff, double step) const {
  const auto& st = this->staff(staff);
  return st.lineCenter(0) + step * st.spacing / 2.0;
}

int LabeledScoreBuilder::add(GtSymbol s, const Ink& ink) {
  std::vector<cv::Point> nz;
  cv::findNonZero(ink.m, nz);
  if (nz.empty()) throw std::logic_error("labeled score: empty glyph " + s.subtype);
  cv::Rect box = cv::boundingRect(nz) + ink.off;
  const cv::Rect page(0, 0, o_.width, o_.height);
  // Merge into the page (clipped).
  const cv::Rect local(ink.off, ink.m.size());
  const cv::Rect inter = local & page;
  if (inter.area() > 0) {
    cv::Mat dst = symbol_mask_(inter);
    cv::bitwise_or(dst, ink.m(inter - ink.off), dst);
  }
  s.box = box & page;
  if (s.center == cv::Point2d()) s.center = {s.box.x + (s.box.width - 1) / 2.0, s.box.y + (s.box.height - 1) / 2.0};
  s.id = static_cast<int>(symbols_.size());
  symbols_.push_back(std::move(s));
  return symbols_.back().id;
}

double LabeledScoreBuilder::headHalfWidth(int staff, const std::string& head) const {
  const double dd = d(staff);
  if (head == "whole") return style_.whole_a * dd;
  const double a = style_.head_a * dd, b = style_.head_b * dd;
  const double th = style_.head_angle * CV_PI / 180.0;
  return 1.0 / std::sqrt(std::cos(th) * std::cos(th) / (a * a) + std::sin(th) * std::sin(th) / (b * b));
}

void LabeledScoreBuilder::ledgers(int staff, double x0, double x1, const std::vector<int>& steps) {
  const auto& st = this->staff(staff);
  int minStep = 0, maxStep = 8;
  for (int s : steps) {
    minStep = std::min(minStep, s);
    maxStep = std::max(maxStep, s);
  }
  auto draw = [&](int q) {
    const double y = st.line_top[0] + q * st.spacing / 2.0;  // line top row for step q
    Ink ink({(x0 + x1) / 2, y}, iround(x1 - x0) + 4);
    ink.rect(x0, y, x1, y + st.thickness - 1);
    GtSymbol g;
    g.kind = GtKind::kOther;
    g.subtype = "ledger";
    g.staff = staff;
    add(g, ink);
  };
  for (int q = -2; q >= minStep; q -= 2) draw(q);
  for (int q = 10; q <= maxStep; q += 2) draw(q);
}

int LabeledScoreBuilder::drawHead(int staff, double cx, int step, const std::string& head) {
  const double dd = d(staff);
  const double cy = stepY(staff, step);
  Ink ink({cx, cy}, iround(2 * dd));
  const auto& s = style_;
  if (head == "whole") {
    ink.ellipse({cx, cy}, s.whole_a * dd, s.whole_b * dd, 0);
    const double holeAngle = s.variant == 1 ? 45 : s.variant == 2 ? 62 : 58;
    ink.ellipse({cx, cy}, 0.34 * dd, 0.22 * dd, holeAngle, 0);
  } else {
    ink.ellipse({cx, cy}, s.head_a * dd, s.head_b * dd, s.head_angle);
    if (head == "half") ink.ellipse({cx, cy}, s.head_a * dd * 0.74, s.head_b * dd * 0.42, s.head_angle - 12, 0);
  }
  GtSymbol g;
  g.kind = GtKind::kNotehead;
  g.subtype = head;
  g.staff = staff;
  g.center = {cx, cy};
  g.reference_step = step;
  return add(g, ink);
}

int LabeledScoreBuilder::chord(int staff, int x, std::vector<int> steps, const std::string& head, int dir, int flags,
                               double stem_len) {
  const double dd = d(staff);
  const auto& s = style_;
  std::sort(steps.begin(), steps.end());
  const double hw = headHalfWidth(staff, head);
  const int sw = std::max(2, iround(s.stem_w * dd));
  if (head == "whole" || dir == 0) {
    ledgers(staff, x - hw - 0.4 * dd, x + hw + 0.4 * dd, steps);
    int last = -1;
    for (int st : steps) last = drawHead(staff, x, st, head);
    return last;
  }
  const bool up = dir > 0;
  // Stem columns: up = right edge of the (normal) heads, down = left edge.
  const double sx1 = up ? x + hw : x - hw + sw - 1;
  const double sx0 = sx1 - sw + 1;
  const double sxc = (sx0 + sx1) / 2.0;
  // Head x: seconds go to the other side of the stem.
  std::vector<double> cxs(steps.size(), x);
  if (up) {
    for (std::size_t i = steps.size() - 1; i-- > 0;) {  // from the bottom note up
      if (steps[i + 1] - steps[i] == 1 && cxs[i + 1] == x) cxs[i] = x + 2 * hw - sw;
    }
  } else {
    for (std::size_t i = 1; i < steps.size(); ++i) {
      if (steps[i] - steps[i - 1] == 1 && cxs[i - 1] == x) cxs[i] = x - 2 * hw + sw;
    }
  }
  double minX = x - hw, maxX = x + hw;
  for (double c : cxs) {
    minX = std::min(minX, c - hw);
    maxX = std::max(maxX, c + hw);
  }
  ledgers(staff, minX - 0.4 * dd, maxX + 0.4 * dd, steps);
  std::vector<int> heads;
  for (std::size_t i = 0; i < steps.size(); ++i) heads.push_back(drawHead(staff, cxs[i], steps[i], head));

  const double baseY = stepY(staff, up ? steps.back() : steps.front());  // head end
  const double farY = stepY(staff, up ? steps.front() : steps.back());
  double len = stem_len > 0 ? stem_len : s.stem_len + 0.7 * std::max(0, flags - 1);
  double tipY = up ? farY - len * dd : farY + len * dd;
  const double mid = stepY(staff, 4);
  if (up) tipY = std::min(tipY, mid);
  else tipY = std::max(tipY, mid);

  Ink stemInk({sxc, (baseY + tipY) / 2}, iround(std::abs(baseY - tipY) / 2 + 2 * dd));
  stemInk.rect(sx0, std::min(baseY, tipY), sx1, std::max(baseY, tipY));
  GtSymbol st;
  st.kind = GtKind::kStem;
  st.subtype = up ? "up" : "down";
  st.staff = staff;
  st.links = heads;
  st.p0 = {sxc, baseY};
  st.p1 = {sxc, tipY};
  const int stemId = add(st, stemInk);
  for (int h : heads) symbols_[static_cast<std::size_t>(h)].links.push_back(stemId);

  if (flags > 0) {
    const double dirY = up ? 1.0 : -1.0;
    Ink f({sx1, tipY + dirY * 1.5 * dd}, iround(4 * dd));
    for (int k = 0; k < flags; ++k) {
      const double y0 = tipY + dirY * k * 0.8 * dd;
      const bool last = k == flags - 1;
      auto P = [&](double ux, double uy) { return cv::Point2d(sx1 + ux * dd, y0 + dirY * uy * dd); };
      if (s.variant == 1) {
        f.fill({P(-0.05, 0), P(0.85, 1.1), P(0.75, last ? 2.0 : 1.4), P(0.55, last ? 1.5 : 1.15), P(-0.05, 0.6)});
      } else if (last) {
        f.poly(smooth({P(0, 0.1), P(0.38, 0.6), P(0.72, 1.15), P(0.75, 1.7), P(0.55, 2.25)}), s.flag_t * dd);
      } else {
        f.poly(smooth({P(0, 0.1), P(0.42, 0.62), P(0.75, 1.15), P(0.8, 1.5)}), s.flag_t * dd);
      }
    }
    GtSymbol g;
    g.kind = GtKind::kFlag;
    g.subtype = "flag";
    g.staff = staff;
    g.level = flags;
    g.links = {stemId};
    const int fid = add(g, f);
    (void)fid;
  }
  return stemId;
}

std::vector<int> LabeledScoreBuilder::beamGroup(int staff, const std::vector<int>& xs, const std::vector<int>& steps,
                                                const std::vector<int>& beams, int dir, double slope) {
  const double dd = d(staff);
  const auto& s = style_;
  const std::size_t n = xs.size();
  if (dir == 0) {
    double mean = 0;
    for (int st : steps) mean += st;
    dir = mean / static_cast<double>(n) > 4 ? 1 : -1;
  }
  const bool up = dir > 0;
  const double hw = headHalfWidth(staff, "filled");
  const int sw = std::max(2, iround(s.stem_w * dd));
  int maxBeams = 1;
  for (int b : beams) maxBeams = std::max(maxBeams, b);
  const double minLen = (2.7 + 0.75 * (maxBeams - 1)) * dd;

  std::vector<double> sx0(n), sx1(n), sxc(n), hy(n);
  for (std::size_t i = 0; i < n; ++i) {
    sx1[i] = up ? xs[i] + hw : xs[i] - hw + sw - 1;
    sx0[i] = sx1[i] - sw + 1;
    sxc[i] = (sx0[i] + sx1[i]) / 2;
    hy[i] = stepY(staff, steps[i]);
  }
  // Beam outer edge: line through the natural tips, slope limited, then moved
  // away from the heads until every stem is long enough.
  const double len = s.stem_len * dd;
  double k = slope;
  if (k == 0.0 && n > 1) {
    const double t0 = up ? hy.front() - len : hy.front() + len;
    const double t1 = up ? hy.back() - len : hy.back() + len;
    k = std::clamp((t1 - t0) / (sxc.back() - sxc.front()), -0.18, 0.18);
  }
  double y0 = up ? hy.front() - len : hy.front() + len;
  auto lineY = [&](double x) { return y0 + k * (x - sxc.front()); };
  for (std::size_t i = 0; i < n; ++i) {
    if (up) y0 += std::min(0.0, (hy[i] - minLen) - lineY(sxc[i]));
    else y0 += std::max(0.0, (hy[i] + minLen) - lineY(sxc[i]));
  }

  ledgers(staff, xs.front() - hw - 0.4 * dd, xs.front() + hw + 0.4 * dd, {steps.front()});
  std::vector<int> stems;
  for (std::size_t i = 0; i < n; ++i) {
    if (i > 0) ledgers(staff, xs[i] - hw - 0.4 * dd, xs[i] + hw + 0.4 * dd, {steps[i]});
    const int h = drawHead(staff, xs[i], steps[i], "filled");
    const double tip = lineY(sxc[i]);
    Ink stemInk({sxc[i], (hy[i] + tip) / 2}, iround(std::abs(hy[i] - tip) / 2 + 2 * dd));
    stemInk.rect(sx0[i], std::min(hy[i], tip), sx1[i], std::max(hy[i], tip));
    GtSymbol st;
    st.kind = GtKind::kStem;
    st.subtype = up ? "up" : "down";
    st.staff = staff;
    st.links = {h};
    st.p0 = {sxc[i], hy[i]};
    st.p1 = {sxc[i], tip};
    const int sid = add(st, stemInk);
    symbols_[static_cast<std::size_t>(h)].links.push_back(sid);
    stems.push_back(sid);
  }

  const double bt = s.beam_t * dd;
  const double inward = up ? 1.0 : -1.0;  // from the tip towards the heads
  auto drawBeam = [&](double xa, double xb, int level, std::vector<int> links, bool hook) {
    const double off = (level - 1) * (bt + s.beam_gap * dd);
    const double ya = lineY(xa) + inward * off, yb = lineY(xb) + inward * off;
    const double cx = (xa + xb) / 2, cy = (ya + yb) / 2;
    Ink ink({cx, cy}, iround(std::abs(xb - xa) / 2 + 3 * dd));
    ink.fill({{xa, ya}, {xb, yb}, {xb, yb + inward * (bt - 1)}, {xa, ya + inward * (bt - 1)}});
    GtSymbol g;
    g.kind = GtKind::kBeam;
    g.subtype = "beam";
    g.staff = staff;
    g.level = level;
    g.hook = hook;
    g.links = std::move(links);
    g.p0 = {xa, ya + inward * (bt - 1) / 2};
    g.p1 = {xb, yb + inward * (bt - 1) / 2};
    add(g, ink);
  };
  for (int level = 1; level <= maxBeams; ++level) {
    std::size_t i = 0;
    while (i < n) {
      if (beams[i] < level) {
        ++i;
        continue;
      }
      std::size_t j = i;
      while (j + 1 < n && beams[j + 1] >= level) ++j;
      if (j > i) {
        std::vector<int> links(stems.begin() + static_cast<long>(i), stems.begin() + static_cast<long>(j) + 1);
        drawBeam(sx0[i], sx1[j], level, links, false);
      } else {
        const bool right = i + 1 < n;  // hook towards the next note, else the previous
        const double hl = 1.1 * dd;
        if (right) drawBeam(sx0[i], sx1[i] + hl, level, {stems[i]}, true);
        else drawBeam(sx0[i] - hl, sx1[i], level, {stems[i]}, true);
      }
      i = j + 1;
    }
  }
  return stems;
}

int LabeledScoreBuilder::rest(int staff, int x, const std::string& type, int offset) {
  const double dd = d(staff);
  const auto& st = this->staff(staff);
  const auto& s = style_;
  GtSymbol g;
  g.kind = GtKind::kRest;
  g.subtype = type;
  g.staff = staff;
  Ink ink({static_cast<double>(x), stepY(staff, 4 + offset)}, iround(6 * dd));
  auto Y = [&](double step) { return stepY(staff, step + offset); };
  if (type == "whole" || type == "half") {
    const int line = (type == "whole" ? 2 : 4) + offset;  // anchor line step
    g.reference_step = line;
    const double lineTop = st.line_top[0] + line * dd / 2.0;
    const double h = (s.variant == 1 ? 0.55 : s.variant == 2 ? 0.45 : 0.5) * dd;
    const double hw = s.rest_w * dd / 2;
    if (type == "whole") ink.rect(x - hw, lineTop + st.thickness, x + hw, lineTop + st.thickness + h - 1);
    else ink.rect(x - hw, lineTop - h, x + hw, lineTop - 1);
    if (line < 0 || line > 8) {  // ledger line outside the staff
      Ink l({static_cast<double>(x), lineTop}, iround(2 * dd));
      l.rect(x - hw - 0.35 * dd, lineTop, x + hw + 0.35 * dd, lineTop + st.thickness - 1);
      GtSymbol lg;
      lg.kind = GtKind::kOther;
      lg.subtype = "ledger";
      lg.staff = staff;
      add(lg, l);
    }
  } else if (type == "quarter") {
    g.reference_step = 4 + offset;
    const double m = Y(4);
    auto P = [&](double ux, double uy) { return cv::Point2d(x + ux * dd, m + uy * dd); };
    if (s.variant == 1) {
      ink.poly({P(-0.25, -1.5), P(0.35, -0.7), P(-0.2, -0.05), P(0.35, 0.7), P(-0.05, 1.1)}, 0.34 * dd);
      ink.poly(smooth({P(-0.05, 1.1), P(-0.38, 1.45), P(-0.15, 1.85)}), 0.26 * dd);
    } else if (s.variant == 2) {
      ink.poly({P(-0.3, -1.4), P(0.3, -0.6), P(-0.25, 0.05), P(0.3, 0.75), P(-0.15, 1.25)}, 0.26 * dd);
      ink.poly(smooth({P(-0.15, 1.25), P(-0.4, 1.55), P(-0.1, 1.9)}), 0.2 * dd);
    } else {
      ink.poly({P(-0.3, -1.4), P(0.3, -0.6), P(-0.3, 0.1), P(0.3, 0.8), P(-0.2, 1.3)}, s.rest_stroke * dd);
    }
  } else {
    const int hooks = type == "eighth" ? 1 : type == "sixteenth" ? 2 : 3;
    std::vector<double> hookSteps = hooks == 1 ? std::vector<double>{3} : hooks == 2 ? std::vector<double>{3, 5}
                                                                                     : std::vector<double>{1, 3, 5};
    g.reference_step = 4 + offset;
    const double yTop = Y(hookSteps.front()) - 0.3 * dd;
    const double yBot = Y(hookSteps.back() + 4.0);
    const double xTop = x + 0.4 * dd;
    auto spineX = [&](double y) { return xTop - 0.25 * (y - yTop); };
    const double spineT = (s.variant == 1 ? 0.15 : s.variant == 2 ? 0.11 : 0.13) * dd;
    ink.line({xTop, yTop}, {spineX(yBot), yBot}, spineT);
    const double r = (s.variant == 1 ? 0.25 : s.variant == 2 ? 0.2 : 0.22) * dd;
    for (double hs : hookSteps) {
      const double yk = Y(hs);
      const cv::Point2d dot(spineX(yk) - 0.62 * dd, yk + 0.05 * dd);
      ink.circle(dot, r);
      ink.poly(smooth({dot, {dot.x + 0.3 * dd, yk + 0.22 * dd}, {spineX(yk - 0.25 * dd), yk - 0.25 * dd}}), spineT);
    }
  }
  return add(g, ink);
}

int LabeledScoreBuilder::clef(int staff, int x, const std::string& type, double scale) {
  const double dd = d(staff) * scale;
  const auto& s = style_;
  int ref = 0;
  char shape = 'G';
  if (type == "treble") ref = 6;
  else if (type == "french_violin") ref = 8;
  else if (type == "bass") { ref = 2; shape = 'F'; }
  else if (type == "baritone_f") { ref = 4; shape = 'F'; }
  else if (type == "alto") { ref = 4; shape = 'C'; }
  else if (type == "tenor") { ref = 2; shape = 'C'; }
  else if (type == "soprano") { ref = 8; shape = 'C'; }
  else throw std::invalid_argument("unknown clef " + type);
  const double yr = stepY(staff, ref);
  Ink ink({static_cast<double>(x), yr}, iround(7 * dd));
  const double slant = s.variant == 2 ? -0.08 : 0.0;
  const double xs = s.variant == 1 ? 1.12 : 1.0;
  const double stroke = s.clef_stroke * dd;
  if (shape == 'G') {
    auto P = [&](double ux, double uy) { return cv::Point2d(x + (1.0 + ux * xs + slant * uy) * dd, yr + uy * dd); };
    std::vector<cv::Point2d> body{P(0.25, -4.6), P(0.55, -4.15), P(0.55, -3.55), P(0.2, -2.95), P(-0.35, -2.3),
                                  P(-0.8, -1.45), P(-0.85, -0.45), P(-0.5, 0.35), P(0.05, 0.7), P(0.62, 0.55),
                                  P(0.9, 0.0), P(0.7, -0.5), P(0.2, -0.65), P(-0.2, -0.35), P(-0.15, 0.05)};
    ink.poly(smooth(body), stroke);
    ink.poly(smooth({P(-0.8, -1.45), P(-0.85, -0.45), P(-0.5, 0.35), P(0.05, 0.7)}), stroke * 1.6);
    ink.poly(smooth({P(0.25, -4.6), P(0.12, -1.5), P(0.0, 1.5), P(-0.05, 2.6), P(-0.25, 2.95), P(-0.6, 2.9)}),
             stroke * 0.8);
    ink.circle(P(-0.5, 2.55), 0.3 * dd);
  } else if (shape == 'F') {
    auto P = [&](double ux, double uy) { return cv::Point2d(x + (0.35 + ux * xs + slant * uy) * dd, yr + uy * dd); };
    ink.circle(P(0, 0), (s.variant == 1 ? 0.36 : s.variant == 2 ? 0.3 : 0.33) * dd);
    ink.poly(smooth({P(-0.1, -0.3), P(0.35, -0.62), P(0.95, -0.68), P(1.45, -0.35), P(1.62, 0.3), P(1.42, 1.25),
                     P(0.9, 2.15), P(0.1, 2.95)}),
             stroke * 1.2);
    ink.circle(P(2.05, -0.5), 0.15 * dd);
    ink.circle(P(2.05, 0.5), 0.15 * dd);
  } else {
    auto P = [&](double ux, double uy) { return cv::Point2d(x + ux * xs * dd, yr + uy * dd); };
    ink.rect(P(0, -2.0).x, P(0, -2.0).y, P(0.42, 2.0).x, P(0.42, 2.0).y);
    ink.rect(P(0.58, -2.0).x, P(0.58, -2.0).y, P(0.7, 2.0).x, P(0.7, 2.0).y);
    for (double sg : {-1.0, 1.0}) {
      ink.poly(smooth({P(0.7, 0), P(0.95, 0.35 * sg), P(1.15, 0.9 * sg), P(1.45, 1.75 * sg), P(1.95, 1.95 * sg),
                       P(2.3, 1.55 * sg), P(2.25, 1.0 * sg), P(1.95, 0.85 * sg)}),
               stroke);
      ink.circle(P(1.92, 1.08 * sg), 0.24 * dd);
    }
  }
  GtSymbol g;
  g.kind = GtKind::kClef;
  g.subtype = type;
  g.staff = staff;
  g.reference_step = ref;
  g.small = scale < 0.95;
  return add(g, ink);
}

int LabeledScoreBuilder::barline(int staff, int x, int width, int span) {
  const auto& a = this->staff(staff);
  const auto& b = this->staff(std::min(staffCount() - 1, staff + span - 1));
  const int w = width > 0 ? width : std::max(2, iround(0.12 * a.spacing));
  Ink ink({static_cast<double>(x), (a.top() + b.bottom()) / 2.0}, (b.bottom() - a.top()) / 2 + w + 4);
  ink.rect(x, a.top(), x + w - 1, b.bottom());
  GtSymbol g;
  g.subtype = "barline";
  g.staff = staff;
  return add(g, ink);
}

// Typed barlines (step 12) ------------------------------------------------------

namespace {
/// Heavy flags of the lines of a barline type, left to right.
std::vector<bool> barlinePattern(const std::string& type) {
  if (type == "double") return {false, false};
  if (type == "final" || type == "end_repeat") return {false, true};
  if (type == "start_repeat") return {true, false};
  if (type == "end_start_repeat") return {false, true, false};
  return {false};
}
}  // namespace

int LabeledScoreBuilder::typedBarlineWidth(int staff, const std::string& type, double thin) const {
  const double dd = d(staff);
  const int t = std::max(2, iround((thin > 0 ? thin : 0.12) * dd));
  const int h = std::max(t + 2, iround(0.5 * dd));
  const int g = std::max(2, iround(0.4 * dd));
  int w = 0;
  const auto pat = barlinePattern(type);
  for (std::size_t i = 0; i < pat.size(); ++i) w += (pat[i] ? h : t) + (i + 1 < pat.size() ? g : 0);
  return w;
}

int LabeledScoreBuilder::typedBarline(int staff, int x, const std::string& type, int span, bool interrupted,
                                      double thin) {
  const int last = std::min(staffCount() - 1, staff + span - 1);
  const auto& a = this->staff(staff);
  const auto& b = this->staff(last);
  const double dd = d(staff);
  const int t = std::max(2, iround((thin > 0 ? thin : 0.12) * dd));
  const int h = std::max(t + 2, iround(0.5 * dd));
  const int g = std::max(2, iround(0.4 * dd));
  const int w = typedBarlineWidth(staff, type, thin);
  Ink ink({x + w / 2.0, (a.top() + b.bottom()) / 2.0}, (b.bottom() - a.top()) / 2 + w + 4);
  int cx = x;
  for (bool heavy : barlinePattern(type)) {
    const int lw = heavy ? h : t;
    if (interrupted) {
      for (int s = staff; s <= last; ++s) ink.rect(cx, this->staff(s).top(), cx + lw - 1, this->staff(s).bottom());
    } else {
      ink.rect(cx, a.top(), cx + lw - 1, b.bottom());
    }
    cx += lw + g;
  }
  GtSymbol gs;
  gs.subtype = "barline";
  gs.barline_type = type;
  gs.staff = staff;
  gs.last_staff = last;
  const int id = add(gs, ink);
  const bool left = type == "end_repeat" || type == "end_start_repeat";
  const bool right = type == "start_repeat" || type == "end_start_repeat";
  const double r = 0.24 * dd;
  for (int s = staff; s <= last; ++s) {
    for (int side : {-1, +1}) {
      if ((side < 0 && !left) || (side > 0 && !right)) continue;
      const double dx = side < 0 ? x - 0.45 * dd - r : x + w - 1 + 0.45 * dd + r;
      for (int step : {3, 5}) {
        const cv::Point2d c(dx, stepY(s, step));
        Ink dot(c, iround(r) + 2);
        dot.circle(c, r);
        GtSymbol gd;
        gd.subtype = "repeat_dot";
        gd.staff = s;
        gd.links = {id};
        add(gd, dot);
      }
    }
  }
  return id;
}

int LabeledScoreBuilder::augmentationDot(int staff, int head_x, int step) {
  const double dd = d(staff);
  // Dots of notes on a line sit in the space above.
  const int s = step % 2 == 0 ? step - 1 : step;
  const cv::Point2d c(head_x + headHalfWidth(staff, "filled") + 0.5 * dd, stepY(staff, s));
  Ink ink(c, iround(0.3 * dd) + 2);
  ink.circle(c, 0.2 * dd);
  GtSymbol g;
  g.subtype = "augmentation_dot";
  g.staff = staff;
  return add(g, ink);
}

int LabeledScoreBuilder::staccato(int staff, int head_x, int step, bool above) {
  const double dd = d(staff);
  const cv::Point2d c(head_x, stepY(staff, step + (above ? -2.2 : 2.2)));
  Ink ink(c, iround(0.3 * dd) + 2);
  ink.circle(c, 0.17 * dd);
  GtSymbol g;
  g.subtype = "staccato";
  g.staff = staff;
  return add(g, ink);
}

// Accidentals: three engravings (variant 0 light/classic, 1 heavy and
// wide, 2 narrow and slanted), drawn procedurally.

int LabeledScoreBuilder::sharp(int staff, int cx, int p) {
  const double dd = d(staff);
  const double y = stepY(staff, p);
  const int v = style_.variant;
  Ink ink({static_cast<double>(cx), y}, iround(3 * dd));
  const double t = std::max(2.0, (v == 1 ? 0.13 : v == 2 ? 0.09 : 0.1) * dd);
  const double sx = v == 2 ? 0.05 : 0.0;  // slant of the vertical strokes
  const double half = v == 1 ? 0.24 : v == 2 ? 0.2 : 0.22;
  ink.line({cx - half * dd + sx * dd, y - 1.3 * dd}, {cx - half * dd - sx * dd, y + 1.4 * dd}, t);
  ink.line({cx + half * dd + sx * dd, y - 1.4 * dd}, {cx + half * dd - sx * dd, y + 1.3 * dd}, t);
  const double bt = (v == 1 ? 0.4 : v == 2 ? 0.26 : 0.3) * dd;
  const double bw = (v == 1 ? 0.52 : v == 2 ? 0.5 : 0.55) * dd;
  const double rise = (v == 1 ? 0.12 : 0.15) * dd;
  for (double oy : {-0.4, 0.45}) {
    const double yy = y + oy * dd;
    ink.fill({{cx - bw, yy + rise}, {cx + bw, yy - rise}, {cx + bw, yy - rise + bt}, {cx - bw, yy + rise + bt}});
  }
  GtSymbol g;
  g.kind = GtKind::kAccidental;
  g.subtype = "sharp";
  g.staff = staff;
  return add(g, ink);
}

namespace {

/// A flat whose stem is at x (bowl centre at y).
void drawFlatGlyph(cv::Mat& m, cv::Point2d stemTop, cv::Point2d stemBottom, cv::Point2d bowl, double dd, int v) {
  auto P = [](cv::Point2d p) { return cv::Point(static_cast<int>(std::lround(p.x)), static_cast<int>(std::lround(p.y))); };
  cv::line(m, P(stemTop), P(stemBottom), 255, std::max(1, static_cast<int>(std::lround(std::max(2.0, (v == 1 ? 0.13 : 0.1) * dd)))),
           cv::LINE_8);
  const double a = (v == 1 ? 0.6 : v == 2 ? 0.5 : 0.55) * dd, b = (v == 1 ? 0.42 : v == 2 ? 0.36 : 0.38) * dd;
  const double angle = v == 1 ? -25 : v == 2 ? -38 : -30;
  const int t = std::max(1, static_cast<int>(std::lround((v == 1 ? 0.26 : v == 2 ? 0.17 : 0.2) * dd)));
  cv::ellipse(m, P(bowl), cv::Size(static_cast<int>(std::lround(a)), static_cast<int>(std::lround(b))), angle, -110, 110, 255,
              t, cv::LINE_8);
}

}  // namespace

int LabeledScoreBuilder::flat(int staff, int cx, int p) {
  const double dd = d(staff);
  const double y = stepY(staff, p);
  Ink ink({static_cast<double>(cx), y}, iround(3 * dd));
  const double top = style_.variant == 1 ? 1.9 : style_.variant == 2 ? 2.1 : 2.0;
  drawFlatGlyph(ink.m, ink.L({cx - 0.3 * dd, y - top * dd}), ink.L({cx - 0.3 * dd, y + 0.4 * dd}),
                ink.L({cx - 0.3 * dd, static_cast<double>(y)}), dd, style_.variant);
  GtSymbol g;
  g.kind = GtKind::kAccidental;
  g.subtype = "flat";
  g.staff = staff;
  return add(g, ink);
}

int LabeledScoreBuilder::doubleFlat(int staff, int cx, int p) {
  const double dd = d(staff);
  const double y = stepY(staff, p);
  Ink ink({static_cast<double>(cx), y}, iround(3 * dd));
  const double top = style_.variant == 1 ? 1.9 : 2.0;
  for (double ox : {-0.62, 0.05}) {
    drawFlatGlyph(ink.m, ink.L({cx + ox * dd, y - top * dd}), ink.L({cx + ox * dd, y + 0.4 * dd}),
                  ink.L({cx + ox * dd, static_cast<double>(y)}), dd, style_.variant);
  }
  GtSymbol g;
  g.kind = GtKind::kAccidental;
  g.subtype = "double_flat";
  g.staff = staff;
  return add(g, ink);
}

int LabeledScoreBuilder::natural(int staff, int cx, int p) {
  const double dd = d(staff);
  const double y = stepY(staff, p);
  const int v = style_.variant;
  Ink ink({static_cast<double>(cx), y}, iround(3 * dd));
  const double t = std::max(2.0, (v == 1 ? 0.13 : v == 2 ? 0.09 : 0.1) * dd);
  const double half = v == 1 ? 0.28 : v == 2 ? 0.22 : 0.25;
  ink.line({cx - half * dd, y - 1.4 * dd}, {cx - half * dd, y + 0.55 * dd}, t);
  ink.line({cx + half * dd, y - 0.55 * dd}, {cx + half * dd, y + 1.4 * dd}, t);
  const double bt = (v == 1 ? 0.34 : v == 2 ? 0.24 : 0.28) * dd;
  for (double oy : {-0.45, 0.3}) {
    const double yy = y + oy * dd;
    ink.fill({{cx - half * dd, yy + 0.1 * dd}, {cx + half * dd, yy - 0.1 * dd}, {cx + half * dd, yy - 0.1 * dd + bt},
              {cx - half * dd, yy + 0.1 * dd + bt}});
  }
  GtSymbol g;
  g.kind = GtKind::kAccidental;
  g.subtype = "natural";
  g.staff = staff;
  return add(g, ink);
}

int LabeledScoreBuilder::doubleSharp(int staff, int cx, int p) {
  const double dd = d(staff);
  const double y = stepY(staff, p);
  const int v = style_.variant;
  Ink ink({static_cast<double>(cx), y}, iround(2 * dd));
  const double r = (v == 1 ? 0.48 : v == 2 ? 0.42 : 0.45) * dd;
  const double t = std::max(2.0, (v == 1 ? 0.2 : 0.15) * dd);
  ink.line({cx - r, y - r}, {cx + r, y + r}, t);
  ink.line({cx - r, y + r}, {cx + r, y - r}, t);
  const double e = (v == 1 ? 0.2 : v == 2 ? 0.14 : 0.16) * dd;
  for (double ox : {-1.0, 1.0}) {
    for (double oy : {-1.0, 1.0}) {
      if (v == 2) ink.circle({cx + ox * r, y + oy * r}, e);
      else ink.rect(cx + ox * r - e, y + oy * r - e, cx + ox * r + e, y + oy * r + e);
    }
  }
  GtSymbol g;
  g.kind = GtKind::kAccidental;
  g.subtype = "double_sharp";
  g.staff = staff;
  return add(g, ink);
}

int LabeledScoreBuilder::accidental(int staff, int x, int step, const std::string& type) {
  if (type == "sharp") return sharp(staff, x, step);
  if (type == "flat") return flat(staff, x, step);
  if (type == "natural") return natural(staff, x, step);
  if (type == "double_sharp") return doubleSharp(staff, x, step);
  if (type == "double_flat") return doubleFlat(staff, x, step);
  throw std::logic_error("labeled score: unknown accidental " + type);
}

void LabeledScoreBuilder::linkAccidental(int acc, int head) {
  symbols_[static_cast<std::size_t>(acc)].links.push_back(head);
}

void LabeledScoreBuilder::markKeySignature(int acc) { symbols_[static_cast<std::size_t>(acc)].key_signature = true; }

void LabeledScoreBuilder::parenthesize(int acc) {
  GtSymbol& a = symbols_[static_cast<std::size_t>(acc)];
  a.courtesy = true;
  const cv::Rect box = a.box;
  const double dd = d(std::max(0, a.staff));
  const int staff = a.staff;
  for (int side : {-1, 1}) {
    const double x = side < 0 ? box.x - 0.35 * dd : box.br().x + 0.35 * dd;
    const double cy = box.y + box.height / 2.0;
    Ink ink({x, cy}, iround(box.height / 2.0 + dd));
    cv::ellipse(ink.m, ink.L({x - side * 0.25 * dd, cy}), cv::Size(iround(0.35 * dd), iround(box.height * 0.55)), 0,
                side < 0 ? 120 : -60, side < 0 ? 240 : 60, 255, std::max(1, iround(0.08 * dd)), cv::LINE_8);
    GtSymbol g;
    g.subtype = "parenthesis";
    g.staff = staff;
    add(g, ink);
  }
}

std::vector<int> LabeledScoreBuilder::headsOf(int id) const {
  const GtSymbol& s = symbols_[static_cast<std::size_t>(id)];
  if (s.kind == GtKind::kNotehead) return {id};
  std::vector<int> out;
  for (int l : s.links) {
    if (symbols_[static_cast<std::size_t>(l)].kind == GtKind::kNotehead) out.push_back(l);
  }
  return out;
}

int LabeledScoreBuilder::timeSignature(int staff, int x, int top, int bottom) {
  const double dd = d(staff);
  Ink ink({x + dd, stepY(staff, 4)}, iround(4 * dd));
  const double scale = 1.9 * dd / 22.0;
  const int tt = std::max(2, iround(0.22 * dd));
  cv::putText(ink.m, std::to_string(top), ink.L({static_cast<double>(x), stepY(staff, 4) - 0.1 * dd}),
              cv::FONT_HERSHEY_SIMPLEX, scale, 255, tt, cv::LINE_8);
  cv::putText(ink.m, std::to_string(bottom), ink.L({static_cast<double>(x), stepY(staff, 8) - 0.1 * dd}),
              cv::FONT_HERSHEY_SIMPLEX, scale, 255, tt, cv::LINE_8);
  GtSymbol g;
  g.subtype = "time_signature";
  g.staff = staff;
  return add(g, ink);
}

int LabeledScoreBuilder::commonTime(int staff, int x, bool cut) {
  const double dd = d(staff);
  const cv::Point2d c(x + 0.8 * dd, stepY(staff, 4));
  Ink ink(c, iround(3 * dd));
  cv::ellipse(ink.m, ink.L(c), cv::Size(iround(0.7 * dd), iround(0.95 * dd)), 0, 50, 310, 255,
              std::max(2, iround(0.26 * dd)), cv::LINE_8);
  ink.ellipse({c.x + 0.45 * dd, c.y - 0.62 * dd}, 0.2 * dd, 0.2 * dd, 0);  // ball of the upper end
  if (cut) ink.line({c.x + 0.1 * dd, c.y - 1.6 * dd}, {c.x + 0.1 * dd, c.y + 1.6 * dd}, std::max(2.0, 0.16 * dd));
  GtSymbol g;
  g.subtype = "time_signature";
  g.staff = staff;
  return add(g, ink);
}

int LabeledScoreBuilder::text(cv::Point origin, const std::string& str, double scale, int thickness) {
  int baseline = 0;
  const cv::Size sz = cv::getTextSize(str, cv::FONT_HERSHEY_TRIPLEX, scale, thickness, &baseline);
  Ink ink({origin.x + sz.width / 2.0, origin.y - sz.height / 2.0}, std::max(sz.width, sz.height) / 2 + 3 * thickness + 4);
  cv::putText(ink.m, str, ink.L(cv::Point2d(origin)), cv::FONT_HERSHEY_TRIPLEX, scale, 255, thickness, cv::LINE_8);
  GtSymbol g;
  g.subtype = "text";
  return add(g, ink);
}

int LabeledScoreBuilder::slur(int staff, int x0, int x1, int step, bool above) {
  const double dd = d(staff);
  const double y = stepY(staff, step);
  Ink ink({(x0 + x1) / 2.0, y}, iround((x1 - x0) / 2.0 + 2 * dd));
  cv::ellipse(ink.m, ink.L({(x0 + x1) / 2.0, y}), cv::Size(iround((x1 - x0) / 2.0), iround(0.8 * dd)), 0,
              above ? 190 : 10, above ? 350 : 170, 255, std::max(1, iround(0.12 * dd)), cv::LINE_8);
  GtSymbol g;
  g.subtype = "slur";
  g.staff = staff;
  return add(g, ink);
}

LabeledScore LabeledScoreBuilder::finish() {
  LabeledScore out;
  out.staff_mask = cv::Mat::zeros(o_.height, o_.width, CV_8UC1);
  for (const auto& st : staves_) {
    for (int l = 0; l < 5; ++l) {
      const int y0 = st.line_top[static_cast<std::size_t>(l)];
      cv::rectangle(out.staff_mask, cv::Point(st.left, y0), cv::Point(st.right, y0 + st.thickness - 1), 255,
                    cv::FILLED);
    }
  }
  out.symbol_mask = symbol_mask_.clone();
  out.image = cv::Mat(o_.height, o_.width, CV_8UC1, cv::Scalar(255));
  out.image.setTo(0, out.staff_mask | out.symbol_mask);
  out.staves = staves_;
  out.symbols = symbols_;
  return out;
}

// --- random pages -------------------------------------------------------------

LabeledScore composeRandomPage(const RandomPageOptions& ro) {
  LabeledScoreBuilder b(ro.page);
  TestRng rng(ro.page.seed * 7919u + 13u);
  const std::vector<std::string> heads{"filled", "filled", "filled", "half"};
  const std::vector<std::string> restTypes{"whole", "half", "quarter", "eighth", "sixteenth", "thirty_second"};
  if (ro.distractors) {
    b.text({ro.page.width / 2 - 200, std::max(50, ro.page.first_staff_top / 2)}, "Synthetic Study", 1.3, 2);
  }
  for (int si = 0; si < b.staffCount(); ++si) {
    const auto& st = b.staff(si);
    const int d = st.spacing;
    int x = st.left + d;
    if (ro.clefs) {
      std::string type = "treble";
      if (ro.page.grand_staff) {
        type = si % 2 == 0 ? "treble" : "bass";
      } else {
        const int r = rng.uniform(0, ro.c_clefs ? 3 : 1);
        type = r == 0 ? "treble" : r == 1 ? "bass" : r == 2 ? "alto" : "tenor";
      }
      b.clef(si, x, type);
      x += 3 * d;
      if (ro.distractors) {
        const int sharps = rng.uniform(0, 2);
        // Standard positions of F# and C# for the staff's clef.
        const int shift = type == "bass" ? 2 : type == "alto" ? 1 : type == "tenor" ? -1 : 0;
        if (sharps > 0) x += d / 2;  // engraved gap between clef and key signature
        for (int k = 0; k < sharps; ++k) {
          int step = (k == 0 ? 0 : 3) + shift;
          if (step < 0) step += 7;
          b.markKeySignature(b.sharp(si, x + d / 2, step));
          x += 1 * d + d / 3;
        }
        if (si < 2) {
          b.timeSignature(si, x + d / 3);
          x += 2 * d;
        }
      }
      x += d;
    }
    const int xEnd = st.right - 2 * d;
    int events = 0;
    bool clefChanged = false;
    while (x + 3 * d < xEnd) {
      const int kind = rng.uniform(0, 13);
      int step = rng.uniform(-4, 12);
      const int dir = step > 4 ? 1 : -1;
      int advance = 3 * d;
      switch (kind) {
        case 0: case 1: case 2:
          b.note(si, x + d, step, heads[static_cast<std::size_t>(rng.uniform(0, 3))], dir);
          break;
        case 3:
          b.note(si, x + d, std::clamp(step, -2, 10), "whole", 0);
          break;
        case 4: {  // chord, possibly with a second
          const int base = std::clamp(step, -1, 8);
          std::vector<int> steps{base, base + (rng.uniform(0, 2) == 0 ? 1 : 2)};
          if (rng.uniform(0, 1) == 0) steps.push_back(steps.back() + 2);
          const int cdir = (steps.front() + steps.back()) / 2 > 4 ? 1 : -1;
          b.chord(si, x + d + (steps[1] - steps[0] == 1 && cdir < 0 ? d : 0), steps,
                  rng.uniform(0, 3) == 0 ? "half" : "filled", cdir);
          advance = 4 * d;
          break;
        }
        case 5: case 6: {  // beamed group
          const int n = rng.uniform(2, 4);
          if (x + n * 3 * d + d >= xEnd) {
            b.note(si, x + d, step, "filled", dir);
            break;
          }
          std::vector<int> xs, steps, beams;
          const int level = rng.uniform(1, 3);
          int p = std::clamp(step, 0, 9);
          for (int i = 0; i < n; ++i) {
            xs.push_back(x + d + i * 3 * d);
            steps.push_back(p);
            p = std::clamp(p + rng.uniform(-2, 2), 0, 9);
            beams.push_back(level);
          }
          if (level >= 2 && rng.uniform(0, 1) == 0) beams[static_cast<std::size_t>(rng.uniform(0, n - 1))] = level - 1;
          if (level == 1 && n >= 3 && rng.uniform(0, 1) == 0) beams[1] = 2;  // a partial (hook) beam
          b.beamGroup(si, xs, steps, beams);
          if (ro.distractors && rng.uniform(0, 3) == 0) {
            const bool up = steps.front() > 4;
            b.slur(si, xs.front(), xs.back(), up ? 12 : -4, !up);
          }
          advance = n * 3 * d;
          break;
        }
        case 7: case 8:
          b.note(si, x + d, std::clamp(step, -2, 10), "filled", dir, rng.uniform(1, 3));
          break;
        case 9: case 10:
          if (ro.rests) {
            b.rest(si, x + d, restTypes[static_cast<std::size_t>(rng.uniform(0, 5))]);
          }
          break;
        case 11:
          if (ro.distractors) {
            const int pp = std::clamp(step, 1, 9);
            const int acc = rng.uniform(0, 2);
            // Double accidentals now and then (deterministic, no RNG draw so
            // that the rest of the page is unchanged).
            const bool twice = (x / d + pp) % 5 == 0;
            int a = -1;
            if (acc == 0) a = twice ? b.doubleSharp(si, x + d / 2, pp) : b.sharp(si, x + d / 2, pp);
            else if (acc == 1) a = twice ? b.doubleFlat(si, x + d / 2 - d / 4, pp) : b.flat(si, x + d / 2, pp);
            else a = b.natural(si, x + d / 2, pp);
            const int n = b.note(si, x + 2 * d + d / 2, pp, "filled", pp > 4 ? 1 : -1);
            for (int h : b.headsOf(n)) b.linkAccidental(a, h);
            advance = 4 * d;
          }
          break;
        case 12:
          if (ro.clef_changes && ro.clefs && !clefChanged && x > st.left + 12 * d && x + 5 * d < xEnd) {
            b.clef(si, x + d / 2, rng.uniform(0, 1) == 0 ? "treble" : "bass", 0.75);
            clefChanged = true;
          }
          break;
        default:
          if (ro.distractors) {
            b.barline(si, x + d, 0, 1);
            advance = 2 * d;
          }
          break;
      }
      x += advance;
      ++events;
    }
    if (ro.distractors) b.barline(si, st.right - std::max(2, d / 8) + 1, 0);
  }
  return b.finish();
}

}  // namespace navasync::test
