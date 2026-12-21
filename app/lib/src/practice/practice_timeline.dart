// Step 24.1: the expected-note timeline of Performance Evaluation, derived
// from the Follow Score timeline (the same measures, positions and quarter
// notes as the metronome's follow plan and the score cursor). Nothing is
// inferred that the recognition does not provide: unknown pitches, chords,
// estimated timing and other unreliable information exclude events (never
// penalise them), and they are reported.

import '../metronome/score_timeline.dart';
import 'practice_models.dart';

/// One expected note or rest of the evaluated staff and voice.
class ExpectedNote {
  const ExpectedNote({
    required this.key,
    required this.measure,
    required this.measureIndex,
    required this.rest,
    required this.writtenMidi,
    required this.midi,
    required this.onsetQuarters,
    required this.durationQuarters,
    required this.evaluable,
    required this.exclusion,
    required this.tieOrRepeatAmbiguous,
    required this.durationEstimated,
    required this.event,
  });

  /// Score symbol ("sourcePage|id"): the same key as the cursor and overlays.
  final String key;
  final int measure, measureIndex;
  final bool rest;

  /// Written pitch (engine) and sounding pitch (after transposition); -1 unknown.
  final int writtenMidi, midi;
  final double onsetQuarters, durationQuarters;
  final bool evaluable;
  final String exclusion;

  /// Followed by the same pitch: a tie or a repeated note (the recognition
  /// does not distinguish them), so the split between them is uncertain.
  final bool tieOrRepeatAmbiguous;
  final bool durationEstimated;
  final FollowEvent event;

  String get name => rest ? 'Rest' : midiName(midi);

  Map<String, dynamic> toJson() => {
    'key': key,
    'measure': measure,
    'rest': rest,
    'name': name,
    'midi': midi,
    'written_midi': writtenMidi,
    'onset_quarters': onsetQuarters,
    'duration_quarters': durationQuarters,
    'evaluable': evaluable,
    if (exclusion.isNotEmpty) 'exclusion': exclusion,
    if (tieOrRepeatAmbiguous) 'tie_or_repeat_ambiguous': true,
    if (durationEstimated) 'duration_estimated': true,
  };
}

class PracticeMeasure {
  const PracticeMeasure({
    required this.number,
    required this.startQuarters,
    required this.lengthQuarters,
    required this.msPerQuarter,
    required this.beatQuarters,
    required this.renderedPage,
    required this.reliable,
    this.system = 1,
  });
  final int number;
  final double startQuarters, lengthQuarters, msPerQuarter, beatQuarters;
  final int renderedPage;

  /// Musical system (line of music), counted from 1 through the score, from
  /// the rendered layout (diagnostics and transitions; not used for timing).
  final int system;

  /// Recognised timing (Strict mode evaluates only these measures).
  final bool reliable;
  double get endQuarters => startQuarters + lengthQuarters;
}

class PracticeTimeline {
  const PracticeTimeline({
    required this.notes,
    required this.measures,
    required this.staff,
    required this.voice,
    required this.warnings,
    required this.errors,
    required this.startQuarters,
    required this.endQuarters,
  });

  static const empty = PracticeTimeline(
    notes: [],
    measures: [],
    staff: -1,
    voice: -1,
    warnings: [],
    errors: ['No score'],
    startQuarters: 0,
    endQuarters: 0,
  );

  final List<ExpectedNote> notes;
  final List<PracticeMeasure> measures;

  /// The evaluated staff (0-based, within each system: see [systemStaffOf])
  /// and voice (1-based).
  final int staff, voice;
  final List<String> warnings;

  /// Problems that prevent an evaluation.
  final List<String> errors;
  final double startQuarters, endQuarters;

  bool get valid => errors.isEmpty;
  int get noteCount => notes.where((n) => !n.rest).length;
  int get evaluableCount => notes.where((n) => !n.rest && n.evaluable).length;
  int get excludedCount => noteCount - evaluableCount;

  /// Exclusion reasons and how many notes each one excluded.
  Map<String, int> get exclusions {
    final out = <String, int>{};
    for (final n in notes) {
      if (!n.rest && !n.evaluable) out[n.exclusion] = (out[n.exclusion] ?? 0) + 1;
    }
    return out;
  }
}

/// Measure ranges and the staff/voice choice of a session.
class PracticeScope {
  const PracticeScope({this.fromMeasure, this.toMeasure, this.renderedPage, this.staff = -1, this.voice = -1});
  final int? fromMeasure, toMeasure, renderedPage;
  final int staff, voice;
}

/// Metronome pulse of a measure in quarter notes (as the native follow plan).
double pulseQuarters(int numerator, int denominator, {bool compound = false}) =>
    4.0 / denominator * (compound && denominator == 8 && numerator % 3 == 0 ? 3 : 1);

