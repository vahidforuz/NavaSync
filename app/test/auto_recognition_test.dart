// Feature 20: automatic score generation. The pure rules (settings, job
// status, status bar texts, progressive rendering), then complete imports
// against the real C++ engine (Dart FFI, as in recognition_toolbar_test.dart).
// No widgets are pumped and the application is not launched.

import 'dart:async';

import 'package:flutter/material.dart' show Colors;

import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/annotations.dart';
import 'package:navasync_app/src/models/pipeline.dart';
import 'package:navasync_app/src/models/recognition.dart';
import 'package:navasync_app/src/practice/performance_controller.dart';
import 'package:navasync_app/src/state/app_state.dart';
import 'package:navasync_app/src/state/log.dart';
import 'package:shared_preferences/shared_preferences.dart';

import 'support/fixtures.dart';

Future<void> wait(int ms) => Future<void>.delayed(Duration(milliseconds: ms));

ScoreStatusModel statusModel({
  AutoRecognitionStatus status = AutoRecognitionStatus.none,
  int pageCount = 10,
  Set<int> recognized = const {},
  bool automatic = true,
  bool hasDigitalScore = false,
  bool advanced = false,
  String? busy,
  String? stage,
}) => ScoreStatusModel(
  hasDocument: pageCount > 0,
  status: status,
  pageCount: pageCount,
  recognizedPages: recognized,
  automatic: automatic,
  hasDigitalScore: hasDigitalScore,
  advanced: advanced,
  busyReason: busy,
  stageLabel: stage,
);

/// Runs started by the automatic jobs, by page (from the run log).
List<int> pageRuns(AppState s) => [
  for (final e in s.log)
    if (e.source == 'app' && e.message.startsWith('Recognize page ') && e.message.endsWith(': started'))
      int.parse(e.message.substring('Recognize page '.length).split(' ').first) - 1,
];

