#include "navasync/notation/score_renderer.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>

#include "navasync/io/json_reader.hpp"
#include "navasync/io/json_writer.hpp"

#ifdef NAVASYNC_WITH_VEROVIO
#include "navasync/notation/verovio_renderer.hpp"
#endif

namespace navasync {

Status RenderOptions::validate() const {
  auto bad = [](const std::string& m) { return makeError(ErrorCode::kInvalidArgument, "render options: " + m); };
  if (page_width < 100 || page_width > 100000) return bad("page_width must be 100..100000");
  if (page_height < 100 || page_height > 60000) return bad("page_height must be 100..60000");
  if (scale < 1 || scale > 1000) return bad("scale must be 1..1000");
  for (int m : {margin_top, margin_bottom, margin_left, margin_right}) {
    if (m < 0 || m > 500) return bad("margins must be 0..500");
  }
  if (margin_left + margin_right >= page_width || margin_top + margin_bottom >= page_height) {
    return bad("margins leave no room on the page");
  }
  if (spacing_staff && (*spacing_staff < 0 || *spacing_staff > 48)) return bad("spacing_staff must be 0..48");
  if (spacing_system && (*spacing_system < 0 || *spacing_system > 48)) return bad("spacing_system must be 0..48");
  if (font.empty() || font.find_first_of("\"\\/") != std::string::npos) return bad("invalid font name");
  if (max_pages < 1) return bad("max_pages must be >= 1");
  if (breaks != "auto" && breaks != "smart" && breaks != "encoded") return bad("breaks must be auto, smart or encoded");
  for (const std::string& h : {header, footer}) {
    if (!h.empty() && h != "auto" && h != "none" && h != "encoded" && h != "always") {
      return bad("header and footer must be auto, none, encoded or always");
    }
  }
  return okStatus();
}

std::string RenderOptions::json() const {
  JsonWriter w(0);
  w.beginObject();
  w.field("page_width", page_width).field("page_height", page_height).field("scale", scale);
  w.field("margin_top", margin_top).field("margin_bottom", margin_bottom);
  w.field("margin_left", margin_left).field("margin_right", margin_right);
  w.key("spacing_staff");
  spacing_staff ? w.value(*spacing_staff) : w.null();
  w.key("spacing_system");
  spacing_system ? w.value(*spacing_system) : w.null();
  w.field("adjust_page_height", adjust_page_height).field("font", font).field("breaks", breaks);
  w.field("units", "tenths of a millimetre (page, margins); percent (scale)");
  w.endObject();
  return w.str();
}

bool rendererAvailable() noexcept {
#ifdef NAVASYNC_WITH_VEROVIO
  return true;
#else
  return false;
#endif
}

Result<std::unique_ptr<ScoreRenderer>> makeScoreRenderer(const std::string& resource_path) {
#ifdef NAVASYNC_WITH_VEROVIO
  std::string path = resource_path;
  if (path.empty()) {
    if (const char* env = std::getenv("NAVASYNC_VEROVIO_DATA"); env && *env) path = env;
  }
  if (path.empty()) path = defaultVerovioResourcePath();
  auto r = VerovioRenderer::create(path);
  if (!r) return r.error();
  return std::unique_ptr<ScoreRenderer>(std::move(r).value());
#else
  (void)resource_path;
  return makeError(ErrorCode::kUnsupportedFormat,
                   "notation rendering is not available: the engine was built without Verovio "
                   "(configure with -DNAVASYNC_WITH_VEROVIO=ON, see docs/dependencies.md)");
#endif
}

std::string contentHash(const std::string& text) {
  std::uint64_t h = 1469598103934665603ULL;
  for (unsigned char c : text) {
    h ^= c;
    h *= 1099511628211ULL;
  }
  char buf[17];
  std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(h));
  return buf;
}

namespace {

void box(JsonWriter& w, const std::optional<RenderedBox>& b) {
  w.key("bbox");
  if (!b) {
    w.null();
    return;
  }
  w.beginObject().field("x", b->x, 2).field("y", b->y, 2).field("width", b->width, 2).field("height", b->height, 2);
  w.endObject();
}

void strings(JsonWriter& w, const char* key, const std::vector<std::string>& v) {
  w.key(key).beginArray();
  for (const auto& s : v) w.value(s);
  w.endArray();
}

}  // namespace

