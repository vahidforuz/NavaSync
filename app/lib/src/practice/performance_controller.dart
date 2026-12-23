// Step 24.12: lifecycle of a Performance Evaluation session.
//
//   idle → preparing → count-in → listening ⇄ paused → completed | stopped
//
// The clock is the Follow Score metronome (reused: tempo, count-in, audible
// or visual beat, cursor, auto-scroll); the microphone and pitch detection
// are the step 23 engine (one microphone session); the native session reads
// both and evaluates. Dart only polls results for presentation.
//
// Privacy: audio is analysed in memory and never stored or sent; the
// microphone is open only between start and the end of the session; results
// are exported only by explicit user actions.

import 'dart:async';
import 'dart:convert';
import 'dart:math' as math;

import 'package:flutter/foundation.dart';
import 'package:shared_preferences/shared_preferences.dart';

import '../metronome/metronome_controller.dart';
import '../pitch/pitch_models.dart';
import 'practice_engine.dart';
import 'practice_models.dart';
import 'practice_timeline.dart';

enum PracticePhase {
  idle('Ready'),
  preparing('Preparing'),
  countIn('Count-in'),
  listening('Listening'),
  paused('Paused'),
  completed('Completed'),
  stopped('Stopped'),
  error('Error');

  const PracticePhase(this.label);
  final String label;
  bool get active => this == preparing || this == countIn || this == listening || this == paused;
  bool get finished => this == completed || this == stopped;
}

/// The Follow Score clock as Performance Evaluation uses it. It is the one
/// authoritative musical clock of a session: tempo, count-in, beat, cursor,
/// current measure and current expected note all derive from it.
abstract interface class PracticeClock {
  /// The native metronome (for the session's clock); null in tests.
  Object? get nativeHandle;

  /// Shown in diagnostics.
  String get sourceLabel;

  /// Gives the session the transport for its duration (the metronome's own
  /// controls are routed to [owner]); [release] restores normal control.
  void claim(TransportOwner owner);
  void release(TransportOwner owner);
  bool get running;
  bool get paused;
  bool get countingIn;
  bool get completed;
  double get position;
  int get bpm;
  bool get compoundPulse;

  /// Starts following from [fromQuarters] with the configured count-in;
  /// returns why it could not start, or null.
  String? startFollow(double fromQuarters);
  void pause();
  void resume();
  void stop();
}

/// [PracticeClock] over the application's metronome (Follow Score mode).
/// Every transport call is made as the owner, so the routing in
/// [MetronomeController] never sends it back to the session.
class MetronomePracticeClock implements PracticeClock {
  MetronomePracticeClock(this.m);
  final MetronomeController m;

  @override
  Object? get nativeHandle => m.ensureNative();
  @override
  String get sourceLabel => 'Follow Score metronome (native, ${m.visualOnly || !m.followSound ? 'visual beat' : 'audible'})';
  @override
  void claim(TransportOwner owner) => m.claim(owner);
  @override
  void release(TransportOwner owner) => m.release(owner);
  @override
  bool get running => m.running;
  @override
  bool get paused => m.paused;
  @override
  bool get countingIn => m.countingIn;
  @override
  bool get completed => m.completed;
  @override
  double get position => m.heardQuarters;
  @override
  int get bpm => m.bpm;
  @override
  bool get compoundPulse => m.compoundPulse;

  @override
  String? startFollow(double fromQuarters) => m.asOwner(() {
    // The evaluated range defines where the session ends: measure
    // repetition, the tempo trainer and the practice time limit are
    // suspended while the session owns the metronome (MetronomeController).
    if (m.running) m.stop();
    if (!m.followScore) m.setOperatingMode(true);
    m.error = null;
    m.setStartPosition(fromQuarters, play: true);
    if (!m.running) return m.error ?? 'Follow Score could not start.';
    return null;
  });

  @override
  void pause() => m.asOwner(m.pause);
  @override
  void resume() => m.asOwner(m.resume);
  @override
  void stop() => m.asOwner(() {
    if (m.running) m.stop();
  });
}

/// Settings persistence (SharedPreferences in the app; in memory in tests).
abstract interface class PracticeSettingsStore {
  Future<String?> load();
  Future<void> save(String json);
}

