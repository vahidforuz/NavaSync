// C entry points: argument checks, exception barrier, error mapping and
// ownership transfer of strings and images. All work is done by Session.

#include "navasync/navasync_c.h"

#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>

#include <opencv2/imgproc.hpp>

#include "navasync/common/logging.hpp"
#include "navasync/document/document.hpp"
#include "navasync/io/json_reader.hpp"
#include "navasync/io/json_writer.hpp"
#include "navasync/notation/pdf_writer.hpp"
#include "session.hpp"

using navasync::ErrorCode;
using navasync::capi::Session;

struct ns_session {
  Session impl;
};

namespace {

thread_local std::string g_last_error;

ns_status mapError(const navasync::Error& e) {
  g_last_error = e.message;
  if (e.code == navasync::capi::kStateCode) return NS_ERR_STATE;
  if (e.code == navasync::capi::kCancelledCode) return NS_ERR_CANCELLED;
  switch (e.code) {
    case ErrorCode::kInvalidArgument:
    case ErrorCode::kOutOfRange: return NS_ERR_INVALID_ARGUMENT;
    case ErrorCode::kFileNotFound:
    case ErrorCode::kIoError:
    case ErrorCode::kCorruptedData:
    case ErrorCode::kPasswordProtected: return NS_ERR_IO;
    case ErrorCode::kUnsupportedFormat: return NS_ERR_UNSUPPORTED;
    case ErrorCode::kResourceExhausted:
    case ErrorCode::kProcessingFailed: return NS_ERR_PROCESSING;
    default: return NS_ERR_INTERNAL;
  }
}

ns_status fail(ns_status code, const char* message) {
  g_last_error = message;
  return code;
}

ns_status ok() {
  g_last_error.clear();
  return NS_OK;
}

char* dupString(const std::string& s) {
  char* out = static_cast<char*>(std::malloc(s.size() + 1));
  if (!out) return nullptr;
  std::memcpy(out, s.data(), s.size());
  out[s.size()] = '\0';
  return out;
}

/// Wraps a body that returns ns_status in an exception barrier.
template <typename F>
ns_status guarded(F&& body) {
  try {
    return body();
  } catch (const std::bad_alloc&) {
    return fail(NS_ERR_PROCESSING, "out of memory");
  } catch (const std::exception& e) {
    g_last_error = std::string("internal error: ") + e.what();
    return NS_ERR_INTERNAL;
  } catch (...) {
    return fail(NS_ERR_INTERNAL, "internal error: unknown exception");
  }
}

ns_status fillImage(const cv::Mat& rgba, int32_t max_dimension, ns_image* out) {
  cv::Mat m = rgba;
  const int larger = std::max(m.cols, m.rows);
  if (max_dimension > 0 && larger > max_dimension) {
    const double f = static_cast<double>(max_dimension) / larger;
    cv::resize(rgba, m, cv::Size(std::max(1, static_cast<int>(m.cols * f + 0.5)), std::max(1, static_cast<int>(m.rows * f + 0.5))),
               0, 0, cv::INTER_AREA);
  }
  const std::size_t stride = static_cast<std::size_t>(m.cols) * 4;
  auto* pixels = static_cast<uint8_t*>(std::malloc(stride * static_cast<std::size_t>(m.rows)));
  if (!pixels) return fail(NS_ERR_PROCESSING, "out of memory");
  for (int y = 0; y < m.rows; ++y) std::memcpy(pixels + stride * static_cast<std::size_t>(y), m.ptr(y), stride);
  out->width = m.cols;
  out->height = m.rows;
  out->stride = static_cast<int32_t>(stride);
  out->pixels = pixels;
  return ok();
}

// --- engine log capture ------------------------------------------------------

struct LogLine {
  navasync::LogLevel level;
  std::string component;
  std::string message;
};

std::mutex g_log_mutex;
std::deque<LogLine> g_log;
constexpr std::size_t kMaxLog = 2000;

void installLogSink() {
  static std::once_flag once;
  std::call_once(once, [] {
    navasync::setLogLevel(navasync::LogLevel::kInfo);
    navasync::setLogSink([](navasync::LogLevel level, std::string_view component, std::string_view message) {
      std::lock_guard lock(g_log_mutex);
      g_log.push_back({level, std::string(component), std::string(message)});
      while (g_log.size() > kMaxLog) g_log.pop_front();
    });
  });
}

/// Wraps a Result<std::string>-returning call: stores the string in *out.
template <typename F>
ns_status stringResult(char** out, F&& body) {
  if (out) *out = nullptr;
  return guarded([&] {
    auto r = body();
    if (!r) return mapError(r.error());
    if (out) {
      *out = dupString(*r);
      if (!*out) return fail(NS_ERR_PROCESSING, "out of memory");
    }
    return ok();
  });
}

}  // namespace

