#include "navasync/io/json_writer.hpp"
#include "navasync/pipeline/omr_pipeline.hpp"

namespace navasync {

namespace {

void writeMatrix(JsonWriter& w, const cv::Matx23d& m) {
  w.beginArray();
  for (int r = 0; r < 2; ++r) {
    w.beginArray();
    for (int c = 0; c < 3; ++c) w.value(m(r, c), 9);
    w.endArray();
  }
  w.endArray();
}

void writeSize(JsonWriter& w, std::string_view key, cv::Size s) {
  w.key(key).beginObject().field("width", s.width).field("height", s.height).endObject();
}

void writeWarnings(JsonWriter& w, const std::vector<std::string>& warnings) {
  w.key("warnings").beginArray();
  for (const auto& s : warnings) w.value(s);
  w.endArray();
}

void writePageMetadata(JsonWriter& w, const PageMetadata& m) {
  w.key("page").beginObject();
  w.field("index", static_cast<std::uint64_t>(m.index));
  w.field("width_pt", m.width_pt).field("height_pt", m.height_pt);
  w.field("pdf_rotation_deg", m.pdf_rotation_deg);
  w.field("pixel_width", m.pixel_width).field("pixel_height", m.pixel_height);
  w.field("dpi_x", m.dpi_x).field("dpi_y", m.dpi_y).field("dpi_known", m.dpi_known);
  w.field("source_channels", m.source_channels).field("source_bit_depth", m.source_bit_depth);
  w.endObject();
}

void writeStaff(JsonWriter& w, const Staff& s) {
  w.beginObject();
  w.field("index", s.index).field("system", s.system_index).field("confidence", s.confidence);
  if (!s.inserted_system.empty()) w.field("inserted_system", s.inserted_system);  // step 16.9: synthetic
  w.key("bounds").beginObject().field("x", s.bounds.x).field("y", s.bounds.y).field("width", s.bounds.width)
      .field("height", s.bounds.height).endObject();
  const auto& g = s.geometry;
  w.key("geometry").beginObject();
  w.field("interline", g.interline).field("line_thickness", g.line_thickness);
  w.field("left", g.left).field("right", g.right).field("top", g.top).field("bottom", g.bottom);
  w.field("angle_deg", g.angle_deg);
  w.endObject();
  w.key("lines").beginArray();
  for (const StaffLine& l : s.lines) {
    w.beginObject();
    w.field("thickness", l.thickness).field("coverage", l.coverage).field("left", l.left).field("right", l.right);
    // Samples as [x, y, observed] triples (compact).
    w.key("points").beginArray();
    for (std::size_t i = 0; i < l.points.size(); ++i) {
      JsonWriter& row = w.beginArray();
      row.value(l.points[i].x, 1).value(l.points[i].y, 2).value(static_cast<int>(l.observed[i]));
      w.endArray();
    }
    w.endArray();
    w.endObject();
  }
  w.endArray();
  w.endObject();
}

}  // namespace

std::string pageResultToJson(const PageResult& p, int indent) {
  JsonWriter w(indent);
  w.beginObject();
  w.field("format", "navasync.page/1");
  writePageMetadata(w, p.page);
  writeSize(w, "original_size", p.original.size());
  w.field("elapsed_ms", p.elapsed_ms, 1);

  const auto& pre = p.preprocessing;
  w.key("preprocessing").beginObject();
  w.field("threshold", pre.threshold, 2).field("ink_ratio", pre.ink_ratio, 5).field("blank_page", pre.blank_page);
  writeWarnings(w, pre.warnings);
  w.endObject();

  const auto& d = p.deskew;
  w.key("deskew").beginObject();
  w.field("skew_angle_deg", d.skew_angle_deg).field("skew_confidence", d.skew_confidence);
  w.field("orientation_deg", d.orientation_deg).field("orientation_confidence", d.orientation_confidence);
  w.field("skew_corrected", d.skew_corrected).field("orientation_corrected", d.orientation_corrected);
  w.field("reliable", d.reliable);
  w.key("transform").beginObject();
  writeSize(w, "source_size", d.transform.source_size);
  writeSize(w, "target_size", d.transform.target_size);
  w.key("forward");
  writeMatrix(w, d.transform.forward);
  w.key("inverse");
  writeMatrix(w, d.transform.inverse);
  w.endObject();
  writeWarnings(w, d.warnings);
  w.endObject();

  const auto& st = p.staves;
  w.key("staff_detection").beginObject();
  w.field("coordinate_space", "deskewed");
  writeSize(w, "image_size", st.image_size);
  w.field("global_interline", st.global_interline).field("global_line_thickness", st.global_line_thickness);
  w.key("interline_candidates").beginArray();
  for (double c : st.interline_candidates) w.value(c);
  w.endArray();
  w.field("staff_count", static_cast<std::uint64_t>(st.staves.size())).field("system_count", st.system_count);
  w.field("confidence", st.confidence);
  writeWarnings(w, st.warnings);
  w.key("staves").beginArray();
  for (const auto& s : st.staves) writeStaff(w, s);
  w.endArray();
  w.endObject();

  const auto& r = p.removal;
  w.key("staff_removal").beginObject();
  w.field("performed", r.performed);
  w.field("removed_pixels", static_cast<std::uint64_t>(r.removed_pixels));
  w.field("protected_pixels", static_cast<std::uint64_t>(r.protected_pixels));
  w.field("reconstructed_runs", static_cast<std::uint64_t>(r.reconstructed_runs));
  w.field("trimmed_contacts", static_cast<std::uint64_t>(r.trimmed_contacts));
  w.field("residue_pixels", static_cast<std::uint64_t>(r.residue_pixels));
  writeWarnings(w, r.warnings);
  w.endObject();

  writeWarnings(w, p.warnings);
  w.endObject();
  return w.str();
}

std::string documentSummaryToJson(const DocumentMetadata& m, const std::vector<PageResult>& pages, int indent) {
  JsonWriter w(indent);
  w.beginObject();
  w.field("format", "navasync.document/1");
  w.key("document").beginObject();
  w.field("source", m.source_path.string()).field("type", std::string(toString(m.format)));
  w.field("file_size_bytes", static_cast<std::uint64_t>(m.file_size_bytes)).field("content_hash", m.content_hash);
  w.field("page_count", static_cast<std::uint64_t>(m.page_count)).field("pdf_version", m.pdf_version);
  w.field("title", m.title).field("author", m.author).field("subject", m.subject);
  w.field("creator", m.creator).field("producer", m.producer);
  w.field("creation_date", m.creation_date).field("modification_date", m.modification_date);
  w.endObject();
  w.key("pages").beginArray();
  for (const auto& p : pages) {
    w.beginObject();
    w.field("index", static_cast<std::uint64_t>(p.page_index));
    w.field("staves", static_cast<std::uint64_t>(p.staves.staves.size())).field("systems", p.staves.system_count);
    w.field("staff_confidence", p.staves.confidence);
    w.field("skew_angle_deg", p.deskew.skew_angle_deg).field("orientation_deg", p.deskew.orientation_deg);
    w.field("elapsed_ms", p.elapsed_ms, 1);
    w.field("recognition_performed", p.recognition.performed);
    w.field("symbols", static_cast<std::uint64_t>(p.recognition.graph.symbols().size()));
    w.field("relationships", static_cast<std::uint64_t>(p.recognition.graph.relationships().size()));
    writeWarnings(w, p.warnings);
    w.endObject();
  }
  w.endArray();
  w.endObject();
  return w.str();
}

}  // namespace navasync
