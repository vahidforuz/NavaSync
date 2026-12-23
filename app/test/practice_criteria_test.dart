// Step 24.5: selectable evaluation criteria in real-time Guided sessions
// (real metronome, detector, native evaluation and controller; synthetic
// audio, no microphone, no widgets).

import 'dart:convert';

import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/native/library_loader.dart';
import 'package:navasync_app/src/practice/performance_controller.dart';
import 'package:navasync_app/src/practice/practice_models.dart';
import 'package:navasync_app/src/practice/practice_timeline.dart';

import 'support/guided_session.dart';
import 'support/practice_harness.dart';

void main() {
  late bool available;
  setUpAll(() {
    try {
      loadNavaSync();
      available = true;
    } catch (_) {
      available = false;
    }
  });

  bool skip() {
    if (!available) markTestSkipped('libnavasync_c is not built');
    return !available;
  }

  test('default criteria: clipped notes are correct across systems and pages', () async {
    if (skip()) return;
    // Three systems on two pages; every note is released far too early.
    final score = buildScore(measures: 12);
    final clipped = [
      for (final n in exact(buildPracticeTimeline(score, bpm: 200))) PlayedNote(n.midi, n.startQuarters, n.lengthQuarters * .55),
    ];
    final run = await runGuided(score, bpm: 200, played: clipped);
    addTearDown(run.dispose);
    final c = run.c;
    expect(c.phase, PracticePhase.completed, reason: c.notice);
    expect(c.timeline.measures.map((m) => m.system).toSet(), hasLength(3));
    expect(c.timeline.measures.map((m) => m.renderedPage).toSet(), hasLength(2));
    for (var i = 0; i < c.timeline.notes.length; i++) {
      final r = run.result(i);
      expect(r.isFinal, isTrue);
      expect(r.kind, FeedbackKind.correct, reason: 'note $i ${r.pitch} ${r.timing} ${r.timingErrorMs} ${r.reason}');
      expect(r.duration, DurationVerdict.notEvaluated);
    }
    expect(c.summary.overall, 100);
    expect(c.summary.duration.enabled, isFalse);
    expect((jsonDecode(c.export(title: 't').toJson()) as Map)['settings']['criteria']['evaluateDuration'], isFalse);
  });

  test('a sustained note is final before its release and the cursor goes on', () async {
    if (skip()) return;
    final score = buildScore(measures: 4);
    final notes = exact(buildPracticeTimeline(score, bpm: 160));
    // The first note is held for 7 quarters (over the bar line); the notes under it are not played.
    final played = [PlayedNote(notes.first.midi, 0, 7), ...notes.skip(8)];
    double? finalAt;
    final run = await runGuided(score, bpm: 160, played: played, during: (run, o) {
      if (finalAt == null && run.c.results[0]?.isFinal == true) finalAt = o.q;
    });
    addTearDown(run.dispose);
    expect(run.c.phase, PracticePhase.completed);
    expect(finalAt, isNotNull);
    expect(finalAt!, lessThan(4), reason: 'sounding until quarter 6.4');
    expect(run.result(0).kind, FeedbackKind.correct);
    expect(run.c.results.values.where((r) => r.detectedId == run.result(0).detectedId), hasLength(1));
    expect(run.c.extras, isEmpty);
    for (var i = 8; i < 16; i++) {
      expect(run.result(i).kind, FeedbackKind.correct, reason: 'note $i');
    }
  });

  for (final (name, criteria, wrong, off, brief) in const [
    ('pitch only', EvaluationCriteria(evaluateTiming: false), FeedbackKind.incorrect, FeedbackKind.correct, FeedbackKind.correct),
    ('timing only', EvaluationCriteria(evaluatePitch: false), FeedbackKind.correct, FeedbackKind.timing, FeedbackKind.correct),
    ('duration only', EvaluationCriteria(evaluatePitch: false, evaluateTiming: false, evaluateDuration: true),
        FeedbackKind.correct, FeedbackKind.correct, FeedbackKind.timing),
    ('all three', EvaluationCriteria(evaluateDuration: true), FeedbackKind.incorrect, FeedbackKind.timing, FeedbackKind.timing),
  ]) {
    test('$name: each error counts only for its own criterion', () async {
      if (skip()) return;
      final score = buildScore(measures: 4);
      final played = exact(buildPracticeTimeline(score, bpm: 100)).toList();
      played[2] = PlayedNote(played[2].midi + 3, played[2].startQuarters, 1);
      played[6] = PlayedNote(played[6].midi, played[6].startQuarters + .4, .95); // 240 ms late, full length
      played[7] = PlayedNote(played[7].midi, played[7].startQuarters + .38, .9);
      played[10] = PlayedNote(played[10].midi, played[10].startQuarters, .4);
      final run = await runGuided(score, bpm: 100, played: played, settings: PracticeSettings(criteria: criteria));
      addTearDown(run.dispose);
      String why(int i) => 'note $i: ${jsonEncode(run.result(i).toJson())}';
      expect(run.result(2).kind, wrong, reason: why(2));
      expect(run.result(6).kind, off, reason: why(6));
      expect(run.result(10).kind, brief, reason: why(10));
      final s = run.c.summary;
      expect(s.pitch.enabled, criteria.evaluatePitch);
      expect(s.rhythm.enabled, criteria.evaluateTiming);
      expect(s.duration.enabled, criteria.evaluateDuration);
      expect(s.missed + s.extraNotes, 0);
      final parts = [if (s.pitch.enabled) (40, s.pitch), if (s.rhythm.enabled) (30, s.rhythm), if (s.duration.enabled) (10, s.duration)];
      final weight = parts.fold(0, (a, p) => a + p.$1);
      expect(s.overall, closeTo(parts.fold(0.0, (a, p) => a + p.$1 * p.$2.percent) / weight, .02));
    });
  }
}
