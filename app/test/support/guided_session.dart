// Real-time Guided Practice sessions for regression tests: the real
// MetronomeController (visual beat), native metronome, step 23 detector,
// native evaluation session and PerformanceController, fed synthetic audio
// (practice_harness.dart). The microphone is never opened. Pure Dart.

import 'dart:async';

import 'package:navasync_app/src/metronome/metronome_controller.dart';
import 'package:navasync_app/src/metronome/score_timeline.dart';
import 'package:navasync_app/src/practice/performance_controller.dart';
import 'package:navasync_app/src/practice/practice_models.dart';
import 'package:navasync_app/src/practice/practice_timeline.dart';
import 'package:shared_preferences/shared_preferences.dart';

import 'practice_harness.dart';

class MemoryPracticeStore implements PracticeSettingsStore {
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
  int deliveryMs = 10,
  int lagMs = 0,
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
      deliveryMs: deliveryMs,
      lagMs: lagMs,
    ),
    clock: MetronomePracticeClock(m),
    timelineFor: (s, {required bpm, required compoundPulse}) => buildPracticeTimeline(
      m.buildTimeline()!,
      bpm: bpm,
      compoundPulse: compoundPulse,
      strict: s.strict,
      scope: PracticeScope(staff: s.staff, voice: s.voice),
    ),
    requestMicrophone: () async => true,
    store: MemoryPracticeStore(),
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

