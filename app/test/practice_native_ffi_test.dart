// Step 24: the Performance Evaluation FFI bindings against the real engine
// library (build/<preset>/bindings/c_api). Synthetic audio is submitted to
// the step 23 detector with a submitted clock; the microphone is never
// opened. No widgets.

import 'dart:math' as math;
import 'dart:typed_data';

import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/metronome/score_timeline.dart';
import 'package:navasync_app/src/native/library_loader.dart';
import 'package:navasync_app/src/pitch/native_pitch.dart';
import 'package:navasync_app/src/practice/native_practice.dart';
import 'package:navasync_app/src/practice/practice_models.dart';
import 'package:navasync_app/src/practice/practice_timeline.dart';

const rate = 48000.0;

double midiHz(int m) => 440.0 * math.pow(2, (m - 69) / 12);

/// Sawtooth-like tone with a 4 ms fade, like the native tests.
Float32List tone(double hz, double ms) {
  final n = (ms / 1000 * rate).round();
  final fade = (0.004 * rate).round();
  final out = Float32List(n);
  for (var i = 0; i < n; i++) {
    var v = 0.0;
    for (var k = 1; k <= 6; k++) {
      v += math.sin(2 * math.pi * hz * k * i / rate) / k;
    }
    final env = math.min(1.0, math.min(i / fade, (n - i) / fade));
    out[i] = (0.3 * v / 2.45 * env).toDouble();
  }
  return out;
}

PracticeTimeline melodyTimeline(List<int> midi, int bpm) {
  FollowMeasureInput bar(int number, List<int> notes) => FollowMeasureInput(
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
    sourceIds: ['m$number'],
    events: [
      for (var k = 0; k < notes.length; k++)
        FollowEvent(
          id: 'n${number}_$k',
          part: 'P1',
          staff: 0,
          voice: 1,
          onset: BeatFraction(k, 1),
          duration: BeatFraction(1, 1),
          renderedPage: 1,
          x: 10.0 * k,
          top: 0,
          bottom: 10,
          isRest: false,
          midi: notes[k],
          pitchStatus: 'resolved',
        ),
    ],
  );
  return buildPracticeTimeline(
    ScoreTimeline.build([bar(1, midi.sublist(0, 4)), bar(2, midi.sublist(4, 8))]),
    bpm: bpm,
  );
}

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

  test('struct layout matches the C header', () {
    expect(NativePracticeSession.layoutOk, isTrue);
  });

  test('evaluates a submitted performance end to end', () {
    if (!available) {
      markTestSkipped('libnavasync_c is not built');
      return;
    }
    const melody = [60, 62, 64, 65, 67, 69, 71, 72];
    const mpq = 500.0, countIn = 1000.0;
    final timeline = melodyTimeline(melody, 120);
    expect(timeline.evaluableCount, 8);
    final detector = NativePitchDetector();
    final session = NativePracticeSession();
    addTearDown(() {
      session.dispose();
      detector.dispose();
    });
    session.setScore(timeline);
    session.configure(const PracticeSettings());
    session.attach(detector, null);
    session.start();
    expect(() => session.configure(const PracticeSettings()), throwsA(isA<PracticeException>()),
        reason: 'configuration is locked while active');

    // The seventh note is played wrong (A instead of B).
    final played = [...melody]..[6] = 69;
    final audio = <double>[...Float32List((countIn / 1000 * rate).round())];
    for (final m in played) {
      audio.addAll(tone(midiHz(m), mpq - 40));
      audio.addAll(Float32List((0.040 * rate).round()));
    }
    audio.addAll(Float32List((1.2 * rate).round()));
    final samples = Float32List.fromList(audio);
    const block = 480;
    final provisional = <int>{};
    var revision = 0;
    for (var i = 0; i < samples.length; i += block) {
      final n = math.min(block, samples.length - i);
      final t = 1000.0 * (i + n) / rate;
      final musical = t - countIn;
      session.submitClock(t, math.max(0.0, musical) / mpq, musical < 0 ? 1 : 2);
      detector.submit(Float32List.sublistView(samples, i, i + n));
      session.update();
      for (final r in session.readResults(revision)) {
        revision = math.max(revision, r.revision);
        if (!r.isFinal) provisional.add(r.index);
      }
    }
    detector.finish();
    session.stop();

    final results = {for (final r in session.readResults(0)) r.index: r};
    expect(results.keys.toSet(), {for (var i = 0; i < 8; i++) i});
    for (final r in results.values) {
      expect(r.isFinal, isTrue);
      if (r.index == 6) {
        expect(r.pitch, PitchVerdict.wrongNote);
        expect(r.detectedMidi, 69);
      } else {
        expect(r.pitch, PitchVerdict.correct, reason: 'note ${r.index}: ${r.reason}');
        expect(r.timing, TimingVerdict.onTime, reason: 'note ${r.index}: ${r.timingErrorMs} ms');
        expect(r.cents.abs(), lessThan(3));
      }
    }
    expect(provisional, isNotEmpty, reason: 'feedback is provisional before it is final');
    final state = session.state();
    expect(state.active, isFalse);
    expect(state.updateMsP95, lessThan(20));
    final summary = session.summary();
    expect(summary.available, isTrue);
    expect(summary.correct, 7);
    expect(summary.wrong, 1);
    expect(summary.insufficientData, isFalse);
    expect(summary.pitch.percent, closeTo(87.5, 0.01));
    expect(session.readExtras(), isEmpty);
    session.detach();
  });
}
