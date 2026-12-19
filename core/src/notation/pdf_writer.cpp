// Step 21.5: rendered score pages (SVG) → vector PDF through PDFium.
//
// Supported SVG subset (what Verovio 6.4 writes, and the annotation layer of
// NavaSync): svg (nested, viewBox, "meet"), g / a, defs, symbol, use
// (href, x, y), path (M L H V C S Q T A Z, absolute and relative), polygon,
// polyline, rect, circle, ellipse, line, text / tspan; translate, scale,
// rotate, skewX, skewY and matrix transforms; fill, stroke, color /
// currentColor, stroke-width, opacity, fill-opacity, stroke-opacity,
// fill-rule, stroke-linecap, stroke-linejoin, stroke-dasharray, font-size,
// font-family, font-weight, font-style, text-anchor; Verovio's style sheet
// (shapes stroked with currentColor, bold and italic text classes, hidden
// placeholder groups). The semantics mirror the application's on-screen
// interpreter (app/lib/src/preview/svg_scene.dart).

#include "navasync/notation/pdf_writer.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <sstream>

#include "../document/document_source.hpp"

// The writer needs PDFium (PDF objects) and pugixml (shipped with Verovio).
#if NAVASYNC_HAVE_PDFIUM && defined(NAVASYNC_WITH_VEROVIO)
#define NAVASYNC_PDF_WRITER 1
#else
#define NAVASYNC_PDF_WRITER 0
#endif

#if NAVASYNC_PDF_WRITER
#include <pugixml.hpp>

#include <cpp/fpdf_scopers.h>
#include <fpdf_edit.h>
#include <fpdf_save.h>
#include <fpdfview.h>
#endif

namespace navasync {

namespace {

std::string jsonEscape(const std::string& s) {
  std::string o;
  o.reserve(s.size() + 2);
  for (const char ch : s) {
    const auto c = static_cast<unsigned char>(ch);
    switch (c) {
      case '"': o += "\\\""; break;
      case '\\': o += "\\\\"; break;
      case '\n': o += "\\n"; break;
      case '\r': o += "\\r"; break;
      case '\t': o += "\\t"; break;
      default:
        if (c < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof buf, "\\u%04x", c);
          o += buf;
        } else {
          o += ch;
        }
    }
  }
  return o;
}

}  // namespace

std::string PdfWriteReport::toJson() const {
  std::ostringstream j;
  j << "{\"format\":\"navasync.pdf_export/1\",\"pages\":" << pages << ",\"paths\":" << paths << ",\"texts\":" << texts
    << ",\"bytes\":" << bytes << ",\"skipped\":{";
  bool first = true;
  for (const auto& [k, v] : skipped) {
    j << (first ? "" : ",") << "\"" << jsonEscape(k) << "\":" << v;
    first = false;
  }
  j << "},\"warnings\":[";
  for (std::size_t i = 0; i < warnings.size(); ++i) j << (i ? "," : "") << "\"" << jsonEscape(warnings[i]) << "\"";
  j << "]}";
  return j.str();
}

Result<std::pair<double, double>> paperSizePoints(const std::string& paper, const std::string& orientation) {
  constexpr double mm = 72.0 / 25.4;
  double w = 0, h = 0;
  if (paper == "a4") {
    w = 210 * mm, h = 297 * mm;
  } else if (paper == "a3") {
    w = 297 * mm, h = 420 * mm;
  } else if (paper == "letter") {
    w = 612, h = 792;
  } else {
    return makeError(ErrorCode::kInvalidArgument, "pdf: unknown paper size '" + paper + "' (a4, a3 or letter)");
  }
  if (orientation == "landscape") std::swap(w, h);
  else if (orientation != "portrait") {
    return makeError(ErrorCode::kInvalidArgument, "pdf: orientation must be portrait or landscape");
  }
  return std::pair{w, h};
}

#if NAVASYNC_PDF_WRITER

