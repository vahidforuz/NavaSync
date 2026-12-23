// Step 24.12: the Performance Evaluation lifecycle with a scripted backend
// and clock (no microphone, no native library, no widgets).

import 'package:flutter/material.dart' show Brightness, Color, Icons;
import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/metronome/metronome_controller.dart';
import 'package:navasync_app/src/metronome/score_timeline.dart';
import 'package:navasync_app/src/pitch/pitch_models.dart';
import 'package:navasync_app/src/practice/performance_controller.dart';
import 'package:navasync_app/src/practice/practice_engine.dart';
import 'package:navasync_app/src/practice/practice_models.dart';
import 'package:navasync_app/src/practice/practice_timeline.dart';
import 'package:navasync_app/src/preview/svg_scene.dart' show neutralInk;
import 'package:navasync_app/src/ui/practice/performance_overlay.dart';

class FakeBackend implements PracticeBackend {
  bool supported = true;
  Object? startError;
  int prepared = 0, started = 0, stopped = 0, released = 0, disposed = 0;
  PracticeSettings? settings;
  PracticeTimeline? timeline;
  CaptureStatus capture = CaptureStatus.running;
  final List<NoteFeedback> pending = [];
  int revision = 0;
  bool summaryAvailable = true;

  void verdict(int index, PitchVerdict pitch, {bool isFinal = true}) {
    pending.add(NoteFeedback(
      index: index,
      isFinal: isFinal,
      pitch: pitch,
      timing: TimingVerdict.onTime,
      intonation: IntonationVerdict.good,
      duration: DurationVerdict.correct,
      revision: ++revision,
    ));
  }

  @override
  bool get captureSupported => supported;
  @override
  String get lastError => '';
  @override
  void prepare(PracticeTimeline t, PracticeSettings s, Object? metronome) {
    prepared++;
    timeline = t;
    settings = s;
  }

  @override
  void start() {
    if (startError != null) throw startError!;
    started++;
  }

  @override
  void stop() => stopped++;
  @override
  PracticeLiveState state() => PracticeLiveState(active: true, capture: capture, currentIndex: 1);
  @override
  List<NoteFeedback> readResults(int afterRevision) {
    final out = pending.where((r) => r.revision > afterRevision).toList();
    return out;
  }

  @override
  List<ExtraNoteRecord> readExtras() => const [];
  @override
  PerformanceSummary summary() => PerformanceSummary({
    'available': summaryAvailable,
    'insufficient_data': false,
    'overall': 87.5,
    'measures': [
      {'number': 2, 'wrong': 2, 'evaluated': 2},
      {'number': 1, 'late': 1, 'evaluated': 2},
    ],
  });
  @override
  LiveNote? liveNote() => const LiveNote(midi: 62, frequencyHz: 293.7, cents: 3, confidence: .95);
  @override
  void release() => released++;
  @override
  void dispose() => disposed++;
}

class FakeClock implements PracticeClock {
  bool runningNow = false, pausedNow = false, countingNow = false;
  double pos = 0;
  String? startError;
  int starts = 0, stops = 0;
  double? startedFrom;

  @override
  Object? get nativeHandle => null;
  @override
  String get sourceLabel => 'test clock';
  TransportOwner? owner;
  @override
  void claim(TransportOwner o) => owner = o;
  @override
  void release(TransportOwner o) {
    if (identical(owner, o)) owner = null;
  }
  @override
  bool get running => runningNow;
  @override
  bool get paused => pausedNow;
  @override
  bool get countingIn => countingNow;
  @override
  bool get completed => false;
  @override
  double get position => pos;
  @override
  int get bpm => 90;
  @override
  bool get compoundPulse => false;
  @override
  String? startFollow(double fromQuarters) {
    if (startError != null) return startError;
    starts++;
    startedFrom = fromQuarters;
    runningNow = true;
    countingNow = true;
    pos = fromQuarters;
    return null;
  }

  @override
  void pause() => pausedNow = true;
  @override
  void resume() => pausedNow = false;
  @override
  void stop() {
    stops++;
    runningNow = false;
    pausedNow = false;
  }
}

