import 'package:flutter/gestures.dart';
import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/pipeline.dart';
import 'package:navasync_app/src/models/recognition.dart';
import 'package:navasync_app/src/state/app_state.dart';

import 'support/fixtures.dart';
import 'support/harness.dart';

void main() {
  late Fixtures fx;
  setUpAll(() async => fx = await Fixtures.create());

  Future<Harness> recognised(WidgetTester tester) async {
    final h = await Harness.start(tester, size: const Size(1700, 1050));
    await h.run(() => h.state.openDocument(fx.singlePage));
    await h.idle();
    await h.run(() => h.state.runCurrentPage(Stage.rests, RunMode.upTo));
    await h.idle();
    h.state.setPrimaryView(ScoreView.deskewed);
    await h.waitFor(() => find.byKey(const ValueKey('interaction-deskewed')).evaluate().isNotEmpty, what: 'view');
    h.state.zoomBy(1.6); // make symbols comfortably large on screen
    await tester.pump();
    return h;
  }

  /// Screen position of an image point of the primary pane.
  Offset screen(WidgetTester tester, Offset imagePoint) =>
      tester.renderObject<RenderBox>(find.byKey(const ValueKey('interaction-deskewed'))).localToGlobal(imagePoint);

  /// A notehead with a stem whose stem carries a beam or a flag.
  (RecognizedSymbol, Set<String>) noteWithChain(PageRecognition pr) {
    for (final n in pr.symbols.where((s) => s.kind == SymbolKind.notehead)) {
      final assoc = pr.associated(n.id);
      final kinds = assoc.map((id) => pr.symbol(id)!.kind).toSet();
      if (kinds.contains(SymbolKind.stem) && (kinds.contains(SymbolKind.beam) || kinds.contains(SymbolKind.flag))) {
        return (n, assoc);
      }
    }
    throw StateError('no notehead with stem and beam/flag');
  }

  testWidgets('click selects a notehead; inspector shows engine data and associated stem/beam/flag', (tester) async {
    final h = await recognised(tester);
    final s = h.state;
    final pr = s.current!;
    final (note, chain) = noteWithChain(pr);
    s.centerOn(note.bounds);
    await tester.pump();
    // Hover highlights.
    final mouse = await tester.createGesture(kind: PointerDeviceKind.mouse);
    await mouse.addPointer(location: Offset.zero);
    addTearDown(mouse.removePointer);
    await mouse.moveTo(screen(tester, note.center));
    await tester.pump();
    expect(s.hovered, note.id);
    // Click selects.
    await tester.tapAt(screen(tester, note.center));
    await tester.pump();
    expect(s.selection, {note.id});
    expect(s.associatedWithSelection, chain);
    final details = find.byKey(ValueKey('details-${note.id}'));
    expect(details, findsOneWidget);
    for (final label in ['Identifier', 'Type', 'Confidence', 'Page', 'Staff', 'Bounds (deskewed)', 'Centre (deskewed)',
        'Bounds (original)', 'Alternative classifications', 'Associated symbols', 'Recognition warnings']) {
      expect(find.descendant(of: details, matching: find.text(label)), findsOneWidget, reason: label);
    }
    expect(find.descendant(of: details, matching: find.text(note.confidence.toStringAsFixed(3))), findsOneWidget);
    for (final id in chain) {
      expect(find.byKey(ValueKey('assoc-$id')), findsOneWidget);
    }
    // Following an association selects that symbol.
    final stemId = chain.firstWhere((id) => pr.symbol(id)!.kind == SymbolKind.stem);
    await tester.ensureVisible(find.byKey(ValueKey('assoc-$stemId')));
    await tester.pump();
    await tester.tap(find.byKey(ValueKey('assoc-$stemId')));
    await tester.pump();
    expect(s.selection, {stemId});
    expect(s.associatedWithSelection, contains(note.id));
    // Click on empty paper clears.
    s.centerOn(note.bounds);
    await tester.pump();
    // An on-screen point near the note with no symbol under it.
    final empty = [
      for (var dy = -120.0; dy <= 120; dy += 15)
        for (var dx = -120.0; dx <= 120; dx += 15) note.center + Offset(dx, dy),
    ].firstWhere((p) => s.symbolAt(p, CoordinateSpace.processed, tolerance: 8) == null);
    await tester.tapAt(screen(tester, empty));
    await tester.pump();
    expect(s.selection, isEmpty);
  });

  testWidgets('multiple, rectangle and all selection; filters; low-confidence navigation', (tester) async {
    final h = await recognised(tester);
    final s = h.state;
    final pr = s.current!;
    final heads = pr.symbols.where((x) => x.kind == SymbolKind.notehead).toList();
    final a = heads[0], b = heads[1];
    s.centerOn(a.bounds.expandToInclude(b.bounds));
    await tester.pump();
    await tester.tapAt(screen(tester, a.center));
    await tester.pump();
    await tester.sendKeyDownEvent(LogicalKeyboardKey.controlLeft);
    await tester.tapAt(screen(tester, b.center));
    await tester.sendKeyUpEvent(LogicalKeyboardKey.controlLeft);
    await tester.pump();
    expect(s.selection, {a.id, b.id});
    expect(find.text('2 symbols selected'), findsOneWidget);

    // Rectangle selection around the first staff's first symbols.
    await tester.tap(find.byIcon(Icons.highlight_alt));
    await tester.pump();
    expect(s.tool, ViewerTool.select);
    final r = a.bounds.inflate(30);
    final g = await tester.startGesture(screen(tester, r.topLeft));
    await g.moveTo(screen(tester, r.center));
    await g.moveTo(screen(tester, r.bottomRight));
    await g.up();
    await tester.pump();
    final expected = s.symbolsIn(r, CoordinateSpace.processed).toSet();
    expect(s.selection, expected);
    expect(s.selection, contains(a.id));

    // Select all / clear.
    await tester.tap(find.byKey(const ValueKey('insp-select-all')));
    await tester.pump();
    expect(s.selection.length, s.visibleSymbols.length);
    await tester.tap(find.byKey(const ValueKey('insp-clear')));
    await tester.pump();
    expect(s.selection, isEmpty);

    // Type filter hides and deselects.
    await tester.tap(find.byKey(const ValueKey('filter-notehead')));
    await tester.pump();
    expect(s.visibleSymbols.any((x) => x.kind == SymbolKind.notehead), isFalse);
    await tester.tap(find.byKey(const ValueKey('filter-notehead')));
    await tester.pump();
    // Confidence filter.
    s.setMinConfidence(0.95);
    expect(s.visibleSymbols.every((x) => x.confidence >= 0.95), isTrue);
    s.setMinConfidence(0);
    // Low-confidence navigation visits the low-confidence symbols in order.
    s.setLowConfidenceThreshold(0.95);
    final low = s.lowConfidenceSymbols;
    expect(low, isNotEmpty);
    await tester.tap(find.byKey(const ValueKey('insp-next-low')));
    await tester.pump();
    expect(s.selection, {low.first.id});
    if (low.length > 1) {
      await tester.tap(find.byKey(const ValueKey('insp-next-low')));
      await tester.pump();
      expect(s.selection, {low[1].id});
      await tester.tap(find.byKey(const ValueKey('insp-prev-low')));
      await tester.pump();
      expect(s.selection, {low.first.id});
    }
    // Navigation centres the symbol in the viewport.
    final c = screen(tester, low.first.boundsIn(CoordinateSpace.processed).center);
    final viewer = tester.getRect(find.byType(InteractiveViewer).first);
    expect((c - viewer.center).distance, lessThan(2));
  });

  testWidgets('Ctrl+A selects all, Esc clears, but text fields keep their keys', (tester) async {
    final h = await recognised(tester);
    final s = h.state;
    await tester.sendKeyDownEvent(LogicalKeyboardKey.controlLeft);
    await tester.sendKeyEvent(LogicalKeyboardKey.keyA);
    await tester.sendKeyUpEvent(LogicalKeyboardKey.controlLeft);
    await tester.pump();
    expect(s.selection.length, s.visibleSymbols.length);
    await tester.sendKeyEvent(LogicalKeyboardKey.escape);
    await tester.pump();
    expect(s.selection, isEmpty);
    // Focus the page field: Ctrl+A must not select symbols.
    await tester.tap(find.byKey(const ValueKey('tb-page-field')));
    await tester.pump();
    await tester.sendKeyDownEvent(LogicalKeyboardKey.controlLeft);
    await tester.sendKeyEvent(LogicalKeyboardKey.keyA);
    await tester.sendKeyUpEvent(LogicalKeyboardKey.controlLeft);
    await tester.pump();
    expect(s.selection, isEmpty);
  });
}
