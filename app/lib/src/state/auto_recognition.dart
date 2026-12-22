// Feature 20: automatic score generation. Importing a PDF or an image runs
// the complete recognition pipeline page by page and generates the digital
// score from it, without further clicks.
//
// This file holds the pure parts (no Flutter widgets, no engine): the user's
// recognition settings, the state of one automatic recognition job and what
// the score status bar says about it. The orchestration itself (which only
// calls the existing AppState.runStages and generatePreview) is in
// auto_recognition_ops.dart. Tested in test/auto_recognition_test.dart.

import 'dart:async';

import 'package:flutter/foundation.dart';
import 'package:shared_preferences/shared_preferences.dart';

/// Recognition settings (Settings › Recognition), stored on the device.
class RecognitionSettings extends ChangeNotifier {
  RecognitionSettings({
    bool automaticRecognition = true,
    bool progressiveDisplay = true,
    bool advancedTools = false,
    this.persist = true,
  }) : _automatic = automaticRecognition,
       _progressive = progressiveDisplay,
       _advanced = advancedTools;

  /// Settings that are never read from or written to the device (tests).
  RecognitionSettings.memory({
    bool automaticRecognition = true,
    bool progressiveDisplay = true,
    bool advancedTools = false,
  }) : this(
         automaticRecognition: automaticRecognition,
         progressiveDisplay: progressiveDisplay,
         advancedTools: advancedTools,
         persist: false,
       );

  static const _kAutomatic = 'recognition.automatic';
  static const _kProgressive = 'recognition.progressive';
  static const _kAdvanced = 'recognition.advanced_tools';

  final bool persist;
  bool _automatic, _progressive, _advanced;
  bool _loaded = false;

  /// Recognition and digital score generation start by themselves after a
  /// file is imported. Off: a single Generate Digital Score button does it.
  bool get automaticRecognition => _automatic;

  /// Recognized pages are shown as soon as they are ready (multi-page
  /// documents); off: the digital score appears when every page is done.
  bool get progressiveDisplay => _progressive;

  /// The individual recognition stages, the pipeline panel, the recognition
  /// views and the debugging tools are shown.
  bool get advancedTools => _advanced;

  bool get loaded => _loaded;

  /// Reads the stored values once (missing values keep the defaults).
  Future<void> load() async {
    if (!persist || _loaded) return;
    try {
      final prefs = await SharedPreferences.getInstance();
      _automatic = prefs.getBool(_kAutomatic) ?? _automatic;
      _progressive = prefs.getBool(_kProgressive) ?? _progressive;
      _advanced = prefs.getBool(_kAdvanced) ?? _advanced;
    } catch (_) {
      // No preference storage (unsupported platform): keep the defaults.
    }
    _loaded = true;
    notifyListeners();
  }

  void setAutomaticRecognition(bool v) => _set(_kAutomatic, v, () => _automatic = v, _automatic);
  void setProgressiveDisplay(bool v) => _set(_kProgressive, v, () => _progressive = v, _progressive);
  void setAdvancedTools(bool v) => _set(_kAdvanced, v, () => _advanced = v, _advanced);

  void _set(String key, bool value, VoidCallback apply, bool current) {
    if (value == current) return;
    apply();
    notifyListeners();
    if (!persist) return;
    unawaited(() async {
      try {
        final prefs = await SharedPreferences.getInstance();
        await prefs.setBool(key, value);
      } catch (_) {}
    }());
  }
}

/// Where an automatic recognition job is.
enum AutoRecognitionPhase {
  /// No job has run on this document.
  idle,

  /// Pages are being recognized (and the digital score refreshed).
  recognizing,

  /// The app is in the background: the job waits after the current page.
  paused,

  /// The digital score is being generated from the recognized pages.
  generating,

  /// Every page was recognized and the digital score generated.
  completed,

  /// The user cancelled: recognized pages are kept, the others can resume.
  cancelled,

  /// Some pages (or the digital score) failed; the rest is kept.
  failed,
}

/// The state of the automatic recognition of the open document. Immutable;
/// AppState replaces it as the job advances.
@immutable
class AutoRecognitionStatus {
  const AutoRecognitionStatus({
    this.phase = AutoRecognitionPhase.idle,
    this.pageCount = 0,
    this.plannedPages = const [],
    this.donePages = const {},
    this.failedPages = const {},
    this.pageErrors = const {},
    this.currentPage,
    this.pageFraction,
    this.scoreError,
    this.cancelling = false,
  });

  static const AutoRecognitionStatus none = AutoRecognitionStatus();

  final AutoRecognitionPhase phase;

  /// Pages of the document.
  final int pageCount;

  /// Pages this job processes, in document order (pages already recognized
  /// before the job are not processed again).
  final List<int> plannedPages;

  /// Pages of [plannedPages] recognized by the job, and pages that failed
  /// (with the reason, for the details).
  final Set<int> donePages;
  final Set<int> failedPages;
  final Map<int, String> pageErrors;

