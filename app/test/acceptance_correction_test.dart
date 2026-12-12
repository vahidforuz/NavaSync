// End-to-end acceptance scenario of manual OMR correction (20 steps), driven
// through the GUI with the native engine.
//
// The score is the generated sample scan, or the image named by
// NAVASYNC_ACCEPTANCE_SCORE (e.g. a local public-domain scan). Missed
// notehead detections are produced on purpose: a first run with default
// parameters records the heads, then notehead.min_confidence is raised so
// that some real heads are not detected.

import 'dart:convert';
import 'dart:io';

import 'package:flutter/gestures.dart';
import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/pipeline.dart';
import 'package:navasync_app/src/models/recognition.dart';
import 'package:navasync_app/src/state/app_state.dart';
import 'package:navasync_app/src/state/correction.dart';
import 'package:path/path.dart' as p;

import 'support/fixtures.dart';
import 'support/harness.dart';

void report(int step, String message) {
  // ignore: avoid_print
  print('[acceptance] step $step: $message');
}

void main() {
  late String score;
  late Directory tmp;
  setUpAll(() async {
    final env = Platform.environment['NAVASYNC_ACCEPTANCE_SCORE'];
    score = env != null && File(env).existsSync() ? env : (await Fixtures.create()).singlePage;
    tmp = await Directory.systemTemp.createTemp('navasync_acceptance');
  });
  tearDownAll(() => tmp.delete(recursive: true));

  testWidgets('manual correction acceptance scenario', (tester) async {
    final h = await Harness.start(tester, size: const Size(1600, 1000));
    final s = h.state;
    Offset screenOf(Offset imagePoint) =>
        tester.renderObject<RenderBox>(find.byKey(const ValueKey('interaction-original'))).localToGlobal(imagePoint);
    Future<void> settle() async {
      await tester.pump();
      await tester.pump(const Duration(milliseconds: 500));
    }

    Future<void> ctrl(LogicalKeyboardKey key, {bool shift = false}) async {
      await tester.sendKeyDownEvent(LogicalKeyboardKey.controlLeft);
      if (shift) await tester.sendKeyDownEvent(LogicalKeyboardKey.shiftLeft);
      await tester.sendKeyEvent(key);
      if (shift) await tester.sendKeyUpEvent(LogicalKeyboardKey.shiftLeft);
      await tester.sendKeyUpEvent(LogicalKeyboardKey.controlLeft);
      await tester.pump();
    }

    Future<void> showPage() async {
      await h.idle();
      await h.waitFor(() => find.byKey(const ValueKey('interaction-original')).evaluate().isNotEmpty, what: 'page');
    }

    List<String> relatedOf(String id, String kind) => [
          for (final r in s.current!.relationships)
            if (r.kind == kind && r.from == id) r.to else if (r.kind == kind && r.to == id) r.from
        ];

    // Calibration: where the heads are with default parameters.
    await h.run(() => s.openDocument(score));
    await h.idle();
    await h.run(() => s.runCurrentPage(Stage.rests, RunMode.upTo));
    await h.idle();
    final reference = [
      for (final x in s.current!.symbols)
        if (x.kind == SymbolKind.notehead && x.staffIndex >= 0) x
    ];
    expect(reference.length, greaterThan(10), reason: 'the score must have recognisable noteheads');
    final referenceStems = {
      for (final x in reference) x.id: relatedOf(x.id, 'notehead_stem').map((id) => s.current!.symbol(id)!).toList()
    };
    final confidences = [for (final x in reference) x.confidence]..sort();
    final threshold = (confidences[confidences.length ~/ 5] + 0.001).clamp(0.0, 0.99);
    await h.run(() => s.closeDocument());

    // 1. Import.
    await h.run(() => s.openDocument(score));
    await h.idle();
    expect(s.hasDocument, isTrue);
    report(1, 'imported ${p.basename(score)} (${s.pageCount} page)');
    expect(s.setParameter('notehead.min_confidence', threshold.toStringAsFixed(3)), isNull);

    // 2. Run the pipeline (with the stricter notehead threshold).
    await h.run(() => s.runCurrentPage(Stage.rests, RunMode.upTo));
    await showPage();
    final automaticCount = s.current!.symbols.length;
    report(2, 'pipeline run: $automaticCount symbols (notehead.min_confidence = ${threshold.toStringAsFixed(3)})');

    // 3. An undetected notehead: in the reference, not detected now.
    final geometry = s.current!.geometry!;
    final il = geometry.staves.first.interline;
    bool detectedNear(Offset original) => s.current!.symbols
        .any((x) => x.kind == SymbolKind.notehead && (x.originalCenter - original).distance < 0.4 * il);
    final missed = reference.where((x) => !detectedNear(x.originalCenter)).toList()
      ..sort((a, b) => referenceStems[b.id]!.length.compareTo(referenceStems[a.id]!.length));
    expect(missed, isNotEmpty, reason: 'raising the threshold must miss some heads');
    final target = missed.first;
    report(3, '${missed.length} heads missed; correcting the one at ${target.originalCenter} (staff ${target.staffIndex})');

    // 4. Correction mode (Ctrl+E).
    await ctrl(LogicalKeyboardKey.keyE);
    expect(s.correcting, isTrue);
    expect(find.byKey(const ValueKey('correction-toolbar')), findsOneWidget);
    report(4, 'correction mode entered with Ctrl+E');

    // 5. Add Notehead tool (toolbar button).
    await h.tap(find.byKey(const ValueKey('ct-addNotehead')));
    expect(s.correctionTool, CorrectionTool.addNotehead);
    report(5, 'Add Notehead tool selected');

    // 6. Click on the missed head.
    s.centerOn(target.originalBounds.inflate(150));
    await tester.pump();
    await tester.tapAt(screenOf(target.originalCenter));
    await h.waitFor(() => s.draft != null && !s.correctionBusy, what: 'proposal');
    await tester.pump();
    var d = s.draft!;
    report(6, 'clicked; proposal by "${d.method}": ${d.message}');

    // 7. Confirm, adjusting the box when the detector did not find it.
    expect(find.byKey(const ValueKey('draft-panel')), findsOneWidget);
    if (d.method != 'detector' || (d.bounds.center - target.center).distance > 0.4 * il) {
      s.updateDraft((x) => x.setBoundsFrom(target.originalBounds, CoordinateSpace.original, geometry));
      d = s.draft!;
      report(7, 'box adjusted by hand to ${target.originalBounds}');
    } else {
      report(7, 'detected box accepted as proposed');
    }
    final proposedLinks = [for (final l in d.links) if (l.enabled) l.other];
    await h.tap(find.byKey(const ValueKey('draft-confirm')));
    final added = s.current!.symbols.where((x) => x.isManual && x.kind == SymbolKind.notehead).toList();
    expect(added, hasLength(1));
    final head = added.single;

    // 8. In the overlay: the page model the overlay paints, the selection and the inspector.
    expect((head.originalCenter - target.originalCenter).distance, lessThan(0.4 * il));
    expect(find.byKey(const ValueKey('overlay-original')), findsOneWidget);
    expect(s.selection, {head.id});
    expect(find.text('none (manual symbol)'), findsOneWidget);
    report(8, '${head.id} drawn in the overlay at ${head.originalCenter}, selected, inspector shows manual provenance');

    // 9. In the native model.
    final native = s.engine!.json(0, JsonKind.symbols)['symbols'] as List<dynamic>;
    final n = native.cast<Map<String, dynamic>>().firstWhere((x) => x['id'] == head.id);
    expect(n['origin'], 'manual');
    expect(n['type'], 'notehead');
    expect(n['confidence'], isNull);
    report(9, 'engine symbols JSON contains ${head.id} (origin manual, no confidence)');

    // 10. Staff and stem.
    expect(head.staffIndex, target.staffIndex);
    var stems = relatedOf(head.id, 'notehead_stem');
    if (stems.isEmpty) {
      // Link to an existing stem at the reference stem's place, if there is one.
      final ref = referenceStems[target.id]!;
      final existing = ref.isEmpty
          ? null
          : s.current!.symbols
              .where((x) => x.kind == SymbolKind.stem && (x.originalCenter - ref.first.originalCenter).distance < 0.5 * il)
              .firstOrNull;
      if (existing != null) {
        expect(s.linkSymbols(head.id, existing.id), LinkOutcome.done);
        stems = relatedOf(head.id, 'notehead_stem');
      }
    }
    report(10, 'staff ${head.staffIndex}; stem ${stems.isEmpty ? 'none existing' : stems.single}'
        '${proposedLinks.isNotEmpty ? ' (proposed with the head)' : ''}');

    // 11. Add the missing stem by drawing it.
    if (stems.isEmpty && referenceStems[target.id]!.isNotEmpty) {
      final ref = referenceStems[target.id]!.first;
      await tester.sendKeyEvent(LogicalKeyboardKey.keyS);
      await tester.pump();
      expect(s.correctionTool, CorrectionTool.addStem);
      s.centerOn(ref.originalBounds.inflate(60));
      await tester.pump();
      final b = ref.originalBounds;
      final from = Offset(b.center.dx, b.top + 2), to = Offset(b.center.dx, b.bottom - 2);
      await tester.dragFrom(screenOf(from), screenOf(to) - screenOf(from));
      await h.waitFor(() => s.draft != null && !s.correctionBusy, what: 'stem proposal');
      await tester.pump();
      for (final l in s.draft!.links) {
        if (l.other == head.id) l.enabled = true;
      }
      await h.tap(find.byKey(const ValueKey('draft-confirm')));
      stems = relatedOf(head.id, 'notehead_stem');
      expect(stems, hasLength(1));
      report(11, 'stem ${stems.single} drawn and attached to ${head.id}');
    } else {
      report(11, 'no stem needed (${stems.isEmpty ? 'the head has none in the reference' : 'already attached'})');
    }
    expect(s.corrections.issuesOf(head.id).where((i) => i.isError), isEmpty);

    // 12. Reclassify a symbol (context menu).
    await tester.sendKeyEvent(LogicalKeyboardKey.keyV);
    await tester.pump();
    final wrong = s.current!.symbols.firstWhere((x) =>
        x.kind == SymbolKind.notehead && !x.isManual && x.subtype == 'filled' && (x.center - head.center).distance > 4 * il);
    s.centerOn(wrong.originalBounds.inflate(60));
    await tester.pump();
    await tester.tapAt(screenOf(wrong.originalCenter), buttons: kSecondaryButton);
    await settle();
    await tester.tap(find.byKey(const ValueKey('ctx-class')));
    await settle();
    await tester.tap(find.byKey(const ValueKey('ctx-class-half')));
    await settle();
    expect(s.current!.symbol(wrong.id)!.subtype, 'half');
    report(12, '${wrong.id} reclassified filled → half from the context menu');

    // 13. Delete a false positive (select, Delete key).
    final falsePositive = s.current!.symbols.firstWhere((x) =>
        !x.isManual &&
        x.id != wrong.id &&
        x.kind != SymbolKind.stem &&
        x.kind != SymbolKind.beam &&
        (x.center - head.center).distance > 4 * il &&
        (x.center - wrong.center).distance > 4 * il);
    s.select(falsePositive.id);
    await tester.pump();
    await tester.sendKeyEvent(LogicalKeyboardKey.delete);
    await tester.pump();
    expect(s.current!.symbol(falsePositive.id), isNull);
    report(13, '${falsePositive.id} (${falsePositive.kind.name}) deleted with the Delete key');

    // 14. Undo and redo.
    final transactions = s.corrections.history.length;
    await ctrl(LogicalKeyboardKey.keyZ);
    expect(s.current!.symbol(falsePositive.id), isNotNull);
    await ctrl(LogicalKeyboardKey.keyZ);
    expect(s.current!.symbol(wrong.id)!.subtype, 'filled');
    await ctrl(LogicalKeyboardKey.keyZ, shift: true);
    expect(s.current!.symbol(wrong.id)!.subtype, 'half');
    await ctrl(LogicalKeyboardKey.keyY);
    expect(s.current!.symbol(falsePositive.id), isNull);
    expect(s.corrections.history.length, transactions);
    report(14, 'Ctrl+Z ×2, Ctrl+Shift+Z, Ctrl+Y: $transactions transactions, state restored');

    final corrected = s.current!.symbols.length;
    void expectCorrections(String when) {
      final pr = s.current!;
      final heads = pr.symbols
          .where((x) => x.kind == SymbolKind.notehead && (x.originalCenter - head.originalCenter).distance < 0.4 * il)
          .toList();
      expect(heads, hasLength(1), reason: '$when: exactly one head at the corrected place');
      expect(heads.single.isManual, isTrue, reason: when);
      if (stems.isNotEmpty) expect(relatedOf(heads.single.id, 'notehead_stem'), hasLength(1), reason: when);
      expect(
          pr.symbols.where((x) =>
              x.kind == SymbolKind.notehead && x.subtype == 'half' && (x.originalCenter - wrong.originalCenter).distance < 0.4 * il),
          hasLength(1),
          reason: when);
      expect(
          pr.symbols.where((x) =>
              x.kind == falsePositive.kind && (x.originalCenter - falsePositive.originalCenter).distance < 0.4 * il),
          isEmpty,
          reason: '$when: the deleted detection stays deleted');
    }

    // 15. Save.
    final project = p.join(tmp.path, 'acceptance.nvsproj');
    await h.run(() => s.saveProject(project));
    final saved = jsonDecode(File(project).readAsStringSync()) as Map<String, dynamic>;
    final counts = (((saved['pages'] as List).first as Map)['corrections'] as Map)['counts'] as Map;
    expect(saved['version'], 2);
    report(15, 'project saved (format ${saved['version']}; corrections $counts)');

    // 16. Close and reopen.
    await h.run(() => s.closeDocument());
    expect(s.hasDocument, isFalse);
    final warnings = await h.run(() => s.openProject(project));
    await showPage();
    expect(warnings, isEmpty);
    report(16, 'project closed and reopened');

    // 17. Corrections preserved.
    expect(s.current!.symbols.length, corrected);
    expectCorrections('reopened');
    expect(s.parameters.firstWhere((x) => x.name == 'notehead.min_confidence').value, threshold.toStringAsFixed(3));
    report(17, 'all corrections present after reopening ($corrected symbols)');

    // 18. Export.
    final out = p.join(tmp.path, 'export');
    await h.run(() => s.exportResults(out, [0]));
    final exported = File(p.join(out, 'page-001', 'recognition', 'recognized_symbols.json')).readAsStringSync();
    expect(exported, contains('"${head.id}"'));
    expect(exported, isNot(contains('"${falsePositive.id}"')));
    expect(File(p.join(out, 'page-001', 'recognition', 'manual_corrections.json')).existsSync(), isTrue);
    report(18, 'exported to $out (corrected symbols and manual_corrections.json)');

    // 19. Run recognition again, keeping corrections: once with the same
    // parameters, once with the default threshold (the head is detected again).
    s.setMode(InteractionMode.correction);
    await tester.pump();
    expect(await h.run(() => s.reprocessKeepingCorrections()), isTrue);
    await showPage();
    expect(s.current!.restored, isFalse);
    expectCorrections('reprocessed');
    s.resetParameters();
    expect(s.parameters.firstWhere((x) => x.name == 'notehead.min_confidence').isDefault, isTrue);
    expect(await h.run(() => s.reprocessKeepingCorrections()), isTrue);
    await showPage();
    report(19, 'reprocessed twice keeping corrections (same parameters, then default parameters); '
        '${s.corrections.review.length} review notes');

    // 20. Still valid, not duplicated.
    expectCorrections('reprocessed with default parameters');
    final newHead = s.current!.symbols.firstWhere(
        (x) => x.kind == SymbolKind.notehead && (x.originalCenter - head.originalCenter).distance < 0.4 * il);
    expect(s.corrections.issuesOf(newHead.id).where((i) => i.isError), isEmpty);
    expect(s.corrections.issues.where((i) => i.isError && i.code.startsWith('review')), isEmpty);
    report(20, 'manual head ${newHead.id} unique and valid; the automatic detection at its place was not duplicated');
  });
}
