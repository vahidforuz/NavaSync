// Manual corrections persist in projects (format 2, version 1 migrated),
// survive reprocessing, appear in exports, and can be discarded.

import 'dart:convert';
import 'dart:io';

import 'package:flutter/material.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/pipeline.dart';
import 'package:navasync_app/src/models/recognition.dart';
import 'package:navasync_app/src/state/app_state.dart';
import 'package:navasync_app/src/state/correction.dart';
import 'package:path/path.dart' as p;

import 'support/fixtures.dart';
import 'support/harness.dart';

/// Menus and dialogs open and close (bounded: page images may still load).
Future<void> settle(WidgetTester tester) async {
  await tester.pump();
  await tester.pump(const Duration(milliseconds: 500));
}

void main() {
  late Fixtures fx;
  late Directory tmp;
  setUpAll(() async {
    fx = await Fixtures.create();
    tmp = await Directory.systemTemp.createTemp('navasync_corrections_test');
  });
  tearDownAll(() => tmp.delete(recursive: true));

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

  /// Corrections of every kind; returns the ids involved.
  ({String deleted, String verified, String reclassified, Rect rest}) correct(AppState s) {
    final heads = [
      for (final x in s.current!.symbols)
        if (x.kind == SymbolKind.notehead && x.staffIndex >= 0) x
    ];
    final deleted = heads[0], verified = heads[5], reclassified = heads[10];
    expect(s.deleteSymbols([deleted.id]), isTrue);
    expect(s.setVerified([verified.id], true), isTrue);
    expect(s.changeClass([reclassified.id], reclassified.subtype == 'half' ? 'filled' : 'half'), isTrue);
    final st = s.current!.geometry!.staves.first.bounds;
    final rest = Rect.fromLTWH(st.right - 40, st.top, 12, st.height);
    expect(
        s.applyCorrection('Add rest', [
          {
            'op': 'add',
            'type': 'rest',
            'subtype': 'quarter',
            'bounds': {'x': rest.left, 'y': rest.top, 'width': rest.width, 'height': rest.height},
            'allow_duplicate': true,
          }
        ]),
        isNotNull);
    return (deleted: deleted.id, verified: verified.id, reclassified: reclassified.subtype, rest: rest);
  }

  void expectCorrected(AppState s, ({String deleted, String verified, String reclassified, Rect rest}) c, int automatic,
      {required String verifiedNear}) {
    final pr = s.current!;
    expect(pr.symbols.length, automatic, reason: '+1 manual rest, -1 deleted notehead');
    expect(pr.symbols.where((x) => x.isManual && x.kind == SymbolKind.rest).length, 1);
    expect(pr.symbols.where((x) => x.verified).length, 1);
    expect(pr.symbols.where((x) => x.userEdited && x.kind == SymbolKind.notehead && x.subtype != c.reclassified),
        isNotEmpty);
    expect(pr.symbol(verifiedNear)?.verified ?? pr.symbols.any((x) => x.verified), isTrue);
  }

  testWidgets('reprocessing keeps corrections; projects store them; exports contain them', (tester) async {
    final h = await ready(tester);
    final s = h.state;
    final automatic = s.current!.symbols.length;
    final c = correct(s);
    expect(s.current!.symbol(c.deleted), isNull);
    expect(s.corrections.hasCorrections, isTrue);
    await tester.pump();

    // Reprocess the whole page from the menu: corrections are reconciled.
    await tester.tap(find.byKey(const ValueKey('ct-page')));
    await settle(tester);
    await tester.tap(find.byKey(const ValueKey('page-reprocess')));
    await tester.pump();
    await h.waitFor(() => !s.running && (s.correctionMessage ?? '').contains('reprocessed'), what: 'reprocess');
    await h.idle();
    expect(s.correctionMessage, contains('corrections kept'));
    expectCorrected(s, c, automatic, verifiedNear: c.verified);
    expect(s.current!.symbol(c.deleted), isNull, reason: 'a rejected detection does not come back');
    expect(s.corrections.earlierHistory.map((e) => e.$1), contains('Add rest'));
    expect(s.canCorrect, isTrue);

    // Save: format 2 with the page's corrections.
    final path = p.join(tmp.path, 'corrected.nvsproj');
    await h.run(() => s.saveProject(path));
    final json = jsonDecode(File(path).readAsStringSync()) as Map<String, dynamic>;
    expect(json['version'], 2);
    final page = (json['pages'] as List).first as Map<String, dynamic>;
    final set = page['corrections'] as Map<String, dynamic>;
    expect(set['format'], 'navasync.correction_set/1');
    expect((set['counts'] as Map)['added'], 1);
    expect((set['counts'] as Map)['deleted'], 1);
    expect((set['counts'] as Map)['modified'], 2);

    // Exports contain the corrected result and the corrections.
    final out = p.join(tmp.path, 'export');
    await h.run(() => s.exportResults(out, [0]));
    final symbolsJson = File(p.join(out, 'page-001', 'recognition', 'recognized_symbols.json')).readAsStringSync();
    expect(symbolsJson, isNot(contains('"${c.deleted}"')));
    expect(symbolsJson, contains('"manual"'));
    expect(File(p.join(out, 'page-001', 'recognition', 'manual_corrections.json')).existsSync(), isTrue);

    // Reopen: the saved (corrected) results are shown read-only...
    await h.run(() => s.closeDocument());
    final warnings = await h.run(() => s.openProject(path));
    await h.idle();
    expect(warnings, isEmpty);
    expect(s.current!.restored, isTrue);
    expectCorrected(s, c, automatic, verifiedNear: c.verified);
    s.setMode(InteractionMode.correction);
    await tester.pump();
    expect(s.cannotCorrectReason, contains('corrections are kept'));
    // ...and reprocessing makes them editable with the corrections applied.
    expect(await h.run(() => s.reprocessKeepingCorrections()), isTrue);
    await h.idle();
    expect(s.current!.restored, isFalse);
    expect(s.canCorrect, isTrue);
    expectCorrected(s, c, automatic, verifiedNear: c.verified);
    expect(s.current!.symbol(c.deleted), isNull);

    // Discard asks first; cancelling keeps everything.
    await tester.tap(find.byKey(const ValueKey('ct-page')));
    await settle(tester);
    await tester.tap(find.byKey(const ValueKey('page-discard')));
    await settle(tester);
    await tester.tap(find.byKey(const ValueKey('discard-no')));
    await settle(tester);
    expect(s.current!.symbol(c.deleted), isNull);
    await tester.tap(find.byKey(const ValueKey('ct-page')));
    await settle(tester);
    await tester.tap(find.byKey(const ValueKey('page-discard')));
    await settle(tester);
    await tester.tap(find.byKey(const ValueKey('discard-yes')));
    await settle(tester);
    expect(s.current!.symbol(c.deleted), isNotNull);
    expect(s.current!.symbols.length, automatic);
    expect(s.current!.symbols.where((x) => x.isManual || x.verified || x.userEdited), isEmpty);
    expect(s.corrections.hasCorrections, isFalse);
    expect(s.correctionSetOf(0), isNull);
  });

  testWidgets('version 1 projects open without corrections; rejected detections are not re-offered',
      (tester) async {
    final h = await ready(tester);
    final s = h.state;
    // A version-1 project (as saved before corrections were stored).
    final path = p.join(tmp.path, 'old.nvsproj');
    await h.run(() => s.saveProject(path));
    final json = jsonDecode(File(path).readAsStringSync()) as Map<String, dynamic>;
    json['version'] = 1;
    for (final pg in (json['pages'] as List).cast<Map<String, dynamic>>()) {
      pg.remove('corrections');
    }
    File(path).writeAsStringSync(jsonEncode(json));
    await h.run(() => s.closeDocument());
    final warnings = await h.run(() => s.openProject(path));
    await h.idle();
    expect(warnings, isEmpty);
    expect(s.current!.restored, isTrue);
    expect(s.correctionSetOf(0), isNull);
    await h.run(() => s.runCurrentPage(Stage.rests, RunMode.upTo));
    await h.idle();

    // Delete a detection, then re-recognise its region: it is offered as
    // "deleted before" and not accepted by default.
    s.setMode(InteractionMode.correction);
    final head = s.current!.symbols.firstWhere((x) => x.kind == SymbolKind.notehead && x.staffIndex >= 0);
    expect(s.deleteSymbols([head.id]), isTrue);
    s.setCorrectionTool(CorrectionTool.recognizeRegion);
    await tester.pump();
    final area = head.originalBounds.inflate(6);
    s.recognizeRegion(area, CoordinateSpace.original);
    await h.waitFor(() => s.regionResult != null && !s.correctionBusy, what: 'candidates');
    await tester.pump();
    final again = s.regionResult!.candidates
        .where((cand) => cand.symbol.kind == SymbolKind.notehead && cand.duplicateOf == null)
        .toList();
    expect(again, isNotEmpty);
    expect(again.every((cand) => cand.previouslyRejected && !cand.accepted), isTrue);
    expect(find.textContaining('deleted before'), findsWidgets);
    // Accepting them is an explicit choice.
    s.acceptAllNewCandidates();
    expect(again.every((cand) => cand.accepted), isTrue);
  });
}
