#pragma once

// Step 16.5.2: offline rendering of the MusicXML preview into SVG notation.
//
// ScoreRenderer is the engine-side abstraction; the only implementation is
// VerovioRenderer (verovio_renderer.hpp), compiled when NAVASYNC_WITH_VEROVIO
// is on. renderPreview() combines a 16.5.1 MusicXmlExport with a renderer and
// produces the render artifacts (SVG pages, manifest, map, report). Rendering
// reads only the MusicXML; it never touches recognition data or images.

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "navasync/common/result.hpp"
#include "navasync/notation/musicxml.hpp"

namespace navasync {

/// Rendering configuration. Units are Verovio's: tenths of a millimetre for
/// the page (2100 × 2970 = A4), scale in percent.
struct RenderOptions {
  int page_width = 2100;
  int page_height = 2970;
  int scale = 40;
  int margin_top = 50;
  int margin_bottom = 50;
  int margin_left = 50;
  int margin_right = 50;
  /// Extra space between staves / systems (in half staff spaces); unset = renderer default.
  std::optional<int> spacing_staff;
  std::optional<int> spacing_system;
  /// Shrinks each page to its content height (the last page is usually shorter).
  bool adjust_page_height = false;
  /// SMuFL font of the renderer ("Leipzig", "Bravura", "Leland", ...).
  std::string font = "Leipzig";
  /// Step 16.7: system breaks: "auto" (the renderer fills systems; encoded
  /// breaks ignored) or "smart" (every encoded system break is honoured and
  /// systems that overflow still wrap) or "encoded" (blank score creation:
  /// exactly the encoded system and page breaks).
  std::string breaks = "auto";
  /// Page width the caller asked for when the layout fit enlarged the
  /// layout page (0 = not adjusted); reported, never used for rendering.
  int requested_page_width = 0;
  /// Step 21.5: page header / footer of the renderer ("auto", "none",
  /// "encoded", "always"); empty = the renderer's default.
  std::string header;
  std::string footer;
  /// Refuses inputs above these sizes (protects the engine).
  std::size_t max_input_bytes = 32u << 20;
  int max_pages = 500;

  [[nodiscard]] Status validate() const;
  /// Compact JSON of the options (for the manifest).
  [[nodiscard]] std::string json() const;
};

/// Geometry of a rendered element in its page's SVG user units (the units of
/// RenderedPage::view_box; origin top-left, y down).
struct RenderedBox {
  double x = 0, y = 0, width = 0, height = 0;
};

struct RenderedElement {
  std::string id;  // MusicXML id = SVG id (the renderer keeps them)
  int page = 0;    // 1-based rendered page, 0 when not found
  std::optional<RenderedBox> box;
  /// Colour attribute of the rendered element ("" when none).
  std::string color;
};

struct RenderedPage {
  int number = 0;  // 1-based
  std::string svg;
  double width = 0, height = 0;  // root <svg> width / height (px)
  std::string view_box;          // root viewBox: "0 0 W H"
};

struct RenderOutput {
  std::string renderer;  // "verovio"
  std::string version;
  std::vector<RenderedPage> pages;
  /// Requested ids that were looked up (found or not), in request order.
  std::vector<RenderedElement> elements;
  std::vector<std::string> import_warnings;  // renderer log while loading
  std::vector<std::string> render_warnings;  // renderer log while rendering
};

class ScoreRenderer {
 public:
  virtual ~ScoreRenderer() = default;
  [[nodiscard]] virtual std::string name() const = 0;
  [[nodiscard]] virtual std::string version() const = 0;
  /// Renders `musicxml`; `ids` are element ids whose page and geometry are wanted.
  [[nodiscard]] virtual Result<RenderOutput> render(const std::string& musicxml, const RenderOptions& options,
                                                    const std::vector<std::string>& ids) = 0;
};

/// True when the engine was built with a renderer (NAVASYNC_WITH_VEROVIO).
bool rendererAvailable() noexcept;
/// The built-in renderer. `resource_path` is the renderer's data directory
/// (fonts); empty = NAVASYNC_VEROVIO_DATA, then the build-time default.
/// kUnsupported when no renderer was built; kIoError when the resources are missing.
Result<std::unique_ptr<ScoreRenderer>> makeScoreRenderer(const std::string& resource_path = {});

/// The render of one preview with its artifacts.
struct PreviewRendering {
  /// "rendered" (pages with notation), "empty" (nothing to render: no
  /// notes or rests exported; no pages), "failed" is reported as an error.
  std::string status;
  std::string revision;  // content hash of the MusicXML rendered
  RenderOutput output;
  std::string manifest_json;  // preview_render_manifest.json (navasync.preview_render_manifest/1)
  std::string map_json;       // preview_render_map.json (navasync.preview_render_map/1)
  std::string report_json;    // preview_render_report.json (navasync.preview_render_report/1)
  int mapped_notes = 0, mapped_rests = 0, unmapped = 0;
};

/// Renders `preview` (16.5.1) with `renderer`; maps every source-map event
/// to its SVG element and page. Never modifies `preview`.
/// Step 16.7: the measures (1-based column numbers, from the MusicXML
/// measure ids "P1-m<N>") of each rendered system, page by page.
struct RenderedSystem {
  int page = 0;  // 1-based rendered page
  std::vector<int> measures;
};
std::vector<RenderedSystem> renderedSystems(const std::vector<RenderedPage>& pages);

/// Whether rendered system starts satisfy the requested ones (equal when
/// `exact`, else a superset).
bool layoutAchieved(const std::vector<int>& requested, bool exact, const std::vector<int>& actual);

Result<PreviewRendering> renderPreview(const MusicXmlExport& preview, ScoreRenderer& renderer,
                                       const RenderOptions& options);

/// FNV-1a 64-bit hex digest (revision of a preview).
std::string contentHash(const std::string& text);

}  // namespace navasync
