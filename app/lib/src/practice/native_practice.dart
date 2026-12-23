// Step 24: Dart FFI bindings of performance evaluation (ns_practice_* in
// bindings/c_api/include/navasync/navasync_c.h, ABI 16). Struct layouts
// mirror the C header; their sizes are checked by [NativePracticeSession.layoutOk]
// and by tests/capi/test_practice.cpp.
//
// The session listens to the step 23 pitch detector (no second capture) and
// reads the Follow Score metronome's clock natively; Dart only polls.

import 'dart:convert';
import 'dart:ffi';

import 'package:ffi/ffi.dart';

import '../metronome/native_metronome.dart';
import '../native/library_loader.dart';
import '../pitch/native_pitch.dart';
import '../pitch/pitch_models.dart';
import 'practice_engine.dart';
import 'practice_models.dart';
import 'practice_timeline.dart';

final class NativePracticeExpectedNote extends Struct {
  @Array(64)
  external Array<Uint8> key;
  @Array(64)
  external Array<Uint8> exclusion;
  @Int32()
  external int measure;
  @Int32()
  external int measureIndex;
  @Int32()
  external int rest;
  @Int32()
  external int midi;
  @Int32()
  external int evaluable;
  @Int32()
  external int tieOrRepeatAmbiguous;
  @Int32()
  external int durationEstimated;
  @Double()
  external double onsetQuarters;
  @Double()
  external double durationQuarters;
}

final class NativePracticeMeasure extends Struct {
  @Int32()
  external int number;
  @Double()
  external double startQuarters;
  @Double()
  external double lengthQuarters;
  @Double()
  external double msPerQuarter;
  @Double()
  external double beatQuarters;
}

final class NativePracticeConfig extends Struct {
  @Int32()
  external int mode;
  @Int32()
  external int scoreAware;
  @Int32()
  external int rejectMetronomeClicks;
  @Int32()
  external int evaluateDuration;
  @Double()
  external double referenceA4;
  @Double()
  external double timingToleranceBeats;
  @Double()
  external double timingToleranceMinMs;
  @Double()
  external double timingToleranceMaxMs;
  @Double()
  external double significantTimingFactor;
  @Double()
  external double searchWindowBeats;
  @Double()
  external double searchWindowMaxMs;
  @Double()
  external double intonationExcellentCents;
  @Double()
  external double intonationGoodCents;
  @Double()
  external double intonationFairCents;
  @Double()
  external double durationTolerance;
  @Double()
  external double durationToleranceMinMs;
  @Double()
  external double minConfidence;
  @Double()
  external double latencyCompensationMs;
  @Double()
  external double weightPitch;
  @Double()
  external double weightRhythm;
  @Double()
  external double weightIntonation;
  @Double()
  external double weightDuration;
  @Double()
  external double extraPenaltyScale;
  @Double()
  external double extraPenaltyMax;
  @Int32()
  external int minEvaluatedNotes;
  @Int32()
  external int minMetricNotes;
  @Double()
  external double minCoverage;
  @Int32()
  external int evaluatePitch;
  @Int32()
  external int evaluateTiming;
}

final class NativePracticeNoteResult extends Struct {
  @Int32()
  external int index;
  @Int32()
  external int isFinal;
  @Int32()
  external int pitch;
  @Int32()
  external int timing;
  @Int32()
  external int intonation;
  @Int32()
  external int duration;
  @Int32()
  external int rawMidi;
  @Int32()
  external int detectedMidi;
  @Int32()
  external int contextCorrected;
  @Int32()
  external int intonationFrames;
  @Int64()
  external int detectedId;
  @Double()
  external double expectedHz;
  @Double()
  external double detectedHz;
  @Double()
  external double cents;
  @Double()
  external double centsSpread;
  @Double()
  external double confidence;
  @Double()
  external double timingErrorMs;
  @Double()
  external double expectedDurationMs;
  @Double()
  external double detectedDurationMs;
  @Double()
  external double durationError;
  @Double()
  external double alignmentConfidence;
  @Uint64()
  external int revision;
  @Array(96)
  external Array<Uint8> reason;
}

final class NativePracticeExtraNote extends Struct {
  @Int64()
  external int detectedId;
  @Int32()
  external int midi;
  @Int32()
  external int measure;
  @Int32()
  external int duringRest;
  @Int32()
  external int isFinal;
  @Double()
  external double onsetQuarters;
  @Double()
  external double onsetMs;
  @Double()
  external double durationMs;
  @Double()
  external double confidence;
}

