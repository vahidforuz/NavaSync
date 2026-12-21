// Step 24 regression harness: the real MetronomeController, the real native
// metronome, the real step 23 detector and the real native evaluation
// session, driven in real time. The only substitute is the microphone:
// synthetic audio (silence or tones) is submitted on a timer with
// steady-clock timestamps, as the capture thread does. Never opens a
// microphone. Pure Dart (no widgets).

import 'dart:async';
import 'dart:ffi';
import 'dart:math' as math;
import 'dart:typed_data';

import 'package:ffi/ffi.dart';
import 'package:navasync_app/src/metronome/native_metronome.dart';
import 'package:navasync_app/src/metronome/score_timeline.dart';
import 'package:navasync_app/src/pitch/native_pitch.dart';
import 'package:navasync_app/src/pitch/pitch_models.dart';
import 'package:navasync_app/src/practice/native_practice.dart';
import 'package:navasync_app/src/practice/practice_engine.dart';
import 'package:navasync_app/src/practice/practice_models.dart';
import 'package:navasync_app/src/practice/practice_timeline.dart';

final class _Timespec extends Struct {
  @Int64()
  external int sec;
  @Int64()
  external int nsec;
}

final _clockGettime = DynamicLibrary.process()
    .lookupFunction<Int32 Function(Int32, Pointer<_Timespec>), int Function(int, Pointer<_Timespec>)>('clock_gettime');

/// CLOCK_MONOTONIC in ns: std::chrono::steady_clock on Linux.
int steadyNowNs() {
  final t = calloc<_Timespec>();
  try {
    _clockGettime(1, t);
    return t.ref.sec * 1000000000 + t.ref.nsec;
  } finally {
    calloc.free(t);
  }
}

double midiHz(int m) => 440.0 * math.pow(2, (m - 69) / 12);

/// One played note in score time (quarters from the start of the take,
/// after the count-in), as the musician would play it.
class PlayedNote {
  const PlayedNote(this.midi, this.startQuarters, this.lengthQuarters);
  final int midi;
  final double startQuarters, lengthQuarters;
}

/// A PracticeBackend over the real native session and detector whose input
/// is synthetic audio rendered against the metronome's heard position.
class SubmittedAudioBackend implements PracticeBackend {
  SubmittedAudioBackend({
    this.played = const [],
    this.metronome,
    this.stallAfterMs,
    this.noAudio = false,
    this.deliveryMs = 10,
    this.lagMs = 0,
    this.noise = 0,
  });

  /// Capture delivery like a real device: blocks are handed over every
  /// [deliveryMs] (bursts), [lagMs] after they were captured, with white
  /// [noise] (amplitude) under the notes.
  final int deliveryMs, lagMs;
  final double noise;
  final math.Random _rng = math.Random(7);

  /// Rendered audio waiting for its delivery (capture time order).
  final List<(Float32List, int)> _queue = [];

  /// The metronome the musician follows (its native clock, read at the time
  /// each sample is "played"); null: silence only.
  final NativeMetronome? Function()? metronome;

  /// The microphone delivers nothing at all (never started).
  final bool noAudio;

  /// Notes to "play"; silence elsewhere.
  final List<PlayedNote> played;

  /// Simulates a capture stall: no audio is delivered after this many ms.
  final double? stallAfterMs;

  final detector = NativePitchDetector();
  final session = NativePracticeSession();
  Timer? _feed;
  int _sent = 0;
  int _t0 = 0;
  static const rate = 48000;
  final List<double> _phase = [0];

  @override
  bool get captureSupported => true;
  @override
  String get lastError => '';

  @override
  void prepare(PracticeTimeline timeline, PracticeSettings settings, Object? metronome) {
    session.detach();
    detector.configure(PitchSettings(algorithm: PitchAlgorithm.fromCode(settings.algorithm), referenceA4: settings.referenceA4));
    session.configure(settings);
    session.setScore(timeline);
    session.attach(detector, metronome is NativeMetronome ? metronome : null);
  }

  double _sample(double q) {
    for (final n in played) {
      if (q >= n.startQuarters && q < n.startQuarters + n.lengthQuarters * 0.92) {
        _phase[0] += 2 * math.pi * midiHz(n.midi) / rate;
        var v = 0.0;
        for (var k = 1; k <= 4; k++) {
          v += math.sin(_phase[0] * k) / k;
        }
        return 0.25 * v / 2.08;
      }
    }
    return 0;
  }

  @override
  void start() {
    session.start();
    _t0 = steadyNowNs();
    _sent = 0;
    _queue.clear();
    // Like a capture thread: 10 ms blocks rendered as they are captured,
    // delivered every [deliveryMs], [lagMs] late.
    _feed = Timer.periodic(Duration(milliseconds: deliveryMs), (_) {
      final now = steadyNowNs();
      final due = ((now - _t0) * rate / 1e9).floor();
      if (noAudio) return;
      if (stallAfterMs != null && _sent * 1000 / rate >= stallAfterMs!) return;
      final lagNs = lagMs * 1000000;
      while (_queue.isNotEmpty && _queue.first.$2 + 480 * 1e9 / rate <= now - lagNs) {
        final (block, ts) = _queue.removeAt(0);
        detector.submit(block, timestampNs: ts);
      }
      final native = metronome?.call();
      final st = native?.state();
      while (due - _sent >= 480) {
        final block = Float32List(480);
        if (st != null && played.isNotEmpty && st.running && !st.countingIn && !st.paused) {
          final qPerNs = st.bpm / 60000.0 / 1e6; // 4/4: the pulse is a quarter
          for (var i = 0; i < 480; i++) {
            final ts = _t0 + ((_sent + i) * 1e9 / rate).round();
            final q = st.heardQuarters - (now - ts) * qPerNs;
            block[i] = q < 0 ? 0 : _sample(q);
          }
        }
        if (noise > 0) {
          for (var i = 0; i < 480; i++) {
            block[i] += noise * (2 * _rng.nextDouble() - 1);
          }
        }
        final ts = _t0 + (_sent * 1e9 / rate).round();
        if (lagMs == 0 && deliveryMs <= 10) {
          detector.submit(block, timestampNs: ts);
        } else {
          _queue.add((block, ts));
        }
        _sent += 480;
      }
    });
  }

