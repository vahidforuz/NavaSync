import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/pipeline.dart';
import 'package:navasync_app/src/models/recognition.dart';
import 'package:navasync_app/src/state/app_state.dart';
import 'package:navasync_app/src/state/correction.dart';

import 'support/fixtures.dart';
import 'support/harness.dart';

void main() {
  late Fixtures fx;
  setUpAll(() async => fx = await Fixtures.create());

  /// Opens the sample scan (rotated by 1.2°, so original-page clicks go
  /// through the deskew transform), recognises it and enters correction mode.
  Future<Harness> ready(WidgetTester tester) async {
    final h = await Harness.start(tester, size: const Size(1600, 1000));
    final s = h.state;
    await h.run(() => s.openDocument(fx.singlePage));
    await h.idle();
    await h.run(() => s.runCurrentPage(Stage.rests, RunMode.upTo));
    await h.idle();
    await h.waitFor(() => find.byKey(const ValueKey('interaction-original')).evaluate().isNotEmpty, what: 'page');
    s.setMode(InteractionMode.correction);
    await tester.pump();
    return h;
  }

  /// Screen position of a point of the displayed original page.
  Offset screenOf(WidgetTester tester, Offset imagePoint) {
    final layer = tester.renderObject<RenderBox>(find.byKey(const ValueKey('interaction-original')));
    return layer.localToGlobal(imagePoint);
  }

  /// Removes a filled notehead through the engine, as if the recogniser had
  /// missed it; returns where it was (original page).
  Future<RecognizedSymbol> missOne(Harness h) async {
    final s = h.state;
    final head = s.current!.symbols.firstWhere((x) => x.kind == SymbolKind.notehead && x.subtype == 'filled');
    expect(s.applyCorrection('Simulate a missed head', [
      {'op': 'delete', 'id': head.id}
    ]), isNotNull);
    expect(s.current!.symbol(head.id), isNull);
    return head;
  }

  testWidgets('single click detects a missed notehead at several zoom levels', (tester) async {
    final h = await ready(tester);
    final s = h.state;
    final missed = await missOne(h);
    await tester.sendKeyEvent(LogicalKeyboardKey.keyN);
    await tester.pump();
    expect(s.correctionTool, CorrectionTool.addNotehead);

    for (final zoom in [1.0, 2.5]) {
      s.centerOn(missed.originalBounds.inflate(200));
      s.zoomBy(zoom / s.zoom);
      s.centerOn(missed.originalBounds);
      await tester.pump();
      await tester.tapAt(screenOf(tester, missed.originalCenter));
      await h.waitFor(() => s.draft != null && !s.correctionBusy, what: 'proposal');
      final d = s.draft!;
      expect(d.method, 'detector', reason: d.message);
      expect(d.duplicates, isEmpty);
      // The proposal sits on the missed head (processed coordinates).
      expect((d.bounds.center - missed.center).distance, lessThan(4), reason: 'zoom $zoom');
      expect(d.subtype, 'filled');
      expect(d.staffIndex, missed.staffIndex);
      expect(find.byKey(const ValueKey('draft-panel')), findsOneWidget);
      if (zoom == 1.0) {
        await h.tap(find.byKey(const ValueKey('draft-cancel')));
        expect(s.draft, isNull);
      }
    }
    // Confirm with Enter: the engine model has a manual notehead there.
    await tester.sendKeyEvent(LogicalKeyboardKey.enter);
    await tester.pump();
    expect(s.draft, isNull);
    final added = s.current!.symbols.where((x) => x.isManual).toList();
    expect(added, hasLength(1));
    final n = added.single;
    expect(n.id, startsWith('N1000'));
    expect(n.kind, SymbolKind.notehead);
    expect(n.hasConfidence, isFalse);
    expect(n.staffIndex, missed.staffIndex);
    expect((n.originalCenter - missed.originalCenter).distance, lessThan(4));
    expect(s.selection, {n.id});
    expect(find.text('none (manual symbol)'), findsOneWidget);
    expect(find.text('manually added'), findsOneWidget);
    expect(s.corrections.manual, 1);
    expect(s.corrections.undoLabel, 'Add notehead');
    // Undo / redo with the keyboard.
    await tester.sendKeyDownEvent(LogicalKeyboardKey.controlLeft);
    await tester.sendKeyEvent(LogicalKeyboardKey.keyZ);
    await tester.sendKeyUpEvent(LogicalKeyboardKey.controlLeft);
    await tester.pump();
    expect(s.current!.symbol(n.id), isNull);
    await tester.sendKeyDownEvent(LogicalKeyboardKey.controlLeft);
    await tester.sendKeyEvent(LogicalKeyboardKey.keyY);
    await tester.sendKeyUpEvent(LogicalKeyboardKey.controlLeft);
    await tester.pump();
    expect(s.current!.symbol(n.id), isNotNull);
  });

  testWidgets('a box drawn by hand, staff override and forced addition', (tester) async {
    final h = await ready(tester);
    final s = h.state;
    final missed = await missOne(h);
    s.setCorrectionTool(CorrectionTool.addNotehead);
    s.centerOn(missed.originalBounds);
    await tester.pump();
    // Method B: drag a rectangle around the head.
    final r = missed.originalBounds.inflate(2);
    await tester.dragFrom(screenOf(tester, r.topLeft), screenOf(tester, r.bottomRight) - screenOf(tester, r.topLeft));
    await h.waitFor(() => s.draft != null && !s.correctionBusy, what: 'draft');
    final d = s.draft!;
    expect(d.method, 'manual');
    expect(d.staffIndex, missed.staffIndex);
    expect(d.subtype, 'filled'); // estimated from the ink
    expect((d.bounds.center - missed.center).distance, lessThan(4));
    // Resize with the bottom-right handle (on screen).
    final br = d.boundsIn(CoordinateSpace.original, s.current!.geometry).bottomRight;
    await tester.dragFrom(screenOf(tester, br), Offset(10 * s.zoom, 6 * s.zoom));
    await h.waitFor(() => !s.correctionBusy, what: 'refresh');
    expect(s.draft!.bounds.width, closeTo(r.width + 10, 2));
    // Classification and staff are the user's choice.
    s.updateDraft((x) {
      x.subtype = 'half';
      x.staffIndex = null;
    });
    await tester.pump();
    final id = s.confirmDraft();
    expect(id, isNotNull);
    final n = s.current!.symbol(id!)!;
    expect(n.subtype, 'half');
    expect(n.staffIndex, -1);

    // Method C: empty paper (no ink, no detection) can still be added.
    final geometry = s.current!.geometry!;
    final staff = geometry.staves.first.bounds;
    final empty = geometry.toSpace(Offset(staff.right - 4, staff.top - 60), CoordinateSpace.original);
    s.centerOn(Rect.fromCenter(center: empty, width: 50, height: 50));
    await tester.pump();
    await tester.tapAt(screenOf(tester, empty));
    await h.waitFor(() => s.draft != null && !s.correctionBusy, what: 'proposal');
    expect(s.draft!.method, anyOf('none', 'ink'));
    expect(s.confirmDraft(), isNotNull);
    expect(s.current!.symbols.where((x) => x.isManual), hasLength(2));
  });

  testWidgets('duplicates are reported and need an explicit override', (tester) async {
    final h = await ready(tester);
    final s = h.state;
    s.setCorrectionTool(CorrectionTool.addNotehead);
    final existing = s.current!.symbols.firstWhere((x) => x.kind == SymbolKind.notehead);
    s.centerOn(existing.originalBounds);
    await tester.pump();
    await tester.tapAt(screenOf(tester, existing.originalCenter));
    await h.waitFor(() => s.draft != null && !s.correctionBusy, what: 'proposal');
    expect(s.draft!.duplicates, contains(existing.id));
    expect(find.byKey(const ValueKey('draft-duplicate')), findsOneWidget);
    expect(tester.widget<FilledButton>(find.byKey(const ValueKey('draft-confirm'))).onPressed, isNull);
    // Select the existing symbol instead.
    await h.tap(find.byKey(const ValueKey('draft-use-existing')));
    expect(s.draft, isNull);
    expect(s.selection, {existing.id});
    // Or override explicitly (e.g. a unison).
    await tester.tapAt(screenOf(tester, existing.originalCenter));
    await h.waitFor(() => s.draft != null && !s.correctionBusy, what: 'proposal');
    await h.tap(find.byKey(const ValueKey('draft-allow-duplicate')));
    await h.tap(find.byKey(const ValueKey('draft-confirm')));
    expect(s.draft, isNull);
    expect(s.current!.symbols.where((x) => x.isManual), hasLength(1));
    // Escape cancels a draft.
    await tester.tapAt(screenOf(tester, existing.originalCenter));
    await h.waitFor(() => s.draft != null && !s.correctionBusy, what: 'proposal');
    await tester.sendKeyEvent(LogicalKeyboardKey.escape);
    await tester.pump();
    expect(s.draft, isNull);
  });
}
