// Command-line check: results are printed.
// ignore_for_file: avoid_print

import 'package:navasync_app/src/metronome/score_timeline.dart';

FollowEvent event(
  String id,
  String onset,
  String duration,
  double x, {
  int voice = 1,
  bool rest = false,
  String? chord,
}) => FollowEvent(
  id: id,
  part: 'P1',
  staff: 0,
  voice: voice,
  onset: BeatFraction.parse(onset)!,
  duration: BeatFraction.parse(duration)!,
  renderedPage: 1,
  x: x,
  top: 20,
  bottom: 40,
  isRest: rest,
  chordId: chord,
);

FollowMeasureInput measure(
  int number,
  String meter,
  List<FollowEvent> events, {
  String? actual,
  bool pickup = false,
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
    actual: BeatFraction.parse(actual) ?? capacity,
    pickup: pickup,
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

void expect(bool condition, String message) {
  if (!condition) throw StateError(message);
}

void main() {
  final mixed = ScoreTimeline.build([
    measure(1, '4/4', [
      event('half', '0', '2', 10),
      event('quarter', '2', '1', 40),
      event('eighth1', '3', '1/2', 65),
      event('eighth2', '7/2', '1/2', 80),
    ]),
    measure(2, '4/4', [event('whole', '0', '4', 10)], page: 2),
  ]);
  expect(mixed.valid && mixed.measures[1].start.value == 4, 'mixed timeline');
  expect(
    mixed.cursorAt(0, CursorMotion.noteByNote)!.onsetIds.contains('0|half'),
    'half onset',
  );
  expect(
    mixed.cursorAt(2, CursorMotion.noteByNote)!.onsetIds.contains('0|quarter'),
    'quarter at 2',
  );
  expect(
    mixed.cursorAt(3, CursorMotion.noteByNote)!.onsetIds.contains('0|eighth1'),
    'eighth at 3',
  );
  expect(
    mixed.cursorAt(3.5, CursorMotion.noteByNote)!.onsetIds.contains('0|eighth2'),
    'eighth at 3.5',
  );
  expect(
    mixed.cursorAt(4, CursorMotion.noteByNote)!.page == 2,
    'next digital page',
  );
  expect(
    mixed.cursorAt(3.25, CursorMotion.smooth)!.x > 65,
    'interpolated between anchors',
  );
  expect(
    mixed.cursorAt(3.25, CursorMotion.noteByNote)!.x == 65,
    'step cursor holds onset',
  );

  final poly = ScoreTimeline.build([
    measure(1, '4/4', [
      event('c1', '0', '2', 10, chord: 'c'),
      event('c2', '0', '2', 10, chord: 'c'),
      event('v2a', '0', '1', 10, voice: 2),
      event('v2b', '1', '1', 30, voice: 2),
      event('rest', '2', '2', 60, rest: true),
    ]),
  ]);
  expect(
    poly.valid && poly.end.value == 4,
    'polyphony does not add voice durations',
  );
  expect(
    poly.cursorAt(0, CursorMotion.noteByNote)!.onsetIds.length == 3,
    'chord and voice share onset',
  );
  expect(
    poly.cursorAt(1, CursorMotion.noteByNote)!.activeIds.contains('0|c1'),
    'sustain across voice event',
  );
  expect(
    poly.cursorAt(2, CursorMotion.noteByNote)!.restIds.contains('0|rest'),
    'rest active',
  );

  final pickup = ScoreTimeline.build([
    measure(
      1,
      '4/4',
      [event('pickup', '0', '1', 10)],
      actual: '1',
      pickup: true,
      status: 'incomplete',
    ),
    measure(2, '3/8', [
      event('dotted', '0', '3/4', 10),
      event('sixteenth', '3/4', '1/4', 40),
      event('last', '1', '1/2', 70),
    ]),
    measure(3, '6/8', [event('six8', '0', '3', 10)]),
  ]);
  expect(
    pickup.valid && pickup.approximate && pickup.measures[1].start.value == 1,
    'pickup actual length',
  );
  expect(pickup.measures[2].start.value == 2.5, 'time signature change');
  expect(
    pickup
        .cursorAt(1.75, CursorMotion.noteByNote)!
        .onsetIds
        .contains('0|sixteenth'),
    'dotted onset',
  );

  final fine = ScoreTimeline.build([
    measure(1, '2/4', [
      event('sixteenth', '0', '1/4', 10),
      event('thirtysecond', '1/4', '1/8', 20),
      event('triplet1', '3/8', '1/3', 30),
      event('triplet2', '17/24', '1/3', 45),
      event('triplet3', '25/24', '1/3', 60),
      event('tail', '11/8', '5/8', 80),
    ]),
  ]);
  expect(fine.valid, 'exact fine subdivisions');
  expect(
    fine
        .cursorAt(0.25, CursorMotion.noteByNote)!
        .onsetIds
        .contains('0|thirtysecond'),
    'thirty-second onset',
  );
  expect(
    fine
        .cursorAt(17 / 24, CursorMotion.noteByNote)!
        .onsetIds
        .contains('0|triplet2'),
    'tuplet onset',
  );

  final bad = ScoreTimeline.build([
    measure(3, '4/4', [event('over', '3', '2', 10)], status: 'overfilled'),
    measure(4, '4/4', [event('under', '0', '1', 10)], status: 'incomplete'),
  ], strict: true);
  expect(
    !bad.valid &&
        bad.issues.any((x) => x.contains('Measure 3')) &&
        bad.issues.any((x) => x.contains('Measure 4')),
    'invalid measures reported',
  );
  final approximate = ScoreTimeline.build([
    measure(4, '4/4', [event('under', '0', '1', 10)], status: 'incomplete'),
  ]);
  expect(
    approximate.valid && approximate.approximate && approximate.end.value == 4,
    'best effort preserves intended measure duration',
  );
  final crossStaff = ScoreTimeline.build([
    measure(1, '4/4', [
      event('upper', '0', '4', 10),
      FollowEvent(
        id: 'lower',
        part: 'P1',
        staff: 1,
        voice: 1,
        onset: BeatFraction.zero,
        duration: BeatFraction(4, 1),
        renderedPage: 1,
        x: 30,
        top: 70,
        bottom: 90,
        isRest: false,
      ),
    ]),
  ]);
  expect(crossStaff.valid, 'associated staves keep independent voices');
  expect(crossStaff.cursorAt(0, CursorMotion.noteByNote)!.x == 20,
      'simultaneous staves share a centered cursor anchor');
  final badChord = ScoreTimeline.build([
    measure(1, '4/4', [
      event('c1', '0', '1', 10, chord: 'c'),
      event('c2', '1', '1', 20, chord: 'c'),
    ]),
  ], strict: true);
  expect(
    !badChord.valid && badChord.issues.any((x) => x.contains('chord')),
    'conflicting chord rhythm rejected',
  );
  print(
    'Score timeline: mixed rhythm, polyphony, chords, rests, pickup, meter change, validation passed',
  );
}
