// Step 23.5: state of the Pitch Detection Lab.
//
// The controller owns one native detector, polls it (30 Hz) while the
// microphone is active and keeps a bounded history for the charts and the
// export. It never fabricates readings: everything shown comes from the
// engine, and when there is no reliable reading the tuner says so.
//
// Privacy: listening starts only from an explicit user action; it stops when
// the user stops, when the Lab closes and when the app is paused or hidden.
// No audio is stored; exports contain measurements only.

import 'dart:async';
import 'dart:convert';
import 'dart:io' show Platform;

import 'package:flutter/foundation.dart';
import 'package:shared_preferences/shared_preferences.dart';

import 'microphone_access.dart';
import 'pitch_engine.dart';
import 'pitch_export.dart';
import 'pitch_models.dart';

enum PitchLabMode { simple, advanced }

/// Why listening is not active (shown to the user).
enum PitchLabProblem {
  none,
  engineUnavailable,
  captureUnsupported,
  permissionDenied,
  permissionPermanentlyDenied,
  openFailed,
  interrupted,
  pausedByApp,
}

class PitchLabController extends ChangeNotifier {
  PitchLabController({
    this.engineFactory,
    this.microphone = const MicrophoneAccess(),
    this.persist = true,
    this.pollInterval = const Duration(milliseconds: 33),
  }) {
    if (persist) _restoreFuture = _restore();
  }

  static const prefsKey = 'navasync.pitchlab.v1';

  /// Bounded histories (about 60 s of frames at the default hop).
  static const maxReadings = 6000;
  static const maxEvents = 2000;

  /// A voiced reading stays on screen (grayed) this long after the sound stops.
  static const holdMs = 350.0;
  static const waveformSamples = 2048;

  final PitchEngine Function()? engineFactory;
  final MicrophoneAccess microphone;

  /// Preferences are stored (false in tests).
  final bool persist;
  final Duration pollInterval;
  Future<void>? _restoreFuture;

  PitchEngine? _engine;
  String? engineError;
  Timer? _poll;
  Timer? _save;
  bool _disposed = false;

  // --- settings (persisted) ---
  PitchSettings settings = const PitchSettings();
  PitchLabMode mode = PitchLabMode.simple;
  double tunerTolerance = 5;
  double tunerWarning = 20;
  bool showWaveformOnMobile = false;
  String? deviceId;

  // --- live state ---
  bool listening = false;
  bool starting = false;
  PitchLabProblem problem = PitchLabProblem.none;
  String? problemDetail;
  MicrophonePermission permission = MicrophonePermission.notDetermined;
  PitchReading? latest;
  PitchReading? _lastVoiced;
  NoteEventRecord? currentNote;
  Float32List waveform = Float32List(0);
  PitchEngineState? engineState;
  List<AlgorithmInfo> algorithms = const [];
  List<InputDeviceInfo> devices = const [];
  final List<PitchReading> readings = [];
  final List<NoteEventRecord> events = [];
  bool historyTruncated = false;
  DateTime? sessionStarted;

  bool get available => _ensureEngine() != null;
  bool get captureSupported => _ensureEngine()?.captureSupported ?? false;
  bool get asksPermission => microphone.asksPermission;

  PitchEngine? _ensureEngine() {
    if (_engine != null || engineError != null) return _engine;
    try {
      final factory = engineFactory;
      if (factory == null) {
        engineError = 'No pitch engine is configured.';
        return null;
      }
      _engine = factory();
      algorithms = _engine!.algorithms();
      _engine!.configure(settings);
    } catch (e) {
      engineError = 'The MaestroVision engine could not be loaded: $e';
      _engine = null;
    }
    return _engine;
  }

  /// Loads preferences, the algorithm list and the input devices.
  Future<void> initialize() async {
    await _restoreFuture;
    final e = _ensureEngine();
    if (e == null) {
      problem = PitchLabProblem.engineUnavailable;
      _notify();
      return;
    }
    try {
      e.configure(settings);
    } on Object {
      settings = const PitchSettings();
      e.configure(settings);
    }
    permission = await microphone.status();
    await refreshDevices();
    _notify();
  }

  Future<void> refreshDevices() async {
    final e = _ensureEngine();
    if (e == null) return;
    final android = await microphone.androidInputDevices();
    devices = android.isNotEmpty ? android : e.inputDevices();
    if (deviceId != null && !devices.any((d) => d.id == deviceId)) deviceId = null;
    _notify();
  }

  /// The reading the tuner shows: the latest one, or the last voiced one
  /// for [holdMs] (then flagged by [displayHeld]) to avoid flicker between
  /// notes. Never invented.
  PitchReading? get displayReading {
    final l = latest;
    if (l == null) return null;
    if (l.voiced) return l;
    final v = _lastVoiced;
    if (v != null && l.timestampMs - v.timestampMs <= holdMs) return v;
    return l;
  }