class SharedPreferencesPracticeStore implements PracticeSettingsStore {
  static const key = 'navasync.performance.v1';
  @override
  Future<String?> load() async => (await SharedPreferences.getInstance()).getString(key);
  @override
  Future<void> save(String json) async => (await SharedPreferences.getInstance()).setString(key, json);
}

class PerformanceController extends ChangeNotifier implements TransportOwner {
  PerformanceController({
    required PracticeBackend Function() backend,
    required this.clock,
    required this.timelineFor,
    required this.requestMicrophone,
    this.scoreStillCurrent,
    this.blockedReason,
    this.incompleteNotice,
    this.onLockChanged,
    PracticeSettingsStore? store,
    this.pollInterval = const Duration(milliseconds: 25),
  }) : _backendFactory = backend,
       _store = store ?? SharedPreferencesPracticeStore() {
    _restore();
  }

  final PracticeBackend Function() _backendFactory;
  final PracticeClock clock;

  /// Builds the expected timeline for the settings (from the digital score).
  final PracticeTimeline Function(PracticeSettings settings, {required int bpm, required bool compoundPulse}) timelineFor;

  /// Asks for microphone access (Android runtime permission; true elsewhere).
  final Future<bool> Function() requestMicrophone;
  final bool Function()? scoreStillCurrent;

  /// Feature 20: why no session may start now (the score is still being
  /// recognized), or null.
  final String? Function()? blockedReason;

  /// Feature 20: pages missing from the digital score (not recognized),
  /// shown with the session so that it is not taken for the whole score.
  final String? Function()? incompleteNotice;

  /// Editing of the score is blocked while a session is active.
  final void Function(bool locked)? onLockChanged;
  final PracticeSettingsStore _store;
  final Duration pollInterval;

  PracticeBackend? _backend;
  Timer? _poll;
  bool _disposed = false;
  int _polls = 0;

  PracticeSettings settings = const PracticeSettings();

  /// The settings the current (or last) session was started with. Results,
  /// colours, legend, report and export are read with these: criteria changed
  /// after a session apply to the next one.
  PracticeSettings? _sessionSettings;
  PracticeSettings get sessionSettings => _sessionSettings ?? settings;

  /// What the shown results were graded on (before a session: the selection).
  EvaluationCriteria get sessionCriteria =>
      (active || phase.finished ? sessionSettings : settings).effectiveCriteria;

  /// Why Start is not possible with the selected criteria, or null.
  String? get criteriaProblem => settings.criteriaProblem();
  PracticePhase phase = PracticePhase.idle;
  PracticeTimeline timeline = PracticeTimeline.empty;
  final Map<int, NoteFeedback> results = {};
  List<ExtraNoteRecord> extras = const [];
  PerformanceSummary summary = PerformanceSummary.empty;
  PracticeLiveState live = const PracticeLiveState();
  LiveNote? liveNote;
  String? error;

  /// Information about the last session (why it stopped, warnings).
  String? notice;
  int _revision = 0;

  /// Tempo at the start of the session, and the range actually played (a
  /// supported BPM change during the session is followed by the evaluation).
  int bpmUsed = 0, bpmMin = 0, bpmMax = 0;
  DateTime? startedAt;

  /// Why the evaluation lags or why the session stopped (diagnostics).
  String? stallReason;
  int _lastFrames = -1;
  DateTime? _framesChangedAt, _positionChangedAt;
  double _lastPosition = double.nan;
  int? _loggedMeasure;

  /// Diagnostics logging (debug builds, or NAVASYNC_FOLLOW_DEBUG=1).
  static bool get diagnostics => MetronomeController.diagnostics;

  @override
  String get ownerLabel => 'Performance Evaluation';
  @override
  void ownerPause() => pause();
  @override
  void ownerResume() => resume();
  @override
  void ownerStop() => stop();

  /// UI state.
  bool panelOpen = false, overlayVisible = true, reportOpen = false;

  /// Recognition warnings (the colours recognition gives uncertain notation)
  /// stay visible during practice only when the user asks for them; the two
  /// overlays are independent and can be toggled separately.
  bool recognitionMarksVisible = false;