class MemoryStore implements PracticeSettingsStore {
  String? saved;
  @override
  Future<String?> load() async => saved;
  @override
  Future<void> save(String json) async => saved = json;
}

PracticeTimeline twoMeasures(PracticeSettings s, {required int bpm, required bool compoundPulse}) {
  FollowEvent n(String id, String onset, int midi) => FollowEvent(
    id: id,
    part: 'P1',
    staff: 0,
    voice: 1,
    onset: BeatFraction.parse(onset)!,
    duration: BeatFraction(2, 1),
    renderedPage: 1,
    x: 10,
    top: 0,
    bottom: 10,
    isRest: false,
    midi: midi,
    pitchStatus: 'resolved',
  );
  FollowMeasureInput m(int number, List<FollowEvent> e) => FollowMeasureInput(
    number: number,
    numerator: 4,
    denominator: 4,
    capacity: BeatFraction(4, 1),
    actual: BeatFraction(4, 1),
    pickup: false,
    rhythmStatus: 'complete',
    renderedPage: 1,
    left: 0,
    right: 100,
    top: 0,
    bottom: 10,
    events: e,
    sourceIds: ['m$number'],
  );
  final t = ScoreTimeline.build([
    m(1, [n('a', '0', 60), n('b', '2', 62)]),
    m(2, [n('c', '0', 64), n('d', '2', 65)]),
    m(3, [n('e', '0', 67), n('f', '2', 69)]),
  ]);
  return buildPracticeTimeline(
    t,
    bpm: bpm,
    scope: s.scope == PracticeScopeKind.measures ? PracticeScope(fromMeasure: s.fromMeasure, toMeasure: s.toMeasure) : const PracticeScope(),
  );
}