  bool get displayHeld => latest != null && !latest!.voiced && identical(displayReading, _lastVoiced);

  TunerReadout get tuner {
    final r = displayReading;
    if (r != null && displayHeld) {
      // A held note is shown, but the tuner states that the signal is gone.
      final live = TunerReadout.of(latest, listening: listening, tolerance: tunerTolerance, warning: tunerWarning);
      return TunerReadout(zone: TunerZone.inactive, message: live.message, cents: r.cents);
    }
    return TunerReadout.of(r, listening: listening, tolerance: tunerTolerance, warning: tunerWarning);
  }

  // --- listening ------------------------------------------------------------

  /// Asks for the permission where needed and opens the microphone.
  Future<void> start() async {
    if (listening || starting) return;
    final e = _ensureEngine();
    if (e == null) {
      problem = PitchLabProblem.engineUnavailable;
      _notify();
      return;
    }
    if (!e.captureSupported) {
      problem = PitchLabProblem.captureUnsupported;
      problemDetail = 'Microphone capture is not available on this platform in this build.';
      _notify();
      return;
    }
    starting = true;
    problem = PitchLabProblem.none;
    problemDetail = null;
    _notify();
    try {
      permission = await microphone.status();
      if (permission == MicrophonePermission.notDetermined || permission == MicrophonePermission.denied) {
        permission = await microphone.request();
      }
      if (permission == MicrophonePermission.permanentlyDenied) {
        problem = PitchLabProblem.permissionPermanentlyDenied;
        return;
      }
      if (permission == MicrophonePermission.denied || permission == MicrophonePermission.notDetermined) {
        problem = PitchLabProblem.permissionDenied;
        return;
      }
      if (_disposed) return;
      e.configure(settings);
      e.setInputDevice(deviceId);
      e.reset();
      e.start();
      _clearLive();
      sessionStarted = DateTime.now();
      listening = true;
      _poll = Timer.periodic(pollInterval, (_) => pollNow());
    } catch (err) {
      problem = PitchLabProblem.openFailed;
      problemDetail = '$err';
    } finally {
      starting = false;
      _notify();
    }
  }

  /// Stops listening and releases the microphone.
  void stop({PitchLabProblem reason = PitchLabProblem.none}) {
    _poll?.cancel();
    _poll = null;
    final e = _engine;
    if (e != null && (listening || starting)) {
      e.stop();
      pollNow(notify: false);
    }
    final wasListening = listening;
    listening = false;
    latest = null;
    _lastVoiced = null;
    currentNote = null;
    if (wasListening && reason != PitchLabProblem.none) problem = reason;
    _notify();
  }

  /// App lifecycle: listening never continues in the background.
  void onAppHidden() {
    if (listening) stop(reason: PitchLabProblem.pausedByApp);
  }

  Future<void> openSystemSettings() => microphone.openSettings();

  /// Forgets the history, note events and statistics.
  void resetHistory() {
    readings.clear();
    events.clear();
    historyTruncated = false;
    _clearLive();
    try {
      _engine?.reset();
    } catch (_) {}
    _notify();
  }

  void _clearLive() {
    latest = null;
    _lastVoiced = null;
    currentNote = null;
    waveform = Float32List(0);
    readings.clear();
    events.clear();
    historyTruncated = false;
  }

  /// Reads everything the engine produced since the last poll.
  @visibleForTesting
  void pollNow({bool notify = true}) {
    final e = _engine;
    if (e == null) return;
    try {
      final frames = e.readFrames();
      if (frames.isNotEmpty) {
        readings.addAll(frames);
        if (readings.length > maxReadings) {
          readings.removeRange(0, readings.length - maxReadings);
          historyTruncated = true;
        }
        latest = frames.last;
        for (final f in frames.reversed) {
          if (f.voiced) {
            _lastVoiced = f;
            break;
          }
        }
      }
      final ev = e.readEvents();
      if (ev.isNotEmpty) {
        events.addAll(ev);
        if (events.length > maxEvents) {
          events.removeRange(0, events.length - maxEvents);
          historyTruncated = true;
        }
      }
      currentNote = e.currentNote();
      waveform = e.waveform(waveformSamples);
      engineState = e.state();
      final st = engineState!;
      if (listening && (st.capture == CaptureStatus.interrupted || st.capture == CaptureStatus.error)) {
        final reason = e.diagnostics()['capture']?['error'] as String?;
        _poll?.cancel();
        _poll = null;
        e.stop();
        listening = false;
        problem = PitchLabProblem.interrupted;
        problemDetail = reason == null || reason.isEmpty ? null : reason;
      }
    } catch (err) {
      problem = PitchLabProblem.openFailed;
      problemDetail = '$err';
      _poll?.cancel();
      _poll = null;
      listening = false;
    }
    if (notify) _notify();
  }

