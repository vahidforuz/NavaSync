// Blank score creation and page management (Session::pages, reached through
// ns_session_pages).
//
// A blank page is an ordinary page of the session with no source image. It
// is never recognised: every stage is marked completed with empty results,
// so the page has no detected staves and no recognised symbols. Its music is
// made of Step 16.9 inserted staff lines (systems) and the notes and rests
// entered on them: manual corrections of the page, edited, undone, saved
// and exported exactly like those of a scanned page. No second score model
// exists.
//
// The image views of a blank page show a shared white placeholder of its
// paper size (one matrix per size for all blank pages; never processed).
//
// Page operations (insert, duplicate, delete, move) have their own undo
// history; each page keeps its correction editor (and so its own edit
// history) wherever it moves.

#include <algorithm>
#include <cmath>
#include <map>
#include <mutex>
#include <set>
#include <tuple>

#include "navasync/common/logging.hpp"
#include "navasync/correction/inserted_systems.hpp"
#include "navasync/io/json_reader.hpp"
#include "navasync/io/json_writer.hpp"
#include "navasync/navasync_c.h"
#include "session.hpp"

namespace navasync::capi {

namespace {

Error bad(const std::string& message) { return makeError(ErrorCode::kInvalidArgument, "pages: " + message); }

/// Resolution of the placeholder canvas of blank pages.
constexpr double kBlankDpi = 100.0;
/// Interline of the synthetic staves of blank pages, in placeholder pixels.
constexpr double kBlankInterline = 20.0;
constexpr int kMaxSystemsPerPage = 12;
constexpr int kMaxMeasuresPerSystem = 16;
constexpr int kMaxNewScorePages = 64;

struct Paper {
  const char* name;
  double width_mm, height_mm;  // portrait
};
constexpr Paper kPapers[] = {{"a4", 210.0, 297.0},   {"letter", 215.9, 279.4}, {"a3", 297.0, 420.0},
                             {"a5", 148.0, 210.0},   {"legal", 215.9, 355.6},  {"tabloid", 279.4, 431.8}};

/// One shared matrix per size and value (blank pages never modify them).
cv::Mat sharedCanvas(int width, int height, int value) {
  static std::mutex m;
  static std::map<std::tuple<int, int, int>, cv::Mat> cache;
  std::lock_guard lock(m);
  auto& mat = cache[{width, height, value}];
  if (mat.empty()) mat = cv::Mat(height, width, CV_8UC1, cv::Scalar(value));
  return mat;
}

/// The settings of a blank page, validated (navasync.blank_page/1).
struct BlankSpec {
  std::string instrument = "Piano";
  std::string staff_type = "grand_staff";
  std::vector<std::string> clefs{"treble", "bass"};
  int fifths = 0;
  int beats = 4, beat_type = 4;
  std::string time_symbol = "numeric";
  int systems = 4;
  int measures = 4;
  std::string paper = "a4";
  std::string orientation = "portrait";
  double width_mm = 210.0, height_mm = 297.0;