  /// True while the score should be drawn without recognition colours.
  final ValueNotifier<bool> recognitionColorsHidden = ValueNotifier(false);

  /// Performance feedback is drawn on the score: during a session, and
  /// after it while the panel stays open (results are kept until the next
  /// session; closing the panel returns the score to its normal look).
  bool get feedbackVisible => overlayVisible && (active || (panelOpen && phase.finished && results.isNotEmpty));

  void _syncScoreColors() {
    recognitionColorsHidden.value = feedbackVisible && !recognitionMarksVisible;
  }

  void setRecognitionMarksVisible(bool v) {
    recognitionMarksVisible = v;
    _syncScoreColors();
    notifyListeners();
  }

  /// Index of the selected expected note (details), or null.
  int? selectedNote;

  bool get active => phase.active;
  bool get microphoneOn => active && phase != PracticePhase.preparing;
  bool get hasReport => phase.finished && summary.available;

  /// The expected note at the score clock's position (the same clock as the
  /// Follow Score cursor): the note sounding there, else the next one.
  /// -1 when no session runs or after the last note.
  int get currentIndex => active ? indexAt(clock.position) : -1;

  /// The note the evaluation has reached (it may wait briefly for audio).
  int get evaluatedIndex => live.currentIndex;

  int indexAt(double q) {
    final notes = timeline.notes;
    var lo = 0, hi = notes.length;
    // First note whose end is after q (notes are sorted by onset). Exact,
    // half-open intervals, like the follow cursor: at a boundary both name
    // the same note and measure.
    while (lo < hi) {
      final mid = (lo + hi) >> 1;
      final n = notes[mid];
      if (n.onsetQuarters + n.durationQuarters <= q) {
        lo = mid + 1;
      } else {
        hi = mid;
      }
    }
    return lo < notes.length ? lo : -1;
  }

  /// The practice measure at the playing position.
  PracticeMeasure? get currentPracticeMeasure {
    final q = clock.position;
    for (final m in timeline.measures) {
      if (q >= m.startQuarters && q < m.endQuarters) return m;
    }
    return null;
  }

  int get finalCount => [
    for (final e in results.entries)
      if (e.value.isFinal && e.key < timeline.notes.length && !timeline.notes[e.key].rest) e,
  ].length;
  int get pendingCount => timeline.notes.where((n) => !n.rest).length - finalCount;

  /// The practice measure of [note] (measure numbers are unique in a timeline).
  PracticeMeasure? measureOf(ExpectedNote note) {
    for (final m in timeline.measures) {
      if (m.number == note.measure) return m;
    }
    return null;
  }

  /// True when the playing position has passed the end of note [i].
  bool passed(int i) {
    if (!active || i < 0 || i >= timeline.notes.length) return false;
    final n = timeline.notes[i];
    return clock.position >= n.onsetQuarters + n.durationQuarters;
  }

  /// Notes the cursor has passed whose result is not final yet (waiting for
  /// the audio delivery allowance, the timing window, or an earlier note).
  int get passedNotFinalCount {
    var k = 0;
    for (var i = 0; i < timeline.notes.length; i++) {
      if (!timeline.notes[i].rest && passed(i) && results[i]?.isFinal != true) k++;
    }
    return k;
  }

  /// What the score overlay shows for note [i] (null: nothing). A note the
  /// cursor has passed is never blank: until its verdict is final it is
  /// marked as being evaluated, so "not evaluated yet" cannot be mistaken
  /// for "evaluated but not drawn". The current note shows its verdict as
  /// soon as there is one, except while its duration is still to be judged.
  FeedbackKind? overlayKind(int i) {
    if (i < 0 || i >= timeline.notes.length) return null;
    final n = timeline.notes[i];
    if (i == currentIndex) {
      final now = results[i];
      final judged = !n.rest && n.evaluable && now != null && now.pitch != PitchVerdict.pending;
      return judged && !sessionCriteria.evaluateDuration ? now.kind : FeedbackKind.current;
    }
    if (n.rest) return null;
    if (!n.evaluable) return FeedbackKind.notEvaluated;
    final r = results[i];
    if (r == null || r.pitch == PitchVerdict.pending) return passed(i) ? FeedbackKind.pending : null;
    return r.kind;
  }

