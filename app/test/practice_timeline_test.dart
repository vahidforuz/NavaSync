// Step 24.1: the expected-note timeline built from the Follow Score timeline.
// Pure Dart (no engine, no widgets).

import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/metronome/score_timeline.dart';
import 'package:navasync_app/src/practice/practice_models.dart';
import 'package:navasync_app/src/practice/practice_timeline.dart';

FollowEvent note(
  String id,
  String onset,
  String duration, {
  int? midi,
  int staff = 0,
  int voice = 1,
  bool rest = false,
  String status = 'resolved',
  bool verified = false,
  bool chord = false,
  bool estimated = false,
  int page = 1,
}) => FollowEvent(
  id: id,
  part: 'P1',
  staff: staff,
  voice: voice,
  onset: BeatFraction.parse(onset)!,
  duration: BeatFraction.parse(duration)!,
  renderedPage: page,
  x: 10.0 + (BeatFraction.parse(onset)!.value * 20),
  top: 10,
  bottom: 40,
  isRest: rest,
  pitch: rest ? null : 'X',
  midi: rest ? null : midi,
  pitchStatus: rest ? '' : status,
  verified: verified,
  chord: chord,
  durationEstimated: estimated,
);

FollowMeasureInput bar(
  int number,
  List<FollowEvent> events, {
  String meter = '4/4',
  String status = 'complete',
  int page = 1,
}) {
  final parts = meter.split('/').map(int.parse).toList();
  final capacity = BeatFraction(parts[0] * 4, parts[1]);
  return FollowMeasureInput(
    number: number,
    numerator: parts[0],
    denominator: parts[1],
    capacity: capacity,
    actual: capacity,
    pickup: false,
    rhythmStatus: status,
    renderedPage: page,
    left: 0,
    right: 100,
    top: 10,
    bottom: 50,
    events: events,
    sourceIds: ['0|0|m$number'],
  );
}

