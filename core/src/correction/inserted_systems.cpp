#include "navasync/correction/inserted_systems.hpp"

#include <algorithm>
#include <cmath>
#include <map>

namespace navasync {

namespace {

std::optional<double> attr(const MusicalSymbol& s, std::string_view key) {
  for (const auto& [k, v] : s.attributes) {
    if (k == key) return v;
  }
  return std::nullopt;
}
std::optional<int> attrInt(const MusicalSymbol& s, std::string_view key) {
  if (auto v = attr(s, key); v && std::isfinite(*v)) return static_cast<int>(std::lround(*v));
  return std::nullopt;
}
void setAttr(MusicalSymbol& s, std::string_view key, double value) {
  for (auto& [k, v] : s.attributes) {
    if (k == key) {
      v = value;
      return;
    }
  }
  s.attributes.emplace_back(std::string(key), value);
}
void eraseAttr(MusicalSymbol& s, std::string_view key) {
  std::erase_if(s.attributes, [&](const auto& kv) { return kv.first == key; });
}
bool alive(const MusicalSymbol& s) { return s.attribute("deleted", 0.0) == 0.0; }

std::string indexed(std::string_view prefix, int k) { return std::string(prefix) + std::to_string(k); }

}  // namespace

std::string InsertedSystem::measureId(int serial) const { return "M" + id.str() + "m" + std::to_string(serial); }

int InsertedSystem::measureIndex(int serial) const {
  for (std::size_t k = 0; k < measures.size(); ++k) {
    if (measures[k] == serial) return static_cast<int>(k);
  }
  return -1;
}

std::optional<std::string> insertedClefName(int code) noexcept {
  switch (code) {
    case 1: return "treble";
    case 2: return "bass";
    case 3: return "alto";
    case 4: return "tenor";
    default: return std::nullopt;
  }
}

std::optional<int> insertedClefCode(std::string_view name) noexcept {
  if (name == "treble") return 1;
  if (name == "bass") return 2;
  if (name == "alto") return 3;
  if (name == "tenor") return 4;
  return std::nullopt;
}

bool isInsertedSystemSymbol(const MusicalSymbol& s) noexcept {
  return s.type == SymbolType::kMusicalEvent && s.subtype == kInsertedSystemSubtype;
}

bool isBoundToInsertedSystem(const MusicalSymbol& s) noexcept {
  return s.type == SymbolType::kMusicalEvent && s.subtype != kInsertedSystemSubtype &&
         attr(s, kInsertedSystemAttr).has_value();
}

std::optional<std::uint32_t> boundSystemIndex(const MusicalSymbol& s) noexcept {
  if (!isBoundToInsertedSystem(s)) return std::nullopt;
  const auto v = attrInt(s, kInsertedSystemAttr);
  if (!v || *v <= 0) return std::nullopt;
  return static_cast<std::uint32_t>(*v);
}

std::optional<InsertedSystem> readInsertedSystem(const MusicalSymbol& s) {
  if (!isInsertedSystemSymbol(s)) return std::nullopt;
  InsertedSystem sys;
  sys.id = s.id;
  sys.order = attr(s, kSystemOrderAttr).value_or(0.0);
  if (!std::isfinite(sys.order)) sys.order = 0.0;
  sys.staves = std::clamp(attrInt(s, kSystemStavesAttr).value_or(1), 1, kMaxInsertedStaves);
  const int count = std::clamp(attrInt(s, kSystemMeasuresAttr).value_or(1), 1, kMaxInsertedMeasures);
  int maxSerial = 0;
  for (int k = 0; k < count; ++k) {
    int serial = attrInt(s, indexed(kSystemMeasurePrefix, k)).value_or(0);
    // Missing or repeated serials (a damaged set): a fresh one, deterministic.
    if (serial <= 0 || std::find(sys.measures.begin(), sys.measures.end(), serial) != sys.measures.end()) {
      serial = 1000 + k;
      while (std::find(sys.measures.begin(), sys.measures.end(), serial) != sys.measures.end()) ++serial;
    }
    sys.measures.push_back(serial);
    maxSerial = std::max(maxSerial, serial);
  }
  sys.next_serial = std::max(attrInt(s, kSystemNextMeasureAttr).value_or(1), maxSerial + 1);
  for (int k = 0; k < sys.staves; ++k) {
    const auto code = attrInt(s, indexed(kSystemClefPrefix, k));
    sys.clefs.push_back(code ? insertedClefName(*code) : std::nullopt);
  }
  if (auto f = attrInt(s, kSystemFifthsAttr); f && *f >= -7 && *f <= 7) sys.fifths = *f;
  const auto beats = attrInt(s, kSystemBeatsAttr), type = attrInt(s, kSystemBeatTypeAttr);
  if (beats && type && *beats > 0 && *type > 0) sys.meter = Meter{*beats, *type};
  switch (attrInt(s, kSystemTimeSymbolAttr).value_or(0)) {
    case 1: sys.display = TimeSignatureDisplay::kCommon; break;
    case 2: sys.display = TimeSignatureDisplay::kCut; break;
    default: sys.display = TimeSignatureDisplay::kNumeric;
  }
  return sys;
}

void writeInsertedSystem(MusicalSymbol& s, const InsertedSystem& sys) {
  std::erase_if(s.attributes, [](const auto& kv) {
    return kv.first.rfind(kSystemMeasurePrefix, 0) == 0 || kv.first.rfind(kSystemClefPrefix, 0) == 0;
  });
  setAttr(s, kSystemOrderAttr, sys.order);
  setAttr(s, kSystemStavesAttr, sys.staves);
  setAttr(s, kSystemMeasuresAttr, static_cast<double>(sys.measures.size()));
  for (std::size_t k = 0; k < sys.measures.size(); ++k) {
    setAttr(s, indexed(kSystemMeasurePrefix, static_cast<int>(k)), sys.measures[k]);
  }
  setAttr(s, kSystemNextMeasureAttr, sys.next_serial);
  for (std::size_t k = 0; k < sys.clefs.size(); ++k) {
    if (!sys.clefs[k]) continue;
    if (auto code = insertedClefCode(*sys.clefs[k])) setAttr(s, indexed(kSystemClefPrefix, static_cast<int>(k)), *code);
  }
  if (sys.fifths) setAttr(s, kSystemFifthsAttr, *sys.fifths);
  else eraseAttr(s, kSystemFifthsAttr);
  if (sys.meter) {
    setAttr(s, kSystemBeatsAttr, sys.meter->numerator);
    setAttr(s, kSystemBeatTypeAttr, sys.meter->denominator);
    setAttr(s, kSystemTimeSymbolAttr, static_cast<int>(sys.display));
  } else {
    eraseAttr(s, kSystemBeatsAttr);
    eraseAttr(s, kSystemBeatTypeAttr);
    eraseAttr(s, kSystemTimeSymbolAttr);
  }
}

std::string checkInsertedSystem(const InsertedSystem& sys) {
  if (sys.staves < 1 || sys.staves > kMaxInsertedStaves) {
    return "a staff line holds 1.." + std::to_string(kMaxInsertedStaves) + " staves";
  }
  if (sys.measures.empty() || static_cast<int>(sys.measures.size()) > kMaxInsertedMeasures) {
    return "a staff line holds 1.." + std::to_string(kMaxInsertedMeasures) + " measures";
  }
  if (static_cast<int>(sys.clefs.size()) > sys.staves) return "more clefs than staves";
  for (const auto& c : sys.clefs) {
    if (c && !insertedClefCode(*c)) return "unsupported clef '" + *c + "' (treble, bass, alto or tenor)";
  }
  if (sys.fifths && (*sys.fifths < -7 || *sys.fifths > 7)) return "the key must be -7..7 (flats to sharps)";
  if (sys.meter) {
    const int d = sys.meter->denominator;
    if (sys.meter->numerator < 1 || sys.meter->numerator > 32 || (d != 1 && d != 2 && d != 4 && d != 8 && d != 16 && d != 32)) {
      return "unsupported time signature " + sys.meter->str();
    }
  }
  if (!std::isfinite(sys.order)) return "invalid order";
  return "";
}

const InsertedSystem* InsertedLayout::find(const SymbolId& id) const {
  for (const auto& s : systems) {
    if (s.id == id) return &s;
  }
  return nullptr;
}

const InsertedSystem* InsertedLayout::systemOfStaff(int staff) const {
  for (const auto& s : systems) {
    if (s.hasStaff(staff)) return &s;
  }
  return nullptr;
}

double InsertedLayout::middleY(int staff) const {
  const int k = staff - detected_staves;
  if (k < 0 || k >= static_cast<int>(staff_tops.size())) return 0.0;
  return staff_tops[static_cast<std::size_t>(k)] + 2.0 * interline;
}

std::vector<InsertedSystem> insertedSystems(const SymbolGraph& graph) {
  std::vector<InsertedSystem> out;
  for (const auto& s : graph.symbols()) {
    if (!isInsertedSystemSymbol(s) || !alive(s)) continue;
    if (auto sys = readInsertedSystem(s)) out.push_back(std::move(*sys));
  }
  std::stable_sort(out.begin(), out.end(), [](const InsertedSystem& a, const InsertedSystem& b) {
    return a.order != b.order ? a.order < b.order : a.id < b.id;
  });
  return out;
}

InsertedLayout layoutInsertedSystems(const SymbolGraph& graph, const StaffDetectionResult& detected) {
  InsertedLayout out;
  out.systems = insertedSystems(graph);
  int detectedCount = 0;
  int maxSystem = -1;
  double bottom = detected.image_size.height;
  for (const auto& st : detected.staves) {
    if (!st.inserted_system.empty()) continue;
    ++detectedCount;
    maxSystem = std::max(maxSystem, st.system_index);
    bottom = std::max<double>(bottom, st.bounds.br().y);
  }
  out.detected_staves = detectedCount;
  double il = detected.global_interline;
  if (!(il > 0)) {
    double sum = 0;
    for (const auto& st : detected.staves) sum += st.geometry.interline;
    il = detectedCount > 0 && sum > 0 ? sum / detectedCount : 20.0;
  }
  out.interline = std::clamp(il, 4.0, 200.0);
  out.header = kInsertedHeaderInterlines * out.interline;
  out.measure_width = kInsertedMeasureInterlines * out.interline;
  // Staff and system indices follow creation (id) order, so that inserting
  // or deleting another line never renumbers a line's staves; the vertical
  // place follows the page order.
  std::vector<std::size_t> byId(out.systems.size());
  for (std::size_t i = 0; i < byId.size(); ++i) byId[i] = i;
  std::sort(byId.begin(), byId.end(), [&](std::size_t a, std::size_t b) { return out.systems[a].id < out.systems[b].id; });
  int staff = detectedCount;
  int system = maxSystem + 1;
  for (std::size_t i : byId) {
    out.systems[i].first_staff = staff;
    out.systems[i].system_index = system++;
    staff += out.systems[i].staves;
  }
  out.staff_tops.assign(static_cast<std::size_t>(staff - detectedCount), 0.0);
  double y = bottom + 12.0 * out.interline;
  for (const auto& sys : out.systems) {
    for (int k = 0; k < sys.staves; ++k) {
      out.staff_tops[static_cast<std::size_t>(sys.first_staff + k - detectedCount)] = y;
      y += (k + 1 < sys.staves ? 10.0 : 16.0) * out.interline;
    }
  }
  return out;
}

StaffDetectionResult withInsertedStaves(const StaffDetectionResult& detected, const InsertedLayout& layout) {
  StaffDetectionResult out = detected;
  if (layout.empty()) return out;
  const double d = layout.interline;
  std::vector<const InsertedSystem*> byStaff;
  for (const auto& sys : layout.systems) byStaff.push_back(&sys);
  std::sort(byStaff.begin(), byStaff.end(),
            [](const InsertedSystem* a, const InsertedSystem* b) { return a->first_staff < b->first_staff; });
  for (const InsertedSystem* sp : byStaff) {
    const InsertedSystem& sys = *sp;
    const double right = layout.staffRight(sys);
    for (int k = 0; k < sys.staves; ++k) {
      const int index = sys.first_staff + k;
      const double top = layout.staff_tops[static_cast<std::size_t>(index - layout.detected_staves)];
      Staff st;
      st.index = index;
      st.system_index = sys.system_index;
      st.inserted_system = sys.id.str();
      for (int l = 0; l < Staff::kLineCount; ++l) {
        StaffLine& line = st.lines[static_cast<std::size_t>(l)];
        const double ly = top + l * d;
        line.points = {cv::Point2d(0.0, ly), cv::Point2d(right, ly)};
        line.observed = {0, 0};
        line.thickness = 1.0;
        line.coverage = 0.0;
        line.left = 0;
        line.right = static_cast<int>(std::ceil(right));
      }
      st.geometry.interline = d;
      st.geometry.line_thickness = 1.0;
      st.geometry.left = 0;
      st.geometry.right = static_cast<int>(std::ceil(right));
      st.geometry.top = top;
      st.geometry.bottom = top + 4.0 * d;
      st.bounds = cv::Rect(0, static_cast<int>(std::floor(top)) - 1, static_cast<int>(std::ceil(right)) + 1,
                           static_cast<int>(std::ceil(4.0 * d)) + 3);
      st.confidence = 1.0;
      out.staves.push_back(std::move(st));
    }
  }
  out.system_count = static_cast<int>(detected.system_count + layout.systems.size());
  return out;
}

int bindInsertedSymbols(SymbolGraph& graph, const InsertedLayout& layout) {
  int orphans = 0;
  std::vector<MusicalSymbol> changed;
  for (const auto& s : graph.symbols()) {
    const auto idx = boundSystemIndex(s);
    if (!idx) continue;
    MusicalSymbol b = s;
    const InsertedSystem* sys = layout.find(SymbolId{SymbolType::kMusicalEvent, *idx});
    const int k = attrInt(s, kInsertedStaffAttr).value_or(-1);
    if (!sys || k < 0 || k >= sys->staves) {
      ++orphans;
      b.staff_index = -1;
      changed.push_back(std::move(b));
      continue;
    }
    int m = sys->measureIndex(attrInt(s, kInsertedMeasureAttr).value_or(-1));
    double pos = std::clamp(attr(s, kInsertedPositionAttr).value_or(0.5), 0.0, 1.0);
    if (m < 0) {  // its measure was removed: the end of the line
      m = static_cast<int>(sys->measures.size()) - 1;
      pos = 0.999;
    }
    b.staff_index = sys->first_staff + k;
    const double x = layout.measureLeft(m) + pos * layout.measure_width;
    const double y = layout.middleY(b.staff_index);
    b.center = Point{x, y};
    b.bounds = BoundingBox{static_cast<int>(std::lround(x)), static_cast<int>(std::lround(y)), 0, 0};
    b.original_center = b.center;
    b.original_bounds = b.bounds;
    changed.push_back(std::move(b));
  }
  for (auto& s : changed) graph.replace(s);
  return orphans;
}

bool bindToInsertedStaff(MusicalSymbol& s, const InsertedLayout& layout, int staff, double x) {
  const InsertedSystem* sys = layout.systemOfStaff(staff);
  if (!sys || sys->measures.empty() || layout.measure_width <= 0) return false;
  int m = static_cast<int>(std::floor((x - layout.header) / layout.measure_width));
  m = std::clamp(m, 0, static_cast<int>(sys->measures.size()) - 1);
  const double pos = std::clamp((x - layout.measureLeft(m)) / layout.measure_width, 0.0, 1.0);
  setAttr(s, kInsertedSystemAttr, sys->id.index);
  setAttr(s, kInsertedStaffAttr, staff - sys->first_staff);
  setAttr(s, kInsertedMeasureAttr, sys->measures[static_cast<std::size_t>(m)]);
  setAttr(s, kInsertedPositionAttr, pos);
  s.staff_index = -1;
  s.bounds = BoundingBox{0, 0, 0, 0};
  s.center = Point{0.0, 0.0};
  s.original_bounds = s.bounds;
  s.original_center = s.center;
  return true;
}

std::vector<std::pair<int, double>> systemOrders(const StaffDetectionResult& effective, const SymbolGraph& graph) {
  std::map<int, int> topOf;  // detected system → top staff index
  std::map<int, std::string> insertedOf;
  for (const auto& st : effective.staves) {
    if (!st.inserted_system.empty()) {
      insertedOf[st.system_index] = st.inserted_system;
      continue;
    }
    auto it = topOf.find(st.system_index);
    if (it == topOf.end() || st.index < it->second) topOf[st.system_index] = st.index;
  }
  std::vector<std::pair<int, int>> detected(topOf.begin(), topOf.end());
  std::sort(detected.begin(), detected.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
  std::vector<std::pair<int, double>> out;
  for (std::size_t r = 0; r < detected.size(); ++r) out.emplace_back(detected[r].first, static_cast<double>(r));
  for (const auto& [sys, id] : insertedOf) {
    double order = 0.0;
    if (auto sid = SymbolId::parse(id)) {
      if (const MusicalSymbol* s = graph.find(*sid)) {
        if (auto is = readInsertedSystem(*s)) order = is->order;
      }
    }
    out.emplace_back(sys, order);
  }
  // Detected first on ties (an inserted system with the order of a detected
  // one is placed after it), then by system index.
  std::stable_sort(out.begin(), out.end(), [&](const auto& a, const auto& b) {
    if (a.second != b.second) return a.second < b.second;
    const bool ai = insertedOf.count(a.first) > 0, bi = insertedOf.count(b.first) > 0;
    if (ai != bi) return !ai;
    return a.first < b.first;
  });
  return out;
}

}  // namespace navasync
