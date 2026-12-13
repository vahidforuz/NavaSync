#pragma once

// Verovio (https://www.verovio.org, LGPL-3.0, linked dynamically) as the
// ScoreRenderer. Only compiled when NAVASYNC_WITH_VEROVIO is on; Verovio's
// headers are not exposed here. Verovio keeps logging state globally, so
// every call is serialised behind one process-wide mutex.
//
// MusicXML ids of <note> (also rests and measure rests) and <measure> are
// kept by Verovio's importer and become the SVG <g> ids; with bounding boxes
// enabled, each element also has a "bbox-<id>" rectangle, from which page
// and geometry are read.

#include <memory>
#include <string>

#include "navasync/notation/score_renderer.hpp"

namespace navasync {

class VerovioRenderer final : public ScoreRenderer {
 public:
  /// Fails (kIoError) when the font resources cannot be loaded from `resource_path`.
  static Result<std::unique_ptr<VerovioRenderer>> create(const std::string& resource_path);
  ~VerovioRenderer() override;

  [[nodiscard]] std::string name() const override { return "verovio"; }
  [[nodiscard]] std::string version() const override;
  [[nodiscard]] Result<RenderOutput> render(const std::string& musicxml, const RenderOptions& options,
                                            const std::vector<std::string>& ids) override;

 private:
  explicit VerovioRenderer(std::string resource_path);
  std::string resource_path_;
};

/// Build-time default data directory (empty when unknown).
std::string defaultVerovioResourcePath();

}  // namespace navasync