Result<PreviewRendering> renderPreview(const MusicXmlExport& preview, ScoreRenderer& renderer,
                                       const RenderOptions& options) {
  if (auto st = options.validate(); !st) return st.error();
  auto map = parseJson(preview.source_map_json);
  if (!map) return makeError(ErrorCode::kInvalidArgument, "render: invalid source map: " + map.error().message);
  PreviewRendering out;
  out.revision = contentHash(preview.musicxml);
  const auto& events = (*map)["events"].items();
  const auto& measures = (*map)["measures"].items();
  std::vector<std::string> errors;

  // Empty measures of inserted staff lines (blank pages) are drawn with
  // their full-measure rests even when no event exists yet.
  const bool blankMeasures = preview.measure_rests > 0 && !measures.empty();
  if ((preview.notes + preview.rests == 0 || events.empty()) && !blankMeasures) {
    // Nothing musical to draw (e.g. an empty strict export): no pages.
    out.status = "empty";
    out.output.renderer = renderer.name();
    out.output.version = renderer.version();
  } else {
    std::vector<std::string> ids;
    for (const auto& e : events) ids.push_back(e["musicxml_id"].asString());
    for (const auto& m : measures) ids.push_back(m["musicxml_id"].asString());
    auto rendered = renderer.render(preview.musicxml, options, ids);
    if (!rendered) return rendered.error();
    out.output = std::move(rendered).value();
    out.status = "rendered";
  }
  std::map<std::string, const RenderedElement*> found;
  for (const auto& e : out.output.elements) found[e.id] = &e;
  auto lookup = [&](const std::string& id) -> const RenderedElement* {
    const auto it = found.find(id);
    return it == found.end() || it->second->page == 0 ? nullptr : it->second;
  };

  // --- render map ---
  JsonWriter m(2);
  m.beginObject();
  m.field("format", "navasync.preview_render_map/1").field("revision", out.revision);
  m.field("coordinates", "SVG user units of the page's root viewBox; origin top-left, y down");
  m.key("events").beginArray();
  std::vector<std::string> unmapped;
  bool provisionalColoured = false, provisionalSeen = false;
  for (const auto& e : events) {
    const std::string xid = e["musicxml_id"].asString();
    const RenderedElement* r = out.status == "rendered" ? lookup(xid) : nullptr;
    const bool rest = e["kind"].asString() == "rest";
    if (r) {
      ++(rest ? out.mapped_rests : out.mapped_notes);
    } else {
      ++out.unmapped;
      unmapped.push_back(xid);
    }
    if (e["provisional"].asBool()) {
      provisionalSeen = true;
      provisionalColoured = provisionalColoured || (r && !r->color.empty());
    }
    m.beginObject();
    m.field("musicxml_id", xid).field("svg_id", r ? xid : "");
    m.field("kind", e["kind"].asString()).field("id", e["id"].asString());
    m.field("source_symbol_id", e["source_symbol_id"].asString());
    m.field("source_page_index", e["page_index"].asInt()).field("staff_index", e["staff_index"].asInt());
    m.field("measure_id", e["measure_id"].asString()).field("measure_musicxml_id", e["measure_musicxml_id"].asString());
    m.field("rendered_page", r ? r->page : 0);
    box(m, r ? r->box : std::nullopt);
    m.field("mapping", r ? (r->box ? "mapped" : "mapped_without_geometry") : "unmapped");
    m.field("chord", e["chord"].asBool()).field("provisional", e["provisional"].asBool());
    m.field("label", e["label"].asString());
    m.endObject();
  }
  m.endArray();
  m.key("measures").beginArray();
  for (const auto& me : measures) {
    const std::string xid = me["musicxml_id"].asString();
    const RenderedElement* r = out.status == "rendered" ? lookup(xid) : nullptr;
    m.beginObject();
    m.field("musicxml_id", xid).field("svg_id", r ? xid : "").field("part", me["part"].asString());
    m.field("number", me["number"].asInt()).field("measure_id", me["measure_id"].asString());
    m.field("rendered_page", r ? r->page : 0);
    box(m, r ? r->box : std::nullopt);
    m.field("provisional", me["provisional"].asBool()).field("padding", me["padding"].asBool());
    m.endObject();
  }
  m.endArray();
  m.endObject();
  out.map_json = m.str();

  // --- manifest ---
  std::vector<std::string> warnings = preview.warnings;
  if (out.status == "empty") warnings.push_back("no notes or rests were exported: nothing to render");
  if (out.unmapped > 0 && out.status == "rendered") {
    warnings.push_back(std::to_string(out.unmapped) + " exported event(s) not found in the rendered SVG");
  }
  if (provisionalSeen && out.status == "rendered" && !provisionalColoured) {
    warnings.push_back("provisional colouring not visible in the SVG; see the render map's provisional flags");
  }
  JsonWriter f(2);
  f.beginObject();
  f.field("format", "navasync.preview_render_manifest/1");
  f.field("renderer", out.output.renderer).field("renderer_version", out.output.version);
  f.field("status", out.status).field("policy", std::string(toString(preview.policy)));
  f.field("export_status", preview.status).field("revision", out.revision);
  f.field("page_count", static_cast<std::uint64_t>(out.output.pages.size()));
  f.key("pages").beginArray();
  for (const auto& p : out.output.pages) {
    char name[32];
    std::snprintf(name, sizeof name, "preview_page_%03d.svg", p.number);
    char id[16];
    std::snprintf(id, sizeof id, "page-%03d", p.number);
    f.beginObject().field("id", std::string(id)).field("number", p.number).field("file", std::string(name));
    f.field("width", p.width, 2).field("height", p.height, 2).field("view_box", p.view_box).endObject();
  }
  f.endArray();
  f.key("options").raw(options.json());
  f.field("provisional_colouring_in_svg", provisionalColoured);
  strings(f, "provisional_measures", preview.provisional_measures);
  strings(f, "warnings", warnings);
  f.field("note", "rendered pages are laid out anew; they do not correspond to the scanned pages");
  f.endObject();
  out.manifest_json = f.str();

  // --- report ---
  JsonWriter r(2);
  r.beginObject();
  r.field("format", "navasync.preview_render_report/1").field("status", out.status);
  r.field("rendered_pages", static_cast<std::uint64_t>(out.output.pages.size()));
  r.field("mapped_notes", out.mapped_notes).field("mapped_rests", out.mapped_rests);
  r.field("unmapped", out.unmapped);
  strings(r, "unmapped_ids", unmapped);
  r.key("unsupported_content").beginArray();
  for (const auto& o : preview.omitted) r.value(o.kind + " " + o.id + ": " + o.reason);
  r.endArray();
  strings(r, "missing_context", preview.missing_context);
  strings(r, "import_warnings", out.output.import_warnings);
  strings(r, "render_warnings", out.output.render_warnings);
  strings(r, "errors", errors);
  // Step 16.7: actual systems (requested ones are in the export report).
  const auto systems = renderedSystems(out.output.pages);
  r.key("systems").beginArray();
  for (const auto& s : systems) {
    r.beginObject().field("page", s.page);
    r.key("measures").beginArray();
    for (int mn : s.measures) r.value(static_cast<std::int64_t>(mn));
    r.endArray().endObject();
  }
  r.endArray();
  r.key("layout").beginObject();
  r.field("breaks", options.breaks).field("page_width", options.page_width);
  r.field("requested_page_width", options.requested_page_width ? options.requested_page_width : options.page_width);
  r.field("page_width_adjusted", options.requested_page_width != 0 && options.requested_page_width != options.page_width);
  r.key("requested_system_starts").beginArray();
  for (int v : preview.requested_system_starts) r.value(static_cast<std::int64_t>(v));
  r.endArray();
  r.key("actual_system_starts").beginArray();
  std::vector<int> actual;
  for (const auto& s : systems) {
    if (!s.measures.empty()) actual.push_back(s.measures.front());
  }
  for (int v : actual) r.value(static_cast<std::int64_t>(v));
  r.endArray();
  r.field("requested_exact", preview.requested_exact);
  r.field("requested_achieved", layoutAchieved(preview.requested_system_starts, preview.requested_exact, actual));
  r.endObject();
  r.endObject();
  out.report_json = r.str();
  return out;
}