namespace {

// --- geometry ---------------------------------------------------------------------

struct Affine {
  double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;
  Affine operator*(const Affine& o) const {
    return {a * o.a + c * o.b, b * o.a + d * o.b, a * o.c + c * o.d, b * o.c + d * o.d, a * o.e + c * o.f + e,
            b * o.e + d * o.f + f};
  }
  static Affine translate(double x, double y) { return {1, 0, 0, 1, x, y}; }
  static Affine scale(double x, double y) { return {x, 0, 0, y, 0, 0}; }
  [[nodiscard]] std::pair<double, double> apply(double x, double y) const { return {a * x + c * y + e, b * x + d * y + f}; }
  [[nodiscard]] double meanScale() const { return std::sqrt(std::abs(a * d - b * c)); }
};

std::vector<double> numbers(const char* s) {
  std::vector<double> out;
  if (!s) return out;
  const char* p = s;
  while (*p) {
    while (*p && !(std::isdigit(static_cast<unsigned char>(*p)) || *p == '-' || *p == '+' || *p == '.')) ++p;
    if (!*p) break;
    char* end = nullptr;
    const double v = std::strtod(p, &end);
    if (end == p) {
      ++p;
      continue;
    }
    out.push_back(v);
    p = end;
  }
  return out;
}

Affine parseTransform(const char* s) {
  Affine t;
  if (!s) return t;
  std::string str(s);
  std::size_t i = 0;
  while (i < str.size()) {
    const auto open = str.find('(', i);
    if (open == std::string::npos) break;
    const auto close = str.find(')', open);
    if (close == std::string::npos) break;
    std::string name = str.substr(i, open - i);
    name.erase(std::remove_if(name.begin(), name.end(), [](unsigned char ch) { return std::isspace(ch) || ch == ','; }),
               name.end());
    const auto v = numbers(str.substr(open + 1, close - open - 1).c_str());
    auto at = [&](std::size_t k, double dflt) { return k < v.size() ? v[k] : dflt; };
    Affine m;
    if (name == "translate") {
      m = Affine::translate(at(0, 0), at(1, 0));
    } else if (name == "scale") {
      m = Affine::scale(at(0, 1), at(1, at(0, 1)));
    } else if (name == "rotate") {
      const double r = at(0, 0) * M_PI / 180, cx = at(1, 0), cy = at(2, 0);
      m = Affine::translate(cx, cy) * Affine{std::cos(r), std::sin(r), -std::sin(r), std::cos(r), 0, 0} *
          Affine::translate(-cx, -cy);
    } else if (name == "matrix" && v.size() == 6) {
      m = {v[0], v[1], v[2], v[3], v[4], v[5]};
    } else if (name == "skewX") {
      m = {1, 0, std::tan(at(0, 0) * M_PI / 180), 1, 0, 0};
    } else if (name == "skewY") {
      m = {1, std::tan(at(0, 0) * M_PI / 180), 0, 1, 0, 0};
    }
    t = t * m;
    i = close + 1;
  }
  return t;
}

/// A path in local coordinates: subpaths of move / line / cubic / close.
struct Seg {
  char op;  // M L C Z
  double p[6];
};
using Path = std::vector<Seg>;

void arcToBeziers(Path& out, double x1, double y1, double rx, double ry, double phiDeg, bool large, bool sweep,
                  double x2, double y2) {
  if (rx == 0 || ry == 0) {
    out.push_back({'L', {x2, y2}});
    return;
  }
  rx = std::abs(rx), ry = std::abs(ry);
  const double phi = phiDeg * M_PI / 180, cs = std::cos(phi), sn = std::sin(phi);
  const double dx = (x1 - x2) / 2, dy = (y1 - y2) / 2;
  const double x1p = cs * dx + sn * dy, y1p = -sn * dx + cs * dy;
  double lambda = (x1p * x1p) / (rx * rx) + (y1p * y1p) / (ry * ry);
  if (lambda > 1) rx *= std::sqrt(lambda), ry *= std::sqrt(lambda);
  const double num = rx * rx * ry * ry - rx * rx * y1p * y1p - ry * ry * x1p * x1p;
  const double den = rx * rx * y1p * y1p + ry * ry * x1p * x1p;
  double coef = den == 0 ? 0 : std::sqrt(std::max(0.0, num / den));
  if (large == sweep) coef = -coef;
  const double cxp = coef * rx * y1p / ry, cyp = -coef * ry * x1p / rx;
  const double cx = cs * cxp - sn * cyp + (x1 + x2) / 2, cy = sn * cxp + cs * cyp + (y1 + y2) / 2;
  auto angle = [](double ux, double uy, double vx, double vy) {
    const double a = std::atan2(ux * vy - uy * vx, ux * vx + uy * vy);
    return a;
  };
  const double t1 = angle(1, 0, (x1p - cxp) / rx, (y1p - cyp) / ry);
  double dt = angle((x1p - cxp) / rx, (y1p - cyp) / ry, (-x1p - cxp) / rx, (-y1p - cyp) / ry);
  if (!sweep && dt > 0) dt -= 2 * M_PI;
  if (sweep && dt < 0) dt += 2 * M_PI;
  const int n = std::max(1, static_cast<int>(std::ceil(std::abs(dt) / (M_PI / 2) - 1e-9)));
  const double step = dt / n, k = 4.0 / 3.0 * std::tan(step / 4);
  double t = t1;
  for (int i = 0; i < n; ++i) {
    const double c1 = std::cos(t), s1 = std::sin(t), c2 = std::cos(t + step), s2 = std::sin(t + step);
    auto pt = [&](double ex, double ey) {
      return std::pair{cx + cs * rx * ex - sn * ry * ey, cy + sn * rx * ex + cs * ry * ey};
    };
    const auto [ax, ay] = pt(c1 - k * s1, s1 + k * c1);
    const auto [bx, by] = pt(c2 + k * s2, s2 - k * c2);
    const auto [ex, ey] = pt(c2, s2);
    out.push_back({'C', {ax, ay, bx, by, ex, ey}});
    t += step;
  }
}

/// SVG path data → Path. Unknown commands end the parse (reported).
Path parsePathData(const char* d, bool& bad) {
  Path out;
  if (!d) return out;
  const std::string s(d);
  std::size_t i = 0;
  auto skip = [&] {
    while (i < s.size() && (std::isspace(static_cast<unsigned char>(s[i])) || s[i] == ',')) ++i;
  };
  auto isCmd = [](char ch) { return std::isalpha(static_cast<unsigned char>(ch)) && ch != 'e' && ch != 'E'; };
  auto num = [&](double& v) -> bool {
    skip();
    if (i >= s.size() || isCmd(s[i])) return false;
    char* end = nullptr;
    v = std::strtod(s.c_str() + i, &end);
    if (end == s.c_str() + i) return false;
    i = static_cast<std::size_t>(end - s.c_str());
    return true;
  };
  auto flag = [&](bool& v) -> bool {
    skip();
    if (i >= s.size() || (s[i] != '0' && s[i] != '1')) return false;
    v = s[i] == '1';
    ++i;
    return true;
  };
  double cx = 0, cy = 0, sx = 0, sy = 0, lcx = 0, lcy = 0, lqx = 0, lqy = 0;
  char prev = 0, cmd = 0;
  while (true) {
    skip();
    if (i >= s.size()) break;
    if (isCmd(s[i])) cmd = s[i++];
    else if (cmd == 0) {
      bad = true;
      break;
    }
    const bool rel = std::islower(static_cast<unsigned char>(cmd));
    const char up = static_cast<char>(std::toupper(static_cast<unsigned char>(cmd)));
    double v[7];
    auto read = [&](int n) {
      for (int k = 0; k < n; ++k)
        if (!num(v[k])) return false;
      return true;
    };
    switch (up) {
      case 'M':
        if (!read(2)) goto done;
        cx = rel ? cx + v[0] : v[0], cy = rel ? cy + v[1] : v[1];
        sx = cx, sy = cy;
        out.push_back({'M', {cx, cy}});
        cmd = rel ? 'l' : 'L';  // implicit lineto
        break;
      case 'L':
        if (!read(2)) goto done;
        cx = rel ? cx + v[0] : v[0], cy = rel ? cy + v[1] : v[1];
        out.push_back({'L', {cx, cy}});
        break;
      case 'H':
        if (!read(1)) goto done;
        cx = rel ? cx + v[0] : v[0];
        out.push_back({'L', {cx, cy}});
        break;
      case 'V':
        if (!read(1)) goto done;
        cy = rel ? cy + v[0] : v[0];
        out.push_back({'L', {cx, cy}});
        break;
      case 'C': {
        if (!read(6)) goto done;
        const double ox = rel ? cx : 0, oy = rel ? cy : 0;
        out.push_back({'C', {ox + v[0], oy + v[1], ox + v[2], oy + v[3], ox + v[4], oy + v[5]}});
        lcx = ox + v[2], lcy = oy + v[3];
        cx = ox + v[4], cy = oy + v[5];
        break;
      }
      case 'S': {
        if (!read(4)) goto done;
        const double ox = rel ? cx : 0, oy = rel ? cy : 0;
        const bool smooth = prev == 'C' || prev == 'S';
        const double x1 = smooth ? 2 * cx - lcx : cx, y1 = smooth ? 2 * cy - lcy : cy;
        out.push_back({'C', {x1, y1, ox + v[0], oy + v[1], ox + v[2], oy + v[3]}});
        lcx = ox + v[0], lcy = oy + v[1];
        cx = ox + v[2], cy = oy + v[3];
        break;
      }
      case 'Q':
      case 'T': {
        const double ox = rel ? cx : 0, oy = rel ? cy : 0;
        double qx, qy, x, y;
        if (up == 'Q') {
          if (!read(4)) goto done;
          qx = ox + v[0], qy = oy + v[1], x = ox + v[2], y = oy + v[3];
        } else {
          if (!read(2)) goto done;
          const bool smooth = prev == 'Q' || prev == 'T';
          qx = smooth ? 2 * cx - lqx : cx, qy = smooth ? 2 * cy - lqy : cy;
          x = ox + v[0], y = oy + v[1];
        }
        out.push_back({'C', {cx + 2.0 / 3 * (qx - cx), cy + 2.0 / 3 * (qy - cy), x + 2.0 / 3 * (qx - x),
                             y + 2.0 / 3 * (qy - y), x, y}});
        lqx = qx, lqy = qy;
        cx = x, cy = y;
        break;
      }
      case 'A': {
        bool large = false, sweep = false;
        if (!num(v[0]) || !num(v[1]) || !num(v[2]) || !flag(large) || !flag(sweep) || !num(v[5]) || !num(v[6])) {
          goto done;
        }
        const double x = rel ? cx + v[5] : v[5], y = rel ? cy + v[6] : v[6];
        arcToBeziers(out, cx, cy, v[0], v[1], v[2], large, sweep, x, y);
        cx = x, cy = y;
        break;
      }
      case 'Z':
        out.push_back({'Z', {}});
        cx = sx, cy = sy;
        break;
      default:
        bad = true;
        goto done;
    }
    prev = up;
    continue;
  done:
    break;
  }
  return out;
}

Path ellipsePath(double cx, double cy, double rx, double ry) {
  constexpr double k = 0.5522847498;
  return {{'M', {cx + rx, cy}},
          {'C', {cx + rx, cy + k * ry, cx + k * rx, cy + ry, cx, cy + ry}},
          {'C', {cx - k * rx, cy + ry, cx - rx, cy + k * ry, cx - rx, cy}},
          {'C', {cx - rx, cy - k * ry, cx - k * rx, cy - ry, cx, cy - ry}},
          {'C', {cx + k * rx, cy - ry, cx + rx, cy - k * ry, cx + rx, cy}},
          {'Z', {}}};
}

// --- colour -----------------------------------------------------------------------

struct Rgb {
  unsigned r = 0, g = 0, b = 0;
};

std::optional<Rgb> namedColor(const std::string& n) {
  static const std::map<std::string, Rgb> table = {
      {"black", {0, 0, 0}},          {"white", {255, 255, 255}},   {"red", {255, 0, 0}},
      {"green", {0, 128, 0}},        {"blue", {0, 0, 255}},        {"gray", {128, 128, 128}},
      {"grey", {128, 128, 128}},     {"orange", {255, 165, 0}},    {"yellow", {255, 255, 0}},
      {"purple", {128, 0, 128}},     {"dodgerblue", {30, 144, 255}}, {"limegreen", {50, 205, 50}},
      {"darkgray", {169, 169, 169}}, {"lightgray", {211, 211, 211}}, {"silver", {192, 192, 192}},
      {"navy", {0, 0, 128}},         {"teal", {0, 128, 128}},      {"maroon", {128, 0, 0}},
  };
  const auto it = table.find(n);
  return it == table.end() ? std::nullopt : std::optional<Rgb>(it->second);
}

/// Parses a paint value. "none" → nullopt with `none` set.
std::optional<Rgb> parseColor(std::string v, const Rgb& current, bool& none, bool& unknown) {
  none = unknown = false;
  v.erase(std::remove_if(v.begin(), v.end(), [](unsigned char ch) { return std::isspace(ch); }), v.end());
  std::transform(v.begin(), v.end(), v.begin(), [](unsigned char ch) { return std::tolower(ch); });
  if (v == "none" || v == "transparent") {
    none = true;
    return std::nullopt;
  }
  if (v == "currentcolor") return current;
  if (!v.empty() && v[0] == '#') {
    auto hex = [](char ch) -> int {
      if (ch >= '0' && ch <= '9') return ch - '0';
      if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
      return -1;
    };
    if (v.size() == 4) {
      const int r = hex(v[1]), g = hex(v[2]), b = hex(v[3]);
      if (r >= 0 && g >= 0 && b >= 0) return Rgb{unsigned(r * 17), unsigned(g * 17), unsigned(b * 17)};
    } else if (v.size() == 7 || v.size() == 9) {
      int c[3];
      for (int k = 0; k < 3; ++k) {
        const int hi = hex(v[1 + 2 * k]), lo = hex(v[2 + 2 * k]);
        if (hi < 0 || lo < 0) {
          unknown = true;
          return std::nullopt;
        }
        c[k] = hi * 16 + lo;
      }
      return Rgb{unsigned(c[0]), unsigned(c[1]), unsigned(c[2])};
    }
    unknown = true;
    return std::nullopt;
  }
  if (v.rfind("rgb(", 0) == 0) {
    const auto n = numbers(v.c_str() + 4);
    if (n.size() >= 3) {
      auto ch = [](double x) { return static_cast<unsigned>(std::clamp(x, 0.0, 255.0)); };
      return Rgb{ch(n[0]), ch(n[1]), ch(n[2])};
    }
  }
  if (auto c = namedColor(v)) return c;
  unknown = true;
  return std::nullopt;
}

// --- style ------------------------------------------------------------------------

struct Style {
  std::string fill = "black";
  std::optional<std::string> stroke;  // explicit; otherwise currentColor (Verovio style sheet)
  Rgb color{0, 0, 0};
  double stroke_width = 1;
  double opacity = 1, fill_opacity = 1, stroke_opacity = 1;
  bool evenodd = false;
  int cap = FPDF_LINECAP_BUTT, join = FPDF_LINEJOIN_MITER;
  std::vector<double> dash;
  double font_size = 16;
  std::string font_family = "serif";
  bool bold = false, italic = false;
  std::string anchor = "start";
};

double attrNumber(const pugi::xml_node& n, const char* key, double dflt) {
  const auto a = n.attribute(key);
  if (!a) return dflt;
  const auto v = numbers(a.value());
  return v.empty() || !std::isfinite(v.front()) ? dflt : v.front();
}

bool hasClass(const pugi::xml_node& n, const char* cls) {
  std::istringstream in(n.attribute("class").value());
  for (std::string c; in >> c;)
    if (c == cls) return true;
  return false;
}

Style inherit(const Style& s, const pugi::xml_node& n, PdfWriteReport& report) {
  Style o = s;
  bool none = false, unknown = false;
  if (const auto c = n.attribute("color")) {
    if (auto rgb = parseColor(c.value(), s.color, none, unknown)) o.color = *rgb;
  }
  if (const auto a = n.attribute("fill")) o.fill = a.value();
  if (const auto a = n.attribute("stroke")) o.stroke = std::string(a.value());
  o.stroke_width = attrNumber(n, "stroke-width", s.stroke_width);
  o.opacity = s.opacity * std::clamp(attrNumber(n, "opacity", 1), 0.0, 1.0);
  if (n.attribute("fill-opacity")) o.fill_opacity = std::clamp(attrNumber(n, "fill-opacity", 1), 0.0, 1.0);
  if (n.attribute("stroke-opacity")) o.stroke_opacity = std::clamp(attrNumber(n, "stroke-opacity", 1), 0.0, 1.0);
  if (const auto a = n.attribute("fill-rule")) o.evenodd = std::string(a.value()) == "evenodd";
  if (const auto a = n.attribute("stroke-linecap")) {
    const std::string v = a.value();
    o.cap = v == "round" ? FPDF_LINECAP_ROUND : v == "square" ? FPDF_LINECAP_PROJECTING_SQUARE : FPDF_LINECAP_BUTT;
  }
  if (const auto a = n.attribute("stroke-linejoin")) {
    const std::string v = a.value();
    o.join = v == "round" ? FPDF_LINEJOIN_ROUND : v == "bevel" ? FPDF_LINEJOIN_BEVEL : FPDF_LINEJOIN_MITER;
  }
  if (const auto a = n.attribute("stroke-dasharray")) {
    o.dash = std::string(a.value()) == "none" ? std::vector<double>{} : numbers(a.value());
  }
  if (n.attribute("font-size")) o.font_size = attrNumber(n, "font-size", s.font_size);
  if (const auto a = n.attribute("font-family")) o.font_family = a.value();
  if (const auto a = n.attribute("font-weight")) {
    const std::string v = a.value();
    o.bold = v == "bold" || v == "bolder" || (std::isdigit(static_cast<unsigned char>(v.empty() ? 'x' : v[0])) && std::stoi(v) >= 600);
  }
  if (const auto a = n.attribute("font-style")) o.italic = std::string(a.value()) == "italic" || std::string(a.value()) == "oblique";
  if (const auto a = n.attribute("text-anchor")) o.anchor = a.value();
  // Verovio's style sheet: bold tempo / rehearsal / fingering / ending
  // texts, italic directions, dynamics and measure numbers.
  if (std::string(n.name()) == "g") {
    if (hasClass(n, "tempo") || hasClass(n, "reh") || hasClass(n, "fing") || hasClass(n, "ending")) o.bold = true;
    if (hasClass(n, "dir") || hasClass(n, "dynam") || hasClass(n, "mNum")) o.italic = true;
    if (hasClass(n, "label")) o.bold = false;
  }
  (void)report;
  return o;
}

// --- UTF-8 → UTF-16 ---------------------------------------------------------------------

std::vector<char32_t> codepoints(const std::string& s) {
  std::vector<char32_t> out;
  std::size_t i = 0;
  while (i < s.size()) {
    const auto c = static_cast<unsigned char>(s[i]);
    int extra = -1;
    char32_t cp = 0;
    if (c < 0x80) extra = 0, cp = c;
    else if ((c >> 5) == 0x6) extra = 1, cp = c & 0x1F;
    else if ((c >> 4) == 0xE) extra = 2, cp = c & 0x0F;
    else if ((c >> 3) == 0x1E) extra = 3, cp = c & 0x07;
    bool ok = extra >= 0 && i + static_cast<std::size_t>(extra) < s.size();
    for (int k = 1; ok && k <= extra; ++k) {
      const auto cc = static_cast<unsigned char>(s[i + static_cast<std::size_t>(k)]);
      if ((cc >> 6) != 0x2) ok = false;
      else cp = (cp << 6) | (cc & 0x3F);
    }
    if (!ok || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
      out.push_back(0xFFFD);  // invalid UTF-8: replacement character
      ++i;
      continue;
    }
    out.push_back(cp);
    i += static_cast<std::size_t>(extra) + 1;
  }
  return out;
}

std::vector<FPDF_WCHAR> utf16(const std::vector<char32_t>& cps) {
  std::vector<FPDF_WCHAR> out;
  for (char32_t cp : cps) {
    if (cp >= 0x10000) {
      cp -= 0x10000;
      out.push_back(static_cast<FPDF_WCHAR>(0xD800 + (cp >> 10)));
      out.push_back(static_cast<FPDF_WCHAR>(0xDC00 + (cp & 0x3FF)));
    } else {
      out.push_back(static_cast<FPDF_WCHAR>(cp));
    }
  }
  out.push_back(0);
  return out;
}

/// SMuFL private use area and the Unicode accidentals: the music font.
bool isMusicCodepoint(char32_t cp) { return (cp >= 0xE000 && cp <= 0xF8FF) || (cp >= 0x2669 && cp <= 0x266F); }

/// What the embedded Liberation fonts cover (Latin, Greek, Cyrillic,
/// Hebrew, common punctuation and symbols).
bool isTextFontCodepoint(char32_t cp) {
  return cp < 0x0250 || (cp >= 0x0370 && cp < 0x0530) || (cp >= 0x0590 && cp < 0x0600) ||
         (cp >= 0x1E00 && cp < 0x1F00) || (cp >= 0x2000 && cp < 0x2200) || cp == 0xFFFD;
}

bool isMusicFamily(const std::string& family) {
  for (const char* f : {"Leipzig", "Bravura", "Leland", "Petaluma", "Gootville"}) {
    if (family.find(f) != std::string::npos) return true;
  }
  return false;
}

std::optional<std::vector<std::uint8_t>> readFile(const std::string& path) {
  if (path.empty()) return std::nullopt;
  std::ifstream in(path, std::ios::binary);
  if (!in) return std::nullopt;
  return std::vector<std::uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

// --- writer -----------------------------------------------------------------------

struct FileWriter : FPDF_FILEWRITE {
  std::ofstream* out = nullptr;
  bool failed = false;
  std::int64_t written = 0;
};

int writeBlock(FPDF_FILEWRITE* self, const void* data, unsigned long size) {
  auto* w = static_cast<FileWriter*>(self);
  w->out->write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
  if (!*w->out) {
    w->failed = true;
    return 0;
  }
  w->written += static_cast<std::int64_t>(size);
  return 1;
}

class PdfBuilder {
 public:
  PdfBuilder(const PdfWriteOptions& o, PdfWriteReport& r) : opts_(o), report_(r), doc_(FPDF_CreateNewDocument()) {}

  ~PdfBuilder() {
    for (auto& [k, f] : fonts_)
      if (f) FPDFFont_Close(f);
  }

  bool ok() const { return doc_ != nullptr; }
  FPDF_DOCUMENT doc() const { return doc_.get(); }

  Status addPage(const std::string& svg, int number, int count) {
    pugi::xml_document xml;
    const auto parsed = xml.load_buffer(svg.data(), svg.size(), pugi::parse_default);
    if (!parsed) {
      return makeError(ErrorCode::kInvalidArgument, "pdf: page " + std::to_string(number) +
                                                        " is not well-formed SVG (" + parsed.description() + ")");
    }
    const auto root = xml.document_element();
    if (std::string(root.name()) != "svg") {
      return makeError(ErrorCode::kInvalidArgument, "pdf: page " + std::to_string(number) + " has no <svg> root");
    }
    auto vb = numbers(root.attribute("viewBox").value());
    double w = vb.size() == 4 ? vb[2] : attrNumber(root, "width", 0);
    double h = vb.size() == 4 ? vb[3] : attrNumber(root, "height", 0);
    if (!(w > 0) || !(h > 0) || !std::isfinite(w) || !std::isfinite(h)) {
      return makeError(ErrorCode::kInvalidArgument, "pdf: page " + std::to_string(number) + " has no valid size");
    }
    const double pw = opts_.page_width_pt, ph = opts_.page_height_pt;
    ScopedFPDFPage page(FPDFPage_New(doc_.get(), number - 1, pw, ph));
    if (!page) return makeError(ErrorCode::kInternal, "pdf: cannot create page " + std::to_string(number));
    page_ = page.get();
    // The rendered page fills the paper ("meet": aspect ratio kept, centred).
    // The renderer laid the music out on this paper size and margins, so
    // the scale is 1:1 up to the units, unless a fixed layout needed a
    // wider page (then the music is drawn smaller, never clipped).
    const double s = std::min(pw / w, ph / h);
    const double ox = (pw - w * s) / 2, oy = (ph - h * s) / 2;
    // SVG page units (y down) → PDF points (y up).
    toPdf_ = Affine{s, 0, 0, -s, ox, ph - oy};
    defs_.clear();
    collectDefs(root);
    Style initial;
    const Affine base = vb.size() == 4 ? Affine::translate(-vb[0], -vb[1]) : Affine{};
    for (const auto& c : root.children()) visit(c, base, initial, w, h, 0);
    if (opts_.page_numbers) pageNumber(number, count);
    if (!FPDFPage_GenerateContent(page.get())) {
      return makeError(ErrorCode::kInternal, "pdf: cannot generate the content of page " + std::to_string(number));
    }
    page_ = nullptr;
    report_.pages++;
    return {};
  }

 private:
  const PdfWriteOptions& opts_;
  PdfWriteReport& report_;
  ScopedFPDFDocument doc_;
  FPDF_PAGE page_ = nullptr;
  Affine toPdf_;
  std::map<std::string, pugi::xml_node> defs_;
  std::map<std::string, FPDF_FONT> fonts_;
  std::map<std::string, std::vector<std::uint8_t>> fontBytes_;
  std::set<std::string> warned_;

  void warnOnce(const std::string& w) {
    if (warned_.insert(w).second) report_.warnings.push_back(w);
  }

  void skip(const std::string& what) { report_.skipped[what]++; }

  void collectDefs(const pugi::xml_node& n) {
    if (const auto id = n.attribute("id")) defs_[id.value()] = n;
    for (const auto& c : n.children()) collectDefs(c);
  }

  FPDF_FONT font(const std::string& key) {
    if (auto it = fonts_.find(key); it != fonts_.end()) return it->second;
    const PdfFontFiles& f = opts_.fonts;
    const std::string path = key == "music"              ? f.music
                             : key == "sans"             ? f.sans
                             : key == "serif_bold"       ? (f.serif_bold.empty() ? f.serif : f.serif_bold)
                             : key == "serif_italic"     ? (f.serif_italic.empty() ? f.serif : f.serif_italic)
                             : key == "serif_bold_italic" ? (f.serif_bold_italic.empty() ? f.serif : f.serif_bold_italic)
                                                         : f.serif;
    FPDF_FONT handle = nullptr;
    if (auto bytes = readFile(path)) {
      fontBytes_[key] = std::move(*bytes);
      auto& b = fontBytes_[key];
      handle = FPDFText_LoadFont(doc_.get(), b.data(), static_cast<std::uint32_t>(b.size()), FPDF_FONT_TRUETYPE, 1);
    }
    if (!handle) {
      warnOnce(path.empty() ? "no " + key + " font was given: its text uses a standard PDF font (Latin only)"
                            : "font '" + path + "' cannot be loaded: its text uses a standard PDF font (Latin only)");
      handle = FPDFText_LoadStandardFont(doc_.get(), key == "sans" ? "Helvetica" : "Times-Roman");
    }
    fonts_[key] = handle;
    return handle;
  }

  void setPaint(FPDF_PAGEOBJECT obj, const Style& st, const Affine& t, bool fillable, bool& doFill, bool& doStroke) {
    bool none = false, unknown = false;
    std::optional<Rgb> fill;
    if (fillable) {
      fill = parseColor(st.fill, st.color, none, unknown);
      if (unknown) {
        warnOnce("unsupported fill colour '" + st.fill + "': drawn in the current colour");
        fill = st.color;
      }
    }
    std::optional<Rgb> stroke;
    if (st.stroke) {
      stroke = parseColor(*st.stroke, st.color, none, unknown);
      if (unknown) {
        warnOnce("unsupported stroke colour '" + *st.stroke + "': drawn in the current colour");
        stroke = st.color;
      }
    } else {
      stroke = st.color;  // Verovio's style sheet: stroke: currentColor
    }
    const double sw = st.stroke_width * t.meanScale() * toPdf_.meanScale();
    doFill = fill.has_value();
    doStroke = stroke.has_value() && sw > 0;
    auto alpha = [](double a) { return static_cast<unsigned>(std::lround(std::clamp(a, 0.0, 1.0) * 255)); };
    if (doFill) FPDFPageObj_SetFillColor(obj, fill->r, fill->g, fill->b, alpha(st.opacity * st.fill_opacity));
    if (doStroke) {
      FPDFPageObj_SetStrokeColor(obj, stroke->r, stroke->g, stroke->b, alpha(st.opacity * st.stroke_opacity));
      FPDFPageObj_SetStrokeWidth(obj, static_cast<float>(sw));
      FPDFPageObj_SetLineCap(obj, st.cap);
      FPDFPageObj_SetLineJoin(obj, st.join);
      if (!st.dash.empty()) {
        std::vector<float> d;
        const double k = t.meanScale() * toPdf_.meanScale();
        for (double v : st.dash) d.push_back(static_cast<float>(v * k));
        if (d.size() % 2) d.insert(d.end(), d.begin(), d.end());
        FPDFPageObj_SetDashArray(obj, d.data(), d.size(), 0);
      }
    }
  }

  void shape(const Path& local, const Affine& t, const Style& st, bool fillable = true) {
    if (local.empty()) return;
    const Affine m = toPdf_ * t;
    FPDF_PAGEOBJECT obj = nullptr;
    for (const auto& seg : local) {
      if (seg.op == 'M') {
        const auto [x, y] = m.apply(seg.p[0], seg.p[1]);
        if (!obj) obj = FPDFPageObj_CreateNewPath(static_cast<float>(x), static_cast<float>(y));
        else FPDFPath_MoveTo(obj, static_cast<float>(x), static_cast<float>(y));
      } else if (!obj) {
        return;  // path data must begin with a move
      } else if (seg.op == 'L') {
        const auto [x, y] = m.apply(seg.p[0], seg.p[1]);
        FPDFPath_LineTo(obj, static_cast<float>(x), static_cast<float>(y));
      } else if (seg.op == 'C') {
        const auto [x1, y1] = m.apply(seg.p[0], seg.p[1]);
        const auto [x2, y2] = m.apply(seg.p[2], seg.p[3]);
        const auto [x3, y3] = m.apply(seg.p[4], seg.p[5]);
        FPDFPath_BezierTo(obj, static_cast<float>(x1), static_cast<float>(y1), static_cast<float>(x2),
                          static_cast<float>(y2), static_cast<float>(x3), static_cast<float>(y3));
      } else if (seg.op == 'Z') {
        FPDFPath_Close(obj);
      }
    }
    if (!obj) return;
    bool doFill = false, doStroke = false;
    setPaint(obj, st, t, fillable, doFill, doStroke);
    if (!doFill && !doStroke) {
      FPDFPageObj_Destroy(obj);
      return;
    }
    FPDFPath_SetDrawMode(obj, doFill ? (st.evenodd ? FPDF_FILLMODE_ALTERNATE : FPDF_FILLMODE_WINDING) : FPDF_FILLMODE_NONE,
                         doStroke ? 1 : 0);
    FPDFPage_InsertObject(page_, obj);
    report_.paths++;
  }

  /// One run of text at (x, y) of the user space `t`; returns its advance.
  double text(const std::string& utf8, const Affine& t, double x, double y, const Style& st, const std::string& anchor) {
    const auto cps = codepoints(utf8);
    if (cps.empty() || !(st.font_size > 0)) return 0;
    const bool music = isMusicFamily(st.font_family) ||
                       std::all_of(cps.begin(), cps.end(), [](char32_t c) { return isMusicCodepoint(c) || c == ' '; });
    const std::string& fam = st.font_family;
    const bool sans = fam.find("sans") != std::string::npos;  // "sans-serif", "Liberation Sans", ...
    std::string key = "serif";
    if (music) key = "music";
    else if (sans) key = "sans";
    else if (st.bold && st.italic) key = "serif_bold_italic";
    else if (st.bold) key = "serif_bold";
    else if (st.italic) key = "serif_italic";
    if (!music) {
      for (char32_t c : cps) {
        if (!isTextFontCodepoint(c) && !isMusicCodepoint(c)) {
          warnOnce("text contains characters outside the embedded font's scripts (Latin, Greek, Cyrillic, Hebrew): "
                   "they may be missing; complex scripts are not shaped");
          break;
        }
      }
    }
    FPDF_FONT f = font(key);
    if (!f) return 0;
    FPDF_PAGEOBJECT obj = FPDFPageObj_CreateTextObj(doc_.get(), f, static_cast<float>(st.font_size));
    if (!obj) return 0;
    const auto wide = utf16(cps);
    if (!FPDFText_SetText(obj, wide.data())) {
      FPDFPageObj_Destroy(obj);
      warnOnce("a text run could not be set");
      return 0;
    }
    float l = 0, b = 0, r = 0, top = 0;
    double width = 0;
    if (FPDFPageObj_GetBounds(obj, &l, &b, &r, &top)) width = std::max(0.0, static_cast<double>(r));
    const double dx = anchor == "middle" ? -width / 2 : anchor == "end" ? -width : 0;
    // Glyphs are drawn y-up: flip them inside the SVG's y-down user space.
    const Affine m = toPdf_ * t * Affine::translate(x + dx, y) * Affine::scale(1, -1);
    FPDFPageObj_Transform(obj, m.a, m.b, m.c, m.d, m.e, m.f);
    bool none = false, unknown = false;
    auto fill = parseColor(st.fill, st.color, none, unknown);
    if (unknown || (!fill && !none)) fill = st.color;
    if (none) {
      FPDFPageObj_Destroy(obj);
      return width;
    }
    const auto alpha = static_cast<unsigned>(std::lround(std::clamp(st.opacity * st.fill_opacity, 0.0, 1.0) * 255));
    FPDFPageObj_SetFillColor(obj, fill->r, fill->g, fill->b, alpha);
    FPDFPage_InsertObject(page_, obj);
    report_.texts++;
    return width;
  }

  void textNode(const pugi::xml_node& n, const Affine& t, const Style& st, double& penX, double& penY,
                const std::string& anchor, int depth) {
    if (depth > 64) return;
    const Style s = std::string(n.name()) == "text" ? st : inherit(st, n, report_);
    if (n.attribute("x")) penX = attrNumber(n, "x", penX);
    if (n.attribute("y")) penY = attrNumber(n, "y", penY);
    const std::string a = n.attribute("text-anchor") ? std::string(n.attribute("text-anchor").value()) : anchor;
    for (const auto& c : n.children()) {
      if (c.type() == pugi::node_pcdata || c.type() == pugi::node_cdata) {
        std::string txt = c.value();
        // Collapse white space as SVG does (xml:space default).
        std::string collapsed;
        bool space = false;
        for (const char ch : txt) {
          if (std::isspace(static_cast<unsigned char>(ch))) {
            space = true;
          } else {
            if (space && !collapsed.empty()) collapsed += ' ';
            collapsed += ch;
            space = false;
          }
        }
        if (!collapsed.empty()) penX += text(collapsed, t, penX, penY, s, a);
      } else if (std::string(c.name()) == "tspan") {
        textNode(c, t, s, penX, penY, a, depth + 1);
      } else if (std::string(c.name()) == "title" || std::string(c.name()) == "desc") {
        // metadata, not drawn
      } else if (c.type() == pugi::node_element) {
        skip(std::string("text/") + c.name());
      }
    }
  }

  void visit(const pugi::xml_node& n, const Affine& parent, const Style& inherited, double vw, double vh, int depth) {
    if (n.type() != pugi::node_element) return;
    if (depth > 64) {
      warnOnce("SVG nesting deeper than 64 levels: the deeper content was not drawn");
      skip("nesting");
      return;
    }
    if (hasClass(n, "placeholder") || std::string(n.attribute("visibility").value()) == "hidden" ||
        std::string(n.attribute("display").value()) == "none") {
      return;
    }
    const std::string name = n.name();
    const Style st = inherit(inherited, n, report_);
    Affine t = parent * parseTransform(n.attribute("transform").value());
    auto num = [&](const char* k, double d = 0) { return attrNumber(n, k, d); };
    if (name == "svg") {
      const double x = num("x"), y = num("y");
      const double cw = n.attribute("width") ? num("width", vw) : vw, ch = n.attribute("height") ? num("height", vh) : vh;
      const auto v = numbers(n.attribute("viewBox").value());
      if (v.size() == 4 && v[2] > 0 && v[3] > 0 && cw > 0 && ch > 0) {
        const double sc = std::min(cw / v[2], ch / v[3]);
        const double ox = x + (cw - v[2] * sc) / 2, oy = y + (ch - v[3] * sc) / 2;
        t = t * Affine::translate(ox, oy) * Affine::scale(sc, sc) * Affine::translate(-v[0], -v[1]);
        for (const auto& c : n.children()) visit(c, t, st, v[2], v[3], depth + 1);
      } else {
        t = t * Affine::translate(x, y);
        for (const auto& c : n.children()) visit(c, t, st, cw, ch, depth + 1);
      }
    } else if (name == "g" || name == "a") {
      for (const auto& c : n.children()) visit(c, t, st, vw, vh, depth + 1);
    } else if (name == "defs" || name == "desc" || name == "title" || name == "style" || name == "metadata" ||
               name == "symbol" || name == "clipPath" || name == "mask") {
      return;  // drawn through <use>, or not drawn
    } else if (name == "use") {
      std::string ref = n.attribute("xlink:href") ? n.attribute("xlink:href").value() : n.attribute("href").value();
      if (!ref.empty() && ref[0] == '#') ref.erase(0, 1);
      const auto it = defs_.find(ref);
      if (it == defs_.end()) {
        skip("use#missing");
        return;
      }
      const Affine ut = t * Affine::translate(num("x"), num("y"));
      const auto target = it->second;
      const std::string tn = target.name();
      if (tn == "symbol" || tn == "g") {
        const Style ts = inherit(st, target, report_);
        const Affine tt = ut * parseTransform(target.attribute("transform").value());
        for (const auto& c : target.children()) visit(c, tt, ts, vw, vh, depth + 1);
      } else {
        visit(target, ut, st, vw, vh, depth + 1);
      }
    } else if (name == "path") {
      bool bad = false;
      const Path p = parsePathData(n.attribute("d").value(), bad);
      if (bad) warnOnce("a path has malformed data: drawn up to the error");
      shape(p, t, st);
    } else if (name == "polygon" || name == "polyline") {
      const auto v = numbers(n.attribute("points").value());
      if (v.size() >= 4) {
        Path p{{'M', {v[0], v[1]}}};
        for (std::size_t k = 2; k + 1 < v.size(); k += 2) p.push_back({'L', {v[k], v[k + 1]}});
        if (name == "polygon") p.push_back({'Z', {}});
        shape(p, t, st);
      }
    } else if (name == "rect") {
      const double x = num("x"), y = num("y"), w = num("width"), h = num("height");
      if (w > 0 && h > 0) {
        if (n.attribute("rx") || n.attribute("ry")) warnOnce("rounded rectangle corners are drawn square");
        shape({{'M', {x, y}}, {'L', {x + w, y}}, {'L', {x + w, y + h}}, {'L', {x, y + h}}, {'Z', {}}}, t, st);
      }
    } else if (name == "circle" || name == "ellipse") {
      const double rx = name == "circle" ? num("r") : num("rx"), ry = name == "circle" ? num("r") : num("ry");
      if (rx > 0 && ry > 0) shape(ellipsePath(num("cx"), num("cy"), rx, ry), t, st);
    } else if (name == "line") {
      shape({{'M', {num("x1"), num("y1")}}, {'L', {num("x2"), num("y2")}}}, t, st, false);
    } else if (name == "text") {
      double x = num("x"), y = num("y");
      textNode(n, t, st, x, y, st.anchor, depth + 1);
    } else {
      skip(name);
    }
  }

  void pageNumber(int number, int count) {
    std::string s = opts_.page_number_format;
    auto replace = [&](const std::string& key, const std::string& v) {
      for (std::size_t p = s.find(key); p != std::string::npos; p = s.find(key, p + v.size())) s.replace(p, key.size(), v);
    };
    replace("{n}", std::to_string(number));
    replace("{N}", std::to_string(count));
    // Points directly (y up): the identity user space of the page.
    const Affine saved = toPdf_;
    toPdf_ = Affine{1, 0, 0, -1, 0, opts_.page_height_pt};  // page points with y down
    Style st;
    st.font_size = opts_.page_number_size_pt;
    st.font_family = "serif";
    text(s, Affine{}, opts_.page_width_pt / 2, opts_.page_height_pt - opts_.page_number_offset_pt, st, "middle");
    toPdf_ = saved;
  }
};

}  // namespace

bool pdfWriterAvailable() noexcept { return true; }

Result<PdfWriteReport> writeSvgPagesToPdf(const std::vector<std::string>& svg_pages, const PdfWriteOptions& options,
                                          const std::string& path) {
  if (svg_pages.empty()) return makeError(ErrorCode::kInvalidArgument, "pdf: no pages to export");
  if (svg_pages.size() > options.max_pages) {
    return makeError(ErrorCode::kResourceExhausted, "pdf: " + std::to_string(svg_pages.size()) +
                                                        " pages exceed the limit of " + std::to_string(options.max_pages));
  }
  if (!(options.page_width_pt >= 72 && options.page_width_pt <= 14400) ||
      !(options.page_height_pt >= 72 && options.page_height_pt <= 14400)) {
    return makeError(ErrorCode::kInvalidArgument, "pdf: page size must be 72..14400 points");
  }
  if (path.empty()) return makeError(ErrorCode::kInvalidArgument, "pdf: no output path");
  for (std::size_t i = 0; i < svg_pages.size(); ++i) {
    if (svg_pages[i].empty() || svg_pages[i].size() > options.max_svg_bytes) {
      return makeError(ErrorCode::kInvalidArgument, "pdf: page " + std::to_string(i + 1) + " is empty or too large");
    }
  }
  namespace fs = std::filesystem;
  std::error_code ec;
  const fs::path target(path);
  if (target.has_parent_path() && !fs::is_directory(target.parent_path(), ec)) {
    return makeError(ErrorCode::kIoError, "pdf: the folder '" + target.parent_path().string() + "' does not exist");
  }
  PdfWriteReport report;
  detail::ensurePdfiumInitialised();
  std::lock_guard lock(detail::pdfiumMutex());
  PdfBuilder builder(options, report);
  if (!builder.ok()) return makeError(ErrorCode::kInternal, "pdf: cannot create a document");
  const int count = static_cast<int>(svg_pages.size());
  for (int i = 0; i < count; ++i) {
    if (auto st = builder.addPage(svg_pages[static_cast<std::size_t>(i)], i + 1, count); !st) return st.error();
  }
  const fs::path temp = target.string() + ".part";
  {
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    if (!out) return makeError(ErrorCode::kIoError, "pdf: cannot write '" + temp.string() + "'");
    FileWriter w;
    w.version = 1;
    w.WriteBlock = &writeBlock;
    w.out = &out;
    const bool saved = FPDF_SaveAsCopy(builder.doc(), &w, FPDF_NO_INCREMENTAL) != 0;
    out.flush();
    const bool good = saved && !w.failed && static_cast<bool>(out);
    out.close();
    if (!good) {
      fs::remove(temp, ec);
      return makeError(ErrorCode::kIoError, "pdf: writing '" + path + "' failed (disk full or not writable?)");
    }
    report.bytes = w.written;
  }
  fs::rename(temp, target, ec);
  if (ec) {
    std::error_code ignored;
    fs::remove(temp, ignored);
    return makeError(ErrorCode::kIoError, "pdf: cannot replace '" + path + "': " + ec.message());
  }
  for (const auto& [name, n] : report.skipped) {
    report.warnings.push_back(std::to_string(n) + " unsupported SVG element(s) '" + name + "' were not drawn");
  }
  return report;
}

Result<int> pdfFilePageCount(const std::string& path) {
  detail::ensurePdfiumInitialised();
  std::lock_guard lock(detail::pdfiumMutex());
  ScopedFPDFDocument doc(FPDF_LoadDocument(path.c_str(), nullptr));
  if (!doc) return makeError(ErrorCode::kIoError, "pdf: cannot open '" + path + "'");
  return FPDF_GetPageCount(doc.get());
}

Result<RgbaImage> renderPdfFilePage(const std::string& path, int page, int max_dimension) {
  if (max_dimension < 16 || max_dimension > 8192) {
    return makeError(ErrorCode::kInvalidArgument, "pdf: preview size must be 16..8192 pixels");
  }
  detail::ensurePdfiumInitialised();
  std::lock_guard lock(detail::pdfiumMutex());
  ScopedFPDFDocument doc(FPDF_LoadDocument(path.c_str(), nullptr));
  if (!doc) return makeError(ErrorCode::kIoError, "pdf: cannot open '" + path + "'");
  if (page < 0 || page >= FPDF_GetPageCount(doc.get())) {
    return makeError(ErrorCode::kOutOfRange, "pdf: page " + std::to_string(page + 1) + " out of range");
  }
  ScopedFPDFPage p(FPDF_LoadPage(doc.get(), page));
  if (!p) return makeError(ErrorCode::kCorruptedData, "pdf: cannot load page " + std::to_string(page + 1));
  const double w = FPDF_GetPageWidthF(p.get()), h = FPDF_GetPageHeightF(p.get());
  const double s = max_dimension / std::max(w, h);
  RgbaImage img;
  img.width = std::max(1, static_cast<int>(std::lround(w * s)));
  img.height = std::max(1, static_cast<int>(std::lround(h * s)));
  ScopedFPDFBitmap bmp(FPDFBitmap_Create(img.width, img.height, 1));
  if (!bmp) return makeError(ErrorCode::kResourceExhausted, "pdf: cannot allocate the preview");
  FPDFBitmap_FillRect(bmp.get(), 0, 0, img.width, img.height, 0xFFFFFFFF);
  FPDF_RenderPageBitmap(bmp.get(), p.get(), 0, 0, img.width, img.height, 0, FPDF_ANNOT | FPDF_LCD_TEXT);
  const auto* buf = static_cast<const std::uint8_t*>(FPDFBitmap_GetBuffer(bmp.get()));
  const int stride = FPDFBitmap_GetStride(bmp.get());
  img.pixels.resize(static_cast<std::size_t>(img.width) * static_cast<std::size_t>(img.height) * 4);
  for (int y = 0; y < img.height; ++y) {
    for (int x = 0; x < img.width; ++x) {
      const std::uint8_t* src = buf + static_cast<std::size_t>(y) * static_cast<std::size_t>(stride) + static_cast<std::size_t>(x) * 4;
      std::uint8_t* dst = img.pixels.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(img.width) + static_cast<std::size_t>(x)) * 4;
      dst[0] = src[2], dst[1] = src[1], dst[2] = src[0], dst[3] = 255;  // BGRA → RGBA, opaque
    }
  }
  return img;
}

#else  // !NAVASYNC_PDF_WRITER

bool pdfWriterAvailable() noexcept { return false; }

Result<PdfWriteReport> writeSvgPagesToPdf(const std::vector<std::string>&, const PdfWriteOptions&, const std::string&) {
  return makeError(ErrorCode::kUnsupportedFormat, "PDF export is not available: this build has no PDFium or no Verovio");
}
Result<int> pdfFilePageCount(const std::string&) {
  return makeError(ErrorCode::kUnsupportedFormat, "PDF is not available: this build has no PDFium");
}
Result<RgbaImage> renderPdfFilePage(const std::string&, int, int) {
  return makeError(ErrorCode::kUnsupportedFormat, "PDF is not available: this build has no PDFium");
}

#endif

}  // namespace navasync
