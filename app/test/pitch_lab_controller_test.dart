// Step 23: Pitch Detection Lab controller with a scripted engine and
// permission service (pure Dart; no widgets, no microphone).

import 'dart:typed_data';

import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/pitch/microphone_access.dart';
import 'package:navasync_app/src/pitch/pitch_engine.dart';
import 'package:navasync_app/src/pitch/pitch_export.dart';
import 'package:navasync_app/src/pitch/pitch_lab_controller.dart';
import 'package:navasync_app/src/pitch/pitch_models.dart';

PitchReading frame(int i, {FrameStatus status = FrameStatus.stable, int midi = 69, double cents = 0}) {
  final voiced = status.voiced;
  return PitchReading(
    index: i,
    timestampMs: i * 10.0,
    status: status,
    voiced: voiced,
    frequencyHz: voiced ? 440.0 : 0,
    rawFrequencyHz: voiced ? 440.0 : 0,
    midi: voiced ? midi : -1,
    octave: voiced ? 4 : 0,
    cents: voiced ? cents : 0,
    noteName: voiced ? 'A4' : '',
    confidence: voiced ? .95 : .1,
    levelDb: voiced ? -20 : -80,
    peak: .1,
    noiseFloorDb: -80,
    clipped: false,
    octaveCorrected: false,
    processingMs: .1,
    latencyMs: 30,
    algorithm: PitchAlgorithm.yin,
  );
}

class FakeEngine implements PitchEngine {
  bool supported = true;
  bool started = false, stopped = false, disposed = false;
  int resets = 0;
  List<PitchSettings> configured = [];
  String? device;
  CaptureStatus capture = CaptureStatus.idle;
  final List<PitchReading> pending = [];
  final List<NoteEventRecord> pendingEvents = [];
  Object? startError;

  @override
  bool get captureSupported => supported;
  @override
  String get lastError => '';
  @override
  PitchSettings defaults() => const PitchSettings();
  @override
  void configure(PitchSettings s) {
    if (s.referenceA4 < 400) throw ArgumentError('reference A4 must be 400-480 Hz');
    configured.add(s);
  }

  @override
  void setInputDevice(String? id) => device = id;
  @override
  List<InputDeviceInfo> inputDevices() => const [InputDeviceInfo(id: 'mic1', name: 'USB microphone', isDefault: true)];
  @override
  List<AlgorithmInfo> algorithms() => const [
    AlgorithmInfo(algorithm: PitchAlgorithm.yin, name: 'YIN', description: '', realtime: true, polyphonic: false),
    AlgorithmInfo(algorithm: PitchAlgorithm.mpm, name: 'MPM', description: '', realtime: true, polyphonic: false),
  ];
  @override
  void start() {
    if (startError != null) throw startError!;
    started = true;
    capture = CaptureStatus.running;
  }

  @override
  void stop() {
    stopped = true;
    if (capture == CaptureStatus.running) capture = CaptureStatus.idle;
  }

  @override
  void reset() => resets++;
  @override
  void finish() {}
  @override
  void submit(Float32List samples, {int timestampNs = -1}) {}
  @override
  List<PitchReading> readFrames() {
    final out = List.of(pending);
    pending.clear();
    return out;
  }

  @override
  List<NoteEventRecord> readEvents() {
    final out = List.of(pendingEvents);
    pendingEvents.clear();
    return out;
  }

  @override
  NoteEventRecord? currentNote() => null;
  @override
  Float32List waveform(int count) => Float32List(count);
  @override
  PitchEngineState state() => PitchEngineState(
    listening: capture == CaptureStatus.running,
    capture: capture,
    algorithm: PitchAlgorithm.yin,
    windowSize: 2048,
    hopSize: 512,
    sampleRate: 48000,
    frames: 0,
    voicedFrames: 0,
    stableFrames: 0,
    noteEvents: 0,
    octaveCorrections: 0,
    overruns: 0,
    droppedResults: 0,
    invalidSamples: 0,
    clippedFrames: 0,
    elapsedMs: 0,
    averageProcessingMs: 0,
    maxProcessingMs: 0,
    captureLatencyMs: 10,
    levelDb: -20,
    noiseFloorDb: -80,
    cpuLoad: .01,
  );
  @override
  Map<String, dynamic> diagnostics() => {
    'capture': {'error': capture == CaptureStatus.interrupted ? 'the microphone was disconnected' : ''},
  };
  @override
  void dispose() => disposed = true;
}