  @override
  void stop() {
    session.update();
    _feed?.cancel();
    _feed = null;
    session.stop();
  }

  @override
  PracticeLiveState state() {
    session.update();
    return session.state(pitch: detector.state());
  }
  @override
  List<NoteFeedback> readResults(int afterRevision) => session.readResults(afterRevision);
  @override
  List<ExtraNoteRecord> readExtras() => session.readExtras();
  @override
  PerformanceSummary summary() => session.summary();
  @override
  LiveNote? liveNote() {
    detector.readFrames();
    detector.readEvents();
    return null;
  }

  @override
  void release() {
    _feed?.cancel();
    _feed = null;
    try {
      session.stop();
    } catch (_) {}
    session.detach();
  }

  @override
  void dispose() {
    release();
    session.dispose();
    detector.dispose();
  }
}

/// A recognised-looking score: [measures] measures of 4/4 quarter notes,
/// four measures per system, [systemsPerPage] systems per rendered page.
/// [unknownPitch] / [estimated] / [incomplete] mark measure numbers whose
/// notes have no pitch, an estimated duration, or an incomplete rhythm.
ScoreTimeline buildScore({
  int measures = 8,
  int systemsPerPage = 2,
  List<int> pitches = const [74, 76, 78, 79, 81, 79, 78, 76],
  Set<int> unknownPitch = const {},
  Set<int> estimated = const {},
  Set<int> incomplete = const {},
  Set<int> restMeasures = const {},
  int staves = 1,
  bool scannedPages = false,
  List<int> bassPitches = const [50, 55, 52, 57],
}) {
  final inputs = <FollowMeasureInput>[];
  for (var m = 1; m <= measures; m++) {
    final system = (m - 1) ~/ 4;
    final page = system ~/ systemsPerPage + 1;
    // Staff numbers as the recognition gives them: by physical position on
    // the scanned page (one scan for all, or one scan per rendered page).
    final sourcePage = scannedPages ? page - 1 : 0;
    final firstStaff = staves * (scannedPages ? system % systemsPerPage : system);
    final top = 40.0 + 120 * (system % systemsPerPage);
    final left = 20.0 + 200 * ((m - 1) % 4);
    inputs.add(FollowMeasureInput(
      number: m,
      numerator: 4,
      denominator: 4,
      capacity: BeatFraction(4, 1),
      actual: incomplete.contains(m) ? BeatFraction(3, 1) : BeatFraction(4, 1),
      pickup: false,
      rhythmStatus: incomplete.contains(m) ? 'incomplete' : 'complete',
      renderedPage: page,
      left: left,
      right: left + 200,
      top: top,
      bottom: top + 40,
      sourceIds: ['$sourcePage|$firstStaff|m$m'],
      staffRhythms: [
        for (var k = 0; k < staves; k++) FollowStaffRhythm(sourcePage: sourcePage, staff: firstStaff + k, status: 'complete'),
      ],
      events: [
        // The lower staves: two half notes each (never "played").
        for (var st = 1; st < staves; st++)
          for (var k = 0; k < 2; k++)
            FollowEvent(
              id: 'm${m}s${st}e$k',
              part: 'P${st + 1}',
              staff: firstStaff + st,
              voice: 1,
              onset: BeatFraction(2 * k, 1),
              duration: BeatFraction(2, 1),
              renderedPage: page,
              x: left + 20 + 90.0 * k,
              top: top + 60,
              bottom: top + 100,
              isRest: false,
              pitch: 'X',
              midi: bassPitches[((m - 1) * 2 + k) % bassPitches.length],
              pitchStatus: 'resolved',
              sourcePage: sourcePage,
            ),
        for (var k = 0; k < (incomplete.contains(m) ? 3 : 4); k++)
          FollowEvent(
            id: 'm${m}e$k',
            part: 'P1',
            staff: firstStaff,
            sourcePage: sourcePage,
            voice: 1,
            onset: BeatFraction(k, 1),
            duration: BeatFraction(1, 1),
            renderedPage: page,
            x: left + 20 + 45.0 * k,
            top: top,
            bottom: top + 40,
            isRest: restMeasures.contains(m) && k == 1,
            pitch: unknownPitch.contains(m) ? null : 'X',
            midi: unknownPitch.contains(m) || (restMeasures.contains(m) && k == 1)
                ? null
                : pitches[((m - 1) * 4 + k) % pitches.length],
            pitchStatus: unknownPitch.contains(m) ? 'unresolved' : 'resolved',
            durationEstimated: estimated.contains(m),
          ),
      ],
    ));
  }
  return ScoreTimeline.build(inputs);
}
