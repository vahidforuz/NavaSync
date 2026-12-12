// Manual addition of stems, beams, flags, clefs and rests (correction mode).
// Each test removes automatic detections through the engine (as if the
// recogniser had missed them) and adds them back with the tools.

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

  Set<String> related(AppState s, String id, String kind) => {
        for (final r in s.current!.relationshipsOf(id))
          if (r.kind == kind) r.from == id ? r.to : r.from
      };

  /// Deletes [id] through the engine (a "missed" detection).
  void miss(AppState s, String id) {
    expect(s.applyCorrection('Simulate a miss', [
      {'op': 'delete', 'id': id}
    ]), isNotNull);
  }

  Future<void> proposal(Harness h) =>
      h.waitFor(() => h.state.draft != null && !h.state.correctionBusy, what: 'proposal');

  RecognizedSymbol manualOf(AppState s, SymbolKind kind) =>
      s.current!.symbols.singleWhere((x) => x.isManual && x.kind == kind);

  testWidgets('a stem drawn roughly snaps to the ink and links its noteheads', (tester) async {
    final h = await ready(tester);
    final s = h.state;
    final stem = s.current!.symbols.firstWhere((x) =>
        x.kind == SymbolKind.stem && x.subtype != 'unknown' && related(s, x.id, 'notehead_stem').isNotEmpty);
    final heads = related(s, stem.id, 'notehead_stem');
    miss(s, stem.id);
    await tester.sendKeyEvent(LogicalKeyboardKey.keyS);
    await tester.pump();
    expect(s.correctionTool, CorrectionTool.addStem);
    expect(find.byKey(const ValueKey('snap-to-ink')), findsOneWidget);
    s.centerOn(stem.originalBounds.inflate(40));
    await tester.pump();
    // Drag a little to the right of the stem, over its middle half.
    final b = stem.originalBounds;
    final from = Offset(b.center.dx + 4, b.top + b.height * 0.25), to = Offset(b.center.dx + 3, b.top + b.height * 0.75);
    await tester.dragFrom(screenOf(tester, from), screenOf(tester, to) - screenOf(tester, from));
    await proposal(h);
    final d = s.draft!;
    expect(d.kind, SymbolKind.stem);
    expect(d.method, 'ink', reason: d.message);
    expect((d.bounds.center.dx - stem.center.dx).abs(), lessThanOrEqualTo(2));
    expect(d.subtype, stem.subtype);
    expect({for (final l in d.links) l.other}, heads);
    expect(find.byKey(ValueKey('draft-link-${heads.first}')), findsOneWidget);
    await h.tap(find.byKey(const ValueKey('draft-confirm')));
    final added = manualOf(s, SymbolKind.stem);
    expect(related(s, added.id, 'notehead_stem'), heads);
    expect(added.hasConfidence, isFalse);
    expect(s.corrections.issuesOf(added.id).where((i) => i.isError), isEmpty);

    // Without snapping, the stem is placed exactly as drawn; a link can be
    // left out.
    await h.tap(find.byKey(const ValueKey('snap-to-ink')));
    expect(s.snapToInk, isFalse);
    final p0 = Offset(b.left - 30, b.top), p1 = Offset(b.left - 30, b.bottom);
    await tester.dragFrom(screenOf(tester, p0), screenOf(tester, p1) - screenOf(tester, p0));
    await proposal(h);
    expect(s.draft!.method, 'manual');
    s.updateDraft((x) {
      for (final l in x.links) {
        l.enabled = false;
      }
    });
    expect(s.confirmDraft(), isNotNull);
    expect(s.current!.symbols.where((x) => x.isManual && x.kind == SymbolKind.stem), hasLength(2));
    // One undo removes the stem with its relationships.
    s.undoCorrection();
    s.undoCorrection();
    expect(s.current!.symbols.where((x) => x.isManual), isEmpty);
    expect(s.current!.symbol(stem.id), isNull);
  });

  testWidgets('a beam is rebuilt from the stems chosen by clicking them', (tester) async {
    final h = await ready(tester);
    final s = h.state;
    final beam = s.current!.symbols.firstWhere(
        (x) => x.kind == SymbolKind.beam && x.subtype == 'full' && related(s, x.id, 'beam_stem').length >= 2);
    final stems = related(s, beam.id, 'beam_stem');
    miss(s, beam.id);
    await tester.sendKeyEvent(LogicalKeyboardKey.keyB);
    await tester.pump();
    s.clearSelection();
    s.centerOn(beam.originalBounds.inflate(60));
    await tester.pump();
    for (final id in stems) {
      final st = s.current!.symbol(id)!;
      await tester.tapAt(screenOf(tester, st.originalCenter));
      await tester.pump();
    }
    expect(s.selectedStems.toSet(), stems);
    expect(find.text('Beam the selected stems (${stems.length})'), findsOneWidget);
    await h.tap(find.byKey(const ValueKey('beam-from-stems')));
    await proposal(h);
    final d = s.draft!;
    expect(d.kind, SymbolKind.beam);
    expect(d.subtype, 'full');
    expect(d.level, (beam.attributes['level'] ?? 1).round());
    expect({for (final l in d.links) l.other}, stems);
    expect(find.byKey(const ValueKey('draft-level')), findsOneWidget);
    await tester.sendKeyEvent(LogicalKeyboardKey.enter);
    await tester.pump();
    final added = manualOf(s, SymbolKind.beam);
    expect(related(s, added.id, 'beam_stem'), stems);
    expect((added.center - beam.center).distance, lessThan(12));
  });

  testWidgets('a flag is placed by clicking the free end of its stem', (tester) async {
    final h = await ready(tester);
    final s = h.state;
    final flag = s.current!.symbols.firstWhere((x) => x.kind == SymbolKind.flag && related(s, x.id, 'flag_stem').length == 1);
    final stem = s.current!.symbol(related(s, flag.id, 'flag_stem').single)!;
    miss(s, flag.id);
    s.setCorrectionTool(CorrectionTool.addFlag);
    s.centerOn(flag.originalBounds.inflate(60));
    await tester.pump();
    final up = stem.subtype != 'down';
    final freeEnd = Offset(stem.originalCenter.dx, up ? stem.originalBounds.top + 2 : stem.originalBounds.bottom - 2);
    await tester.tapAt(screenOf(tester, freeEnd));
    await proposal(h);
    final d = s.draft!;
    expect(d.kind, SymbolKind.flag);
    expect(d.anchor, stem.id);
    expect(d.duplicates, isEmpty);
    // A different count re-places it through the engine.
    s.setDraftSubtype('double');
    await proposal(h);
    expect(s.draft!.subtype, 'double');
    expect(s.draft!.anchor, stem.id);
    s.setDraftSubtype(flag.subtype);
    await proposal(h);
    expect(s.confirmDraft(), isNotNull);
    final added = manualOf(s, SymbolKind.flag);
    expect(added.subtype, flag.subtype);
    expect(related(s, added.id, 'flag_stem'), {stem.id});
    expect(added.attributes['count'], const ['single', 'double', 'triple', 'quadruple'].indexOf(flag.subtype) + 1);
  });

  testWidgets('a rest box is classified by the engine; a clef class is chosen by hand', (tester) async {
    final h = await ready(tester);
    final s = h.state;
    // Rest: removed, then a box drawn around it is recognised again.
    final x = s.current!.symbols.firstWhere((y) => y.kind == SymbolKind.rest && y.subtype != 'unknown');
    miss(s, x.id);
    await tester.sendKeyEvent(LogicalKeyboardKey.keyR);
    await tester.pump();
    expect(s.correctionTool, CorrectionTool.addRest);
    s.centerOn(x.originalBounds.inflate(80));
    await tester.pump();
    // A click only explains what to do.
    await tester.tapAt(screenOf(tester, x.originalCenter));
    await tester.pump();
    expect(s.draft, isNull);
    expect(s.correctionMessage, contains('Drag a box'));
    final r = x.originalBounds.inflate(2);
    await tester.dragFrom(screenOf(tester, r.topLeft), screenOf(tester, r.bottomRight) - screenOf(tester, r.topLeft));
    await proposal(h);
    expect(s.draft!.kind, SymbolKind.rest);
    expect(s.draft!.subtype, x.subtype, reason: s.draft!.message);
    expect(s.draft!.method, 'detector');
    expect(s.draft!.staffIndex, x.staffIndex);
    await h.tap(find.byKey(const ValueKey('draft-confirm')));
    final rest = manualOf(s, SymbolKind.rest);
    expect(rest.subtype, x.subtype);
    expect(rest.attributes['staff_step'], closeTo(x.attributes['staff_step']!, 0.3));

    // Clef: a box at the start of a staff. The class is the user's choice;
    // the engine derives the reference line from it.
    final geometry = s.current!.geometry!;
    final staff = geometry.staves[1];
    final il = staff.interline;
    final box = Rect.fromLTWH(staff.bounds.left + 0.3 * il, staff.bounds.top - 0.8 * il, 2.2 * il, staff.bounds.height + 1.6 * il);
    final orig = Rect.fromCenter(
        center: geometry.toSpace(box.center, CoordinateSpace.original), width: box.width, height: box.height);
    await tester.sendKeyEvent(LogicalKeyboardKey.keyC);
    await tester.pump();
    s.centerOn(orig.inflate(80));
    await tester.pump();
    await tester.dragFrom(screenOf(tester, orig.topLeft), screenOf(tester, orig.bottomRight) - screenOf(tester, orig.topLeft));
    await proposal(h);
    expect(s.draft!.kind, SymbolKind.clef);
    expect(s.draft!.staffIndex, staff.index);
    expect(s.draft!.subtypes, containsAll(['treble', 'bass', 'alto', 'tenor']));
    s.setDraftSubtype('bass');
    await tester.pump();
    expect(s.confirmDraft(), isNotNull);
    final clef = manualOf(s, SymbolKind.clef);
    expect(clef.subtype, 'bass');
    expect(clef.staffIndex, staff.index);
    expect(clef.attributes['reference_line'], 4);
    expect(clef.attributes['change'], 0);
    // Changing the class later re-derives the reference.
    expect(s.applyCorrection('Change class', [
      {'op': 'update', 'id': clef.id, 'subtype': 'treble'}
    ]), isNotNull);
    expect(s.current!.symbol(clef.id)!.attributes['reference_line'], 2);
  });
}