/// Position (0-based) of the event's staff within its system: 0 for the
/// top staff of every system, 1 for the next, …
///
/// The recognition numbers staves by their physical position on the scanned
/// page (a piano score has staves 0/1 in the first system, 2/3 in the
/// second, …). Evaluating "the staff with the most notes" by that number
/// selected one system's line only: no expected notes in the other systems,
/// and the current-note marker waited on a note several measures ahead.
int systemStaffOf(FollowMeasure m, FollowEvent e) {
  final staves = <int>{
    for (final r in m.input.staffRhythms)
      if (r.sourcePage == e.sourcePage) r.staff,
    for (final x in m.events)
      if (x.sourcePage == e.sourcePage) x.staff,
  }.toList()
    ..sort();
  final i = staves.indexOf(e.staff);
  return i < 0 ? e.staff : i;
}

/// Builds the expected notes of one staff and voice.
///
/// [bpm] counts metronome pulses per minute (one denominator note, or a
/// dotted quarter with [compoundPulse]). Staves are counted within each
/// system ([systemStaffOf]), so one line is followed across systems and
/// pages. The staff and voice are those of
/// [scope], or automatically the staff and voice with the most notes in the
/// range (monophonic evaluation). [strict]: only measures with recognised
/// timing and only reliable events; Flexible: unreliable events are excluded
/// individually.
PracticeTimeline buildPracticeTimeline(
  ScoreTimeline timeline, {
  required int bpm,
  PracticeScope scope = const PracticeScope(),
  Transposition transposition = Transposition.concert,
  bool strict = false,
  bool compoundPulse = false,
}) {
  if (!timeline.valid) {
    return PracticeTimeline(
      notes: const [],
      measures: const [],
      staff: -1,
      voice: -1,
      warnings: timeline.warnings,
      errors: timeline.errors.isEmpty ? const ['The score has no measures to follow.'] : timeline.errors,
      startQuarters: 0,
      endQuarters: 0,
    );
  }
  final warnings = <String>[];
  final selected = <FollowMeasure>[];
  for (final m in timeline.measures) {
    if (scope.fromMeasure != null && m.number < scope.fromMeasure!) continue;
    if (scope.toMeasure != null && scope.toMeasure! > 0 && m.number > scope.toMeasure!) continue;
    if (scope.renderedPage != null && m.renderedPage != scope.renderedPage) continue;
    selected.add(m);
  }
  if (selected.isEmpty) {
    return PracticeTimeline(
      notes: const [],
      measures: const [],
      staff: -1,
      voice: -1,
      warnings: warnings,
      errors: const ['No measures in the selected range.'],
      startQuarters: 0,
      endQuarters: 0,
    );
  }
  // The evaluated staff and voice: the most notes in the range.
  var staff = scope.staff, voice = scope.voice;
  if (staff < 0 || voice < 0) {
    final counts = <(int, int), int>{};
    for (final m in selected) {
      for (final e in m.events) {
        if (e.isRest) continue;
        final st = systemStaffOf(m, e);
        if (staff >= 0 && st != staff) continue;
        if (voice >= 0 && e.voice != voice) continue;
        counts[(st, e.voice)] = (counts[(st, e.voice)] ?? 0) + 1;
      }
    }
    if (counts.isEmpty) {
      return PracticeTimeline(
        notes: const [],
        measures: const [],
        staff: staff,
        voice: voice,
        warnings: warnings,
        errors: const ['The selected range has no notes.'],
        startQuarters: 0,
        endQuarters: 0,
      );
    }
    final best = counts.entries.reduce((a, b) {
      if (a.value != b.value) return a.value > b.value ? a : b;
      // Ties: the upper staff, then the first voice.
      if (a.key.$1 != b.key.$1) return a.key.$1 < b.key.$1 ? a : b;
      return a.key.$2 <= b.key.$2 ? a : b;
    });
    staff = best.key.$1;
    voice = best.key.$2;
    final staves = counts.keys.map((k) => k.$1).toSet();
    final voices = counts.keys.where((k) => k.$1 == staff).map((k) => k.$2).toSet();
    if (staves.length > 1) {
      warnings.add('Evaluating staff ${staff + 1} only; other staves are not evaluated (one staff at a time).');
    }
    if (voices.length > 1) warnings.add('Evaluating voice $voice of staff ${staff + 1} only.');
  }
  final measures = <PracticeMeasure>[];
  final notes = <ExpectedNote>[];
  var system = 1;
  FollowMeasure? previous;
  for (var mi = 0; mi < selected.length; mi++) {
    final m = selected[mi];
    if (previous != null) {
      final p = previous.input, c = m.input;
      final height = (p.bottom - p.top).abs();
      // A new line: another page, a jump back to the left, or another height.
      if (c.renderedPage != p.renderedPage || c.left < p.left - 1 || (c.top - p.top).abs() > height / 2) system++;
    }
    previous = m;
    final beat = pulseQuarters(m.numerator, m.denominator, compound: compoundPulse);
    final reliable = m.timing == FollowTiming.recognised && !m.approximate;
    measures.add(
      PracticeMeasure(
        number: m.number,
        startQuarters: m.start.value,
        lengthQuarters: m.length.value,
        msPerQuarter: 60000.0 / (bpm * beat),
        beatQuarters: beat,
        renderedPage: m.renderedPage,
        reliable: reliable,
        system: system,
      ),
    );
    final events = m.events.where((e) => systemStaffOf(m, e) == staff && e.voice == voice).toList()
      ..sort((a, b) => a.onset.compareTo(b.onset));
    // One event per onset: chord members collapse into one excluded event.
    final seen = <BeatFraction>{};
    for (var k = 0; k < events.length; k++) {
      final e = events[k];
      if (!seen.add(e.onset)) continue;
      final chord = e.chord || events.where((x) => x.onset == e.onset).length > 1;
      var duration = e.duration.value;
      if (e.durationEstimated || duration <= 0) {
        final next = events.where((x) => x.onset > e.onset).map((x) => x.onset.value).fold<double?>(null, (a, b) => a == null || b < a ? b : a);
        duration = (next ?? m.length.value) - e.onset.value;
      }
      if (e.onset.value + duration > m.length.value + 1e-9) duration = m.length.value - e.onset.value;
      String exclusion = '';
      if (!e.isRest) {
        if (m.timing == FollowTiming.measureLevel) {
          exclusion = 'measure timing unknown';
        } else if (strict && !reliable) {
          exclusion = 'measure timing not recognised (Strict)';
        } else if (chord) {
          exclusion = 'chord (polyphony is not evaluated)';
        } else if (e.midi == null || e.pitchStatus == 'unresolved') {
          exclusion = 'pitch not recognised';
        } else if (e.pitchStatus == 'ambiguous' && !e.verified) {
          exclusion = 'pitch uncertain in the recognition';
        } else if (strict && e.durationEstimated) {
          exclusion = 'duration estimated (Strict)';
        }
      }
      final written = e.midi ?? -1;
      final sounding = written < 0 ? -1 : written + transposition.semitones;
      notes.add(
        ExpectedNote(
          key: e.key,
          measure: m.number,
          measureIndex: mi,
          rest: e.isRest,
          writtenMidi: written,
          midi: sounding < 0 || sounding > 127 ? -1 : sounding,
          onsetQuarters: m.start.value + e.onset.value,
          durationQuarters: duration < 0 ? 0 : duration,
          evaluable: !e.isRest && exclusion.isEmpty,
          exclusion: exclusion,
          tieOrRepeatAmbiguous: false,
          durationEstimated: e.durationEstimated,
          event: e,
        ),
      );
    }
  }
  notes.sort((a, b) => a.onsetQuarters.compareTo(b.onsetQuarters));
  // Ties are not recognised: a note followed directly by the same pitch is a
  // tie or a repeated note.
  for (var i = 0; i + 1 < notes.length; i++) {
    final a = notes[i], b = notes[i + 1];
    if (!a.rest && !b.rest && a.midi >= 0 && a.midi == b.midi &&
        (a.onsetQuarters + a.durationQuarters - b.onsetQuarters).abs() < 1e-6) {
      notes[i] = ExpectedNote(
        key: a.key,
        measure: a.measure,
        measureIndex: a.measureIndex,
        rest: a.rest,
        writtenMidi: a.writtenMidi,
        midi: a.midi,
        onsetQuarters: a.onsetQuarters,
        durationQuarters: a.durationQuarters,
        evaluable: a.evaluable,
        exclusion: a.exclusion,
        tieOrRepeatAmbiguous: true,
        durationEstimated: a.durationEstimated,
        event: a.event,
      );
    }
  }
  final excluded = notes.where((n) => !n.rest && !n.evaluable).length;
  if (excluded > 0) warnings.add('$excluded note${excluded == 1 ? '' : 's'} will not be evaluated (unreliable or unsupported notation).');
  if (transposition != Transposition.concert) {
    warnings.add('Transposing instrument: expected sounding pitch = written ${transposition.semitones > 0 ? '+' : ''}${transposition.semitones} semitones.');
  }
  final errors = <String>[];
  if (!notes.any((n) => !n.rest && n.evaluable)) {
    errors.add(strict
        ? 'No note of the range can be evaluated in Strict mode. Switch to Flexible or choose another range.'
        : 'No note of the range can be evaluated (unrecognised pitches, chords or timing).');
  }
  return PracticeTimeline(
    notes: notes,
    measures: measures,
    staff: staff,
    voice: voice,
    warnings: warnings,
    errors: errors,
    startQuarters: selected.first.start.value,
    endQuarters: selected.last.end.value,
  );
}