final class NativePracticeState extends Struct {
  @Int32()
  external int active;
  @Int32()
  external int attached;
  @Int32()
  external int clockState;
  @Int32()
  external int currentIndex;
  @Int32()
  external int expectedNotes;
  @Int32()
  external int resultCount;
  @Int32()
  external int extraCount;
  @Int32()
  external int ignoredDetections;
  @Uint64()
  external int revision;
  @Double()
  external double positionQuarters;
  @Double()
  external double nowMs;
  @Int64()
  external int frames;
  @Int64()
  external int notes;
  @Int64()
  external int updates;
  @Double()
  external double updateMsLast;
  @Double()
  external double updateMsP95;
  @Double()
  external double updateMsMax;
  @Double()
  external double feedbackLatencyMsP50;
  @Double()
  external double feedbackLatencyMsP95;
}

final class PracticeHandle extends Opaque {}

class PracticeException implements Exception {
  PracticeException(this.code, this.message);
  final int code;
  final String message;
  @override
  String toString() => message;
}

void _writeText(Array<Uint8> dst, int capacity, String text) {
  final bytes = utf8.encode(text);
  final n = bytes.length < capacity - 1 ? bytes.length : capacity - 1;
  for (var i = 0; i < capacity; i++) {
    dst[i] = i < n ? bytes[i] : 0;
  }
}

String _readText(Array<Uint8> src, int capacity) {
  final bytes = <int>[];
  for (var i = 0; i < capacity && src[i] != 0; i++) {
    bytes.add(src[i]);
  }
  return utf8.decode(bytes, allowMalformed: true);
}

/// Detector onset bias (ms) measured by the step 23 benchmark; compensated
/// together with the user's latency calibration.
double detectorOnsetBiasMs(int algorithm) => algorithm == 1 ? 8 : 20;

/// One ns_practice session.
class NativePracticeSession {
  NativePracticeSession() {
    loadNavaSync();
    final lib = DynamicLibrary.open(loadedLibraryPath!);
    _create = lib.lookupFunction<Pointer<PracticeHandle> Function(), Pointer<PracticeHandle> Function()>('ns_practice_create');
    _destroy = lib.lookupFunction<Void Function(Pointer<PracticeHandle>), void Function(Pointer<PracticeHandle>)>('ns_practice_destroy');
    _defaults = lib.lookupFunction<Void Function(Pointer<NativePracticeConfig>), void Function(Pointer<NativePracticeConfig>)>(
      'ns_practice_default_config',
    );
    _setScore = lib.lookupFunction<
      Int32 Function(Pointer<PracticeHandle>, Pointer<NativePracticeExpectedNote>, Int32, Pointer<NativePracticeMeasure>, Int32),
      int Function(Pointer<PracticeHandle>, Pointer<NativePracticeExpectedNote>, int, Pointer<NativePracticeMeasure>, int)
    >('ns_practice_set_score');
    _configure = lib.lookupFunction<
      Int32 Function(Pointer<PracticeHandle>, Pointer<NativePracticeConfig>),
      int Function(Pointer<PracticeHandle>, Pointer<NativePracticeConfig>)
    >('ns_practice_configure');
    _attach = lib.lookupFunction<
      Int32 Function(Pointer<PracticeHandle>, Pointer<PitchHandle>, Pointer<MetronomeHandle>),
      int Function(Pointer<PracticeHandle>, Pointer<PitchHandle>, Pointer<MetronomeHandle>)
    >('ns_practice_attach');
    _detach = lib.lookupFunction<Void Function(Pointer<PracticeHandle>), void Function(Pointer<PracticeHandle>)>('ns_practice_detach');
    _start = lib.lookupFunction<Int32 Function(Pointer<PracticeHandle>), int Function(Pointer<PracticeHandle>)>('ns_practice_start');
    _stop = lib.lookupFunction<Int32 Function(Pointer<PracticeHandle>), int Function(Pointer<PracticeHandle>)>('ns_practice_stop');
    _submitClock = lib.lookupFunction<
      Int32 Function(Pointer<PracticeHandle>, Double, Double, Int32),
      int Function(Pointer<PracticeHandle>, double, double, int)
    >('ns_practice_submit_clock');
    _update = lib.lookupFunction<Int32 Function(Pointer<PracticeHandle>), int Function(Pointer<PracticeHandle>)>('ns_practice_update');
    _state = lib.lookupFunction<
      Int32 Function(Pointer<PracticeHandle>, Pointer<NativePracticeState>),
      int Function(Pointer<PracticeHandle>, Pointer<NativePracticeState>)
    >('ns_practice_get_state');
    _readResults = lib.lookupFunction<
      Int32 Function(Pointer<PracticeHandle>, Uint64, Pointer<NativePracticeNoteResult>, Int32),
      int Function(Pointer<PracticeHandle>, int, Pointer<NativePracticeNoteResult>, int)
    >('ns_practice_read_results');
    _readExtras = lib.lookupFunction<
      Int32 Function(Pointer<PracticeHandle>, Pointer<NativePracticeExtraNote>, Int32),
      int Function(Pointer<PracticeHandle>, Pointer<NativePracticeExtraNote>, int)
    >('ns_practice_read_extras');
    _summary = lib.lookupFunction<Pointer<Utf8> Function(Pointer<PracticeHandle>), Pointer<Utf8> Function(Pointer<PracticeHandle>)>(
      'ns_practice_summary_json',
    );
    _lastError = lib.lookupFunction<Pointer<Utf8> Function(), Pointer<Utf8> Function()>('ns_last_error');
    _free = lib.lookupFunction<Void Function(Pointer<Utf8>), void Function(Pointer<Utf8>)>('ns_string_free');
    _handle = _create();
    if (_handle == nullptr) throw PracticeException(7, 'The practice session could not be created.');
  }