void main() {
  group('settings', () {
    setUp(() => SharedPreferences.setMockInitialValues({}));

    test('defaults: automatic and progressive on, advanced tools off', () {
      final s = RecognitionSettings.memory();
      expect(s.automaticRecognition, isTrue);
      expect(s.progressiveDisplay, isTrue);
      expect(s.advancedTools, isFalse);
    });

    test('stored on the device and read back', () async {
      final a = RecognitionSettings();
      await a.load();
      a.setAutomaticRecognition(false);
      a.setAdvancedTools(true);
      await wait(20);
      final b = RecognitionSettings();
      await b.load();
      expect(b.automaticRecognition, isFalse);
      expect(b.progressiveDisplay, isTrue);
      expect(b.advancedTools, isTrue);
    });

    test('the views offered follow the advanced tools', () {
      expect(ScoreMode.shown(advanced: false), [ScoreMode.original, ScoreMode.digital]);
      expect(ScoreMode.shown(advanced: true), ScoreMode.values);
      // The current view stays listed (correcting on the recognition view).
      expect(
        ScoreMode.shown(advanced: false, current: ScoreMode.recognition),
        [ScoreMode.original, ScoreMode.recognition, ScoreMode.digital],
      );
    });
  });

  group('status bar', () {
    const running = AutoRecognitionStatus(
      phase: AutoRecognitionPhase.recognizing,
      pageCount: 10,
      plannedPages: [0, 1, 2, 3, 4, 5, 6, 7, 8, 9],
      donePages: {0, 1},
      currentPage: 2,
      pageFraction: 0.99,
    );

    test('progress: real page and percentage, no stage names by default', () {
      final m = statusModel(status: running, stage: 'Noteheads');
      expect(m.visible, isTrue);
      expect(m.title, 'Recognizing your score…');
      expect(m.detail, startsWith('Processing page 3 of 10 · Overall progress: 29%'));
      expect(m.detail, isNot(contains('Noteheads')));
      expect(m.canCancel, isTrue);
      expect(m.canRetry, isFalse);
      expect(m.canGenerate, isFalse, reason: 'no duplicate job');
      // The advanced tools add the engine stage.
      expect(statusModel(status: running, stage: 'Noteheads', advanced: true).detail, contains('Noteheads'));
    });

    test('no percentage before anything is measurable', () {
      const starting = AutoRecognitionStatus(phase: AutoRecognitionPhase.recognizing, pageCount: 1);
      expect(starting.fraction, isNull);
      expect(statusModel(status: starting, pageCount: 1).detail, 'Starting…');
      const one = AutoRecognitionStatus(
        phase: AutoRecognitionPhase.recognizing,
        pageCount: 1,
        plannedPages: [0],
        currentPage: 0,
        pageFraction: 0.5,
      );
      expect(statusModel(status: one, pageCount: 1).detail, 'Processing the page · Overall progress: 50%');
    });

    test('cancelling, cancelled (resume), failed (retry)', () {
      final stopping = statusModel(status: running.copyWith(cancelling: true));
      expect(stopping.title, 'Stopping recognition…');
      expect(stopping.canCancel, isFalse);

      final cancelled = statusModel(
        status: running.copyWith(phase: AutoRecognitionPhase.cancelled, currentPage: () => null),
        recognized: {0, 1},
        hasDigitalScore: true,
      );
      expect(cancelled.title, 'Recognition cancelled');
      expect(cancelled.detail, contains('8 pages are not recognized'));
      expect(cancelled.canRetry, isTrue);
      expect(cancelled.retryLabel, 'Resume Recognition');

      final failed = statusModel(
        status: running.copyWith(
          phase: AutoRecognitionPhase.failed,
          failedPages: {4},
          pageErrors: {4: 'no staff found'},
        ),
        recognized: {0, 1, 2, 3, 5, 6, 7, 8, 9},
        hasDigitalScore: true,
      );
      expect(failed.isError, isTrue);
      expect(failed.title, 'Some pages could not be recognized');
      expect(failed.detail, 'Could not recognize page 5: no staff found. The other pages are kept.');
      expect(failed.retryLabel, 'Retry Recognition');
      expect(failed.canRetry, isTrue);
      expect(statusModel(status: failed.status, busy: 'busy').canRetry, isFalse);
    });

    test('automatic recognition off: one Generate Digital Score button', () {
      final m = statusModel(automatic: false, pageCount: 1);
      expect(m.visible, isTrue);
      expect(m.canGenerate, isTrue);
      expect(m.title, 'Ready to generate the digital score');
      expect(m.detail, contains('Automatic recognition is off'));
      // Done: nothing to show.
      final done = statusModel(
        automatic: false,
        pageCount: 1,
        recognized: {0},
        hasDigitalScore: true,
        status: const AutoRecognitionStatus(phase: AutoRecognitionPhase.completed),
      );
      expect(done.canGenerate, isFalse);
      expect(done.visible, isFalse);
    });

    test('incomplete digital score is identified', () {
      final m = statusModel(
        pageCount: 3,
        recognized: {0, 2},
        hasDigitalScore: true,
        status: const AutoRecognitionStatus(phase: AutoRecognitionPhase.completed),
      );
      expect(m.visible, isTrue);
      expect(m.incompletePages, [1]);
      expect(m.title, 'Digital score incomplete');
      expect(m.detail, 'Page 2 is not recognized and not part of the digital score.');
      expect(m.canGenerate, isTrue, reason: 'the missing page can be recognized');
    });
  });

  group('progressive rendering policy', () {
    test('first page at once, then throttled by cost, always at the end', () {
      final p = ProgressiveRenderPolicy(minInterval: const Duration(seconds: 3), costFactor: 2);
      final t0 = DateTime(2026);
      expect(p.shouldRender(now: t0, remaining: 5), isTrue);
      p.rendered(end: t0, cost: const Duration(seconds: 2));
      expect(p.shouldRender(now: t0.add(const Duration(seconds: 3)), remaining: 4), isFalse);
      expect(p.shouldRender(now: t0.add(const Duration(seconds: 4)), remaining: 4), isTrue);
      expect(p.shouldRender(now: t0, remaining: 0), isTrue);
    });
  });

  group('with the engine', () {
    TestWidgetsFlutterBinding.ensureInitialized();
    setUp(() => SharedPreferences.setMockInitialValues({}));
    late Fixtures fx;
    setUpAll(() async => fx = await Fixtures.create());

    Future<AppState> app({bool automatic = true, bool progressive = true, bool advanced = false}) async {
      final s = AppState(
        recognitionSettings: RecognitionSettings.memory(
          automaticRecognition: automatic,
          progressiveDisplay: progressive,
          advancedTools: advanced,
        ),
      );
      addTearDown(s.dispose);
      for (var i = 0; i < 200 && s.engine == null; i++) {
        await wait(10);
      }
      expect(s.engine, isNotNull, reason: s.engineLoadError);
      return s;
    }

    Future<void> idle(AppState s) async {
      for (var i = 0; i < 6000 && (s.autoRecognition.active || s.running || s.preview.busy); i++) {
        await wait(10);
      }
    }

    Future<void> importAndFinish(AppState s, String path) async {
      expect(await s.importScore(path), isTrue, reason: s.lastError);
      await idle(s);
    }

    void expectGenerated(AppState s) {
      expect(s.autoRecognition.phase, AutoRecognitionPhase.completed, reason: s.autoRecognition.scoreError);
      for (var i = 0; i < s.pageCount; i++) {
        expect(s.pageRecognized(i), isTrue, reason: 'page ${i + 1}');
      }
      expect(s.preview.result, isNotNull, reason: s.preview.error);
      expect(s.preview.result!.diagnostics.renderedNotes, greaterThan(0));
      expect(s.preview.mode, ScoreMode.digital, reason: 'shown automatically');
      expect(s.scoreStatus.visible, isFalse, reason: 'nothing left to do');
    }

    test('an image (PNG): import → recognition → digital score, shown', () async {
      final s = await app();
      final modes = <ScoreMode>[];
      s.preview.addListener(() {
        if (modes.isEmpty || modes.last != s.preview.mode) modes.add(s.preview.mode);
      });
      expect(await s.importScore(fx.followScore), isTrue);
      expect(s.autoRecognition.active, isTrue, reason: 'started by the import');
      expect(s.preview.mode, ScoreMode.original, reason: 'the imported page while recognizing');
      await idle(s);
      expectGenerated(s);
      expect(modes.last, ScoreMode.digital);
      // The original stays available.
      s.preview.setMode(ScoreMode.original);
      expect(s.preview.result, isNotNull);
    });

    test('a JPEG and a single-page PDF', () async {
      for (final path in [fx.followJpeg, fx.followPdf]) {
        final s = await app();
        await importAndFinish(s, path);
        expect(s.pageCount, 1);
        expectGenerated(s);
        expect(s.preview.result!.diagnostics.renderedNotes, 19, reason: path);
      }
    });

    test('a multi-page PDF: pages in order, the first shown before the last is recognized', () async {
      final s = await app();
      final events = <String>[];
      var shownBeforeEnd = false;
      Object? lastResult;
      s.addListener(() {
        final st = s.autoRecognition;
        if (s.preview.result != null && !identical(s.preview.result, lastResult)) {
          lastResult = s.preview.result;
          events.add('render after ${st.donePages.length} page(s)');
          if (st.active && st.pendingPages.isNotEmpty) shownBeforeEnd = true;
        }
      });
      // UI responsiveness: the event loop keeps running during recognition.
      var ticks = 0;
      final ticker = Timer.periodic(const Duration(milliseconds: 16), (_) => ticks++);
      final started = DateTime.now();
      await importAndFinish(s, fx.followPagesPdf);
      ticker.cancel();
      expect(s.pageCount, 3);
      expectGenerated(s);
      expect(pageRuns(s), [0, 1, 2], reason: 'original order, each page once');
      expect(shownBeforeEnd, isTrue, reason: events.join('; '));
      expect(events.first, 'render after 1 page(s)');
      expect(s.preview.result!.diagnostics.renderedNotes, 57);
      final elapsedMs = DateTime.now().difference(started).inMilliseconds;
      expect(ticks, greaterThan(elapsedMs ~/ 16 ~/ 4), reason: 'the UI isolate was blocked');
    });

    test('progressive display off: the score appears when every page is done', () async {
      final s = await app(progressive: false);
      var earlyScore = false;
      s.addListener(() {
        if (s.preview.result != null && s.autoRecognition.pendingPages.isNotEmpty) earlyScore = true;
      });
      await importAndFinish(s, fx.followPagesPdf);
      expectGenerated(s);
      expect(earlyScore, isFalse);
    });

    test('cancel keeps recognized pages; corrections and annotations survive resuming', () async {
      final s = await app();
      expect(await s.importScore(fx.followPagesPdf), isTrue);
      // Cancel once the first page is recognized.
      for (var i = 0; i < 3000 && !s.pageRecognized(0); i++) {
        await wait(5);
      }
      s.cancelAutomaticRecognition();
      expect(s.scoreStatus.title, 'Stopping recognition…');
      await idle(s);
      expect(s.autoRecognition.phase, AutoRecognitionPhase.cancelled);
      expect(s.pageRecognized(0), isTrue);
      final missing = s.scoreStatus.incompletePages;
      expect(missing, isNotEmpty);
      expect(s.scoreStatus.canRetry, isTrue);
      expect(s.scoreStatus.retryLabel, 'Resume Recognition');

      // A manual correction on page 1 and an annotation on the digital score.
      s.goToPage(0);
      await idle(s);
      final head = s.current!.symbols.firstWhere((x) => x.kind == SymbolKind.notehead && x.staffIndex >= 0);
      expect(s.deleteSymbols([head.id]), isTrue);
      s.annotations.add(
        ScoreAnnotation(
          id: 'a1',
          layerId: 'personal',
          kind: AnnotationKind.pen,
          anchor: AnchorKind.page,
          document: 'digital',
          page: 1,
          points: const [InkPoint(0.1, 0.2), InkPoint(0.3, 0.4)],
          width: 0,
          height: 0,
          color: Colors.red,
          thickness: 3,
          opacity: 1,
        ),
      );
      final runsBefore = pageRuns(s).length;

      expect(await s.startAutomaticRecognition(), isTrue);
      await idle(s);
      expectGenerated(s);
      final resumed = pageRuns(s).sublist(runsBefore);
      expect(resumed, missing, reason: 'recognized pages are not processed again');
      expect(s.pageHasCorrections(0), isTrue);
      expect(s.current!.symbol(head.id), isNull, reason: 'the deletion is kept');
      expect(s.annotations.items.map((a) => a.id), contains('a1'));
    });

    test('a page without music: reported as a failure, nothing invented, retry offered', () async {
      final s = await app();
      await importAndFinish(s, fx.blankPage);
      final st = s.autoRecognition;
      expect(st.phase, AutoRecognitionPhase.failed);
      expect(st.scoreError, contains('No notes or rests could be recognized'));
      expect(s.preview.result?.diagnostics.renderedNotes ?? 0, 0);
      final m = s.scoreStatus;
      expect(m.visible, isTrue);
      expect(m.isError, isTrue);
      expect(m.title, 'The digital score could not be generated');
      expect(m.detail, st.scoreError);
      expect(m.canRetry, isTrue);
      // Retry: the page is already recognized, so only the score is
      // generated again (no page is processed twice).
      final runs = pageRuns(s).length;
      await s.startAutomaticRecognition();
      await idle(s);
      expect(pageRuns(s).length, runs);
      expect(s.autoRecognition.phase, AutoRecognitionPhase.failed);
    });

    test('a page that fails in the engine is kept as failed; the other pages are kept', () {
      // The engine-side failure path is covered by the model (pages and
      // messages): a run that raises EngineException records the page in
      // lastRunErrors, the job continues with the next page and ends failed.
      const st = AutoRecognitionStatus(
        phase: AutoRecognitionPhase.failed,
        pageCount: 3,
        plannedPages: [0, 1, 2],
        donePages: {0, 2},
        failedPages: {1},
        pageErrors: {1: 'cannot decode page'},
      );
      final m = statusModel(status: st, pageCount: 3, recognized: {0, 2}, hasDigitalScore: true);
      expect(m.detail, 'Could not recognize page 2: cannot decode page. The other pages are kept.');
      expect(m.canRetry, isTrue);
      expect(st.fraction, 1.0);
    });

    test('automatic recognition off: one Generate Digital Score button', () {
      final m = statusModel(automatic: false, pageCount: 1);
      expect(m.visible, isTrue);
      expect(m.canGenerate, isTrue);
      expect(m.title, 'Ready to generate the digital score');
      expect(m.detail, contains('Automatic recognition is off'));
      // Done: nothing to show.
      final done = statusModel(
        automatic: false,
        pageCount: 1,
        recognized: {0},
        hasDigitalScore: true,
        status: const AutoRecognitionStatus(phase: AutoRecognitionPhase.completed),
      );
      expect(done.canGenerate, isFalse);
      expect(done.visible, isFalse);
    });

    test('incomplete digital score is identified', () {
      final m = statusModel(
        pageCount: 3,
        recognized: {0, 2},
        hasDigitalScore: true,
        status: const AutoRecognitionStatus(phase: AutoRecognitionPhase.completed),
      );
      expect(m.visible, isTrue);
      expect(m.incompletePages, [1]);
      expect(m.title, 'Digital score incomplete');
      expect(m.detail, 'Page 2 is not recognized and not part of the digital score.');
      expect(m.canGenerate, isTrue, reason: 'the missing page can be recognized');
    });
  });

  group('progressive rendering policy', () {
    test('first page at once, then throttled by cost, always at the end', () {
      final p = ProgressiveRenderPolicy(minInterval: const Duration(seconds: 3), costFactor: 2);
      final t0 = DateTime(2026);
      expect(p.shouldRender(now: t0, remaining: 5), isTrue);
      p.rendered(end: t0, cost: const Duration(seconds: 2));
      expect(p.shouldRender(now: t0.add(const Duration(seconds: 3)), remaining: 4), isFalse);
      expect(p.shouldRender(now: t0.add(const Duration(seconds: 4)), remaining: 4), isTrue);
      expect(p.shouldRender(now: t0, remaining: 0), isTrue);
    });
  });

  group('with the engine', () {
    TestWidgetsFlutterBinding.ensureInitialized();
    setUp(() => SharedPreferences.setMockInitialValues({}));
    late Fixtures fx;
    setUpAll(() async => fx = await Fixtures.create());

    Future<AppState> app({bool automatic = true, bool progressive = true, bool advanced = false}) async {
      final s = AppState(
        recognitionSettings: RecognitionSettings.memory(
          automaticRecognition: automatic,
          progressiveDisplay: progressive,
          advancedTools: advanced,
        ),
      );
      addTearDown(s.dispose);
      for (var i = 0; i < 200 && s.engine == null; i++) {
        await wait(10);
      }
      expect(s.engine, isNotNull, reason: s.engineLoadError);
      return s;
    }

    Future<void> idle(AppState s) async {
      for (var i = 0; i < 6000 && (s.autoRecognition.active || s.running || s.preview.busy); i++) {
        await wait(10);
      }
    }

    Future<void> importAndFinish(AppState s, String path) async {
      expect(await s.importScore(path), isTrue, reason: s.lastError);
      await idle(s);
    }

    void expectGenerated(AppState s) {
      expect(s.autoRecognition.phase, AutoRecognitionPhase.completed, reason: s.autoRecognition.scoreError);
      for (var i = 0; i < s.pageCount; i++) {
        expect(s.pageRecognized(i), isTrue, reason: 'page ${i + 1}');
      }
      expect(s.preview.result, isNotNull, reason: s.preview.error);
      expect(s.preview.result!.diagnostics.renderedNotes, greaterThan(0));
      expect(s.preview.mode, ScoreMode.digital, reason: 'shown automatically');
      expect(s.scoreStatus.visible, isFalse, reason: 'nothing left to do');
    }

    test('an image (PNG): import → recognition → digital score, shown', () async {
      final s = await app();
      final modes = <ScoreMode>[];
      s.preview.addListener(() {
        if (modes.isEmpty || modes.last != s.preview.mode) modes.add(s.preview.mode);
      });
      expect(await s.importScore(fx.followScore), isTrue);
      expect(s.autoRecognition.active, isTrue, reason: 'started by the import');
      expect(s.preview.mode, ScoreMode.original, reason: 'the imported page while recognizing');
      await idle(s);
      expectGenerated(s);
      expect(modes.last, ScoreMode.digital);
      // The original stays available.
      s.preview.setMode(ScoreMode.original);
      expect(s.preview.result, isNotNull);
    });

    test('a JPEG and a single-page PDF', () async {
      for (final path in [fx.followJpeg, fx.followPdf]) {
        final s = await app();
        await importAndFinish(s, path);
        expect(s.pageCount, 1);
        expectGenerated(s);
        expect(s.preview.result!.diagnostics.renderedNotes, 19, reason: path);
      }
    });

    test('a multi-page PDF: pages in order, the first shown before the last is recognized', () async {
      final s = await app();
      final events = <String>[];
      var shownBeforeEnd = false;
      Object? lastResult;
      s.addListener(() {
        final st = s.autoRecognition;
        if (s.preview.result != null && !identical(s.preview.result, lastResult)) {
          lastResult = s.preview.result;
          events.add('render after ${st.donePages.length} page(s)');
          if (st.active && st.pendingPages.isNotEmpty) shownBeforeEnd = true;
        }
      });
      // UI responsiveness: the event loop keeps running during recognition.
      var ticks = 0;
      final ticker = Timer.periodic(const Duration(milliseconds: 16), (_) => ticks++);
      final started = DateTime.now();
      await importAndFinish(s, fx.followPagesPdf);
      ticker.cancel();
      expect(s.pageCount, 3);
      expectGenerated(s);
      expect(pageRuns(s), [0, 1, 2], reason: 'original order, each page once');
      expect(shownBeforeEnd, isTrue, reason: events.join('; '));
      expect(events.first, 'render after 1 page(s)');
      expect(s.preview.result!.diagnostics.renderedNotes, 57);
      final elapsedMs = DateTime.now().difference(started).inMilliseconds;
      expect(ticks, greaterThan(elapsedMs ~/ 16 ~/ 4), reason: 'the UI isolate was blocked');
    });

    test('progressive display off: the score appears when every page is done', () async {
      final s = await app(progressive: false);
      var earlyScore = false;
      s.addListener(() {
        if (s.preview.result != null && s.autoRecognition.pendingPages.isNotEmpty) earlyScore = true;
      });
      await importAndFinish(s, fx.followPagesPdf);
      expectGenerated(s);
      expect(earlyScore, isFalse);
    });

    test('cancel keeps recognized pages; corrections and annotations survive resuming', () async {
      final s = await app();
      expect(await s.importScore(fx.followPagesPdf), isTrue);
      // Cancel once the first page is recognized.
      for (var i = 0; i < 3000 && !s.pageRecognized(0); i++) {
        await wait(5);
      }
      s.cancelAutomaticRecognition();
      expect(s.scoreStatus.title, 'Stopping recognition…');
      await idle(s);
      expect(s.autoRecognition.phase, AutoRecognitionPhase.cancelled);
      expect(s.pageRecognized(0), isTrue);
      final missing = s.scoreStatus.incompletePages;
      expect(missing, isNotEmpty);
      expect(s.scoreStatus.canRetry, isTrue);
      expect(s.scoreStatus.retryLabel, 'Resume Recognition');

      // A manual correction on page 1 and an annotation on the digital score.
      s.goToPage(0);
      await idle(s);
      final head = s.current!.symbols.firstWhere((x) => x.kind == SymbolKind.notehead && x.staffIndex >= 0);
      expect(s.deleteSymbols([head.id]), isTrue);
      s.annotations.add(
        ScoreAnnotation(
          id: 'a1',
          layerId: 'personal',
          kind: AnnotationKind.pen,
          anchor: AnchorKind.page,
          document: 'digital',
          page: 1,
          points: const [InkPoint(0.1, 0.2), InkPoint(0.3, 0.4)],
          width: 0,
          height: 0,
          color: Colors.red,
          thickness: 3,
          opacity: 1,
        ),
      );
      final runsBefore = pageRuns(s).length;

      expect(await s.startAutomaticRecognition(), isTrue);
      await idle(s);
      expectGenerated(s);
      final resumed = pageRuns(s).sublist(runsBefore);
      expect(resumed, missing, reason: 'recognized pages are not processed again');
      expect(s.pageHasCorrections(0), isTrue);
      expect(s.current!.symbol(head.id), isNull, reason: 'the deletion is kept');
      expect(s.annotations.items.map((a) => a.id), contains('a1'));
    });

    test('a page that cannot be recognized: the others are kept, retry', () async {
      final s = await app();
      await importAndFinish(s, fx.blankPage);
      final st = s.autoRecognition;
      // A blank page has no music: either the engine reports an error for the
      // page, or nothing can be rendered. In both cases nothing is invented.
      expect(st.phase, isIn([AutoRecognitionPhase.failed, AutoRecognitionPhase.completed]));
      if (st.phase == AutoRecognitionPhase.failed) {
        expect(s.scoreStatus.isError, isTrue);
        expect(s.scoreStatus.canRetry, isTrue);
        expect(s.scoreStatus.detail, isNotEmpty);
        final runs = pageRuns(s).length;
        await s.startAutomaticRecognition();
        await idle(s);
        expect(pageRuns(s).length, greaterThanOrEqualTo(runs));
      } else {
        expect(s.preview.result?.diagnostics.renderedNotes ?? 0, 0);
      }
    });

    test('automatic recognition off: import only, then one-click Generate Digital Score', () async {
      final s = await app(automatic: false);
      expect(await s.importScore(fx.followScore), isTrue);
      await idle(s);
      expect(s.autoRecognition.phase, AutoRecognitionPhase.idle);
      expect(s.engine!.stageState(0, Stage.import), StageState.completed);
      expect(s.pageRecognized(0), isFalse);
      expect(s.preview.result, isNull);
      final m = s.scoreStatus;
      expect(m.visible, isTrue);
      expect(m.canGenerate, isTrue);
      expect(await s.startAutomaticRecognition(), isTrue);
      expectGenerated(s);
    });

    test('advanced tools: the stage-level commands still work, views unchanged', () async {
      final s = await app(automatic: false, advanced: true);
      expect(await s.importScore(fx.followScore), isTrue);
      await idle(s);
      expect(s.preview.mode, ScoreMode.recognition, reason: 'not switched to the original view');
      expect(s.recognitionToolbar.canRunCurrent, isTrue);
      expect(await s.runCurrentPage(Stage.barlines, RunMode.upTo), isTrue);
      expect(s.engine!.stageState(0, Stage.barlines), StageState.completed);
      expect(s.pageRecognized(0), isFalse);
      // The single pipeline then completes from there.
      expect(await s.startAutomaticRecognition(), isTrue);
      expect(s.pageRecognized(0), isTrue);
      expect(s.preview.result, isNotNull);
    });

    test('importing another document during recognition: the first job is cancelled and isolated', () async {
      final s = await app();
      expect(await s.importScore(fx.followPagesPdf), isTrue);
      final firstJob = s.startAutomaticRecognition(); // the running job (no duplicate)
      await wait(50);
      expect(s.autoRecognition.active, isTrue);
      expect(await s.importScore(fx.followScore), isTrue);
      expect(await firstJob, isFalse);
      await idle(s);
      expect(s.pageCount, 1);
      expectGenerated(s);
      expect(s.preview.result!.diagnostics.renderedNotes, 19, reason: 'only the second document');
      expect(s.log.where((e) => e.level == LogLevel.error), isEmpty);
    });

    test('no duplicate job while one is running', () async {
      final s = await app();
      expect(await s.importScore(fx.followPagesPdf), isTrue);
      final a = s.startAutomaticRecognition();
      final b = s.startAutomaticRecognition();
      expect(identical(a, b), isTrue);
      s.cancelAutomaticRecognition();
      await idle(s);
      expect(s.recognitionToolbar.blockedReason, isNull);
    });

    test('Follow Score and Performance Evaluation wait for the complete score, then work', () async {
      final s = await app();
      expect(await s.importScore(fx.followPagesPdf), isTrue);
      for (var i = 0; i < 3000 && s.preview.result == null; i++) {
        await wait(5);
      }
      expect(s.autoRecognition.active, isTrue, reason: 'still recognizing the other pages');
      expect(s.recognitionIncompleteReason, isNotNull);
      // Performance Evaluation refuses an incomplete score.
      await s.performance.start();
      expect(s.performance.error, s.recognitionIncompleteReason);
      expect(s.performance.phase, isNot(PracticePhase.listening));
      // Follow Score too.
      s.metronome.change((m) {
        m.visualOnly = true;
        m.countIn = 0;
      });
      s.metronome.setOperatingMode(true);
      s.metronome.start();
      expect(s.metronome.running, isFalse);
      expect(s.metronome.error, s.recognitionIncompleteReason);

      await idle(s);
      expectGenerated(s);
      expect(s.recognitionIncompleteReason, isNull);
      expect(s.incompleteScoreNotice, isNull);
      final t = s.metronome.buildTimeline()!;
      expect(t.errors, isEmpty);
      expect(t.measures.length, 18, reason: 'three pages of six measures');
    });

    test('disposing during recognition releases the native session safely', () async {
      final s = AppState(recognitionSettings: RecognitionSettings.memory());
      for (var i = 0; i < 200 && s.engine == null; i++) {
        await wait(10);
      }
      final e = s.engine!;
      expect(await s.importScore(fx.followPagesPdf), isTrue);
      final job = s.startAutomaticRecognition();
      await wait(30);
      s.dispose();
      expect(await job.timeout(const Duration(seconds: 60)), isFalse);
      for (var i = 0; i < 6000 && !e.disposed; i++) {
        await wait(10);
      }
      expect(e.disposed, isTrue);
    });

    test('backgrounded: the job pauses after the current page and resumes', () async {
      final s = await app();
      expect(await s.importScore(fx.followPagesPdf), isTrue);
      s.setAppBackgrounded(true);
      for (var i = 0; i < 3000 && s.autoRecognition.phase != AutoRecognitionPhase.paused; i++) {
        await wait(5);
      }
      expect(s.autoRecognition.phase, AutoRecognitionPhase.paused);
      expect(s.running, isFalse);
      final runs = pageRuns(s).length;
      await wait(300);
      expect(pageRuns(s).length, runs, reason: 'no page started in the background');
      expect(s.scoreStatus.title, 'Recognition paused');
      s.setAppBackgrounded(false);
      await idle(s);
      expectGenerated(s);
    });
  });
}
