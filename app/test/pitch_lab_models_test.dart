// Step 23: pure Dart tests of the Pitch Detection Lab model (no widgets,
// no native library): tuner classification, settings persistence and the
// JSON / CSV exports.

import 'dart:convert';

import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/pitch/pitch_export.dart';
import 'package:navasync_app/src/pitch/pitch_models.dart';

PitchReading reading({
  FrameStatus status = FrameStatus.stable,
  double cents = 0,
  int midi = 69,
  String name = 'A4',
  double t = 0,
  double hz = 440,
  double latency = 20,
}) {
  final voiced = status.voiced;
  return PitchReading(
    index: (t / 10).round(),
    timestampMs: t,
    status: status,
    voiced: voiced,
    frequencyHz: voiced ? hz : 0,
    rawFrequencyHz: voiced ? hz : 0,
    midi: voiced ? midi : -1,
    octave: voiced ? 4 : 0,
    cents: voiced ? cents : 0,
    noteName: voiced ? name : '',
    confidence: voiced ? 0.97 : 0.2,
    levelDb: -20,
    peak: 0.1,
    noiseFloorDb: -70,
    clipped: false,
    octaveCorrected: false,
    processingMs: 0.12,
    latencyMs: latency,
    algorithm: PitchAlgorithm.yin,
  );
}