  static const extraCapacity = 512;

  static bool get layoutOk =>
      sizeOf<NativePracticeExpectedNote>() == 176 &&
      sizeOf<NativePracticeMeasure>() == 40 &&
      sizeOf<NativePracticeConfig>() == 200 &&
      sizeOf<NativePracticeNoteResult>() == 232 &&
      sizeOf<NativePracticeExtraNote>() == 56 &&
      sizeOf<NativePracticeState>() == 120;

  late final Pointer<PracticeHandle> Function() _create;
  late final void Function(Pointer<PracticeHandle>) _destroy, _detach;
  late final void Function(Pointer<NativePracticeConfig>) _defaults;
  late final int Function(Pointer<PracticeHandle>, Pointer<NativePracticeExpectedNote>, int, Pointer<NativePracticeMeasure>, int)
  _setScore;
  late final int Function(Pointer<PracticeHandle>, Pointer<NativePracticeConfig>) _configure;
  late final int Function(Pointer<PracticeHandle>, Pointer<PitchHandle>, Pointer<MetronomeHandle>) _attach;
  late final int Function(Pointer<PracticeHandle>) _start, _stop, _update;
  late final int Function(Pointer<PracticeHandle>, double, double, int) _submitClock;
  late final int Function(Pointer<PracticeHandle>, Pointer<NativePracticeState>) _state;
  late final int Function(Pointer<PracticeHandle>, int, Pointer<NativePracticeNoteResult>, int) _readResults;
  late final int Function(Pointer<PracticeHandle>, Pointer<NativePracticeExtraNote>, int) _readExtras;
  late final Pointer<Utf8> Function(Pointer<PracticeHandle>) _summary;
  late final Pointer<Utf8> Function() _lastError;
  late final void Function(Pointer<Utf8>) _free;
  late final Pointer<PracticeHandle> _handle;
  // One slot per expected note: a read returns every changed result at once.
  Pointer<NativePracticeNoteResult> _results = calloc<NativePracticeNoteResult>(1);
  int _resultCapacity = 1;
  final Pointer<NativePracticeExtraNote> _extras = calloc<NativePracticeExtraNote>(extraCapacity);
  final Pointer<NativePracticeState> _st = calloc<NativePracticeState>();
  bool _disposed = false;

  String get lastError {
    final p = _lastError();
    if (p == nullptr) return '';
    try {
      return p.toDartString();
    } finally {
      _free(p);
    }
  }

  void _check(int status) {
    if (status != 0) throw PracticeException(status, lastError.isEmpty ? 'Performance evaluation error $status' : lastError);
  }

