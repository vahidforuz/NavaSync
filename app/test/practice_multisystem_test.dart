// Step 24 bug fix — Performance Evaluation across musical systems and pages.
// A score of 3 systems × 2 staves (12 measures, 4 per system, 2 systems per
// rendered page), with staff numbers given the way the recognition gives
// them (by position on the scanned page: 0/1, 2/3, 4/5). Real-time sessions
// on the real native metronome, detector and evaluator with synthetic audio
// (support/guided_session.dart); the microphone is never opened. Pure Dart.

import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/metronome/score_timeline.dart';
import 'package:navasync_app/src/native/library_loader.dart';
import 'package:navasync_app/src/practice/performance_controller.dart';
import 'package:navasync_app/src/practice/practice_models.dart';
import 'package:navasync_app/src/practice/practice_timeline.dart';

import 'support/guided_session.dart';
import 'support/practice_harness.dart';

ScoreTimeline piano({bool scannedPages = false, Set<int> unknownPitch = const {}, Set<int> estimated = const {}, Set<int> incomplete = const {}}) =>
    buildScore(
      measures: 12,
      systemsPerPage: 2,
      staves: 2,
      scannedPages: scannedPages,
      unknownPitch: unknownPitch,
      estimated: estimated,
      incomplete: incomplete,
    );

/// Every expected note is a rendered note of the follow timeline, on the
/// page and system of its measure, with a unique stable key.
void expectMapped(PerformanceController c, ScoreTimeline score) {
  final events = <String, (FollowEvent, FollowMeasure)>{
    for (final m in score.measures)
      for (final e in m.events) e.key: (e, m),
  };
  final keys = <String>{};
  for (final n in c.timeline.notes) {
    expect(keys.add(n.key), isTrue, reason: 'unique key ${n.key}');
    final hit = events[n.key];
    expect(hit, isNotNull, reason: '${n.key} is a rendered note');
    final pm = c.measureOf(n)!;
    expect(hit!.$2.number, pm.number);
    expect(hit.$2.renderedPage, pm.renderedPage);
  }
  // The overlay finds a box for every note of every page.
  for (final page in {for (final m in c.timeline.measures) m.renderedPage}) {
    final boxes = {for (final m in score.measures.where((m) => m.renderedPage == page)) for (final e in m.events) e.key};
    c.reportOverlayMapping(page, boxes.contains);
    expect(c.overlayMapping[page]!.missing, isEmpty, reason: 'page $page');
  }
}

/// During the session: no note the cursor has passed is ever blank.
void expectNeverBlank(GuidedRun r, Obs o) {
  if (o.phase != PracticePhase.listening) return;
  for (var i = 0; i < r.c.timeline.notes.length; i++) {
    if (r.c.timeline.notes[i].rest || !r.c.passed(i)) continue;
    expect(r.c.overlayKind(i), isNotNull, reason: 'note $i passed at q ${o.q}');
  }
}

Map<String, String> rows(PerformanceController c) => {for (final r in c.diagnosticsRows()) r.$1: r.$2};

