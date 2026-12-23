// Step 23: the Dart FFI bindings against the real engine library
// (build/<preset>/bindings/c_api). Synthetic audio is submitted; the
// microphone is never opened. No widgets.

import 'dart:math' as math;
import 'dart:typed_data';

import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/native/bindings.dart';
import 'package:navasync_app/src/native/library_loader.dart';
import 'package:navasync_app/src/pitch/native_pitch.dart';
import 'package:navasync_app/src/pitch/pitch_models.dart';

Float32List tone(double hz, double seconds, {double rate = 48000, double amp = 0.4, int partials = 4}) {
  final n = (seconds * rate).round();
  final out = Float32List(n);
  for (var i = 0; i < n; i++) {
    var v = 0.0;
    for (var k = 1; k <= partials; k++) {
      v += math.sin(2 * math.pi * hz * k * i / rate) / k;
    }
    out[i] = amp * v / 2.08;
  }
  return out;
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
    expect(NativePitchDetector.layoutOk, isTrue);
    expect(kExpectedAbiVersion, 16);
  });

  test('detects submitted notes and note events', () {
    if (!available) {
      markTestSkipped('libnavasync_c is not built');
      return;
    }
    final d = NativePitchDetector();
    addTearDown(d.dispose);
    expect(d.algorithms().map((a) => a.algorithm), [PitchAlgorithm.yin, PitchAlgorithm.mpm]);
    final defaults = d.defaults();
    expect(defaults.sampleRate, 48000);
    expect(defaults.referenceA4, 440);
    for (final alg in PitchAlgorithm.values) {
      d.configure(defaults.copyWith(algorithm: alg, preferFlats: true));
      // Bb3 for 0.5 s, silence, then C5.
      final audio = <double>[
        ...tone(233.08, 0.5),
        ...Float32List(48000 ~/ 5),
        ...tone(523.25, 0.5),
        ...Float32List(48000 ~/ 5),
      ];
      d.submit(Float32List.fromList(audio));
      d.finish();
      final frames = d.readFrames();
      expect(frames, isNotEmpty);
      final stable = frames.where((f) => f.status == FrameStatus.stable).toList();
      expect(stable.map((f) => f.noteName).toSet(), {'Bb3', 'C5'}, reason: alg.key);
      for (final f in stable) {
        expect(f.cents.abs(), lessThan(3));
        expect(f.algorithm, alg);
        expect(f.confidence, greaterThanOrEqualTo(defaults.confidenceThreshold));
      }
      for (final f in frames.where((f) => !f.voiced)) {
        expect(f.noteName, isEmpty);
        expect(f.midi, -1);
      }
      final events = d.readEvents();
      expect(events.map((e) => e.noteName), ['Bb3', 'C5'], reason: alg.key);
      // The tone starts with the stream: the first analysis frame is centred
      // half a window (2048 / 2 samples = 21.3 ms) in, so that is the
      // earliest possible onset.
      expect(events.first.onsetMs, closeTo(21.3, 15));
      expect(events.first.durationMs, closeTo(500, 50));
      expect(events.last.onsetMs, closeTo(700, 30));
      final st = d.state();
      expect(st.listening, isFalse);
      expect(st.sampleRate, 48000);
      expect(st.noteEvents, 2);
      expect(d.waveform(512).length, 512);
      expect(d.diagnostics()['format'], 'navasync.pitch_diagnostics/1');
      d.reset();
      expect(d.readFrames(), isEmpty);
    }
  });

  test('invalid settings are rejected with the reason', () {
    if (!available) {
      markTestSkipped('libnavasync_c is not built');
      return;
    }
    final d = NativePitchDetector();
    addTearDown(d.dispose);
    expect(
      () => d.configure(const PitchSettings(windowSize: 512)),
      throwsA(isA<PitchException>().having((e) => e.message, 'message', contains('too short'))),
    );
    d.dispose();
    d.dispose(); // idempotent
  });
}
