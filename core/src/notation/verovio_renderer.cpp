#include "navasync/notation/verovio_renderer.hpp"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <mutex>
#include <sstream>

// Verovio's installed headers (flat include directory).
#include "pugixml.hpp"
#include "toolkit.h"
#include "toolkitdef.h"

#ifndef NAVASYNC_VEROVIO_DATA_DIR
#define NAVASYNC_VEROVIO_DATA_DIR ""
#endif

namespace navasync {

namespace {

std::mutex& verovioMutex() {
  static std::mutex m;
  return m;
}

std::vector<std::string> logLines(const std::string& log) {
  std::vector<std::string> out;
  std::istringstream in(log);
  for (std::string line; std::getline(in, line);) {
    if (!line.empty()) out.push_back(line);
  }
  return out;
}

std::string optionsJson(const RenderOptions& o) {
  std::ostringstream j;
  j << "{\"pageWidth\":" << o.page_width << ",\"pageHeight\":" << o.page_height << ",\"scale\":" << o.scale
    << ",\"pageMarginTop\":" << o.margin_top << ",\"pageMarginBottom\":" << o.margin_bottom
    << ",\"pageMarginLeft\":" << o.margin_left << ",\"pageMarginRight\":" << o.margin_right
    << ",\"adjustPageHeight\":" << (o.adjust_page_height ? "true" : "false") << ",\"font\":\"" << o.font << "\""
    << ",\"breaks\":\"" << o.breaks << "\",\"svgBoundingBoxes\":true,\"svgViewBox\":true,\"xmlIdSeed\":1";
  // Smart breaks with threshold 0: every encoded system break is used.
  if (o.breaks == "smart") j << ",\"breaksSmartSb\":0.0";
  if (!o.header.empty()) j << ",\"header\":\"" << o.header << "\"";
  if (!o.footer.empty()) j << ",\"footer\":\"" << o.footer << "\"";
  if (o.spacing_staff) j << ",\"spacingStaff\":" << *o.spacing_staff;
  if (o.spacing_system) j << ",\"spacingSystem\":" << *o.spacing_system;
  j << "}";
  return j.str();
}

struct ViewBox {
  double x = 0, y = 0, w = 0, h = 0;
};

std::optional<ViewBox> parseViewBox(const char* s) {
  ViewBox v;
  std::istringstream in(s ? s : "");
  if (!(in >> v.x >> v.y >> v.w >> v.h) || v.w <= 0 || v.h <= 0) return std::nullopt;
  return v;
}

double parseLength(const char* s) { return s ? std::atof(s) : 0.0; }  // "2100px" → 2100

/// Sum of translate() transforms of the <g> ancestors below `stop`.
void translation(pugi::xml_node node, pugi::xml_node stop, double& dx, double& dy) {
  for (auto n = node.parent(); n && n != stop; n = n.parent()) {
    const std::string t = n.attribute("transform").as_string();
    const auto p = t.find("translate(");
    if (p == std::string::npos) continue;
    double x = 0, y = 0;
    std::string args = t.substr(p + 10);
    for (char& c : args) {
      if (c == ',' || c == ')') c = ' ';
    }
    std::istringstream in(args);
    in >> x >> y;
    dx += x;
    dy += y;
  }
}

/// Page geometry of the "bbox-<id>" rectangles of one SVG page.
void collectBoxes(const std::string& svg, int page, std::map<std::string, RenderedElement>& wanted,
                  RenderedPage& meta) {
  pugi::xml_document doc;
  if (!doc.load_string(svg.c_str())) return;
  const auto root = doc.child("svg");
  meta.width = parseLength(root.attribute("width").as_string());
  meta.height = parseLength(root.attribute("height").as_string());
  meta.view_box = root.attribute("viewBox").as_string();
  const auto outer = parseViewBox(root.attribute("viewBox").as_string());
  if (outer && meta.width <= 0) meta.width = outer->w;  // Verovio's svgViewBox mode: no width/height
  if (outer && meta.height <= 0) meta.height = outer->h;
  const auto inner = root.find_child_by_attribute("svg", "class", "definition-scale");
  const auto innerBox = parseViewBox(inner.attribute("viewBox").as_string());
  const double sx = outer && innerBox ? outer->w / innerBox->w : 1.0;
  const double sy = outer && innerBox ? outer->h / innerBox->h : 1.0;
  const double ox = innerBox ? innerBox->x : 0.0, oy = innerBox ? innerBox->y : 0.0;
  for (auto g : doc.select_nodes("//g[@id]")) {
    const std::string cls = std::string(" ") + g.node().attribute("class").as_string() + " ";
    if (cls.find(" bounding-box ") != std::string::npos) continue;
    const auto it = wanted.find(g.node().attribute("id").as_string());
    if (it == wanted.end()) continue;
    it->second.page = page;
    if (auto c = g.node().attribute("color")) it->second.color = c.as_string();
  }
  for (auto g : doc.select_nodes("//g[contains(concat(' ', @class, ' '), ' bounding-box ')]")) {
    const std::string id = g.node().attribute("id").as_string();
    if (id.rfind("bbox-", 0) != 0) continue;
    const auto it = wanted.find(id.substr(5));
    if (it == wanted.end()) continue;
    const auto rect = g.node().child("rect");
    if (!rect) continue;
    double dx = 0, dy = 0;
    translation(rect, inner, dx, dy);
    RenderedBox b;
    b.x = (rect.attribute("x").as_double() + dx - ox) * sx + (outer ? outer->x : 0.0);
    b.y = (rect.attribute("y").as_double() + dy - oy) * sy + (outer ? outer->y : 0.0);
    b.width = rect.attribute("width").as_double() * sx;
    b.height = rect.attribute("height").as_double() * sy;
    if (!std::isfinite(b.x) || !std::isfinite(b.y)) continue;
    it->second.page = page;
    it->second.box = b;
  }
}

/// The bounding-box groups are only needed for geometry; they are removed
/// from the delivered SVG (they are transparent but double the size).
std::string stripBoundingBoxes(const std::string& svg) {
  pugi::xml_document doc;
  if (!doc.load_string(svg.c_str(), pugi::parse_default | pugi::parse_declaration)) return svg;
  std::vector<pugi::xml_node> remove;
  for (auto g : doc.select_nodes("//g[contains(concat(' ', @class, ' '), ' bounding-box ') or "
                                 "contains(concat(' ', @class, ' '), ' content-bounding-box ')]")) {
    remove.push_back(g.node());
  }
  for (auto& n : remove) n.parent().remove_child(n);
  std::ostringstream out;
  doc.save(out, "", pugi::format_raw | pugi::format_no_declaration);
  return out.str();
}

}  // namespace

std::string defaultVerovioResourcePath() { return NAVASYNC_VEROVIO_DATA_DIR; }

VerovioRenderer::VerovioRenderer(std::string resource_path) : resource_path_(std::move(resource_path)) {}
VerovioRenderer::~VerovioRenderer() = default;

Result<std::unique_ptr<VerovioRenderer>> VerovioRenderer::create(const std::string& resource_path) {
  std::error_code ec;
  if (resource_path.empty() || !std::filesystem::is_directory(resource_path, ec)) {
    return makeError(ErrorCode::kIoError, "verovio: resource directory not found: '" + resource_path + "'");
  }
  std::lock_guard lock(verovioMutex());
  vrv::EnableLogToBuffer(true);
  vrv::Toolkit tk(false);
  if (!tk.SetResourcePath(resource_path)) {
    return makeError(ErrorCode::kIoError, "verovio: cannot load the fonts from '" + resource_path + "'");
  }
  return std::unique_ptr<VerovioRenderer>(new VerovioRenderer(resource_path));
}

std::string VerovioRenderer::version() const {
  std::lock_guard lock(verovioMutex());
  vrv::Toolkit tk(false);
  return tk.GetVersion();
}

Result<RenderOutput> VerovioRenderer::render(const std::string& musicxml, const RenderOptions& options,
                                             const std::vector<std::string>& ids) {
  if (auto st = options.validate(); !st) return st.error();
  if (musicxml.empty()) return makeError(ErrorCode::kInvalidArgument, "verovio: empty MusicXML");
  if (musicxml.size() > options.max_input_bytes) {
    return makeError(ErrorCode::kInvalidArgument, "verovio: MusicXML larger than the configured limit");
  }
  // Verovio accepts non-XML input without an error: check it first.
  {
    pugi::xml_document doc;
    const auto parsed = doc.load_buffer(musicxml.data(), musicxml.size());
    if (!parsed) {
      return makeError(ErrorCode::kInvalidArgument,
                       std::string("verovio: invalid MusicXML (not well-formed XML: ") + parsed.description() + ")");
    }
    const std::string root = doc.document_element().name();
    if (root != "score-partwise" && root != "score-timewise") {
      return makeError(ErrorCode::kInvalidArgument, "verovio: invalid MusicXML (root element '" + root + "')");
    }
  }
  RenderOutput out;
  out.renderer = name();
  std::map<std::string, RenderedElement> wanted;
  for (const auto& id : ids) wanted[id] = RenderedElement{id, 0, std::nullopt, {}};

  std::lock_guard lock(verovioMutex());
  vrv::EnableLogToBuffer(true);
  vrv::Toolkit tk(false);
  out.version = tk.GetVersion();
  if (!tk.SetResourcePath(resource_path_)) {
    return makeError(ErrorCode::kIoError, "verovio: cannot load the fonts from '" + resource_path_ + "'");
  }
  if (!tk.SetOptions(optionsJson(options))) {
    return makeError(ErrorCode::kInvalidArgument, "verovio: options rejected: " + tk.GetLog());
  }
  if (!tk.SetInputFrom("musicxml")) return makeError(ErrorCode::kInternal, "verovio: no MusicXML support in this build");
  const bool loaded = tk.LoadData(musicxml);
  out.import_warnings = logLines(tk.GetLog());
  if (!loaded) {
    std::string why = out.import_warnings.empty() ? "invalid MusicXML" : out.import_warnings.back();
    return makeError(ErrorCode::kProcessingFailed, "verovio: MusicXML import failed: " + why);
  }
  const int pages = tk.GetPageCount();
  if (pages <= 0) return makeError(ErrorCode::kProcessingFailed, "verovio: no page was laid out");
  if (pages > options.max_pages) {
    return makeError(ErrorCode::kResourceExhausted, "verovio: " + std::to_string(pages) + " pages exceed the limit of " +
                                                      std::to_string(options.max_pages));
  }
  for (int p = 1; p <= pages; ++p) {
    RenderedPage page;
    page.number = p;
    const std::string svg = tk.RenderToSVG(p, false);
    if (svg.empty()) return makeError(ErrorCode::kProcessingFailed, "verovio: page " + std::to_string(p) + " is empty");
    collectBoxes(svg, p, wanted, page);
    page.svg = stripBoundingBoxes(svg);
    out.pages.push_back(std::move(page));
  }
  out.render_warnings = logLines(tk.GetLog());
  for (const auto& id : ids) out.elements.push_back(wanted[id]);
  return out;
}

}  // namespace navasync
