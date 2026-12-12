// Localised re-recognition (candidates accepted or rejected, verified
// symbols protected) and the undo/redo correction history.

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

  /// A region (original page) around a few symbols of the second staff.
  Rect regionOf(AppState s) {
    final g = s.current!.geometry!;
    final st = g.staves[1].bounds;
    final processed = Rect.fromLTWH(st.left + st.width * 0.45, st.top - 30, st.width * 0.12, st.height + 60);
    return Rect.fromCenter(
        center: g.toSpace(processed.center, CoordinateSpace.original), width: processed.width, height: processed.height);
  }

  List<RecognizedSymbol> inside(AppState s, Rect originalRegion) =>
      [for (final x in s.current!.symbols) if (originalRegion.contains(x.originalCenter)) x];

  Future<void> drag(WidgetTester tester, Rect r) =>
      tester.dragFrom(screenOf(tester, r.topLeft), screenOf(tester, r.bottomRight) - screenOf(tester, r.topLeft));

  testWidgets('re-recognising a cleared region restores its symbols and relationships', (tester) async {
    final h = await ready(tester);
    final s = h.state;
    final region = regionOf(s);
    final before = inside(s, region);
    expect(before.length, greaterThan(3));
    final relsBefore = s.current!.relationships.length;
    // Clear the region (one transaction).
    expect(s.deleteSymbols(before.map((x) => x.id)), isTrue);
    expect(inside(s, region), isEmpty);

    s.setCorrectionTool(CorrectionTool.recognizeRegion);
    s.centerOn(region.inflate(60));
    await tester.pump();
    for (final k in regionStageNames.keys) {
      expect(find.byKey(ValueKey('rr-stage-$k')), findsOneWidget);
    }
    // The page was processed up to rests: barlines (stage 12) found in the
    // region would be new detections, not the cleared symbols.
    s.regionStages = {...regionStageNames.keys}..remove('barlines');
    // A click only explains.
    await tester.tapAt(screenOf(tester, region.center));
    await tester.pump();
    expect(s.correctionMessage, contains('Drag a rectangle'));
    await drag(tester, region.inflate(4));
    await h.waitFor(() => s.regionResult != null && !s.correctionBusy, what: 'candidates');
    await tester.pump();
    final r = s.regionResult!;
    expect(find.byKey(const ValueKey('region-panel')), findsOneWidget);
    expect(r.candidates.length, greaterThanOrEqualTo(before.length * 0.9));
    // The user deleted these detections: offered, but not accepted by default.
    expect(r.candidates.every((c) => c.duplicateOf == null && c.previouslyRejected && !c.accepted), isTrue);
    await tester.tap(find.byKey(const ValueKey('rr-accept-new')));
    await tester.pump();
    expect(r.candidates.every((c) => c.accepted), isTrue);
    expect(r.relationships, isNotEmpty);
    // Reject one, then apply with Enter.
    final rejected = r.candidates.first;
    await tester.tap(find.byKey(ValueKey('rr-cand-${rejected.key}')));
    await tester.pump();
    expect(rejected.accepted, isFalse);
    await tester.sendKeyEvent(LogicalKeyboardKey.enter);
    await tester.pump();
    expect(s.regionResult, isNull);
    final after = inside(s, region);
    expect(after.length, r.candidates.length - 1);
    // Detections keep automatic provenance and their recogniser confidence.
    expect(after.every((x) => !x.isManual && x.hasConfidence && !x.userEdited), isTrue);
    expect(s.corrections.undoLabel, startsWith('Re-recognize region (${r.candidates.length - 1} added'));
    expect(s.current!.relationships.length, greaterThan(relsBefore - before.length * 2));
    expect(s.corrections.issues.where((i) => i.isError), isEmpty);
    // One undo removes the whole re-recognition.
    s.undoCorrection();
    expect(inside(s, region), isEmpty);
  });

  testWidgets('duplicates are not added; verified symbols are protected; stage choice', (tester) async {
    final h = await ready(tester);
    final s = h.state;
    final region = regionOf(s);
    final existing = inside(s, region);
    final head = existing.firstWhere((x) => x.kind == SymbolKind.notehead);
    expect(s.setVerified([head.id], true), isTrue);
    s.setCorrectionTool(CorrectionTool.recognizeRegion);
    await tester.pump();
    // Only noteheads.
    for (final k in regionStageNames.keys.where((k) => k != 'noteheads')) {
      await tester.tap(find.byKey(ValueKey('rr-stage-$k')));
      await tester.pump();
    }
    expect(s.regionStages, {'noteheads'});
    s.centerOn(region.inflate(60));
    await tester.pump();
    await drag(tester, region.inflate(4));
    await h.waitFor(() => s.regionResult != null && !s.correctionBusy, what: 'candidates');
    await tester.pump();
    final r = s.regionResult!;
    expect(r.candidates, isNotEmpty);
    expect(r.candidates.every((c) => c.symbol.kind == SymbolKind.notehead), isTrue);
    // Everything is already recognised: matches, not accepted by default.
    expect(r.candidates.where((c) => c.duplicateOf != null).length, greaterThanOrEqualTo(r.candidates.length - 1));
    final prot = r.candidates.firstWhere((c) => c.duplicateOf == head.id);
    expect(prot.isProtected, isTrue);
    s.setCandidateAccepted(prot, true);
    expect(prot.accepted, isFalse);
    expect(tester.widget<FilledButton>(find.byKey(const ValueKey('rr-apply'))).onPressed, isNull);
    // Letting an unverified match replace its symbol keeps the id.
    final other = r.candidates.firstWhere((c) => c.duplicateOf != null && !c.isProtected);
    s.setCandidateAccepted(other, true);
    await tester.pump();
    await tester.tap(find.byKey(const ValueKey('rr-apply')));
    await tester.pump();
    final replaced = s.current!.symbol(other.duplicateOf!)!;
    expect(replaced.bounds, other.symbol.bounds);
    expect(s.current!.symbols.length, h.state.current!.symbols.length);
    expect(s.current!.symbol(head.id)!.verified, isTrue);
    // Escape discards candidates.
    await drag(tester, region.inflate(4));
    await h.waitFor(() => s.regionResult != null && !s.correctionBusy, what: 'candidates');
    await tester.sendKeyEvent(LogicalKeyboardKey.escape);
    await tester.pump();
    expect(s.regionResult, isNull);
  });

  testWidgets('history menu, keyboard undo/redo, and history is per page and atomic', (tester) async {
    final h = await ready(tester);
    final s = h.state;
    final heads = s.current!.symbols.where((x) => x.kind == SymbolKind.notehead).take(3).toList();
    s.setVerified([heads[0].id], true);
    s.changeClass([heads[1].id], 'half');
    s.deleteSymbols([heads[2].id]);
    await tester.pump();
    expect(s.corrections.history.map((e) => e.$1),
        ['Verify ${heads[0].id}', 'Reclassify ${heads[1].id}', 'Delete ${heads[2].id}']);
    // History menu: go back to the state right after "Verify".
    await tester.tap(find.byKey(const ValueKey('ct-history')));
    await tester.pumpAndSettle();
    expect(find.byKey(const ValueKey('hist-2')), findsOneWidget);
    await tester.tap(find.byKey(const ValueKey('hist-2')));
    await tester.pumpAndSettle();
    expect(s.current!.symbol(heads[2].id), isNotNull);
    expect(s.current!.symbol(heads[1].id)!.subtype, heads[1].subtype);
    expect(s.current!.symbol(heads[0].id)!.verified, isTrue);
    expect(s.corrections.redoLabel, 'Reclassify ${heads[1].id}');
    // Ctrl+Shift+Z and Ctrl+Y redo; Ctrl+Z undoes.
    await tester.sendKeyDownEvent(LogicalKeyboardKey.controlLeft);
    await tester.sendKeyDownEvent(LogicalKeyboardKey.shiftLeft);
    await tester.sendKeyEvent(LogicalKeyboardKey.keyZ);
    await tester.sendKeyUpEvent(LogicalKeyboardKey.shiftLeft);
    await tester.sendKeyEvent(LogicalKeyboardKey.keyY);
    await tester.sendKeyUpEvent(LogicalKeyboardKey.controlLeft);
    await tester.pump();
    expect(s.current!.symbol(heads[1].id)!.subtype, 'half');
    expect(s.current!.symbol(heads[2].id), isNull);
    // A new change clears the redo stack.
    s.undoCorrection();
    s.setVerified([heads[1].id], true);
    expect(s.corrections.canRedo, isFalse);
    // A refused transaction changes nothing and adds no history entry.
    final n = s.corrections.history.length;
    expect(s.applyCorrection('Bad', [
      {'op': 'update', 'id': heads[0].id, 'verified': false},
      {'op': 'delete', 'id': 'N99999'},
    ]), isNull);
    expect(s.corrections.history.length, n);
    expect(s.current!.symbol(heads[0].id)!.verified, isTrue);
    // Undo all.
    await tester.tap(find.byKey(const ValueKey('ct-history')));
    await tester.pumpAndSettle();
    await tester.tap(find.byKey(const ValueKey('hist-all')));
    await tester.pumpAndSettle();
    expect(s.corrections.canUndo, isFalse);
    expect(s.current!.symbols.where((x) => x.userEdited || x.verified), isEmpty);
  });
}