bool layoutAchieved(const std::vector<int>& requested, bool exact, const std::vector<int>& actual) {
  if (requested.empty()) return true;
  if (exact) return actual == requested;
  return std::all_of(requested.begin(), requested.end(),
                     [&](int s) { return std::find(actual.begin(), actual.end(), s) != actual.end(); });
}

std::vector<RenderedSystem> renderedSystems(const std::vector<RenderedPage>& pages) {
  std::vector<RenderedSystem> out;
  for (const auto& p : pages) {
    const std::string& s = p.svg;
    std::size_t pos = 0;
    while ((pos = s.find("<g ", pos)) != std::string::npos) {
      const std::size_t end = s.find('>', pos);
      if (end == std::string::npos) break;
      const std::string tag = s.substr(pos, end - pos);
      pos = end;
      auto attr = [&](const char* name) -> std::string {
        const std::string key = std::string(" ") + name + "=\"";
        const auto a = tag.find(key);
        if (a == std::string::npos) return {};
        const auto b = tag.find('"', a + key.size());
        return b == std::string::npos ? std::string() : tag.substr(a + key.size(), b - a - key.size());
      };
      const std::string cls = attr("class");
      if (cls == "system") {
        out.push_back({p.number, {}});
      } else if (cls == "measure" && !out.empty()) {
        const std::string id = attr("id");
        const auto m = id.rfind("-m");
        if (m != std::string::npos && m + 2 < id.size()) {
          try {
            out.back().measures.push_back(std::stoi(id.substr(m + 2)));
          } catch (...) {  // not a NavaSync measure id
          }
        }
      }
    }
  }
  return out;
}

}  // namespace navasync
