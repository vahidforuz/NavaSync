// Step 23: Dart FFI bindings of the native pitch detector (ns_pitch_* in
// bindings/c_api/include/navasync/navasync_c.h, ABI 13). Struct layouts
// mirror the C header; their sizes are checked by [NativePitchDetector.layoutOk]
// and by tests/capi/test_pitch.cpp.

import 'dart:convert';
import 'dart:ffi';
import 'dart:typed_data';

import 'package:ffi/ffi.dart';

import '../native/library_loader.dart';
import 'pitch_engine.dart';
import 'pitch_models.dart';

final class NativePitchConfig extends Struct {
  @Int32()
  external int algorithm;
  @Int32()
  external int sampleRate;
  @Int32()
  external int windowSize;
  @Int32()
  external int hopSize;
  @Int32()
  external int captureBlock;
  @Int32()
  external int smoothingFrames;
  @Int32()
  external int stabilityFrames;
  @Int32()
  external int preferFlats;
  @Int32()
  external int unprocessedInput;
  @Int32()
  external int reserved;
  @Double()
  external double minFrequencyHz;
  @Double()
  external double maxFrequencyHz;
  @Double()
  external double referenceA4;
  @Double()
  external double silenceThresholdDb;
  @Double()
  external double noiseMarginDb;
  @Double()
  external double confidenceThreshold;
  @Double()
  external double stabilityCents;
  @Double()
  external double minNoteMs;
  @Double()
  external double releaseMs;
  @Double()
  external double reattackDb;
}

final class NativePitchFrame extends Struct {
  @Int64()
  external int index;
  @Double()
  external double timestampMs;
  @Double()
  external double frequencyHz;
  @Double()
  external double rawFrequencyHz;
  @Double()
  external double cents;
  @Double()
  external double confidence;
  @Double()
  external double levelDb;
  @Double()
  external double peak;
  @Double()
  external double noiseFloorDb;
  @Double()
  external double processingMs;
  @Double()
  external double latencyMs;
  @Int32()
  external int status;
  @Int32()
  external int voiced;
  @Int32()
  external int midi;
  @Int32()
  external int octave;
  @Int32()
  external int clipped;
  @Int32()
  external int octaveCorrected;
  @Int32()
  external int algorithm;
  @Int32()
  external int reserved;
  @Array(8)
  external Array<Uint8> noteName;
}

final class NativePitchNoteEvent extends Struct {
  @Int64()
  external int id;
  @Double()
  external double onsetMs;
  @Double()
  external double offsetMs;
  @Double()
  external double durationMs;
  @Double()
  external double averageFrequencyHz;
  @Double()
  external double averageConfidence;
  @Double()
  external double averageCents;
  @Double()
  external double stabilityCents;
  @Double()
  external double peakLevelDb;
  @Int32()
  external int midi;
  @Int32()
  external int octave;
  @Int32()
  external int frameCount;
  @Int32()
  external int reattack;
  @Int32()
  external int open;
  @Int32()
  external int reserved;
  @Array(8)
  external Array<Uint8> noteName;
}

final class NativePitchState extends Struct {
  @Int32()
  external int listening;
  @Int32()
  external int captureStatus;
  @Int32()
  external int algorithm;
  @Int32()
  external int windowSize;
  @Int32()
  external int hopSize;
  @Int32()
  external int sampleRate;
  @Int64()
  external int frames;
  @Int64()
  external int voicedFrames;
  @Int64()
  external int stableFrames;
  @Int64()
  external int noteEvents;
  @Int64()
  external int octaveCorrections;
  @Int64()
  external int overruns;
  @Int64()
  external int droppedResults;
  @Int64()
  external int invalidSamples;
  @Int64()
  external int clippedFrames;
  @Double()
  external double elapsedMs;
  @Double()
  external double averageProcessingMs;
  @Double()
  external double maxProcessingMs;
  @Double()
  external double captureLatencyMs;
  @Double()
  external double levelDb;
  @Double()
  external double noiseFloorDb;
  @Double()
  external double cpuLoad;
}

final class PitchHandle extends Opaque {}

