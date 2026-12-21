// Step 24 bug fix — Guided Practice regression tests (A–G) on the real stack:
// MetronomeController + native metronome (visual beat) + step 23 detector +
// native evaluation session + PerformanceController, in real time. The
// microphone is replaced by synthetic audio submitted with steady-clock
// timestamps (test/support/practice_harness.dart); it is never opened.
// Pure Dart: no widgets.

import 'dart:async';

import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/metronome/metronome_controller.dart';
import 'package:navasync_app/src/metronome/score_timeline.dart';
import 'package:navasync_app/src/native/library_loader.dart';
import 'package:navasync_app/src/practice/performance_controller.dart';
import 'package:navasync_app/src/practice/practice_models.dart';
import 'package:navasync_app/src/practice/practice_timeline.dart';
import 'package:shared_preferences/shared_preferences.dart';

import 'support/practice_harness.dart';

class _Mem implements PracticeSettingsStore {
  @override
  Future<String?> load() async => null;
  @override
  Future<void> save(String json) async {}
}

/// One observation of the running session (every ~30 ms).
class Obs {
  Obs(this.c, this.m)
    : q = m.heardQuarters,
      phase = c.phase,
      index = c.currentIndex,
      measure = c.currentPracticeMeasure,
      cursor = m.followCursor,
      bpm = m.bpm,
      finals = c.finalCount;
  final PerformanceController c;
  final MetronomeController m;
  final double q;
  final PracticePhase phase;
  final int index, bpm, finals;
  final PracticeMeasure? measure;
  final FollowCursor? cursor;
}

class GuidedRun {
  GuidedRun(this.c, this.m, this.backend, this.obs);
  final PerformanceController c;
  final MetronomeController m;
  final SubmittedAudioBackend backend;
  final List<Obs> obs;

  NoteFeedback result(int i) => c.results[i]!;
  void dispose() {
    c.dispose();
    m.dispose();
  }
}

Future<GuidedRun> runGuided(
  ScoreTimeline score, {
  int bpm = 240,
  int countIn = 1,
  List<PlayedNote> played = const [],
  double? stallAfterMs,
  bool noAudio = false,
  PracticeSettings settings = const PracticeSettings(),
  void Function(MetronomeController m)? setup,
  FutureOr<void> Function(GuidedRun run, Obs o)? during,
  Duration limit = const Duration(seconds: 30),
}) async {
  SharedPreferences.setMockInitialValues({});
  final m = MetronomeController();
  await Future<void>.delayed(const Duration(milliseconds: 50));
  m.timelineBuilder = (_) => score;
  m.change((x) {
    x.bpm = bpm;
    x.countIn = countIn;
    x.visualOnly = true;
    x.followSound = false;
  });
  setup?.call(m);
  late SubmittedAudioBackend backend;
  final c = PerformanceController(
    backend: () => backend = SubmittedAudioBackend(
      played: played,
      metronome: m.ensureNative,
      stallAfterMs: stallAfterMs,
      noAudio: noAudio,
    ),
    clock: MetronomePracticeClock(m),
    timelineFor: (s, {required bpm, required compoundPulse}) => buildPracticeTimeline(
      m.buildTimeline()!,
      bpm: bpm,
      compoundPulse: compoundPulse,
      strict: s.strict,
    ),
    requestMicrophone: () async => true,
    store: _Mem(),
  );
  c.settings = settings;
  c.openPanel();
  await c.start();
  final run = GuidedRun(c, m, backend, []);
  final sw = Stopwatch()..start();
  while (c.active && sw.elapsed < limit) {
    await Future<void>.delayed(const Duration(milliseconds: 30));
    final o = Obs(c, m);
    run.obs.add(o);
    await during?.call(run, o);
  }
  return run;
}

/// Quarter notes 1:1 with the score (each note held 92 % of its value).
List<PlayedNote> exact(PracticeTimeline t) => [
  for (final n in t.notes)
    if (!n.rest && n.midi >= 0) PlayedNote(n.midi, n.onsetQuarters, n.durationQuarters),
];