void main() {
  late FakeBackend backend;
  late FakeClock clock;
  late MemoryStore store;
  late List<bool> locks;
  var allowMic = true;
  var scoreCurrent = true;

  PerformanceController make() => PerformanceController(
    backend: () => backend,
    clock: clock,
    timelineFor: twoMeasures,
    requestMicrophone: () async => allowMic,
    scoreStillCurrent: () => scoreCurrent,
    onLockChanged: locks.add,
    store: store,
    pollInterval: const Duration(days: 1), // polled by hand
  );

  setUp(() {
    backend = FakeBackend();
    clock = FakeClock();
    store = MemoryStore();
    locks = [];
    allowMic = true;
    scoreCurrent = true;
  });

  test('start → count-in → listening → completed at the end of the range', () async {
    final c = make();
    addTearDown(c.dispose);
    await c.start();
    expect(c.phase, PracticePhase.countIn);
    expect(c.microphoneOn, isTrue);
    expect(backend.prepared, 1);
    expect(backend.started, 1);
    expect(backend.timeline!.evaluableCount, 6);
    expect(backend.settings!.mode, PracticeMode.guided);
    expect(clock.startedFrom, 0);
    expect(locks, [true]);
    clock.countingNow = false;
    clock.pos = 1;
    backend.verdict(0, PitchVerdict.correct, isFinal: false);
    c.poll();
    expect(c.phase, PracticePhase.listening);
    expect(c.results[0]!.isFinal, isFalse);
    expect(c.liveNote!.midi, 62);
    expect(c.currentMeasure, 1);
    expect(c.feedbackForKey('0|a')!.pitch, PitchVerdict.correct);
    backend.verdict(0, PitchVerdict.correct); // provisional → final
    backend.verdict(1, PitchVerdict.wrongNote);
    clock.pos = 12;
    c.poll();
    expect(c.phase, PracticePhase.completed);
    expect(c.results[0]!.isFinal, isTrue);
    expect(c.results[1]!.pitch, PitchVerdict.wrongNote);
    expect(backend.stopped, 1);
    expect(backend.released, 1);
    expect(clock.stops, greaterThan(0));
    expect(c.hasReport, isTrue);
    expect(c.reportOpen, isTrue);
    expect(c.microphoneOn, isFalse);
    expect(locks, [true, false]);
    // Most difficult measures first, as one short range.
    expect(c.difficultRange(), (1, 2));
  });

  test('no duplicate sessions; pause and resume keep the session', () async {
    final c = make();
    addTearDown(c.dispose);
    await c.start();
    await c.start();
    expect(backend.started, 1);
    clock.countingNow = false;
    c.poll();
    c.pause();
    expect(c.phase, PracticePhase.paused);
    expect(clock.pausedNow, isTrue);
    c.poll();
    expect(c.phase, PracticePhase.paused, reason: 'a paused clock does not end the session');
    c.resume();
    expect(c.phase, PracticePhase.listening);
    c.stop();
    expect(c.phase, PracticePhase.stopped);
    expect(backend.released, 1);
  });

  test('permission denied, unsupported capture, microphone and clock failures', () async {
    allowMic = false;
    var c = make();
    await c.start();
    expect(c.phase, PracticePhase.error);
    expect(c.error, contains('denied'));
    expect(backend.started, 0);
    expect(locks.last, isFalse);
    c.dispose();

    allowMic = true;
    backend.supported = false;
    c = make();
    await c.start();
    expect(c.error, contains('not supported'));
    c.dispose();

    backend = FakeBackend()..startError = StateError('device busy');
    c = make();
    await c.start();
    expect(c.error, contains('device busy'));
    expect(backend.released, 1, reason: 'resources are released after a failure');
    c.dispose();

    backend = FakeBackend();
    clock.startError = 'Follow Score cannot start: measure 2 is invalid';
    c = make();
    await c.start();
    expect(c.error, contains('measure 2'));
    expect(backend.released, 1);
    c.dispose();
  });

  test('a score change, an interruption or the background stop the session', () async {
    var c = make();
    await c.start();
    scoreCurrent = false;
    c.poll();
    expect(c.phase, PracticePhase.stopped);
    expect(c.notice, contains('score changed'));
    c.dispose();

    scoreCurrent = true;
    backend = FakeBackend();
    c = make();
    await c.start();
    backend.capture = CaptureStatus.interrupted;
    c.poll();
    expect(c.phase, PracticePhase.stopped);
    expect(c.notice, contains('interrupted'));
    c.dispose();

    backend = FakeBackend();
    c = make();
    await c.start();
    c.interrupt('Stopped: the app went to the background.');
    expect(c.phase, PracticePhase.stopped);
    expect(backend.released, 1);
    c.dispose();
  });

  test('an outdated score never starts', () async {
    scoreCurrent = false;
    final c = make();
    addTearDown(c.dispose);
    await c.start();
    expect(c.phase, PracticePhase.error);
    expect(c.error, contains('outdated'));
    expect(backend.prepared, 0);
  });

  test('settings: fixed during a session, persisted, presets; retry passage', () async {
    final c = make();
    addTearDown(c.dispose);
    c.setPreset(PracticePreset.beginner);
    await Future<void>.delayed(Duration.zero);
    expect(store.saved, contains('"preset":"beginner"'));
    await c.start();
    c.updateSettings(c.settings.copyWith(strict: true));
    expect(c.settings.strict, isFalse, reason: 'configuration is fixed while evaluating');
    c.setAdvanced(true);
    expect(c.settings.advanced, isTrue, reason: 'the view can change at any time');
    c.stop();
    await c.retryMeasures(2, 3);
    expect(c.settings.scope, PracticeScopeKind.measures);
    expect(clock.startedFrom, 4);
    expect(backend.timeline!.notes.first.measure, 2);
    c.stop();

    // A new controller restores the saved settings.
    final again = make();
    addTearDown(again.dispose);
    await Future<void>.delayed(Duration.zero);
    expect(again.settings.preset, PracticePreset.beginner);
  });

  test('criteria: independent, persisted, restored to default, none never starts', () async {
    final c = make();
    addTearDown(c.dispose);
    expect(c.settings.criteria, EvaluationCriteria.defaults);
    c.setCriterion(EvaluationCriterion.duration, true);
    c.setCriterion(EvaluationCriterion.pitch, false);
    expect(c.settings.criteria.label, 'Timing + Duration');
    await Future<void>.delayed(Duration.zero);
    final again = make();
    addTearDown(again.dispose);
    await Future<void>.delayed(Duration.zero);
    expect(again.settings.criteria.label, 'Timing + Duration', reason: 'restored when reopened');

    c.setCriterion(EvaluationCriterion.timing, false);
    c.setCriterion(EvaluationCriterion.duration, false);
    expect(c.criteriaProblem, isNotNull);
    await c.start();
    expect(c.active, isFalse);
    expect(c.error, contains('at least one'));
    expect(backend.prepared, 0);
    expect(clock.starts, 0);
    c.restoreDefaultCriteria();
    expect(c.error, isNull);
    expect(c.settings.criteria, EvaluationCriteria.defaults);
    await c.start();
    expect(c.active, isTrue);
  });

  test('criteria are captured at the start and describe the results until the next session', () async {
    final c = make();
    addTearDown(c.dispose);
    await c.start();
    expect(backend.settings!.criteria, EvaluationCriteria.defaults);
    c.setCriterion(EvaluationCriterion.pitch, false);
    expect(c.settings.criteria, EvaluationCriteria.defaults, reason: 'fixed during a session');
    c.stop();
    c.setCriterion(EvaluationCriterion.pitch, false);
    expect(c.settings.criteria.evaluatePitch, isFalse);
    expect(c.sessionCriteria, EvaluationCriteria.defaults);
    expect(c.export(title: 't').settings.criteria, EvaluationCriteria.defaults);
    await c.start();
    expect(c.sessionCriteria.evaluatePitch, isFalse);
    expect(backend.settings!.criteria.evaluatePitch, isFalse);
  });

  test('the current note shows its verdict at once unless its duration is graded', () async {
    for (final duration in [false, true]) {
      final c = make();
      addTearDown(c.dispose);
      c.setCriterion(EvaluationCriterion.duration, duration);
      await c.start();
      clock.countingNow = false;
      clock.pos = 0.1;
      expect(c.overlayKind(0), FeedbackKind.current);
      backend.verdict(0, PitchVerdict.correct, isFinal: false);
      c.poll();
      expect(c.currentIndex, 0);
      expect(c.overlayKind(0), duration ? FeedbackKind.current : FeedbackKind.correct);
      c.stop();
    }
  });

  test('invalid settings and dispose release everything', () async {
    final c = make();
    c.settings = const PracticeSettings(referenceA4: 100);
    await c.start();
    expect(c.phase, PracticePhase.error);
    c.settings = const PracticeSettings();
    await c.start();
    expect(c.active, isTrue);
    c.dispose();
    expect(backend.released, greaterThan(0));
    expect(backend.disposed, 1);
  });

  // Step 24 bug fix, Test H: recognition marks and performance feedback are
  // two independent layers; recognition colours never hide a verdict.
  test('H — recognition warnings do not hide performance states (independent overlays)', () async {
    // Recognition inks (provisional orange, uncertain-measure red) become
    // neutral while performance feedback is shown; gray and black stay.
    expect(neutralInk(const Color(0xFFE65100)), const Color(0xFF000000));
    expect(neutralInk(const Color(0xFFC62828)), const Color(0xFF000000));
    expect(neutralInk(const Color(0x80C62828)).a, closeTo(0x80 / 255, 1e-3));
    expect(neutralInk(const Color(0xFF757575)), const Color(0xFF757575));
    expect(neutralInk(const Color(0xFF000000)), const Color(0xFF000000));
    // Distinct styles per category (colour plus icon or outline).
    final light = {for (final k in FeedbackKind.values) k: feedbackColor(k, Brightness.light)};
    expect(light[FeedbackKind.correct]!.g, greaterThan(light[FeedbackKind.correct]!.r));
    expect(light[FeedbackKind.intonation], const Color(0xff7b1fa2));
    expect(light[FeedbackKind.current], const Color(0xff1565c0));
    expect(feedbackIcon(FeedbackKind.missed), Icons.close_rounded);
    expect(feedbackIcon(FeedbackKind.uncertain), Icons.question_mark_rounded);
    expect(feedbackDashed(FeedbackKind.uncertain) && feedbackDashed(FeedbackKind.notEvaluated), isTrue);
    expect(feedbackDashed(FeedbackKind.missed), isFalse);

    final c = make();
    addTearDown(c.dispose);
    c.openPanel();
    expect(c.feedbackVisible, isFalse);
    expect(c.recognitionColorsHidden.value, isFalse, reason: 'no session: the score is unchanged');
    await c.start();
    clock.countingNow = false;
    clock.pos = 1;
    backend.verdict(0, PitchVerdict.correct);
    backend.verdict(1, PitchVerdict.wrongNote);
    c.poll();
    expect(c.feedbackVisible, isTrue);
    expect(c.recognitionColorsHidden.value, isTrue, reason: 'recognition colours step back while evaluating');
    // Recognition marks shown again: both layers visible, verdicts kept.
    c.setRecognitionMarksVisible(true);
    expect(c.recognitionColorsHidden.value, isFalse);
    expect(c.feedbackVisible, isTrue);
    expect(c.results[1]!.pitch, PitchVerdict.wrongNote);
    // Performance overlay hidden: recognition colours are back, results kept.
    c.setRecognitionMarksVisible(false);
    c.setOverlayVisible(false);
    expect(c.feedbackVisible, isFalse);
    expect(c.recognitionColorsHidden.value, isFalse);
    expect(c.results[0]!.pitch, PitchVerdict.correct);
    c.setOverlayVisible(true);
    expect(c.recognitionColorsHidden.value, isTrue);
    // After the session, while the panel is open: still shown; closed: gone.
    clock.pos = 12;
    c.poll();
    expect(c.phase, PracticePhase.completed);
    expect(c.feedbackVisible, isTrue);
    expect(c.feedbackForKey('0|b')!.pitch, PitchVerdict.wrongNote);
    c.closePanel();
    expect(c.feedbackVisible, isFalse);
    expect(c.recognitionColorsHidden.value, isFalse);
  });

  // Step 24 bug fix (multiple systems): a note the cursor has passed is never
  // blank on the score, and the diagnostics separate the evaluation (per
  // system) from the drawing (overlay mapping).
  test('passed notes are shown as being evaluated; per-system and mapping diagnostics', () async {
    final c = make();
    addTearDown(c.dispose);
    c.openPanel();
    await c.start();
    clock.countingNow = false;
    clock.pos = 5; // in note c (4..6): a and b are passed
    c.poll();
    expect(c.overlayKind(0), FeedbackKind.pending);
    expect(c.overlayKind(1), FeedbackKind.pending);
    expect(c.overlayKind(2), FeedbackKind.current);
    expect(c.overlayKind(3), isNull, reason: 'ahead of the cursor: nothing');
    expect(c.passedNotFinalCount, 2);
    backend.verdict(0, PitchVerdict.correct);
    backend.verdict(1, PitchVerdict.missed);
    c.poll();
    expect(c.overlayKind(0), FeedbackKind.correct);
    expect(c.overlayKind(1), FeedbackKind.missed);
    expect(c.passedNotFinalCount, 0);
    var d = {for (final r in c.diagnosticsRows()) r.$1: r.$2};
    expect(d['System 1 (page 1)'], '6 notes · 2 final');
    expect(d['Overlay mapping'], 'not drawn yet');
    c.reportOverlayMapping(1, (k) => k != '0|f');
    d = {for (final r in c.diagnosticsRows()) r.$1: r.$2};
    expect(d['Overlay mapping'], 'page 1: 1 without a rendered note (0|f)');
    c.reportOverlayMapping(1, (_) => true);
    expect({for (final r in c.diagnosticsRows()) r.$1: r.$2}['Overlay mapping'], 'page 1: all 6 notes mapped');
    clock.pos = 12;
    c.poll();
    expect(c.phase, PracticePhase.completed);
    d = {for (final r in c.diagnosticsRows()) r.$1: r.$2};
    expect(d['Measure'], '— (session ended)');
    expect(c.overlayKind(5), isNull, reason: 'after the session only verdicts are drawn');
  });
}
