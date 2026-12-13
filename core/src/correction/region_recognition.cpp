#include "navasync/correction/region_recognition.hpp"

#include <algorithm>
#include <cmath>
#include <map>

#include "navasync/correction/local_recognition.hpp"
#include "navasync/io/json_writer.hpp"

namespace navasync {

void writeSymbolJson(JsonWriter& w, const MusicalSymbol& s);

namespace {

bool stageWanted(const std::vector<RecognitionStage>& stages, SymbolType t) {
  auto has = [&](RecognitionStage s) { return std::find(stages.begin(), stages.end(), s) != stages.end(); };
  switch (t) {
    case SymbolType::kNotehead: return has(RecognitionStage::kNoteheads);
    case SymbolType::kStem: return has(RecognitionStage::kStems);
    case SymbolType::kBeam:
    case SymbolType::kFlag: return has(RecognitionStage::kBeamsFlags);
    case SymbolType::kClef: return has(RecognitionStage::kClefs);
    case SymbolType::kRest: return has(RecognitionStage::kRests);
    case SymbolType::kAccidental: return has(RecognitionStage::kAccidentals);
    case SymbolType::kBarline:
    case SymbolType::kRepeatDot: return has(RecognitionStage::kBarlines);
    case SymbolType::kLedgerLine: return has(RecognitionStage::kLedgerLines);
    case SymbolType::kAugmentationDot: return has(RecognitionStage::kAugmentationDots);
    default: return false;
  }
}

}  // namespace

Result<RegionRecognition> recognizeRegion(const RecognitionInput& input, const RecognitionConfig& config,
                                          const SymbolGraph& current, const cv::Rect& region,
                                          const std::vector<RecognitionStage>& stages, double context_interlines,
                                          const SymbolGraph* rejected) {
  if (auto st = input.validate(); !st) return st.error();
  const cv::Rect page(0, 0, input.binary.cols, input.binary.rows);
  const cv::Rect r = region & page;
  if (r.width < 2 || r.height < 2) return makeError(ErrorCode::kInvalidArgument, "the region lies outside the page");
  if (stages.empty()) return makeError(ErrorCode::kInvalidArgument, "choose at least one kind of symbol");
  const Point c(r.x + r.width / 2.0, r.y + r.height / 2.0);
  const int margin = static_cast<int>(std::ceil(context_interlines * interlineNear(input.staves, c, 20.0)));
  const cv::Rect window = cv::Rect(r.x - margin, r.y - margin, r.width + 2 * margin, r.height + 2 * margin) & page;
  auto run = recognizeWindow(input, config, window, allRecognitionStages());
  if (!run) return run.error();

  RegionRecognition out;
  out.region = r;
  out.stages = stages;
  std::map<SymbolId, std::size_t> index;          // window id → candidate
  std::map<SymbolId, SymbolId> duplicateOf;       // window id → existing (candidates and out-of-scope detections)
  for (const auto& s : run->graph.symbols()) {
    const auto dups = findDuplicates(current, s.type, s.bounds);
    if (!dups.empty()) duplicateOf[s.id] = dups.front();
    const bool inside = r.contains(cv::Point(static_cast<int>(s.center.x), static_cast<int>(s.center.y)));
    if (!inside || !stageWanted(stages, s.type)) continue;
    RegionCandidate cand;
    cand.symbol = s;
    cand.symbol.page_index = input.page_index;
    if (!dups.empty()) {
      cand.duplicate_of = dups.front();
      const MusicalSymbol* d = current.find(dups.front());
      cand.is_protected = d && d->verified;
    } else if (rejected && !findDuplicates(*rejected, s.type, s.bounds).empty()) {
      cand.previously_rejected = true;
    }
    index[s.id] = out.candidates.size();
    out.candidates.push_back(std::move(cand));
  }
  auto endOf = [&](const SymbolId& id) -> std::optional<RegionEnd> {
    if (auto it = index.find(id); it != index.end()) return RegionEnd{it->second, {}};
    if (auto it = duplicateOf.find(id); it != duplicateOf.end()) return RegionEnd{std::nullopt, it->second};
    return std::nullopt;
  };
  for (const auto& rel : run->graph.relationships()) {
    auto a = endOf(rel.from), b = endOf(rel.to);
    if (!a || !b || (!a->candidate && !b->candidate)) continue;  // keep links touching a candidate
    out.relationships.push_back({*a, *b, rel.kind});
  }
  return out;
}

std::string regionRecognitionToJson(const RegionRecognition& r) {
  JsonWriter w(0);
  w.beginObject();
  w.field("format", "navasync.region_candidates/1");
  w.key("region").beginObject();
  w.field("x", r.region.x);
  w.field("y", r.region.y);
  w.field("width", r.region.width);
  w.field("height", r.region.height);
  w.endObject();
  w.key("stages").beginArray();
  for (auto s : r.stages) w.value(std::string(toString(s)));
  w.endArray();
  w.key("candidates").beginArray();
  for (std::size_t i = 0; i < r.candidates.size(); ++i) {
    const auto& c = r.candidates[i];
    w.beginObject();
    w.field("key", "c" + std::to_string(i));
    w.key("symbol");
    writeSymbolJson(w, c.symbol);
    if (c.duplicate_of) w.field("duplicate_of", c.duplicate_of->str());
    else w.key("duplicate_of").null();
    w.field("protected", c.is_protected);
    w.field("previously_rejected", c.previously_rejected);
    w.endObject();
  }
  w.endArray();
  auto end = [&](const RegionEnd& e) { return e.candidate ? "c" + std::to_string(*e.candidate) : e.existing.str(); };
  w.key("relationships").beginArray();
  for (const auto& rel : r.relationships) {
    w.beginObject();
    w.field("from", end(rel.from));
    w.field("to", end(rel.to));
    w.field("kind", std::string(toString(rel.kind)));
    w.endObject();
  }
  w.endArray();
  w.endObject();
  return w.str();
}

}  // namespace navasync
