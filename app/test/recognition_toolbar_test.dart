// The recognition toolbar above the score (Run Current Page / Run All Pages):
// its pure rules, then its state against the real C++ engine (Dart FFI, as
// in native_engine_test.dart). No widgets are pumped.

import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/pipeline.dart';
import 'package:navasync_app/src/models/recognition.dart';
import 'package:navasync_app/src/state/app_state.dart';
import 'package:shared_preferences/shared_preferences.dart';

import 'support/fixtures.dart';

RecognitionToolbarModel model({
  bool hasDocument = true,
  int pageCount = 10,
  int currentPage = 2,
  Set<int> recognized = const {},
  bool opening = false,
  bool engineAvailable = true,
  String? busy,
  RecognitionProgress? progress,
}) => RecognitionToolbarModel(
  hasDocument: hasDocument,
  pageCount: pageCount,
  currentPage: currentPage,
  recognizedPages: recognized,
  opening: opening,
  engineAvailable: engineAvailable,
  busyReason: busy,
  progress: progress,
);

Future<void> wait(int ms) => Future<void>.delayed(Duration(milliseconds: ms));

void main() {
  group('availability', () {
    test('no document: both commands disabled with a reason', () {
      final m = model(hasDocument: false, pageCount: 0);
      expect(m.canRunCurrent, isFalse);
      expect(m.canRunAll, isFalse);
      expect(m.blockedReason, 'Open a PDF or an image of a score first.');
      expect(m.tooltip(RecognitionScope.currentPage), m.blockedReason);
      expect(m.statusText, 'No document');
    });

    test('engine missing or document opening', () {
      expect(model(engineAvailable: false).canRunCurrent, isFalse);
      expect(model(opening: true).blockedReason, contains('Wait'));
    });

    test('a multi-page document enables both', () {
      final m = model();
      expect(m.canRunCurrent, isTrue);
      expect(m.canRunAll, isTrue);
      expect(m.tooltip(RecognitionScope.currentPage), contains('page 3'));
      expect(m.tooltip(RecognitionScope.allPages), contains('all 10 pages'));
    });

    test('a single page (an image) disables Run All Pages only', () {
      final m = model(pageCount: 1, currentPage: 0);
      expect(m.canRunCurrent, isTrue);
      expect(m.canRunAll, isFalse);
      expect(m.enabled(RecognitionScope.allPages), isFalse);
      expect(m.tooltip(RecognitionScope.allPages), contains('single page'));
      expect(m.statusText, 'Not recognized yet');
    });

    test('a run in progress or another engine operation blocks both', () {
      final running = model(
        progress: const RecognitionProgress(pages: [2], stage: Stage.duration),
      );
      expect(running.canRunCurrent, isFalse);
      expect(running.canRunAll, isFalse);
      final busy = model(busy: 'Wait until the digital score has been generated.');
      expect(busy.canRunCurrent, isFalse);
      expect(busy.tooltip(RecognitionScope.allPages), contains('digital score'));
    });
  });

  group('pages to run', () {
    test('only pages that are not fully recognized', () {
      final m = model(pageCount: 4, currentPage: 1, recognized: {1, 3});
      expect(m.pagesToRun(RecognitionScope.currentPage), isEmpty);
      expect(m.pagesToRun(RecognitionScope.allPages), [0, 2]);
      expect(m.nothingToDo(RecognitionScope.currentPage), 'Page 2 is already recognized.');
      expect(m.tooltip(RecognitionScope.currentPage), contains('already recognized'));
      expect(m.statusText, 'Page 2 recognized · 2 of 4 pages done');
      final done = model(pageCount: 2, currentPage: 0, recognized: {0, 1});
      expect(done.allRecognized, isTrue);
      expect(done.pagesToRun(RecognitionScope.allPages), isEmpty);
      expect(done.nothingToDo(RecognitionScope.allPages), 'All 2 pages are already recognized.');
    });

    test('page lists and the re-recognition warning', () {
      expect(describePages([1]), 'page 2');
      expect(describePages([0, 4]), 'pages 1 and 5');
      expect(describePages([0, 2, 3]), 'pages 1, 3 and 4');
      final w = reRecognitionWarning([0, 4]);
      expect(w, startsWith('Pages 1 and 5 have manual corrections'));
      expect(w, contains('keeps them'));
      expect(w, contains('listed for review'));
      expect(reRecognitionWarning([2]), startsWith('Page 3 has manual corrections'));
    });
  });

  group('progress', () {
    test('multi-page: "Recognizing page 3 of 10"', () {
      final p = RecognitionProgress(
        pages: [for (var i = 0; i < 10; i++) i],
        stage: Stage.duration,
        page: 2,
        runStage: Stage.noteheads,
        stagesDone: 25,
        stagesPlanned: 100,
      );
      expect(p.text, 'Recognizing page 3 of 10 · Noteheads');
      expect(p.fraction, 0.25);
    });

    test('one page, a page being loaded, stopping, unknown size', () {
      expect(
        const RecognitionProgress(pages: [4], stage: Stage.duration, page: 4, runStage: Stage.stems).text,
        'Recognizing page 5 · Stems',
      );
      expect(
        const RecognitionProgress(pages: [1], stage: Stage.import, page: 1, runStage: Stage.import).text,
        'Loading page 2',
      );
      expect(
        const RecognitionProgress(pages: [0], stage: Stage.duration, cancelling: true).text,
        'Stopping after the current stage…',
      );
      expect(const RecognitionProgress(pages: [0], stage: Stage.duration).text, 'Recognizing page 1');
      expect(const RecognitionProgress(pages: [0], stage: Stage.duration).fraction, isNull);
    });
  });

  group('feedback', () {
    test('success, stop and failure', () {
      var f = recognitionFeedback(
        scope: RecognitionScope.currentPage,
        page: 2,
        pageCount: 10,
        outcome: RunOutcome.completed,
        failures: 0,
      );
      expect(f, (text: 'Page 3 recognized.', error: false));
      f = recognitionFeedback(
        scope: RecognitionScope.allPages,
        page: 0,
        pageCount: 10,
        outcome: RunOutcome.completed,
        failures: 0,
      );
      expect(f.text, 'All 10 pages recognized.');
      f = recognitionFeedback(
        scope: RecognitionScope.allPages,
        page: 0,
        pageCount: 10,
        outcome: RunOutcome.cancelled,
        failures: 0,
      );
      expect(f, (text: 'Recognition stopped.', error: false));
      f = recognitionFeedback(
        scope: RecognitionScope.allPages,
        page: 0,
        pageCount: 10,
        outcome: RunOutcome.failed,
        failures: 2,
      );
      expect(f.error, isTrue);
      expect(f.text, 'Recognition failed on 2 of 10 pages: see the messages for the reason.');
      f = recognitionFeedback(
        scope: RecognitionScope.currentPage,
        page: 0,
        pageCount: 1,
        outcome: RunOutcome.failed,
        failures: 1,
      );
      expect(f.text, startsWith('Page 1 could not be recognized'));
    });
  });

  group('layout', () {
    // Two labelled buttons are about 330 logical pixels wide.
    const buttons = 330.0, status = 200.0;

    test('desktop: one row with the status', () {
      final l = RecognitionToolbarLayout.of(
        desktop: true,
        mobile: false,
        width: 900,
        buttonsWidth: buttons,
        statusWidth: status,
      );
      expect(l.arrangement, RecognitionToolbarArrangement.row);
      expect(l.showStatus, isTrue);
      expect(l.dense, isTrue);
    });

    test('desktop with a narrow score column: buttons kept, status dropped', () {
      final l = RecognitionToolbarLayout.of(
        desktop: true,
        mobile: false,
        width: 400,
        buttonsWidth: buttons,
        statusWidth: status,
      );
      expect(l.arrangement, RecognitionToolbarArrangement.row);
      expect(l.showStatus, isFalse);
    });

    test('tablet: compact row (touch sizes)', () {
      final l = RecognitionToolbarLayout.of(
        desktop: false,
        mobile: false,
        width: 768,
        buttonsWidth: buttons,
        statusWidth: status,
      );
      expect(l.arrangement, RecognitionToolbarArrangement.row);
      expect(l.dense, isFalse);
    });

    test('mobile: one row without status, stacked when too narrow', () {
      final phone = RecognitionToolbarLayout.of(
        desktop: false,
        mobile: true,
        width: 390,
        buttonsWidth: buttons,
        statusWidth: status,
      );
      expect(phone.arrangement, RecognitionToolbarArrangement.row);
      expect(phone.showStatus, isFalse);
      final narrow = RecognitionToolbarLayout.of(
        desktop: false,
        mobile: true,
        width: 320,
        buttonsWidth: buttons,
        statusWidth: status,
      );
      expect(narrow.arrangement, RecognitionToolbarArrangement.stacked);
      // Large text on a common phone width also stacks instead of clipping.
      final largeText = RecognitionToolbarLayout.of(
        desktop: false,
        mobile: true,
        width: 412,
        buttonsWidth: buttons * 1.3,
        statusWidth: status,
      );
      expect(largeText.arrangement, RecognitionToolbarArrangement.stacked);
    });
  });

  group('with the engine', () {
    TestWidgetsFlutterBinding.ensureInitialized();
    setUp(() => SharedPreferences.setMockInitialValues({}));
    late Fixtures fx;
    setUpAll(() async => fx = await Fixtures.create());

    Future<AppState> open(String path) async {
      final s = AppState();
      for (var i = 0; i < 200 && s.engine == null; i++) {
        await wait(10);
      }
      expect(await s.openDocument(path), isTrue, reason: s.lastError);
      while (s.running) {
        await wait(10);
      }
      return s;
    }

    test('an image: Run Current Page only; recognized after the run; corrections detected', () async {
      final s = await open(fx.singlePage);
      addTearDown(s.dispose);
      var m = s.recognitionToolbar;
      // Opening loads the page but does not recognize it.
      expect(s.engine!.stageState(0, Stage.import), StageState.completed);
      expect(s.engine!.stageState(0, Stage.preprocessing), isNot(StageState.completed));
      expect(m.singlePage, isTrue);
      expect(m.canRunCurrent, isTrue);
      expect(m.canRunAll, isFalse);
      expect(m.pagesToRun(RecognitionScope.currentPage), [0]);
      expect(s.pageHasCorrections(0), isFalse);

      // The toolbar's command is the existing run (every stage).
      final run = s.runCurrentPage(Stage.last, RunMode.upTo);
      m = s.recognitionToolbar;
      expect(m.running, isTrue);
      expect(m.canRunCurrent, isFalse, reason: 'no duplicate run');
      expect(m.progress!.text, startsWith('Recognizing page 1'));
      expect(await run, isTrue);
      expect(s.lastRunOutcome, RunOutcome.completed);
      expect(s.lastRunFailures, 0);
      m = s.recognitionToolbar;
      expect(m.running, isFalse);
      expect(m.currentRecognized, isTrue);
      expect(m.pagesToRun(RecognitionScope.currentPage), isEmpty);
      expect(m.statusText, 'Recognized');

      // A manual correction, then outdated results: running again would
      // reprocess a corrected page, so the toolbar asks first.
      final head = s.current!.symbols.firstWhere(
        (x) => x.kind == SymbolKind.notehead && x.staffIndex >= 0,
      );
      expect(s.deleteSymbols([head.id]), isTrue);
      expect(s.pageHasCorrections(0), isTrue);
      s.engine!.invalidate(0, Stage.noteheads);
      m = s.recognitionToolbar;
      expect(m.currentRecognized, isFalse);
      expect(m.pagesToRun(RecognitionScope.currentPage), [0]);
      expect([for (final p in m.pagesToRun(RecognitionScope.currentPage)) if (s.pageHasCorrections(p)) p], [0]);
      // The engine keeps the correction through the new run.
      expect(await s.runCurrentPage(Stage.last, RunMode.upTo), isTrue);
      expect(s.pageHasCorrections(0), isTrue);
      expect(s.recognitionToolbar.currentRecognized, isTrue);
    });

    test('a multi-page PDF: both commands; per-page state; a stopped run', () async {
      final s = await open(fx.multiPagePdf);
      addTearDown(s.dispose);
      expect(s.pageCount, greaterThan(1));
      var m = s.recognitionToolbar;
      expect(m.canRunAll, isTrue);
      expect(m.recognizedCount, 0);
      expect(m.pagesToRun(RecognitionScope.allPages), [for (var i = 0; i < s.pageCount; i++) i]);

      // Stop right away: the outcome is "stopped", not an error.
      final all = s.runAllPages();
      m = s.recognitionToolbar;
      expect(m.progress!.pages.length, s.pageCount);
      expect(m.progress!.text, startsWith('Recognizing'));
      s.cancelRun();
      expect(s.recognitionToolbar.progress!.cancelling, isTrue);
      expect(await all, isFalse);
      expect(s.lastRunOutcome, RunOutcome.cancelled);
      expect(
        recognitionFeedback(
          scope: RecognitionScope.allPages,
          page: 0,
          pageCount: s.pageCount,
          outcome: s.lastRunOutcome,
          failures: s.lastRunFailures,
        ).error,
        isFalse,
      );

      expect(await s.runCurrentPage(Stage.last, RunMode.upTo), isTrue);
      m = s.recognitionToolbar;
      expect(m.recognizedCount, 1);
      expect(m.pagesToRun(RecognitionScope.allPages), [for (var i = 1; i < s.pageCount; i++) i]);
      expect(m.statusText, 'Page 1 recognized · 1 of ${s.pageCount} pages done');
    });

    test('closing the document disables the commands', () async {
      final s = await open(fx.singlePage);
      addTearDown(s.dispose);
      await s.closeDocument();
      final m = s.recognitionToolbar;
      expect(m.canRunCurrent, isFalse);
      expect(m.canRunAll, isFalse);
      expect(s.lastRunOutcome, isNull);
    });
  });
}
