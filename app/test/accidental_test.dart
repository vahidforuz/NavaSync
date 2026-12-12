// Step 11 in the application: the accidental stage, its overlay layer and
// view, inspector fields, the "Add accidental" tool (assisted detection with
// a drawn box as fallback) and editing of class, context and the notehead
// association, all through the real engine (no mocks).

import 'dart:async';

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/pipeline.dart';
import 'package:navasync_app/src/models/recognition.dart';
import 'package:navasync_app/src/state/app_state.dart';
import 'package:navasync_app/src/state/correction.dart';

import 'support/fixtures.dart';
import 'support/harness.dart';

RecognizedSymbol _sym(String id, String type, String subtype, Rect r, {Map<String, double> attributes = const {}}) =>
    RecognizedSymbol.fromJson({
      'id': id,
      'type': type,
      'subtype': subtype,
      'staff_index': 0,
      'confidence': 0.9,
      'bounds': {'x': r.left, 'y': r.top, 'width': r.width, 'height': r.height},
      'center': [r.center.dx, r.center.dy],
      'attributes': attributes,
    });

SymbolRelationship _rel(String from, String to, {bool ambiguous = false, bool manual = false}) =>
    SymbolRelationship.fromJson(
        {'from': from, 'to': to, 'kind': 'accidental_notehead', 'confidence': 0.8, 'ambiguous': ambiguous, 'manual': manual});

