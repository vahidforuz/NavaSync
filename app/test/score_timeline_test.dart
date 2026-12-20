// Score follow-along: deterministic tests of the rhythmic timeline (pure
// Dart; no renderer, no audio).
import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/metronome/score_timeline.dart';

FollowEvent ev(String id, String onset, String duration, double x,
        {int voice = 1, int staff = 0, bool rest = false, String? chord, int page = 1, int sourcePage = 0}) =>
    FollowEvent(
      id: id,
      part: 'P1',
      staff: staff,
      voice: voice,
      onset: BeatFraction.parse(onset)!,
      duration: BeatFraction.parse(duration)!,
      renderedPage: page,
      x: x,
      top: 20,
      bottom: 40,
      isRest: rest,
      chordId: chord,
      sourcePage: sourcePage,
    );

FollowMeasureInput bar(int number, String meter, List<FollowEvent> events,
    {String? actual,
    bool pickup = false,
    String status = 'complete',
    int page = 1,
    double left = 0,
    double right = 100,
    double top = 10,
    double bottom = 50,
    List<String> warnings = const []}) {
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
    left: left,
    right: right,
    top: top,
    bottom: bottom,
    events: events,
    sourceIds: ['0|0|m$number'],
    warnings: warnings,
  );
}

List<String> onsetAt(ScoreTimeline t, double q) => t.cursorAt(q, CursorMotion.noteByNote)!.onsetIds;