/// Engine settings read from a native configuration.
PitchSettings settingsFromNative(NativePitchConfig c) => PitchSettings(
  algorithm: PitchAlgorithm.fromCode(c.algorithm),
  sampleRate: c.sampleRate,
  windowSize: c.windowSize,
  hopSize: c.hopSize,
  captureBlock: c.captureBlock,
  smoothingFrames: c.smoothingFrames,
  stabilityFrames: c.stabilityFrames,
  preferFlats: c.preferFlats != 0,
  unprocessedInput: c.unprocessedInput != 0,
  minFrequencyHz: c.minFrequencyHz,
  maxFrequencyHz: c.maxFrequencyHz,
  referenceA4: c.referenceA4,
  silenceThresholdDb: c.silenceThresholdDb,
  noiseMarginDb: c.noiseMarginDb,
  confidenceThreshold: c.confidenceThreshold,
  stabilityCents: c.stabilityCents,
  minNoteMs: c.minNoteMs,
  releaseMs: c.releaseMs,
  reattackDb: c.reattackDb,
);

/// Writes [s] into a native configuration.
void applySettings(PitchSettings s, NativePitchConfig c) {
  c
    ..algorithm = s.algorithm.code
    ..sampleRate = s.sampleRate
    ..windowSize = s.windowSize
    ..hopSize = s.hopSize
    ..captureBlock = s.captureBlock
    ..smoothingFrames = s.smoothingFrames
    ..stabilityFrames = s.stabilityFrames
    ..preferFlats = s.preferFlats ? 1 : 0
    ..unprocessedInput = s.unprocessedInput ? 1 : 0
    ..minFrequencyHz = s.minFrequencyHz
    ..maxFrequencyHz = s.maxFrequencyHz
    ..referenceA4 = s.referenceA4
    ..silenceThresholdDb = s.silenceThresholdDb
    ..noiseMarginDb = s.noiseMarginDb
    ..confidenceThreshold = s.confidenceThreshold
    ..stabilityCents = s.stabilityCents
    ..minNoteMs = s.minNoteMs
    ..releaseMs = s.releaseMs
    ..reattackDb = s.reattackDb;
}

/// Raised when a native pitch call fails; [code] is the ns_status.
class PitchException implements Exception {
  PitchException(this.code, this.message);
  final int code;
  final String message;
  static const invalidArgument = 1, io = 2, unsupported = 3, state = 6;
  @override
  String toString() => message;
}

String _name(Array<Uint8> a) {
  final bytes = <int>[];
  for (var i = 0; i < 8; i++) {
    final b = a[i];
    if (b == 0) break;
    bytes.add(b);
  }
  return utf8.decode(bytes, allowMalformed: true);
}