  // --- settings ----------------------------------------------------------------

  void setMode(PitchLabMode m) {
    if (mode == m) return;
    mode = m;
    _changed();
  }

  /// Applies engine settings; the analysis restarts (the microphone keeps
  /// running). Invalid settings are rejected with the engine's reason.
  String? applySettings(PitchSettings s) {
    final e = _ensureEngine();
    try {
      e?.configure(s);
    } catch (err) {
      try {
        e?.configure(settings);
      } catch (_) {}
      return '$err';
    }
    final captureChanged = s.sampleRate != settings.sampleRate ||
        s.captureBlock != settings.captureBlock ||
        s.unprocessedInput != settings.unprocessedInput;
    settings = s;
    _lastVoiced = null;
    latest = null;
    _changed();
    return captureChanged && listening ? 'Restart listening to apply the capture settings.' : null;
  }

  String? setAlgorithm(PitchAlgorithm a) => applySettings(settings.copyWith(algorithm: a));

  void setTunerTolerance(double tolerance, double warning) {
    tunerTolerance = tolerance.clamp(1, 25);
    tunerWarning = warning.clamp(tunerTolerance + 1, 50);
    _changed();
  }

  void setShowWaveformOnMobile(bool v) {
    showWaveformOnMobile = v;
    _changed();
  }

  /// Takes effect at the next start.
  void setDevice(String? id) {
    deviceId = id;
    _changed();
  }

  // --- export ------------------------------------------------------------------

  String export(PitchExportKind kind, {DateTime? at}) {
    final now = at ?? DateTime.now();
    return switch (kind) {
      PitchExportKind.json => pitchExportJson(
        exportedAt: now,
        settings: settings,
        readings: readings,
        events: events,
        engine: _engine?.diagnostics() ?? const {},
        platform: _platformName(),
        inputDevice: devices.where((d) => d.id == deviceId).map((d) => d.name).firstOrNull ?? 'default',
        tunerTolerance: tunerTolerance,
        truncated: historyTruncated,
      ),
      PitchExportKind.framesCsv => pitchFramesCsv(readings),
      PitchExportKind.eventsCsv => pitchEventsCsv(events),
    };
  }

  bool get hasResults => readings.isNotEmpty || events.isNotEmpty;

  static String _platformName() {
    try {
      return '${Platform.operatingSystem} ${Platform.operatingSystemVersion}';
    } catch (_) {
      return '';
    }
  }

  // --- persistence -----------------------------------------------------------------

  Map<String, Object?> toJson() => {
    'settings': settings.toJson(),
    'mode': mode.name,
    'tunerTolerance': tunerTolerance,
    'tunerWarning': tunerWarning,
    'showWaveformOnMobile': showWaveformOnMobile,
    'deviceId': deviceId,
  };

  void restoreFrom(Map<String, dynamic> j) {
    final s = j['settings'];
    if (s is Map<String, dynamic>) settings = PitchSettings.fromJson(s);
    mode = j['mode'] == 'advanced' ? PitchLabMode.advanced : PitchLabMode.simple;
    final tol = (j['tunerTolerance'] as num?)?.toDouble() ?? 5;
    final warn = (j['tunerWarning'] as num?)?.toDouble() ?? 20;
    tunerTolerance = tol.clamp(1, 25).toDouble();
    tunerWarning = warn.clamp(tunerTolerance + 1, 50).toDouble();
    showWaveformOnMobile = j['showWaveformOnMobile'] as bool? ?? false;
    deviceId = j['deviceId'] as String?;
  }

  Future<void> _restore() async {
    try {
      final prefs = await SharedPreferences.getInstance();
      final raw = prefs.getString(prefsKey);
      if (raw != null) restoreFrom(jsonDecode(raw) as Map<String, dynamic>);
    } catch (_) {
      // Defaults.
    }
  }

  void _changed() {
    _notify();
    if (!persist) return;
    _save?.cancel();
    _save = Timer(const Duration(milliseconds: 400), () async {
      try {
        final prefs = await SharedPreferences.getInstance();
        await prefs.setString(prefsKey, jsonEncode(toJson()));
      } catch (_) {}
    });
  }

  void _notify() {
    if (!_disposed) notifyListeners();
  }

  @override
  void dispose() {
    _disposed = true;
    _poll?.cancel();
    _save?.cancel();
    try {
      _engine?.dispose();
    } catch (_) {}
    _engine = null;
    super.dispose();
  }
}
