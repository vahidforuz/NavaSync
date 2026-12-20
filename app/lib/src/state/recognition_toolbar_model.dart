// What the recognition toolbar above the score shows and allows: pure rules
// (no Flutter, no engine), tested in test/recognition_toolbar_test.dart.
//
// The toolbar only starts the existing recognition commands
// (AppState.runCurrentPage / runAllPages, every stage up to the last one);
// this model decides when they are available, what the user is told before
// and after, and how the toolbar fits the available width.

import '../models/pipeline.dart';

/// The two toolbar commands.
enum RecognitionScope {
  currentPage('Run Current Page'),
  allPages('Run All Pages');

  const RecognitionScope(this.label);
  final String label;
}

/// The run in progress, as far as the toolbar needs it.
class RecognitionProgress {
  const RecognitionProgress({
    required this.pages,
    required this.stage,
    this.page,
    this.runStage,
    this.stagesDone = 0,
    this.stagesPlanned = 0,
    this.cancelling = false,
  });

  /// Pages of the plan, in run order, and its target stage.
  final List<int> pages;
  final Stage stage;

  /// Page and stage being processed (null before the first poll).
  final int? page;
  final Stage? runStage;
  final int stagesDone, stagesPlanned;
  final bool cancelling;

  /// "Recognizing page 3 of 10 · Noteheads"; a plan of one page names its
  /// page only. Import-only runs (a page being loaded) say so.
  String get text {
    final pg = page ?? (pages.isEmpty ? null : pages.first);
    final verb = stage == Stage.import ? 'Loading' : 'Recognizing';
    if (cancelling) return 'Stopping after the current stage…';
    if (pg == null) return '$verb…';
    final at = pages.indexOf(pg);
    final where = pages.length > 1 && at >= 0
        ? 'page ${at + 1} of ${pages.length}'
        : 'page ${pg + 1}';
    final st = runStage == null || stage == Stage.import
        ? ''
        : ' · ${runStage!.label}';
    return '$verb $where$st';
  }

  /// 0..1, or null while the size of the run is unknown.
  double? get fraction => stagesPlanned > 0
      ? (stagesDone / stagesPlanned).clamp(0.0, 1.0)
      : null;
}

/// The toolbar's state for one build.
class RecognitionToolbarModel {
  const RecognitionToolbarModel({
    required this.hasDocument,
    required this.pageCount,
    required this.currentPage,
    required this.recognizedPages,
    this.engineAvailable = true,
    this.opening = false,
    this.busyReason,
    this.progress,
  });

  final bool hasDocument, engineAvailable, opening;
  final int pageCount, currentPage;

  /// Pages whose every stage is complete in the engine (nothing to run).
  final Set<int> recognizedPages;

  /// Another operation holds the engine (a run, the digital score being
  /// generated, a correction): why the commands wait, or null.
  final String? busyReason;

  /// The run in progress, or null.
  final RecognitionProgress? progress;

  bool get running => progress != null;

  /// Why neither command can start now, or null.
  String? get blockedReason {
    if (!engineAvailable) return 'The recognition engine is not available.';
    if (opening) return 'Wait until the document is open.';
    if (!hasDocument || pageCount <= 0) {
      return 'Open a PDF or an image of a score first.';
    }
    if (running) return 'A recognition run is in progress.';
    return busyReason;
  }

  bool get singlePage => pageCount == 1;

  bool get canRunCurrent => blockedReason == null;

  /// Run All Pages is redundant for a single page (an image, a one-page PDF).
  bool get canRunAll => blockedReason == null && !singlePage;

  bool enabled(RecognitionScope scope) => switch (scope) {
    RecognitionScope.currentPage => canRunCurrent,
    RecognitionScope.allPages => canRunAll,
  };

  bool get currentRecognized => recognizedPages.contains(currentPage);
  int get recognizedCount =>
      recognizedPages.where((p) => p >= 0 && p < pageCount).length;
  bool get allRecognized => pageCount > 0 && recognizedCount == pageCount;

  String tooltip(RecognitionScope scope) {
    final blocked = blockedReason;
    switch (scope) {
      case RecognitionScope.currentPage:
        if (blocked != null) return blocked;
        return currentRecognized
            ? 'Page ${currentPage + 1} is already recognized'
            : 'Recognize page ${currentPage + 1}: run every recognition stage on it (F5)';
      case RecognitionScope.allPages:
        if (blocked != null) return blocked;
        if (singlePage) {
          return 'This document has a single page: use Run Current Page';
        }
        return allRecognized
            ? 'All $pageCount pages are already recognized'
            : 'Recognize all $pageCount pages, one after the other (Shift+F5)';
    }
  }