void main() {
  group('Tuner', () {
    test('colour zones follow the tolerance', () {
      TunerReadout r(double c) => TunerReadout.of(reading(cents: c), listening: true, tolerance: 5, warning: 20);
      expect(r(0).zone, TunerZone.inTune);
      expect(r(0).message, TunerMessage.inTune);
      expect(r(4.9).zone, TunerZone.inTune);
      expect(r(-5).zone, TunerZone.inTune);
      expect(r(12).zone, TunerZone.slightlyOff);
      expect(r(12).message, TunerMessage.tooSharp);
      expect(r(-12).message, TunerMessage.tooFlat);
      expect(r(-20).zone, TunerZone.slightlyOff);
      expect(r(30).zone, TunerZone.outOfTune);
      expect(r(-45).zone, TunerZone.outOfTune);
      expect(r(30).cents, 30);
    });

    test('unreliable readings are gray and have no needle', () {
      for (final (status, message) in [
        (FrameStatus.silence, TunerMessage.noSignal),
        (FrameStatus.noise, TunerMessage.listening),
        (FrameStatus.lowConfidence, TunerMessage.lowConfidence),
      ]) {
        final r = TunerReadout.of(reading(status: status), listening: true);
        expect(r.zone, TunerZone.inactive, reason: '$status');
        expect(r.message, message);
        expect(r.cents, isNull);
      }
      expect(TunerReadout.of(null, listening: true).message, TunerMessage.listening);
      expect(TunerReadout.of(null, listening: false).message, TunerMessage.idle);
      expect(TunerMessage.values.map((m) => m.text), containsAll(['In Tune', 'Too Sharp', 'Too Flat', 'Listening', 'No Signal', 'Low Confidence']));
    });

    test('unstable notes are classified by their deviation too', () {
      final r = TunerReadout.of(reading(status: FrameStatus.unstable, cents: 8), listening: true);
      expect(r.zone, TunerZone.slightlyOff);
    });
  });

  group('Settings', () {
    test('round trip', () {
      const s = PitchSettings(
        algorithm: PitchAlgorithm.mpm,
        sampleRate: 44100,
        referenceA4: 442,
        preferFlats: true,
        minFrequencyHz: 75,
        maxFrequencyHz: 1100,
        confidenceThreshold: 0.85,
        smoothingFrames: 5,
      );
      final back = PitchSettings.fromJson(jsonDecode(jsonEncode(s.toJson())) as Map<String, dynamic>);
      expect(back.toJson(), s.toJson());
    });

    test('invalid stored values fall back to defaults', () {
      final s = PitchSettings.fromJson({
        'algorithm': 'unknown',
        'sampleRate': 12345,
        'referenceA4': 9000,
        'minFrequencyHz': 500,
        'maxFrequencyHz': 600, // not above twice the minimum
        'confidenceThreshold': 3,
        'smoothingFrames': 0,
      });
      const d = PitchSettings();
      expect(s.algorithm, PitchAlgorithm.yin);
      expect(s.sampleRate, d.sampleRate);
      expect(s.referenceA4, d.referenceA4);
      expect(s.minFrequencyHz, d.minFrequencyHz);
      expect(s.maxFrequencyHz, d.maxFrequencyHz);
      expect(s.confidenceThreshold, d.confidenceThreshold);
      expect(s.smoothingFrames, d.smoothingFrames);
    });

    test('enum codes match the C ABI', () {
      expect(PitchAlgorithm.yin.code, 0);
      expect(PitchAlgorithm.mpm.code, 1);
      expect([for (final s in FrameStatus.values) s.code], [0, 1, 2, 3, 4]);
      expect([for (final s in CaptureStatus.values) s.code], [0, 1, 2, 3, 4]);
      expect(FrameStatus.fromCode(99), FrameStatus.silence);
    });
  });

  group('Export', () {
    final readings = [
      reading(status: FrameStatus.silence, t: 0),
      reading(status: FrameStatus.unstable, cents: 3, t: 10.6667),
      reading(cents: -1.25, t: 21.3333),
    ];
    const events = [
      NoteEventRecord(
        id: 1,
        midi: 69,
        octave: 4,
        noteName: 'A4',
        onsetMs: 1000,
        offsetMs: 1500,
        durationMs: 500,
        averageFrequencyHz: 440.2,
        averageConfidence: 0.96,
        averageCents: 0.8,
        stabilityCents: 1.1,
        peakLevelDb: -12,
        frameCount: 47,
        reattack: false,
        open: false,
      ),
    ];

    test('JSON carries frames, events, settings and a summary, no audio', () {
      final text = pitchExportJson(
        exportedAt: DateTime.utc(2026, 12, 20, 14, 30),
        settings: const PitchSettings(),
        readings: readings,
        events: events,
        engine: const {'capture': {'backend': 'pulseaudio'}},
        platform: 'linux',
      );
      final j = jsonDecode(text) as Map<String, dynamic>;
      expect(j['format'], 'navasync.pitch_lab/1');
      expect(j['exportedAt'], '2026-12-20T14:30:00.000Z');
      expect((j['frames'] as List).length, 3);
      final silent = (j['frames'] as List)[0] as Map<String, dynamic>;
      expect(silent['voiced'], false);
      expect(silent['noteName'], isNull);
      expect(silent['frequencyHz'], isNull);
      final stable = (j['frames'] as List)[2] as Map<String, dynamic>;
      expect(stable['noteName'], 'A4');
      expect(stable['midiNote'], 69);
      expect(stable['cents'], -1.25);
      expect(stable['algorithm'], 'yin');
      expect(stable['timestampMs'], 21.33);
      final e = (j['noteEvents'] as List).single as Map<String, dynamic>;
      expect(e, containsPair('noteName', 'A4'));
      expect(e, containsPair('onsetMs', 1000.0));
      expect(e, containsPair('durationMs', 500.0));
      expect(e, containsPair('averageFrequencyHz', 440.2));
      expect(j['summary']['voiced'], 2);
      expect(j['summary']['stable'], 1);
      expect(j['summary']['silence'], 1);
      expect(text.toLowerCase(), isNot(contains('"samples"')));
      expect(text.toLowerCase(), isNot(contains('pcm')));
    });

    test('CSV columns and rows', () {
      final frames = pitchFramesCsv(readings).trim().split('\n');
      expect(frames.first.split(',').first, 'index');
      expect(frames.first.split(','), contains('estimated_latency_ms'));
      expect(frames.length, 4);
      final cols = frames.first.split(',');
      final last = frames.last.split(',');
      expect(last.length, cols.length);
      expect(last[cols.indexOf('note_name')], 'A4');
      expect(last[cols.indexOf('status')], 'stable');
      expect(frames[1].split(',')[cols.indexOf('note_name')], '');
      final ev = pitchEventsCsv(events).trim().split('\n');
      expect(ev.length, 2);
      expect(ev[1], startsWith('1,A4,69,4,1000.0,1500.0,500.0,440.200'));
    });

    test('file names', () {
      final at = DateTime(2026, 12, 20, 9, 5, 7);
      expect(pitchExportFileName(PitchExportKind.json, at), 'maestrovision-pitch-diagnostics-20261220-090507.json');
      expect(pitchExportFileName(PitchExportKind.framesCsv, at), 'maestrovision-pitch-frames-20261220-090507.csv');
      expect(pitchExportFileName(PitchExportKind.eventsCsv, at), 'maestrovision-pitch-notes-20261220-090507.csv');
    });

    test('summary', () {
      final s = PitchSummary.of(readings);
      expect(s.frames, 3);
      expect(s.voiced, 2);
      expect(s.meanAbsCents, closeTo(2.125, 1e-9));
      expect(PitchSummary.of(const []).meanAbsCents, isNull);
      expect(reading(name: 'C#5').pitchClass, 'C#');
    });
  });
}