  void setScore(PracticeTimeline t) {
    final notes = calloc<NativePracticeExpectedNote>(t.notes.isEmpty ? 1 : t.notes.length);
    final measures = calloc<NativePracticeMeasure>(t.measures.isEmpty ? 1 : t.measures.length);
    try {
      for (var i = 0; i < t.notes.length; i++) {
        final n = t.notes[i], o = (notes + i).ref;
        _writeText(o.key, 64, n.key);
        _writeText(o.exclusion, 64, n.exclusion);
        o.measure = n.measure;
        o.measureIndex = n.measureIndex;
        o.rest = n.rest ? 1 : 0;
        o.midi = n.midi;
        o.evaluable = n.evaluable ? 1 : 0;
        o.tieOrRepeatAmbiguous = n.tieOrRepeatAmbiguous ? 1 : 0;
        o.durationEstimated = n.durationEstimated ? 1 : 0;
        o.onsetQuarters = n.onsetQuarters;
        o.durationQuarters = n.durationQuarters;
      }
      for (var i = 0; i < t.measures.length; i++) {
        final m = t.measures[i], o = (measures + i).ref;
        o.number = m.number;
        o.startQuarters = m.startQuarters;
        o.lengthQuarters = m.lengthQuarters;
        o.msPerQuarter = m.msPerQuarter;
        o.beatQuarters = m.beatQuarters;
      }
      _check(_setScore(_handle, notes, t.notes.length, measures, t.measures.length));
      if (t.notes.length > _resultCapacity) {
        calloc.free(_results);
        _resultCapacity = t.notes.length;
        _results = calloc<NativePracticeNoteResult>(_resultCapacity);
      }
    } finally {
      calloc.free(notes);
      calloc.free(measures);
    }
  }

  void configure(PracticeSettings s) {
    final c = calloc<NativePracticeConfig>();
    try {
      _defaults(c);
      final o = c.ref;
      o.mode = s.mode == PracticeMode.free ? 1 : 0;
      o.scoreAware = s.scoreAware ? 1 : 0;
      final criteria = s.effectiveCriteria;
      o.evaluatePitch = criteria.evaluatePitch ? 1 : 0;
      o.evaluateTiming = criteria.evaluateTiming ? 1 : 0;
      o.evaluateDuration = criteria.evaluateDuration ? 1 : 0;
      o.referenceA4 = s.referenceA4;
      o.timingToleranceBeats = s.timingToleranceBeats;
      o.timingToleranceMinMs = s.timingMinMs;
      o.timingToleranceMaxMs = s.timingMaxMs;
      o.intonationExcellentCents = s.intonationExcellentCents;
      o.intonationGoodCents = s.intonationGoodCents;
      o.intonationFairCents = s.intonationFairCents;
      o.durationTolerance = s.durationTolerance;
      o.latencyCompensationMs = s.latencyMs + detectorOnsetBiasMs(s.algorithm);
      _check(_configure(_handle, c));
    } finally {
      calloc.free(c);
    }
  }

  void attach(NativePitchDetector detector, NativeMetronome? metronome) =>
      _check(_attach(_handle, detector.handle, metronome?.handle ?? nullptr));
  void detach() => _detach(_handle);
  void start() => _check(_start(_handle));
  void stop() => _check(_stop(_handle));
  void update() => _update(_handle);

  /// A clock sample without a metronome (tests, files).
  void submitClock(double timeMs, double quarters, int clockState) =>
      _check(_submitClock(_handle, timeMs, quarters, clockState));

  PracticeLiveState state({PitchEngineState? pitch}) {
    _check(_state(_handle, _st));
    final s = _st.ref;
    return PracticeLiveState(
      active: s.active == 1,
      attached: s.attached == 1,
      clockState: s.clockState,
      currentIndex: s.currentIndex,
      revision: s.revision,
      positionQuarters: s.positionQuarters.isNaN ? null : s.positionQuarters,
      frames: s.frames,
      notes: s.notes,
      ignoredDetections: s.ignoredDetections,
      updateMsP95: s.updateMsP95,
      updateMsMax: s.updateMsMax,
      feedbackLatencyMsP50: s.feedbackLatencyMsP50,
      feedbackLatencyMsP95: s.feedbackLatencyMsP95,
      capture: pitch?.capture ?? CaptureStatus.idle,
      captureLatencyMs: pitch?.captureLatencyMs ?? -1,
      levelDb: pitch?.levelDb ?? -120,
      overruns: pitch?.overruns ?? 0,
    );
  }

