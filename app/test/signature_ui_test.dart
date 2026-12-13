// Step 13 in the application, through the real engine (no mocks): the
// pipeline row, key/time signature and context overlays, selection, the
// signature and context inspectors, the signature dialog, corrections with
// undo/redo, project persistence, reprocessing and exports.

import 'dart:convert';
import 'dart:io';

import 'package:flutter/material.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/pipeline.dart';
import 'package:navasync_app/src/models/recognition.dart';
import 'package:navasync_app/src/models/signatures.dart';
import 'package:navasync_app/src/state/app_state.dart';
import 'package:navasync_app/src/state/correction.dart';
import 'package:navasync_app/src/ui/overlay_controls.dart';
import 'package:path/path.dart' as p;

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

  testWidgets('corrections: dialog, undo/redo, delete, verify, add; persistence, reprocessing, export',
      (tester) async {
    final h = await ready(tester);
    final s = h.state;
    s.setMode(InteractionMode.correction);
    await tester.pump();
    var sig = s.current!.signatures!;
    final t = sig.times.firstWhere((x) => x.numerator != null);
    final staff = staffIndexOf(t.staffId);

    // Edit through the dialog: 3/4 replaces the reading.
    s.selectSignature(t.id);
    await tester.pump();
    await h.tap(find.byKey(const ValueKey('ct-sig-edit')));
    await settle(tester);
    expect(find.byKey(const ValueKey('signature-dialog')), findsOneWidget);
    await tester.enterText(find.byKey(const ValueKey('sig-numerator')), '3');
    await tester.enterText(find.byKey(const ValueKey('sig-denominator')), '4');
    await tester.pump();
    await tester.tap(find.byKey(const ValueKey('sig-save')));
    await settle(tester);
    sig = s.current!.signatures!;
    final fixed = sig.times.firstWhere((x) => x.replaces.contains(t.id));
    expect(fixed.numerator, 3);
    expect(fixed.denominator, 4);
    expect(fixed.provenance, 'manual');
    expect(s.selectedSignature, fixed.id);
    expect(
        sig.contexts.where((c) => staffIndexOf(c.staffId) == staff && c.timeSource == 'P1:${fixed.id}').every(
            (c) => c.numerator == 3 && c.denominator == 4 && c.timeProvenance == 'manual'),
        isTrue);
    expect(sig.contexts.any((c) => c.timeSource == 'P1:${fixed.id}'), isTrue);

    // Undo and redo are atomic with the context.
    s.undoCorrection();
    expect(s.current!.signatures!.time(t.id)?.numerator, t.numerator);
    expect(s.current!.signatures!.contexts.any((c) => c.timeSource == 'P1:${fixed.id}'), isFalse);
    s.redoCorrection();
    expect(s.current!.signatures!.time(fixed.id)?.numerator, 3);

    // Delete an automatic key signature (tombstone) and verify another.
    final keys = s.current!.signatures!.keys.where((x) => !x.implicit).toList();
    expect(s.deleteSignature(keys[0].id), isTrue);
    sig = s.current!.signatures!;
    expect(sig.key(keys[0].id), isNull);
    expect(sig.deleted.where((d) => d.isKey && d.replaces.contains(keys[0].id)), hasLength(1));
    expect(s.verifySignature(keys[1].id), isTrue);
    sig = s.current!.signatures!;
    final verified = sig.keys.firstWhere((x) => x.replaces.contains(keys[1].id));
    expect(verified.provenance, 'verified');
    expect(verified.fifths, keys[1].fifths);

    // Add: localized recognition in a drawn region on an empty place gives
    // "unknown" (never a default meter); the user enters 2/4.
    final st = s.current!.geometry!.staves.last.bounds;
    final region = Rect.fromLTWH(st.right - 60, st.top, 24, st.height);
    final proposal = await h.run(() => s.proposeSignature(false, region, CoordinateSpace.processed));
    expect(proposal, isNotNull);
    final (edit, _) = proposal!;
    expect(edit.unknown, isTrue);
    edit
      ..unknown = false
      ..numerator = 2
      ..denominator = 4;
    expect(s.saveSignature(edit), isTrue);
    expect(s.current!.signatures!.times.where((x) => x.numerator == 2 && x.provenance == 'manual'), hasLength(1));
    // Invalid values are refused by the engine; nothing changes.
    final before = s.current!.signatures!.times.length;
    final bad = SignatureEdit(isKey: false, staffIndex: staff, bounds: region, numerator: 0, denominator: 4);
    expect(s.saveSignature(bad), isFalse);
    expect(s.current!.signatures!.times.length, before);

    // Save: the corrections and the shown results are in the project.
    final path = p.join(tmp.path, 'signatures.nvsproj');
    await h.run(() => s.saveProject(path));
    final json = jsonDecode(File(path).readAsStringSync()) as Map<String, dynamic>;
    final page = (json['pages'] as List).first as Map<String, dynamic>;
    expect(jsonEncode(page['corrections']), contains('time_signature'));
    expect(jsonEncode(page['corrections']), contains('key_signature'));
    expect((page['signatures'] as Map).keys, containsAll(signatureBundleKeys));

    // Export: corrected signatures and context.
    final out = p.join(tmp.path, 'export');
    await h.run(() => s.exportResults(out, [0]));
    final times = File(p.join(out, 'page-001', 'recognition', 'recognized_time_signatures.json')).readAsStringSync();
    expect(times, contains('"manual"'));
    expect(File(p.join(out, 'page-001', 'recognition', 'musical_context.json')).existsSync(), isTrue);

    // Reopen: restored (read-only) results show the corrected signatures...
    await h.run(() => s.closeDocument());
    final warnings = await h.run(() => s.openProject(path));
    await h.idle();
    expect(warnings, isEmpty);
    expect(s.current!.restored, isTrue);
    expect(s.current!.signatures!.time(fixed.id)?.numerator, 3);
    // ...and reprocessing re-applies the corrections to the new result.
    expect(await h.run(() => s.reprocessKeepingCorrections()), isTrue);
    await h.idle();
    sig = s.current!.signatures!;
    expect(s.current!.restored, isFalse);
    expect(sig.times.where((x) => x.numerator == 3 && x.provenance == 'manual'), hasLength(1));
    expect(sig.key(keys[0].id), isNull, reason: 'a deleted signature does not come back');
    expect(sig.keys.where((x) => x.replaces.contains(keys[1].id) && x.provenance == 'verified'), hasLength(1));
    expect(sig.times.where((x) => x.replaces.contains(t.id)).length, 1, reason: 'no duplicate');
  });
}