  /// Per musical system: (system, rendered page, expected, final, passed but
  /// not final). Distinguishes an evaluation that stopped in one system
  /// from a rendering problem.
  List<({int system, int page, int expected, int finals, int waiting})> perSystem() {
    final out = <int, ({int system, int page, int expected, int finals, int waiting})>{};
    for (var i = 0; i < timeline.notes.length; i++) {
      final n = timeline.notes[i];
      if (n.rest) continue;
      final m = measureOf(n);
      final sys = m?.system ?? 0;
      final o = out[sys] ?? (system: sys, page: m?.renderedPage ?? 0, expected: 0, finals: 0, waiting: 0);
      final fin = results[i]?.isFinal == true;
      out[sys] = (
        system: sys,
        page: o.page,
        expected: o.expected + 1,
        finals: o.finals + (fin ? 1 : 0),
        waiting: o.waiting + (!fin && passed(i) ? 1 : 0),
      );
    }
    return out.values.toList()..sort((a, b) => a.system.compareTo(b.system));
  }

  /// Overlay mapping, per rendered page: notes of that page without a
  /// rendered note box (they cannot be drawn). Reported by the overlay
  /// painter; read by the diagnostics.
  final Map<int, ({int mapped, List<String> missing})> overlayMapping = {};

  void reportOverlayMapping(int page, bool Function(String key) hasBox) {
    var mapped = 0;
    final missing = <String>[];
    for (final n in timeline.notes) {
      if (n.rest || measureOf(n)?.renderedPage != page) continue;
      if (hasBox(n.key)) {
        mapped++;
      } else {
        missing.add(n.key);
      }
    }
    final before = overlayMapping[page];
    overlayMapping[page] = (mapped: mapped, missing: missing);
    if (diagnostics && missing.isNotEmpty && (before == null || before.missing.length != missing.length)) {
      _log('overlay: ${missing.length} notes of page $page have no rendered note box: ${missing.take(8).join(', ')}');
    }
  }

  /// Progress through the evaluated range (0..1).
  double get progress {
    final span = timeline.endQuarters - timeline.startQuarters;
    if (span <= 0) return 0;
    return ((clock.position - timeline.startQuarters) / span).clamp(0.0, 1.0);
  }

  /// The measure at the playing position.
  int? get currentMeasure {
    final q = clock.position;
    for (final m in timeline.measures) {
      if (q >= m.startQuarters - 1e-9 && q < m.endQuarters) return m.number;
    }
    return null;
  }

  ExpectedNote? get expectedNow {
    final i = currentIndex;
    return i >= 0 && i < timeline.notes.length ? timeline.notes[i] : null;
  }

  /// Feedback for the note with score key [key] (overlay).
  final Map<String, int> _indexByKey = {};
  NoteFeedback? feedbackForKey(String key) {
    final i = _indexByKey[key];
    return i == null ? null : results[i];
  }

  int? indexOfKey(String key) => _indexByKey[key];

  Future<void> _restore() async {
    try {
      final text = await _store.load();
      if (text == null || _disposed) return;
      final j = jsonDecode(text);
      if (j is Map<String, dynamic>) {
        settings = PracticeSettings.fromJson(j);
        if (!_disposed) notifyListeners();
      }
    } catch (_) {
      // Unreadable preferences keep the defaults.
    }
  }

  void updateSettings(PracticeSettings next) {
    if (active) return; // configuration is fixed during a session
    settings = next;
    notifyListeners();
    unawaited(_store.save(jsonEncode(next.toJson())).catchError((_) {}));
  }

  /// Selects or deselects one criterion (the others keep their state).
  void setCriterion(EvaluationCriterion c, bool on) => _setCriteria(settings.criteria.withCriterion(c, on));
  void restoreDefaultCriteria() => _setCriteria(EvaluationCriteria.defaults);
  void _setCriteria(EvaluationCriteria next) {
    if (active) return;
    error = null;
    updateSettings(settings.copyWith(criteria: next));
  }

  void setPreset(PracticePreset preset) => updateSettings(settings.withPreset(preset));