  List<NoteFeedback> readResults(int afterRevision) {
    final n = _readResults(_handle, afterRevision, _results, _resultCapacity);
    if (n < 0) throw PracticeException(1, lastError);
    return [
      for (var i = 0; i < n; i++)
        () {
          final r = (_results + i).ref;
          return NoteFeedback(
            index: r.index,
            isFinal: r.isFinal == 1,
            pitch: PitchVerdict.of(r.pitch),
            timing: TimingVerdict.of(r.timing),
            intonation: IntonationVerdict.of(r.intonation),
            duration: DurationVerdict.of(r.duration),
            rawMidi: r.rawMidi,
            detectedMidi: r.detectedMidi,
            contextCorrected: r.contextCorrected == 1,
            intonationFrames: r.intonationFrames,
            detectedId: r.detectedId,
            expectedHz: r.expectedHz,
            detectedHz: r.detectedHz,
            cents: r.cents,
            centsSpread: r.centsSpread,
            confidence: r.confidence,
            timingErrorMs: r.timingErrorMs,
            expectedDurationMs: r.expectedDurationMs,
            detectedDurationMs: r.detectedDurationMs,
            durationError: r.durationError,
            alignmentConfidence: r.alignmentConfidence,
            revision: r.revision,
            reason: _readText(r.reason, 96),
          );
        }(),
    ];
  }

  List<ExtraNoteRecord> readExtras() {
    final n = _readExtras(_handle, _extras, extraCapacity);
    if (n < 0) throw PracticeException(1, lastError);
    return [
      for (var i = 0; i < n; i++)
        () {
          final x = (_extras + i).ref;
          return ExtraNoteRecord(
            detectedId: x.detectedId,
            midi: x.midi,
            measure: x.measure,
            duringRest: x.duringRest == 1,
            isFinal: x.isFinal == 1,
            onsetQuarters: x.onsetQuarters,
            durationMs: x.durationMs,
            confidence: x.confidence,
          );
        }(),
    ];
  }

  PerformanceSummary summary() {
    final p = _summary(_handle);
    if (p == nullptr) return PerformanceSummary.empty;
    try {
      return PerformanceSummary.parse(p.toDartString());
    } finally {
      _free(p);
    }
  }

  void dispose() {
    if (_disposed) return;
    _disposed = true;
    _destroy(_handle);
    calloc.free(_results);
    calloc.free(_extras);
    calloc.free(_st);
  }
}

/// The production backend: the step 23 pitch detector (one microphone
/// session) feeding an ns_practice session that reads the metronome clock.
class NativePracticeBackend implements PracticeBackend {
  NativePracticeBackend() : _detector = NativePitchDetector(), _session = NativePracticeSession();

  final NativePitchDetector _detector;
  final NativePracticeSession _session;
  String _error = '';

  @override
  bool get captureSupported => _detector.captureSupported;
  @override
  String get lastError => _error;

  @override
  void prepare(PracticeTimeline timeline, PracticeSettings settings, Object? metronome) {
    _session.detach();
    _detector.configure(
      PitchSettings(
        algorithm: PitchAlgorithm.fromCode(settings.algorithm),
        referenceA4: settings.referenceA4,
      ),
    );
    _session.configure(settings);
    _session.setScore(timeline);
    _session.attach(_detector, metronome is NativeMetronome ? metronome : null);
  }

  @override
  void start() {
    _session.start();
    try {
      _detector.start();
    } catch (e) {
      _error = '$e';
      _session.stop();
      rethrow;
    }
  }

  @override
  void stop() {
    // Evaluate up to now while the capture still runs, then end it.
    _session.update();
    _detector.stop();
    _session.stop();
  }

  /// Advances the evaluation on the session clock (with a metronome the
  /// musical position never waits for audio), then reads its state.
  @override
  PracticeLiveState state() {
    _session.update();
    return _session.state(pitch: _detector.state());
  }
  @override
  List<NoteFeedback> readResults(int afterRevision) => _session.readResults(afterRevision);
  @override
  List<ExtraNoteRecord> readExtras() => _session.readExtras();
  @override
  PerformanceSummary summary() => _session.summary();

  @override
  LiveNote? liveNote() {
    // The newest frames are drained so the detector's queues stay small;
    // the evaluation itself receives every frame natively.
    final frames = _detector.readFrames();
    _detector.readEvents();
    for (final f in frames.reversed) {
      if (f.voiced && f.midi >= 0) {
        return LiveNote(midi: f.midi, frequencyHz: f.frequencyHz, cents: f.cents, confidence: f.confidence);
      }
    }
    return null;
  }

  @override
  void release() {
    try {
      _detector.stop();
    } catch (_) {}
    try {
      _session.stop();
    } catch (_) {}
    _session.detach();
  }

  @override
  void dispose() {
    release();
    _session.dispose();
    _detector.dispose();
  }
}