  [[nodiscard]] int staves() const { return static_cast<int>(clefs.size()); }
};

Result<BlankSpec> parseSpec(const JsonValue& v) {
  BlankSpec s;
  if (!v.isNull() && !v.isObject()) return bad("page settings must be a JSON object");
  if (v.has("instrument")) s.instrument = v["instrument"].asString(s.instrument);
  if (s.instrument.size() > 64) return bad("instrument name too long");
  s.staff_type = v["staff_type"].asString("grand_staff");
  if (s.staff_type == "grand_staff") s.clefs = {"treble", "bass"};
  else if (s.staff_type == "treble") s.clefs = {"treble"};
  else if (s.staff_type == "bass") s.clefs = {"bass"};
  else if (s.staff_type != "custom") return bad("staff_type must be grand_staff, treble, bass or custom");
  if (v.has("clefs")) {
    // Explicit clefs (one per staff) describe any other staff configuration.
    if (!v["clefs"].isArray() || v["clefs"].items().empty()) return bad("clefs must be a non-empty array");
    s.clefs.clear();
    for (const auto& c : v["clefs"].items()) {
      const std::string name = c.asString();
      if (!insertedClefCode(name)) return bad("unsupported clef '" + name + "' (treble, bass, alto or tenor)");
      s.clefs.push_back(name);
    }
    if (s.staff_type != "custom" && v.has("staff_type")) {
      const std::vector<std::string> expected = s.staff_type == "grand_staff" ? std::vector<std::string>{"treble", "bass"}
                                                : s.staff_type == "treble"    ? std::vector<std::string>{"treble"}
                                                                              : std::vector<std::string>{"bass"};
      if (s.clefs.size() != expected.size()) return bad("clefs do not match the staff type");
    } else {
      s.staff_type = "custom";
    }
  } else if (s.staff_type == "custom") {
    return bad("a custom staff type needs clefs");
  }
  if (s.staves() < 1 || s.staves() > kMaxInsertedStaves) {
    return bad("a page holds 1.." + std::to_string(kMaxInsertedStaves) + " staves per system");
  }
  if (v.has("fifths")) {
    if (!v["fifths"].isNumber()) return bad("fifths must be a number -7..7");
    s.fifths = v["fifths"].asInt(0);
    if (s.fifths < -7 || s.fifths > 7) return bad("fifths must be -7..7");
  }
  if (v.has("time")) {
    const JsonValue& t = v["time"];
    if (!t.isObject()) return bad("time must be an object {beats, beat_type, symbol}");
    s.time_symbol = t["symbol"].asString("numeric");
    if (s.time_symbol != "numeric" && s.time_symbol != "common" && s.time_symbol != "cut") {
      return bad("time symbol must be numeric, common or cut");
    }
    s.beats = t["beats"].asInt(s.time_symbol == "cut" ? 2 : 4);
    s.beat_type = t["beat_type"].asInt(s.time_symbol == "cut" ? 2 : 4);
    if (s.time_symbol == "common") s.beats = 4, s.beat_type = 4;
    if (s.time_symbol == "cut") s.beats = 2, s.beat_type = 2;
    const std::set<int> types = {1, 2, 4, 8, 16, 32};
    if (s.beats < 1 || s.beats > 32 || !types.contains(s.beat_type)) {
      return bad("time signature must be 1..32 beats over 1, 2, 4, 8, 16 or 32");
    }
  }
  s.systems = v["systems"].asInt(4);
  if (s.systems < 1 || s.systems > kMaxSystemsPerPage) {
    return bad("a page holds 1.." + std::to_string(kMaxSystemsPerPage) + " systems");
  }
  s.measures = v["measures"].asInt(4);
  if (s.measures < 1 || s.measures > kMaxMeasuresPerSystem) {
    return bad("a system holds 1.." + std::to_string(kMaxMeasuresPerSystem) + " measures");
  }
  s.paper = v["paper"].asString("a4");
  std::transform(s.paper.begin(), s.paper.end(), s.paper.begin(), [](unsigned char c) { return std::tolower(c); });
  const Paper* paper = nullptr;
  for (const auto& p : kPapers) {
    if (s.paper == p.name) paper = &p;
  }
  if (!paper) return bad("unknown paper size '" + s.paper + "' (a4, letter, a3, a5, legal or tabloid)");
  s.orientation = v["orientation"].asString("portrait");
  if (s.orientation != "portrait" && s.orientation != "landscape") return bad("orientation must be portrait or landscape");
  s.width_mm = s.orientation == "portrait" ? paper->width_mm : paper->height_mm;
  s.height_mm = s.orientation == "portrait" ? paper->height_mm : paper->width_mm;
  return s;
}

std::string specJson(const BlankSpec& s) {
  JsonWriter w(0);
  w.beginObject();
  w.field("format", "navasync.blank_page/1");
  w.field("instrument", s.instrument).field("staff_type", s.staff_type);
  w.key("clefs").beginArray();
  for (const auto& c : s.clefs) w.value(c);
  w.endArray();
  w.field("fifths", s.fifths);
  w.key("time").beginObject().field("beats", s.beats).field("beat_type", s.beat_type);
  w.field("symbol", s.time_symbol).endObject();
  w.field("systems", s.systems).field("measures", s.measures);
  w.field("paper", s.paper).field("orientation", s.orientation);
  w.field("width_mm", s.width_mm, 2).field("height_mm", s.height_mm, 2);
  w.endObject();
  return w.str();
}

/// Notes and rests of a page (its corrected graph), for delete confirmations.
int eventCount(const PageData& d) {
  if (recognitionStageOf(d) == 0) return 0;
  int n = 0;
  const SymbolRecognitionResult r = effectiveRecognition(d);
  for (const auto& s : r.graph.symbols()) {
    const bool event = s.type == SymbolType::kNotehead || s.type == SymbolType::kRest ||
                       (s.type == SymbolType::kMusicalEvent && (s.subtype == "note" || s.subtype == "rest"));
    if (event && s.attribute("deleted", 0.0) == 0.0) ++n;
  }
  return n;
}

}  // namespace

void Session::makeBlankLocked(PageData& d, int index, const std::string& spec, double width_mm, double height_mm) {
  d = PageData{};
  d.source = -1;
  d.uid = next_uid_++;
  d.blank_spec = spec;
  d.paper_width_mm = width_mm;
  d.paper_height_mm = height_mm;
  const int w = std::max(16, static_cast<int>(std::lround(width_mm / 25.4 * kBlankDpi)));
  const int h = std::max(16, static_cast<int>(std::lround(height_mm / 25.4 * kBlankDpi)));
  const cv::Mat paper = sharedCanvas(w, h, 255);
  const cv::Mat noInk = sharedCanvas(w, h, 0);
  Page page;
  page.metadata.index = static_cast<std::size_t>(index);
  page.metadata.width_pt = width_mm / 25.4 * 72.0;
  page.metadata.height_pt = height_mm / 25.4 * 72.0;
  page.metadata.pixel_width = w;
  page.metadata.pixel_height = h;
  page.metadata.dpi_x = page.metadata.dpi_y = kBlankDpi;
  page.metadata.dpi_known = true;
  page.image = paper;
  d.page = std::move(page);
  d.preprocessing.gray = paper;
  d.preprocessing.normalized = paper;
  d.preprocessing.denoised = paper;
  d.preprocessing.binary = noInk;
  d.preprocessing.blank_page = true;
  d.deskew.transform = CoordinateTransform::identity(cv::Size(w, h));
  d.deskew.binary = noInk;
  d.deskew.gray = paper;
  d.deskew.reliable = true;
  d.staves.image_size = cv::Size(w, h);
  d.staves.global_interline = kBlankInterline;
  d.removal.performed = true;
  d.removal.staff_removed = noInk;
  d.removal.staff_mask = noInk;
  d.removal.protected_mask = noInk;
  for (int s = NS_STAGE_NOTEHEADS; s <= kStageCount; ++s) {
    d.recognition[static_cast<std::size_t>(s)].page_index = static_cast<std::size_t>(index);
    d.recognition[static_cast<std::size_t>(s)].interline = kBlankInterline;
  }
  for (int s = 1; s <= kStageCount; ++s) d.stages[static_cast<std::size_t>(s)].state = NS_STATE_COMPLETED;
}

void Session::renumberLocked() {
  for (std::size_t i = 0; i < pages_.size(); ++i) {
    PageData& d = pages_[i];
    if (d.page) d.page->metadata.index = i;
    for (auto& r : d.recognition) r.page_index = i;
  }
}

Status Session::populateBlankPage(int page, const JsonValue& specValue) {
  auto spec = parseSpec(specValue);
  if (!spec) return spec.error();
  const bool inherit = specValue["inherit"].asBool(false);
  // The first staff line states the clefs, key and time unless they are
  // exactly what the previous page ends with (then they are inherited, so
  // that a later change before this page carries on).
  bool explicitContext = true;
  if (inherit && page > 0) {
    JsonWriter q(0);
    q.beginObject().field("op", "list_systems").endObject();
    if (auto listed = staffLines(page - 1, *parseJson(q.str()))) {
      if (auto doc = parseJson(*listed); doc && !(*doc)["systems"].items().empty()) {
        const JsonValue& last = (*doc)["systems"].items().back();
        const JsonValue& end = last["end_context"];
        bool same = static_cast<int>(last["staves"].items().size()) == spec->staves() &&
                    end["fifths"].isNumber() && end["fifths"].asInt() == spec->fifths && end["time"].isObject() &&
                    end["time"]["beats"].asInt() == spec->beats && end["time"]["beat_type"].asInt() == spec->beat_type &&
                    end["time"]["symbol"].asString("numeric") == spec->time_symbol &&
                    static_cast<int>(end["clefs"].items().size()) == spec->staves();
        for (int k = 0; same && k < spec->staves(); ++k) {
          same = end["clefs"].items()[static_cast<std::size_t>(k)].asString() == spec->clefs[static_cast<std::size_t>(k)];
        }
        explicitContext = !same;
      }
    }
  }
  auto insert = [&](int count, bool withContext) -> Status {
    JsonWriter w(0);
    w.beginObject();
    w.field("op", "insert_system").field("position", "end").field("count", count);
    w.field("measures", spec->measures).field("staves", spec->staves());
    w.field("label", "Blank page");
    if (withContext) {
      w.key("clefs").beginArray();
      for (const auto& c : spec->clefs) w.value(c);
      w.endArray();
      w.field("fifths", spec->fifths);
      w.key("time").beginObject().field("beats", spec->beats).field("beat_type", spec->beat_type);
      w.field("symbol", spec->time_symbol).endObject();
    }
    w.endObject();
    auto parsed = parseJson(w.str());
    if (!parsed) return parsed.error();
    auto r = staffLines(page, *parsed);
    if (!r) return r.error();
    return okStatus();
  };
  if (auto st = insert(1, explicitContext); !st) return st;
  if (spec->systems > 1) {
    if (auto st = insert(spec->systems - 1, false); !st) return st;
  }
  // The staff lines are the page's starting point, not an edit: the editor
  // is rebuilt from them with an empty history.
  std::lock_guard lock(mutex_);
  PageData& d = pages_[static_cast<std::size_t>(page)];
  CorrectionSet set = currentCorrections(d);
  set.history.clear();
  d.editor.reset();
  d.carried_source.reset();
  d.carried = std::move(set);
  if (auto e = editorLocked(page); !e) return e.error();
  return okStatus();
}

Session::PageOp Session::applyPageOpLocked(PageOp op) {
  PageOp inverse;
  inverse.label = op.label;
  switch (op.kind) {
    case PageOp::kInsert:
      pages_.insert(pages_.begin() + op.index, std::move(*op.data));
      inverse.kind = PageOp::kRemove;
      inverse.index = op.index;
      break;
    case PageOp::kRemove:
      inverse.kind = PageOp::kInsert;
      inverse.index = op.index;
      inverse.data = std::move(pages_[static_cast<std::size_t>(op.index)]);
      pages_.erase(pages_.begin() + op.index);
      break;
    case PageOp::kMove: {
      PageData moved = std::move(pages_[static_cast<std::size_t>(op.index)]);
      pages_.erase(pages_.begin() + op.index);
      pages_.insert(pages_.begin() + op.to, std::move(moved));
      inverse.kind = PageOp::kMove;
      inverse.index = op.to;
      inverse.to = op.index;
      break;
    }
  }
  renumberLocked();
  return inverse;
}

std::string Session::pagesJsonLocked() const {
  JsonWriter w(0);
  w.beginObject();
  w.field("format", "navasync.pages/1");
  w.field("blank_score", blank_score_);
  w.field("page_count", static_cast<std::uint64_t>(pages_.size()));
  w.key("pages").beginArray();
  for (std::size_t i = 0; i < pages_.size(); ++i) {
    const PageData& d = pages_[i];
    w.beginObject();
    w.field("index", static_cast<std::uint64_t>(i)).field("uid", d.uid).field("source", d.source);
    w.field("blank", d.blank());
    w.field("events", eventCount(d));
    if (d.blank()) {
      w.key("settings").raw(d.blank_spec.empty() ? "null" : d.blank_spec);
      w.field("width_mm", d.paper_width_mm, 2).field("height_mm", d.paper_height_mm, 2);
    }
    w.endObject();
  }
  w.endArray();
  w.field("can_undo", !page_undo_.empty()).field("can_redo", !page_redo_.empty());
  w.field("undo_label", page_undo_.empty() ? std::string() : page_undo_.back().label);
  w.field("redo_label", page_redo_.empty() ? std::string() : page_redo_.back().label);
  w.endObject();
  return w.str();
}

Result<std::string> Session::pages(const std::string& request) {
  if (run_active_) return stateError("busy: pages cannot change while a recognition run is in progress");
  auto parsed = parseJson(request);
  if (!parsed) return bad(parsed.error().message);
  const JsonValue& req = *parsed;
  if (!req.isObject()) return bad("the request must be a JSON object");
  const std::string op = req["op"].asString();
  auto result = [&](const std::string& label, int focus) {
    std::string list = pagesJsonLocked();
    JsonWriter w(0);
    w.beginObject().field("op", op).field("label", label).field("focus", focus).endObject();
    // {"op","label","focus"} + the page list's members.
    std::string head = w.str();
    head.pop_back();
    return head + "," + list.substr(1);
  };

  if (op == "list") {
    std::lock_guard lock(mutex_);
    return result("", -1);
  }

  if (op == "new_score") {
    // A score created in the application: no document, every page blank.
    const int count = req["pages"].asInt(1);
    if (count < 1 || count > kMaxNewScorePages) {
      return bad("a new score has 1.." + std::to_string(kMaxNewScorePages) + " pages");
    }
    auto spec = parseSpec(req["page"]);
    if (!spec) return spec.error();
    {
      std::lock_guard lock(mutex_);
      {
        std::lock_guard docLock(documentMutex());
        document_.reset();
        thumbnails_.reset();
      }
      path_.clear();
      pages_.clear();
      page_undo_.clear();
      page_redo_.clear();
      blank_score_ = true;
      {
        std::lock_guard renderLock(render_mutex_);
        rendering_.reset();
        rendered_export_.reset();
      }
      pages_.resize(static_cast<std::size_t>(count));
      for (int i = 0; i < count; ++i) {
        makeBlankLocked(pages_[static_cast<std::size_t>(i)], i, specJson(*spec), spec->width_mm, spec->height_mm);
      }
    }
    for (int i = 0; i < count; ++i) {
      JsonValue pageSpec = req["page"];
      // Later pages inherit the clefs, key and time of the first.
      std::string text = specJson(*spec);
      if (i > 0) text.insert(text.size() - 1, ",\"inherit\":true");
      auto st = populateBlankPage(i, *parseJson(text));
      if (!st) {
        std::lock_guard lock(mutex_);
        pages_.clear();
        blank_score_ = false;
        return st.error();
      }
    }
    NAVASYNC_LOG(kInfo, "session", "new blank score (" << count << " page(s), " << spec->staff_type << ")");
    std::lock_guard lock(mutex_);
    return result("New Score", 0);
  }

  if (op == "restore") {
    // Rebuilds the page order of a saved project (right after open or on an
    // empty session): {"pages": [{"source": k} | {"blank": settings}]}. Blank
    // pages start empty: their staff lines come back with the corrections.
    if (!req["pages"].isArray() || req["pages"].items().empty()) return bad("restore needs a non-empty pages array");
    std::lock_guard lock(mutex_);
    std::vector<PageData> rebuilt;
    for (const auto& entry : req["pages"].items()) {
      if (entry.has("source")) {
        const int source = entry["source"].asInt(-1);
        auto it = std::find_if(pages_.begin(), pages_.end(), [&](const PageData& d) { return d.source == source; });
        if (!document_ || it == pages_.end()) {
          return bad("page " + std::to_string(source + 1) + " is not a page of the open document");
        }
        PageData copy;
        copy.source = source;
        copy.uid = next_uid_++;
        rebuilt.push_back(std::move(copy));
      } else if (entry.has("blank")) {
        auto spec = parseSpec(entry["blank"]);
        if (!spec) return spec.error();
        PageData d;
        makeBlankLocked(d, static_cast<int>(rebuilt.size()), specJson(*spec), spec->width_mm, spec->height_mm);
        rebuilt.push_back(std::move(d));
      } else {
        return bad("each page is {\"source\": k} or {\"blank\": settings}");
      }
    }
    if (!document_) blank_score_ = true;
    pages_ = std::move(rebuilt);
    renumberLocked();
    page_undo_.clear();
    page_redo_.clear();
    {
      std::lock_guard renderLock(render_mutex_);
      rendering_.reset();
      rendered_export_.reset();
    }
    return result("", 0);
  }

  if (op == "undo" || op == "redo") {
    std::lock_guard lock(mutex_);
    if (!isOpen()) return stateError("no document is open");
    auto& from = op == "undo" ? page_undo_ : page_redo_;
    auto& to = op == "undo" ? page_redo_ : page_undo_;
    if (from.empty()) return stateError(std::string("nothing to ") + op);
    PageOp pending = std::move(from.back());
    from.pop_back();
    const std::string label = pending.label;
    const int focus = pending.kind == PageOp::kMove ? pending.to : pending.index;
    to.push_back(applyPageOpLocked(std::move(pending)));
    NAVASYNC_LOG(kInfo, "session", op << " " << label);
    return result(label, std::min(focus, static_cast<int>(pages_.size()) - 1));
  }

  if (op == "insert_blank") {
    int index = 0;
    {
      std::lock_guard lock(mutex_);
      if (!isOpen()) return stateError("no document is open");
      index = req["index"].asInt(static_cast<int>(pages_.size()));
      if (index < 0 || index > static_cast<int>(pages_.size())) return bad("index out of range");
      auto spec = parseSpec(req["page"]);
      if (!spec) return spec.error();
      PageData d;
      makeBlankLocked(d, index, specJson(*spec), spec->width_mm, spec->height_mm);
      pages_.insert(pages_.begin() + index, std::move(d));
      renumberLocked();
    }
    std::string text;
    {
      auto spec = parseSpec(req["page"]);
      text = specJson(*spec);
      if (req["page"]["inherit"].asBool(true)) text.insert(text.size() - 1, ",\"inherit\":true");
    }
    if (auto st = populateBlankPage(index, *parseJson(text)); !st) {
      std::lock_guard lock(mutex_);
      pages_.erase(pages_.begin() + index);
      renumberLocked();
      return st.error();
    }
    std::lock_guard lock(mutex_);
    PageOp undo;
    undo.kind = PageOp::kRemove;
    undo.index = index;
    undo.label = "Add Blank Page";
    page_undo_.push_back(std::move(undo));
    page_redo_.clear();
    NAVASYNC_LOG(kInfo, "session", "blank page inserted at " << index + 1);
    return result("Add Blank Page", index);
  }

  std::lock_guard lock(mutex_);
  if (!isOpen()) return stateError("no document is open");
  const int count = static_cast<int>(pages_.size());

  if (op == "duplicate") {
    const int index = req["index"].asInt(-1);
    if (index < 0 || index >= count) return bad("index out of range");
    const PageData& src = pages_[static_cast<std::size_t>(index)];
    PageData copy;
    copy.stages = src.stages;
    copy.page = src.page;
    copy.preprocessing = src.preprocessing;
    copy.deskew = src.deskew;
    copy.staves = src.staves;
    copy.removal = src.removal;
    copy.recognition = src.recognition;
    copy.source = src.source;
    copy.blank_spec = src.blank_spec;
    copy.paper_width_mm = src.paper_width_mm;
    copy.paper_height_mm = src.paper_height_mm;
    copy.uid = next_uid_++;
    // The copy starts from the page's current corrections (its edit history
    // is not copied).
    CorrectionSet set = currentCorrections(src);
    set.history.clear();
    if (!set.empty()) copy.carried = std::move(set);
    for (auto& st : copy.stages) {
      if (st.state == NS_STATE_RUNNING) st = StageRecord{};
    }
    PageOp insert;
    insert.kind = PageOp::kInsert;
    insert.index = index + 1;
    insert.data = std::move(copy);
    insert.label = "Duplicate Page";
    page_undo_.push_back(applyPageOpLocked(std::move(insert)));
    page_redo_.clear();
    if (pages_[static_cast<std::size_t>(index + 1)].carried && recognitionStageOf(pages_[static_cast<std::size_t>(index + 1)]) != 0) {
      (void)editorLocked(index + 1);
    }
    return result("Duplicate Page", index + 1);
  }

  if (op == "delete") {
    const int index = req["index"].asInt(-1);
    if (index < 0 || index >= count) return bad("index out of range");
    if (count <= 1) return stateError("a score keeps at least one page");
    const PageData& d = pages_[static_cast<std::size_t>(index)];
    if (eventCount(d) > 0 && !req["confirm"].asBool(false)) {
      return stateError("page " + std::to_string(index + 1) + " holds " + std::to_string(eventCount(d)) +
                        " notes or rests: confirm to delete it");
    }
    PageOp remove;
    remove.kind = PageOp::kRemove;
    remove.index = index;
    remove.label = "Delete Page";
    page_undo_.push_back(applyPageOpLocked(std::move(remove)));
    page_redo_.clear();
    return result("Delete Page", std::min(index, count - 2));
  }

  if (op == "move") {
    const int from = req["from"].asInt(-1);
    const int to = req["to"].asInt(-1);
    if (from < 0 || from >= count || to < 0 || to >= count) return bad("index out of range");
    if (from == to) return result("", from);
    PageOp move;
    move.kind = PageOp::kMove;
    move.index = from;
    move.to = to;
    move.label = to < from ? "Move Page Up" : "Move Page Down";
    const std::string label = move.label;
    page_undo_.push_back(applyPageOpLocked(std::move(move)));
    page_redo_.clear();
    return result(label, to);
  }

  return bad("unknown op '" + op + "' (new_score, restore, list, insert_blank, duplicate, delete, move, undo, redo)");
}

}  // namespace navasync::capi
