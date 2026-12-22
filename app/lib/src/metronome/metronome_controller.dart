import 'dart:async';
import 'dart:convert';
import 'dart:ffi';
import 'dart:io' show Platform;

import 'package:flutter/foundation.dart';
import 'package:shared_preferences/shared_preferences.dart';

import 'display_mode.dart';
import 'native_metronome.dart';
import 'score_timeline.dart';
import 'tap_tempo.dart';

/// Step 24: a session that owns the transport (Performance Evaluation).
/// While it owns it, the metronome's own play/pause/stop controls are
/// routed to it, and seeking, restarting or switching mode is refused, so
/// the score clock, the cursor and the evaluation can never diverge.
abstract interface class TransportOwner {
  String get ownerLabel;
  void ownerPause();
  void ownerResume();
  void ownerStop();
}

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
  bool followScore = false, paused = false;

  /// Strict validation: incomplete or inconsistent measures, and pages
  /// missing from the digital score, block Follow Score. Off (Flexible, the
  /// default): they are followed best effort, estimated, measure by measure
  /// or skipped, with a warning. Stored as `strictTiming`.
  bool strictTiming = false;

  /// Follow Score validation mode (Flexible by default).
  FollowValidation get followValidation =>
      strictTiming ? FollowValidation.strict : FollowValidation.flexible;

  /// Switches the validation mode and rebuilds the timeline when Follow
  /// Score is selected and stopped. Standard (Independent) mode is unaffected.
  void setFollowValidation(FollowValidation mode) {
    if (running) return;
    if (_routed('change the follow validation')) return;
    change((m) => m.strictTiming = mode == FollowValidation.strict);
    if (followScore) prepareFollow();
  }

  /// Non-blocking information about the last timeline (best-effort,
  /// estimated, measure-level or skipped sections).
  String? followNotice;

  /// Every warning and error of the last timeline (tooltip / details).
  List<String> followDetails = const [];

  /// Every warning and error of the last timeline with its details (page,
  /// staff, measure, expected and recognised duration, exact reason), errors
  /// first; shown in the expandable details.
  List<FollowIssue> followIssues = const [];

  /// Number of leading entries of [followIssues] that are errors.
  int followErrorCount = 0;
  bool autoScroll = true, followSound = true;

  /// Follow Score drawing (only the overlay changes; never the clock).
  CursorStyle cursorStyle = CursorStyle.verticalBar;
  /// Vertical bar thickness in page units.
  double barThickness = 3;
  /// Note circle size relative to the notehead.
  double circleScale = 1;
  /// Opacity of the translucent band / circle fill.
  double highlightOpacity = .25;
  static const barThicknessRange = (1.0, 8.0);
  static const circleScaleRange = (.7, 2.0);
  static const highlightOpacityRange = (0.0, .6);
  bool repeatMeasures = false, useScoreTempo = false;
  String followStartChoice = 'beginning';
  int repeatFrom = 1, repeatTo = 1;
  int cursorColorValue = 0xff1976d2;
  /// Smooth by default: the cursor glides between notes and reaches each one
  /// at its onset. Note by note jumps from onset to onset.
  CursorMotion cursorMotion = CursorMotion.smooth;
  bool _cursorMotionChosen = false;
  ScoreTimeline? followTimeline;
  ScoreTimeline Function(bool strict)? timelineBuilder;

  /// Position where the cursor waits (count-in, stopped): the start position.
  double _cursorRest = 0;

  /// The session owning the transport, or null (see [TransportOwner]).
  TransportOwner? get owner => _owner;
  TransportOwner? _owner;
  bool _ownerCall = false;

  /// Why the last transport request was refused (shown by the panels).
  String? transportNotice;

  /// Gives [owner] the transport. Tempo trainer, practice duration and
  /// measure repetition are suspended in the engine configuration while it
  /// is owned; the user's settings themselves are not changed.
  void claim(TransportOwner owner) {
    _owner = owner;
    transportNotice = null;
    _log('transport owned by ${owner.ownerLabel}');
    notifyListeners();
  }

  void release(TransportOwner owner) {
    if (!identical(_owner, owner)) return;
    _owner = null;
    transportNotice = null;
    _log('transport released by ${owner.ownerLabel}');
    notifyListeners();
  }

  /// Runs [body] on behalf of the owner (its own transport calls).
  T asOwner<T>(T Function() body) {
    final was = _ownerCall;
    _ownerCall = true;
    try {
      return body();
    } finally {
      _ownerCall = was;
    }
  }

  /// True when the request was handled by (or refused because of) the owner.
  bool _routed(String action) {
    final o = _owner;
    if (o == null || _ownerCall) return false;
    switch (action) {
      case 'pause':
        o.ownerPause();
      case 'resume':
        o.ownerResume();
      case 'stop':
        o.ownerStop();
      default:
        transportNotice = '${o.ownerLabel} controls playback. Stop it to $action.';
        _log('refused "$action": ${o.ownerLabel} owns the transport');
        notifyListeners();
    }
    return true;
  }

  bool get _sessionOwned => _owner != null;
  bool get _repeat => repeatMeasures && !_sessionOwned;

  /// Controlled diagnostics: debug builds, or NAVASYNC_FOLLOW_DEBUG=1.
  static final bool diagnostics = () {
    if (kDebugMode) return true;
    try {
      return Platform.environment['NAVASYNC_FOLLOW_DEBUG'] == '1';
    } catch (_) {
      return false;
    }
  }();
  /// Last logged (measure, onset anchor, page): logs only when it changes.
  String _lastLoggedPosition = '';
  void _log(String message) {
    if (diagnostics) debugPrint('[follow] $message');
  }
  Object? Function()? scoreToken;
  bool Function()? scoreStillCurrent;

  /// Feature 20: why Follow Score must not start now (the score is still
  /// being recognized), or null.
  String? Function()? followBlockedReason;

  /// Shows the digital score (where the cursor is drawn) when following starts.
  void Function()? revealScore;
  Object? _activeScoreToken;
  Object? _startScoreToken;
  double heardQuarters = 0, startQuarters = 0;
  bool completed = false;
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

  FollowMeasure? get activeFollowMeasure {
    if (!followScore || followTimeline == null) return null;
    final i = followTimeline!.measureIndexAt(heardQuarters);
    return i >= 0 && i < followTimeline!.measures.length
        ? followTimeline!.measures[i]
        : null;
  }

  int get activeNumerator => activeFollowMeasure?.input.numerator ?? numerator;
  int get activeDenominator =>
      activeFollowMeasure?.input.denominator ?? denominator;
  String get beatUnit =>
      compoundPulse && activeDenominator == 8 && activeNumerator % 3 == 0
      ? 'dotted quarter note'
      : switch (activeDenominator) {
          2 => 'half note',
          4 => 'quarter note',
          8 => 'eighth note',
          _ => 'sixteenth note',
        };
  int get beatCount =>
      compoundPulse && activeDenominator == 8 && activeNumerator % 3 == 0
      ? activeNumerator ~/ 3
      : activeNumerator;
  String get tempoTerm => switch (bpm) {
    < 60 => 'Largo',
    < 76 => 'Adagio',
    < 108 => 'Andante',
    < 120 => 'Moderato',
    < 168 => 'Allegro',
    < 200 => 'Vivace',
    _ => 'Presto',
  };
  /// The follow-along cursor: moving while running, waiting at the start
  /// position during the count-in and after Stop, kept when paused. Null in
  /// Independent mode, without a timeline, or when the score changed.
  FollowCursor? get followCursor {
    final timeline = followTimeline;
    if (!followScore || timeline == null || completed) return null;
    if (scoreToken != null && !identical(scoreToken!.call(), _activeScoreToken)) {
      return null;
    }
    final at = running && !countingIn ? heardQuarters : _cursorRest;
    return timeline.cursorAt(at, cursorMotion, compoundPulse: compoundPulse);
  }

  /// Builds the timeline of the current digital score (no side effects).
  ScoreTimeline? buildTimeline() => timelineBuilder?.call(strictTiming);

  /// Builds the timeline and records its errors and warnings; the cursor then
  /// shows at the start position. Returns the timeline when it can be followed.
  ScoreTimeline? prepareFollow() {
    final timeline = buildTimeline();
    _log('timeline: ${timeline == null ? 'no score' : '${timeline.measures.length} measures, ${timeline.eventCount} events, '
        '${timeline.end} quarter notes, ${timeline.errors.length} errors, ${timeline.warnings.length} warnings'}');
    if (timeline != null) {
      for (final e in timeline.errors.take(20)) {
        _log('error: $e');
      }
      for (final w in timeline.warnings.take(20)) {
        _log('warning: $w');
      }
    }
    followDetails = timeline?.issues ?? const [];
    followIssues = timeline?.allIssues ?? const [];
    followErrorCount = timeline?.errorIssues.length ?? 0;
    if (timeline == null || !timeline.valid) {
      error = timeline == null
          ? 'Follow Score: no digital score is available.'
          : 'Follow Score cannot start: ${timeline.errors.first}'
                '${timeline.errors.length > 1 ? ' (+${timeline.errors.length - 1} more)' : ''}';
      followNotice = null;
      notifyListeners();
      return null;
    }
    followTimeline = timeline;
    _activeScoreToken = scoreToken?.call();
    error = null;
    followNotice = followNoticeOf(timeline);
    return timeline;
  }
  /// Summary of the sections that are not followed from recognised timing.
  static String? followNoticeOf(ScoreTimeline timeline) {
    String list(String what, List<int> numbers, String how) =>
        '$what measure${numbers.length == 1 ? '' : 's'} '
        '${numbers.take(6).join(', ')}${numbers.length > 6 ? ', ...' : ''}$how';
    List<int> having(FollowTiming timing) => [
      for (final m in timeline.measures)
        if (m.timing == timing) m.number,
    ];
    final bestEffort = having(FollowTiming.bestEffort);
    final estimated = having(FollowTiming.estimated);
    final measureLevel = having(FollowTiming.measureLevel);
    final skippedPages = [
      for (final w in timeline.warningIssues)
        if (w.page != null && w.measure == null && w.staff == null) w.page!,
    ];
    final parts = [
      if (bestEffort.isNotEmpty)
        list('Best effort in', bestEffort, ': timed from the time signature'),
      if (estimated.isNotEmpty) list('Estimated timing in', estimated, ''),
      if (measureLevel.isNotEmpty)
        list('Measure-level following in', measureLevel, ''),
      if (timeline.skippedMeasures.isNotEmpty)
        list('Skipped', timeline.skippedMeasures, ''),
      if (skippedPages.isNotEmpty)
        'Page${skippedPages.length == 1 ? '' : 's'} ${skippedPages.toSet().join(', ')} not fully followed',
    ];
    return parts.isEmpty ? null : parts.join(' · ');
  }

  int get followMeasureIndex =>
      followTimeline?.measureIndexAt(heardQuarters) ?? -1;
  /// The Follow Score status; while a session owns the transport it names
  /// the owner (and why a control was refused), so all surfaces agree.
  String get followStatus {
    final base = _followStatusBase;
    final o = _owner;
    if (o == null || base.isEmpty) return base;
    return '${o.ownerLabel} · $base${transportNotice == null ? '' : ' — $transportNotice'}';
  }

  String get _followStatusBase {
    if (!followScore) return '';
    if (completed) return 'Score complete';
    if (error != null) return error!;
    if (followTimeline == null ||
        !identical(scoreToken?.call(), _activeScoreToken)) {
      return 'Follow Score ready';
    }
    if (countingIn) return 'Count-in';
    final c = followCursor;
    if (c == null) return 'Follow Score ready';
    return 'Measure ${c.measure} — Beat ${c.beat} of $beatCount'
        '${switch (c.timing) {
          FollowTiming.recognised => '',
          FollowTiming.bestEffort => ' — best effort',
          FollowTiming.estimated => ' — estimated timing',
          FollowTiming.measureLevel => ' — measure level',
        }}${running ? '' : ' (ready)'}';
  }

  String get followEventLabel {
    final cursor = followCursor;
    final measure = activeFollowMeasure;
    if (cursor == null || measure == null) return 'No active score event';
    final active = measure.events
        .where((e) => cursor.activeIds.contains(e.key))
        .toList();
    final notes = active.where((e) => !e.isRest).toList();
    final rests = active.where((e) => e.isRest).toList();
    if (notes.isEmpty) return rests.isEmpty ? 'No active score event' : 'Rest';
    final named = notes.map((e) => e.pitch ?? 'note').join(', ');
    final chordIds = notes.map((e) => e.chordId).toSet();
    final kind =
        notes.length > 1 && chordIds.length == 1 && chordIds.single != null
        ? 'Chord'
        : 'Notes';
    return '$kind: $named${rests.isEmpty ? '' : ' · Rest in another voice'}';
  }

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
        followScore = j['followScore'] == true;
        strictTiming = j['strictTiming'] == true;
        autoScroll = j['autoScroll'] != false;
        cursorStyle = CursorStyle.parse(j['cursorStyle']);
        double ranged(String k, double fallback, (double, double) r) =>
            ((j[k] as num?)?.toDouble() ?? fallback).clamp(r.$1, r.$2);
        barThickness = ranged('barThickness', 3, barThicknessRange);
        circleScale = ranged('circleScale', 1, circleScaleRange);
        highlightOpacity = ranged('highlightOpacity', .25, highlightOpacityRange);
        followSound = j['followSound'] != false;
        repeatMeasures = j['repeatMeasures'] == true;
        repeatFrom = integer('repeatFrom', 1, 1, 10000);
        repeatTo = integer('repeatTo', 1, 1, 10000);
        useScoreTempo = j['useScoreTempo'] == true;
        cursorColorValue =
            (j['cursorColorValue'] as num?)?.toInt() ?? 0xff1976d2;
        // Before the user chose a motion the default (smooth) applies.
        _cursorMotionChosen = j['cursorMotionChosen'] == true;
        if (_cursorMotionChosen) {
          cursorMotion = j['cursorMotion'] == 'noteByNote'
              ? CursorMotion.noteByNote
              : CursorMotion.smooth;
        }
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

  void setOperatingMode(bool follow) {
    if (followScore != follow && _routed('change the operating mode')) return;
    if (followScore == follow) {
      // Restored or re-selected Follow Score: prepare the cursor if needed.
      if (follow && !running && timelineBuilder != null &&
          (followTimeline == null ||
              !identical(scoreToken?.call(), _activeScoreToken))) {
        _cursorRest = startQuarters;
        prepareFollow();
        notifyListeners();
      }
      return;
    }
    _log('operating mode: ${follow ? 'Follow Score' : 'Independent'}');
    if (running) stop();
    _touched = true;
    followScore = follow;
    followTimeline = null;
    followNotice = null;
    followDetails = const [];
    error = null;
    completed = false;
    // Show the cursor (and any reason it cannot follow) right away.
    if (follow && timelineBuilder != null) {
      _cursorRest = startQuarters;
      prepareFollow();
    }
    notifyListeners();
    _scheduleSave();
  }

  /// Changes only the drawing of the follow-along position: the clock, the
  /// position, the beat, the BPM and the page are untouched (no native call).
  void setCursorAppearance({
    CursorStyle? style,
    int? color,
    double? thickness,
    double? circle,
    double? opacity,
  }) {
    _touched = true;
    if (style != null) cursorStyle = style;
    if (color != null) cursorColorValue = color;
    if (thickness != null) {
      barThickness = thickness.clamp(barThicknessRange.$1, barThicknessRange.$2);
    }
    if (circle != null) {
      circleScale = circle.clamp(circleScaleRange.$1, circleScaleRange.$2);
    }
    if (opacity != null) {
      highlightOpacity = opacity.clamp(highlightOpacityRange.$1, highlightOpacityRange.$2);
    }
    if (style != null) _log('cursor style: ${style.label}');
    notifyListeners();
    _scheduleSave();
  }

  void setCursorMotion(CursorMotion motion) {
    _cursorMotionChosen = true;
    change((m) => m.cursorMotion = motion);
  }

  void reportFollowError(String message) {
    error = message;
    notifyListeners();
  }

  void startAtEvent(String id, int renderedPage) {
    if (_routed('start from a selected note')) return;
    setOperatingMode(true);
    final timeline = prepareFollow();
    if (timeline == null) return;
    for (final measure in timeline.measures) {
      for (final event in measure.events) {
        if (event.id == id && event.renderedPage == renderedPage) {
          setStartPosition(measure.start.value + event.onset.value, play: true);
          return;
        }
      }
    }
    error = 'Selected event has no reliable rhythmic position';
    notifyListeners();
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
          'followScore': followScore,
          'strictTiming': strictTiming,
          'autoScroll': autoScroll,
          'cursorStyle': cursorStyle.name,
          'barThickness': barThickness,
          'circleScale': circleScale,
          'highlightOpacity': highlightOpacity,
          'followSound': followSound,
          'repeatMeasures': repeatMeasures,
          'repeatFrom': repeatFrom,
          'repeatTo': repeatTo,
          'useScoreTempo': useScoreTempo,
          'cursorColorValue': cursorColorValue,
          'cursorMotion': cursorMotion.name,
          'cursorMotionChosen': _cursorMotionChosen,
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
    final repeatMeter = followScore && _repeat && followTimeline != null
        ? followTimeline!.measures
              .where((x) => x.number == repeatFrom)
              .firstOrNull
        : null;
    final meter = followScore ? (repeatMeter ?? activeFollowMeasure) : null;
    final configNumerator = meter?.input.numerator ?? numerator;
    final configDenominator = meter?.input.denominator ?? denominator;
    final configuredGroups =
        groups.fold<int>(0, (a, b) => a + b) == configNumerator
        ? groups
        : <int>[];
    native.configure((c) {
      c.bpm = bpm;
      c.numerator = configNumerator;
      c.denominator = configDenominator;
      c.compoundPulse =
          compoundPulse && configDenominator == 8 && configNumerator % 3 == 0
          ? 1
          : 0;
      c.subdivision = subdivision;
      c.sound = sound;
      c.mute = mute ? 1 : 0;
      c.visualOnly = visualOnly || (followScore && !followSound) ? 1 : 0;
      c.volume = volume;
      c.firstLevel = firstLevel;
      c.beatLevel = beatLevel;
      c.subLevel = subLevel;
      c.countIn = countIn;
      // Owned by a session: one steady tempo and no time limit (the session
      // decides where it ends); restored when the session ends.
      c.practiceDuration = _sessionOwned ? 0 : practiceDuration;
      c.progressEnabled = progressEnabled && !_sessionOwned ? 1 : 0;
      c.progressStart = progressStart;
      c.progressTarget = progressTarget;
      c.progressStep = progressStep;
      c.progressMeasures = progressMeasures;
      c.groupCount = configuredGroups.length;
      for (var i = 0; i < 16; i++) {
        c.groups[i] = i < configuredGroups.length ? configuredGroups[i] : 0;
      }
    });
  }

  /// The native metronome (created on first use), for Performance
  /// Evaluation, which reads its clock. Null when it cannot be created.
  NativeMetronome? ensureNative() {
    try {
      return _native ??= NativeMetronome();
    } catch (_) {
      return null;
    }
  }

  void start() {
    if (running) return;
    if (_routed('start the metronome')) return;
    try {
      _native ??= NativeMetronome();
      if (followScore) {
        final blocked = followBlockedReason?.call();
        if (blocked != null) {
          reportFollowError(blocked);
          return;
        }
        final currentToken = scoreToken?.call();
        if (_startScoreToken != null &&
            !identical(_startScoreToken, currentToken)) {
          startQuarters = 0;
        }
        _log('start requested at ${startQuarters.toStringAsFixed(3)} quarter notes');
        final timeline = prepareFollow();
        if (timeline == null) return;
        if (startQuarters >= timeline.end.value) startQuarters = 0;
        _startScoreToken = _activeScoreToken;
        final measures = timeline.measures;
        final from = _repeat
            ? measures.indexWhere((x) => x.number == repeatFrom)
            : -1;
        final to = _repeat
            ? measures.lastIndexWhere((x) => x.number == repeatTo)
            : -1;
        if (_repeat && (from < 0 || to < from)) {
          error = 'Invalid repeat measure range';
          notifyListeners();
          return;
        }
        _native!.setFollowPlan(
          [
            for (final x in measures)
              (
                length: x.length.value,
                numerator: x.input.numerator,
                denominator: x.input.denominator,
                compound:
                    compoundPulse &&
                    x.input.denominator == 8 &&
                    x.input.numerator % 3 == 0,
              ),
          ],
          repeatStart: from,
          repeatEnd: to < 0 ? -1 : to + 1,
        );
        _cursorRest = _repeat
            ? measures[from].start.value
            : startQuarters;
        _native!.setFollowStart(_cursorRest);
        heardQuarters = _cursorRest;
        completed = false;
        _lastLoggedPosition = '';
        revealScore?.call();
      } else {
        _native!.setFollowPlan(const []);
      }
      _configure();
      _native!.start();
      running = true;
      paused = false;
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
      if (followScore &&
          !paused &&
          (scoreStillCurrent?.call() == false ||
              !identical(scoreToken?.call(), _activeScoreToken))) {
        pause();
        error = 'Score changed. Stop and restart Follow Score after regenerating the digital score.';
        notifyListeners();
      }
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
      paused = s.paused;
      heardQuarters = s.heardQuarters;
      if (diagnostics && followScore && running) {
        final c = followCursor;
        final at = c == null
            ? 'none'
            : 'm${c.measure}|${c.onsetIds.join(',')}|p${c.page}';
        if (at != _lastLoggedPosition) {
          _lastLoggedPosition = at;
          _log(c == null
              ? 'position ${heardQuarters.toStringAsFixed(3)}: no cursor (count-in ${s.countingIn})'
              : 'position ${heardQuarters.toStringAsFixed(3)} measure ${c.measure} beat ${c.beat} '
                    'events ${c.onsetIds.join(',')} page ${c.page} x ${c.x.toStringAsFixed(1)} '
                    'y ${c.top.toStringAsFixed(1)}..${c.bottom.toStringAsFixed(1)}');
        }
      }
      if (!running) {
        _poll?.cancel();
        _poll = null;
        _native?.stop();
        if (followScore &&
            !audioError &&
            followTimeline != null &&
            heardQuarters >= followTimeline!.end.value - 0.001) {
          completed = true;
          _log('end of score reached');
        }
      }
      if (serial != previousSerial ||
          bpm != previousBpm ||
          elapsed.floor() != previousSecond ||
          running != wasRunning ||
          followScore) {
        notifyListeners();
      }
    } catch (e) {
      error = '$e';
      stop();
    }
  }

  void stop() {
    if (_routed('stop')) return;
    _poll?.cancel();
    _poll = null;
    _native?.stop();
    running = false;
    countingIn = false;
    paused = false;
    if (followScore) {
      // The cursor returns to the start position and waits there.
      heardQuarters = startQuarters;
      _cursorRest = startQuarters;
      completed = false;
    }
    notifyListeners();
  }

  void pause() {
    if (!running || paused) return;
    if (_routed('pause')) return;
    _native?.pause();
    paused = true;
    notifyListeners();
  }

  void resume() {
    if (!running || !paused) return;
    if (_routed('resume')) return;
    if (followScore &&
        (scoreStillCurrent?.call() == false ||
            !identical(scoreToken?.call(), _activeScoreToken))) {
      if (scoreStillCurrent?.call() == false) {
        reportFollowError('Regenerate the digital score before resuming.');
        return;
      }
      final position = heardQuarters;
      final next = buildTimeline();
      if (next == null || !next.valid || position >= next.end.value) {
        followIssues = next?.allIssues ?? const [];
        followErrorCount = next?.errorIssues.length ?? 0;
        followDetails = next?.issues ?? const [];
        reportFollowError(
          next == null || next.errors.isEmpty
              ? 'No valid musical position remains after the score changed.'
              : 'Follow Score cannot resume: ${next.errors.first}',
        );
        return;
      }
      stop();
      startQuarters = position;
      start();
      return;
    }
    _native?.resume();
    paused = false;
    notifyListeners();
  }

  void restart() {
    if (_routed('restart')) return;
    stop();
    start();
  }

  void moveMeasure(int delta) {
    if (_routed('move to another measure')) return;
    final timeline = followTimeline ?? buildTimeline();
    if (timeline == null || !timeline.valid) return;
    final index = timeline
        .measureIndexAt(heardQuarters)
        .clamp(0, timeline.measures.length - 1);
    final next = (index + delta).clamp(0, timeline.measures.length - 1);
    final wasRunning = running;
    stop();
    startQuarters = timeline.measures[next].start.value;
    heardQuarters = startQuarters;
    _cursorRest = startQuarters;
    if (wasRunning) {
      start();
    } else {
      notifyListeners();
    }
  }

  void setStartPosition(double quarter, {bool play = false}) {
    if (_routed('change the start position')) return;
    if (running) stop();
    startQuarters = quarter;
    _startScoreToken = scoreToken?.call();
    heardQuarters = quarter;
    _cursorRest = quarter;
    completed = false;
    if (play) {
      start();
    } else {
      notifyListeners();
    }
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