  /// Simple or Advanced view (presentation only; allowed during a session).
  void setAdvanced(bool advanced) {
    settings = settings.copyWith(advanced: advanced);
    notifyListeners();
    unawaited(_store.save(jsonEncode(settings.toJson())).catchError((_) {}));
  }

  void openPanel() {
    panelOpen = true;
    _syncScoreColors();
    notifyListeners();
  }

  void closePanel() {
    if (active) stop();
    panelOpen = false;
    _syncScoreColors();
    notifyListeners();
  }

  void setOverlayVisible(bool v) {
    overlayVisible = v;
    _syncScoreColors();
    notifyListeners();
  }

  void selectNote(int? index) {
    selectedNote = index;
    notifyListeners();
  }

  void _setPhase(PracticePhase p) {
    final wasActive = phase.active;
    phase = p;
    if (wasActive != p.active) onLockChanged?.call(p.active);
    _syncScoreColors();
  }

  void _fail(String message) {
    error = message;
    _release();
    _setPhase(PracticePhase.error);
    notifyListeners();
  }

  /// Starts a session with the current settings.
  Future<void> start() async {
    if (active) return;
    final nothing = criteriaProblem;
    if (nothing != null) {
      // Nothing to evaluate: the last results stay as they are.
      error = nothing;
      notifyListeners();
      return;
    }
    error = null;
    notice = null;
    reportOpen = false;
    selectedNote = null;
    final invalid = settings.validate();
    if (invalid != null) return _fail(invalid);
    _sessionSettings = settings;
    _setPhase(PracticePhase.preparing);
    notifyListeners();
    final blocked = blockedReason?.call();
    if (blocked != null) return _fail(blocked);
    if (scoreStillCurrent?.call() == false) {
      return _fail('The digital score is outdated. Regenerate it before evaluating.');
    }
    notice = incompleteNotice?.call();
    bpmUsed = bpmMin = bpmMax = clock.bpm;
    stallReason = null;
    _lastFrames = -1;
    _framesChangedAt = _positionChangedAt = null;
    _lastPosition = double.nan;
    _loggedMeasure = null;
    try {
      timeline = timelineFor(sessionSettings, bpm: bpmUsed, compoundPulse: clock.compoundPulse);
    } catch (e) {
      return _fail('The score could not be prepared for evaluation: $e');
    }
    if (!timeline.valid) return _fail(timeline.errors.first);
    _indexByKey
      ..clear()
      ..addEntries([for (var i = 0; i < timeline.notes.length; i++) MapEntry(timeline.notes[i].key, i)]);
    results.clear();
    overlayMapping.clear();
    extras = const [];
    summary = PerformanceSummary.empty;
    live = const PracticeLiveState();
    liveNote = null;
    _revision = 0;
    final allowed = await requestMicrophone();
    if (_disposed || phase != PracticePhase.preparing) return;
    if (!allowed) {
      return _fail('Microphone access was denied. Allow it in the system settings to evaluate your playing.');
    }
    try {
      _backend ??= _backendFactory();
    } catch (e) {
      return _fail('Performance evaluation is unavailable: $e');
    }
    final b = _backend!;
    if (!b.captureSupported) {
      return _fail('Microphone capture is not supported on this platform.');
    }
    try {
      b.prepare(timeline, sessionSettings, clock.nativeHandle);
      b.start();
    } catch (e) {
      return _fail('The microphone is unavailable: $e');
    }
    // The session owns the metronome from here until it ends.
    clock.claim(this);
    final why = clock.startFollow(timeline.startQuarters);
    if (why != null) return _fail(why);
    startedAt = DateTime.now();
    _log('started: ${timeline.notes.length} events (${timeline.evaluableCount} evaluable) in '
        '${timeline.measures.length} measures, ${timeline.measures.isEmpty ? 0 : timeline.measures.last.system} systems, '
        'q ${timeline.startQuarters}..${timeline.endQuarters} at $bpmUsed BPM, clock: ${clock.sourceLabel}');
    _setPhase(PracticePhase.countIn);
    _polls = 0;
    _poll?.cancel();
    _poll = Timer.periodic(pollInterval, (_) => poll());
    notifyListeners();
  }

