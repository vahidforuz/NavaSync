part of 'app_state.dart';

/// State of the recognition toolbar above the score (see
/// recognition_toolbar_model.dart). The commands themselves are the existing
/// [AppState.runCurrentPage] and [AppState.runAllPages].
extension RecognitionOps on AppState {
  /// True when every stage of [page] is complete in the engine, so a run up
  /// to the last stage has nothing to do. Pages restored from a project or
  /// made outdated by a parameter change are not (they would be processed
  /// again). A stage is only completed when the ones before it are.
  bool pageRecognized(int page) {
    final e = _engine;
    if (e == null || e.disposed || !hasDocument) return false;
    if (page < 0 || page >= pageCount) return false;
    return e.stageState(page, Stage.last) == StageState.completed;
  }

  /// True when [page] holds manual corrections or note edits (its
  /// correction set), which a new recognition run reconciles.
  bool pageHasCorrections(int page) => correctionSetOf(page) != null;

  RecognitionToolbarModel get recognitionToolbar {
    final run = activeRun;
    return RecognitionToolbarModel(
      hasDocument: hasDocument,
      engineAvailable: engineAvailable,
      opening: opening,
      pageCount: hasDocument ? pageCount : 0,
      currentPage: currentPage,
      recognizedPages: {
        for (var i = 0; i < (hasDocument ? pageCount : 0); i++)
          if (pageRecognized(i)) i,
      },
      busyReason: isCreatedScore
          ? 'This score was created in MaestroVision: there is nothing to recognize.'
          : autoRecognition.active
          ? 'Automatic recognition is in progress.'
          : preview.busy
          ? 'Wait until the digital score has been generated.'
          : correctionBusy
          ? 'Wait until the correction has been applied.'
          : null,
      progress: run == null
          ? null
          : RecognitionProgress(
              pages: run.pages,
              stage: run.stage,
              page: runPage,
              runStage: runStage,
              stagesDone: runStagesDone,
              stagesPlanned: runStagesPlanned,
              cancelling: cancelRequested,
            ),
    );
  }
}