/// One native detector. Owns its handle and scratch buffers; [dispose]
/// stops capture and frees everything.
class NativePitchDetector implements PitchEngine {
  NativePitchDetector() {
    loadNavaSync();
    final lib = DynamicLibrary.open(loadedLibraryPath!);
    _create = lib.lookupFunction<Pointer<PitchHandle> Function(), Pointer<PitchHandle> Function()>(
      'ns_pitch_create',
    );
    _destroy = lib.lookupFunction<Void Function(Pointer<PitchHandle>), void Function(Pointer<PitchHandle>)>(
      'ns_pitch_destroy',
    );
    _defaults = lib.lookupFunction<Void Function(Pointer<NativePitchConfig>), void Function(Pointer<NativePitchConfig>)>(
      'ns_pitch_default_config',
    );
    _configure = lib.lookupFunction<
      Int32 Function(Pointer<PitchHandle>, Pointer<NativePitchConfig>),
      int Function(Pointer<PitchHandle>, Pointer<NativePitchConfig>)
    >('ns_pitch_configure');
    _setDevice = lib.lookupFunction<
      Int32 Function(Pointer<PitchHandle>, Pointer<Utf8>),
      int Function(Pointer<PitchHandle>, Pointer<Utf8>)
    >('ns_pitch_set_input_device');
    _supported = lib.lookupFunction<Int32 Function(), int Function()>('ns_pitch_capture_supported');
    _devices = lib.lookupFunction<Pointer<Utf8> Function(), Pointer<Utf8> Function()>('ns_pitch_input_devices_json');
    _algorithms = lib.lookupFunction<Pointer<Utf8> Function(), Pointer<Utf8> Function()>('ns_pitch_algorithms_json');
    _start = lib.lookupFunction<Int32 Function(Pointer<PitchHandle>), int Function(Pointer<PitchHandle>)>(
      'ns_pitch_start',
    );
    _stop = lib.lookupFunction<Void Function(Pointer<PitchHandle>), void Function(Pointer<PitchHandle>)>(
      'ns_pitch_stop',
    );
    _reset = lib.lookupFunction<Int32 Function(Pointer<PitchHandle>), int Function(Pointer<PitchHandle>)>(
      'ns_pitch_reset',
    );
    _submit = lib.lookupFunction<
      Int32 Function(Pointer<PitchHandle>, Pointer<Float>, Int32, Int64),
      int Function(Pointer<PitchHandle>, Pointer<Float>, int, int)
    >('ns_pitch_submit');
    _finish = lib.lookupFunction<Int32 Function(Pointer<PitchHandle>), int Function(Pointer<PitchHandle>)>(
      'ns_pitch_finish',
    );
    _readFrames = lib.lookupFunction<
      Int32 Function(Pointer<PitchHandle>, Pointer<NativePitchFrame>, Int32),
      int Function(Pointer<PitchHandle>, Pointer<NativePitchFrame>, int)
    >('ns_pitch_read_frames');
    _readEvents = lib.lookupFunction<
      Int32 Function(Pointer<PitchHandle>, Pointer<NativePitchNoteEvent>, Int32),
      int Function(Pointer<PitchHandle>, Pointer<NativePitchNoteEvent>, int)
    >('ns_pitch_read_events');
    _current = lib.lookupFunction<
      Int32 Function(Pointer<PitchHandle>, Pointer<NativePitchNoteEvent>),
      int Function(Pointer<PitchHandle>, Pointer<NativePitchNoteEvent>)
    >('ns_pitch_current_note');
    _waveform = lib.lookupFunction<
      Int32 Function(Pointer<PitchHandle>, Pointer<Float>, Int32),
      int Function(Pointer<PitchHandle>, Pointer<Float>, int)
    >('ns_pitch_read_waveform');
    _state = lib.lookupFunction<
      Int32 Function(Pointer<PitchHandle>, Pointer<NativePitchState>),
      int Function(Pointer<PitchHandle>, Pointer<NativePitchState>)
    >('ns_pitch_get_state');
    _diagnostics = lib.lookupFunction<Pointer<Utf8> Function(Pointer<PitchHandle>), Pointer<Utf8> Function(Pointer<PitchHandle>)>(
      'ns_pitch_diagnostics_json',
    );
    _lastError = lib.lookupFunction<Pointer<Utf8> Function(), Pointer<Utf8> Function()>('ns_last_error');
    _free = lib.lookupFunction<Void Function(Pointer<Utf8>), void Function(Pointer<Utf8>)>('ns_string_free');
    _handle = _create();
    if (_handle == nullptr) throw PitchException(7, 'The pitch detector could not be created.');
  }

  static const frameCapacity = 256;
  static const eventCapacity = 64;
  static const waveformCapacity = 4096;

  late final Pointer<PitchHandle> Function() _create;
  late final void Function(Pointer<PitchHandle>) _destroy;
  late final void Function(Pointer<NativePitchConfig>) _defaults;
  late final int Function(Pointer<PitchHandle>, Pointer<NativePitchConfig>) _configure;
  late final int Function(Pointer<PitchHandle>, Pointer<Utf8>) _setDevice;
  late final int Function() _supported;
  late final Pointer<Utf8> Function() _devices, _algorithms, _lastError;
  late final int Function(Pointer<PitchHandle>) _start, _reset, _finish;
  late final void Function(Pointer<PitchHandle>) _stop;
  late final int Function(Pointer<PitchHandle>, Pointer<Float>, int, int) _submit;
  late final int Function(Pointer<PitchHandle>, Pointer<NativePitchFrame>, int) _readFrames;
  late final int Function(Pointer<PitchHandle>, Pointer<NativePitchNoteEvent>, int) _readEvents;
  late final int Function(Pointer<PitchHandle>, Pointer<NativePitchNoteEvent>) _current;
  late final int Function(Pointer<PitchHandle>, Pointer<Float>, int) _waveform;
  late final int Function(Pointer<PitchHandle>, Pointer<NativePitchState>) _state;
  late final Pointer<Utf8> Function(Pointer<PitchHandle>) _diagnostics;
  late final void Function(Pointer<Utf8>) _free;

