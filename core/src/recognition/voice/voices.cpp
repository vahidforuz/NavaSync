// Step 17: chords, voices and onsets of each staff-measure (see voices.hpp).
#include "navasync/recognition/voice/voices.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <set>
#include <tuple>

#include "navasync/correction/music_edit.hpp"
#include "navasync/recognition/duration/duration.hpp"
#include "navasync/recognition/pitch/pitch.hpp"

namespace navasync {

namespace {

std::optional<int> attrInt(const MusicalSymbol& s, std::string_view key) {
  for (const auto& [k, v] : s.attributes) {
    if (k == key && std::isfinite(v)) return static_cast<int>(std::lround(v));
  }
  return std::nullopt;
}

double overlapRatio(double l1, double r1, double l2, double r2) {
  const double ov = std::min(r1, r2) - std::max(l1, l2);
  const double w = std::min(r1 - l1, r2 - l2);
  return w > 0 ? ov / w : (ov >= 0 ? 1.0 : 0.0);
}

/// Union-find over event indices.
struct Groups {
  std::vector<std::size_t> parent;
  explicit Groups(std::size_t n) : parent(n) { std::iota(parent.begin(), parent.end(), 0); }
  std::size_t find(std::size_t i) {
    while (parent[i] != i) i = parent[i] = parent[parent[i]];
    return i;
  }
  void join(std::size_t a, std::size_t b) { parent[find(a)] = find(b); }
};

struct Work {
  RhythmicEvent e;
  double y = 0;  // mean vertical centre (smaller: higher)
  std::vector<SymbolId> beams;
  bool unresolved = false;
  std::optional<int> manual;
  int note_type = -1;  // NoteType value of the members (stemless chord check)
};

}  // namespace

std::optional<int> manualVoice(const MusicalSymbol& s) {
  const auto v = attrInt(s, kVoiceAttr);
  if (!v || *v < 1) return std::nullopt;
  return v;
}

std::optional<SymbolId> chordKeyOf(const SymbolGraph& graph, const InterpretedNote& n,
                                   const std::map<SymbolId, std::vector<SymbolId>>& heads_of_stem) {
  const MusicalSymbol* s = graph.find(n.notehead);
  if (s) {
    if (const auto g = attrInt(*s, kEventChordAttr); g && *g > 0) {
      return SymbolId{SymbolType::kMusicalEvent, static_cast<std::uint32_t>(*g)};
    }
    if (const auto sep = attrInt(*s, kChordSeparateAttr); sep && *sep != 0) return std::nullopt;
  }
  if (n.duration && n.duration->stem && heads_of_stem.contains(*n.duration->stem)) return n.duration->stem;
  return std::nullopt;
}

std::string voiceStatus(const std::optional<Rational>& end, const std::optional<Rational>& capacity, bool unresolved) {
  if (unresolved || !end) return "unresolved_events";
  if (!capacity) return "unknown_meter";
  if (*end == *capacity) return "complete";
  return *end < *capacity ? "incomplete" : "overfilled";
}

void reconstructVoices(const SymbolGraph& graph, const StaffDetectionResult& staves, const PitchInterpretation& notes,
                       DurationInterpretation& d, const std::map<SymbolId, std::vector<SymbolId>>& heads_of_stem,
                       const VoiceReconstructionConfig& config) {
  using Key = std::pair<std::string, int>;  // measure id, staff
  std::map<Key, std::vector<Work>> byMeasure;
  std::map<std::tuple<std::string, int, SymbolId>, std::size_t> chordIndex;
  std::map<Key, bool> manualChords;

  // --- events ------------------------------------------------------------------------------
  for (const auto& n : notes.notes) {
    if (n.measure_id.empty() || n.staff_index < 0) continue;
    const Key key{n.measure_id, n.staff_index};
    auto& list = byMeasure[key];
    const MusicalSymbol* sym = graph.find(n.notehead);
    const NoteDuration* nd = n.duration ? &*n.duration : nullptr;
    const bool ok = nd && nd->effective && nd->status != DurationStatus::kUnresolved &&
                    nd->status != DurationStatus::kUnsupported;
    const auto ck = chordKeyOf(graph, n, heads_of_stem);
    if (ck) {
      const auto ci = std::make_tuple(n.measure_id, n.staff_index, *ck);
      if (auto it = chordIndex.find(ci); it != chordIndex.end()) {
        Work& w = list[it->second];
        w.e.notes.push_back(n.id);
        w.e.noteheads.push_back(n.notehead);
        w.e.left = std::min<double>(w.e.left, n.bounds.x);
        w.e.right = std::max<double>(w.e.right, n.bounds.x + n.bounds.width);
        w.e.x = std::min(w.e.x, n.center.x);
        w.y += n.center.y;
        if (!ok || !w.e.duration || *w.e.duration != *nd->effective) {
          if (ok && w.e.duration && *w.e.duration != *nd->effective) {
            w.e.warnings.push_back("chord members with different durations (" + w.e.duration->str() + " and " +
                                   nd->effective->str() + ")");
          }
          w.unresolved = true;
        }
        if (sym) {
          if (auto mv = manualVoice(*sym); mv && !w.manual) w.manual = mv;
        }
        for (const auto& b : nd ? nd->beams : std::vector<SymbolId>{}) w.beams.push_back(b);
        continue;
      }
      chordIndex[ci] = list.size();
    }
    Work w;
    w.e.page_index = d.page_index;
    w.e.system_index = n.system_index;
    w.e.staff_index = n.staff_index;
    w.e.measure_id = n.measure_id;
    w.e.notes.push_back(n.id);
    w.e.noteheads.push_back(n.notehead);
    w.e.x = n.center.x;
    w.e.left = n.bounds.x;
    w.e.right = n.bounds.x + n.bounds.width;
    w.y = n.center.y;
    if (ck && ck->type == SymbolType::kMusicalEvent) {
      w.e.chord_source = "manual";
      manualChords[key] = true;
    } else if (ck) {
      w.e.chord_source = "stem";
    }
    if (ok) w.e.duration = nd->effective;
    w.unresolved = !ok;
    if (nd) {
      w.beams = nd->beams;
      if (nd->type) w.note_type = static_cast<int>(*nd->type);
      if (nd->stem) {
        if (const auto* st = graph.find(*nd->stem)) {
          w.e.stem_direction = st->subtype == "up" ? 1 : (st->subtype == "down" ? -1 : 0);
        }
      }
    }
    if (sym) w.manual = manualVoice(*sym);
    // Inserted chords keep the stored chord group but not a stem key.
    w.e.chord_source = ck ? w.e.chord_source : "";
    list.push_back(std::move(w));
  }
  for (const auto& r : d.rests) {
    if (r.measure_id.empty() || r.staff_index < 0) continue;
    Work w;
    w.e.page_index = d.page_index;
    w.e.system_index = r.system_index;
    w.e.staff_index = r.staff_index;
    w.e.measure_id = r.measure_id;
    w.e.rest = r.id;
    w.e.rest_symbol = r.rest;
    w.e.x = r.center.x;
    w.e.left = r.bounds.x;
    w.e.right = r.bounds.x + r.bounds.width;
    w.y = r.center.y;
    const auto& rd = r.duration;
    const bool ok = rd.effective && rd.status != DurationStatus::kUnresolved && rd.status != DurationStatus::kUnsupported;
    if (rd.multi_measure_count && r.meter) {
      w.e.duration = measureCapacity(r.meter->numerator, r.meter->denominator);
      w.unresolved = !w.e.duration;
    } else {
      if (ok) w.e.duration = rd.effective;
      w.unresolved = !ok;
    }
    if (const auto* sym = graph.find(r.rest)) w.manual = manualVoice(*sym);
    byMeasure[{r.measure_id, r.staff_index}].push_back(std::move(w));
  }

  // --- per staff-measure ---------------------------------------------------------------------
  for (auto& [key, list] : byMeasure) {
    for (auto& w : list) {
      if (w.e.notes.size() > 1) w.y /= static_cast<double>(w.e.notes.size());
    }
    // Stemless heads of one duration, vertically aligned: one chord.
    bool alignmentChords = false;
    for (std::size_t i = 0; i < list.size(); ++i) {
      Work& a = list[i];
      if (a.e.isRest() || !a.e.chord_source.empty() || a.e.stem_direction != 0 || a.note_type < 0) continue;
      for (std::size_t j = i + 1; j < list.size();) {
        Work& b = list[j];
        const bool candidate = !b.e.isRest() && b.e.chord_source.empty() && b.e.stem_direction == 0 &&
                               b.note_type == a.note_type && a.manual == b.manual &&
                               overlapRatio(a.e.left, a.e.right, b.e.left, b.e.right) >= config.stemless_chord_overlap;
        if (!candidate) {
          ++j;
          continue;
        }
        const bool sameDuration = a.e.duration && b.e.duration && *a.e.duration == *b.e.duration;
        if (!sameDuration && !(a.unresolved && b.unresolved)) {
          ++j;
          continue;
        }
        const double ny = (a.y * static_cast<double>(a.e.notes.size()) + b.y * static_cast<double>(b.e.notes.size())) /
                          static_cast<double>(a.e.notes.size() + b.e.notes.size());
        a.e.notes.insert(a.e.notes.end(), b.e.notes.begin(), b.e.notes.end());
        a.e.noteheads.insert(a.e.noteheads.end(), b.e.noteheads.begin(), b.e.noteheads.end());
        a.e.left = std::min(a.e.left, b.e.left);
        a.e.right = std::max(a.e.right, b.e.right);
        a.e.x = std::min(a.e.x, b.e.x);
        a.y = ny;
        a.e.chord_source = "alignment";
        a.e.chord_confidence = 0.8;
        alignmentChords = true;
        list.erase(list.begin() + static_cast<std::ptrdiff_t>(j));
      }
    }
    std::stable_sort(list.begin(), list.end(), [](const Work& a, const Work& b) { return a.e.x < b.e.x; });

    auto simultaneous = [&](const Work& a, const Work& b) {
      return overlapRatio(a.e.left, a.e.right, b.e.left, b.e.right) >= config.simultaneous_overlap;
    };
    bool overlap = false, manual = false;
    for (std::size_t i = 0; i < list.size(); ++i) {
      manual = manual || list[i].manual.has_value();
      for (std::size_t j = i + 1; j < list.size(); ++j) overlap = overlap || simultaneous(list[i], list[j]);
    }
    MeasureRhythm* mr = nullptr;
    for (auto& m : d.measures) {
      if (m.measure_id == key.first && m.staff_index == key.second) mr = &m;
    }
    const bool stemsBoth = std::any_of(list.begin(), list.end(), [](const Work& w) { return w.e.stem_direction > 0; }) &&
                           std::any_of(list.begin(), list.end(), [](const Work& w) { return w.e.stem_direction < 0; });
    const bool baselineVoices = mr && mr->status == "not_sequential" && stemsBoth;
    const bool polyphonic = overlap || manual || baselineVoices;

    if (polyphonic) {
      // Evidence per event.
      for (auto& w : list) {
        if (w.e.stem_direction != 0) {
          w.e.voice = w.e.stem_direction > 0 ? 1 : 2;
          w.e.voice_source = "stem";
          w.e.voice_confidence = stemsBoth ? 0.85 : 0.6;
          if (!stemsBoth) w.e.voice_ambiguous = true;
        }
      }
      // Beam groups share one voice (majority of their stems).
      Groups groups(list.size());
      for (std::size_t i = 0; i < list.size(); ++i) {
        for (std::size_t j = i + 1; j < list.size(); ++j) {
          for (const auto& b : list[i].beams) {
            if (std::find(list[j].beams.begin(), list[j].beams.end(), b) != list[j].beams.end()) groups.join(i, j);
          }
        }
      }
      std::map<std::size_t, std::pair<int, int>> votes;  // up, down
      for (std::size_t i = 0; i < list.size(); ++i) {
        if (list[i].e.stem_direction > 0) ++votes[groups.find(i)].first;
        if (list[i].e.stem_direction < 0) ++votes[groups.find(i)].second;
      }
      for (std::size_t i = 0; i < list.size(); ++i) {
        const auto& [up, down] = votes[groups.find(i)];
        if (up + down < 2 || list[i].e.stem_direction == 0) continue;
        const int v = up >= down ? 1 : 2;
        if (v != list[i].e.voice) {
          list[i].e.voice = v;
          list[i].e.voice_source = "beam";
          list[i].e.voice_ambiguous = true;
          list[i].e.voice_confidence = 0.6;
          list[i].e.warnings.push_back("stem direction disagrees with its beam group: voice of the group");
        } else if (up > 0 && down > 0) {
          list[i].e.voice_confidence = std::min(list[i].e.voice_confidence, 0.7);
        }
      }
      // Stemless notes and rests: against simultaneous stemmed events, or by height.
      const Staff* staff = key.second >= 0 && static_cast<std::size_t>(key.second) < staves.staves.size()
                               ? &staves.staves[static_cast<std::size_t>(key.second)]
                               : nullptr;
      const double middle = staff ? (staff->geometry.top + staff->geometry.bottom) / 2.0 : 0.0;
      const double il = staff && staff->geometry.interline > 0 ? staff->geometry.interline : 20.0;
      for (std::size_t i = 0; i < list.size(); ++i) {
        Work& w = list[i];
        if (w.e.stem_direction != 0) continue;
        const Work* partner = nullptr;
        for (std::size_t j = 0; j < list.size(); ++j) {
          if (j != i && list[j].e.stem_direction != 0 && simultaneous(w, list[j])) partner = &list[j];
        }
        if (w.e.isRest()) {
          w.e.voice_source = "rest_position";
          if (w.y < middle - 0.75 * il) {
            w.e.voice = 1;
            w.e.voice_confidence = 0.7;
          } else if (w.y > middle + 0.75 * il) {
            w.e.voice = 2;
            w.e.voice_confidence = 0.7;
          } else if (partner) {
            w.e.voice = partner->e.voice == 1 ? 2 : 1;
            w.e.voice_confidence = 0.5;
            w.e.voice_ambiguous = true;
          } else {
            w.e.voice = 1;
            w.e.voice_confidence = 0.5;
            w.e.voice_ambiguous = true;
          }
        } else if (partner) {
          w.e.voice = w.y < partner->y ? 1 : 2;
          w.e.voice_source = "pitch";
          w.e.voice_confidence = 0.6;
          w.e.voice_ambiguous = true;
        } else {
          w.e.voice = 1;
          w.e.voice_source = "pitch";
          w.e.voice_confidence = 0.5;
          w.e.voice_ambiguous = true;
        }
      }
      // Manual voices win.
      for (auto& w : list) {
        if (w.manual) {
          w.e.voice = *w.manual;
          w.e.voice_source = "manual";
          w.e.voice_confidence = 1.0;
          w.e.voice_ambiguous = false;
        }
      }
      // Simultaneous events in one voice: the later-listed (lower in voice 1,
      // higher in voice 2) moves to a further voice (3, 4, ...).
      for (bool moved = true; moved;) {
        moved = false;
        for (std::size_t i = 0; i < list.size() && !moved; ++i) {
          for (std::size_t j = i + 1; j < list.size() && !moved; ++j) {
            Work& a = list[i];
            Work& b = list[j];
            if (a.e.voice != b.e.voice || !simultaneous(a, b)) continue;
            Work* m = nullptr;
            if (a.manual && !b.manual) m = &b;
            else if (b.manual && !a.manual) m = &a;
            else if (a.manual && b.manual) continue;  // the user's choice is kept (reported below)
            else m = (a.e.voice % 2 == 1) == (a.y < b.y) ? &b : &a;
            int v = m->e.voice + 2;
            std::set<int> used;
            for (const auto& o : list) used.insert(o.e.voice);
            while (used.contains(v) && v < kMaxVoiceNumber) {
              bool clash = false;
              for (const auto& o : list) clash = clash || (o.e.voice == v && &o != m && simultaneous(o, *m));
              if (!clash) break;
              ++v;
            }
            m->e.voice = v;
            m->e.voice_source = "overlap";
            m->e.voice_confidence = std::min(m->e.voice_confidence, 0.5);
            m->e.voice_ambiguous = true;
            moved = true;
          }
        }
      }
    }

    // --- onsets per voice ----------------------------------------------------------------------
    std::set<int> voiceNumbers;
    for (const auto& w : list) voiceNumbers.insert(w.e.voice);
    for (int v : voiceNumbers) {
      std::optional<Rational> pos = Rational::integer(0);
      bool first = true;
      for (auto& w : list) {
        if (w.e.voice != v) continue;
        if (first && polyphonic) {
          // Aligned with a simultaneous event of an earlier voice?
          for (const auto& o : list) {
            if (o.e.voice < v && o.e.onset && simultaneous(w, o)) {
              pos = o.e.onset;
              break;
            }
          }
        }
        first = false;
        w.e.onset = pos;
        if (polyphonic && pos) {
          for (const auto& o : list) {
            if (o.e.voice < v && o.e.onset && simultaneous(w, o) && *o.e.onset != *pos) {
              w.e.warnings.push_back("not aligned with voice " + std::to_string(o.e.voice) + " (onset " + pos->str() +
                                     " vs " + o.e.onset->str() + ")");
              w.e.voice_confidence = std::min(w.e.voice_confidence, 0.5);
              w.e.voice_ambiguous = true;
              break;
            }
          }
        }
        if (pos && w.e.duration) pos = pos->plus(*w.e.duration);
        else pos.reset();
      }
    }
    for (auto& w : list) {
      if (w.e.notes.size() > 1) {
        // Lowest pitch first (larger y is lower).
        std::vector<std::size_t> order(w.e.notes.size());
        std::iota(order.begin(), order.end(), 0);
        std::vector<double> ys;
        for (const auto& id : w.e.notes) {
          const InterpretedNote* n = notes.find(std::string_view(id));
          ys.push_back(n ? (n->midi ? -static_cast<double>(*n->midi) * 1000.0 : n->center.y) : 0.0);
        }
        std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return ys[a] > ys[b]; });
        std::vector<std::string> ns;
        std::vector<SymbolId> hs;
        for (auto k : order) {
          ns.push_back(w.e.notes[k]);
          hs.push_back(w.e.noteheads[k]);
        }
        w.e.notes = std::move(ns);
        w.e.noteheads = std::move(hs);
      }
      w.e.id = "ev_" + (w.e.rest ? *w.e.rest : w.e.notes.front());
      if (w.e.notes.size() < 2) w.e.chord_source.clear();
    }