void main() {
  group('accidental model', () {
    PageRecognition page(List<RecognizedSymbol> symbols, List<SymbolRelationship> rels) =>
        PageRecognition(pageIndex: 0, stages: const {}, symbols: symbols, relationships: rels);
    final acc = _sym('A1', 'accidental', 'sharp', const Rect.fromLTWH(100, 90, 10, 28),
        attributes: {'interline': 12, 'reference_y': 104, 'context': 0});
    final head = _sym('N1', 'notehead', 'filled', const Rect.fromLTWH(114, 98, 14, 12));
    final other = _sym('N2', 'notehead', 'filled', const Rect.fromLTWH(114, 110, 14, 12));
    final far = _sym('N3', 'notehead', 'filled', const Rect.fromLTWH(400, 98, 14, 12));

    test('classes and alterations', () {
      expect(accidentalTypes, ['sharp', 'flat', 'natural', 'double_sharp', 'double_flat']);
      expect([for (final t in accidentalTypes) accidentalSemitones(t)], [1, -1, 0, 2, -2]);
      expect(accidentalSemitones('unknown'), isNull);
      expect(subtypesOf(SymbolKind.accidental), accidentalTypes);
      expect(SymbolKind.accidental.stage, Stage.accidentals);
      expect(Stage.last, Stage.accidentals);
      expect(OverlayLayer.forKind(SymbolKind.accidental), OverlayLayer.accidentals);
    });

    test('association state is derived from the relationships, like the engine', () {
      expect(page([acc, head], []).accidentalAssociation(acc), AccidentalAssociation.unassociated);
      expect(page([acc, head], [_rel('A1', 'N1')]).accidentalAssociation(acc), AccidentalAssociation.associated);
      expect(page([acc, head], [_rel('A1', 'N1', manual: true)]).accidentalAssociation(acc), AccidentalAssociation.manual);
      final amb = page([acc, head, other], [_rel('A1', 'N1', ambiguous: true), _rel('A1', 'N2', ambiguous: true)]);
      expect(amb.accidentalAssociation(acc), AccidentalAssociation.ambiguous);
      expect(amb.accidentalNotehead('A1'), isNull, reason: 'no single notehead while ambiguous');
      expect(amb.noteheadAccidental('N2'), isNull, reason: 'only firm links alter a notehead');
      expect(amb.accidentalLinks('A1').map((r) => r.to), ['N1', 'N2']);
      final key = _sym('A2', 'accidental', 'flat', const Rect.fromLTWH(60, 90, 10, 28), attributes: {'context': 1});
      expect(page([key], []).accidentalAssociation(key), AccidentalAssociation.keySignature);
      expect(AccidentalContext.of(key), AccidentalContext.keySignature);
    });

    test('warnings follow corrections', () {
      expect(page([acc, head], [_rel('A1', 'N1')]).accidentalWarnings(acc), isEmpty);
      expect(page([acc, head], []).accidentalWarnings(acc), contains('no associated notehead'));
      expect(page([acc, head, other], [_rel('A1', 'N1', ambiguous: true), _rel('A1', 'N2', ambiguous: true)])
          .accidentalWarnings(acc), contains('association ambiguous: several noteheads fit'));
      expect(page([acc, far], [_rel('A1', 'N3')]).accidentalWarnings(acc),
          contains('associated notehead N3 is not to its right at the same height'));
      final key = _sym('A2', 'accidental', 'flat', const Rect.fromLTWH(100, 90, 10, 28), attributes: {'context': 1});
      expect(page([key, head], [_rel('A2', 'N1')]).accidentalWarnings(key),
          contains('marked as a potential key signature accidental but associated with a notehead'));
      expect(page([key], []).accidentalWarnings(key), isEmpty);
    });
  });

  group('accidentals in the application', () {
    late Fixtures fx;
    setUpAll(() async => fx = await Fixtures.create());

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

    /// A local accidental with exactly one notehead.
    RecognizedSymbol linkedAccidental(PageRecognition pr) => pr.symbols.firstWhere((x) =>
        x.kind == SymbolKind.accidental &&
        pr.accidentalAssociation(x) == AccidentalAssociation.associated &&
        pr.accidentalNotehead(x.id) != null);

    testWidgets('stage 11 runs; layer, view and inspector show accidentals and their noteheads', (tester) async {
      final h = await ready(tester);
      final s = h.state;
      final pr = s.current!;
      expect(pr.stages[Stage.accidentals]!.state, StageState.completed);
      await h.tap(find.text('Pipeline'));
      await h.settle();
      await tester.scrollUntilVisible(find.byKey(const ValueKey('stage-accidentals')), 40,
          scrollable: find.descendant(of: find.byKey(const ValueKey('pipeline-stages')), matching: find.byType(Scrollable)).first);
      expect(find.descendant(of: find.byKey(const ValueKey('stage-accidentals')), matching: find.text('11. Accidental recognition')),
          findsOneWidget);
      final accs = pr.symbols.where((x) => x.kind == SymbolKind.accidental).toList();
      expect(accs, isNotEmpty);
      for (final a in accs) {
        expect(accidentalTypes, contains(a.subtype), reason: a.id);
        expect(a.hasConfidence, isTrue);
        expect(a.attributes['semitones'], accidentalSemitones(a.subtype)!.toDouble());
      }

      // The overlay layer can be switched off and on.
      expect(s.overlays[OverlayLayer.accidentals], isTrue);
      s.setOverlay(OverlayLayer.accidentals, false);
      await tester.pump();
      expect(s.overlays[OverlayLayer.accidentals], isFalse);
      s.setOverlay(OverlayLayer.accidentals, true);
      await tester.pump();

      // The engine's accidental view is available.
      s.setPrimaryView(ScoreView.accidentals);
      await tester.pump();
      await h.waitFor(() => s.imageSlot(0, ScoreView.accidentals)?.image != null ||
          s.imageSlot(0, ScoreView.accidentals)?.error != null, what: 'accidental view');
      expect(s.imageSlot(0, ScoreView.accidentals)!.error, isNull);
      s.setPrimaryView(ScoreView.original);
      await h.idle();
      await h.waitFor(() => find.byKey(const ValueKey('interaction-original')).evaluate().isNotEmpty, what: 'page');

      // Selecting an accidental shows its fields and highlights its notehead.
      final a = linkedAccidental(pr);
      final head = pr.accidentalNotehead(a.id)!;
      s.select(a.id);
      await tester.pump();
      expect(s.associatedWithSelection, contains(head));
      final details = find.byKey(ValueKey('details-${a.id}'));
      expect(details, findsOneWidget);
      for (final label in ['Accidental type', 'Alteration', 'Classification score', 'Context', 'Association', 'Notehead',
          'Detection source', 'Verified', 'Recognition warnings']) {
        expect(find.descendant(of: details, matching: find.text(label)), findsWidgets, reason: label);
      }
      expect(find.descendant(of: details, matching: find.text('Associated')), findsOneWidget);
      expect(find.byKey(ValueKey('assoc-$head')), findsWidgets);
    });

    testWidgets('add by click (and by box), edit context, relink, undo/redo and delete', (tester) async {
      final h = await ready(tester);
      final s = h.state;
      s.setMode(InteractionMode.correction);
      await tester.pump();
      final missed = linkedAccidental(s.current!);
      final head = s.current!.accidentalNotehead(missed.id)!;
      expect(s.applyCorrection('Simulate a missed accidental', [
        {'op': 'delete', 'id': missed.id}
      ]), isNotNull);

      // Click: localized detection proposes the class, staff and notehead.
      await tester.sendKeyEvent(LogicalKeyboardKey.keyA);
      await tester.pump();
      expect(s.correctionTool, CorrectionTool.addAccidental);
      s.centerOn(missed.originalBounds);
      await tester.pump();
      await tester.tapAt(screenOf(tester, missed.originalCenter));
      await h.waitFor(() => s.draft != null && !s.correctionBusy, what: 'proposal');
      final d = s.draft!;
      expect(d.kind, SymbolKind.accidental);
      expect(d.subtype, missed.subtype, reason: d.message);
      expect((d.bounds.center - missed.center).distance, lessThan(6));
      expect(d.staffIndex, missed.staffIndex);
      expect(d.links.where((l) => l.kind == 'accidental_notehead').map((l) => l.other), contains(head));
      expect(find.byKey(const ValueKey('draft-accidental-context')), findsOneWidget);
      expect(find.byKey(const ValueKey('draft-accidental-courtesy')), findsOneWidget);
      await tester.sendKeyEvent(LogicalKeyboardKey.enter);
      await tester.pump();
      expect(s.draft, isNull);
      var pr = s.current!;
      final added = pr.symbols.firstWhere((x) => x.kind == SymbolKind.accidental && x.isManual);
      expect(added.hasConfidence, isFalse, reason: 'manual symbols have no confidence');
      expect(pr.accidentalNotehead(added.id), head);
      expect(pr.accidentalAssociation(added), AccidentalAssociation.manual);

      // Context: a key-signature accidental linked to a notehead is flagged.
      expect(s.editSymbol(added.id, attributes: {'context': 1, 'courtesy': 1}), isTrue);
      pr = s.current!;
      expect(AccidentalContext.of(pr.symbol(added.id)!), AccidentalContext.keySignature);
      expect(pr.symbol(added.id)!.attributes['courtesy'], 1);
      expect(s.corrections.issuesOf(added.id).map((i) => i.code), contains('key_signature_accidental_linked'));
      expect(s.unresolvedSymbols, contains(added.id));
      expect(s.unlinkSymbols(added.id, head), isTrue);
      expect(s.current!.accidentalAssociation(s.current!.symbol(added.id)!), AccidentalAssociation.keySignature);
      expect(s.editSymbol(added.id, attributes: {'context': 0}), isTrue);
      expect(s.current!.accidentalAssociation(s.current!.symbol(added.id)!), AccidentalAssociation.unassociated);
      expect(s.corrections.issuesOf(added.id).map((i) => i.code), contains('accidental_without_notehead'));

      // Linking from the notehead side is ordered accidental → notehead.
      expect(s.linkSymbols(head, added.id), LinkOutcome.done);
      pr = s.current!;
      expect(pr.relationships.where((r) => r.kind == 'accidental_notehead' && r.from == added.id && r.to == head),
          hasLength(1));
      expect(pr.accidentalAssociation(pr.symbol(added.id)!), AccidentalAssociation.manual);

      // Class change, undo and redo through the engine's history.
      expect(s.editSymbol(added.id, subtype: 'double_flat'), isTrue);
      expect(s.current!.symbol(added.id)!.attributes['semitones'], -2);
      s.undoCorrection();
      expect(s.current!.symbol(added.id)!.subtype, missed.subtype);
      s.redoCorrection();
      expect(s.current!.symbol(added.id)!.subtype, 'double_flat');

      // Delete; undo brings it back with its link.
      expect(s.deleteSymbols([added.id]), isTrue);
      expect(s.current!.symbol(added.id), isNull);
      s.undoCorrection();
      expect(s.current!.accidentalNotehead(added.id), head);

      // Fallback: a drawn box is described by the engine (class suggested).
      unawaited(s.drawDraft(SymbolKind.accidental, missed.originalBounds.inflate(2), CoordinateSpace.original));
      await h.waitFor(() => s.draft != null && !s.correctionBusy, what: 'box proposal');
      expect(s.draft!.kind, SymbolKind.accidental);
      expect(s.draft!.duplicates, contains(added.id));
      s.cancelDraft();
    });
  });
}