  late Pointer<PitchHandle> _handle;
  final Pointer<NativePitchFrame> _frames = calloc<NativePitchFrame>(frameCapacity);
  final Pointer<NativePitchNoteEvent> _events = calloc<NativePitchNoteEvent>(eventCapacity);
  final Pointer<NativePitchState> _st = calloc<NativePitchState>();
  final Pointer<Float> _wave = calloc<Float>(waveformCapacity);
  bool _disposed = false;

  /// Struct sizes agree with the C header (128, 104, 152, 120 bytes).
  /// The native handle, for attaching a Performance Evaluation session
  /// (ns_practice_attach). The detector keeps ownership.
  Pointer<PitchHandle> get handle => _handle;

  static bool get layoutOk =>
      sizeOf<NativePitchFrame>() == 128 &&
      sizeOf<NativePitchNoteEvent>() == 104 &&
      sizeOf<NativePitchState>() == 152 &&
      sizeOf<NativePitchConfig>() == 120;

  @override
  bool get captureSupported => _supported() == 1;

  String _takeString(Pointer<Utf8> p) {
    if (p == nullptr) return '';
    try {
      return p.toDartString();
    } finally {
      _free(p);
    }
  }

  @override
  String get lastError => _takeString(_lastError());

  void _check(int status) {
    if (status != 0) throw PitchException(status, lastError);
  }

  /// The engine's default settings.
  @override
  PitchSettings defaults() {
    final c = calloc<NativePitchConfig>();
    try {
      _defaults(c);
      return settingsFromNative(c.ref);
    } finally {
      calloc.free(c);
    }
  }

  @override
  void configure(PitchSettings settings) {
    final c = calloc<NativePitchConfig>();
    try {
      _defaults(c);
      applySettings(settings, c.ref);
      _check(_configure(_handle, c));
    } finally {
      calloc.free(c);
    }
  }

  @override
  void setInputDevice(String? id) {
    final s = (id ?? '').toNativeUtf8();
    try {
      _check(_setDevice(_handle, s));
    } finally {
      calloc.free(s);
    }
  }

  /// Devices the engine can enumerate (Linux). Android lists them through
  /// the platform channel instead.
  @override
  List<InputDeviceInfo> inputDevices() {
    final json = jsonDecode(_takeString(_devices())) as Map<String, dynamic>;
    return [
      for (final d in (json['devices'] as List? ?? const []))
        InputDeviceInfo(
          id: d['id'] as String,
          name: d['name'] as String,
          isDefault: d['default'] as bool? ?? false,
        ),
    ];
  }

  @override
  List<AlgorithmInfo> algorithms() {
    final list = jsonDecode(_takeString(_algorithms())) as List;
    return [for (final a in list) AlgorithmInfo.fromJson(a as Map<String, dynamic>)];
  }

  @override
  void start() => _check(_start(_handle));
  @override
  void stop() => _stop(_handle);
  @override
  void reset() => _check(_reset(_handle));
  @override
  void finish() => _check(_finish(_handle));

  /// Analyses samples synchronously (not while listening).
  @override
  void submit(Float32List samples, {int timestampNs = -1}) {
    if (samples.isEmpty) return;
    final p = calloc<Float>(samples.length);
    try {
      p.asTypedList(samples.length).setAll(0, samples);
      _check(_submit(_handle, p, samples.length, timestampNs));
    } finally {
      calloc.free(p);
    }
  }

  @override
  List<PitchReading> readFrames() {
    final out = <PitchReading>[];
    for (;;) {
      final n = _readFrames(_handle, _frames, frameCapacity);
      if (n <= 0) break;
      for (var i = 0; i < n; i++) {
        out.add(_reading((_frames + i).ref));
      }
      if (n < frameCapacity) break;
    }
    return out;
  }