    // --- rhythm per voice ----------------------------------------------------------------------
    if (mr && (polyphonic || alignmentChords || manualChords[key])) {
      std::map<int, VoiceRhythm> vr;
      std::map<int, bool> unresolved;
      for (const auto& w : list) {
        auto& r = vr[w.e.voice];
        r.voice = w.e.voice;
        ++r.events;
        unresolved[w.e.voice] = unresolved[w.e.voice] || w.unresolved;
        if (w.e.onset && w.e.duration) {
          const auto end = w.e.onset->plus(*w.e.duration);
          if (end && (!r.end || *r.end < *end)) r.end = end;
        }
      }
      mr->voices.clear();
      mr->events = static_cast<int>(list.size());
      bool anyUnresolved = false, allComplete = true, anyOver = false;
      std::optional<Rational> latest;
      for (auto& [v, r] : vr) {
        if (unresolved[v]) r.end.reset();
        r.status = voiceStatus(r.end, mr->capacity, unresolved[v]);
        anyUnresolved = anyUnresolved || r.status == "unresolved_events";
        allComplete = allComplete && r.status == "complete";
        anyOver = anyOver || r.status == "overfilled";
        if (r.end && (!latest || *latest < *r.end)) latest = r.end;
        mr->voices.push_back(r);
      }
      mr->warnings.erase(std::remove_if(mr->warnings.begin(), mr->warnings.end(),
                                        [](const std::string& w) {
                                          return w.find("voice reconstruction") != std::string::npos ||
                                                 w.find("chords without a shared stem") != std::string::npos ||
                                                 w.find("potentially") == 0;
                                        }),
                         mr->warnings.end());
      mr->unresolved = 0;
      for (const auto& w : list) mr->unresolved += w.unresolved ? 1 : 0;
      if (list.empty()) {
        mr->status = "empty";
      } else if (anyUnresolved) {
        mr->status = "unresolved_events";
        mr->total.reset();
      } else if (!mr->capacity) {
        mr->status = "unknown_meter";
        mr->total = latest;
      } else {
        mr->total = latest;
        mr->status = allComplete ? "complete" : (anyOver ? "overfilled" : "incomplete");
        for (const auto& r : mr->voices) {
          if (r.status == "complete" || !r.end) continue;
          mr->warnings.push_back("voice " + std::to_string(r.voice) + " " +
                                 (r.status == "incomplete" ? "potentially incomplete: " : "potentially overfilled: ") +
                                 r.end->str() + " of " + mr->capacity->str() + " quarters" +
                                 (r.status == "incomplete" && mr->possible_pickup ? " (possible pickup measure)" : ""));
        }
      }
      if (vr.size() > 1) {
        mr->warnings.push_back(std::to_string(vr.size()) + " voices, each checked on its own");
      }
      for (const auto& w : list) {
        if (w.e.voice_ambiguous) {
          mr->warnings.push_back("uncertain voice assignment (" + w.e.id + "); correct it by hand if needed");
          break;
        }
      }
    } else if (mr) {
      VoiceRhythm r;
      r.voice = 1;
      r.events = static_cast<int>(list.size());
      r.end = mr->total;
      r.status = mr->status;
      mr->voices = {r};
    }
    for (auto& w : list) d.events.push_back(std::move(w.e));
  }
  std::stable_sort(d.events.begin(), d.events.end(), [](const RhythmicEvent& a, const RhythmicEvent& b) {
    if (a.staff_index != b.staff_index) return a.staff_index < b.staff_index;
    if (a.measure_id != b.measure_id) return a.x < b.x;
    if (a.voice != b.voice) return a.voice < b.voice;
    if (a.onset && b.onset && *a.onset != *b.onset) return *a.onset < *b.onset;
    return a.x < b.x;
  });
}

const RhythmicEvent* DurationInterpretation::eventOf(std::string_view member_id) const {
  for (const auto& e : events) {
    if (e.rest && *e.rest == member_id) return &e;
    for (const auto& n : e.notes) {
      if (n == member_id) return &e;
    }
  }
  return nullptr;
}

const RhythmicEvent* DurationInterpretation::eventOfSymbol(const SymbolId& id) const {
  for (const auto& e : events) {
    if (e.rest_symbol && *e.rest_symbol == id) return &e;
    for (const auto& h : e.noteheads) {
      if (h == id) return &e;
    }
  }
  return nullptr;
}

}  // namespace navasync