void main() {
  test('example A: four quarters at 60 and at 120 quarter-note BPM (example C)', () {
    final t = ScoreTimeline.build([
      bar(1, '4/4', [for (var k = 0; k < 4; k++) ev('q$k', '$k', '1', 10.0 + 20 * k)]),
      bar(2, '4/4', [ev('next', '0', '4', 10)], left: 100, right: 200),
    ]);
    expect(t.valid, isTrue);
    for (var k = 0; k < 4; k++) {
      expect(t.secondsAt(k.toDouble(), 60), k.toDouble());
      expect(t.secondsAt(k.toDouble(), 120), k * 0.5);
      expect(onsetAt(t, k.toDouble()), ['0|q$k']);
    }
    expect(t.measures[1].start.value, 4);
    expect(t.secondsAt(4, 60), 4);
    expect(t.secondsAt(4, 120), 2);
    expect(onsetAt(t, 4), ['0|next']);
  });

  test('example B: half, quarter, two eighths reach their notes at 0, 2, 3, 3.5 s', () {
    final t = ScoreTimeline.build([
      bar(1, '4/4', [
        ev('half', '0', '2', 10),
        ev('quarter', '2', '1', 30), // graphical spacing is not proportional
        ev('e1', '3', '1/2', 70),
        ev('e2', '7/2', '1/2', 80),
      ]),
      bar(2, '4/4', [ev('next', '0', '4', 110)], left: 100, right: 200),
    ]);
    final expected = {'half': 0.0, 'quarter': 2.0, 'e1': 3.0, 'e2': 3.5, 'next': 4.0};
    for (final m in t.measures) {
      for (final e in m.events) {
        expect(t.secondsAt(m.start.value + e.onset.value, 60), expected[e.id], reason: e.id);
      }
    }
    // The cursor is on the note exactly at its onset (smooth motion too).
    expect(t.cursorAt(2, CursorMotion.smooth)!.x, 30);
    expect(t.cursorAt(3, CursorMotion.smooth)!.x, 70);
    expect(t.cursorAt(3.5, CursorMotion.smooth)!.x, 80);
    // Between anchors it moves at the speed the graphics need.
    expect(t.cursorAt(1, CursorMotion.smooth)!.x, closeTo(20, 1e-9)); // half-way 10 -> 30
    expect(t.cursorAt(2.5, CursorMotion.smooth)!.x, closeTo(50, 1e-9)); // half-way 30 -> 70
    expect(t.cursorAt(3.75, CursorMotion.smooth)!.x, closeTo(90, 1e-9)); // 80 -> right edge 100
    expect(t.cursorAt(2.5, CursorMotion.noteByNote)!.x, 30);
    // A clock value a hair before the onset is the same beat as the note.
    final c = t.cursorAt(2 - 1e-12, CursorMotion.noteByNote)!;
    expect(c.beat, 3);
    expect(c.onsetIds, ['0|quarter']);
  });

  test('measure lengths follow the time signature, not four beats', () {
    final meters = ['2/4', '3/4', '4/4', '5/4', '6/8', '7/8', '9/8', '12/8', '3/2', '2/2'];
    final t = ScoreTimeline.build([
      for (var i = 0; i < meters.length; i++) bar(i + 1, meters[i], [ev('n$i', '0', '1/2', 10)]),
    ]);
    expect(t.valid, isTrue);
    expect([for (final m in t.measures) m.length.toString()],
        ['2', '3', '4', '5', '3', '7/2', '9/2', '6', '6', '4']);
    expect(t.end.value, 2 + 3 + 4 + 5 + 3 + 3.5 + 4.5 + 6 + 6 + 4);
  });

  test('written meter versus metronome pulse (6/8 in two dotted quarters)', () {
    final t = ScoreTimeline.build([
      bar(1, '6/8', [ev('a', '0', '3/2', 10), ev('b', '3/2', '3/2', 50)]),
    ]);
    // Eighth-note pulse at 120: a measure of six eighths is 3 s.
    expect(t.secondsAt(3, 120), 3);
    // Dotted-quarter pulse at 60: two pulses, 2 s.
    expect(t.secondsAt(3, 60, compoundPulse: true), 2);
    expect(t.secondsAt(1.5, 60, compoundPulse: true), 1);
    expect(t.cursorAt(1.5, CursorMotion.noteByNote, compoundPulse: true)!.beat, 2);
    expect(t.cursorAt(1.5, CursorMotion.noteByNote)!.beat, 4); // eighth pulses
    expect(ScoreTimeline.pulseQuarters(6, 8, compound: true), 1.5);
    expect(ScoreTimeline.pulseQuarters(7, 8, compound: true), 0.5); // not compound
  });

  test('meter changes and pickups', () {
    final t = ScoreTimeline.build([
      bar(1, '4/4', [ev('up', '0', '1', 10)], actual: '1', pickup: true, status: 'incomplete'),
      bar(2, '3/4', [ev('a', '0', '3', 10)]),
      bar(3, '6/8', [ev('b', '0', '3', 10)]),
    ]);
    expect(t.valid, isTrue);
    expect([for (final m in t.measures) m.start.value], [0, 1, 4]);
    expect(t.measures.first.approximate, isTrue); // pickup detection is labelled
    expect(t.secondsAt(4, 60), 4);
  });

  test('dots, ties as written durations, tuplets and rests', () {
    final t = ScoreTimeline.build([
      bar(1, '2/4', [
        ev('dotted', '0', '3/4', 10),
        ev('sixteenth', '3/4', '1/4', 20),
        ev('t1', '1', '1/3', 30),
        ev('t2', '4/3', '1/3', 40),
        ev('t3', '5/3', '1/3', 50, rest: true),
      ]),
    ]);
    expect(t.valid, isTrue);
    expect(onsetAt(t, 0.75), ['0|sixteenth']);
    expect(onsetAt(t, 4 / 3), ['0|t2']);
    expect(t.cursorAt(1.8, CursorMotion.noteByNote)!.restIds, ['0|t3']);
  });

  test('chords are reached together; voices are not summed', () {
    final t = ScoreTimeline.build([
      bar(1, '4/4', [
        ev('c1', '0', '2', 10, chord: 'c'),
        ev('c2', '0', '2', 12, chord: 'c'),
        ev('c3', '0', '2', 10, chord: 'c'),
        for (var k = 0; k < 4; k++) ev('v2_$k', '$k', '1', 10.0 + 20 * k, voice: 2),
        ev('h', '2', '2', 50),
      ]),
    ]);
    expect(t.valid, isTrue);
    expect(t.end.value, 4); // 2 + 2 in voice 1 and 4 x 1 in voice 2: still one 4/4 bar
    expect(onsetAt(t, 0).toSet(), {'0|c1', '0|c2', '0|c3', '0|v2_0'});
    final c = t.cursorAt(1, CursorMotion.noteByNote)!;
    expect(c.activeIds, containsAll(['0|c1', '0|c2', '0|c3', '0|v2_1']));
    expect(c.onsetIds, ['0|v2_1']);
  });

  test('a grand staff gets one cursor over both staves', () {
    final t = ScoreTimeline.build([
      bar(1, '4/4', [ev('rh', '0', '4', 10), ev('lh', '0', '4', 30, staff: 1)], top: 10, bottom: 120),
    ]);
    final c = t.cursorAt(0, CursorMotion.smooth)!;
    expect(c.x, 20); // simultaneous events on both staves share one anchor
    expect((c.top, c.bottom), (10, 120));
  });

  test('measure, system and page transitions', () {
    final t = ScoreTimeline.build([
      bar(1, '4/4', [ev('a', '0', '4', 10)], left: 0, right: 100, top: 10, bottom: 50),
      // next system, same page (lower)
      bar(2, '4/4', [ev('b', '0', '4', 10)], left: 0, right: 100, top: 110, bottom: 150),
      // next digital page
      bar(3, '4/4', [ev('c', '0', '4', 10, page: 2)], page: 2, left: 0, right: 100, top: 10, bottom: 50),
    ]);
    final end1 = t.cursorAt(3.999, CursorMotion.smooth)!;
    expect(end1.measure, 1);
    expect(end1.x, closeTo(100, 0.1)); // reaches the barline at the end of the bar
    final sys = t.cursorAt(4, CursorMotion.smooth)!;
    expect((sys.measure, sys.top, sys.x), (2, 110, 10));
    final page = t.cursorAt(8, CursorMotion.smooth)!;
    expect((page.measure, page.page), (3, 2));
    expect(t.cursorAt(12, CursorMotion.smooth), isNull); // end of the score
    expect(t.measureIndexAt(12), 3);
  });

  test('events of different scanned pages keep distinct keys', () {
    final t = ScoreTimeline.build([
      bar(1, '4/4', [ev('N1', '0', '4', 10, sourcePage: 0)]),
      bar(2, '4/4', [ev('N1', '0', '4', 10, sourcePage: 1)]),
    ]);
    expect(onsetAt(t, 0), ['0|N1']);
    expect(onsetAt(t, 4), ['1|N1']);
  });

  group('incomplete rhythmic information', () {
    List<FollowMeasureInput> score() => [
          bar(1, '4/4', [for (var k = 0; k < 4; k++) ev('a$k', '$k', '1', 10.0 + 20 * k)]),
          bar(2, '4/4', [ev('b0', '0', '1', 10), ev('b1', '1', '1', 30)], status: 'incomplete'),
          bar(3, '4/4', [ev('c0', '0', '4', 10)],
              warnings: ['Measure 3: N9 is not shown in the digital score (pitch unknown); not followed']),
          bar(4, '4/4', [ev('d0', '0', '4', 10)]),
        ];

    test('warnings do not block: affected measures are followed best effort', () {
      final t = ScoreTimeline.build(score());
      expect(t.valid, isTrue);
      expect(t.errors, isEmpty);
      expect(t.approximateMeasures, [2, 3]);
      expect(t.warnings.any((w) => w.contains('Measure 2') && w.contains('incomplete')), isTrue);
      expect(t.warnings.any((w) => w.contains('N9')), isTrue);
      // Timed from the time signature: no durations invented, nothing skipped.
      expect([for (final m in t.measures) m.start.value], [0, 4, 8, 12]);
      expect(t.measures[1].events.length, 2);
      expect(t.cursorAt(5, CursorMotion.noteByNote)!.approximate, isTrue);
      expect(t.cursorAt(1, CursorMotion.noteByNote)!.approximate, isFalse);
    });

    test('strict timing turns the warnings into reasons not to start', () {
      final t = ScoreTimeline.build(score(), strict: true);
      expect(t.valid, isFalse);
      expect(t.errors.first, contains('Measure 2'));
    });

    test('an unknown time signature inherits the previous one (labelled)', () {
      final unknown = FollowMeasureInput(
        number: 2,
        numerator: 0,
        denominator: 0,
        capacity: BeatFraction.zero,
        actual: BeatFraction.zero,
        pickup: false,
        rhythmStatus: 'unknown_meter',
        renderedPage: 1,
        left: 0,
        right: 100,
        top: 10,
        bottom: 50,
        events: [ev('x', '0', '1', 10)],
        sourceIds: const ['0|0|m2'],
      );
      final t = ScoreTimeline.build([bar(1, '3/4', [ev('a', '0', '3', 10)]), unknown]);
      expect(t.valid, isTrue);
      expect(t.measures[1].length.value, 3);
      expect(t.measures[1].approximate, isTrue);
      expect(t.warnings.single, contains('using 3/4 from measure 1'));
      // ...but not at the very start: there is nothing to inherit.
      final first = ScoreTimeline.build([unknown]);
      expect(first.valid, isFalse);
      expect(first.errors.single, contains('unknown time signature'));
    });

    test('events beyond the measure are reported, not stretched', () {
      final t = ScoreTimeline.build([
        bar(1, '4/4', [ev('a', '0', '3', 10), ev('b', '3', '2', 50)], status: 'overfilled'),
      ]);
      expect(t.valid, isTrue);
      expect(t.end.value, 4);
      expect(t.warnings.any((w) => w.contains('b lasts beyond')), isTrue);
    });

    test('no measures or no rendered position: the exact reason is given', () {
      expect(ScoreTimeline.build(const []).errors.single, contains('No measures'));
      final hidden = ScoreTimeline.build([bar(1, '4/4', [ev('a', '0', '4', 10)], page: 0)]);
      expect(hidden.valid, isFalse);
      expect(hidden.errors.single, contains('not found in the digital score'));
    });
  });

  group('Flexible and Strict validation', () {
    FollowMeasureInput noMeter(int number, {String actual = '0', double left = 0, List<FollowEvent> events = const []}) =>
        FollowMeasureInput(
          number: number,
          numerator: 0,
          denominator: 0,
          capacity: BeatFraction.zero,
          actual: BeatFraction.parse(actual)!,
          pickup: false,
          rhythmStatus: 'unknown_meter',
          renderedPage: 1,
          left: left,
          right: left + 100,
          top: 10,
          bottom: 50,
          events: events,
          sourceIds: ['0|0|m$number'],
        );

    test('unknown meter at the start: estimated from the next known meter (Flexible), error (Strict)', () {
      final input = [
        noMeter(1, events: [ev('a', '0', '3', 10)]),
        bar(2, '3/4', [ev('b', '0', '3', 10)], left: 100, right: 200),
      ];
      final t = ScoreTimeline.build(input);
      expect(t.valid, isTrue);
      expect(t.measures.first.length.value, 3);
      expect(t.measures.first.timing, FollowTiming.estimated);
      expect(t.estimatedMeasures, [1]);
      expect(t.warnings.single, contains('timing estimated from 3/4 of measure 2'));
      final strict = ScoreTimeline.build(input, strict: true);
      expect(strict.valid, isFalse);
      expect(strict.errorIssues.first.measure, 1);
      expect(strict.errors.first, contains('unknown time signature'));
    });

    test('unknown meter everywhere: estimated from the recognised duration', () {
      final t = ScoreTimeline.build([
        noMeter(1, actual: '3', events: [ev('a', '0', '1', 10), ev('b', '1', '2', 30)]),
        noMeter(2, left: 100, events: [ev('c', '0', '3', 110)]),
      ]);
      expect(t.valid, isTrue);
      expect((t.measures[0].numerator, t.measures[0].denominator), (3, 4));
      expect(t.measures[1].length.value, 3); // inherited, labelled
      expect(t.end.value, 6);
      final eighths = ScoreTimeline.build([noMeter(1, actual: '5/2', events: [ev('a', '0', '5/2', 10)])]);
      expect((eighths.measures[0].numerator, eighths.measures[0].denominator), (5, 8));
    });

    test('a measure that cannot be located or timed is skipped (Flexible), an error (Strict)', () {
      final input = [
        bar(1, '4/4', [ev('a', '0', '4', 10)]),
        bar(2, '4/4', [ev('b', '0', '4', 10)], page: 0),
        bar(3, '4/4', [ev('c', '0', '4', 10)], left: 200, right: 300),
      ];
      final t = ScoreTimeline.build(input);
      expect(t.valid, isTrue);
      expect([for (final m in t.measures) m.number], [1, 3]);
      expect(t.skippedMeasures, [2]);
      expect(t.measures[1].start.value, 4);
      expect(t.warnings.single, contains('skipped'));
      final strict = ScoreTimeline.build(input, strict: true);
      expect(strict.valid, isFalse);
      expect(strict.errors.single, contains('Measure 2: not found in the digital score'));
    });

    test('an unresolved duration with a known onset is estimated up to the next onset of its voice', () {
      FollowEvent unresolved(String id, String onset, double x) => FollowEvent(
            id: id,
            part: 'P1',
            staff: 0,
            voice: 1,
            onset: BeatFraction.parse(onset)!,
            duration: BeatFraction.zero,
            durationEstimated: true,
            renderedPage: 1,
            x: x,
            top: 20,
            bottom: 40,
            isRest: false,
          );
      final input = [
        bar(1, '4/4', [ev('a', '0', '1', 10), unresolved('b', '1', 30), ev('c', '3', '1', 70)],
            status: 'unresolved_events'),
        bar(2, '4/4', [ev('d', '0', '2', 10), unresolved('e', '2', 50)], left: 100, right: 200),
      ];
      final t = ScoreTimeline.build(input);
      expect(t.valid, isTrue);
      final b = t.measures[0].events.firstWhere((e) => e.id == 'b');
      expect(b.duration.value, 2); // until c at beat 3
      expect(b.durationEstimated, isTrue);
      final e = t.measures[1].events.firstWhere((e) => e.id == 'e');
      expect(e.duration.value, 2); // until the end of the measure
      expect(t.measures[0].timing, FollowTiming.estimated);
      expect(t.warnings.any((w) => w.contains('b has an unresolved duration; estimated as 2 quarter notes')), isTrue);
      expect(t.cursorAt(2, CursorMotion.noteByNote)!.activeIds, ['0|b']);
      // Strict: not estimated, an error.
      final strict = ScoreTimeline.build(input, strict: true);
      expect(strict.valid, isFalse);
      expect(strict.errors.any((w) => w.contains('b has an unresolved duration')), isTrue);
    });

    test('a measure without usable notes is followed at measure level', () {
      final t = ScoreTimeline.build([
        bar(1, '4/4', [ev('a', '0', '4', 10)]),
        bar(2, '4/4', const [], status: 'incomplete', left: 100, right: 200),
      ]);
      expect(t.valid, isTrue);
      expect(t.measureLevelMeasures, [2]);
      final c = t.cursorAt(6, CursorMotion.smooth)!;
      expect(c.timing, FollowTiming.measureLevel);
      expect(c.x, closeTo(150, 1e-9)); // halfway through the measure
    });

    test('issues carry page, staff, measure, expected and recognised durations', () {
      final t = ScoreTimeline.build([
        FollowMeasureInput(
          number: 4,
          numerator: 4,
          denominator: 4,
          capacity: BeatFraction(4, 1),
          actual: BeatFraction(3, 1),
          pickup: false,
          rhythmStatus: 'incomplete',
          renderedPage: 1,
          left: 0,
          right: 100,
          top: 10,
          bottom: 50,
          events: [ev('a', '0', '3', 10)],
          sourceIds: const ['1|1|m4'],
          staffRhythms: [
            FollowStaffRhythm(sourcePage: 1, staff: 0, status: 'complete', capacity: BeatFraction(4, 1), total: BeatFraction(4, 1), timeSignature: '4/4'),
            FollowStaffRhythm(sourcePage: 1, staff: 1, status: 'incomplete', capacity: BeatFraction(4, 1), total: BeatFraction(3, 1), timeSignature: '4/4'),
          ],
        ),
      ], strict: true);
      expect(t.valid, isFalse);
      final issue = t.errorIssues.single;
      expect((issue.page, issue.staff, issue.measure), (2, 2, 4));
      expect(issue.expected, '4 quarter notes (4/4)');
      expect(issue.recognised, '3 quarter notes');
      expect(issue.exactReason, contains('shorter than the time signature'));
      expect(issue.message, startsWith('Measure 4 (page 2, staff 2): incomplete rhythm'));
      expect(issue.location, 'Page 2 · Staff 2 · Measure 4');
      expect(issue.detailText, contains('Expected duration: 4 quarter notes (4/4)'));
    });

    test('page-level warnings do not block (Flexible); the caller decides Strict', () {
      const page = FollowIssue('Page 2 is not in the digital score; skipped', page: 2);
      final t = ScoreTimeline.build([bar(1, '4/4', [ev('a', '0', '4', 10)])], extraWarnings: const [page]);
      expect(t.valid, isTrue);
      expect(t.warningIssues.single.page, 2);
      final blocked = ScoreTimeline.build([bar(1, '4/4', [ev('a', '0', '4', 10)])], extraErrors: const [page]);
      expect(blocked.valid, isFalse);
      expect(blocked.errors.single, startsWith('Page 2'));
    });
  });

  test('Note Circle: each staff changes at its own onsets (quarters over halves)', () {
    // Upper staff four quarters, lower staff two halves, one 4/4 measure.
    final t = ScoreTimeline.build([
      bar(1, '4/4', [
        for (var k = 0; k < 4; k++) ev('u$k', '$k', '1', 10.0 + 20 * k),
        for (var k = 0; k < 2; k++) ev('l$k', '${2 * k}', '2', 10.0 + 40 * k, staff: 1),
      ], top: 10, bottom: 120),
    ]);
    List<String> active(double q) => t.cursorAt(q, CursorMotion.smooth)!.activeIds..sort();
    expect(active(0), ['0|l0', '0|u0']);
    expect(active(1), ['0|l0', '0|u1']); // upper moved, lower sustained
    expect(active(2), ['0|l1', '0|u2']); // both move
    expect(active(3.5), ['0|l1', '0|u3']);
    // Never a future note: just before beat 2 the third quarter is not active.
    expect(active(2 - 1e-6), ['0|l0', '0|u1']);
    // Vertical Bar: one cursor for both staves at the shared position.
    final c = t.cursorAt(1, CursorMotion.smooth)!;
    expect((c.top, c.bottom), (10, 120));
  });

  test('a silent voice shows its rest; chord members are all active', () {
    final t = ScoreTimeline.build([
      bar(1, '4/4', [
        ev('c1', '0', '4', 10, chord: 'c'),
        ev('c2', '0', '4', 10, chord: 'c'),
        ev('n', '0', '2', 10, staff: 1),
        ev('r', '2', '2', 50, staff: 1, rest: true),
      ]),
    ]);
    final c = t.cursorAt(3, CursorMotion.smooth)!;
    expect(c.activeIds.toSet(), {'0|c1', '0|c2', '0|r'});
    expect(c.restIds, ['0|r']);
  });

  test('cursor style defaults to Vertical Bar', () {
    expect(CursorStyle.parse(null), CursorStyle.verticalBar);
    expect(CursorStyle.parse('noteCircle'), CursorStyle.noteCircle);
    expect(CursorStyle.parse('bogus'), CursorStyle.verticalBar);
    expect([for (final v in CursorStyle.values) v.label], ['Vertical Bar', 'Note Circle']);
  });
}