class FakeMic extends MicrophoneAccess {
  FakeMic(this.state, {this.afterRequest});
  MicrophonePermission state;
  MicrophonePermission? afterRequest;
  int requests = 0;
  @override
  bool get asksPermission => true;
  @override
  Future<MicrophonePermission> status() async => state;
  @override
  Future<MicrophonePermission> request() async {
    requests++;
    if (afterRequest != null) state = afterRequest!;
    return state;
  }

  @override
  Future<List<InputDeviceInfo>> androidInputDevices() async => const [];
}

PitchLabController make(FakeEngine e, FakeMic mic) => PitchLabController(
  engineFactory: () => e,
  microphone: mic,
  persist: false,
  pollInterval: const Duration(hours: 1), // polled by hand
);

void main() {
  test('starts only after the permission is granted', () async {
    final e = FakeEngine();
    final mic = FakeMic(MicrophonePermission.notDetermined, afterRequest: MicrophonePermission.granted);
    final c = make(e, mic);
    await c.initialize();
    expect(c.listening, isFalse);
    expect(e.started, isFalse, reason: 'never listens before an explicit start');
    await c.start();
    expect(mic.requests, 1);
    expect(c.listening, isTrue);
    expect(e.started, isTrue);
    expect(c.problem, PitchLabProblem.none);
    c.stop();
    expect(c.listening, isFalse);
    expect(e.stopped, isTrue);
    c.dispose();
    expect(e.disposed, isTrue);
  });

  test('denied and permanently denied permissions', () async {
    final e = FakeEngine();
    final c = make(e, FakeMic(MicrophonePermission.denied));
    await c.start();
    expect(c.listening, isFalse);
    expect(c.problem, PitchLabProblem.permissionDenied);
    expect(e.started, isFalse);

    final e2 = FakeEngine();
    final c2 = make(e2, FakeMic(MicrophonePermission.permanentlyDenied));
    await c2.start();
    expect(c2.problem, PitchLabProblem.permissionPermanentlyDenied);
    expect(e2.started, isFalse);
  });

  test('unsupported capture and open failures are reported', () async {
    final e = FakeEngine()..supported = false;
    final c = make(e, FakeMic(MicrophonePermission.granted));
    await c.start();
    expect(c.problem, PitchLabProblem.captureUnsupported);
    final e2 = FakeEngine()..startError = Exception('no device');
    final c2 = make(e2, FakeMic(MicrophonePermission.granted));
    await c2.start();
    expect(c2.listening, isFalse);
    expect(c2.problem, PitchLabProblem.openFailed);
    expect(c2.problemDetail, contains('no device'));
  });

  test('polling collects readings, holds a fading note briefly, reports silence', () async {
    final e = FakeEngine();
    final c = make(e, FakeMic(MicrophonePermission.granted));
    await c.start();
    expect(c.tuner.message, TunerMessage.listening);
    e.pending.addAll([for (var i = 0; i < 10; i++) frame(i, cents: 2)]);
    c.pollNow();
    expect(c.readings.length, 10);
    expect(c.displayReading!.noteName, 'A4');
    expect(c.tuner.message, TunerMessage.inTune);
    // Silence just after the note: the note is held, grayed, without a live colour.
    e.pending.add(frame(12, status: FrameStatus.silence));
    c.pollNow();
    expect(c.displayHeld, isTrue);
    expect(c.displayReading!.noteName, 'A4');
    expect(c.tuner.zone, TunerZone.inactive);
    expect(c.tuner.message, TunerMessage.noSignal);
    // Long after: no note at all.
    e.pending.add(frame(60, status: FrameStatus.silence));
    c.pollNow();
    expect(c.displayHeld, isFalse);
    expect(c.displayReading!.voiced, isFalse);
    expect(c.tuner.cents, isNull);
  });

  test('history is bounded and can be reset', () async {
    final e = FakeEngine();
    final c = make(e, FakeMic(MicrophonePermission.granted));
    await c.start();
    for (var block = 0; block < 7; block++) {
      e.pending.addAll([for (var i = 0; i < 1000; i++) frame(block * 1000 + i)]);
      c.pollNow();
    }
    expect(c.readings.length, PitchLabController.maxReadings);
    expect(c.historyTruncated, isTrue);
    expect(c.readings.first.index, 1000);
    c.resetHistory();
    expect(c.readings, isEmpty);
    expect(c.hasResults, isFalse);
    expect(e.resets, greaterThan(0));
  });

  test('an interrupted stream stops listening with the reason', () async {
    final e = FakeEngine();
    final c = make(e, FakeMic(MicrophonePermission.granted));
    await c.start();
    e.capture = CaptureStatus.interrupted;
    c.pollNow();
    expect(c.listening, isFalse);
    expect(c.problem, PitchLabProblem.interrupted);
    expect(c.problemDetail, 'the microphone was disconnected');
    expect(e.stopped, isTrue);
  });

  test('going to the background stops listening', () async {
    final e = FakeEngine();
    final c = make(e, FakeMic(MicrophonePermission.granted));
    await c.start();
    c.onAppHidden();
    expect(c.listening, isFalse);
    expect(e.stopped, isTrue);
    expect(c.problem, PitchLabProblem.pausedByApp);
  });

  test('settings: algorithm switch, invalid values rejected, device choice', () async {
    final e = FakeEngine();
    final c = make(e, FakeMic(MicrophonePermission.granted));
    await c.initialize();
    expect(c.devices.single.name, 'USB microphone');
    expect(c.setAlgorithm(PitchAlgorithm.mpm), isNull);
    expect(c.settings.algorithm, PitchAlgorithm.mpm);
    expect(e.configured.last.algorithm, PitchAlgorithm.mpm);
    final error = c.applySettings(c.settings.copyWith(referenceA4: 100));
    expect(error, contains('reference A4'));
    expect(c.settings.referenceA4, 440);
    c.setDevice('mic1');
    await c.start();
    expect(e.device, 'mic1');
    // Capture settings changed while listening need a restart.
    expect(c.applySettings(c.settings.copyWith(sampleRate: 44100)), contains('Restart'));
    c.setTunerTolerance(30, 10);
    expect(c.tunerTolerance, 25);
    expect(c.tunerWarning, 26);
  });

  test('export contains the collected readings', () async {
    final e = FakeEngine();
    final c = make(e, FakeMic(MicrophonePermission.granted));
    await c.start();
    e.pending.addAll([frame(0), frame(1, status: FrameStatus.lowConfidence)]);
    c.pollNow();
    c.stop();
    expect(c.hasResults, isTrue, reason: 'results stay available after stopping');
    final csv = c.export(PitchExportKind.framesCsv);
    expect(csv.trim().split('\n').length, 3);
    expect(c.export(PitchExportKind.json), contains('"format": "navasync.pitch_lab/1"'));
  });

  test('persisted state round trip', () {
    final c = make(FakeEngine(), FakeMic(MicrophonePermission.granted));
    c.restoreFrom({
      'settings': const PitchSettings(algorithm: PitchAlgorithm.mpm, preferFlats: true).toJson(),
      'mode': 'advanced',
      'tunerTolerance': 3,
      'tunerWarning': 15,
      'showWaveformOnMobile': true,
      'deviceId': 'x',
    });
    expect(c.mode, PitchLabMode.advanced);
    expect(c.settings.algorithm, PitchAlgorithm.mpm);
    expect(c.toJson()['tunerTolerance'], 3);
    expect(c.toJson()['deviceId'], 'x');
    final d = make(FakeEngine(), FakeMic(MicrophonePermission.granted))..restoreFrom({});
    expect(d.mode, PitchLabMode.simple, reason: 'Simple is the default mode');
  });
}
