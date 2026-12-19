#pragma once

// Step 21.5: vector PDF from rendered score pages.
//
// The input is the SVG of each rendered page (Verovio output of the current
// edited score, optionally with the annotation layer already composed). The
// subset of SVG that Verovio writes is converted to PDF path and text
// objects through PDFium: notation stays vector (no rasterisation), text is
// set in embedded TrueType fonts (Unicode, CID-keyed). Anything outside the
// supported subset is counted in the report, never dropped silently.

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "navasync/common/result.hpp"

namespace navasync {

struct PdfFontFiles {
  std::string serif, serif_bold, serif_italic, serif_bold_italic;  // text (Verovio "Times, serif")
  std::string sans;                                                 // annotation text ("sans-serif")
  std::string music;                                                // SMuFL text glyphs (Leipzig)
};

struct PdfWriteOptions {
  /// Paper in PostScript points (1/72 inch).
  double page_width_pt = 595.2756;   // A4
  double page_height_pt = 841.8898;
  /// Page numbers centred in the bottom margin: "{n}" and "{N}" are
  /// replaced by the page number and the page count.
  bool page_numbers = false;
  std::string page_number_format = "{n} / {N}";
  double page_number_size_pt = 9;
  /// Distance of the page number baseline from the bottom edge.
  double page_number_offset_pt = 20;
  PdfFontFiles fonts;
  /// Limits (defensive; the renderer's own limits are far below them).
  std::size_t max_pages = 2000;
  std::size_t max_svg_bytes = 64u * 1024u * 1024u;
};

struct PdfWriteReport {
  int pages = 0;
  int paths = 0;
  int texts = 0;
  std::int64_t bytes = 0;
  /// Elements outside the supported subset (name → count): reported, not drawn.
  std::map<std::string, int> skipped;
  std::vector<std::string> warnings;
  [[nodiscard]] std::string toJson() const;
};

/// Parses a page size request: "a4" | "a3" | "letter" and "portrait" |
/// "landscape" → points. Unknown names are an error.
Result<std::pair<double, double>> paperSizePoints(const std::string& paper, const std::string& orientation);

/// Whether this build can write PDF (PDFium present).
bool pdfWriterAvailable() noexcept;

/// Writes `svg_pages` (one per PDF page, in order) to `path`. The file is
/// written to a temporary name first and renamed: a failure leaves no
/// partial file and never touches an existing file other than `path`.
Result<PdfWriteReport> writeSvgPagesToPdf(const std::vector<std::string>& svg_pages, const PdfWriteOptions& options,
                                          const std::string& path);

/// The page count of a PDF file (for previews).
Result<int> pdfFilePageCount(const std::string& path);

/// Renders one page (0-based) of a PDF file to RGBA, the larger side
/// `max_dimension` pixels, white background.
struct RgbaImage {
  int width = 0, height = 0;
  std::vector<std::uint8_t> pixels;  // width * height * 4
};
Result<RgbaImage> renderPdfFilePage(const std::string& path, int page, int max_dimension);

}  // namespace navasync