void main() {
  setUpAll(loadNavaSync);

  test('A — silence: the cursor crosses the system boundary, every note is finalised, the session ends', () async {
    final score = buildScore(measures: 8, unknownPitch: {7});
    final run = await runGuided(score);
    addTearDown(run.dispose);
    final c = run.c;
    expect(c.phase, PracticePhase.completed, reason: 'finishes automatically');
    // Every measure, in order, and both systems were passed through.
    final measures = <int>{for (final o in run.obs) if (o.measure != null) o.measure!.number}.toList();
    expect(measures, [1, 2, 3, 4, 5, 6, 7, 8]);
    expect({for (final o in run.obs) if (o.measure != null) o.measure!.system}, {1, 2});
    // The current note never goes back and never stalls before the end.
    final indexes = [for (final o in run.obs) if (o.phase == PracticePhase.listening) o.index];
    for (var k = 1; k < indexes.length; k++) {
      if (indexes[k] >= 0 && indexes[k - 1] >= 0) expect(indexes[k], greaterThanOrEqualTo(indexes[k - 1]));
    }
    expect(indexes.where((i) => i >= 0).last, greaterThanOrEqualTo(28));
    // Evaluable notes: missed; unsupported events (unknown pitch): not evaluated.
    for (var i = 0; i < c.timeline.notes.length; i++) {
      final n = c.timeline.notes[i];
      final r = run.result(i);
      expect(r.isFinal, isTrue, reason: 'note $i is finalised');
      if (n.measure == 7) {
        expect(r.pitch, PitchVerdict.notEvaluated, reason: 'note $i');
      } else {
        expect(r.pitch, PitchVerdict.missed, reason: 'note $i');
      }
    }
    expect(c.summary.missed, 28);
    expect(c.summary.excluded, 4);
    expect(c.finalCount, c.timeline.noteCount);
    expect(c.pendingCount, 0);
  }, timeout: const Timeout(Duration(seconds: 60)));

  test('B — a correctly timed performance is judged correct note by note', () async {
    final score = buildScore(measures: 8);
    final timeline = buildPracticeTimeline(score, bpm: 240);
    final run = await runGuided(score, played: exact(timeline));
    addTearDown(run.dispose);
    final c = run.c;
    expect(c.phase, PracticePhase.completed);
    for (var i = 0; i < c.timeline.notes.length; i++) {
      expect(run.result(i).pitch, PitchVerdict.correct, reason: 'note $i ${run.result(i).reason}');
    }
    final onTime = c.results.values.where((r) => r.timing == TimingVerdict.onTime).length;
    expect(onTime, greaterThanOrEqualTo(30), reason: 'real-time scheduling allows a little jitter');
    expect(c.summary.correct, 32);
    expect(c.summary.insufficientData, isFalse);
  }, timeout: const Timeout(Duration(seconds: 60)));

  test('C — wrong, missed and late notes are finalised and the cursor keeps moving', () async {
    final score = buildScore(measures: 8);
    final timeline = buildPracticeTimeline(score, bpm: 240);
    final played = <PlayedNote>[];
    for (final p in exact(timeline)) {
      final i = p.startQuarters.round();
      if (i == 5 || i == 21) continue; // missed
      if (i == 9 || i == 25) {
        played.add(PlayedNote(p.midi + 2, p.startQuarters, p.lengthQuarters)); // wrong (a tone higher)
      } else if (i == 13 || i == 29) {
        played.add(PlayedNote(p.midi, p.startQuarters + 0.3, p.lengthQuarters - 0.3)); // late (75 ms)
      } else {
        played.add(p);
      }
    }
    final run = await runGuided(score, played: played);
    addTearDown(run.dispose);
    final c = run.c;
    expect(c.phase, PracticePhase.completed, reason: 'the cursor reached the end');
    expect(run.obs.map((o) => o.measure?.number).whereType<int>().reduce((a, b) => a > b ? a : b), 8);
    for (final i in [5, 21]) {
      expect(run.result(i).pitch, PitchVerdict.missed, reason: 'note $i');
    }
    for (final i in [9, 25]) {
      expect(run.result(i).pitch, PitchVerdict.wrongNote, reason: 'note $i');
    }
    for (final i in [13, 29]) {
      expect(run.result(i).pitch, PitchVerdict.correct, reason: 'note $i');
      expect(run.result(i).timing, anyOf(TimingVerdict.late, TimingVerdict.veryLate), reason: 'note $i ${run.result(i).timingErrorMs}');
    }
    expect(c.finalCount, 32);
    // Earlier verdicts are final while later measures are played.
    final mid = run.obs.firstWhere((o) => (o.measure?.number ?? 0) >= 7);
    expect(mid.finals, greaterThanOrEqualTo(20));
  }, timeout: const Timeout(Duration(seconds: 60)));

  test('D — an incomplete OMR score is handled explicitly and never freezes', () async {
    final score = buildScore(measures: 8, unknownPitch: {2}, estimated: {4}, incomplete: {6}, restMeasures: {3});
    expect(score.valid, isTrue, reason: score.errors.join('; '));
    final run = await runGuided(score);
    addTearDown(run.dispose);
    final c = run.c;
    expect(c.phase, PracticePhase.completed);
    expect(c.pendingCount, 0, reason: 'every event has a final status');
    for (var i = 0; i < c.timeline.notes.length; i++) {
      final n = c.timeline.notes[i];
      if (n.rest) continue;
      final r = run.result(i);
      if (n.measure == 2) {
        expect(r.pitch, PitchVerdict.notEvaluated, reason: 'unknown pitch');
        expect(n.exclusion, 'pitch not recognised');
      } else {
        expect(r.pitch, anyOf(PitchVerdict.missed, PitchVerdict.notEvaluated), reason: 'note $i ${n.exclusion}');
      }
    }
    final rows = Map.fromEntries(c.diagnosticsRows().map((e) => MapEntry(e.$1, e.$2)));
    expect(rows['Skipped (not evaluated)'], contains('pitch not recognised'));
    // The incomplete measure keeps its known duration on the timeline.
    final m6 = c.timeline.measures.firstWhere((m) => m.number == 6);
    final m7 = c.timeline.measures.firstWhere((m) => m.number == 7);
    expect(m7.startQuarters, closeTo(m6.endQuarters, 1e-9));

    // Strict: unreliable measures are not evaluated (never penalised).
    final strict = await runGuided(score, settings: const PracticeSettings(strict: true));
    addTearDown(strict.dispose);
    expect(strict.c.phase, PracticePhase.completed);
    for (var i = 0; i < strict.c.timeline.notes.length; i++) {
      final n = strict.c.timeline.notes[i];
      if (!n.rest && (n.measure == 4 || n.measure == 6)) {
        expect(strict.result(i).pitch, PitchVerdict.notEvaluated, reason: 'note $i (Strict)');
      }
    }
  }, timeout: const Timeout(Duration(seconds: 90)));

  test('E — three systems on two pages: evaluation and rendered cursor stay synchronised', () async {
    final score = buildScore(measures: 12, systemsPerPage: 2);
    final run = await runGuided(score);
    addTearDown(run.dispose);
    final c = run.c;
    expect(c.phase, PracticePhase.completed);
    expect({for (final o in run.obs) if (o.measure != null) o.measure!.system}, {1, 2, 3});
    expect({for (final o in run.obs) if (o.measure != null) o.measure!.renderedPage}, {1, 2});
    var checked = 0;
    for (final o in run.obs) {
      if (o.phase != PracticePhase.listening || o.cursor == null || o.index < 0 || o.measure == null) continue;
      final note = c.timeline.notes[o.index];
      // Same clock, same measure, same page, same rendered note.
      expect(o.measure!.number, o.cursor!.measure, reason: 'q ${o.q}');
      expect(o.measure!.renderedPage, o.cursor!.page, reason: 'q ${o.q}');
      // (In the last 1e-7 quarter of a note the cursor reports no active
      // note, only the onset it stands on.)
      final shown = o.cursor!.activeIds.isEmpty ? o.cursor!.onsetIds : o.cursor!.activeIds;
      expect(shown, contains(note.key), reason: 'q ${o.q}: ${note.key}');
      checked++;
    }
    expect(checked, greaterThan(200));
  }, timeout: const Timeout(Duration(seconds: 60)));

  test('F — tempo: 60 BPM then a change to 65 BPM is followed by every component', () async {
    final score = buildScore(measures: 3, pitches: const [67, 69, 71, 72]);
    final timeline60 = buildPracticeTimeline(score, bpm: 60);
    var changed = false;
    final run = await runGuided(
      score,
      bpm: 60,
      countIn: 0,
      played: exact(timeline60),
      // The tempo trainer is on in the user's settings: it must not change
      // the tempo behind the session's back.
      setup: (m) => m.change((x) {
        x.progressEnabled = true;
        x.progressStart = 60;
        x.progressStep = 5;
        x.progressMeasures = 1;
      }),
      during: (r, o) {
        if (!changed && o.q < 3.9 && o.phase == PracticePhase.listening) expect(o.bpm, 60, reason: 'trainer suspended');
        if (!changed && o.q >= 4.0) {
          changed = true;
          r.m.change((x) => x.bpm = 65); // the supported change (panel BPM)
        }
        if (changed && o.q >= 4.6 && o.phase == PracticePhase.listening) {
          expect(r.m.bpm, 65);
          expect(r.m.ensureNative()!.state().bpm, 65);
          final bpmRow = r.c.diagnosticsRows().firstWhere((e) => e.$1 == 'BPM').$2;
          expect(bpmRow, startsWith('65'));
          expect(r.m.followStatus, startsWith('Performance Evaluation · Measure'));
        }
      },
      limit: const Duration(seconds: 25),
    );
    addTearDown(run.dispose);
    final c = run.c;
    expect(changed, isTrue);
    expect(c.phase, PracticePhase.completed);
    expect(c.bpmUsed, 60);
    expect((c.bpmMin, c.bpmMax), (60, 65));
    for (var i = 0; i < c.timeline.notes.length; i++) {
      expect(run.result(i).pitch, PitchVerdict.correct, reason: 'note $i');
    }
    // After the change, durations are expected at 65 BPM (923 ms per quarter).
    expect(run.result(10).expectedDurationMs, closeTo(60000 / 65, 25));
    // The user's own settings are untouched and the transport is released.
    expect(run.m.progressEnabled, isTrue);
    expect(run.m.owner, isNull);
  }, timeout: const Timeout(Duration(seconds: 60)));

  test('G — results persist across measures, systems and pages and stay visible after the session', () async {
    final score = buildScore(measures: 12, systemsPerPage: 2);
    final firstFinal = <int, NoteFeedback>{};
    final run = await runGuided(
      score,
      during: (r, o) {
        for (final e in r.c.results.entries) {
          if (e.value.isFinal) firstFinal.putIfAbsent(e.key, () => e.value);
        }
        if ((o.measure?.renderedPage ?? 1) == 2) {
          // On page 2: the page-1 results are still there, unchanged.
          for (var i = 0; i < 8; i++) {
            final now = r.c.results[i];
            expect(now?.isFinal, isTrue, reason: 'note $i on page 2');
            expect(now!.pitch, firstFinal[i]!.pitch);
          }
        }
      },
    );
    addTearDown(run.dispose);
    final c = run.c;
    expect(c.phase, PracticePhase.completed);
    expect(c.feedbackVisible, isTrue, reason: 'kept on the score while the panel is open');
    for (final n in c.timeline.notes) {
      expect(c.feedbackForKey(n.key)?.isFinal, isTrue, reason: n.key);
    }
    c.closePanel();
    expect(c.feedbackVisible, isFalse);
    expect(c.results.length, c.timeline.notes.length, reason: 'kept for the report');
  }, timeout: const Timeout(Duration(seconds: 60)));

  test('the session owns the transport: seeking is refused, Stop ends the evaluation', () async {
    final score = buildScore(measures: 8);
    var tried = false;
    final run = await runGuided(
      score,
      during: (r, o) {
        if (!tried && o.phase == PracticePhase.listening && o.q > 2) {
          tried = true;
          final before = r.m.heardQuarters;
          r.m.setStartPosition(20); // e.g. a click on another measure
          r.m.moveMeasure(1);
          r.m.restart();
          expect(r.m.transportNotice, contains('Performance Evaluation controls playback'));
          expect(r.m.running, isTrue);
          expect(r.m.heardQuarters, greaterThanOrEqualTo(before - 1e-9));
          expect(r.c.phase, PracticePhase.listening);
          r.m.stop(); // the metronome's own Stop: ends the evaluation consistently
        }
      },
    );
    addTearDown(run.dispose);
    expect(tried, isTrue);
    expect(run.c.phase, PracticePhase.stopped);
    expect(run.m.running, isFalse);
    expect(run.m.owner, isNull);
    expect(run.c.hasReport, isTrue);
  }, timeout: const Timeout(Duration(seconds: 60)));

  test('a microphone delivering nothing never freezes the session (uncertain, explained)', () async {
    final run = await runGuided(buildScore(measures: 4), noAudio: true);
    addTearDown(run.dispose);
    final c = run.c;
    expect(c.phase, PracticePhase.completed);
    expect(c.summary.uncertain, 16);
    expect(c.results.values.every((r) => r.reason == 'microphone signal lost'), isTrue);
    final stall = run.obs.where((o) => o.phase == PracticePhase.listening).length;
    expect(stall, greaterThan(10));
  }, timeout: const Timeout(Duration(seconds: 60)));
}
