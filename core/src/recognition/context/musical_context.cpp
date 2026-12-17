#include "navasync/recognition/context/musical_context.hpp"

#include <deque>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <type_traits>
#include <utility>

#include "navasync/correction/inserted_systems.hpp"

namespace navasync {

std::string_view toString(ContextStatus s) noexcept {
  switch (s) {
    case ContextStatus::kResolved: return "resolved";
    case ContextStatus::kInherited: return "inherited";
    case ContextStatus::kPartial: return "partially_resolved";
    case ContextStatus::kUnknown: return "unknown";
    case ContextStatus::kAmbiguous: return "ambiguous";
    case ContextStatus::kConflicting: return "conflicting";
  }
  return "unknown";
}

const MusicalContext* MusicalContextResolutionResult::contextAt(std::size_t page, int staff,
                                                                 std::string_view measure, double x) const {
  const auto it = index_.find({page, staff, std::string(measure)});
  if (it == index_.end() || it->second.empty()) return nullptr;
  const auto& ids = it->second;
  auto upper = std::upper_bound(ids.begin(), ids.end(), x,
                                [&](double pos, std::size_t i) { return pos < contexts[i].x; });
  return upper == ids.begin() ? nullptr : &contexts[*std::prev(upper)];
}

void MusicalContextResolutionResult::rebuildIndex() {
  index_.clear();
  for (std::size_t i = 0; i < contexts.size(); ++i) {
    const auto& c = contexts[i];
    index_[{c.page_index, c.staff_index, c.measure_id}].push_back(i);
  }
  for (auto& [key, ids] : index_) {
    std::stable_sort(ids.begin(), ids.end(), [&](std::size_t a, std::size_t b) {
      return contexts[a].x < contexts[b].x;
    });
  }
}

namespace {

template <typename T> struct Evidence {
  std::optional<T> value;
  std::string source, provenance;
  bool uncertain = false;
  bool conflicting = false;
};
struct StaffState {
  Evidence<std::string> clef;
  Evidence<int> key;
  Evidence<Meter> time;
  std::optional<TimeSignatureDisplay> display;
  std::optional<Evidence<int>> pending_key;
  std::optional<Evidence<Meter>> pending_time;
  std::optional<TimeSignatureDisplay> pending_display;
};
struct Event {
  enum Kind { kClef, kKey, kTime } kind;
  double x = 0.0, graphical_x = 0.0;
  std::string id, role;
  const MusicalSymbol* clef = nullptr;
  const KeySignature* key = nullptr;
  const TimeSignature* time = nullptr;
};

std::string qualified(std::size_t page, std::string_view id) {
  return "P" + std::to_string(page + 1) + ":" + std::string(id);
}

ContextStatus statusOf(const MusicalContext& c, bool inherited, bool uncertain) {
  if (!c.conflicts.empty()) return ContextStatus::kConflicting;
  if (uncertain) return ContextStatus::kAmbiguous;
  const int known = static_cast<int>(c.clef.has_value()) + static_cast<int>(c.fifths.has_value()) +
                    static_cast<int>(c.meter.has_value());
  if (known == 0) return ContextStatus::kUnknown;
  if (known < 3) return ContextStatus::kPartial;
  return inherited ? ContextStatus::kInherited : ContextStatus::kResolved;
}

void fill(MusicalContext& c, const StaffState& state, bool inherited) {
  c.clef = state.clef.value;
  c.fifths = state.key.value;
  c.meter = state.time.value;
  c.display = state.display;
  c.clef_source = state.clef.source;
  c.key_source = state.key.source;
  c.time_source = state.time.source;
  c.clef_provenance = state.clef.provenance;
  c.key_provenance = state.key.provenance;
  c.time_provenance = state.time.provenance;
  if (state.clef.conflicting || state.key.conflicting || state.time.conflicting) {
    c.conflicts.push_back("contradictory occurrences on this staff");
  }
  c.status = statusOf(c, inherited, state.clef.uncertain || state.key.uncertain || state.time.uncertain);
}

bool validKey(const KeySignature& k, const SymbolGraph& graph) {
  for (const auto& id : k.members) if (!graph.find(id)) return false;
  for (const auto& id : k.cancellations) if (!graph.find(id)) return false;
  return true;
}

bool isHeader(double x, const Staff& staff, bool first_measure) {
  return first_measure && x <= staff.geometry.left + 6.0 * staff.geometry.interline;
}

}  // namespace

Result<MusicalContextResolutionResult> MusicalContextResolver::resolve(
    const std::vector<MusicalContextPage>& input) const {
  MusicalContextResolutionResult out;
  std::vector<MusicalContextPage> pages = input;
  for (const auto& p : pages) {
    if (!p.staves || !p.measures || !p.recognition)
      return makeError(ErrorCode::kInvalidArgument, "context: null page input");
    if (p.measures->page_index != p.recognition->page_index)
      return makeError(ErrorCode::kInvalidArgument, "context: page indexes disagree");
  }
  std::stable_sort(pages.begin(), pages.end(), [](const auto& a, const auto& b) {
    return a.measures->page_index < b.measures->page_index;
  });
  for (std::size_t i = 1; i < pages.size(); ++i) {
    if (pages[i - 1].measures->page_index == pages[i].measures->page_index)
      return makeError(ErrorCode::kInvalidArgument, "context: duplicate page");
  }

  std::map<int, StaffState> carry;  // established staff slot, across systems/pages
  int previous_count = -1;
  bool previous_grouped = false;
  // Step 16.9: the context before a run of inserted systems. A detected
  // system after the run continues from it, so that a clef, key or time
  // chosen for an inserted staff line never changes the existing music.
  struct Saved {
    std::map<int, StaffState> carry;
    int count = -1;
    bool grouped = false;
  };
  std::optional<Saved> before_inserted;
  // Header occurrences of inserted systems (addresses stay valid).
  std::deque<MusicalSymbol> inserted_clefs;
  std::deque<KeySignature> inserted_keys;
  std::deque<TimeSignature> inserted_times;
  for (const auto& page : pages) {
    const auto& staves = page.staves->staves;
    const auto& measures = *page.measures;
    const auto& recognition = *page.recognition;
    const auto& graph = recognition.graph;
    for (const auto& k : recognition.key_signatures.signatures) {
      if (k.staff_index < 0 || static_cast<std::size_t>(k.staff_index) >= staves.size())
        out.warnings.push_back("key " + k.id + ": invalid staff reference");
    }
    for (const auto& t : recognition.time_signatures.signatures) {
      if (t.staff_index < 0 || static_cast<std::size_t>(t.staff_index) >= staves.size())
        out.warnings.push_back("time " + t.id + ": invalid staff reference");
    }
    TimeSignatureResult times = recognition.time_signatures;
    associateTimeSignatures(times, measures);
    // An implicit zero (no accidental found after the clef) is weak evidence
    // on its own: a missed accidental gives the same result. It becomes an
    // uncertain zero only when nothing on the page contradicts it: no
    // written key signature with accidentals, and no unknown one.
    bool page_without_key_accidentals = true;
    for (const auto& k : recognition.key_signatures.signatures) {
      if (!k.implicit && (!k.fifths || *k.fifths != 0 || !k.members.empty())) page_without_key_accidentals = false;
    }
    for (const auto& system : measures.systems) {
      std::vector<int> staff_list = system.staves;
      std::sort(staff_list.begin(), staff_list.end(), [&](int a, int b) {
        if (a < 0 || b < 0 || static_cast<std::size_t>(a) >= staves.size() ||
            static_cast<std::size_t>(b) >= staves.size()) return a < b;
        return staves[static_cast<std::size_t>(a)].bounds.y < staves[static_cast<std::size_t>(b)].bounds.y;
      });
      const bool grouped = !system.grouping_uncertain;
      std::optional<InsertedSystem> inserted;
      if (!staff_list.empty() && staff_list.front() >= 0 &&
          static_cast<std::size_t>(staff_list.front()) < staves.size()) {
        const std::string& sid = staves[static_cast<std::size_t>(staff_list.front())].inserted_system;
        if (!sid.empty()) {
          const auto id = SymbolId::parse(sid);
          const MusicalSymbol* sym = id ? graph.find(*id) : nullptr;
          inserted = sym ? readInsertedSystem(*sym) : std::nullopt;
          if (!inserted) inserted = InsertedSystem{};  // inherits everything
        }
      }
      if (inserted && !before_inserted) {
        before_inserted = Saved{carry, previous_count, previous_grouped};
      } else if (!inserted && before_inserted) {
        carry = std::move(before_inserted->carry);
        previous_count = before_inserted->count;
        previous_grouped = before_inserted->grouped;
        before_inserted.reset();
      }
      if (previous_count != static_cast<int>(staff_list.size()) || !previous_grouped || !grouped) {
        if (previous_count >= 0 && !carry.empty())
          out.warnings.push_back("staff grouping changed or is uncertain: context carry requires explicit evidence");
        carry.clear();
      }
      previous_count = static_cast<int>(staff_list.size());
      previous_grouped = grouped;
      std::map<int, int> slot;
      for (std::size_t j = 0; j < staff_list.size(); ++j) slot[staff_list[j]] = static_cast<int>(j);
      if (staff_list.empty()) continue;

      for (std::size_t mi : system.measures) {
        if (mi >= measures.measures.size()) {
          out.warnings.push_back("dangling measure index in system");
          continue;
        }
        const Measure& measure = measures.measures[mi];
        std::vector<std::size_t> start_contexts;
        std::vector<std::size_t> end_contexts;
        for (int staff_index : measure.staves) {
          if (!slot.count(staff_index) || staff_index < 0 || static_cast<std::size_t>(staff_index) >= staves.size()) {
            out.warnings.push_back(measure.id + ": invalid staff reference");
            continue;
          }
          const Staff& staff = staves[static_cast<std::size_t>(staff_index)];
          StaffState& state = carry[slot[staff_index]];
          const bool had_context = state.clef.value || state.key.value || state.time.value;
          const bool first = !system.measures.empty() && system.measures.front() == mi;
          const double left = measure.left.left;
          const double right = measure.right.right;
          std::vector<Event> events;
          for (const auto* c : graph.ofType(SymbolType::kClef)) {
            if (c->staff_index != staff_index || c->bounds.x < left - 1 || c->bounds.x >= right) continue;
            const double x = isHeader(c->bounds.x, staff, first) ? left : c->bounds.x + c->bounds.width;
            events.push_back({Event::kClef, x, static_cast<double>(c->bounds.x), qualified(measures.page_index, c->id.str()),
                              "", c, nullptr, nullptr});
          }
          for (const auto& k : recognition.key_signatures.signatures) {
            // A corrected effective position replaces the graphical one.
            const double kx = k.effective_x.value_or(k.x_left);
            if (k.staff_index != staff_index || kx < left - 1 || kx >= right) continue;
            const double x = k.effective_x ? *k.effective_x : isHeader(k.x_left, staff, first) ? left : k.x_right;
            events.push_back({Event::kKey, x, k.x_left, qualified(measures.page_index, k.id),
                              std::string(toString(k.role)), nullptr, &k, nullptr});
          }
          for (const auto& t : times.signatures) {
            const double tx = t.effective_x.value_or(static_cast<double>(t.bounds.x));
            if (t.staff_index != staff_index || tx < left - 1 || tx >= right) continue;
            const double x = t.effective_x ? *t.effective_x
                             : isHeader(t.bounds.x, staff, first) ? left : t.bounds.x + t.bounds.width;
            events.push_back({Event::kTime, x, static_cast<double>(t.bounds.x), qualified(measures.page_index, t.id),
                              std::string(toString(t.role)), nullptr, nullptr, &t});
          }
          // Inserted system: its chosen clef, key and time (absent values
          // are inherited) open its first measure.
          if (inserted && first) {
            const int k = slot[staff_index];
            const std::string base = inserted->id.valid() ? inserted->id.str() : "inserted";
            if (k >= 0 && static_cast<std::size_t>(k) < inserted->clefs.size() && inserted->clefs[k]) {
              MusicalSymbol c;
              c.id = inserted->id;
              c.type = SymbolType::kClef;
              c.subtype = *inserted->clefs[k];
              c.staff_index = staff_index;
              c.origin = SymbolOrigin::kManual;
              c.status = RecognitionStatus::kRecognized;
              inserted_clefs.push_back(std::move(c));
              events.push_back({Event::kClef, left, left, qualified(measures.page_index, base + ":clef"), "",
                                &inserted_clefs.back(), nullptr, nullptr});
            }
            if (inserted->fifths) {
              KeySignature key;
              key.id = base + ":key";
              key.staff_index = staff_index;
              key.system_index = measure.system_index;
              key.x_left = key.x_right = left;
              key.fifths = inserted->fifths;
              key.status = KeySignatureStatus::kRecognized;
              key.role = KeySignatureRole::kInitial;
              key.anchor = "staff_start";
              key.provenance = "manual";
              key.correction_id = base;
              inserted_keys.push_back(std::move(key));
              events.push_back({Event::kKey, left, left, qualified(measures.page_index, base + ":key"), "initial",
                                nullptr, &inserted_keys.back(), nullptr});
            }
            if (inserted->meter) {
              TimeSignature t;
              t.id = base + ":time";
              t.staff_index = staff_index;
              t.system_index = measure.system_index;
              t.bounds = BoundingBox(static_cast<int>(left), 0, 0, 0);
              t.display = inserted->display;
              t.meter = inserted->meter;
              t.status = TimeSignatureStatus::kRecognized;
              t.role = TimeSignatureRole::kInitial;
              t.measure_id = measure.id;
              t.measure_index = measure.logical_index;
              t.provenance = "manual";
              t.correction_id = base;
              inserted_times.push_back(std::move(t));
              events.push_back({Event::kTime, left, left, qualified(measures.page_index, base + ":time"), "initial",
                                nullptr, nullptr, &inserted_times.back()});
            }
          }
          std::stable_sort(events.begin(), events.end(), [](const Event& a, const Event& b) {
            return a.x == b.x ? a.kind < b.kind : a.x < b.x;
          });

          // A courtesy takes effect at the following system only if no
          // explicit, contradictory signature is present in its header.
          bool courtesy_key_conflict = false, courtesy_time_conflict = false;
          bool courtesy_applied = false;
          if (first) {
            auto header = [&](Event::Kind kind) -> const Event* {
              for (const auto& e : events) if (e.kind == kind && e.x == left) return &e;
              return nullptr;
            };
            if (state.pending_key) {
              const Event* explicit_key = header(Event::kKey);
              if (!explicit_key) { state.key = *state.pending_key; courtesy_applied = true; }
              else if (state.pending_key->value != explicit_key->key->fifths) {
                courtesy_key_conflict = true;
                out.warnings.push_back(measure.id + ": courtesy key conflicts with explicit signature");
              }
              state.pending_key.reset();
            }
            if (state.pending_time) {
              const Event* explicit_time = header(Event::kTime);
              if (!explicit_time) { state.time = *state.pending_time; state.display = state.pending_display; courtesy_applied = true; }
              else if (state.pending_time->value != explicit_time->time->meter) {
                courtesy_time_conflict = true;
                out.warnings.push_back(measure.id + ": courtesy time conflicts with explicit signature");
              }
              state.pending_time.reset();
              state.pending_display.reset();
            }
          }

          const std::size_t first_change = out.changes.size();
          auto emit = [&](double x, bool inherited, std::string_view source) -> std::size_t {
            MusicalContext c;
            c.page_index = measures.page_index;
            c.system_index = measure.system_index;
            c.staff_index = staff_index;
            c.measure_id = measure.id;
            c.logical_measure_index = measure.logical_index;
            c.x = x;
            c.id = "CTX_P" + std::to_string(c.page_index + 1) + "_" + measure.id + "_S" +
                   std::to_string(staff_index + 1) + "_" + std::string(source);
            fill(c, state, inherited);
            out.contexts.push_back(std::move(c));
            return out.contexts.size() - 1;
          };
          // Apply header events before the measure-start snapshot.
          auto apply = [&](const Event& e) {
            MusicalContextChange change;
            change.kind = e.kind == Event::kClef ? "clef" : (e.kind == Event::kKey ? "key" : "time");
            change.occurrence_id = e.id;
            change.role = e.role;
            change.graphical_x = e.graphical_x;
            change.effective_x = e.x;
            if (e.kind == Event::kClef) {
              const auto& symbol = *e.clef;
              change.role = state.clef.value ? (state.clef.value == symbol.subtype ? "repeated" : "change") : "initial";
              if (symbol.status != RecognitionStatus::kRecognized || !keyClefOf(symbol.subtype)) {
                state.clef = {std::nullopt, e.id, std::string(toString(symbol.origin)), true, false};
                change.applied = true;
                change.warnings.push_back("unresolved or unsupported clef");
              } else if (change.role != "repeated") {
                state.clef = {symbol.subtype, e.id, std::string(toString(symbol.origin)), false, false};
                change.applied = true;
              }
            } else if (e.kind == Event::kKey) {
              const auto& k = *e.key;
              if (!validKey(k, graph)) {
                state.key.conflicting = true;
                change.applied = true;
                change.warnings.push_back("dangling key-signature accidental reference");
              } else if (k.implicit) {
                // An unwritten zero is not a confirmed C-major signature. It
                // may fill an unknown key, as an uncertain zero, when the
                // clef was read and the page has no key accidentals at all;
                // it never replaces an established key.
                const bool clef_read = !k.clef.empty() && k.clef != "unknown";
                if (!state.key.value && !state.key.conflicting && clef_read && page_without_key_accidentals) {
                  state.key = {0, e.id, "automatic", true, false};
                  change.applied = true;
                  change.warnings.push_back("implicit zero accidentals: no key-signature accidental on the page (uncertain)");
                } else {
                  change.warnings.push_back("implicit zero accidentals are unconfirmed");
                }
              } else {
                Evidence<int> next{k.status == KeySignatureStatus::kRecognized ? k.fifths : std::nullopt,
                                   e.id, k.provenance != "automatic" ? k.provenance : k.user_confirmed ? "verified" : "automatic",
                                   k.status == KeySignatureStatus::kAmbiguous, false};
                if (e.role == "courtesy") state.pending_key = next;
                else if (state.key.value != next.value || state.key.uncertain != next.uncertain ||
                         state.key.conflicting || (!next.value && state.key.source != e.id)) {
                  state.key = next;
                  change.applied = true;
                }
                if (k.status != KeySignatureStatus::kRecognized) change.warnings.push_back("unresolved key signature");
              }
            } else {
              const auto& t = *e.time;
              Evidence<Meter> next{t.status == TimeSignatureStatus::kRecognized ? t.meter : std::nullopt,
                                   e.id, t.provenance, t.status == TimeSignatureStatus::kAmbiguous, false};
              if (!t.measure_id.empty() && t.measure_id != measure.id)
                change.warnings.push_back("time-signature measure association differs from position");
              if (e.role == "courtesy") { state.pending_time = next; state.pending_display = t.display; }
              else if (state.time.value != next.value || state.time.uncertain != next.uncertain ||
                       state.time.conflicting || (!next.value && state.time.source != e.id)) {
                state.time = next;
                state.display = t.display;
                change.applied = true;
              }
              if (t.status != TimeSignatureStatus::kRecognized) change.warnings.push_back("unresolved time signature");
            }
            out.changes.push_back(std::move(change));
          };
          std::size_t pos = 0;
          while (pos < events.size() && events[pos].x <= left) apply(events[pos++]);
          if (courtesy_key_conflict) state.key.conflicting = true;
          if (courtesy_time_conflict) state.time.conflicting = true;
          bool header_applied = courtesy_applied || courtesy_key_conflict || courtesy_time_conflict;
          for (std::size_t ci = first_change; ci < out.changes.size(); ++ci) header_applied |= out.changes[ci].applied;
          const std::size_t start_index = emit(left, had_context && !header_applied, "start");
          start_contexts.push_back(start_index);
          for (; pos < events.size(); ++pos) {
            apply(events[pos]);
            if (out.changes.back().applied) {
              const std::size_t ci = emit(events[pos].x, false, events[pos].id);
              out.changes.back().context_id = out.contexts[ci].id;
            } else {
              out.changes.back().context_id = out.contexts.back().id;
            }
          }
          for (std::size_t ci = first_change; ci < out.changes.size(); ++ci) {
            auto& ch = out.changes[ci];
            if (ch.context_id.empty() && ch.effective_x == left) ch.context_id = out.contexts[start_index].id;
          }
          end_contexts.push_back(out.contexts.size() - 1);
        }
        // Only an established logical measure supplies cross-staff evidence.
        if (grouped && start_contexts.size() > 1) {
          auto reconcile = [&](auto member, const char* name) {
            using V = std::decay_t<decltype(out.contexts[start_contexts[0]].*member)>;
            std::optional<V> known;
            const MusicalContext* provider = nullptr;
            bool conflict = false;
            for (std::size_t i : start_contexts) {
              const V& v = out.contexts[i].*member;
              if (!v) continue;
              if (known && *known != v) conflict = true;
              known = v;
              provider = &out.contexts[i];
            }
            if (conflict) {
              for (std::size_t i : start_contexts) {
                out.contexts[i].conflicts.push_back(std::string(name) + " differs between grouped staves");
                out.contexts[i].status = ContextStatus::kConflicting;
              }
              out.warnings.push_back(measure.id + ": conflicting " + name + " across grouped staves");
            } else if (known) {
              for (std::size_t i : start_contexts) {
                MusicalContext& c = out.contexts[i];
                if (c.*member) continue;
                if constexpr (std::is_same_v<V, std::optional<int>>) {
                  if (!c.key_source.empty()) continue;  // an explicit unknown stays unknown
                } else if constexpr (std::is_same_v<V, std::optional<Meter>>) {
                  if (!c.time_source.empty()) continue;
                }
                c.*member = *known;
                c.warnings.push_back(std::string(name) + " inferred from grouped staff");
                c.status = ContextStatus::kPartial;
                const int sl = slot[c.staff_index];
                if constexpr (std::is_same_v<V, std::optional<int>>) {
                  c.key_source = provider->key_source;
                  c.key_provenance = "grouped_staff";
                  carry[sl].key = {*known, provider->key_source, "grouped_staff", false, false};
                } else if constexpr (std::is_same_v<V, std::optional<Meter>>) {
                  c.time_source = provider->time_source;
                  c.time_provenance = "grouped_staff";
                  c.display = provider->display;
                  carry[sl].time = {*known, provider->time_source, "grouped_staff", false, false};
                  carry[sl].display = provider->display;
                }
              }
            }
          };
          reconcile(&MusicalContext::fifths, "key signature");
          reconcile(&MusicalContext::meter, "time signature");
          if (end_contexts == start_contexts) continue;
          for (const char* kind : {"key", "time"}) {
            bool different = false;
            for (std::size_t i = 1; i < end_contexts.size(); ++i) {
              const auto& a = out.contexts[end_contexts[0]];
              const auto& b = out.contexts[end_contexts[i]];
              if (std::string_view(kind) == "key") different |= a.fifths && b.fifths && a.fifths != b.fifths;
              else different |= a.meter && b.meter && a.meter != b.meter;
            }
            if (different) {
              for (std::size_t i : end_contexts) {
                out.contexts[i].conflicts.push_back(std::string(kind) + " differs between grouped staves");
                out.contexts[i].status = ContextStatus::kConflicting;
              }
              out.warnings.push_back(measure.id + ": conflicting " + kind + " across grouped staves");
            }
          }
        }
      }
    }
  }
  out.rebuildIndex();
  return out;
}

}  // namespace navasync
