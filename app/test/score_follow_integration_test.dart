// Score follow-along end to end without the GUI: a recognised synthetic scan
// (tests/tools/make_sample.cpp, follow_score.png: treble clef, 4/4, six
// measures with known rhythms), the real C++ engine and Verovio renderer, the
// real native metronome clock (visual only, no audio device) and the
// MetronomeController that drives the cursor overlay. Uses Dart FFI like
// native_engine_test.dart; no widgets are built.
import 'dart:convert';
import 'dart:math' as math;

import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/metronome/metronome_controller.dart';
import 'package:navasync_app/src/metronome/score_timeline.dart';
import 'package:navasync_app/src/models/pipeline.dart';
import 'package:navasync_app/src/models/preview.dart';
import 'package:navasync_app/src/state/app_state.dart';
import 'package:shared_preferences/shared_preferences.dart';

import 'support/fixtures.dart';

Future<void> wait(int ms) => Future<void>.delayed(Duration(milliseconds: ms));

Future<AppState> recognised({void Function(AppState)? before, bool grand = false}) async {
  final fx = await Fixtures.create();
  final s = AppState();
  for (var i = 0; i < 200 && s.engine == null; i++) {
    await wait(10);
  }
  expect(await s.openDocument(grand ? fx.followGrand : fx.followScore, autoImport: false), isTrue,
      reason: s.lastError);
  expect(await s.runCurrentPage(Stage.duration, RunMode.upTo), isTrue, reason: s.lastError);
  before?.call(s);
  expect(await s.generatePreview(), isTrue, reason: s.preview.error);
  await wait(50); // metronome preferences restore
  s.metronome.change((m) {
    m.visualOnly = true; // no audio device needed; the clock is the same
    m.countIn = 0;
  });
  return s;
}

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();
  setUp(() => SharedPreferences.setMockInitialValues({}));

  test('the timeline of the recognised score has exact onsets and rendered positions', () async {
    final s = await recognised();
    final t = s.metronome.buildTimeline()!;
    expect(t.errors, isEmpty);
    expect(t.warnings, isEmpty);
    expect(t.measures.length, 6);
    expect(t.end.value, 24);
    String onsets(int i) => [for (final e in t.measures[i].events) e.onset.toString()].join(' ');
    expect(onsets(0), '0 1 2 3'); // example A
    expect(onsets(1), '0 2 3 7/2'); // example B: half, quarter, two eighths
    expect(onsets(2), '0 0 0 2'); // a three-note chord, then a half note
    expect(onsets(4), '0'); // whole note
    expect(onsets(5), '0 3'); // dotted half, quarter
    expect(t.measures[2].events.where((e) => e.chordId != null).length, 3);
    // Example B at 60 quarter-note BPM.
    final b = t.measures[1];
    expect([for (final e in b.events) t.secondsAt(b.start.value + e.onset.value, 60)], [4, 6, 7, 7.5]);
    // Rendered positions: notes left to right inside their measure.
    for (final m in t.measures) {
      var last = m.input.left;
      for (final e in [...m.events]..sort((a, b) => a.onset.compareTo(b.onset))) {
        expect(e.x, greaterThanOrEqualTo(last - 1e-6), reason: 'measure ${m.number} ${e.id}');
        expect(e.x, lessThan(m.input.right));
        last = e.x;
      }
    }
    // The cursor stands on each note at its onset.
    for (final m in t.measures) {
      for (final e in m.events) {
        final c = t.cursorAt(m.start.value + e.onset.value, CursorMotion.smooth)!;
        expect(c.onsetIds, contains(e.key));
        final xs = [for (final o in m.events.where((o) => o.onset == e.onset)) o.x];
        expect(c.x, closeTo(xs.reduce((a, b) => a + b) / xs.length, 1e-6));
      }
    }
  }, timeout: const Timeout(Duration(minutes: 3)));

  test('Start moves the cursor with the metronome clock; pause, tempo change, stop', () async {
    final s = await recognised();
    final m = s.metronome;
    m.setOperatingMode(true);
    // Selecting Follow Score shows the cursor at the start before playing.
    expect(m.followCursor?.measure, 1);
    expect(m.followCursor?.onsetIds, ['0|N1']);
    m.change((m) => m.bpm = 240); // 4 quarter notes per second
    s.preview.setMode(ScoreMode.recognition);
    final started = DateTime.now();
    m.start();
    expect(m.running, isTrue, reason: m.error);
    expect(s.preview.mode, ScoreMode.digital); // the cursor is drawn there
    expect(m.error, isNull);
    final seen = <int>[];
    final xs = <double>[];
    for (var i = 0; i < 10; i++) {
      await wait(100);
      final c = m.followCursor!;
      if (seen.isEmpty || seen.last != c.measure) seen.add(c.measure);
      xs.add(c.x);
      // The cursor position is the native clock's position.
      expect(c.quarters, m.heardQuarters);
    }
    final elapsed = DateTime.now().difference(started).inMilliseconds / 1000;
    expect(m.heardQuarters, closeTo(elapsed * 4, 0.6));
    expect(seen.first, 1);
    expect(seen.length, greaterThanOrEqualTo(1));
    expect(xs.last, greaterThan(xs.first)); // it moves to the right
    expect(m.followStatus, matches(RegExp(r'^Measure \d — Beat \d of 4$')));

    // Pause: the position holds.
    m.pause();
    await wait(80);
    final held = m.heardQuarters;
    await wait(300);
    expect(m.heardQuarters, closeTo(held, 0.05));
    expect(m.followCursor, isNotNull);
    // Resume continues from there.
    m.resume();
    await wait(300);
    expect(m.heardQuarters, greaterThan(held + 0.5));

    // Tempo change while running: no jump, then the new rate.
    final before = m.heardQuarters;
    m.change((m) => m.bpm = 120); // 2 quarter notes per second
    await wait(60);
    final at = m.heardQuarters;
    expect(at, closeTo(before, 0.6));
    await wait(500);
    expect(m.heardQuarters - at, closeTo(1.0, 0.35));

    // Stop: the cursor returns to the start position and waits there.
    m.stop();
    expect(m.running, isFalse);
    expect(m.followCursor?.measure, 1);
    expect(m.followCursor?.onsetIds, ['0|N1']);
  }, timeout: const Timeout(Duration(minutes: 3)));

  test('measures, systems and digital pages are passed in order to the end', () async {
    // A narrow, short page: Verovio needs several systems and pages.
    final s = await recognised(before: (s) {
      s.preview.setConfig(const RenderConfig(pageWidth: 900, pageHeight: 700));
    });
    final m = s.metronome;
    m.setOperatingMode(true);
    final t = m.followTimeline!;
    expect(t.errors, isEmpty);
    final pages = {for (final x in t.measures) x.renderedPage};
    expect(pages.length, greaterThan(1), reason: 'expected several digital pages');
    final systems = {for (final x in t.measures) '${x.renderedPage}|${x.input.top.round()}'};
    expect(systems.length, greaterThan(pages.length));
    m.change((m) => m.bpm = 300); // 5 quarters per second: 24 quarters in 4.8 s
    m.start();
    final visited = <int>[];
    final visitedPages = <int>[];
    for (var i = 0; i < 120 && m.running; i++) {
      await wait(50);
      final c = m.followCursor;
      if (c == null) continue;
      if (visited.isEmpty || visited.last != c.measure) visited.add(c.measure);
      if (visitedPages.isEmpty || visitedPages.last != c.page) visitedPages.add(c.page);
    }
    expect(m.running, isFalse, reason: 'stops by itself at the end of the score');
    expect(m.completed, isTrue);
    expect(m.followStatus, 'Score complete');
    expect(visited, [1, 2, 3, 4, 5, 6]);
    expect(visitedPages, [for (var p = 1; p <= pages.length; p++) p]);
  }, timeout: const Timeout(Duration(minutes: 3)));

  test('recognition warnings: followed best effort, labelled; strict timing refuses with the reason', () async {
    final s = await recognised();
    // One note fewer in measure 4: an incomplete measure, as OMR warnings do.
    expect(s.musicEdit({'op': 'delete', 'events': ['N14']}), isNotNull, reason: s.correctionMessage);
    expect(await s.generatePreview(), isTrue);
    final m = s.metronome;
    m.setOperatingMode(true);
    m.start();
    expect(m.running, isTrue, reason: m.error);
    expect(m.error, isNull);
    expect(m.followNotice, contains('Best effort in measure 4'));
    expect(m.followTimeline!.measures[3].length.value, 4); // timed from 4/4
    expect(m.followDetails.any((d) => d.contains('Measure 4') && d.contains('incomplete')), isTrue);
    m.stop();
    m.change((m) => m.strictTiming = true);
    m.start();
    expect(m.running, isFalse);
    expect(m.error, startsWith('Follow Score cannot start: Measure 4'));
  }, timeout: const Timeout(Duration(minutes: 3)));

  // Android report: "Follow Score cannot start: Page 2: the recognised notes
  // are unavailable". A draft digital score of all pages contains only the
  // pages recognised up to Durations; the page that is missing must not stop
  // the pages that are present from being followed (Flexible), and Strict
  // validation must name the page and the exact reason.
  test('draft score with an unrecognised page: Flexible follows, Strict explains', () async {
    final fx = await Fixtures.create();
    final s = AppState();
    for (var i = 0; i < 200 && s.engine == null; i++) {
      await wait(10);
    }
    if (!s.engine!.pdfSupported) return;
    expect(await s.openDocument(fx.multiPagePdf, autoImport: false), isTrue, reason: s.lastError);
    expect(s.pageCount, 2);
    // Only page 1 is recognised up to Durations.
    expect(await s.runStages(RunPlan([0], Stage.duration, RunMode.upTo, 'page 1')), isTrue,
        reason: s.lastError);
    expect(await s.generatePreview(), isTrue, reason: s.preview.error);
    expect(s.preview.result!.scope, -1);
    await wait(50);
    final m = s.metronome;
    m.change((m) {
      m.visualOnly = true;
      m.countIn = 0;
    });
    m.setOperatingMode(true);
    expect(m.followValidation, FollowValidation.flexible); // the default
    m.start();
    expect(m.error, isNull);
    expect(m.running, isTrue);
    expect(m.followNotice, contains('Page 2 not fully followed'));
    final page2 = m.followIssues.where((i) => i.page == 2 && i.measure == null).single;
    expect(page2.exactReason, contains('run recognition up to Durations'));
    expect(m.followErrorCount, 0);
    m.stop();

    m.setFollowValidation(FollowValidation.strict);
    m.start();
    expect(m.running, isFalse);
    expect(m.error, startsWith('Follow Score cannot start: Page 2 is not in the digital score'));
    expect(m.followErrorCount, greaterThan(0));
    expect(m.followIssues.first.page, 2);
    m.setFollowValidation(FollowValidation.flexible);
    expect(m.error, isNull);
    s.dispose();
  }, timeout: const Timeout(Duration(minutes: 3)));

  test('Start Metronome Here uses the selected note onset; count-in waits there', () async {
    final s = await recognised();
    final m = s.metronome;
    m.change((m) {
      m.bpm = 60;
      m.countIn = 1;
    });
    final t = m.buildTimeline()!;
    final target = t.measures[1].events.firstWhere((e) => e.onset == BeatFraction(2, 1));
    m.startAtEvent(target.id, target.renderedPage);
    expect(m.running, isTrue, reason: m.error);
    expect(m.startQuarters, 6); // measure 2 starts at 4, the quarter note at 2
    await wait(150);
    expect(m.countingIn, isTrue);
    expect(m.followCursor?.onsetIds, [target.key]); // waits on the note
    expect(m.followStatus, 'Count-in');
    m.stop();
    expect(m.followCursor?.onsetIds, [target.key]);
  }, timeout: const Timeout(Duration(minutes: 3)));

  test('Independent mode removes the cursor and keeps the settings', () async {
    final s = await recognised();
    final m = s.metronome;
    m.change((m) => m.bpm = 97);
    m.setOperatingMode(true);
    expect(m.followCursor, isNotNull);
    m.setOperatingMode(false);
    expect(m.followCursor, isNull);
    expect(m.followStatus, '');
    m.start();
    expect(m.running, isTrue);
    await wait(150);
    expect(m.serial, greaterThan(0)); // beats still tick
    m.stop();
    expect(m.bpm, 97);
  }, timeout: const Timeout(Duration(minutes: 3)));

  group('cursor styles', () {
    test('grand staff: each staff region belongs to its own staff; the bar covers the system', () async {
      final s = await recognised(grand: true);
      final m = s.metronome;
      // Every rendered staff region maps to its own scanned staff.
      final slots = s.staffSlots(1);
      expect({for (final x in slots) x.staffIndex}, {0, 1, 2, 3});
      final t = m.buildTimeline()!;
      expect(t.errors, isEmpty);
      expect(t.warnings, isEmpty);
      expect(t.measures.length, 4);
      for (final x in t.measures) {
        final staves = {for (final e in x.events) e.staff};
        expect(staves.length, 2, reason: 'measure ${x.number} holds both staves');
        // The measure region spans both staves (the bar's extent).
        final regions = slots.where((sl) => x.input.sourceIds.contains('${sl.sourcePage}|${sl.staffIndex}|${sl.measureId}'));
        expect(regions.length, 2);
        expect(x.input.top, closeTo(regions.map((r) => r.top).reduce(math.min), 1e-6));
        expect(x.input.bottom, closeTo(regions.map((r) => r.bottom).reduce(math.max), 1e-6));
        expect(x.input.staffSpace, greaterThan(0));
        for (final e in x.events) {
          expect(e.top, greaterThanOrEqualTo(x.input.top - 4 * x.input.staffSpace));
          expect(e.bottom, lessThanOrEqualTo(x.input.bottom + 4 * x.input.staffSpace));
        }
      }
      // Measure 1: upper four quarters, lower two halves (Note Circle).
      final upper = t.measures[0].events.where((e) => e.staff == 0).map((e) => e.key).toList();
      final lower = t.measures[0].events.where((e) => e.staff == 1).map((e) => e.key).toList();
      for (var beat = 0; beat < 4; beat++) {
        final c = t.cursorAt(beat + .5, CursorMotion.smooth)!;
        expect(c.activeIds.toSet(), {upper[beat], lower[beat ~/ 2]}, reason: 'beat ${beat + 1}');
      }
      // Measure 2: a three-note chord in the upper staff, all active together.
      final chord = t.measures[1].events.where((e) => e.chordId != null).map((e) => e.key).toSet();
      expect(chord.length, 3);
      expect(t.cursorAt(4.5, CursorMotion.smooth)!.activeIds.toSet().containsAll(chord), isTrue);
    }, timeout: const Timeout(Duration(minutes: 3)));

    test('single staff: the bar covers only that staff', () async {
      final s = await recognised();
      final t = s.metronome.buildTimeline()!;
      final slot = s.staffSlots(1).firstWhere((sl) => sl.musicXmlMeasureId == 'P1-m1');
      expect(t.measures.first.input.top, slot.top);
      expect(t.measures.first.input.bottom, slot.bottom);
    }, timeout: const Timeout(Duration(minutes: 3)));

    test('switching style while running changes only the drawing', () async {
      final s = await recognised(grand: true);
      final m = s.metronome;
      expect(m.cursorStyle, CursorStyle.verticalBar); // default for new users
      m.setOperatingMode(true);
      m.change((m) => m.bpm = 120);
      m.start();
      expect(m.running, isTrue, reason: m.error);
      await wait(400);
      final page = s.preview.page;
      final serial = m.serial;
      final before = m.heardQuarters;
      m.setCursorAppearance(style: CursorStyle.noteCircle, thickness: 5, circle: 1.4, opacity: .4, color: 0xffd32f2f);
      expect(m.running, isTrue);
      expect(m.cursorStyle, CursorStyle.noteCircle);
      await wait(300);
      expect(m.heardQuarters, greaterThan(before)); // the timeline went on
      expect(m.heardQuarters - before, closeTo(0.6, 0.35)); // at 2 quarters per second
      expect(m.serial, greaterThan(serial)); // clicks continue
      expect(m.bpm, 120);
      expect(s.preview.page, page);
      m.setCursorAppearance(style: CursorStyle.verticalBar);
      await wait(100);
      expect(m.running, isTrue);
      expect(m.followCursor, isNotNull);
      m.stop();
    }, timeout: const Timeout(Duration(minutes: 3)));

    test('style and appearance are saved and restored without starting', () async {
      SharedPreferences.setMockInitialValues({
        'navasync.metronome.v1': jsonEncode({
          'cursorStyle': 'noteCircle',
          'barThickness': 6.5,
          'circleScale': 1.5,
          'highlightOpacity': .4,
          'cursorColorValue': 0xff388e3c,
          'followScore': true,
          'bpm': 88,
        }),
      });
      final m = MetronomeController();
      await wait(100);
      expect(m.cursorStyle, CursorStyle.noteCircle);
      expect(m.barThickness, 6.5);
      expect(m.circleScale, 1.5);
      expect(m.highlightOpacity, .4);
      expect(m.cursorColorValue, 0xff388e3c);
      expect(m.followScore, isTrue);
      expect(m.running, isFalse);
      // Out-of-range values are clamped; changes are written back.
      m.setCursorAppearance(thickness: 99, style: CursorStyle.verticalBar);
      expect(m.barThickness, MetronomeController.barThicknessRange.$2);
      await wait(400);
      final saved = jsonDecode((await SharedPreferences.getInstance()).getString('navasync.metronome.v1')!)
          as Map<String, dynamic>;
      expect(saved['cursorStyle'], 'verticalBar');
      expect(saved['barThickness'], MetronomeController.barThicknessRange.$2);
      expect(saved['circleScale'], 1.5);
      m.dispose();
    }, timeout: const Timeout(Duration(minutes: 3)));
  });
}
