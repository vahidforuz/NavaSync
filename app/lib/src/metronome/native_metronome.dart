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
  @Double()
  external double heardQuarters;
  @Int32()
  external int paused;
}

final class NativeFollowMeasure extends Struct {
  @Double()
  external double lengthQuarters;
  @Int32()
  external int numerator;
  @Int32()
  external int denominator;
  @Int32()
  external int compoundPulse;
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
    _pause = library
        .lookupFunction<
          Void Function(Pointer<MetronomeHandle>),
          void Function(Pointer<MetronomeHandle>)
        >('ns_metronome_pause');
    _resume = library
        .lookupFunction<
          Void Function(Pointer<MetronomeHandle>),
          void Function(Pointer<MetronomeHandle>)
        >('ns_metronome_resume');
    _followPlan = library
        .lookupFunction<
          Int32 Function(
            Pointer<MetronomeHandle>,
            Pointer<NativeFollowMeasure>,
            Int32,
            Int32,
            Int32,
          ),
          int Function(
            Pointer<MetronomeHandle>,
            Pointer<NativeFollowMeasure>,
            int,
            int,
            int,
          )
        >('ns_metronome_set_follow_plan');
    _followStart = library
        .lookupFunction<
          Int32 Function(Pointer<MetronomeHandle>, Double),
          int Function(Pointer<MetronomeHandle>, double)
        >('ns_metronome_set_follow_start');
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
  late final void Function(Pointer<MetronomeHandle>) _pause, _resume;
  late final int Function(
    Pointer<MetronomeHandle>,
    Pointer<NativeFollowMeasure>,
    int,
    int,
    int,
  )
  _followPlan;
  late final int Function(Pointer<MetronomeHandle>, double) _followStart;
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

  /// The native handle, for a Performance Evaluation session that reads the
  /// metronome's clock (ns_practice_attach). The metronome keeps ownership.
  Pointer<MetronomeHandle> get handle => _handle;
  bool _disposed = false;

  void configure(void Function(NativeMetronomeConfig) fill) {
    final ptr = calloc<NativeMetronomeConfig>();
    try {
      fill(ptr.ref);
      if (_configure(_handle, ptr) != 0) {
        throw StateError('Invalid metronome configuration');
      }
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

  void setFollowPlan(
    List<({double length, int numerator, int denominator, bool compound})>
    measures, {
    int repeatStart = -1,
    int repeatEnd = -1,
  }) {
    final ptr = calloc<NativeFollowMeasure>(measures.length);
    try {
      for (var i = 0; i < measures.length; i++) {
        ptr[i].lengthQuarters = measures[i].length;
        ptr[i].numerator = measures[i].numerator;
        ptr[i].denominator = measures[i].denominator;
        ptr[i].compoundPulse = measures[i].compound ? 1 : 0;
      }
      if (_followPlan(_handle, ptr, measures.length, repeatStart, repeatEnd) !=
          0) {
        throw StateError('Invalid score follow plan');
      }
    } finally {
      calloc.free(ptr);
    }
  }

  void setFollowStart(double quarter) {
    if (_followStart(_handle, quarter) != 0) {
      throw StateError('Invalid score starting position');
    }
  }

  void pause() {
    if (!_disposed) _pause(_handle);
  }

  void resume() {
    if (!_disposed) _resume(_handle);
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
    double heardQuarters,
    bool paused,
  })
  state() {
    final ptr = calloc<NativeMetronomeState>();
    try {
      if (_state(_handle, ptr) != 0) {
        throw StateError('Could not read metronome state');
      }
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
        heardQuarters: s.heardQuarters,
        paused: s.paused != 0,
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
