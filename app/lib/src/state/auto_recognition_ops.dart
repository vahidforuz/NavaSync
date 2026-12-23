part of 'app_state.dart';

/// Feature 20: automatic score generation. A job recognizes the pages of the
/// open document that are not recognized yet, one at a time and in document
/// order (so musical context flows from page to page), with the existing
/// [AppState.runStages]; it then generates the digital score with the
/// existing [AppState.generatePreview], progressively for multi-page
/// documents. Nothing here duplicates recognition logic.
///
/// One page is recognized at a time (one native worker): memory stays that
/// of a single page, and the UI isolate is never blocked. A job belongs to
/// the document it started on: when another document is opened the job is
/// cancelled and its results can never be applied to the new one.
extension AutoRecognitionOps on AppState {
  /// The status bar's state (progress, cancel, retry, generate).
  ScoreStatusModel get scoreStatus {
    final st = autoRecognition;
    final live =
        st.phase == AutoRecognitionPhase.recognizing &&
        running &&
        runStagesPlanned > 0;
    return ScoreStatusModel(
      // A created score is never recognized: no recognition status.
      hasDocument: hasDocument && !isCreatedScore,
      engineAvailable: engineAvailable,
      status: live
          ? st.copyWith(pageFraction: () => runStagesDone / runStagesPlanned)
          : st,
      pageCount: hasDocument ? pageCount : 0,
      recognizedPages: {
        for (var i = 0; i < (hasDocument ? pageCount : 0); i++)
          if (pageRecognized(i)) i,
      },
      automatic: recognitionSettings.automaticRecognition,
      hasDigitalScore: preview.result != null,
      advanced: recognitionSettings.advancedTools,
      busyReason: st.active
          ? null
          : running
          ? 'A recognition run is in progress.'
          : preview.busy
          ? 'Wait until the digital score has been generated.'
          : correctionBusy
          ? 'Wait until the correction has been applied.'
          : null,
      stageLabel: running ? runStage?.label : null,
    );
  }

  /// Importing (or opening) another score is allowed during an automatic
  /// recognition: the job is cancelled first. A manual run must be stopped.
  bool get canImport => !running || autoRecognition.active;

  /// Why Follow Score and Performance Evaluation must not start now: the
  /// score is still being recognized (its notes are about to change).
  String? get recognitionIncompleteReason => autoRecognition.active
      ? 'Recognition is still in progress. Wait until the digital score is complete, '
            'or cancel recognition to use the pages that are ready.'
      : null;

  /// Pages that are not part of the digital score because they are not
  /// recognized (shown with the score, and before an evaluation), or null.
  String? get incompleteScoreNotice {
    if (!hasDocument || preview.result == null || autoRecognition.active) {
      return null;
    }
    final missing = [
      for (var i = 0; i < pageCount; i++)
        if (!pageRecognized(i) && _pages[i]?.restored != true) i,
    ];
    if (missing.isEmpty) return null;
    return '${describePages(missing)[0].toUpperCase()}${describePages(missing).substring(1)} '
        '${missing.length == 1 ? 'is' : 'are'} not recognized and not part of the digital score.';
  }

  /// Opens a PDF or an image and, when Automatic Recognition is on, starts
  /// the complete pipeline and the digital score on it. A job running on
  /// the previous document is cancelled first.
  Future<bool> importScore(String path) async {
    final auto = recognitionSettings.automaticRecognition;
    final ok = await openDocument(path, autoImport: !auto);
    if (!ok) return false;
    // Default interface: the imported page is shown as is while it is
    // recognized (the recognition overlays belong to the advanced tools).
    if (!recognitionSettings.advancedTools &&
        (preview.mode == ScoreMode.recognition ||
            preview.mode == ScoreMode.sideBySide)) {
      preview.setMode(ScoreMode.original);
    }
    if (auto) unawaited(startAutomaticRecognition());
    return true;
  }

  /// Generate Digital Score / Retry / Resume: recognizes every page that is
  /// not recognized yet, then generates the digital score. Pages already
  /// recognized (and their manual corrections) are not processed again.
  /// Returns false when the job did not complete (cancelled, failed, or
  /// superseded by another document).
  Future<bool> startAutomaticRecognition() {
    if (autoRecognition.active) return _autoJob ?? Future.value(false);
    final job = _runAutomaticRecognition();
    _autoJob = job;
    return job;
  }