  void pause() {
    if (phase != PracticePhase.listening && phase != PracticePhase.countIn) return;
    clock.pause();
    _setPhase(PracticePhase.paused);
    notifyListeners();
  }

  void resume() {
    if (phase != PracticePhase.paused) return;
    if (scoreStillCurrent?.call() == false) {
      _finish(PracticePhase.stopped, 'Stopped: the score changed. Restart after regenerating the digital score.');
      return;
    }
    clock.resume();
    _setPhase(clock.countingIn ? PracticePhase.countIn : PracticePhase.listening);
    notifyListeners();
  }

  void stop() {
    if (!active) return;
    _finish(PracticePhase.stopped, null);
  }

  Future<void> restart() async {
    if (active) _finish(PracticePhase.stopped, null);
    await start();
  }

  /// Retry measures [from]..[to] (report actions).
  Future<void> retryMeasures(int from, int to) async {
    if (active) _finish(PracticePhase.stopped, null);
    settings = settings.copyWith(scope: PracticeScopeKind.measures, fromMeasure: from, toMeasure: to);
    notifyListeners();
    await start();
  }

  /// The measures to practise: the most difficult ones, as one short range.
  (int, int)? difficultRange() {
    final hard = summary.difficultMeasures;
    if (hard.isEmpty) return null;
    final top = hard.take(3).map((m) => m.number).toList()..sort();
    if (top.last - top.first <= 7) return (top.first, top.last);
    final worst = hard.first.number;
    final first = timeline.measures.isEmpty ? worst : timeline.measures.first.number;
    final last = timeline.measures.isEmpty ? worst : timeline.measures.last.number;
    return ((worst - 1).clamp(first, last), (worst + 1).clamp(first, last));
  }

  /// The app went to the background, or the microphone is needed elsewhere.
  void interrupt(String reason) {
    if (!active) return;
    _finish(PracticePhase.stopped, reason);
  }

  void poll() {
    final b = _backend;
    if (b == null || !active) return;
    try {
      _polls++;
      if (scoreStillCurrent?.call() == false) {
        _finish(PracticePhase.stopped, 'Stopped: the score changed. Restart after regenerating the digital score.');
        return;
      }
      live = b.state();
      _merge(b.readResults(_revision));
      final heard = b.liveNote();
      if (heard != null) lastHeard = heard;
      liveNote = heard;
      if (_polls % 4 == 0) extras = b.readExtras();
      if (_polls % 20 == 0) summary = b.summary();
      if (live.capture == CaptureStatus.interrupted || live.capture == CaptureStatus.error) {
        _finish(PracticePhase.stopped, 'Stopped: the microphone was interrupted (${b.lastError.isEmpty ? 'input lost' : b.lastError}).');
        return;
      }
      if (phase != PracticePhase.paused) {
        _setPhase(clock.paused
            ? PracticePhase.paused
            : clock.countingIn
            ? PracticePhase.countIn
            : PracticePhase.listening);
      }
      // End of the range, or the end of the score (the clock stopped).
      final ended = clock.position >= timeline.endQuarters - 1e-6 || (!clock.running && phase != PracticePhase.paused);
      if (ended) {
        _finish(PracticePhase.completed, null);
        return;
      }
      final stuck = _watch();
      if (stuck != null) {
        _finish(PracticePhase.stopped, stuck);
        return;
      }
      notifyListeners();
    } catch (e) {
      _finish(PracticePhase.stopped, 'Stopped: $e');
    }
  }

  /// Last note heard (kept between notes, for the panel).
  LiveNote? lastHeard;

