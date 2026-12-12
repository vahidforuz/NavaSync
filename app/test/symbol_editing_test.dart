// Modification, deletion and property editing of recognised symbols
// (correction mode): context menu, inspector editor, dragging, keyboard.

import 'package:flutter/gestures.dart';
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

  Offset screenOf(WidgetTester tester, Offset imagePoint) =>
      tester.renderObject<RenderBox>(find.byKey(const ValueKey('interaction-original'))).localToGlobal(imagePoint);

  RecognizedSymbol head(AppState s, {String subtype = 'filled'}) =>
      s.current!.symbols.firstWhere((x) => x.kind == SymbolKind.notehead && x.subtype == subtype && !x.isManual);

  /// Taps an inspector button (scrolled into view first).
  Future<void> press(Harness h, WidgetTester tester, String key) async {
    await tester.ensureVisible(find.byKey(ValueKey(key)));
    await tester.pump();
    await h.tap(find.byKey(ValueKey(key)));
  }

  Future<void> rightClick(WidgetTester tester, Offset at) async {
    await tester.tapAt(at, buttons: kSecondaryButton);
    await tester.pumpAndSettle();
  }

  Future<void> menu(WidgetTester tester, String key) async {
    await tester.tap(find.byKey(ValueKey(key)));
    await tester.pumpAndSettle();
  }

  testWidgets('context menu: classification, staff, verification, delete', (tester) async {
    final h = await ready(tester);
    final s = h.state;
    final n = head(s);
    s.centerOn(n.originalBounds.inflate(60));
    await tester.pump();
    final at = screenOf(tester, n.originalCenter);
    await rightClick(tester, at);
    expect(s.selection, {n.id});
    for (final k in ['edit', 'class', 'move', 'resize', 'staff', 'link', 'unlink', 'verify', 'reset', 'delete']) {
      expect(find.byKey(ValueKey('ctx-$k')), findsOneWidget, reason: k);
    }
    await menu(tester, 'ctx-class');
    await menu(tester, 'ctx-class-half');
    var x = s.current!.symbol(n.id)!;
    expect(x.subtype, 'half');
    expect(x.userEdited, isTrue);
    expect(CorrectionStatus.of(x, s.lowConfidenceThreshold), CorrectionStatus.modified);
    expect(s.corrections.modified, 1);

    await rightClick(tester, at);
    await menu(tester, 'ctx-staff');
    await menu(tester, 'ctx-staff-none');
    expect(s.current!.symbol(n.id)!.staffIndex, -1);
    expect(s.corrections.issuesOf(n.id).map((i) => i.code), contains('symbol_without_staff'));

    await rightClick(tester, at);
    await menu(tester, 'ctx-verify');
    expect(s.current!.symbol(n.id)!.verified, isTrue);

    // Reset to automatic restores the recognised version.
    await rightClick(tester, at);
    await menu(tester, 'ctx-reset');
    x = s.current!.symbol(n.id)!;
    expect((x.subtype, x.staffIndex, x.verified, x.userEdited), (n.subtype, n.staffIndex, false, false));

    // Deleting a stem leaves no dangling relationships; undo brings it back.
    final stem = s.current!.symbols.firstWhere((y) => y.kind == SymbolKind.stem && s.current!.relationshipsOf(y.id).isNotEmpty);
    final rels = s.current!.relationshipsOf(stem.id).length;
    s.centerOn(stem.originalBounds.inflate(60));
    await tester.pump();
    await rightClick(tester, screenOf(tester, stem.originalCenter));
    expect(s.selection, {stem.id});
    await menu(tester, 'ctx-delete');
    expect(s.current!.symbol(stem.id), isNull);
    expect(s.current!.relationships.where((r) => r.from == stem.id || r.to == stem.id), isEmpty);
    expect(s.corrections.issues.where((i) => i.code == 'dangling_relationship'), isEmpty);
    expect(s.corrections.deletedAutomatic, 1);
    expect(s.selection, isEmpty);
    s.undoCorrection();
    expect(s.current!.symbol(stem.id), isNotNull);
    expect(s.current!.relationshipsOf(stem.id), hasLength(rels));
  });

  testWidgets('inspector editor: apply, cancel, verify, reset, delete', (tester) async {
    final h = await ready(tester);
    final s = h.state;
    final n = head(s);
    s.select(n.id);
    await tester.pump();
    expect(find.byKey(const ValueKey('symbol-editor')), findsOneWidget);
    expect(tester.widget<FilledButton>(find.byKey(const ValueKey('edit-apply'))).onPressed, isNull);
    // Change the class and move the box 5 px right, then cancel.
    await tester.enterText(find.byKey(const ValueKey('edit-x')), '${n.bounds.left.round() + 5}');
    await tester.pump();
    await press(h, tester, 'edit-cancel');
    expect(tester.widget<TextField>(find.byKey(const ValueKey('edit-x'))).controller!.text, '${n.bounds.left.round()}');
    // Delete inside a text field edits the text, not the symbol.
    await tester.ensureVisible(find.byKey(const ValueKey('edit-x')));
    await tester.pump();
    await tester.tap(find.byKey(const ValueKey('edit-x')));
    await tester.pump();
    await tester.sendKeyEvent(LogicalKeyboardKey.delete);
    await tester.sendKeyEvent(LogicalKeyboardKey.backspace);
    await tester.pump();
    expect(s.current!.symbol(n.id), isNotNull);
    // Apply.
    await tester.enterText(find.byKey(const ValueKey('edit-x')), '${n.bounds.left.round() + 5}');
    await tester.pump();
    await tester.ensureVisible(find.byKey(const ValueKey('edit-subtype')));
    await tester.pump();
    await tester.tap(find.byKey(const ValueKey('edit-subtype')));
    await tester.pumpAndSettle();
    await tester.tap(find.text('whole').last);
    await tester.pumpAndSettle();
    await press(h, tester, 'edit-apply');
    final x = s.current!.symbol(n.id)!;
    expect(x.id, n.id);
    expect(x.subtype, 'whole');
    expect(x.bounds.left, closeTo(n.bounds.left + 5, 0.5));
    expect(x.bounds.size, n.bounds.size);
    expect(s.corrections.undoLabel, 'Edit ${n.id}');
    // Mark verified, then reset to automatic.
    await press(h, tester, 'edit-verify');
    expect(s.current!.symbol(n.id)!.verified, isTrue);
    await press(h, tester, 'edit-reset');
    expect(s.current!.symbol(n.id)!.bounds, n.bounds);
    expect(s.current!.symbol(n.id)!.subtype, n.subtype);
    // Delete from the inspector.
    await press(h, tester, 'edit-delete');
    expect(s.current!.symbol(n.id), isNull);
    s.undoCorrection();
    expect(s.current!.symbol(n.id), isNotNull);
  });

  testWidgets('drag to move and resize; move tool; nudge; delete tool and key', (tester) async {
    final h = await ready(tester);
    final s = h.state;
    final n = head(s);
    s.centerOn(n.originalBounds.inflate(80));
    s.zoomBy(2 / s.zoom);
    s.centerOn(n.originalBounds);
    await tester.pump();
    // Select, then drag inside it: moves by the dragged distance.
    await tester.tapAt(screenOf(tester, n.originalCenter));
    await tester.pump();
    expect(s.selection, {n.id});
    await tester.dragFrom(screenOf(tester, n.originalCenter), Offset(12 * s.zoom, 0));
    await tester.pump();
    var x = s.current!.symbol(n.id)!;
    expect(x.originalCenter.dx, closeTo(n.originalCenter.dx + 12, 1.5));
    expect(x.originalCenter.dy, closeTo(n.originalCenter.dy, 1.5));
    expect(x.bounds.size, n.bounds.size);
    // Resize with the right edge handle.
    final r = x.originalBounds;
    await tester.dragFrom(screenOf(tester, r.centerRight), Offset(6 * s.zoom, 0));
    await tester.pump();
    x = s.current!.symbol(n.id)!;
    expect(x.bounds.width, closeTo(n.bounds.width + 6, 1));
    // Arrow keys nudge (processed pixels).
    final before = x.bounds.topLeft;
    await tester.sendKeyEvent(LogicalKeyboardKey.arrowDown);
    await tester.sendKeyDownEvent(LogicalKeyboardKey.shiftLeft);
    await tester.sendKeyEvent(LogicalKeyboardKey.arrowLeft);
    await tester.sendKeyUpEvent(LogicalKeyboardKey.shiftLeft);
    await tester.pump();
    expect(s.current!.symbol(n.id)!.bounds.topLeft, before + const Offset(-10, 1));
    // Undo everything step by step.
    for (var i = 0; i < 4; i++) {
      s.undoCorrection();
    }
    expect(s.current!.symbol(n.id)!.bounds, n.bounds);
    expect(s.corrections.canUndo, isFalse);

    // Move tool: drag an unselected symbol.
    s.clearSelection();
    s.setCorrectionTool(CorrectionTool.move);
    await tester.pump();
    await tester.dragFrom(screenOf(tester, n.originalCenter), Offset(0, 8 * s.zoom));
    await tester.pump();
    expect(s.current!.symbol(n.id)!.originalCenter.dy, closeTo(n.originalCenter.dy + 8, 1.5));
    s.undoCorrection();

    // Delete tool: click.
    s.setCorrectionTool(CorrectionTool.delete);
    await tester.pump();
    await tester.tapAt(screenOf(tester, n.originalCenter));
    await tester.pump();
    expect(s.current!.symbol(n.id), isNull);
    s.undoCorrection();

    // Rectangle selection, then the Delete key removes all of them in one
    // undoable step; unrelated symbols stay.
    s.setCorrectionTool(CorrectionTool.select);
    s.fitPage();
    await tester.pump();
    final total = s.current!.symbols.length;
    final g = s.current!.geometry!;
    final staff = g.staves.first.bounds;
    final area = Rect.fromLTWH(staff.left + staff.width * 0.4, staff.top - 20, staff.width * 0.2, staff.height + 40);
    final oa = Rect.fromCenter(center: g.toSpace(area.center, CoordinateSpace.original), width: area.width, height: area.height);
    await tester.dragFrom(screenOf(tester, oa.topLeft), screenOf(tester, oa.bottomRight) - screenOf(tester, oa.topLeft));
    await tester.pump();
    final chosen = s.selection.length;
    expect(chosen, greaterThan(3));
    expect(find.byKey(const ValueKey('selection-actions')), findsOneWidget);
    await tester.sendKeyEvent(LogicalKeyboardKey.delete);
    await tester.pump();
    expect(s.current!.symbols.length, total - chosen);
    expect(s.corrections.undoLabel, 'Delete $chosen symbols');
    s.undoCorrection();
    expect(s.current!.symbols.length, total);
    // Ctrl+A selects every visible symbol.
    await tester.sendKeyDownEvent(LogicalKeyboardKey.controlLeft);
    await tester.sendKeyEvent(LogicalKeyboardKey.keyA);
    await tester.sendKeyUpEvent(LogicalKeyboardKey.controlLeft);
    await tester.pump();
    expect(s.selection.length, s.visibleSymbols.length);
  });
}