namespace {

navasync::Result<navasync::PdfWriteOptions> pdfOptionsOf(const char* request_json) {
  using namespace navasync;
  PdfWriteOptions o;
  if (!request_json || !*request_json) return o;
  auto parsed = parseJson(request_json);
  if (!parsed) return makeError(ErrorCode::kInvalidArgument, "pdf: " + parsed.error().message);
  const JsonValue& r = *parsed;
  if (r.has("page_width_pt") || r.has("page_height_pt")) {
    o.page_width_pt = r["page_width_pt"].asNumber(o.page_width_pt);
    o.page_height_pt = r["page_height_pt"].asNumber(o.page_height_pt);
  } else {
    auto size = paperSizePoints(r["paper"].asString("a4"), r["orientation"].asString("portrait"));
    if (!size) return size.error();
    o.page_width_pt = size->first;
    o.page_height_pt = size->second;
  }
  o.page_numbers = r["page_numbers"].asBool(false);
  o.page_number_format = r["page_number_format"].asString(o.page_number_format);
  o.page_number_offset_pt = r["page_number_offset_pt"].asNumber(o.page_number_offset_pt);
  o.page_number_size_pt = r["page_number_size_pt"].asNumber(o.page_number_size_pt);
  if (!(o.page_number_size_pt > 0 && o.page_number_size_pt <= 72) ||
      !(o.page_number_offset_pt >= 0 && o.page_number_offset_pt < o.page_height_pt)) {
    return makeError(ErrorCode::kInvalidArgument, "pdf: invalid page number size or offset");
  }
  const JsonValue& f = r["fonts"];
  o.fonts.serif = f["serif"].asString();
  o.fonts.serif_bold = f["serif_bold"].asString();
  o.fonts.serif_italic = f["serif_italic"].asString();
  o.fonts.serif_bold_italic = f["serif_bold_italic"].asString();
  o.fonts.sans = f["sans"].asString();
  o.fonts.music = f["music"].asString();
  return o;
}

}  // namespace

