#include "navasync/notation/musicxml.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>
#include <set>
#include <sstream>
#include <tuple>

#include "navasync/io/json_writer.hpp"
#include "navasync/correction/music_edit.hpp"

namespace navasync {

std::string_view toString(MusicXmlPolicy p) noexcept { return p == MusicXmlPolicy::kStrict ? "strict" : "draft"; }

std::string voiceColor(int voice) {
  // Blue, green, purple, teal, then repeated; never the provisional orange.
  static const char* kColors[] = {"#1565C0", "#2E7D32", "#6A1B9A", "#00838F", "#AD1457", "#5D4037"};
  const int n = static_cast<int>(sizeof kColors / sizeof kColors[0]);
  const int i = ((voice - 1) % n + n) % n;
  return kColors[i];
}

std::optional<std::int64_t> divisionsFor(const std::vector<Rational>& durations, std::int64_t limit) {
  std::int64_t l = 1;
  for (const auto& d : durations) {
    if (d.den <= 0) return std::nullopt;
    const std::int64_t g = std::gcd(l, d.den);
    const std::int64_t f = d.den / g;
    if (l > limit / f) return std::nullopt;
    l *= f;
  }
  return l <= limit ? std::optional<std::int64_t>(l) : std::nullopt;
}

std::optional<std::int64_t> toDivisions(const Rational& q, std::int64_t divisions) {
  if (q.num <= 0 || q.den <= 0 || divisions <= 0 || divisions % q.den != 0) return std::nullopt;
  const std::int64_t f = divisions / q.den;
  if (q.num > std::numeric_limits<std::int32_t>::max() / f) return std::nullopt;  // MusicXML readers use 32 bits
  return q.num * f;
}

namespace {

// --- minimal XML writer (output only) ---------------------------------------------------

std::string escape(std::string_view s) {
  std::string o;
  o.reserve(s.size());
  for (char c : s) {
    switch (c) {
      case '&': o += "&amp;"; break;
      case '<': o += "&lt;"; break;
      case '>': o += "&gt;"; break;
      case '"': o += "&quot;"; break;
      case '\'': o += "&apos;"; break;
      default: o += c;
    }
  }
  return o;
}

using Attrs = std::vector<std::pair<std::string, std::string>>;

class Xml {
 public:
  void open(const std::string& tag, const Attrs& a = {}) {
    line("<" + tag + attrs(a) + ">");
    stack_.push_back(tag);
  }
  void close() {
    const std::string t = stack_.back();
    stack_.pop_back();
    line("</" + t + ">");
  }
  void leaf(const std::string& tag, const std::string& text, const Attrs& a = {}) {
    line("<" + tag + attrs(a) + ">" + escape(text) + "</" + tag + ">");
  }
  void empty(const std::string& tag, const Attrs& a = {}) { line("<" + tag + attrs(a) + "/>"); }
  void raw(const std::string& s) { out_ << s << '\n'; }
  std::string str() const { return out_.str(); }

