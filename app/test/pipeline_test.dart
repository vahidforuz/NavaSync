import 'package:flutter/material.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/pipeline.dart';
import 'package:navasync_app/src/ui/parameters_dialog.dart';

import 'support/fixtures.dart';
import 'support/harness.dart';

void main() {
  late Fixtures fx;
  setUpAll(() async => fx = await Fixtures.create());

  Future<Harness> opened(WidgetTester tester) async {
    final h = await Harness.start(tester);
    await h.run(() => h.state.openDocument(fx.singlePage));
    await h.idle();
    await h.waitFor(() => h.state.thumbnails.isNotEmpty, what: 'thumbnail');
    await tester.tap(find.text('Pipeline'));
    await h.settle();
    return h;
  }

  testWidgets('runs all ten stages through the GUI with engine timings and every view', (tester) async {
    final h = await opened(tester);
    await h.tap(find.byKey(const ValueKey('pl-run-page')));
    expect(h.state.running, isTrue);
    await h.idle();
    final e = h.state.engine!;
    final pr = h.state.current!;
    for (final st in Stage.values) {
      expect(e.stageState(0, st), StageState.completed, reason: st.label);
      expect(pr.state(st), StageState.completed);
      expect(pr.stages[st]!.elapsedMs, greaterThan(0), reason: '${st.label} time');
    }
    expect(find.textContaining('Completed ·'), findsWidgets);
    expect(pr.symbols, isNotEmpty);
    expect(h.state.lastRunSummary, contains('completed'));
    expect(h.state.runStagesDone, 0); // reset after the run
    // Every intermediate view renders from the engine.
    for (final v in ScoreView.values) {
      h.state.setPrimaryView(v);
      await tester.pump();
      await h.waitFor(() => h.state.imageSlot(0, v)?.image != null || h.state.imageSlot(0, v)?.error != null,
          what: v.label);
      expect(h.state.imageSlot(0, v)!.error, isNull, reason: v.label);
    }
  });

  testWidgets('single stage, re-run, dependencies, invalidation and reset', (tester) async {
    final h = await opened(tester);
    final e = h.state.engine!;
    // Run up to staff detection via the stage selection + "Run up to".
    await h.tap(find.byKey(const ValueKey('stage-staff_detection')));
    await h.tap(find.byKey(const ValueKey('pl-run-up-to')));
    await h.idle();
    expect(e.stageState(0, Stage.staffDetection), StageState.completed);
    expect(e.stageState(0, Stage.staffRemoval), StageState.notStarted);
    // "Run only" needs its prerequisite: disabled for stems.
    await h.tap(find.byKey(const ValueKey('stage-stems')));
    final single = tester.widget<TextButton>(find.descendant(
        of: find.byKey(const ValueKey('pl-run-single')), matching: find.byType(TextButton)));
    expect(single.onPressed, isNull);
    // Staff removal only.
    await h.tap(find.byKey(const ValueKey('stage-staff_removal')));
    await h.tap(find.byKey(const ValueKey('pl-run-single')));
    await h.idle();
    expect(e.stageState(0, Stage.staffRemoval), StageState.completed);
    // Run everything, then re-run deskew: later stages are discarded.
    await h.run(() => h.state.runCurrentPage(Stage.rests, RunMode.upTo));
    await h.tap(find.byKey(const ValueKey('stage-deskew')));
    await h.tap(find.byKey(const ValueKey('pl-rerun')));
    await h.idle();
    expect(e.stageState(0, Stage.deskew), StageState.completed);
    expect(e.stageState(0, Stage.staffDetection), StageState.stale);
    expect(h.state.current!.symbols, isEmpty);
    expect(find.textContaining('Outdated'), findsWidgets);
    // A parameter change marks its stage and later stages outdated.
    await h.run(() => h.state.runCurrentPage(Stage.rests, RunMode.upTo));
    expect(h.state.setParameter('clef.min_confidence', '0.5'), isNull);
    await tester.pump();
    expect(e.stageState(0, Stage.rests), StageState.stale);
    expect(e.stageState(0, Stage.clefs), StageState.stale);
    expect(e.stageState(0, Stage.beamsFlags), StageState.completed);
    expect(h.state.setParameter('clef.min_confidence', 'x'), isNotNull);
    // Reset all results of the page.
    h.state.resetResults(page: 0, from: Stage.import);
    await tester.pump();
    expect(e.stageState(0, Stage.import), StageState.notStarted);
  });

  testWidgets('cancel stops the run safely', (tester) async {
    final h = await opened(tester);
    h.state.resetResults(page: 0, from: Stage.preprocessing);
    final run = tester.runAsync(() => h.state.runCurrentPage(Stage.rests, RunMode.upTo));
    await tester.pump();
    expect(h.state.running, isTrue);
    await h.tap(find.byKey(const ValueKey('pl-cancel')));
    expect(h.state.cancelRequested, isTrue);
    await run;
    await h.idle();
    final states = [for (final st in Stage.values) h.state.engine!.stageState(0, st)];
    // Either it stopped between stages, or it was already in the last stage.
    expect(states.contains(StageState.cancelled) || states.every((s) => s == StageState.completed), isTrue);
    expect(h.state.lastRunSummary, contains('cancelled'));
    expect(h.state.log.any((l) => l.message.contains('Cancellation requested')), isTrue);
  });

  testWidgets('parameters dialog edits engine parameters', (tester) async {
    final h = await opened(tester);
    showParametersDialog(tester.element(find.byType(Scaffold)));
    await h.settle();
    expect(find.text('Recognition parameters'), findsOneWidget);
    await tester.tap(find.text('Deskew').last);
    await h.settle();
    final row = find.byKey(const ValueKey('param-deskew.max_skew_deg'));
    expect(row, findsOneWidget);
    await tester.enterText(find.descendant(of: row, matching: find.byType(TextField)), '200');
    await tester.testTextInput.receiveAction(TextInputAction.done);
    await tester.pump();
    expect(find.textContaining('must be in'), findsOneWidget); // engine validation message
    await tester.enterText(find.descendant(of: row, matching: find.byType(TextField)), '5');
    await tester.testTextInput.receiveAction(TextInputAction.done);
    await tester.pump();
    expect(h.state.parameters.firstWhere((p) => p.name == 'deskew.max_skew_deg').value, '5');
    expect(h.state.nonDefaultParameters, containsPair('deskew.max_skew_deg', '5'));
    await tester.tap(find.text('Reset all to defaults'));
    await tester.pump();
    expect(h.state.nonDefaultParameters, isEmpty);
  });
}