void main() {
  test('onsets, durations and tempo follow the Follow Score timeline', () {
    final t = ScoreTimeline.build([
      bar(1, [note('a', '0', '1', midi: 60), note('b', '1', '1', midi: 62), note('c', '2', '2', midi: 64)]),
      bar(2, [note('d', '0', '3', midi: 65), note('r', '3', '1', rest: true)]),
    ]);
    final p = buildPracticeTimeline(t, bpm: 120);
    expect(p.valid, isTrue);
    expect(p.notes.map((n) => n.onsetQuarters), [0, 1, 2, 4, 7]);
    expect(p.notes.map((n) => n.durationQuarters), [1, 1, 2, 3, 1]);
    expect(p.notes.map((n) => n.measure), [1, 1, 1, 2, 2]);
    expect(p.notes.last.rest, isTrue);
    expect(p.notes.first.key, '0|a');
    expect(p.measures.map((m) => m.msPerQuarter), [500, 500]);
    expect(p.startQuarters, 0);
    expect(p.endQuarters, 8);
    expect(p.evaluableCount, 4);
  });

  test('the pulse follows the meter (6/8 compound: dotted quarter)', () {
    final t = ScoreTimeline.build([
      bar(1, [note('a', '0', '3/2', midi: 67), note('b', '3/2', '3/2', midi: 69)], meter: '6/8'),
    ]);
    final simple = buildPracticeTimeline(t, bpm: 120);
    expect(simple.measures.single.beatQuarters, 0.5);
    expect(simple.measures.single.msPerQuarter, 1000);
    final compound = buildPracticeTimeline(t, bpm: 60, compoundPulse: true);
    expect(compound.measures.single.beatQuarters, 1.5);
    expect(compound.measures.single.msPerQuarter, closeTo(666.67, 0.01));
  });

  test('one staff and one voice: the one with the most notes, or the chosen one', () {
    final t = ScoreTimeline.build([
      bar(1, [
        note('t1', '0', '2', midi: 72),
        note('t2', '2', '2', midi: 74),
        note('t3', '1', '1', midi: 76, voice: 2),
        note('b1', '0', '4', midi: 48, staff: 1),
      ]),
    ]);
    final auto = buildPracticeTimeline(t, bpm: 100);
    expect(auto.staff, 0);
    expect(auto.voice, 1);
    expect(auto.notes.map((n) => n.midi), [72, 74]);
    expect(auto.warnings.join(' '), contains('staff 1 only'));
    final bass = buildPracticeTimeline(t, bpm: 100, scope: const PracticeScope(staff: 1, voice: 1));
    expect(bass.notes.map((n) => n.midi), [48]);
  });

  // Step 24 bug fix: the recognition numbers staves by their position on
  // the scanned page (a piano score: 0/1 in the first system, 2/3 in the
  // second). The evaluated staff is counted within each system, so the
  // melody is followed through every system (the user's score evaluated
  // only the second system's treble line: nothing to judge in measures 1–4
  // and the current-note marker waiting on D5 in the next system).
  test('staves are counted within each system: one line through all systems', () {
    FollowMeasureInput piano(int number, int system, List<FollowEvent> events) {
      final b = bar(number, events);
      return FollowMeasureInput(
        number: b.number,
        numerator: 4,
        denominator: 4,
        capacity: b.capacity,
        actual: b.actual,
        pickup: false,
        rhythmStatus: 'complete',
        renderedPage: 1,
        left: 0,
        right: 100,
        top: 10.0 + 200 * system,
        bottom: 50.0 + 200 * system,
        events: events,
        sourceIds: b.sourceIds,
        staffRhythms: [
          for (final st in [2 * system, 2 * system + 1])
            FollowStaffRhythm(sourcePage: 0, staff: st, status: 'complete'),
        ],
      );
    }

    final t = ScoreTimeline.build([
      piano(1, 0, [note('a', '0', '4', midi: 72, staff: 0), note('x', '0', '4', midi: 48, staff: 1)]),
      piano(2, 0, [note('b', '0', '4', midi: 74, staff: 0), note('y', '0', '4', midi: 50, staff: 1)]),
      // The second system has more treble notes (it won before).
      piano(3, 1, [
        note('c', '0', '1', midi: 76, staff: 2),
        note('d', '1', '1', midi: 77, staff: 2),
        note('e', '2', '2', midi: 79, staff: 2),
        note('z', '0', '4', midi: 52, staff: 3),
      ]),
      // Only the bass sounds here: it must not be taken for the treble line.
      piano(4, 1, [note('w', '0', '4', midi: 53, staff: 3)]),
    ]);
    final auto = buildPracticeTimeline(t, bpm: 100);
    expect(auto.staff, 0);
    expect(auto.notes.map((n) => n.midi), [72, 74, 76, 77, 79]);
    expect(auto.notes.first.measure, 1, reason: 'expected notes from the first measure');
    final bass = buildPracticeTimeline(t, bpm: 100, scope: const PracticeScope(staff: 1, voice: 1));
    expect(bass.notes.map((n) => n.midi), [48, 50, 52, 53]);
  });

  test('unreliable notation is excluded, never penalised', () {
    final t = ScoreTimeline.build([
      bar(1, [
        note('ok', '0', '1', midi: 60),
        note('unknown', '1', '1'),
        note('unresolved', '2', '1', midi: 62, status: 'unresolved'),
        note('ambiguous', '3', '1', midi: 64, status: 'ambiguous'),
      ]),
      bar(2, [
        note('verified', '0', '1', midi: 64, status: 'ambiguous', verified: true),
        note('c1', '1', '1', midi: 65, chord: true),
        note('c2', '1', '1', midi: 69, chord: true),
        note('est', '2', '2', midi: 67, estimated: true),
      ]),
    ]);
    final p = buildPracticeTimeline(t, bpm: 100);
    final byKey = {for (final n in p.notes) n.key.split('|').last: n};
    expect(byKey['ok']!.evaluable, isTrue);
    expect(byKey['unknown']!.exclusion, 'pitch not recognised');
    expect(byKey['unresolved']!.exclusion, 'pitch not recognised');
    expect(byKey['ambiguous']!.exclusion, contains('uncertain'));
    expect(byKey['verified']!.evaluable, isTrue);
    expect(byKey['c1']!.exclusion, contains('chord'));
    expect(byKey.containsKey('c2'), isFalse, reason: 'one event per onset');
    expect(byKey['est']!.evaluable, isTrue, reason: 'Flexible keeps an estimated duration');
    expect(byKey['est']!.durationEstimated, isTrue);
    expect(p.exclusions.values.fold<int>(0, (a, b) => a + b), 4);
    // Strict: estimated durations are excluded as well.
    final strict = buildPracticeTimeline(t, bpm: 100, strict: true);
    expect(strict.notes.firstWhere((n) => n.key == '0|est').exclusion, contains('Strict'));
  });

  test('Strict evaluates only measures with recognised timing', () {
    final t = ScoreTimeline.build([
      bar(1, [note('a', '0', '4', midi: 60)]),
      bar(2, [note('b', '0', '1', midi: 62)], status: 'incomplete'),
    ]);
    final flexible = buildPracticeTimeline(t, bpm: 90);
    expect(flexible.notes.every((n) => n.evaluable), isTrue);
    final strict = buildPracticeTimeline(t, bpm: 90, strict: true);
    expect(strict.notes.first.evaluable, isTrue);
    expect(strict.notes.last.evaluable, isFalse);
    // The timeline is never compressed: the excluded measure keeps its time.
    expect(strict.notes.last.onsetQuarters, 4);
    expect(strict.measures.map((m) => m.startQuarters), [0, 4]);
  });

  test('transposing instruments: written versus sounding pitch', () {
    final t = ScoreTimeline.build([
      bar(1, [note('a', '0', '4', midi: 62)]),
    ]);
    final p = buildPracticeTimeline(t, bpm: 90, transposition: Transposition.bFlat);
    expect(p.notes.single.writtenMidi, 62);
    expect(p.notes.single.midi, 60);
    expect(p.notes.single.name, 'C4');
    expect(p.warnings.join(' '), contains('Transposing'));
  });

  test('repeated pitches are flagged as tie-or-repeat (ties are not recognised)', () {
    final t = ScoreTimeline.build([
      bar(1, [note('a', '0', '2', midi: 67), note('b', '2', '1', midi: 67), note('c', '3', '1', midi: 69)]),
    ]);
    final p = buildPracticeTimeline(t, bpm: 90);
    expect(p.notes.map((n) => n.tieOrRepeatAmbiguous), [true, false, false]);
  });

  test('ranges: measures and the current page', () {
    final t = ScoreTimeline.build([
      bar(1, [note('a', '0', '4', midi: 60)]),
      bar(2, [note('b', '0', '4', midi: 62)]),
      bar(3, [note('c', '0', '4', midi: 64)], page: 2),
    ]);
    final range = buildPracticeTimeline(t, bpm: 90, scope: const PracticeScope(fromMeasure: 2, toMeasure: 3));
    expect(range.notes.map((n) => n.midi), [62, 64]);
    expect(range.startQuarters, 4);
    expect(range.endQuarters, 12);
    final page = buildPracticeTimeline(t, bpm: 90, scope: const PracticeScope(renderedPage: 2));
    expect(page.notes.map((n) => n.midi), [64]);
    final none = buildPracticeTimeline(t, bpm: 90, scope: const PracticeScope(fromMeasure: 9));
    expect(none.valid, isFalse);
  });

  test('nothing evaluable or no score: an explanation instead of a session', () {
    final chords = ScoreTimeline.build([
      bar(1, [note('a', '0', '4', midi: 60, chord: true)]),
    ]);
    expect(buildPracticeTimeline(chords, bpm: 90).errors.single, contains('No note'));
    final empty = ScoreTimeline.build(const []);
    expect(buildPracticeTimeline(empty, bpm: 90).valid, isFalse);
  });
}