  /// The page being recognized (0-based) and its progress (0..1, from the
  /// engine's completed stages), or null.
  final int? currentPage;
  final double? pageFraction;

  /// Why the digital score could not be generated, or null.
  final String? scoreError;
  final bool cancelling;

  bool get active =>
      phase == AutoRecognitionPhase.recognizing ||
      phase == AutoRecognitionPhase.paused ||
      phase == AutoRecognitionPhase.generating;

  /// Pages of the plan not processed yet (neither done nor failed).
  List<int> get pendingPages => [
    for (final p in plannedPages)
      if (!donePages.contains(p) && !failedPages.contains(p)) p,
  ];

  /// Overall progress (0..1) from the engine's real progress: finished
  /// pages plus the completed stages of the current one. Null when there is
  /// nothing to measure yet (no artificial percentage is shown).
  double? get fraction {
    if (plannedPages.isEmpty) return null;
    final finished = donePages.length + failedPages.length;
    final f = finished + (pageFraction ?? 0).clamp(0.0, 1.0);
    return (f / plannedPages.length).clamp(0.0, 1.0);
  }

  int? get percent {
    final f = fraction;
    return f == null ? null : (f * 100).floor();
  }

  AutoRecognitionStatus copyWith({
    AutoRecognitionPhase? phase,
    int? pageCount,
    List<int>? plannedPages,
    Set<int>? donePages,
    Set<int>? failedPages,
    Map<int, String>? pageErrors,
    int? Function()? currentPage,
    double? Function()? pageFraction,
    String? Function()? scoreError,
    bool? cancelling,
  }) => AutoRecognitionStatus(
    phase: phase ?? this.phase,
    pageCount: pageCount ?? this.pageCount,
    plannedPages: plannedPages ?? this.plannedPages,
    donePages: donePages ?? this.donePages,
    failedPages: failedPages ?? this.failedPages,
    pageErrors: pageErrors ?? this.pageErrors,
    currentPage: currentPage != null ? currentPage() : this.currentPage,
    pageFraction: pageFraction != null ? pageFraction() : this.pageFraction,
    scoreError: scoreError != null ? scoreError() : this.scoreError,
    cancelling: cancelling ?? this.cancelling,
  );
}

/// What the score status bar shows (pure; built from the job, the document
/// and the settings by AppState.scoreStatus).
@immutable
class ScoreStatusModel {
  const ScoreStatusModel({
    required this.hasDocument,
    required this.status,
    required this.pageCount,
    required this.recognizedPages,
    required this.automatic,
    required this.hasDigitalScore,
    this.advanced = false,
    this.engineAvailable = true,
    this.busyReason,
    this.stageLabel,
  });

  final bool hasDocument;
  final AutoRecognitionStatus status;
  final int pageCount;

  /// Pages completely recognized in the engine (job or not).
  final Set<int> recognizedPages;
  final bool automatic, hasDigitalScore, advanced, engineAvailable;

  /// Another operation holds the engine (manual run, correction, render).
  final String? busyReason;

  /// The engine stage being run (shown only with the advanced tools).
  final String? stageLabel;

  bool get active => status.active;

  /// Pages not recognized (never processed, failed or cancelled).
  List<int> get incompletePages => [
    for (var i = 0; i < pageCount; i++)
      if (!recognizedPages.contains(i)) i,
  ];

  bool get allRecognized => pageCount > 0 && incompletePages.isEmpty;

  /// Show the bar at all: during a job, after a problem, when the user must
  /// start recognition, or when some pages are still missing.
  bool get visible {
    if (!hasDocument) return false;
    if (active) return true;
    return switch (status.phase) {
      AutoRecognitionPhase.failed || AutoRecognitionPhase.cancelled => true,
      _ => canGenerate || (!allRecognized && hasDigitalScore),
    };
  }

  /// Generate Digital Score (one click, complete pipeline): some page left
  /// to recognize (automatic recognition off, a project opened), or a
  /// recognized document without a digital score yet.
  bool get canGenerate =>
      hasDocument &&
      engineAvailable &&
      !active &&
      busyReason == null &&
      (status.phase == AutoRecognitionPhase.idle ||
          status.phase == AutoRecognitionPhase.completed) &&
      (!allRecognized || !hasDigitalScore);

  /// Retry (failed pages or the score) / Resume (after a cancel).
  bool get canRetry =>
      hasDocument &&
      engineAvailable &&
      !active &&
      busyReason == null &&
      (status.phase == AutoRecognitionPhase.failed ||
          status.phase == AutoRecognitionPhase.cancelled);

  bool get canCancel => active && !status.cancelling;

  String get retryLabel => status.phase == AutoRecognitionPhase.cancelled
      ? 'Resume Recognition'
      : 'Retry Recognition';