  /// Short state of the document, shown when there is room.
  String get statusText {
    if (!hasDocument || pageCount <= 0) return 'No document';
    if (singlePage) return currentRecognized ? 'Recognized' : 'Not recognized yet';
    final page = currentRecognized
        ? 'Page ${currentPage + 1} recognized'
        : 'Page ${currentPage + 1} not recognized';
    return '$page · $recognizedCount of $pageCount pages done';
  }

  /// The pages [scope] would (re)process: pages not fully recognized.
  List<int> pagesToRun(RecognitionScope scope) => switch (scope) {
    RecognitionScope.currentPage => [
      if (!currentRecognized) currentPage,
    ],
    RecognitionScope.allPages => [
      for (var i = 0; i < pageCount; i++)
        if (!recognizedPages.contains(i)) i,
    ],
  };

  /// Feedback when [scope] has nothing left to do.
  String nothingToDo(RecognitionScope scope) => switch (scope) {
    RecognitionScope.currentPage =>
      'Page ${currentPage + 1} is already recognized.',
    RecognitionScope.allPages =>
      'All $pageCount pages are already recognized.',
  };
}

/// "page 2", "pages 2 and 5", "pages 1, 3 and 4" (zero-based input).
String describePages(List<int> pages) {
  final n = [for (final p in pages) '${p + 1}'];
  if (n.isEmpty) return 'no page';
  if (n.length == 1) return 'page ${n.first}';
  return 'pages ${n.sublist(0, n.length - 1).join(', ')} and ${n.last}';
}

/// The warning shown before re-recognizing pages that hold manual
/// corrections or note edits (zero-based [pages]).
String reRecognitionWarning(List<int> pages) {
  final which = describePages(pages);
  final has = pages.length == 1 ? 'has' : 'have';
  return '${which[0].toUpperCase()}${which.substring(1)} $has manual '
      'corrections or note edits. Recognizing again keeps them and '
      'reconciles them with the new result, but a correction the engine '
      'cannot place reliably will be listed for review and may need to be '
      'checked again.';
}

/// The message after a run started from the toolbar.
({String text, bool error}) recognitionFeedback({
  required RecognitionScope scope,
  required int page,
  required int pageCount,
  required RunOutcome? outcome,
  required int failures,
}) {
  switch (outcome) {
    case RunOutcome.completed:
      return (
        text: scope == RecognitionScope.currentPage
            ? 'Page ${page + 1} recognized.'
            : 'All $pageCount pages recognized.',
        error: false,
      );
    case RunOutcome.cancelled:
      return (text: 'Recognition stopped.', error: false);
    case RunOutcome.failed:
    case null:
      final what = scope == RecognitionScope.currentPage
          ? 'Page ${page + 1} could not be recognized'
          : failures > 0
          ? 'Recognition failed on $failures of $pageCount pages'
          : 'Recognition did not finish';
      return (text: '$what: see the messages for the reason.', error: true);
  }
}

/// How the toolbar is laid out.
enum RecognitionToolbarArrangement {
  /// Both buttons on one row.
  row,

  /// One button under the other (very narrow screens).
  stacked,
}

class RecognitionToolbarLayout {
  const RecognitionToolbarLayout({
    required this.arrangement,
    required this.showStatus,
    required this.dense,
  });

  final RecognitionToolbarArrangement arrangement;

  /// Room for the status / progress text next to the buttons.
  final bool showStatus;

  /// Desktop: denser buttons (mouse targets).
  final bool dense;

  /// [buttonsWidth]: the two labelled buttons side by side (with their
  /// gap); [statusWidth]: the status text that would follow them;
  /// [padding]: horizontal padding of the bar.
  static RecognitionToolbarLayout of({
    required bool desktop,
    required bool mobile,
    required double width,
    required double buttonsWidth,
    required double statusWidth,
    double padding = 16,
  }) {
    final room = width - padding;
    final fits = buttonsWidth <= room;
    return RecognitionToolbarLayout(
      arrangement: fits
          ? RecognitionToolbarArrangement.row
          : RecognitionToolbarArrangement.stacked,
      showStatus: fits && !mobile && buttonsWidth + statusWidth <= room,
      dense: desktop,
    );
  }
}

/// How a recognition run ended (AppState.lastRunOutcome).
enum RunOutcome { completed, failed, cancelled }