  /// Diagnostics (Advanced view): why the session is where it is.
  List<(String, String)> diagnosticsRows() {
    final m = active ? currentPracticeMeasure : null;
    final i = currentIndex;
    final n = i >= 0 && i < timeline.notes.length ? timeline.notes[i] : null;
    final bpm = clock.bpm;
    // ms per quarter at the tempo now playing (the plan was built at bpmUsed).
    double mpq(PracticeMeasure x) => x.msPerQuarter * bpmUsed / math.max(1, bpm);
    String sec(double ms) => '${(ms / 1000).toStringAsFixed(1)} s';
    var total = 0.0;
    for (final x in timeline.measures) {
      total += x.lengthQuarters * x.msPerQuarter;
    }
    final elapsed = startedAt == null ? null : DateTime.now().difference(startedAt!).inMilliseconds.toDouble();
    final evalQ = live.positionQuarters;
    final reasons = timeline.exclusions.entries.map((e) => '${e.key} ×${e.value}').join('; ');
    final heard = lastHeard;
    return [
      ('Session state', phase.label),
      ('Practice mode', sessionSettings.mode.label),
      ('Evaluated criteria', sessionCriteria.label),
      ('Clock source', clock.sourceLabel),
      ('BPM', bpmMin == bpmMax ? '$bpm' : '$bpm (this session: $bpmMin–$bpmMax)'),
      ('Elapsed', elapsed == null ? '—' : sec(elapsed)),
      ('Expected duration', '${sec(total)} at $bpmUsed BPM (count-in excluded)'),
      ('Expected note', n == null ? '—' : '${i + 1} of ${timeline.notes.length}: ${n.rest ? 'rest' : n.name}'),
      ('Measure', m == null ? (active ? '—' : '— (session ended)') : '${m.number} · system ${m.system} · page ${m.renderedPage}'),
      ('Staff / voice', 'staff ${timeline.staff + 1} of each system, voice ${timeline.voice}'),
      (
        'Expected onset / offset',
        n == null || m == null
            ? '—'
            : '${n.onsetQuarters.toStringAsFixed(2)} / ${(n.onsetQuarters + n.durationQuarters).toStringAsFixed(2)} quarter notes '
                  '(${(n.durationQuarters * mpq(m)).round()} ms)',
      ),
      (
        'Score position',
        active
            ? 'clock ${clock.position.toStringAsFixed(2)} · evaluated ${evalQ?.toStringAsFixed(2) ?? '—'}'
                  '${evalQ == null ? '' : ' (${(clock.position - evalQ).toStringAsFixed(2)} behind)'}'
            : 'evaluated up to ${evalQ?.toStringAsFixed(2) ?? '—'} of ${timeline.endQuarters.toStringAsFixed(2)} quarter notes',
      ),
      ('Last detected note', heard == null ? '—' : '${midiName(heard.midi)} · ${heard.frequencyHz.toStringAsFixed(1)} Hz'),
      ('Results', '$finalCount final · $pendingCount pending ($passedNotFinalCount passed, being evaluated) · ${timeline.noteCount} notes'),
      for (final x in perSystem())
        ('System ${x.system} (page ${x.page})', '${x.expected} notes · ${x.finals} final${x.waiting == 0 ? '' : ' · ${x.waiting} passed, being evaluated'}'),
      (
        'Overlay mapping',
        overlayMapping.isEmpty
            ? 'not drawn yet'
            : [
                for (final e in overlayMapping.entries)
                  e.value.missing.isEmpty
                      ? 'page ${e.key}: all ${e.value.mapped} notes mapped'
                      : 'page ${e.key}: ${e.value.missing.length} without a rendered note (${e.value.missing.take(4).join(', ')})',
              ].join('; '),
      ),
      ('Skipped (not evaluated)', '${timeline.excludedCount}${reasons.isEmpty ? '' : ': $reasons'}'),
      ('Audio', '${live.frames} frames · ${live.capture.name}${live.captureLatencyMs < 0 ? '' : ' · ${live.captureLatencyMs.round()} ms latency'}'),
      (
        'Stall / pause',
        stallReason ?? (phase == PracticePhase.paused ? 'Paused' : notice ?? 'none'),
      ),
    ];
  }