  String get title {
    switch (status.phase) {
      case AutoRecognitionPhase.recognizing:
      case AutoRecognitionPhase.generating:
        return status.cancelling ? 'Stopping recognition…' : 'Recognizing your score…';
      case AutoRecognitionPhase.paused:
        return 'Recognition paused';
      case AutoRecognitionPhase.cancelled:
        return 'Recognition cancelled';
      case AutoRecognitionPhase.failed:
        return status.failedPages.isEmpty
            ? 'The digital score could not be generated'
            : 'Some pages could not be recognized';
      case AutoRecognitionPhase.completed:
      case AutoRecognitionPhase.idle:
        if (!allRecognized && hasDigitalScore) return 'Digital score incomplete';
        if (canGenerate) return 'Ready to generate the digital score';
        return 'Digital score ready';
    }
  }

  /// The line under the title.
  String get detail {
    final s = status;
    final n = s.plannedPages.length;
    switch (s.phase) {
      case AutoRecognitionPhase.recognizing:
        if (s.cancelling) return 'Recognized pages are kept.';
        final page = s.currentPage;
        final at = page == null ? -1 : s.plannedPages.indexOf(page);
        final where = page == null
            ? 'Starting…'
            : pageCount == 1
            ? 'Processing the page'
            : 'Processing page ${page + 1} of $pageCount';
        final pct = s.percent;
        final parts = [
          where,
          if (pct != null && n > 0) 'Overall progress: $pct%',
          if (advanced && stageLabel != null) stageLabel!,
          if (at > 0 && n > 1) '${s.donePages.length} of $n ready',
        ];
        return parts.join(' · ');
      case AutoRecognitionPhase.generating:
        return s.cancelling ? 'Recognized pages are kept.' : 'Generating the digital score…';
      case AutoRecognitionPhase.paused:
        return 'MaestroVision is in the background. Recognition continues when you return.';
      case AutoRecognitionPhase.cancelled:
        final missing = incompletePages.length;
        return missing == 0
            ? 'Every page is recognized.'
            : '${_pagesText(missing)} not recognized. Recognized pages are kept.';
      case AutoRecognitionPhase.failed:
        if (s.failedPages.isNotEmpty) {
          final list = (s.failedPages.toList()..sort());
          final reason = s.pageErrors[list.first];
          return 'Could not recognize ${_describe(list)}'
              '${reason == null || reason.isEmpty ? '' : ': $reason'}. '
              'The other pages are kept.';
        }
        return s.scoreError ?? 'The recognized pages are kept.';
      case AutoRecognitionPhase.completed:
      case AutoRecognitionPhase.idle:
        final missing = incompletePages;
        if (missing.isNotEmpty && hasDigitalScore) {
          return '${_describe(missing)[0].toUpperCase()}${_describe(missing).substring(1)} '
              '${missing.length == 1 ? 'is' : 'are'} not recognized and not part of the digital score.';
        }
        if (canGenerate) {
          if (allRecognized) return 'Generate the digital score from the recognized pages.';
          return automatic
              ? 'Recognize the score and generate its digital score in one step.'
              : 'Automatic recognition is off. Recognize the score and generate its digital score in one step.';
        }
        return 'Every page is recognized.';
    }
  }

  /// Error styling (failure) rather than information.
  bool get isError => status.phase == AutoRecognitionPhase.failed;

  static String _pagesText(int n) => n == 1 ? '1 page is' : '$n pages are';

  static String _describe(List<int> pages) {
    final n = [for (final p in pages) '${p + 1}'];
    if (n.isEmpty) return 'no page';
    if (n.length == 1) return 'page ${n.first}';
    if (n.length > 6) return '${n.length} pages';
    return 'pages ${n.sublist(0, n.length - 1).join(', ')} and ${n.last}';
  }
}

/// Decides when a progressive job regenerates the digital score: after the
/// first usable page, then no more often than the rendering cost allows
/// (rendering grows with the number of pages), and always at the end.
class ProgressiveRenderPolicy {
  ProgressiveRenderPolicy({
    this.minInterval = const Duration(seconds: 3),
    this.costFactor = 2,
  });

  /// At least this long between two intermediate renders.
  final Duration minInterval;

  /// And at least [costFactor] × the last render's duration, so that
  /// rendering never takes more than about 1 / (1 + costFactor) of the time.
  final int costFactor;

  DateTime? _lastEnd;
  Duration _lastCost = Duration.zero;
  bool _rendered = false;

  bool get renderedOnce => _rendered;

  /// Whether to render now, after a page finished ([remaining] pages left).
  bool shouldRender({required DateTime now, required int remaining}) {
    if (remaining == 0) return true;
    if (!_rendered) return true;
    final last = _lastEnd;
    if (last == null) return true;
    final wait = _lastCost * costFactor;
    final gap = wait > minInterval ? wait : minInterval;
    return now.difference(last) >= gap;
  }

  void rendered({required DateTime end, required Duration cost}) {
    _rendered = true;
    _lastEnd = end;
    _lastCost = cost;
  }
}
