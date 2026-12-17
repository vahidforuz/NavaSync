import 'dart:async';
import 'dart:convert';
import 'dart:ffi';

import 'package:flutter/foundation.dart';
import 'package:shared_preferences/shared_preferences.dart';

import 'display_mode.dart';
import 'native_metronome.dart';
import 'tap_tempo.dart';

class MetronomeController extends ChangeNotifier {
  MetronomeController() {
    _restoreFuture = _restore();
  }
  static const _key = 'navasync.metronome.v1';
  final TapTempo _tapTempo = TapTempo();
  final Stopwatch _tapClock = Stopwatch()..start();
  NativeMetronome? _native;
  Timer? _poll;
  Timer? _save;
  late final Future<void> _restoreFuture;
  bool panelOpen = false, minimized = false, scoreContext = false;
  MetronomeDisplayMode displayMode = MetronomeDisplayMode.simple;
  bool customTimeSignature = false;
  bool running = false, audioError = false, countingIn = false;
  int bpm = 100, numerator = 4, denominator = 4, subdivision = 0, sound = 0;
  bool compoundPulse = false, mute = false, visualOnly = false;
  double volume = 1, firstLevel = 1, beatLevel = .75, subLevel = .45;
  List<int> groups = [];
  int countIn = 0, practiceDuration = 0;
  bool progressEnabled = false;
  int progressStart = 60,
      progressTarget = 120,
      progressStep = 5,
      progressMeasures = 4;
  int beat = 0, subBeat = 0, measure = 0, serial = 0;
  double elapsed = 0;
  String? error;
  bool _disposed = false;
  bool _touched = false;
  bool _displayModeTouched = false;
  bool _customMeterTouched = false;

  String get beatUnit => compoundPulse && denominator == 8 && numerator % 3 == 0
      ? 'dotted quarter note'
      : switch (denominator) {
          2 => 'half note',
          4 => 'quarter note',
          8 => 'eighth note',
          _ => 'sixteenth note',
        };
  int get beatCount => compoundPulse && denominator == 8 && numerator % 3 == 0
      ? numerator ~/ 3
      : numerator;
  String get tempoTerm => switch (bpm) {
    < 60 => 'Largo',
    < 76 => 'Adagio',
    < 108 => 'Andante',
    < 120 => 'Moderato',
    < 168 => 'Allegro',
    < 200 => 'Vivace',
    _ => 'Presto',
  };

  Future<void> _restore() async {
    try {
      final prefs = await SharedPreferences.getInstance();
      final raw = prefs.getString(_key);
      if (raw == null || _disposed) return;
      final j = jsonDecode(raw) as Map<String, dynamic>;
      if (!_displayModeTouched) {
        displayMode = MetronomeDisplayMode.parse(j['displayMode']);
      }
      if (!_customMeterTouched) {
        customTimeSignature = j['customTimeSignature'] == true;
      }
      if (!_touched) {
        int integer(String k, int fallback, int min, int max) =>
            ((j[k] as num?)?.toInt() ?? fallback).clamp(min, max);
        double level(String k, double fallback) =>
            ((j[k] as num?)?.toDouble() ?? fallback).clamp(0, 1);
        bpm = integer('bpm', 100, 20, 300);
        numerator = integer('numerator', 4, 1, 32);
        denominator = [2, 4, 8, 16].contains(j['denominator'])
            ? j['denominator'] as int
            : 4;
        subdivision = integer('subdivision', 0, 0, 3);
        sound = integer('sound', 0, 0, 3);
        compoundPulse = j['compoundPulse'] == true;
        mute = j['mute'] == true;
        visualOnly = j['visualOnly'] == true;
        scoreContext = j['scoreContext'] == true;
        volume = level('volume', 1);
        firstLevel = level('firstLevel', 1);
        beatLevel = level('beatLevel', .75);
        subLevel = level('subLevel', .45);
        final restoredGroups = (j['groups'] as List<dynamic>? ?? const [])
            .whereType<int>()
            .toList();
        groups =
            restoredGroups.length <= 16 &&
                restoredGroups.fold<int>(0, (a, b) => a + b) == numerator &&
                restoredGroups.every((v) => v > 0)
            ? restoredGroups
            : [];
        countIn = [0, 1, 2, 4].contains(j['countIn']) ? j['countIn'] as int : 0;
        practiceDuration = integer('practiceDuration', 0, 0, 86400);
        progressEnabled = j['progressEnabled'] == true;
        progressStart = integer('progressStart', 60, 20, 300);
        progressTarget = integer('progressTarget', 120, 20, 300);
        progressStep = integer('progressStep', 5, 1, 100);
        progressMeasures = integer('progressMeasures', 4, 1, 999);
      }
      notifyListeners();
    } catch (_) {
      /* Corrupt or unavailable local preferences leave defaults. */
    }
  }

  void change(void Function(MetronomeController) edit) {
    _touched = true;
    edit(this);
    bpm = bpm.clamp(20, 300);
    numerator = numerator.clamp(1, 32);
    if (groups.fold<int>(0, (a, b) => a + b) != numerator) groups = [];
    if (running) _configure();
    notifyListeners();
    _scheduleSave();
  }