  /// Cancel Recognition: stops after the stage in progress (a native stage
  /// cannot be interrupted). Recognized pages are kept.
  void cancelAutomaticRecognition() {
    if (!autoRecognition.active) {
      cancelRun();
      return;
    }
    _autoCancel = true;
    autoRecognition = autoRecognition.copyWith(cancelling: true);
    cancelRun();
    _wakeAutoJob();
    addLog(LogLevel.warning, 'auto', 'Automatic recognition: cancellation requested');
    notifyListeners();
  }

  /// Cancels any job and run, and waits until the engine is idle.
  Future<void> stopRecognition() async {
    if (autoRecognition.active) cancelAutomaticRecognition();
    if (running) cancelRun();
    final job = _autoJob;
    if (job != null) await job;
    while (running) {
      await Future<void>.delayed(const Duration(milliseconds: 20));
    }
  }

  /// Application lifecycle: in the background the job finishes the page in
  /// progress and waits (mobile systems may suspend or stop background
  /// work); it continues when the application returns.
  void setAppBackgrounded(bool background) {
    if (_appBackgrounded == background) return;
    _appBackgrounded = background;
    if (!background) _wakeAutoJob();
    if (autoRecognition.phase == AutoRecognitionPhase.paused && !background) {
      autoRecognition = autoRecognition.copyWith(phase: AutoRecognitionPhase.recognizing);
      notifyListeners();
    }
  }

  void _wakeAutoJob() {
    final c = _autoWake;
    _autoWake = null;
    if (c != null && !c.isCompleted) c.complete();
  }

  void _setAuto(AutoRecognitionStatus s) {
    autoRecognition = s;
    notifyListeners();
  }

  Future<bool> _runAutomaticRecognition() async {
    final e = _engine;
    if (e == null || !hasDocument) return false;
    final serial = ++_autoJobSerial;
    final doc = _documentSerial;
    bool stale() =>
        _disposed || serial != _autoJobSerial || doc != _documentSerial || e.disposed;

    _autoCancel = false;
    final planned = [
      for (var i = 0; i < pageCount; i++)
        if (!pageRecognized(i)) i,
    ];
    final done = <int>{};
    final failed = <int>{};
    final errors = <int, String>{};
    _autoModeAtStart = preview.mode;
    _autoRevealed = false;
    _setAuto(
      AutoRecognitionStatus(
        phase: AutoRecognitionPhase.recognizing,
        pageCount: pageCount,
        plannedPages: planned,
      ),
    );
    addLog(
      LogLevel.info,
      'auto',
      planned.isEmpty
          ? 'Automatic recognition: every page is recognized; generating the digital score'
          : 'Automatic recognition started: ${describePages(planned)}',
    );
    final policy = ProgressiveRenderPolicy();
    final progressive = recognitionSettings.progressiveDisplay && pageCount > 1;

    // Waits for another run (a page being loaded) and while the application
    // is in the background. False when the job must end.
    Future<bool> ready() async {
      while (!stale() && !_autoCancel && (running || _appBackgrounded)) {
        if (_appBackgrounded &&
            autoRecognition.phase != AutoRecognitionPhase.paused) {
          _setAuto(autoRecognition.copyWith(phase: AutoRecognitionPhase.paused));
        }
        final wake = _autoWake ??= Completer<void>();
        await Future.any([
          wake.future,
          Future<void>.delayed(const Duration(milliseconds: 50)),
        ]);
      }
      if (!stale() && autoRecognition.phase == AutoRecognitionPhase.paused) {
        _setAuto(autoRecognition.copyWith(phase: AutoRecognitionPhase.recognizing));
      }
      return !stale() && !_autoCancel;
    }

    var cancelled = false;
    for (final pg in planned) {
      if (!await ready()) {
        cancelled = _autoCancel;
        break;
      }
      _setAuto(
        autoRecognition.copyWith(
          phase: AutoRecognitionPhase.recognizing,
          currentPage: () => pg,
          pageFraction: () => null,
        ),
      );
      lastRunErrors.remove(pg);
      await runStages(
        RunPlan(
          [pg],
          Stage.last,
          RunMode.upTo,
          'Recognize page ${pg + 1} of $pageCount',
        ),
      );
      if (stale()) return false;
      if (pageRecognized(pg)) {
        done.add(pg);
      } else if (lastRunOutcome == RunOutcome.cancelled || _autoCancel) {
        cancelled = true;
      } else {
        failed.add(pg);
        errors[pg] = lastRunErrors[pg] ?? 'the recognition did not finish';
      }
      _setAuto(
        autoRecognition.copyWith(
          donePages: {...done},
          failedPages: {...failed},
          pageErrors: {...errors},
          currentPage: () => null,
          pageFraction: () => null,
        ),
      );
      if (cancelled || _autoCancel) {
        cancelled = true;
        break;
      }
      // Progressive display: the first recognized page is shown at once;
      // later pages are added as often as the rendering cost allows.
      final remaining = autoRecognition.pendingPages.length;
      if (progressive &&
          done.isNotEmpty &&
          remaining > 0 &&
          policy.shouldRender(now: DateTime.now(), remaining: remaining)) {
        await _autoRender(policy, stale, intermediate: true);
        if (stale()) return false;
        if (_autoCancel) {
          cancelled = true;
          break;
        }
      }
    }

    String? scoreError;
    if (!cancelled && !stale()) {
      final usable = [
        for (var i = 0; i < pageCount; i++)
          if (_pages[i]?.state(Stage.duration) == StageState.completed ||
              _pages[i]?.state(Stage.duration) == StageState.restored)
            i,
      ];
      if (usable.isEmpty) {
        if (failed.isEmpty) {
          scoreError = 'No page could be recognized well enough to generate a digital score.';
        }
      } else {
        scoreError = await _autoRender(policy, stale, intermediate: false);
        if (stale()) return false;
        if (_autoCancel) cancelled = true;
      }
    }
    if (stale()) return false;
    final phase = cancelled
        ? AutoRecognitionPhase.cancelled
        : failed.isNotEmpty || scoreError != null
        ? AutoRecognitionPhase.failed
        : AutoRecognitionPhase.completed;
    _autoCancel = false;
    _setAuto(
      autoRecognition.copyWith(
        phase: phase,
        currentPage: () => null,
        pageFraction: () => null,
        scoreError: () => scoreError,
        cancelling: false,
      ),
    );
    addLog(
      phase == AutoRecognitionPhase.failed ? LogLevel.error : LogLevel.info,
      'auto',
      'Automatic recognition ${phase.name}: ${done.length} of ${planned.length} page(s) recognized'
          '${failed.isEmpty ? '' : ', failed: ${describePages(failed.toList()..sort())}'}'
          '${scoreError == null ? '' : '; digital score: $scoreError'}',
    );
    return phase == AutoRecognitionPhase.completed;
  }

