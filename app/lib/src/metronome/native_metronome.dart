import 'dart:ffi';

import 'package:ffi/ffi.dart';

import '../native/library_loader.dart';

final class NativeMetronomeConfig extends Struct {
  @Int32()
  external int bpm;
  @Int32()
  external int numerator;
  @Int32()
  external int denominator;
  @Int32()
  external int compoundPulse;
  @Int32()
  external int subdivision;
  @Int32()
  external int sound;
  @Int32()
  external int mute;
  @Int32()
  external int visualOnly;
  @Double()
  external double volume;
  @Double()
  external double firstLevel;
  @Double()
  external double beatLevel;
  @Double()
  external double subLevel;
  @Int32()
  external int countIn;
  @Int32()
  external int practiceDuration;
  @Int32()
  external int progressEnabled;
  @Int32()
  external int progressStart;
  @Int32()
  external int progressTarget;
  @Int32()
  external int progressStep;
  @Int32()
  external int progressMeasures;
  @Int32()
  external int groupCount;
  @Array(16)
  external Array<Int32> groups;
}

final class NativeMetronomeState extends Struct {
  @Int32()
  external int running;
  @Int32()
  external int audioError;
  @Int32()
  external int bpm;
  @Int32()
  external int beat;
  @Int32()
  external int subdivision;
  @Int32()
  external int measure;
  @Int32()
  external int countingIn;
  @Uint64()
  external int serial;
  @Double()
  external double elapsedSeconds;
}

final class MetronomeHandle extends Opaque {}

class NativeMetronome {
  NativeMetronome() {
    loadNavaSync();
    final library = DynamicLibrary.open(loadedLibraryPath!);
    _create = library
        .lookupFunction<
          Pointer<MetronomeHandle> Function(),
          Pointer<MetronomeHandle> Function()
        >('ns_metronome_create');
    _destroy = library
        .lookupFunction<
          Void Function(Pointer<MetronomeHandle>),
          void Function(Pointer<MetronomeHandle>)
        >('ns_metronome_destroy');
    _start = library
        .lookupFunction<
          Int32 Function(Pointer<MetronomeHandle>),
          int Function(Pointer<MetronomeHandle>)
        >('ns_metronome_start');
    _stop = library
        .lookupFunction<
          Void Function(Pointer<MetronomeHandle>),
          void Function(Pointer<MetronomeHandle>)
        >('ns_metronome_stop');
    _configure = library
        .lookupFunction<
          Int32 Function(
            Pointer<MetronomeHandle>,
            Pointer<NativeMetronomeConfig>,
          ),
          int Function(Pointer<MetronomeHandle>, Pointer<NativeMetronomeConfig>)
        >('ns_metronome_configure');
    _state = library
        .lookupFunction<
          Int32 Function(
            Pointer<MetronomeHandle>,
            Pointer<NativeMetronomeState>,
          ),
          int Function(Pointer<MetronomeHandle>, Pointer<NativeMetronomeState>)
        >('ns_metronome_get_state');
    _handle = _create();
    if (_handle == nullptr) throw StateError('Could not allocate metronome');
  }
  late final Pointer<MetronomeHandle> Function() _create;
  late final void Function(Pointer<MetronomeHandle>) _destroy, _stop;
  late final int Function(Pointer<MetronomeHandle>) _start;
  late final int Function(
    Pointer<MetronomeHandle>,
    Pointer<NativeMetronomeConfig>,
  )
  _configure;
  late final int Function(
    Pointer<MetronomeHandle>,
    Pointer<NativeMetronomeState>,
  )
  _state;
  late final Pointer<MetronomeHandle> _handle;
  bool _disposed = false;

  void configure(void Function(NativeMetronomeConfig) fill) {
    final ptr = calloc<NativeMetronomeConfig>();
    try {
      fill(ptr.ref);
      if (_configure(_handle, ptr) != 0)
        throw StateError('Invalid metronome configuration');
    } finally {
      calloc.free(ptr);
    }
  }

  void start() {
    if (_start(_handle) != 0) throw StateError('Could not start metronome');
  }

  void stop() {
    if (!_disposed) _stop(_handle);
  }

  ({
    bool running,
    bool audioError,
    int bpm,
    int beat,
    int subdivision,
    int measure,
    bool countingIn,
    int serial,
    double elapsed,
  })
  state() {
    final ptr = calloc<NativeMetronomeState>();
    try {
      if (_state(_handle, ptr) != 0)
        throw StateError('Could not read metronome state');
      final s = ptr.ref;
      return (
        running: s.running != 0,
        audioError: s.audioError != 0,
        bpm: s.bpm,
        beat: s.beat,
        subdivision: s.subdivision,
        measure: s.measure,
        countingIn: s.countingIn != 0,
        serial: s.serial,
        elapsed: s.elapsedSeconds,
      );
    } finally {
      calloc.free(ptr);
    }
  }

  void dispose() {
    if (!_disposed) {
      _disposed = true;
      _destroy(_handle);
    }
  }
}