  @override
  List<NoteEventRecord> readEvents() {
    final out = <NoteEventRecord>[];
    for (;;) {
      final n = _readEvents(_handle, _events, eventCapacity);
      if (n <= 0) break;
      for (var i = 0; i < n; i++) {
        out.add(_event((_events + i).ref));
      }
      if (n < eventCapacity) break;
    }
    return out;
  }

  @override
  NoteEventRecord? currentNote() => _current(_handle, _events) == 1 ? _event(_events.ref) : null;

  /// The newest [count] analysed samples (oldest first).
  @override
  Float32List waveform(int count) {
    final n = count.clamp(0, waveformCapacity);
    if (_waveform(_handle, _wave, n) != n) return Float32List(0);
    return Float32List.fromList(_wave.asTypedList(n));
  }

  @override
  PitchEngineState state() {
    _check(_state(_handle, _st));
    final s = _st.ref;
    return PitchEngineState(
      listening: s.listening == 1,
      capture: CaptureStatus.fromCode(s.captureStatus),
      algorithm: PitchAlgorithm.fromCode(s.algorithm),
      windowSize: s.windowSize,
      hopSize: s.hopSize,
      sampleRate: s.sampleRate,
      frames: s.frames,
      voicedFrames: s.voicedFrames,
      stableFrames: s.stableFrames,
      noteEvents: s.noteEvents,
      octaveCorrections: s.octaveCorrections,
      overruns: s.overruns,
      droppedResults: s.droppedResults,
      invalidSamples: s.invalidSamples,
      clippedFrames: s.clippedFrames,
      elapsedMs: s.elapsedMs,
      averageProcessingMs: s.averageProcessingMs,
      maxProcessingMs: s.maxProcessingMs,
      captureLatencyMs: s.captureLatencyMs,
      levelDb: s.levelDb,
      noiseFloorDb: s.noiseFloorDb,
      cpuLoad: s.cpuLoad,
    );
  }

  @override
  Map<String, dynamic> diagnostics() {
    final s = _takeString(_diagnostics(_handle));
    return s.isEmpty ? const {} : jsonDecode(s) as Map<String, dynamic>;
  }

  PitchReading _reading(NativePitchFrame f) => PitchReading(
    index: f.index,
    timestampMs: f.timestampMs,
    status: FrameStatus.fromCode(f.status),
    voiced: f.voiced == 1,
    frequencyHz: f.frequencyHz,
    rawFrequencyHz: f.rawFrequencyHz,
    midi: f.midi,
    octave: f.octave,
    cents: f.cents,
    noteName: _name(f.noteName),
    confidence: f.confidence,
    levelDb: f.levelDb,
    peak: f.peak,
    noiseFloorDb: f.noiseFloorDb,
    clipped: f.clipped == 1,
    octaveCorrected: f.octaveCorrected == 1,
    processingMs: f.processingMs,
    latencyMs: f.latencyMs,
    algorithm: PitchAlgorithm.fromCode(f.algorithm),
  );

  NoteEventRecord _event(NativePitchNoteEvent e) => NoteEventRecord(
    id: e.id,
    midi: e.midi,
    octave: e.octave,
    noteName: _name(e.noteName),
    onsetMs: e.onsetMs,
    offsetMs: e.offsetMs,
    durationMs: e.durationMs,
    averageFrequencyHz: e.averageFrequencyHz,
    averageConfidence: e.averageConfidence,
    averageCents: e.averageCents,
    stabilityCents: e.stabilityCents,
    peakLevelDb: e.peakLevelDb,
    frameCount: e.frameCount,
    reattack: e.reattack == 1,
    open: e.open == 1,
  );

  /// Stops capture and frees the native handle and buffers (idempotent).
  @override
  void dispose() {
    if (_disposed) return;
    _disposed = true;
    _destroy(_handle);
    _handle = nullptr;
    calloc.free(_frames);
    calloc.free(_events);
    calloc.free(_st);
    calloc.free(_wave);
  }
}
