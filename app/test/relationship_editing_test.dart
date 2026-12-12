// Manual relationship correction: Link/Unlink tools, conflicts, refused
// links, engine suggestions, validation list and the unresolved overlay.

import 'package:flutter/material.dart';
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

  bool linked(AppState s, String from, String to, String kind) =>
      s.current!.relationships.any((r) => r.from == from && r.to == to && r.kind == kind);

  Future<void> click(WidgetTester tester, RecognizedSymbol x) async {
    await tester.tapAt(screenOf(tester, x.originalCenter));
    await tester.pump();
  }

  /// A notehead with exactly one stem, the stem having only that head.
  (RecognizedSymbol, RecognizedSymbol) simpleNote(AppState s) {
    final pr = s.current!;
    for (final r in pr.relationships.where((r) => r.kind == 'notehead_stem')) {
      final heads = pr.relationships.where((x) => x.to == r.to && x.kind == 'notehead_stem').length;
      final stems = pr.relationships.where((x) => x.from == r.from && x.kind == 'notehead_stem').length;
      if (heads == 1 && stems == 1) return (pr.symbol(r.from)!, pr.symbol(r.to)!);
    }
    fail('no simple note');
  }

  testWidgets('unlink and link with the tools; incompatible links are refused', (tester) async {
    final h = await ready(tester);
    final s = h.state;
    final (head, stem) = simpleNote(s);
    s.centerOn(head.originalBounds.inflate(80));
    s.zoomBy(2 / s.zoom);
    s.centerOn(head.originalBounds.expandToInclude(stem.originalBounds));
    await tester.pump();

    s.setCorrectionTool(CorrectionTool.unlink);
    await click(tester, head);
    expect(s.linkSource, head.id);
    expect(s.correctionMessage, contains('click the other symbol'));
    await click(tester, stem);
    expect(s.linkSource, isNull);
    expect(linked(s, head.id, stem.id, 'notehead_stem'), isFalse);
    // Now unresolved: reported by the engine and outlined in status colours.
    expect(s.corrections.issuesOf(head.id).map((i) => i.code), contains('notehead_without_stem'));
    expect(s.unresolvedSymbols, containsAll([head.id, stem.id]));

    // Link back, clicking the stem first: the engine gets notehead → stem.
    s.setCorrectionTool(CorrectionTool.link);
    await click(tester, stem);
    await click(tester, head);
    expect(linked(s, head.id, stem.id, 'notehead_stem'), isTrue);
    expect(s.unresolvedSymbols.contains(head.id), isFalse);

    // Notehead with notehead: refused, nothing changes.
    final other = s.current!.symbols.firstWhere((x) => x.kind == SymbolKind.notehead && x.id != head.id);
    final before = s.current!.relationships.length;
    expect(s.linkSymbols(head.id, other.id), LinkOutcome.refused);
    expect(s.correctionMessage, contains('cannot be linked'));
    expect(s.current!.relationships.length, before);
    // Duplicate: refused.
    expect(s.linkSymbols(head.id, stem.id), LinkOutcome.refused);
    // Escape abandons a half-made link.
    await click(tester, head);
    expect(s.linkSource, head.id);
    s.cancelCorrectionOperation();
    expect(s.linkSource, isNull);
    // Undo: the link, then the unlink.
    s.undoCorrection();
    expect(linked(s, head.id, stem.id, 'notehead_stem'), isFalse);
    s.undoCorrection();
    expect(linked(s, head.id, stem.id, 'notehead_stem'), isTrue);
  });

  testWidgets('a conflicting flag link asks before replacing', (tester) async {
    final h = await ready(tester);
    final s = h.state;
    final pr = s.current!;
    final rel = pr.relationships.firstWhere((r) => r.kind == 'flag_stem');
    final flag = pr.symbol(rel.from)!, stem = pr.symbol(rel.to)!;
    final stem2 = pr.symbols.firstWhere((x) =>
        x.kind == SymbolKind.stem && x.id != stem.id && !pr.relationships.any((r) => r.kind == 'flag_stem' && r.to == x.id));
    s.setCorrectionTool(CorrectionTool.link);
    s.centerOn(flag.originalBounds.inflate(40));
    await tester.pump();
    await click(tester, flag);
    // The second stem may be elsewhere on the page: pick it programmatically.
    expect(s.pickLinkEnd(stem2.id, unlink: false), LinkOutcome.conflict);
    expect(s.correctionMessage, contains('conflict'));
    // The interaction layer asks; here the same confirmation is applied.
    expect(s.replaceConflictingLink(), isTrue);
    expect(linked(s, flag.id, stem2.id, 'flag_stem'), isTrue);
    expect(linked(s, flag.id, stem.id, 'flag_stem'), isFalse);
    expect(s.corrections.issues.where((i) => i.isError), isEmpty);

    // Through the canvas: the dialog appears and "Keep it" changes nothing.
    s.centerOn(flag.originalBounds.expandToInclude(stem.originalBounds).inflate(30));
    await tester.pump();
    await click(tester, flag);
    await click(tester, stem);
    await tester.pumpAndSettle();
    expect(find.byKey(const ValueKey('replace-no')), findsOneWidget);
    await tester.tap(find.byKey(const ValueKey('replace-no')));
    await tester.pumpAndSettle();
    expect(linked(s, flag.id, stem2.id, 'flag_stem'), isTrue);
    await click(tester, flag);
    await click(tester, stem);
    await tester.pumpAndSettle();
    await tester.tap(find.byKey(const ValueKey('replace-yes')));
    await tester.pumpAndSettle();
    expect(linked(s, flag.id, stem.id, 'flag_stem'), isTrue);
    expect(linked(s, flag.id, stem2.id, 'flag_stem'), isFalse);
  });

  testWidgets('inspector: suggestions, removal and the validation list', (tester) async {
    final h = await ready(tester);
    final s = h.state;
    final (head, stem) = simpleNote(s);
    expect(s.unlinkSymbols(head.id, stem.id), isTrue);
    // Validation list with nothing selected.
    s.clearSelection();
    await tester.pump();
    expect(find.byKey(const ValueKey('validation-list')), findsOneWidget);
    final n = s.corrections.issues.indexWhere((i) => i.code == 'notehead_without_stem' && i.symbols.contains(head.id));
    expect(n, greaterThanOrEqualTo(0));
    await tester.scrollUntilVisible(find.byKey(ValueKey('issue-$n')), 100,
        scrollable: find.descendant(of: find.byKey(const ValueKey('inspector')), matching: find.byType(Scrollable)));
    await h.tap(find.byKey(ValueKey('issue-$n')));
    expect(s.selection, {head.id});
    // Suggestions for the notehead: its stem.
    await tester.ensureVisible(find.byKey(const ValueKey('rel-suggest')));
    await tester.pump();
    await tester.tap(find.byKey(const ValueKey('rel-suggest')));
    await h.waitFor(() => s.linkSuggestions?.id == head.id, what: 'suggestions');
    await tester.pump();
    expect(s.linkSuggestions!.links.map((l) => l.other), contains(stem.id));
    await tester.ensureVisible(find.byKey(ValueKey('sugg-link-${stem.id}')));
    await tester.pump();
    await h.tap(find.byKey(ValueKey('sugg-link-${stem.id}')));
    expect(linked(s, head.id, stem.id, 'notehead_stem'), isTrue);
    // Remove it from the inspector.
    await tester.ensureVisible(find.byKey(ValueKey('rel-remove-${stem.id}')));
    await tester.pump();
    await h.tap(find.byKey(ValueKey('rel-remove-${stem.id}')));
    expect(linked(s, head.id, stem.id, 'notehead_stem'), isFalse);
    expect(find.textContaining('Unresolved: '), findsWidgets);
  });
}