void main() {
  setUpAll(loadNavaSync);

  test('the selected staff is the same line in every system (no confusion of system 2 with staff 2)', () {
    final score = piano();
    final treble = buildPracticeTimeline(score, bpm: 120);
    expect(treble.staff, 0);
    expect(treble.notes.length, 48);
    expect({for (final n in treble.notes) n.measure}, {for (var m = 1; m <= 12; m++) m});
    expect(treble.notes.every((n) => !n.key.contains('s1e')), isTrue);
    final bass = buildPracticeTimeline(score, bpm: 120, scope: const PracticeScope(staff: 1, voice: 1));
    expect(bass.notes.length, 24);
    expect(bass.notes.every((n) => n.key.contains('s1e')), isTrue);
    expect({for (final n in bass.notes) n.measure}, {for (var m = 1; m <= 12; m++) m});
    // One scan per page (staff numbers restart on each scanned page).
    final scanned = buildPracticeTimeline(piano(scannedPages: true), bpm: 120);
    expect(scanned.notes.length, 48);
    expect({for (final n in scanned.notes) n.key.split('|').first}, {'0', '1'});
    // Systems and pages of the practice measures.
    expect([for (final m in treble.measures) m.system], [1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3]);
    expect([for (final m in treble.measures) m.renderedPage], [1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2]);
  });

  test('A — silence: every evaluable note of systems 1, 2 and 3 is missed', () async {
    final score = piano();
    final run = await runGuided(score, during: expectNeverBlank);
    addTearDown(run.dispose);
    final c = run.c;
    expect(c.phase, PracticePhase.completed);
    expectMapped(c, score);
    for (var i = 0; i < c.timeline.notes.length; i++) {
      expect(run.result(i).isFinal, isTrue, reason: 'note $i');
      expect(run.result(i).pitch, PitchVerdict.missed, reason: 'note $i ${c.timeline.notes[i].key}');
    }
    final systems = c.perSystem();
    expect([for (final x in systems) (x.system, x.page, x.expected, x.finals)], [(1, 1, 16, 16), (2, 1, 16, 16), (3, 2, 16, 16)]);
    final d = rows(c);
    expect(d['System 2 (page 1)'], '16 notes · 16 final');
    expect(d['System 3 (page 2)'], '16 notes · 16 final');
    expect(d['Overlay mapping'], contains('page 2: all 16 notes mapped'));
  }, timeout: const Timeout(Duration(seconds: 60)));

  test('B — a correct performance is correct in every system (one scan per page)', () async {
    final score = piano(scannedPages: true);
    final timeline = buildPracticeTimeline(score, bpm: 240);
    final run = await runGuided(score, played: exact(timeline), during: expectNeverBlank);
    addTearDown(run.dispose);
    final c = run.c;
    expect(c.phase, PracticePhase.completed);
    expectMapped(c, score);
    for (var i = 0; i < c.timeline.notes.length; i++) {
      expect(run.result(i).pitch, PitchVerdict.correct, reason: 'note $i ${c.timeline.notes[i].key}');
    }
    expect([for (final x in c.perSystem()) x.finals], [16, 16, 16]);
  }, timeout: const Timeout(Duration(seconds: 60)));

  test('C — wrong notes in systems 2 and 3 are judged there and mapped to those notes', () async {
    final score = piano();
    final timeline = buildPracticeTimeline(score, bpm: 240);
    // Wrong (three semitones lower, unlike either neighbour, so the attack is
    // a pitch change): the 2nd note of measures 6 and 11.
    final wrong = {for (final n in timeline.notes) if ((n.measure == 6 || n.measure == 11) && n.key.endsWith('e1')) n.key};
    expect(wrong.length, 2);
    final played = [
      for (final n in timeline.notes)
        PlayedNote(wrong.contains(n.key) ? n.midi - 3 : n.midi, n.onsetQuarters, n.durationQuarters),
    ];
    final run = await runGuided(score, played: played, during: expectNeverBlank);
    addTearDown(run.dispose);
    final c = run.c;
    expect(c.phase, PracticePhase.completed);
    for (var i = 0; i < c.timeline.notes.length; i++) {
      final n = c.timeline.notes[i];
      final r = run.result(i);
      if (wrong.contains(n.key)) {
        expect(r.pitch, PitchVerdict.wrongNote, reason: n.key);
        expect(r.kind, FeedbackKind.incorrect);
        expect(c.feedbackForKey(n.key)?.pitch, PitchVerdict.wrongNote, reason: 'found by its rendered key');
        expect(c.measureOf(n)!.system, n.measure == 6 ? 2 : 3);
      } else {
        expect(r.pitch, PitchVerdict.correct, reason: n.key);
      }
    }
  }, timeout: const Timeout(Duration(seconds: 60)));

  test('D — pause and resume in system 2 keep every result and evaluation continues', () async {
    final score = piano();
    final timeline = buildPracticeTimeline(score, bpm: 240);
    Map<int, PitchVerdict>? before;
    var resumed = false;
    final run = await runGuided(
      score,
      played: exact(timeline),
      during: (r, o) async {
        expectNeverBlank(r, o);
        if (before == null && o.q >= 22 && o.phase == PracticePhase.listening) {
          r.c.pause();
          await Future<void>.delayed(const Duration(milliseconds: 300));
          before = {for (final e in r.c.results.entries) if (e.value.isFinal) e.key: e.value.pitch};
          await Future<void>.delayed(const Duration(milliseconds: 1200));
          r.c.poll();
          expect(r.c.phase, PracticePhase.paused);
          final during = {for (final e in r.c.results.entries) if (e.value.isFinal) e.key: e.value.pitch};
          expect(during, before, reason: 'nothing changes or disappears while paused');
          r.c.resume();
          resumed = true;
        }
      },
    );
    addTearDown(run.dispose);
    final c = run.c;
    expect(resumed, isTrue);
    expect(before!.length, greaterThanOrEqualTo(20), reason: 'system 1 and part of system 2 were final');
    expect(c.phase, PracticePhase.completed);
    for (final e in before!.entries) {
      expect(run.result(e.key).pitch, e.value, reason: 'kept after resume: note ${e.key}');
    }
    for (var i = 0; i < c.timeline.notes.length; i++) {
      expect(run.result(i).pitch, PitchVerdict.correct, reason: 'note $i');
    }
  }, timeout: const Timeout(Duration(seconds: 60)));

  test('E — evaluation continues across the page boundary; cursor and evaluation agree', () async {
    final score = piano();
    var checked = 0;
    final run = await runGuided(
      score,
      during: (r, o) {
        expectNeverBlank(r, o);
        if (o.phase != PracticePhase.listening || o.measure == null || o.cursor == null) return;
        expect(o.measure!.renderedPage, o.cursor!.page);
        expect(o.measure!.number, o.cursor!.measure);
        checked++;
      },
    );
    addTearDown(run.dispose);
    final c = run.c;
    expect(c.phase, PracticePhase.completed);
    expect({for (final o in run.obs) if (o.measure != null) o.measure!.renderedPage}, {1, 2});
    expect(checked, greaterThan(200));
    final page2 = [for (var i = 0; i < c.timeline.notes.length; i++) if (c.measureOf(c.timeline.notes[i])!.renderedPage == 2) i];
    expect(page2.length, 16);
    expect(page2.every((i) => run.result(i).isFinal), isTrue);
  }, timeout: const Timeout(Duration(seconds: 60)));

  test('F — Staff 2 selected: the lower staff of every system is evaluated', () async {
    final score = piano();
    final bassPlan = buildPracticeTimeline(score, bpm: 240, scope: const PracticeScope(staff: 1, voice: 1));
    final run = await runGuided(
      score,
      played: exact(bassPlan),
      settings: const PracticeSettings().copyWith(staff: 1, voice: 1),
      during: expectNeverBlank,
    );
    addTearDown(run.dispose);
    final c = run.c;
    expect(c.phase, PracticePhase.completed);
    expect(c.timeline.staff, 1);
    expect(c.timeline.notes.length, 24);
    expect({for (final n in c.timeline.notes) c.measureOf(n)!.system}, {1, 2, 3});
    for (var i = 0; i < c.timeline.notes.length; i++) {
      expect(run.result(i).pitch, PitchVerdict.correct, reason: c.timeline.notes[i].key);
    }
    expect(rows(c)['Staff / voice'], 'staff 2 of each system, voice 1');
  }, timeout: const Timeout(Duration(seconds: 60)));

  test('G — incomplete recognition in systems 2 and 3 is reported, never silently ignored', () async {
    final score = piano(unknownPitch: {6}, estimated: {10}, incomplete: {11});
    final run = await runGuided(score, during: expectNeverBlank);
    addTearDown(run.dispose);
    final c = run.c;
    expect(c.phase, PracticePhase.completed);
    expect(c.pendingCount, 0);
    for (var i = 0; i < c.timeline.notes.length; i++) {
      final n = c.timeline.notes[i];
      final r = run.result(i);
      expect(r.isFinal, isTrue, reason: n.key);
      if (n.measure == 6) {
        expect(r.pitch, PitchVerdict.notEvaluated, reason: n.key);
        expect(c.overlayKind(i), FeedbackKind.notEvaluated);
      } else {
        expect(r.pitch, anyOf(PitchVerdict.missed, PitchVerdict.notEvaluated), reason: '${n.key} ${n.exclusion}');
      }
    }
    expect(rows(c)['Skipped (not evaluated)'], contains('pitch not recognised'));
    expect(c.timeline.measures.where((m) => m.number == 11).single.lengthQuarters, 4, reason: 'kept at its meter');
  }, timeout: const Timeout(Duration(seconds: 60)));
}