  /// This only changes the view; it never calls the native audio engine.
  void setDisplayMode(MetronomeDisplayMode mode) {
    if (displayMode == mode) return;
    _displayModeTouched = true;
    displayMode = mode;
    notifyListeners();
    _scheduleSave();
  }

  /// Reveals the custom meter fields without changing the current meter.
  void showCustomTimeSignature() {
    if (customTimeSignature) return;
    _customMeterTouched = true;
    customTimeSignature = true;
    notifyListeners();
    _scheduleSave();
  }

  void setTimeSignaturePreset(int numerator, int denominator) {
    _customMeterTouched = true;
    change((m) {
      m.customTimeSignature = false;
      m.numerator = numerator;
      m.denominator = denominator;
      m.compoundPulse = denominator == 8 && numerator % 3 == 0;
    });
  }

  void _scheduleSave() {
    _save?.cancel();
    _save = Timer(
      const Duration(milliseconds: 250),
      () => unawaited(_persist()),
    );
  }

  Future<void> _persist() async {
    try {
      await _restoreFuture;
      final prefs = await SharedPreferences.getInstance();
      await prefs.setString(
        _key,
        jsonEncode({
          'bpm': bpm,
          'numerator': numerator,
          'denominator': denominator,
          'subdivision': subdivision,
          'sound': sound,
          'compoundPulse': compoundPulse,
          'mute': mute,
          'visualOnly': visualOnly,
          'scoreContext': scoreContext,
          'displayMode': displayMode.name,
          'customTimeSignature': customTimeSignature,
          'volume': volume,
          'firstLevel': firstLevel,
          'beatLevel': beatLevel,
          'subLevel': subLevel,
          'groups': groups,
          'countIn': countIn,
          'practiceDuration': practiceDuration,
          'progressEnabled': progressEnabled,
          'progressStart': progressStart,
          'progressTarget': progressTarget,
          'progressStep': progressStep,
          'progressMeasures': progressMeasures,
        }),
      );
    } catch (_) {
      if (!_disposed) {
        error = 'Could not save metronome preferences';
        notifyListeners();
      }
    }
  }

  void _configure() {
    final native = _native;
    if (native == null) return;
    native.configure((c) {
      c.bpm = bpm;
      c.numerator = numerator;
      c.denominator = denominator;
      c.compoundPulse = compoundPulse ? 1 : 0;
      c.subdivision = subdivision;
      c.sound = sound;
      c.mute = mute ? 1 : 0;
      c.visualOnly = visualOnly ? 1 : 0;
      c.volume = volume;
      c.firstLevel = firstLevel;
      c.beatLevel = beatLevel;
      c.subLevel = subLevel;
      c.countIn = countIn;
      c.practiceDuration = practiceDuration;
      c.progressEnabled = progressEnabled ? 1 : 0;
      c.progressStart = progressStart;
      c.progressTarget = progressTarget;
      c.progressStep = progressStep;
      c.progressMeasures = progressMeasures;
      c.groupCount = groups.length;
      for (var i = 0; i < 16; i++)
        c.groups[i] = i < groups.length ? groups[i] : 0;
    });
  }

  void start() {
    if (running) return;
    try {
      _native ??= NativeMetronome();
      _configure();
      _native!.start();
      running = true;
      audioError = false;
      error = null;
      beat = subBeat = measure = serial = 0;
      elapsed = 0;
      _poll ??= Timer.periodic(const Duration(milliseconds: 25), (_) => poll());
    } catch (e) {
      error = 'Metronome audio unavailable: $e';
      running = false;
    }
    notifyListeners();
  }

  void poll() {
    if (!running) return;
    try {
      final previousSerial = serial;
      final previousBpm = bpm;
      final previousSecond = elapsed.floor();
      final wasRunning = running;
      final s = _native!.state();
      running = s.running;
      audioError = s.audioError;
      if (audioError) error = 'Audio output stopped or is unavailable';
      bpm = s.bpm;
      beat = s.beat;
      subBeat = s.subdivision;
      measure = s.measure;
      serial = s.serial;
      countingIn = s.countingIn;
      elapsed = s.elapsed;
      if (!running) {
        _poll?.cancel();
        _poll = null;
        _native?.stop();
      }
      if (serial != previousSerial ||
          bpm != previousBpm ||
          elapsed.floor() != previousSecond ||
          running != wasRunning) {
        notifyListeners();
      }
    } catch (e) {
      error = '$e';
      stop();
    }
  }

  void stop() {
    _poll?.cancel();
    _poll = null;
    _native?.stop();
    running = false;
    countingIn = false;
    notifyListeners();
  }

  void toggle() {
    running ? stop() : start();
  }

  void tap() {
    final value = _tapTempo.tap(_tapClock.elapsedMicroseconds);
    if (value != null) change((m) => m.bpm = value);
  }

  void showPanel() {
    panelOpen = true;
    minimized = false;
    notifyListeners();
  }

  void hidePanel() {
    panelOpen = false;
    notifyListeners();
  }

  void minimize() {
    minimized = true;
    notifyListeners();
  }

  void disposeNative() {
    stop();
    _native?.dispose();
    _native = null;
  }

  @override
  void dispose() {
    _disposed = true;
    _save?.cancel();
    unawaited(_persist());
    disposeNative();
    super.dispose();
  }
}
