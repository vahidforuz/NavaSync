import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/pipeline.dart';
import 'package:navasync_app/src/models/recognition.dart';
import 'package:navasync_app/src/state/correction.dart';
import 'package:navasync_app/src/ui/overlay_controls.dart';

import 'support/fixtures.dart';
import 'support/harness.dart';

void main() {
  late Fixtures fx;
  setUpAll(() async => fx = await Fixtures.create());

  test('manual symbols carry provenance and no confidence', () {
    final m = RecognizedSymbol.fromJson({
      'id': 'N100001',
      'type': 'notehead',
      'subtype': 'filled',
      'confidence': null,
      'bounds': {'x': 1, 'y': 2, 'width': 3, 'height': 4},
      'center': [2.5, 4],
      'original_bounds': {'x': 1, 'y': 2, 'width': 3, 'height': 4},
      'original_center': [2.5, 4],
      'user_edited': true,
      'origin': 'manual',
      'verified': false,
    });
    expect(m.isManual, isTrue);
    expect(m.hasConfidence, isFalse);
    expect(m.provenance, 'manually added');
    expect(CorrectionStatus.of(m, 0.6), CorrectionStatus.manual);
    // Old files (before provenance existed) read as automatic detections.
    final old = RecognizedSymbol.fromJson({'id': 'N1', 'type': 'notehead', 'confidence': 0.3});
    expect(old.isManual, isFalse);
    expect(old.hasConfidence, isTrue);
    expect(CorrectionStatus.of(old, 0.6), CorrectionStatus.lowConfidence);
  });

  testWidgets('entering and leaving correction mode keeps the results', (tester) async {
    final h = await Harness.start(tester);
    final s = h.state;
    await h.run(() => s.openDocument(fx.singlePage));
    await h.idle();
    await h.run(() => s.runCurrentPage(Stage.rests, RunMode.upTo));
    await h.idle();
    final ids = [for (final x in s.current!.symbols) x.id];
    expect(ids, isNotEmpty);
    expect(find.byKey(const ValueKey('correction-toolbar')), findsNothing);

    await h.tap(find.byKey(const ValueKey('tb-correct')));
    await h.settle();
    expect(s.correcting, isTrue);
    expect(find.byKey(const ValueKey('correction-toolbar')), findsOneWidget);
    // Every tool of the specification is on the toolbar, with a tooltip.
    for (final t in CorrectionTool.values) {
      expect(find.byKey(ValueKey('ct-${t.name}')), findsOneWidget, reason: t.name);
    }
    expect(find.byKey(const ValueKey('ct-undo')), findsOneWidget);
    expect(find.byKey(const ValueKey('ct-redo')), findsOneWidget);
    expect(find.byTooltip(CorrectionTool.select.tooltip), findsOneWidget);
    // Tool keys and feedback.
    await tester.sendKeyEvent(LogicalKeyboardKey.keyH);
    await tester.pump();
    expect(s.correctionTool, CorrectionTool.pan);
    expect(s.panActive, isTrue);
    expect(find.text(CorrectionTool.pan.hint), findsOneWidget);
    await tester.sendKeyEvent(LogicalKeyboardKey.keyV);
    await tester.pump();
    expect(s.correctionTool, CorrectionTool.select);
    expect(s.panActive, isFalse);
    // The pointer shape follows the tool.
    await h.waitFor(() => find.byKey(const ValueKey('interaction-original')).evaluate().isNotEmpty, what: 'page');
    final region = tester.widget<MouseRegion>(find.byKey(const ValueKey('interaction-original')));
    expect(region.cursor, isNot(SystemMouseCursors.grab));
    // Selection works in correction mode.
    s.select(ids.first);
    await tester.pump();
    expect(find.byKey(ValueKey('details-${ids.first}')), findsOneWidget);
    // Escape: first the selection tool, then the selection.
    s.setCorrectionTool(CorrectionTool.pan);
    await tester.sendKeyEvent(LogicalKeyboardKey.escape);
    await tester.pump();
    expect(s.correctionTool, CorrectionTool.select);
    await tester.sendKeyEvent(LogicalKeyboardKey.escape);
    await tester.pump();
    expect(s.selection, isEmpty);

    // Leave (toolbar button) and re-enter (Ctrl+E): results unchanged.
    await h.tap(find.byKey(const ValueKey('ct-exit')));
    await h.settle();
    expect(s.correcting, isFalse);
    await tester.sendKeyDownEvent(LogicalKeyboardKey.controlLeft);
    await tester.sendKeyEvent(LogicalKeyboardKey.keyE);
    await tester.sendKeyUpEvent(LogicalKeyboardKey.controlLeft);
    await tester.pump();
    expect(s.correcting, isTrue);
    expect([for (final x in s.current!.symbols) x.id], ids);
    // Tool keys do not reach the workspace while a text field has focus.
    await tester.tap(find.byKey(const ValueKey('tb-page-field')));
    await tester.pump();
    await tester.sendKeyEvent(LogicalKeyboardKey.keyH);
    await tester.pump();
    expect(s.correctionTool, CorrectionTool.select);
  });

  testWidgets('correction-status colouring, legend and visibility', (tester) async {
    final h = await Harness.start(tester);
    final s = h.state;
    await h.run(() => s.openDocument(fx.singlePage));
    await h.idle();
    await h.run(() => s.runCurrentPage(Stage.rests, RunMode.upTo));
    await h.idle();
    await h.tap(find.text('Overlays'));
    await h.settle();
    // The overlay panel scrolls (Step 13 added layers and a legend).
    await tester.scrollUntilVisible(find.text('By correction status'), 120,
        scrollable: find.descendant(of: find.byType(OverlayControls), matching: find.byType(Scrollable)).first);
    await h.settle();
    await h.tap(find.text('By correction status'));
    await h.settle();
    expect(s.colorMode, OverlayColorMode.correctionStatus);
    for (final c in CorrectionStatus.values) {
      expect(find.text(c.label), findsOneWidget);
    }
    // All automatic detections: hiding both automatic layers hides everything.
    final total = s.visibleSymbols.length;
    expect(total, s.current!.symbols.length);
    final low = s.current!.symbols.where((x) => x.confidence < s.lowConfidenceThreshold).length;
    await tester.ensureVisible(find.byKey(const ValueKey('status-toggle-automatic')));
    await h.tap(find.byKey(const ValueKey('status-toggle-automatic')));
    await h.settle();
    expect(s.visibleSymbols.length, low);
    s.setStatusLayer(CorrectionStatus.lowConfidence, false);
    await tester.pump();
    expect(s.visibleSymbols, isEmpty);
    // Saved with the workspace.
    final w = s.workspaceToJson();
    expect(w['color_mode'], 'correctionStatus');
    expect((w['status_layers'] as Map)['automatic'], isFalse);
    s.setStatusLayer(CorrectionStatus.automatic, true);
    s.setStatusLayer(CorrectionStatus.lowConfidence, true);
    s.applyWorkspace(w);
    expect(s.statusLayers[CorrectionStatus.automatic], isFalse);
  });
}