 private:
  static std::string attrs(const Attrs& a) {
    std::string s;
    for (const auto& [k, v] : a) s += " " + k + "=\"" + escape(v) + "\"";
    return s;
  }
  void line(const std::string& s) { out_ << std::string(stack_.size() * 2, ' ') << s << '\n'; }
  std::ostringstream out_;
  std::vector<std::string> stack_;
};

/// XML ID (NCName): letters, digits, '_', '-', '.'.
std::string xmlId(std::string s) {
  for (char& c : s) {
    if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-' && c != '.') c = '_';
  }
  return s;
}

bool alive(const MusicalSymbol* s) { return s != nullptr; }

// --- plan -----------------------------------------------------------------------------

struct Event {
  double x = 0;
  std::vector<const InterpretedNote*> notes;  // chord: several
  const InterpretedRest* rest = nullptr;
  Rational duration;
  const NoteDuration* d = nullptr;
  bool provisional = false;
  // Step 17: voice and onset (quarters from the measure start).
  int voice = 1;
  std::optional<Rational> onset;
};

struct PlanMeasure {
  const MusicXmlPageInput* page = nullptr;
  const Measure* m = nullptr;  // null: padding
  int staff = -1;
  int system = -1;
  bool new_system = false, new_page = false;
  /// First measure of a page whose input asks for a new page (starts_page).
  bool forced_page = false;
  std::string rhythm = "unknown";
  bool pickup = false;
  bool provisional = false;
  int omitted = 0;
  /// Step 16.9: an empty measure of an inserted staff line is written as a
  /// full-measure rest of this length (quarters).
  std::optional<Rational> fill_rest;
  std::vector<Event> events;
  std::vector<const MusicalContext*> contexts;  // of this staff-measure, by x
};

struct ContextState {
  std::optional<std::string> clef;
  std::optional<int> fifths;
  std::optional<Meter> meter;
  std::optional<TimeSignatureDisplay> display;
};

std::optional<std::pair<std::string, int>> clefSign(const std::string& c) {
  if (c == "treble") return std::pair<std::string, int>{"G", 2};
  if (c == "bass") return std::pair<std::string, int>{"F", 4};
  if (c == "alto") return std::pair<std::string, int>{"C", 3};
  if (c == "tenor") return std::pair<std::string, int>{"C", 4};
  return std::nullopt;
}

std::string accidentalName(int alter) {
  switch (alter) {
    case -2: return "flat-flat";
    case -1: return "flat";
    case 0: return "natural";
    case 1: return "sharp";
    case 2: return "double-sharp";
    default: return "";
  }
}

std::string pitchText(const InterpretedNote& n) { return n.name.empty() ? "unknown" : n.name; }

}  // namespace

namespace {

// --- Blank score creation: one part with several staves -------------------------------

std::string trimmed(const std::string& line) {
  const auto b = line.find_first_not_of(' ');
  return b == std::string::npos ? std::string() : line.substr(b);
}
std::string indentOf(const std::string& line) { return line.substr(0, line.find_first_not_of(' ')); }
bool startsWith(const std::string& s, const char* p) { return s.rfind(p, 0) == 0; }
/// Integer text of <tag>n</tag> on a line, or nullopt.
std::optional<long long> leafNumber(const std::string& t, const std::string& tag) {
  const std::string open = "<" + tag + ">";
  if (!startsWith(t, open.c_str())) return std::nullopt;
  const auto end = t.find("</", open.size());
  if (end == std::string::npos) return std::nullopt;
  try {
    return std::stoll(t.substr(open.size(), end - open.size()));
  } catch (...) {
    return std::nullopt;
  }
}

/// One staff's measure content, rewritten for staff `staff` (1-based) of a
/// part with several staves. Collects the position reached (divisions).
struct StaffBody {
  std::vector<std::string> lines;   // print and barlines removed
  std::vector<std::string> print;   // <print> block
  std::vector<std::string> left, right;  // barline blocks
  long long end = 0;                // position at the end (divisions)
};

StaffBody rewriteStaff(const std::vector<std::string>& in, int staff, int staves, bool firstMeasure) {
  StaffBody out;
  const int voiceOffset = (staff - 1) * 4;
  std::size_t i = 0;
  auto block = [&](const char* closeTag) {
    std::vector<std::string> b;
    const std::string t = trimmed(in[i]);
    b.push_back(in[i]);
    const bool selfClosed = t.size() >= 2 && t.compare(t.size() - 2, 2, "/>") == 0;
    ++i;
    if (selfClosed) return b;
    while (i < in.size()) {
      b.push_back(in[i]);
      if (trimmed(in[i]) == closeTag) {
        ++i;
        break;
      }
      ++i;
    }
    return b;
  };
  auto renumberVoice = [&](std::string& line) {
    if (auto v = leafNumber(trimmed(line), "voice"); v && voiceOffset > 0) {
      line = indentOf(line) + "<voice>" + std::to_string(*v + voiceOffset) + "</voice>";
    }
  };
  long long pos = 0;
  while (i < in.size()) {
    const std::string t = trimmed(in[i]);
    if (startsWith(t, "<print")) {
      out.print = block("</print>");
    } else if (startsWith(t, "<barline location=\"left\"")) {
      out.left = block("</barline>");
    } else if (startsWith(t, "<barline")) {
      out.right = block("</barline>");
    } else if (startsWith(t, "<note")) {
      auto b = block("</note>");
      bool chord = false;
      std::optional<long long> duration;
      std::size_t staffAt = b.size() - 1;
      for (std::size_t k = 1; k < b.size(); ++k) {
        const std::string bt = trimmed(b[k]);
        if (bt == "<chord/>") chord = true;
        if (!duration) duration = leafNumber(bt, "duration");
        renumberVoice(b[k]);
        if (staffAt == b.size() - 1 && (startsWith(bt, "<beam") || startsWith(bt, "<notations"))) staffAt = k;
      }
      b.insert(b.begin() + static_cast<std::ptrdiff_t>(staffAt),
               indentOf(b[staffAt]) + "<staff>" + std::to_string(staff) + "</staff>");
      if (!chord && duration) pos += *duration;
      out.lines.insert(out.lines.end(), b.begin(), b.end());
    } else if (startsWith(t, "<backup>") || startsWith(t, "<forward>")) {
      const bool forward = startsWith(t, "<forward>");
      auto b = block(forward ? "</forward>" : "</backup>");
      for (auto& l : b) {
        if (auto d = leafNumber(trimmed(l), "duration")) pos += forward ? *d : -*d;
        renumberVoice(l);
      }
      out.lines.insert(out.lines.end(), b.begin(), b.end());
    } else if (startsWith(t, "<direction")) {
      auto b = block("</direction>");
      b.insert(b.end() - 1, indentOf(b.back()) + "  <staff>" + std::to_string(staff) + "</staff>");
      out.lines.insert(out.lines.end(), b.begin(), b.end());
    } else if (t == "<attributes>") {
      auto b = block("</attributes>");
      std::vector<std::string> kept;
      bool stavesWritten = false;
      for (std::size_t k = 0; k < b.size(); ++k) {
        const std::string bt = trimmed(b[k]);
        if (staff > 1 && (startsWith(bt, "<divisions>"))) continue;
        if (staff > 1 && (startsWith(bt, "<key") || startsWith(bt, "<time"))) {
          // Key and time apply to every staff: written once (staff 1).
          const std::string close = startsWith(bt, "<key") ? "</key>" : "</time>";
          while (k < b.size() && trimmed(b[k]) != close) ++k;
          continue;
        }
        if (bt == "<clef>") {
          if (staff == 1 && firstMeasure && !stavesWritten) {
            kept.push_back(indentOf(b[k]) + "<staves>" + std::to_string(staves) + "</staves>");
            kept.push_back(indentOf(b[k]) + "<part-symbol>brace</part-symbol>");
            stavesWritten = true;
          }
          kept.push_back(indentOf(b[k]) + "<clef number=\"" + std::to_string(staff) + "\">");
          continue;
        }
        if (bt == "</attributes>" && staff == 1 && firstMeasure && !stavesWritten) {
          kept.push_back(indentOf(b[k]) + "  <staves>" + std::to_string(staves) + "</staves>");
          kept.push_back(indentOf(b[k]) + "  <part-symbol>brace</part-symbol>");
          stavesWritten = true;
        }
        kept.push_back(b[k]);
      }
      if (kept.size() > 2) out.lines.insert(out.lines.end(), kept.begin(), kept.end());
    } else {
      out.lines.push_back(in[i]);
      ++i;
    }
  }
  out.end = pos;
  return out;
}

/// Rewrites a score of `parts` parts with aligned measures as one part whose
/// staves are the former parts (see MusicXmlOptions::merge_parts).
std::string mergePartsIntoStaves(const std::string& xml, int parts, const MusicXmlOptions& options) {
  std::vector<std::string> lines;
  {
    std::istringstream in(xml);
    for (std::string l; std::getline(in, l);) lines.push_back(l);
  }
  std::vector<std::string> head, tail;
  std::vector<std::vector<std::string>> measureOpen(static_cast<std::size_t>(parts));
  std::vector<std::vector<std::vector<std::string>>> bodies(static_cast<std::size_t>(parts));
  int part = -1;
  bool inPartList = false, done = false;
  std::string partIndent;
  for (std::size_t i = 0; i < lines.size(); ++i) {
    const std::string t = trimmed(lines[i]);
    if (t == "<part-list>") {
      inPartList = true;
      head.push_back(lines[i]);
      const std::string in = indentOf(lines[i]) + "  ";
      head.push_back(in + "<score-part id=\"P1\">");
      const std::string name = options.instrument_name.empty() ? "Staff 1" : options.instrument_name;
      head.push_back(in + "  <part-name" + std::string(options.part_names ? "" : " print-object=\"no\"") + ">" +
                     escape(name) + "</part-name>");
      head.push_back(in + "</score-part>");
      continue;
    }
    if (inPartList) {
      if (t == "</part-list>") {
        inPartList = false;
        head.push_back(lines[i]);
      }
      continue;
    }
    if (startsWith(t, "<part id=")) {
      ++part;
      partIndent = indentOf(lines[i]);
      continue;
    }
    if (t == "</part>") {
      if (part == parts - 1) done = true;
      continue;
    }
    if (part < 0) {
      head.push_back(lines[i]);
      continue;
    }
    if (done) {
      tail.push_back(lines[i]);
      continue;
    }
    if (startsWith(t, "<measure")) {
      measureOpen[static_cast<std::size_t>(part)].push_back(lines[i]);
      bodies[static_cast<std::size_t>(part)].emplace_back();
      continue;
    }
    if (t == "</measure>") continue;
    if (!bodies[static_cast<std::size_t>(part)].empty()) bodies[static_cast<std::size_t>(part)].back().push_back(lines[i]);
  }
  std::ostringstream out;
  for (const auto& l : head) out << l << '\n';
  out << partIndent << "<part id=\"P1\">\n";
  const std::size_t measures = bodies[0].size();
  for (std::size_t m = 0; m < measures; ++m) {
    out << measureOpen[0][m] << '\n';
    const std::string inner = indentOf(measureOpen[0][m]) + "  ";
    std::vector<std::string> right;
    long long position = 0;
    for (int k = 0; k < parts; ++k) {
      if (m >= bodies[static_cast<std::size_t>(k)].size()) continue;
      StaffBody b = rewriteStaff(bodies[static_cast<std::size_t>(k)][m], k + 1, parts, m == 0);
      if (k == 0) {
        for (const auto& l : b.print) out << l << '\n';
        for (const auto& l : b.left) out << l << '\n';
        right = b.right;
      } else if (position > 0) {
        out << inner << "<backup>\n" << inner << "  <duration>" << position << "</duration>\n" << inner << "</backup>\n";
      }
      for (const auto& l : b.lines) out << l << '\n';
      position = b.end;
    }
    for (const auto& l : right) out << l << '\n';
    out << indentOf(measureOpen[0][m]) << "</measure>\n";
  }
  out << partIndent << "</part>\n";
  for (const auto& l : tail) out << l << '\n';
  return out.str();
}

}  // namespace

Result<MusicXmlExport> exportMusicXml(const std::vector<MusicXmlPageInput>& pages, const MusicXmlOptions& options) {
  for (const auto& p : pages) {
    if (!p.staves || !p.measures || !p.context || !p.notes || !p.durations) {
      return makeError(ErrorCode::kInvalidArgument, "musicxml: incomplete page input");
    }
  }
  if (options.max_divisions < 1) return makeError(ErrorCode::kInvalidArgument, "musicxml: max_divisions must be >= 1");
  const bool strict = options.policy == MusicXmlPolicy::kStrict;
  MusicXmlExport out;
  out.policy = options.policy;

  // Staff position of every staff within its system; parts = positions.
  std::vector<std::map<int, std::pair<int, int>>> position(pages.size());  // staff → (system, position)
  int partCount = 0, staffCount = 0;
  for (std::size_t pi = 0; pi < pages.size(); ++pi) {
    std::map<int, std::vector<int>> bySystem;
    for (const auto& st : pages[pi].staves->staves) bySystem[st.system_index].push_back(st.index);
    for (auto& [sys, ids] : bySystem) {
      std::sort(ids.begin(), ids.end());
      for (std::size_t k = 0; k < ids.size(); ++k) position[pi][ids[k]] = {sys, static_cast<int>(k)};
      partCount = std::max(partCount, static_cast<int>(ids.size()));
      staffCount += static_cast<int>(ids.size());
    }
  }
  out.parts = partCount;

  // Measures of each part in document order.
  std::vector<std::vector<PlanMeasure>> parts(static_cast<std::size_t>(partCount));
  for (std::size_t pi = 0; pi < pages.size(); ++pi) {
    const auto& page = pages[pi];
    // Systems in page order (as the measures are numbered): inserted staff
    // lines (16.9) take their place among the detected ones.
    std::vector<int> systems;
    for (const auto& sm : page.measures->systems) {
      if (std::find(systems.begin(), systems.end(), sm.system_index) == systems.end()) systems.push_back(sm.system_index);
    }
    {
      std::set<int> rest;
      for (const auto& [staff, sp] : position[pi]) rest.insert(sp.first);
      for (int sys : rest) {
        if (std::find(systems.begin(), systems.end(), sys) == systems.end()) systems.push_back(sys);
      }
    }
    bool firstOfPage = true;
    for (int sys : systems) {
      for (const auto& [staff, sp] : position[pi]) {
        if (sp.first != sys) continue;
        std::vector<const Measure*> ms;
        for (const auto& m : page.measures->measures) {
          if (m.system_index == sys && std::find(m.staves.begin(), m.staves.end(), staff) != m.staves.end()) {
            ms.push_back(&m);
          }
        }
        std::sort(ms.begin(), ms.end(), [](const Measure* a, const Measure* b) { return a->left.right < b->left.right; });
        for (std::size_t i = 0; i < ms.size(); ++i) {
          PlanMeasure pm;
          pm.page = &page;
          pm.m = ms[i];
          pm.staff = staff;
          pm.system = sys;
          pm.new_system = i == 0;
          pm.new_page = i == 0 && firstOfPage && pi > 0;
          pm.forced_page = pm.new_page && page.starts_page;
          parts[static_cast<std::size_t>(sp.second)].push_back(std::move(pm));
        }
      }
      firstOfPage = false;
    }
  }
  std::size_t longest = 0;
  for (const auto& p : parts) longest = std::max(longest, p.size());
  for (std::size_t k = 0; k < parts.size(); ++k) {
    if (parts[k].size() < longest) {
      out.warnings.push_back("part P" + std::to_string(k + 1) + " has " + std::to_string(parts[k].size()) + " of " +
                             std::to_string(longest) + " measures (barlines not aligned across staves or a staff "
                             "missing in some systems): padded with empty measures at the end");
      parts[k].resize(longest);
    }
  }
  out.measures = static_cast<int>(longest);

  auto omit = [&](const std::string& id, const char* kind, const PlanMeasure& pm, std::string reason) {
    out.omitted.push_back({id, kind, pm.page ? pm.page->page_index : 0, pm.staff, pm.m ? pm.m->id : "",
                           std::move(reason)});
  };

  // Events outside every exported staff-measure (no staff or measure
  // association) are reported, never dropped silently.
  {
    std::set<std::tuple<const MusicXmlPageInput*, int, std::string>> covered;
    for (const auto& part : parts) {
      for (const auto& pm : part) {
        if (pm.m) covered.insert({pm.page, pm.staff, pm.m->id});
      }
    }
    for (const auto& page : pages) {
      auto check = [&](const std::string& id, const char* kind, int staff, const std::string& measure) {
        if (covered.count({&page, staff, measure}) != 0) return;
        out.omitted.push_back({id, kind, page.page_index, staff, measure,
                               staff < 0 || measure.empty() ? "no staff or measure association"
                                                            : "staff-measure not in the exported layout"});
      };
      for (const auto& n : page.notes->notes) check(n.id, "note", n.staff_index, n.measure_id);
      for (const auto& r : page.durations->rests) check(r.id, "rest", r.staff_index, r.measure_id);
    }
  }

  // Events of each staff-measure.
  std::int64_t divisions = 1;
  for (auto& part : parts) {
    for (auto& pm : part) {
      if (!pm.m) continue;
      const auto& page = *pm.page;
      for (const auto& c : page.context->contexts) {
        if (c.page_index == page.page_index && c.staff_index == pm.staff && c.measure_id == pm.m->id) {
          pm.contexts.push_back(&c);
        }
      }
      std::stable_sort(pm.contexts.begin(), pm.contexts.end(),
                       [](const MusicalContext* a, const MusicalContext* b) { return a->x < b->x; });
      std::optional<Rational> capacity;
      for (const auto& r : page.durations->measures) {
        if (r.measure_id == pm.m->id && r.staff_index == pm.staff) {
          pm.rhythm = r.status;
          capacity = r.capacity;
          pm.pickup = r.possible_pickup && r.status == "incomplete";
        }
      }
      // Firm shared stems (chords).
      std::map<SymbolId, int> heads;
      if (page.graph) {
        for (const auto& r : page.graph->relationships()) {
          if (r.kind == RelationshipKind::kNoteheadStem && !r.ambiguous && alive(page.graph->find(r.from)) &&
              alive(page.graph->find(r.to))) {
            ++heads[r.to];
          }
        }
      }
      std::vector<Event> evs;
      std::map<SymbolId, std::size_t> chordOf;
      std::map<std::string, std::size_t> eventOf;  // step 17 rhythmic event id → evs index
      bool measureBad = false;  // strict: something not exportable
      for (const auto& n : page.notes->notes) {
        if (n.staff_index != pm.staff || n.measure_id != pm.m->id) continue;
        const NoteDuration* d = n.duration ? &*n.duration : nullptr;
        std::string why;
        if (!n.step || !n.octave || !n.alter || n.status == PitchStatus::kUnresolved) why = "pitch unknown (" + pitchText(n) + ")";
        else if (!d || !d->type || !d->effective) why = "duration unknown";
        else if (d->status == DurationStatus::kUnresolved || d->status == DurationStatus::kUnsupported)
          why = std::string("duration ") + std::string(toString(d->status));
        else if (strict && (n.status != PitchStatus::kResolved || d->status != DurationStatus::kResolved))
          why = "uncertain pitch or duration (strict)";
        else if (strict && n.staff_assignment == StaffAssignmentStatus::kAmbiguous) why = "ambiguous staff (strict)";
        if (!why.empty()) {
          omit(n.id, "note", pm, why);
          ++pm.omitted;
          measureBad = true;
          continue;
        }
        const bool prov = n.status != PitchStatus::kResolved || d->status != DurationStatus::kResolved ||
                          n.staff_assignment == StaffAssignmentStatus::kAmbiguous;
        // Step 17: the reconstructed rhythmic event (chord, voice, onset).
        if (const RhythmicEvent* rev = page.durations->eventOf(n.id)) {
          if (auto it = eventOf.find(rev->id); it != eventOf.end()) {
            Event& e = evs[it->second];
            if (e.duration != *d->effective) {
              omit(n.id, "note", pm, "duration differs from the other notes of its chord");
              ++pm.omitted;
              measureBad = true;
              continue;
            }
            e.notes.push_back(&n);
            e.x = std::min(e.x, n.center.x);
            e.provisional = e.provisional || prov || rev->voice_ambiguous;
            continue;
          }
          eventOf[rev->id] = evs.size();
          Event e;
          e.x = n.center.x;
          e.notes.push_back(&n);
          e.duration = *d->effective;
          e.d = d;
          e.provisional = prov;
          e.voice = rev->voice;
          e.onset = rev->onset;
          evs.push_back(std::move(e));
          continue;
        }
        std::optional<SymbolId> chordKey;
        if (d->stem && heads[*d->stem] >= 2) chordKey = d->stem;
        else if (page.graph) chordKey = eventChordKey(*page.graph, n.notehead);  // inserted chord (16.7)
        if (chordKey) {
          if (auto it = chordOf.find(*chordKey); it != chordOf.end()) {
            Event& e = evs[it->second];
            if (e.duration != *d->effective) {
              omit(n.id, "note", pm, "duration differs from the other notes of its stem");
              ++pm.omitted;
              measureBad = true;
              continue;
            }
            e.notes.push_back(&n);
            e.x = std::min(e.x, n.center.x);
            e.provisional = e.provisional || prov;
            continue;
          }
          chordOf[*chordKey] = evs.size();
        }
        Event e;
        e.x = n.center.x;
        e.notes.push_back(&n);
        e.duration = *d->effective;
        e.d = d;
        e.provisional = prov;
        evs.push_back(std::move(e));
      }
      for (const auto& r : page.durations->rests) {
        if (r.staff_index != pm.staff || r.measure_id != pm.m->id) continue;
        const NoteDuration& d = r.duration;
        std::optional<Rational> dur = d.effective;
        std::string why;
        if (d.multi_measure_count) {
          dur = capacity;
          if (!dur) why = "multi-measure rest without a known meter";
          else if (strict) why = "multi-measure rest (not exported in strict mode)";
          else out.warnings.push_back(r.id + ": multi-measure rest (" + std::to_string(*d.multi_measure_count) +
                                      " measures) exported as one measure rest");
        }
        if (why.empty() && (!dur || d.status == DurationStatus::kUnresolved || d.status == DurationStatus::kUnsupported)) {
          why = "rest duration unknown";
        } else if (why.empty() && strict && d.status != DurationStatus::kResolved) {
          why = "uncertain rest duration (strict)";
        }
        if (!why.empty()) {
          omit(r.id, "rest", pm, why);
          ++pm.omitted;
          measureBad = true;
          continue;
        }
        Event e;
        e.x = r.center.x;
        e.rest = &r;
        e.duration = *dur;
        e.d = &d;
        e.provisional = d.status != DurationStatus::kResolved || d.multi_measure_count.has_value();
        if (const RhythmicEvent* rev = page.durations->eventOf(r.id)) {
          e.voice = rev->voice;
          e.onset = rev->onset;
        }
        evs.push_back(std::move(e));
      }
      // Step 17: several voices are written one after the other (backup /
      // forward), each in onset order; a single voice keeps the x order.
      std::set<int> voicesHere;
      for (const auto& e : evs) voicesHere.insert(e.voice);
      if (voicesHere.size() > 1) {
        std::stable_sort(evs.begin(), evs.end(), [](const Event& a, const Event& b) {
          if (a.voice != b.voice) return a.voice < b.voice;
          if (a.onset && b.onset && *a.onset != *b.onset) return *a.onset < *b.onset;
          return a.x < b.x;
        });
      } else {
        std::stable_sort(evs.begin(), evs.end(), [](const Event& a, const Event& b) { return a.x < b.x; });
      }
      for (auto& e : evs) {
        std::sort(e.notes.begin(), e.notes.end(), [](const InterpretedNote* a, const InterpretedNote* b) {
          return a->midi.value_or(0) < b->midi.value_or(0);
        });
      }

      const bool sequentialOk = pm.rhythm == "complete" || pm.rhythm == "empty";
      if (strict && (!sequentialOk || measureBad)) {
        if (!evs.empty() || measureBad) {
          omit(pm.m->id, "measure", pm,
               measureBad ? "contains events that cannot be exported reliably" : "measure rhythm " + pm.rhythm);
          for (const auto& e : evs) {
            if (e.rest) omit(e.rest->id, "rest", pm, "measure not exported (strict)");
            for (const auto* n : e.notes) omit(n->id, "note", pm, "measure not exported (strict)");
          }
        }
        continue;
      }
      // Integer divisions: events needing too fine a grid are omitted.
      for (auto& e : evs) {
        const auto dv = divisionsFor({Rational{1, divisions}, e.duration}, options.max_divisions);
        if (!dv || !toDivisions(e.duration, *dv)) {
          for (const auto* n : e.notes) omit(n->id, "note", pm, "duration " + e.duration.str() + " not representable");
          if (e.rest) omit(e.rest->id, "rest", pm, "duration " + e.duration.str() + " not representable");
          ++pm.omitted;
          e.d = nullptr;  // marks dropped
          continue;
        }
        divisions = *dv;
      }
      std::erase_if(evs, [](const Event& e) { return e.d == nullptr; });
      // Step 16.9: an empty measure of an inserted staff line holds a
      // full-measure rest (when its meter is known).
      if (evs.empty() && pm.omitted == 0 && pm.staff >= 0 &&
          static_cast<std::size_t>(pm.staff) < page.staves->staves.size() &&
          !page.staves->staves[static_cast<std::size_t>(pm.staff)].inserted_system.empty()) {
        std::optional<Rational> cap = capacity;
        if (!cap) {
          for (const auto* c : pm.contexts) {
            if (c->meter) {
              cap = measureCapacity(c->meter->numerator, c->meter->denominator);
              break;
            }
          }
        }
        if (cap) {
          if (const auto dv = divisionsFor({Rational{1, divisions}, *cap}, options.max_divisions); dv && toDivisions(*cap, *dv)) {
            divisions = *dv;
            pm.fill_rest = cap;
          }
        }
      }
      pm.events = std::move(evs);
      pm.provisional = !strict && (!sequentialOk || pm.omitted > 0 ||
                                   std::any_of(pm.events.begin(), pm.events.end(),
                                               [](const Event& e) { return e.provisional; }));
      if (pm.provisional) {
        out.provisional_measures.push_back(std::to_string(pm.page->page_index) + ":" + std::to_string(pm.staff) + ":" +
                                           pm.m->id + " (" + pm.rhythm +
                                           (pm.omitted ? ", " + std::to_string(pm.omitted) + " omitted" : "") + ")");
      }
    }
  }
  out.divisions = divisions;

  // --- write ---------------------------------------------------------------------------
  Xml x;
  x.raw(R"(<?xml version="1.0" encoding="UTF-8" standalone="no"?>)");
  x.raw(R"(<!DOCTYPE score-partwise PUBLIC "-//Recordare//DTD MusicXML 4.0 Partwise//EN" )"
        R"("http://www.musicxml.org/dtds/partwise.dtd">)");
  x.open("score-partwise", {{"version", "4.0"}});
  x.open("work");
  x.leaf("work-title", options.title);
  x.close();
  x.open("identification");
  if (!options.composer.empty()) x.leaf("creator", options.composer, {{"type", "composer"}});
  x.open("encoding");
  x.leaf("software", "MaestroVision OMR (early preview; graphical order, provisional sequence)");
  x.empty("supports", {{"element", "accidental"}, {"type", "yes"}});
  x.close();
  x.open("miscellaneous");
  x.leaf("miscellaneous-field", std::string(toString(options.policy)), {{"name", "navasync-export-policy"}});
  x.close();
  x.close();
  // Step 21.5: with a composer, the page-1 header is written as credits
  // (the renderer prints credits, not identification creators). Without
  // one the output is unchanged (the renderer titles from work-title).
  if (!options.composer.empty()) {
    x.open("credit", {{"page", "1"}});
    x.leaf("credit-type", "title");
    x.leaf("credit-words", options.title, {{"justify", "center"}, {"valign", "top"}, {"font-weight", "bold"}});
    x.close();
    x.open("credit", {{"page", "1"}});
    x.leaf("credit-type", "composer");
    x.leaf("credit-words", options.composer, {{"justify", "right"}, {"valign", "top"}});
    x.close();
  }
  x.open("part-list");
  const bool grouped = options.staff_group == "brace" && partCount > 1;
  if (grouped) {
    x.open("part-group", {{"type", "start"}, {"number", "1"}});
    if (!options.instrument_name.empty() && options.part_names) x.leaf("group-name", options.instrument_name);
    x.leaf("group-symbol", "brace");
    x.leaf("group-barline", "yes");
    x.close();
  }
  for (int k = 0; k < partCount; ++k) {
    x.open("score-part", {{"id", "P" + std::to_string(k + 1)}});
    // Grouped staves of one instrument carry no "Staff N" names.
    // A single staff of a named instrument (blank score creation) is named after it.
    const std::string name =
        partCount == 1 && !options.instrument_name.empty() ? options.instrument_name : "Staff " + std::to_string(k + 1);
    if (options.part_names && !grouped) x.leaf("part-name", name);
    else x.leaf("part-name", name, {{"print-object", "no"}});
    x.close();
  }
  if (grouped) x.empty("part-group", {{"type", "stop"}, {"number", "1"}});
  x.close();

  JsonWriter map(2);
  map.beginObject();
  map.field("format", "navasync.preview_source_map/1");
  map.field("policy", std::string(toString(options.policy)));
  map.field("divisions", divisions);
  map.key("parts").beginArray();
  for (int k = 0; k < partCount; ++k) {
    map.beginObject().field("id", "P" + std::to_string(k + 1)).field("staff_position", k).endObject();
  }
  map.endArray();
  JsonWriter mapMeasures(2), mapEvents(2);
  std::vector<std::string> measureEntries, eventEntries;

  // Step 16.9: an inserted staff line is a line of its own: its first
  // measure, and the first measure after it, start a system.
  std::vector<bool> insertedStarts;
  {
    const std::size_t columns = parts.empty() ? 0 : parts.front().size();
    insertedStarts.assign(columns, false);
    auto insertedAt = [&](std::size_t i) {
      for (const auto& part : parts) {
        const PlanMeasure& pm = part[i];
        if (!pm.m || !pm.page || pm.staff < 0 || static_cast<std::size_t>(pm.staff) >= pm.page->staves->staves.size()) {
          continue;
        }
        return std::optional<bool>(!pm.page->staves->staves[static_cast<std::size_t>(pm.staff)].inserted_system.empty());
      }
      return std::optional<bool>();
    };
    auto systemOf = [&](std::size_t i) -> std::pair<const MusicXmlPageInput*, int> {
      for (const auto& part : parts) {
        if (part[i].m) return {part[i].page, part[i].system};
      }
      return {nullptr, -1};
    };
    for (std::size_t i = 1; i < columns; ++i) {
      const auto a = insertedAt(i - 1), b = insertedAt(i);
      if (!a || !b || systemOf(i - 1) == systemOf(i)) continue;
      if (*a || *b) insertedStarts[i] = true;
    }
    for (std::size_t i = 0; i < columns; ++i) {
      if (insertedStarts[i]) out.inserted_system_starts.push_back(static_cast<int>(i) + 1);
    }
  }

  // Step 16.7 layout: system starts per measure column (stable keys).
  std::vector<bool> systemStarts;
  ScoreLayout effectiveLayout = options.layout.value_or(ScoreLayout{});
  if (options.layout) {
    const std::size_t columns = parts.empty() ? 0 : parts.front().size();
    std::vector<std::string> keys(columns);
    for (std::size_t i = 0; i < columns; ++i) {
      for (const auto& part : parts) {
        if (i < part.size() && part[i].m) {
          keys[i] = measureLayoutKey(part[i].page->page_index, part[i].m->id);
          break;
        }
      }
    }
    // Inserted staff lines (16.9) act as manual breaks.
    for (std::size_t i = 0; i < columns && i < insertedStarts.size(); ++i) {
      if (insertedStarts[i] && !keys[i].empty() &&
          std::find(effectiveLayout.breaks.begin(), effectiveLayout.breaks.end(), keys[i]) == effectiveLayout.breaks.end()) {
        effectiveLayout.breaks.push_back(keys[i]);
      }
    }
    systemStarts = layoutSystemStarts(keys, effectiveLayout);
    out.requested_exact = options.layout->measures_per_system > 0;
    if (effectiveLayout.fixedBreaks()) {
      for (std::size_t i = 0; i < systemStarts.size(); ++i) {
        if (systemStarts[i]) out.requested_system_starts.push_back(static_cast<int>(i) + 1);
      }
    }
  }

  for (int k = 0; k < partCount; ++k) {
    const std::string pid = "P" + std::to_string(k + 1);
    x.open("part", {{"id", pid}});
    ContextState state;
    std::set<std::string> reported;
    const bool startsWithPickup = !parts[static_cast<std::size_t>(k)].empty() && parts[static_cast<std::size_t>(k)][0].pickup;
    for (std::size_t i = 0; i < parts[static_cast<std::size_t>(k)].size(); ++i) {
      const PlanMeasure& pm = parts[static_cast<std::size_t>(k)][i];
      const int number = static_cast<int>(i) + (startsWithPickup ? 0 : 1);
      const std::string mid = pid + "-m" + std::to_string(i + 1);
      Attrs ma{{"number", std::to_string(number)}, {"id", mid}};
      if (i == 0 && pm.pickup) ma.emplace_back("implicit", "yes");
      x.open("measure", ma);
      {
        JsonWriter e(0);
        e.beginObject();
        e.field("musicxml_id", mid).field("part", pid).field("number", number);
        if (pm.m) {
          e.field("page_index", static_cast<std::uint64_t>(pm.page->page_index));
          e.field("system_index", pm.system).field("staff_index", pm.staff);
          e.field("measure_id", pm.m->id).field("logical_index", pm.m->logical_index);
          e.field("rhythm_status", pm.rhythm);
        } else {
          e.field("padding", true);
        }
        e.field("provisional", pm.provisional);
        e.endObject();
        measureEntries.push_back(e.str());
      }
      if (options.layout) {
        // Layout directives only (the scanned systems are not reproduced).
        Attrs pa;
        if (i > 0 && pm.forced_page) {
          pa.emplace_back("new-page", "yes");
        } else if (i > 0 && i < systemStarts.size() && systemStarts[i] && effectiveLayout.fixedBreaks()) {
          pa.emplace_back("new-system", "yes");
        }
        if (i == 0 && !options.layout->measure_numbers) {
          x.open("print", pa);
          x.leaf("measure-numbering", "none");
          x.close();
        } else if (!pa.empty()) {
          x.empty("print", pa);
        }
      } else if (pm.new_system || pm.new_page) {
        Attrs pa;
        if (pm.new_page) pa.emplace_back("new-page", "yes");
        else if (i > 0) pa.emplace_back("new-system", "yes");
        if (!pa.empty()) x.empty("print", pa);
      }
      if (pm.m && (pm.m->left.type == BarlineType::kStartRepeat || pm.m->left.type == BarlineType::kEndStartRepeat)) {
        x.open("barline", {{"location", "left"}});
        x.leaf("bar-style", "heavy-light");
        x.empty("repeat", {{"direction", "forward"}});
        x.close();
      }
      // Context changes: emits the elements whose effective value changed.
      auto applyContext = [&](const MusicalContext* c, bool first) {
        ContextState next = state;
        if (c) {
          if (c->clef) next.clef = c->clef;
          if (c->fifths) next.fifths = c->fifths;
          if (c->meter) {
            next.meter = c->meter;
            next.display = c->display;
          }
        }
        auto missing = [&](const std::string& what) {
          const std::string key = pid + ":" + what;
          if (reported.insert(key).second) {
            out.missing_context.push_back(pid + " from measure " + std::to_string(number) + ": " + what +
                                          " unknown (not assumed)");
          }
        };
        if (pm.m) {
          if (!next.clef) missing("clef");
          if (!next.fifths) missing("key signature");
          if (!next.meter) missing("time signature");
        }
        const bool divisionsNow = first && i == 0;
        const bool keyChanged = next.fifths && next.fifths != state.fifths;
        const bool timeChanged = next.meter && (next.meter != state.meter || next.display != state.display);
        std::optional<std::pair<std::string, int>> sign;
        if (next.clef && next.clef != state.clef) {
          sign = clefSign(*next.clef);
          if (!sign && reported.insert(pid + ":clef:" + *next.clef).second) {
            out.missing_context.push_back(pid + ": clef '" + *next.clef + "' not supported in the preview");
          }
        }
        if (divisionsNow || keyChanged || timeChanged || sign) {
          x.open("attributes");
          if (divisionsNow) x.leaf("divisions", std::to_string(divisions));
          if (keyChanged) {
            x.open("key");
            if (state.fifths && *state.fifths != 0 && *next.fifths == 0) x.leaf("cancel", std::to_string(*state.fifths));
            x.leaf("fifths", std::to_string(*next.fifths));
            x.close();
          }
          if (timeChanged) {
            Attrs ta;
            if (next.display == TimeSignatureDisplay::kCommon) ta.emplace_back("symbol", "common");
            if (next.display == TimeSignatureDisplay::kCut) ta.emplace_back("symbol", "cut");
            x.open("time", ta);
            x.leaf("beats", std::to_string(next.meter->numerator));
            x.leaf("beat-type", std::to_string(next.meter->denominator));
            x.close();
          }
          if (sign) {
            x.open("clef");
            x.leaf("sign", sign->first);
            x.leaf("line", std::to_string(sign->second));
            x.close();
          }
          x.close();
        }
        state = next;
      };
      applyContext(pm.contexts.empty() ? nullptr : pm.contexts.front(), true);
      std::size_t nextContext = 1;
      if (pm.omitted > 0 && !strict && options.omission_marks) {
        x.open("direction", {{"placement", "above"}});
        x.open("direction-type");
        x.leaf("words", std::to_string(pm.omitted) + " omitted");
        x.close();
        x.close();
      }
      // Beams: consecutive notes (eighth or shorter) sharing a recognised beam
      // symbol; the renderer derives the number of beam lines from the types.
      const std::size_t ne = pm.events.size();
      std::vector<std::string> beamState(ne), tupletState(ne);
      auto beamable = [&](std::size_t ei) {
        const Event& ev = pm.events[ei];
        return !ev.rest && ev.d && ev.d->type && *ev.d->type >= NoteType::kEighth && !ev.d->beams.empty();
      };
      auto sharesBeam = [&](std::size_t a, std::size_t b) {
        if (!beamable(a) || !beamable(b)) return false;
        for (const auto& id : pm.events[a].d->beams) {
          if (std::find(pm.events[b].d->beams.begin(), pm.events[b].d->beams.end(), id) != pm.events[b].d->beams.end()) {
            return true;
          }
        }
        return false;
      };
      for (std::size_t ek = 0; ek < ne; ++ek) {
        const bool prev = ek > 0 && sharesBeam(ek - 1, ek);
        const bool next = ek + 1 < ne && sharesBeam(ek, ek + 1);
        beamState[ek] = prev && next ? "continue" : next ? "begin" : prev ? "end" : "";
      }
      // Tuplet brackets: runs of events with the same ratio whose effective
      // durations add up exactly to normal-notes × the first event's type.
      for (std::size_t ek = 0; ek < ne;) {
        const NoteDuration* first = pm.events[ek].d;
        if (!first || !first->tuplet || !first->type) {
          ++ek;
          continue;
        }
        const auto target = baseDuration(*first->type).times(Rational::integer(first->tuplet->normal));
        Rational sum = Rational::integer(0);
        std::size_t j = ek;
        bool closed = false;
        while (j < ne && pm.events[j].d && pm.events[j].d->tuplet == first->tuplet) {
          const auto next = sum.plus(pm.events[j].duration);
          ++j;
          if (!next || !target) break;
          sum = *next;
          if (sum == *target) {
            closed = true;
            break;
          }
          if (*target < sum) break;
        }
        if (closed && j - ek >= 2) {
          tupletState[ek] = "start";
          tupletState[j - 1] = "stop";
        } else {
          out.warnings.push_back(pid + " measure " + std::to_string(number) +
                                 ": tuplet group without an exact total; time-modification only, no bracket");
        }
        ek = j;
      }
      auto beamAndTuplet = [&](std::size_t ek) {
        if (!beamState[ek].empty()) x.leaf("beam", beamState[ek], {{"number", "1"}});
        if (!tupletState[ek].empty()) {
          x.open("notations");
          x.empty("tuplet", {{"type", tupletState[ek]}, {"bracket", "yes"}});
          x.close();
        }
      };
      auto timeModification = [&](const NoteDuration& td) {
        if (!td.tuplet) return;
        x.open("time-modification");
        x.leaf("actual-notes", std::to_string(td.tuplet->actual));
        x.leaf("normal-notes", std::to_string(td.tuplet->normal));
        x.close();
      };
      std::map<int, int> accidentalState;  // diatonic index → alteration in effect (this measure)
      // Step 17: position in the measure (divisions) and voices.
      std::set<int> measureVoices;
      for (const auto& e : pm.events) measureVoices.insert(e.voice);
      const bool polyphonic = measureVoices.size() > 1;
      std::int64_t measurePos = 0;
      int currentVoice = pm.events.empty() ? 1 : pm.events.front().voice;
      for (std::size_t ek = 0; ek < ne; ++ek) {
        const Event& e = pm.events[ek];
        while (nextContext < pm.contexts.size() && pm.contexts[nextContext]->x <= e.x) {
          applyContext(pm.contexts[nextContext++], false);
        }
        const auto dur = toDivisions(e.duration, divisions);
        if (polyphonic) {
          if (e.voice != currentVoice) {
            if (measurePos > 0) {
              x.open("backup");
              x.leaf("duration", std::to_string(measurePos));
              x.close();
            }
            measurePos = 0;
            currentVoice = e.voice;
          }
          if (e.onset) {
            const auto at = toDivisions(*e.onset, divisions);
            if (at && *at > measurePos) {
              x.open("forward");
              x.leaf("duration", std::to_string(*at - measurePos));
              x.leaf("voice", std::to_string(e.voice));
              x.close();
              measurePos = *at;
            }
          }
        }
        measurePos += dur.value_or(0);
        const std::string voiceText = std::to_string(e.voice);
        const bool provisional = !strict && (e.provisional || pm.provisional);
        // An empty provisional_color gives a clean black score (the map
        // still says which events are provisional). Voice colours (step 17)
        // replace it when asked for.
        const std::string color =
            options.voice_colors ? voiceColor(e.voice) : (provisional ? options.provisional_color : "");
        auto stem = [&]() {
          if (polyphonic && !e.rest) x.leaf("stem", e.voice % 2 == 1 ? "up" : "down");
        };
        auto common = [&](bool fullMeasure) {
          x.leaf("duration", std::to_string(dur.value_or(0)));
          x.leaf("voice", voiceText);
          if (!fullMeasure && e.d->type) x.leaf("type", std::string(toString(*e.d->type)));
          if (!fullMeasure) {
            for (int dd = 0; dd < e.d->dots; ++dd) x.empty("dot");
          }
        };
        auto source = [&](const std::string& xid, const char* kind, const std::string& nid, const std::string& src,
                          bool chord, const std::string& label) {
          JsonWriter j(0);
          j.beginObject();
          j.field("musicxml_id", xid).field("kind", kind).field("id", nid).field("source_symbol_id", src);
          j.field("page_index", static_cast<std::uint64_t>(pm.page->page_index));
          j.field("system_index", pm.system).field("staff_index", pm.staff);
          j.field("measure_id", pm.m->id).field("part", pid).field("measure_number", number);
          j.field("measure_musicxml_id", mid).field("chord", chord).field("provisional", provisional);
          j.field("voice", e.voice);
          j.field("label", label);
          j.endObject();
          eventEntries.push_back(j.str());
        };
        if (e.rest) {
          const std::string xid = xmlId("p" + std::to_string(pm.page->page_index + 1) + "_" + e.rest->id);
          Attrs na{{"id", xid}};
          if (!color.empty()) na.emplace_back("color", color);
          x.open("note", na);
          const bool full = e.d->full_measure || e.d->multi_measure_count.has_value();
          x.empty("rest", full ? Attrs{{"measure", "yes"}} : Attrs{});
          common(full);
          if (!full) {
            timeModification(*e.d);
            beamAndTuplet(ek);
          }
          x.close();
          ++out.rests;
          source(xid, "rest", e.rest->id, e.rest->rest.str(), false, "Rest — " + e.d->label());
          continue;
        }
        for (std::size_t ni = 0; ni < e.notes.size(); ++ni) {
          const InterpretedNote& n = *e.notes[ni];
          const std::string xid = xmlId("p" + std::to_string(pm.page->page_index + 1) + "_" + n.id);
          Attrs na{{"id", xid}};
          if (!color.empty()) na.emplace_back("color", color);
          x.open("note", na);
          if (ni > 0) x.empty("chord");
          x.open("pitch");
          x.leaf("step", std::string(1, stepLetter(*n.step)));
          if (*n.alter != 0) x.leaf("alter", std::to_string(*n.alter));
          x.leaf("octave", std::to_string(*n.octave));
          x.close();
          const NoteDuration& d = *n.duration;
          x.leaf("duration", std::to_string(dur.value_or(0)));
          x.leaf("voice", voiceText);
          x.leaf("type", std::string(toString(*d.type)));
          for (int dd = 0; dd < d.dots; ++dd) x.empty("dot");
          // Shown accidentals: written ones (recognised or requested by the
          // user), and any alteration the key and the measure's earlier
          // accidentals do not already give (edited pitches). Unknown key:
          // only written accidentals.
          {
            const int di = diatonicIndex(*n.step, *n.octave);
            std::optional<int> expected;
            if (auto it = accidentalState.find(di); it != accidentalState.end()) expected = it->second;
            else if (n.fifths) expected = keyAlteration(*n.fifths, *n.step);
            const bool show = n.accidental || n.written_accidental || (expected && *expected != *n.alter);
            if (show) {
              const std::string acc = accidentalName(n.written_accidental ? *n.written_accidental : *n.alter);
              if (!acc.empty()) {
                x.leaf("accidental", acc, n.courtesy_accidental ? Attrs{{"cautionary", "yes"}} : Attrs{});
              }
            }
            accidentalState[di] = *n.alter;
          }
          timeModification(d);
          stem();
          if (ni == 0) beamAndTuplet(ek);
          x.close();
          ++out.notes;
          source(xid, "note", n.id, n.notehead.str(), ni > 0, pitchText(n) + " — " + d.label());
        }
      }
      if (pm.fill_rest) {
        x.open("note");
        x.empty("rest", {{"measure", "yes"}});
        x.leaf("duration", std::to_string(toDivisions(*pm.fill_rest, divisions).value_or(0)));
        ++out.measure_rests;
        x.leaf("voice", "1");
        x.close();
      }
      if (pm.m) {
        const BarlineType t = pm.m->right.type;
        if (t == BarlineType::kDouble || t == BarlineType::kFinal || t == BarlineType::kEndRepeat ||
            t == BarlineType::kEndStartRepeat) {
          x.open("barline", {{"location", "right"}});
          x.leaf("bar-style", t == BarlineType::kDouble ? "light-light" : "light-heavy");
          if (t == BarlineType::kEndRepeat || t == BarlineType::kEndStartRepeat) {
            x.empty("repeat", {{"direction", "backward"}});
          }
          x.close();
        }
      }
      x.close();  // measure
    }
    x.close();  // part
  }
  x.close();
  out.musicxml = x.str();
  if (options.merge_parts && partCount > 1) {
    out.musicxml = mergePartsIntoStaves(out.musicxml, partCount, options);
  }

  map.key("measures").beginArray();
  map.endArray();
  map.key("events").beginArray();
  map.endArray();
  map.endObject();
  // Splice the pre-rendered entries (compact objects) into the arrays.
  std::string m = map.str();
  auto splice = [&](const std::string& key, const std::vector<std::string>& items) {
    const std::string marker = "\"" + key + "\": [";
    const auto pos = m.find(marker);
    if (pos == std::string::npos) return;
    const auto close = m.find(']', pos + marker.size());
    std::string body = "\n";
    for (std::size_t i = 0; i < items.size(); ++i) body += "    " + items[i] + (i + 1 < items.size() ? ",\n" : "\n");
    m.replace(pos + marker.size(), close - (pos + marker.size()), items.empty() ? "" : body + "  ");
  };
  splice("measures", measureEntries);
  splice("events", eventEntries);
  out.source_map_json = m;

  // Empty measures of inserted staff lines (blank pages) are music too: a
  // score made only of them is rendered (with its full-measure rests).
  if (out.notes + out.rests + out.measure_rests == 0) out.status = "empty";
  else if (out.omitted.empty() && out.provisional_measures.empty() && out.missing_context.empty()) out.status = "complete";
  else out.status = "partial";

  JsonWriter r(2);
  r.beginObject();
  r.field("format", "navasync.preview_export_report/1");
  r.field("policy", std::string(toString(options.policy)));
  r.field("status", out.status);
  r.field("divisions", divisions);
  r.key("counts").beginObject();
  r.field("pages", static_cast<std::uint64_t>(pages.size()));
  r.field("parts", out.parts).field("staves", staffCount).field("measures_per_part", out.measures);
  r.field("notes", out.notes).field("rests", out.rests).field("measure_rests", out.measure_rests);
  r.field("omitted", static_cast<std::uint64_t>(out.omitted.size()));
  r.field("provisional_measures", static_cast<std::uint64_t>(out.provisional_measures.size()));
  r.endObject();
  r.key("omitted").beginArray();
  for (const auto& o : out.omitted) {
    r.beginObject();
    r.field("id", o.id).field("kind", o.kind).field("page_index", static_cast<std::uint64_t>(o.page_index));
    r.field("staff_index", o.staff_index).field("measure_id", o.measure_id).field("reason", o.reason);
    r.endObject();
  }
  r.endArray();
  for (const auto& [key, list] : {std::pair{"provisional_measures", &out.provisional_measures},
                                  std::pair{"missing_context", &out.missing_context},
                                  std::pair{"warnings", &out.warnings}}) {
    r.key(key).beginArray();
    for (const auto& s : *list) r.value(s);
    r.endArray();
  }
  r.key("layout").beginObject();
  r.field("mode", !options.layout ? "automatic" : (options.layout->fixedBreaks() ? "fixed" : "automatic"));
  r.field("measures_per_system", options.layout ? options.layout->measures_per_system : 0);
  r.field("measure_numbers", !options.layout || options.layout->measure_numbers);
  r.key("manual_breaks").beginArray();
  if (options.layout) {
    for (const auto& b : options.layout->breaks) r.value(b);
  }
  r.endArray();
  r.key("requested_system_starts").beginArray();
  for (int v : out.requested_system_starts) r.value(static_cast<std::int64_t>(v));
  r.endArray();
  r.endObject();
  r.key("limitations").beginArray();
  for (const char* s : {"one part per staff position; staff grouping and instruments are not recognised",
                        "events in graphical order with voice 1: a provisional sequence, not verified onsets",
                        "no voices, ties, slurs, beams, stems directions, tuplet recognition or lyrics",
                        "chords only from noteheads on one firm stem"}) {
    r.value(s);
  }
  r.endArray();
  r.endObject();
  out.report_json = r.str();
  return out;
}

std::string measureLayoutKey(std::size_t page_index, const std::string& measure_id) {
  return "p" + std::to_string(page_index) + ":" + measure_id;
}

Status ScoreLayout::validate() const {
  auto bad = [](const std::string& m) { return makeError(ErrorCode::kInvalidArgument, "layout: " + m); };
  if (measures_per_system < 0 || measures_per_system > kMaxMeasuresPerSystem) {
    return bad("measures per system must be 0 (automatic) or 1.." + std::to_string(kMaxMeasuresPerSystem));
  }
  for (const auto& [key, n] : system_overrides) {
    if (key.empty()) return bad("a system override needs a measure key");
    if (n < 1 || n > kMaxMeasuresPerSystem) {
      return bad("the system at " + key + " must hold 1.." + std::to_string(kMaxMeasuresPerSystem) + " measures");
    }
  }
  for (const auto& b : breaks) {
    if (b.empty()) return bad("a system break needs a measure key");
  }
  return okStatus();
}

std::vector<bool> layoutSystemStarts(const std::vector<std::string>& keys, const ScoreLayout& layout) {
  const std::size_t n = keys.size();
  std::vector<bool> starts(n, false);
  if (n == 0) return starts;
  const std::set<std::string> forced(layout.breaks.begin(), layout.breaks.end());
  auto isForced = [&](std::size_t j) { return !keys[j].empty() && forced.contains(keys[j]); };
  std::size_t i = 0;
  while (i < n) {
    starts[i] = true;
    int count = layout.measures_per_system;
    if (auto it = layout.system_overrides.find(keys[i]); !keys[i].empty() && it != layout.system_overrides.end()) {
      count = it->second;
    }
    std::size_t j = i + 1;
    while (j < n && !isForced(j) && (count <= 0 || static_cast<int>(j - i) < count)) ++j;
    i = j;
  }
  return starts;
}

}  // namespace navasync