  /// Tempo, audio delivery and clock progress checks; returns why the session
  /// must stop when the clock no longer advances (never waits forever).
  String? _watch() {
    final now = DateTime.now();
    final bpm = clock.bpm;
    if (bpm > 0) {
      if (bpm < bpmMin) bpmMin = bpm;
      if (bpm > bpmMax) bpmMax = bpm;
    }
    // Audio delivery: frames analysed by the step 23 detector.
    if (live.frames != _lastFrames) {
      _lastFrames = live.frames;
      _framesChangedAt = now;
    }
    final silentFor = _framesChangedAt == null ? 0 : now.difference(_framesChangedAt!).inMilliseconds;
    final evalQ = live.positionQuarters;
    final lagQ = evalQ == null ? 0.0 : clock.position - evalQ;
    if (phase == PracticePhase.listening && silentFor > 1000) {
      stallReason = 'No audio from the microphone for ${(silentFor / 1000).toStringAsFixed(1)} s: '
          'the cursor continues; notes there are judged uncertain (microphone signal lost).';
    } else if (phase == PracticePhase.listening && lagQ > 2) {
      stallReason = 'The evaluation is ${lagQ.toStringAsFixed(1)} beats behind the score clock (audio arrives late).';
    } else {
      stallReason = null;
    }
    // The score clock itself must advance while listening.
    final q = clock.position;
    if (q != _lastPosition || phase != PracticePhase.listening) {
      _lastPosition = q;
      _positionChangedAt = now;
    } else if (_positionChangedAt != null) {
      final m = currentPracticeMeasure;
      final beatMs = m == null ? 1000.0 : m.msPerQuarter * m.beatQuarters * (bpmUsed / math.max(1, bpm));
      final limit = math.max(4000.0, 3 * beatMs);
      if (now.difference(_positionChangedAt!).inMilliseconds > limit) {
        return 'Stopped: the score clock stopped advancing at measure ${m?.number ?? '?'} '
            '(position ${q.toStringAsFixed(2)} quarter notes) although it was not paused.';
      }
    }
    // Transitions (diagnostics log).
    final m = currentPracticeMeasure;
    if (diagnostics && m != null && m.number != _loggedMeasure) {
      final from = _loggedMeasure;
      _loggedMeasure = m.number;
      final prev = from == null ? null : timeline.measures.where((x) => x.number == from).firstOrNull;
      _log('measure ${m.number} (system ${m.system}${prev != null && prev.system != m.system ? ', new system' : ''}, '
          'page ${m.renderedPage}${prev != null && prev.renderedPage != m.renderedPage ? ', new page' : ''}) '
          'q ${q.toStringAsFixed(2)} eval q ${evalQ?.toStringAsFixed(2) ?? '-'} note $currentIndex/${timeline.notes.length} '
          'final $finalCount pending $pendingCount bpm $bpm${stallReason == null ? '' : ' — $stallReason'}');
    }
    return null;
  }

  void _log(String message) {
    if (diagnostics) debugPrint('[evaluation] $message');
  }

  void _merge(List<NoteFeedback> changed) {
    for (final r in changed) {
      results[r.index] = r;
      if (r.revision > _revision) _revision = r.revision;
    }
  }

  void _finish(PracticePhase to, String? reason) {
    _poll?.cancel();
    _poll = null;
    clock.stop();
    clock.release(this);
    final b = _backend;
    if (b != null) {
      try {
        b.stop();
        _merge(b.readResults(_revision));
        extras = b.readExtras();
        summary = b.summary();
        live = b.state();
      } catch (e) {
        reason ??= 'The evaluation ended with an error: $e';
      }
      b.release();
    }
    liveNote = null;
    notice = reason;
    _setPhase(to);
    reportOpen = summary.available;
    _log('${to.name}${reason == null ? '' : ': $reason'}; final $finalCount of ${timeline.noteCount} notes, '
        '${summary.missed} missed, ${summary.uncertain} uncertain, ${summary.excluded} not evaluated');
    notifyListeners();
  }

  void _release() {
    _poll?.cancel();
    _poll = null;
    clock.stop();
    clock.release(this);
    _backend?.release();
  }

  /// Export of the finished session (explicit user action).
  PerformanceExport export({required String title}) => PerformanceExport(
    title: title,
    createdAt: startedAt ?? DateTime.now(),
    bpm: bpmUsed,
    settings: sessionSettings,
    notes: [for (final n in timeline.notes) n.toJson()],
    results: Map.of(results),
    extras: extras,
    summary: summary,
  );

  @override
  void dispose() {
    _disposed = true;
    if (active) _finish(PracticePhase.stopped, null);
    recognitionColorsHidden.dispose();
    _poll?.cancel();
    _backend?.dispose();
    _backend = null;
    super.dispose();
  }
}