  /// Generates the digital score inside a job; returns an error message or
  /// null. Shows the digital score the first time one is available, unless
  /// the user chose another view meanwhile.
  Future<String?> _autoRender(
    ProgressiveRenderPolicy policy,
    bool Function() stale, {
    required bool intermediate,
  }) async {
    // A regeneration started elsewhere (an edit): let it finish.
    while (preview.busy && !stale()) {
      await Future<void>.delayed(const Duration(milliseconds: 30));
    }
    if (stale()) return null;
    final back = autoRecognition.phase;
    _setAuto(autoRecognition.copyWith(phase: AutoRecognitionPhase.generating));
    final started = DateTime.now();
    final ok = await generatePreview();
    final end = DateTime.now();
    policy.rendered(end: end, cost: end.difference(started));
    if (stale()) return null;
    if (intermediate) {
      _setAuto(autoRecognition.copyWith(phase: back == AutoRecognitionPhase.generating ? AutoRecognitionPhase.recognizing : back));
    }
    if (preview.result != null && !_autoRevealed) {
      _autoRevealed = true;
      // Only when the user has not switched view since the job started: a
      // user who went back to the original score is not pulled away again.
      if (preview.mode == _autoModeAtStart && preview.mode != ScoreMode.digital) {
        preview.setMode(ScoreMode.digital);
      }
    }
    if (intermediate) return null; // retried at the end of the job
    // Nothing is invented: a score without a single renderable note or rest
    // is reported, not presented as a finished digital score.
    if (ok && preview.status == PreviewStatus.noRenderableEvents) {
      return 'No notes or rests could be recognized. Check that the file contains printed music.';
    }
    if (ok) return null;
    return preview.error == null
        ? 'The digital score could not be generated.'
        : 'The digital score could not be generated: ${preview.error}';
  }
}
