// Adjusting a proposed symbol box with the mouse at normal zoom, and the
// mouse-only path to a proposal followed by Enter.

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/pipeline.dart';
import 'package:navasync_app/src/models/recognition.dart';
import 'package:navasync_app/src/state/app_state.dart';
import 'package:navasync_app/src/state/correction.dart';
import 'package:navasync_app/src/ui/interaction.dart';

import 'support/fixtures.dart';
import 'support/harness.dart';

void main() {
  late Fixtures fx;
  setUpAll(() async => fx = await Fixtures.create());

  group('box handles', () {
    test('the middle of a small box moves it', () {
      // A notehead at 77 % zoom: 17 × 12 screen px; tolerance 7 screen px.
      const r = Rect.fromLTWH(0, 0, 22, 15);
      const tol = 7 / 0.77;
      expect(hitHandle(r, r.center, tol), BoxHandle.move);
      expect(hitHandle(r, r.center + const Offset(4, 2), tol), BoxHandle.move);
      expect(hitHandle(r, const Offset(1, 1), tol), BoxHandle.move);
      // Corners and edges are still grabbed just outside it.
      expect(hitHandle(r, const Offset(-2, -2), tol), BoxHandle.tl);
      expect(hitHandle(r, const Offset(24, 17), tol), BoxHandle.br);
      expect(hitHandle(r, const Offset(11, -3), tol), BoxHandle.t);
      expect(hitHandle(r, const Offset(60, 60), tol), isNull);
    });

    test('large boxes keep their edge handles', () {
      const r = Rect.fromLTWH(0, 0, 200, 100);
      expect(hitHandle(r, const Offset(100, 2), 7), BoxHandle.t);
      expect(hitHandle(r, const Offset(198, 50), 7), BoxHandle.r);
      expect(hitHandle(r, const Offset(100, 50), 7), BoxHandle.move);
    });

    test('a resize never collapses the box', () {
      const r = Rect.fromLTWH(0, 0, 22, 15);
      final out = applyHandle(r, BoxHandle.t, const Offset(0, 14));
      expect(out.height, greaterThanOrEqualTo(minBoxSide));
      expect(applyHandle(r, BoxHandle.move, const Offset(5, 3)), r.shift(const Offset(5, 3)));
    });
  });

  testWidgets('mouse path: Correct button, notehead tool, click, drag the box, Enter', (tester) async {
    final h = await Harness.start(tester, size: const Size(1600, 1000));
    final s = h.state;
    await h.run(() => s.openDocument(fx.singlePage));
    await h.idle();
    await h.run(() => s.runCurrentPage(Stage.rests, RunMode.upTo));
    await h.idle();
    await h.waitFor(() => find.byKey(const ValueKey('interaction-original')).evaluate().isNotEmpty, what: 'page');
    Offset screenOf(Offset imagePoint) =>
        tester.renderObject<RenderBox>(find.byKey(const ValueKey('interaction-original'))).localToGlobal(imagePoint);

    final head = s.current!.symbols.firstWhere((x) => x.kind == SymbolKind.notehead && x.subtype == 'filled');
    // Only the mouse: the toolbar's Correct button, then the notehead tool.
    await h.tap(find.byKey(const ValueKey('tb-correct')));
    expect(s.correcting, isTrue);
    expect(s.applyCorrection('Simulate a missed head', [
      {'op': 'delete', 'id': head.id}
    ]), isNotNull);
    await h.tap(find.byKey(const ValueKey('ct-addNotehead')));
    expect(s.correctionTool, CorrectionTool.addNotehead);
    s.centerOn(head.originalBounds.inflate(200));
    s.zoomBy(0.77 / s.zoom);
    // The head left of the centre, where a panel on the left would hide it.
    s.centerOn(head.originalBounds.shift(const Offset(250, 0)));
    await tester.pump();
    await tester.tapAt(screenOf(head.originalCenter));
    await h.waitFor(() => s.draft != null && !s.correctionBusy, what: 'proposal');
    await tester.pump();
    final before = s.draft!.bounds;
    // The panel is placed away from the box: it does not cover it.
    final g0 = s.current!.geometry!;
    final boxOnScreen = Rect.fromPoints(screenOf(g0.toSpace(before.topLeft, CoordinateSpace.original)),
        screenOf(g0.toSpace(before.bottomRight, CoordinateSpace.original)));
    expect(find.byKey(const ValueKey('panel-right')), findsOneWidget);
    expect(tester.getRect(find.byKey(const ValueKey('draft-panel'))).overlaps(boxOnScreen.inflate(8)), isFalse);

    // Dragging from the middle of the (small) box moves it; its size stays.
    final g = s.current!.geometry!;
    final mid = g.toSpace(before.center, CoordinateSpace.original);
    await tester.dragFrom(screenOf(mid), const Offset(8, 0) * s.zoom);
    await tester.pump();
    final after = s.draft!.bounds;
    expect(after.size.width, closeTo(before.width, 1));
    expect(after.size.height, closeTo(before.height, 1));
    expect(after.center.dx - before.center.dx, closeTo(8, 2));
    // Back again, then add with Enter (focus was never taken by a control).
    await tester.dragFrom(screenOf(g.toSpace(after.center, CoordinateSpace.original)), const Offset(-8, 0) * s.zoom);
    await tester.pump();
    await tester.sendKeyEvent(LogicalKeyboardKey.enter);
    await tester.pump();
    expect(s.draft, isNull, reason: 'Enter adds the proposal');
    expect(s.current!.symbols.where((x) => x.isManual && x.kind == SymbolKind.notehead), hasLength(1));
  });
}