extern "C" {

int32_t ns_abi_version(void) { return NS_ABI_VERSION; }

const char* ns_engine_version(void) { return "0.1.0"; }

int32_t ns_pdf_supported(void) { return navasync::DocumentImporter::pdfSupported() ? 1 : 0; }

char* ns_last_error(void) { return dupString(g_last_error); }

void ns_string_free(char* s) { std::free(s); }

void ns_image_free(ns_image* image) {
  if (!image) return;
  std::free(image->pixels);
  image->pixels = nullptr;
  image->width = image->height = image->stride = 0;
}

char* ns_log_drain(void) {
  try {
    installLogSink();
    std::deque<LogLine> lines;
    {
      std::lock_guard lock(g_log_mutex);
      lines.swap(g_log);
    }
    navasync::JsonWriter w(0);
    w.beginArray();
    for (const auto& l : lines) {
      w.beginObject();
      w.field("level", std::string(navasync::toString(l.level)));
      w.field("component", l.component).field("message", l.message);
      w.endObject();
    }
    w.endArray();
    return dupString(w.str());
  } catch (...) {
    return dupString("[]");
  }
}

void ns_log_set_level(int32_t level) {
  installLogSink();
  if (level < 0) level = 0;
  if (level > 5) level = 5;
  navasync::setLogLevel(static_cast<navasync::LogLevel>(level));
}

ns_session* ns_session_create(void) {
  try {
    installLogSink();
    return new ns_session();
  } catch (...) {
    g_last_error = "cannot create session";
    return nullptr;
  }
}

void ns_session_destroy(ns_session* session) {
  try {
    delete session;
  } catch (...) {
  }
}

ns_status ns_session_open(ns_session* session, const char* path) {
  if (!session || !path) return fail(NS_ERR_INVALID_ARGUMENT, "null argument");
  return guarded([&] {
    auto st = session->impl.open(path);
    return st ? ok() : mapError(st.error());
  });
}

ns_status ns_session_close(ns_session* session) {
  if (!session) return fail(NS_ERR_INVALID_ARGUMENT, "null session");
  return guarded([&] {
    session->impl.close();
    return ok();
  });
}

int32_t ns_session_page_count(ns_session* session) {
  if (!session) return 0;
  try {
    return session->impl.pageCount();
  } catch (...) {
    return 0;
  }
}

ns_status ns_session_set_parameter(ns_session* session, const char* name, const char* value) {
  if (!session || !name || !value) return fail(NS_ERR_INVALID_ARGUMENT, "null argument");
  return guarded([&] {
    auto st = session->impl.setParameter(name, value);
    return st ? ok() : mapError(st.error());
  });
}

ns_status ns_session_reset_parameters(ns_session* session) {
  if (!session) return fail(NS_ERR_INVALID_ARGUMENT, "null session");
  return guarded([&] {
    if (session->impl.running()) return fail(NS_ERR_STATE, "busy: a recognition run is in progress");
    session->impl.resetParameters();
    return ok();
  });
}

ns_status ns_session_run(ns_session* session, int32_t page, int32_t stage, int32_t mode) {
  if (!session) return fail(NS_ERR_INVALID_ARGUMENT, "null session");
  return guarded([&] {
    auto st = session->impl.run(page, stage, mode);
    return st ? ok() : mapError(st.error());
  });
}

void ns_session_cancel(ns_session* session) {
  if (session) session->impl.cancel();
}

ns_status ns_session_invalidate(ns_session* session, int32_t page, int32_t from_stage, int32_t reset) {
  if (!session) return fail(NS_ERR_INVALID_ARGUMENT, "null session");
  return guarded([&] {
    auto st = session->impl.invalidate(page, from_stage, reset != 0);
    return st ? ok() : mapError(st.error());
  });
}

int32_t ns_session_stage_state(ns_session* session, int32_t page, int32_t stage) {
  if (!session) return NS_STATE_UNAVAILABLE;
  try {
    return session->impl.stageState(page, stage);
  } catch (...) {
    return NS_STATE_UNAVAILABLE;
  }
}

int32_t ns_session_progress(ns_session* session, int32_t* page, int32_t* stage) {
  if (!session) return 0;
  int p = -1, s = 0;
  const bool running = session->impl.progress(p, s);
  if (page) *page = p;
  if (stage) *stage = s;
  return running ? 1 : 0;
}

char* ns_session_json(ns_session* session, int32_t page, int32_t kind) {
  if (!session) {
    g_last_error = "null session";
    return nullptr;
  }
  try {
    auto r = session->impl.json(page, kind);
    if (!r) {
      mapError(r.error());
      return nullptr;
    }
    g_last_error.clear();
    return dupString(*r);
  } catch (const std::exception& e) {
    g_last_error = std::string("internal error: ") + e.what();
    return nullptr;
  } catch (...) {
    g_last_error = "internal error";
    return nullptr;
  }
}

char* ns_session_context_at(ns_session* session, int32_t page, int32_t staff,
                            const char* measure_id, double x) {
  if (!session || !measure_id) {
    fail(NS_ERR_INVALID_ARGUMENT, "null argument");
    return nullptr;
  }
  char* out = nullptr;
  (void)stringResult(&out, [&] { return session->impl.contextAt(page, staff, measure_id, x); });
  return out;
}

ns_status ns_session_recalculate_context(ns_session* session, int32_t page) {
  if (!session) return fail(NS_ERR_INVALID_ARGUMENT, "null session");
  return guarded([&] {
    auto st = session->impl.recalculateContext(page);
    return st ? ok() : mapError(st.error());
  });
}

ns_status ns_session_image(ns_session* session, int32_t page, int32_t view, int32_t max_dimension, ns_image* out) {
  if (!session || !out) return fail(NS_ERR_INVALID_ARGUMENT, "null argument");
  *out = ns_image{0, 0, 0, nullptr};
  return guarded([&] {
    auto r = session->impl.image(page, view);
    if (!r) return mapError(r.error());
    return fillImage(*r, max_dimension, out);
  });
}

ns_status ns_session_thumbnail(ns_session* session, int32_t page, int32_t max_dimension, ns_image* out) {
  if (!session || !out) return fail(NS_ERR_INVALID_ARGUMENT, "null argument");
  *out = ns_image{0, 0, 0, nullptr};
  return guarded([&] {
    auto r = session->impl.thumbnail(page);
    if (!r) return mapError(r.error());
    return fillImage(*r, max_dimension > 0 ? max_dimension : 256, out);
  });
}

ns_status ns_session_export(ns_session* session, int32_t page, const char* directory, int32_t debug,
                            int32_t overlays) {
  if (!session || !directory) return fail(NS_ERR_INVALID_ARGUMENT, "null argument");
  return guarded([&] {
    auto st = session->impl.exportArtifacts(page, directory, debug != 0, overlays != 0);
    return st ? ok() : mapError(st.error());
  });
}

ns_status ns_session_export_document(ns_session* session, const char* directory, int32_t debug,
                                     int32_t overlays) {
  if (!session || !directory) return fail(NS_ERR_INVALID_ARGUMENT, "null argument");
  return guarded([&] {
    auto st = session->impl.exportDocument(directory, debug != 0, overlays != 0);
    return st ? ok() : mapError(st.error());
  });
}

ns_status ns_session_edit(ns_session* session, int32_t page, const char* request_json, char** result_json) {
  if (result_json) *result_json = nullptr;
  if (!session || !request_json) return fail(NS_ERR_INVALID_ARGUMENT, "null argument");
  return stringResult(result_json, [&] { return session->impl.edit(page, request_json); });
}

ns_status ns_session_undo(ns_session* session, int32_t page, char** label) {
  if (label) *label = nullptr;
  if (!session) return fail(NS_ERR_INVALID_ARGUMENT, "null argument");
  return stringResult(label, [&] { return session->impl.undo(page); });
}

ns_status ns_session_import_corrections(ns_session* session, int32_t page, const char* correction_set_json) {
  if (!session || !correction_set_json) return fail(NS_ERR_INVALID_ARGUMENT, "null argument");
  return guarded([&] {
    auto st = session->impl.importCorrections(page, correction_set_json);
    return st ? ok() : mapError(st.error());
  });
}

ns_status ns_session_discard_corrections(ns_session* session, int32_t page) {
  if (!session) return fail(NS_ERR_INVALID_ARGUMENT, "null session");
  return guarded([&] {
    auto st = session->impl.discardCorrections(page);
    return st ? ok() : mapError(st.error());
  });
}

ns_status ns_session_redo(ns_session* session, int32_t page, char** label) {
  if (label) *label = nullptr;
  if (!session) return fail(NS_ERR_INVALID_ARGUMENT, "null argument");
  return stringResult(label, [&] { return session->impl.redo(page); });
}

ns_status ns_session_recalculate_ledger_lines(ns_session* session, int32_t page, int32_t redetect,
                                              char** result_json) {
  if (result_json) *result_json = nullptr;
  if (!session) return fail(NS_ERR_INVALID_ARGUMENT, "null argument");
  return stringResult(result_json, [&] { return session->impl.recalculateLedgerLines(page, redetect != 0); });
}

char* ns_session_note_pitch(ns_session* session, int32_t page, const char* id) {
  if (!session || !id) {
    fail(NS_ERR_INVALID_ARGUMENT, "null argument");
    return nullptr;
  }
  char* out = nullptr;
  (void)stringResult(&out, [&] { return session->impl.notePitch(page, id); });
  return out;
}

ns_status ns_session_pitch_correction(ns_session* session, int32_t page, const char* request_json,
                                      char** result_json) {
  if (result_json) *result_json = nullptr;
  if (!session || !request_json) return fail(NS_ERR_INVALID_ARGUMENT, "null argument");
  return stringResult(result_json, [&] { return session->impl.pitchCorrection(page, request_json); });
}

char* ns_session_event_duration(ns_session* session, int32_t page, const char* id) {
  if (!session || !id) {
    fail(NS_ERR_INVALID_ARGUMENT, "null argument");
    return nullptr;
  }
  char* out = nullptr;
  (void)stringResult(&out, [&] { return session->impl.eventDuration(page, id); });
  return out;
}

ns_status ns_session_duration_correction(ns_session* session, int32_t page, const char* request_json,
                                         char** result_json) {
  if (result_json) *result_json = nullptr;
  if (!session || !request_json) return fail(NS_ERR_INVALID_ARGUMENT, "null argument");
  return stringResult(result_json, [&] { return session->impl.durationCorrection(page, request_json); });
}

ns_status ns_session_music_edit(ns_session* session, int32_t page, const char* request_json, char** result_json) {
  if (result_json) *result_json = nullptr;
  if (!session || !request_json) return fail(NS_ERR_INVALID_ARGUMENT, "null argument");
  return stringResult(result_json, [&] { return session->impl.musicEdit(page, request_json); });
}

ns_status ns_session_recalculate_durations(ns_session* session, int32_t page, char** result_json) {
  if (result_json) *result_json = nullptr;
  if (!session) return fail(NS_ERR_INVALID_ARGUMENT, "null argument");
  return stringResult(result_json, [&] { return session->impl.recalculateDurations(page); });
}

ns_status ns_session_preview_musicxml(ns_session* session, int32_t page, const char* request_json,
                                     char** result_json) {
  if (result_json) *result_json = nullptr;
  if (!session || !result_json) return fail(NS_ERR_INVALID_ARGUMENT, "null argument");
  const std::string request = request_json ? request_json : "";
  return stringResult(result_json, [&] { return session->impl.previewMusicXml(page, request); });
}

ns_status ns_session_export_preview(ns_session* session, int32_t page, const char* request_json,
                                   const char* directory) {
  if (!session || !directory) return fail(NS_ERR_INVALID_ARGUMENT, "null argument");
  const std::string request = request_json ? request_json : "";
  return guarded([&] {
    auto st = session->impl.exportPreview(page, request, directory);
    return st ? ok() : mapError(st.error());
  });
}

ns_status ns_session_render_preview(ns_session* session, int32_t page, const char* request_json,
                                    char** result_json) {
  if (result_json) *result_json = nullptr;
  if (!session || !result_json) return fail(NS_ERR_INVALID_ARGUMENT, "null argument");
  const std::string request = request_json ? request_json : "";
  return stringResult(result_json, [&] { return session->impl.renderPreview(page, request); });
}

int32_t ns_session_rendered_page_count(ns_session* session) {
  if (!session) return -1;
  try {
    return session->impl.renderedPageCount();
  } catch (...) {
    return -1;
  }
}

ns_status ns_session_rendered_svg(ns_session* session, int32_t page_number, char** svg) {
  if (svg) *svg = nullptr;
  if (!session || !svg) return fail(NS_ERR_INVALID_ARGUMENT, "null argument");
  return stringResult(svg, [&] { return session->impl.renderedSvg(page_number); });
}

ns_status ns_session_rendered_json(ns_session* session, int32_t kind, char** json) {
  if (json) *json = nullptr;
  if (!session || !json) return fail(NS_ERR_INVALID_ARGUMENT, "null argument");
  return stringResult(json, [&] { return session->impl.renderedJson(kind); });
}

ns_status ns_session_export_rendered_preview(ns_session* session, int32_t page, const char* request_json,
                                            const char* directory) {
  if (!session || !directory) return fail(NS_ERR_INVALID_ARGUMENT, "null argument");
  const std::string request = request_json ? request_json : "";
  return guarded([&] {
    auto st = session->impl.exportRenderedPreview(page, request, directory);
    return st ? ok() : mapError(st.error());
  });
}

// --- Step 21.5: PDF export ----------------------------------------------------------

ns_status ns_session_render_export(ns_session* session, int32_t page, const char* request_json, char** result_json) {
  if (result_json) *result_json = nullptr;
  if (!session || !result_json) return fail(NS_ERR_INVALID_ARGUMENT, "null argument");
  const std::string request = request_json ? request_json : "";
  return stringResult(result_json, [&] { return session->impl.renderExport(page, request); });
}


ns_status ns_pdf_write(const char* request_json, const char* const* svg_pages, int32_t page_count, const char* path,
                       char** report_json) {
  if (report_json) *report_json = nullptr;
  if (!path || (!svg_pages && page_count > 0) || page_count < 0) return fail(NS_ERR_INVALID_ARGUMENT, "null argument");
  return guarded([&] {
    auto options = pdfOptionsOf(request_json);
    if (!options) return mapError(options.error());
    std::vector<std::string> pages;
    pages.reserve(static_cast<std::size_t>(page_count));
    for (int32_t i = 0; i < page_count; ++i) {
      if (!svg_pages[i]) return fail(NS_ERR_INVALID_ARGUMENT, "null SVG page");
      pages.emplace_back(svg_pages[i]);
    }
    auto report = navasync::writeSvgPagesToPdf(pages, *options, path);
    if (!report) return mapError(report.error());
    if (report_json) {
      *report_json = dupString(report->toJson());
      if (!*report_json) return fail(NS_ERR_PROCESSING, "out of memory");
    }
    return ok();
  });
}

int32_t ns_pdf_file_page_count(const char* path) {
  if (!path) {
    fail(NS_ERR_INVALID_ARGUMENT, "null argument");
    return -1;
  }
  try {
    auto r = navasync::pdfFilePageCount(path);
    if (!r) {
      mapError(r.error());
      return -1;
    }
    ok();
    return *r;
  } catch (...) {
    fail(NS_ERR_INTERNAL, "internal error");
    return -1;
  }
}

ns_status ns_pdf_render_file_page(const char* path, int32_t page, int32_t max_dimension, ns_image* out) {
  if (!path || !out) return fail(NS_ERR_INVALID_ARGUMENT, "null argument");
  *out = ns_image{0, 0, 0, nullptr};
  return guarded([&] {
    auto r = navasync::renderPdfFilePage(path, page, max_dimension);
    if (!r) return mapError(r.error());
    const std::size_t stride = static_cast<std::size_t>(r->width) * 4;
    auto* pixels = static_cast<uint8_t*>(std::malloc(stride * static_cast<std::size_t>(r->height)));
    if (!pixels) return fail(NS_ERR_PROCESSING, "out of memory");
    std::memcpy(pixels, r->pixels.data(), r->pixels.size());
    out->width = r->width;
    out->height = r->height;
    out->stride = static_cast<int32_t>(stride);
    out->pixels = pixels;
    return ok();
  });
}

ns_status ns_session_recalculate_pitches(ns_session* session, int32_t page, char** result_json) {
  if (result_json) *result_json = nullptr;
  if (!session) return fail(NS_ERR_INVALID_ARGUMENT, "null argument");
  return stringResult(result_json, [&] { return session->impl.recalculatePitches(page); });
}

char* ns_session_assist(ns_session* session, int32_t page, const char* request_json) {
  if (!session || !request_json) {
    g_last_error = "null argument";
    return nullptr;
  }
  char* out = nullptr;
  stringResult(&out, [&] { return session->impl.assist(page, request_json); });
  return out;
}

}  // extern "C"
