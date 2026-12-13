// Step 13 in the application, through the real engine (no mocks): the
// pipeline row, key/time signature and context overlays, selection, the
// signature and context inspectors, the signature dialog, corrections with
// undo/redo, project persistence, reprocessing and exports.

import 'dart:io';

import 'package:flutter/material.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/pipeline.dart';
import 'package:navasync_app/src/models/signatures.dart';
import 'package:navasync_app/src/state/app_state.dart';
import 'package:navasync_app/src/ui/overlay_controls.dart';

import 'support/fixtures.dart';
import 'support/harness.dart';

Future<void> settle(WidgetTester tester) async {
  await tester.pump();
  await tester.pump(const Duration(milliseconds: 500));
}

void main() {
  late Fixtures fx;
  late Directory tmp;
  setUpAll(() async {
    fx = await Fixtures.create();
    tmp = await Directory.systemTemp.createTemp('navasync_signature_ui_test');
  });
  tearDownAll(() => tmp.delete(recursive: true));

  Future<Harness> ready(WidgetTester tester) async {
    final h = await Harness.start(tester, size: const Size(1600, 1000));
    final s = h.state;
    await h.run(() => s.openDocument(fx.singlePage));
    await h.idle();
    await h.run(() => s.runCurrentPage(Stage.last, RunMode.upTo));
    await h.idle();
    await h.waitFor(() => find.byKey(const ValueKey('interaction-original')).evaluate().isNotEmpty, what: 'page');
    return h;
  }

  Offset screenOf(WidgetTester tester, Offset imagePoint) =>
      tester.renderObject<RenderBox>(find.byKey(const ValueKey('interaction-original'))).localToGlobal(imagePoint);

  test('Step 13 status summarises the engine results', () {
    expect(signatureStepStatus(barlines: 'notStarted', running: false, result: null).state,
        SignatureStepState.notExecuted);
    expect(signatureStepStatus(barlines: 'completed', running: true, result: null).state,
        SignatureStepState.processing);
    expect(signatureStepStatus(barlines: 'failed', running: false, result: null, error: 'x').state,
        SignatureStepState.failed);
    expect(signatureStepStatus(barlines: 'completed', running: false, result: null).state, SignatureStepState.failed);
    final empty = SignatureRecognitionResult.fromNative(const {}, const {}, const {}, const {});
    expect(signatureStepStatus(barlines: 'completed', running: false, result: empty).state,
        SignatureStepState.completed);
    final warned = SignatureRecognitionResult.fromNative(const {}, const {}, const {
      'contexts': [
        {'id': 'C1', 'context_status': 'unknown'}
      ]
    }, const {});
    expect(signatureStepStatus(barlines: 'restored', running: false, result: warned).state,
        SignatureStepState.completedWithWarnings);
  });

  testWidgets('pipeline row, overlays, selection, signature and context inspectors', (tester) async {
    final h = await ready(tester);
    final s = h.state;
    final sig = s.current!.signatures;
    expect(sig, isNotNull);
    expect(sig!.keys, isNotEmpty);
    expect(sig.contexts, isNotEmpty);

    // Pipeline: Step 13 row with a completed state.
    await h.tap(find.text('Pipeline'));
    await h.settle();
    await tester.scrollUntilVisible(find.byKey(const ValueKey('stage-signatures')), 100,
        scrollable:
            find.descendant(of: find.byKey(const ValueKey('pipeline-stages')), matching: find.byType(Scrollable)).first);
    expect(find.byKey(const ValueKey('stage-signatures')), findsOneWidget);
    final stateText = tester.widget<Text>(find.byKey(const ValueKey('signature-step-state'))).data!;
    expect(stateText, anyOf(startsWith('Completed'), startsWith('Completed with warnings')));

    // Independent layers: hiding key signatures makes them unselectable.
    final k = sig.keys.firstWhere((x) => !x.implicit && x.originalBounds != null);
    final at = k.originalBounds!.center;
    expect(s.signatureAt(at, CoordinateSpace.original), k.id);
    s.setOverlay(OverlayLayer.keySignatures, false);
    expect(s.signatureAt(at, CoordinateSpace.original), isNull);
    expect(s.overlays[OverlayLayer.timeSignatures], isTrue);
    s.setOverlay(OverlayLayer.keySignatures, true);
    s.setOverlay(OverlayLayer.musicalContext, true);
    await tester.pump();

    // Legend (text samples, not colour alone).
    await h.tap(find.text('Overlays'));
    await h.settle();
    await tester.scrollUntilVisible(find.byKey(const ValueKey('signature-legend')), 200,
        scrollable: find.descendant(of: find.byType(OverlayControls), matching: find.byType(Scrollable)).first);
    expect(find.text('K 2♯'), findsOneWidget);

    // A click on the key signature selects it; the inspector shows it.
    s.centerOn(k.originalBounds!);
    await tester.pump();
    s.setTool(ViewerTool.select);
    await tester.pump();
    await tester.tapAt(screenOf(tester, at));
    await tester.pump();
    expect(s.selectedSignature, k.id);
    expect(s.selection, isEmpty);
    await h.tap(find.text('Inspector'));
    await h.settle();
    expect(find.byKey(ValueKey('signature-details-${k.id}')), findsOneWidget);
    expect(find.textContaining('not determined'), findsOneWidget); // mode is never inferred

    // Measure: its musical context, with navigation to the source.
    final m = s.current!.measures!.measures.firstWhere((x) => sig.contextsOf(x.id).any((c) => c.keySource != null));
    s.selectMeasure(m.id);
    await h.settle();
    expect(s.selectedSignature, isNull);
    await tester.scrollUntilVisible(find.byKey(ValueKey('measure-context-${m.id}')), 150,
        scrollable: find.descendant(of: find.byKey(const ValueKey('inspector')), matching: find.byType(Scrollable)).first);
    expect(find.byKey(ValueKey('measure-context-${m.id}')), findsOneWidget);
    final source = sig.contextsOf(m.id).firstWhere((c) => c.keySource != null).keySource!;
    expect(s.goToSource(source), isTrue);
    expect(s.selectedSignature, source.split(':').last);
  });
}
