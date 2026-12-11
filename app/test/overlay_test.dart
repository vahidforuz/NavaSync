import 'dart:typed_data';

import 'package:flutter/material.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/pipeline.dart';
import 'package:navasync_app/src/models/recognition.dart';
import 'package:navasync_app/src/native/engine.dart';
import 'package:navasync_app/src/state/app_state.dart';

import 'support/fixtures.dart';
import 'support/harness.dart';

/// Luminance of an RGBA pixel.
int lum(RgbaImage img, Offset p) {
  final x = p.dx.round().clamp(0, img.width - 1), y = p.dy.round().clamp(0, img.height - 1);
  final i = (y * img.width + x) * 4;
  final Uint8List px = img.pixels;
  return (px[i] * 299 + px[i + 1] * 587 + px[i + 2] * 114) ~/ 1000;
}

void main() {
  late Fixtures fx;
  setUpAll(() async => fx = await Fixtures.create());

  test('engine coordinates align with engine images in both coordinate spaces', () async {
    final e = NativeEngine.create();
    addTearDown(e.dispose);
    await e.open(fx.singlePage); // rotated by 1.2° and noisy: deskew moves every symbol
    await e.run(0, Stage.rests, RunMode.upTo);
    final pr = pageFromEngineJson(
      index: 0,
      status: e.json(0, JsonKind.status),
      page: e.json(0, JsonKind.page),
      symbols: e.json(0, JsonKind.symbols),
      relationships: e.json(0, JsonKind.relationships),
    );
    final original = await e.image(0, ScoreView.original);
    final processed = await e.image(0, ScoreView.deskewedBinary);
    // Image sizes match the coordinate spaces the overlays are drawn in.
    expect(Size(original.width.toDouble(), original.height.toDouble()), pr.originalSize);
    expect(Size(processed.width.toDouble(), processed.height.toDouble()), pr.processedSize);
    expect(pr.geometry!.skewAngle.abs(), greaterThan(0.5));
    final heads = pr.symbols.where((s) => s.kind == SymbolKind.notehead && s.subtype == 'filled').toList();
    expect(heads.length, greaterThan(20));
    var inkProcessed = 0, inkOriginal = 0;
    for (final h in heads) {
      if (lum(processed, h.center) < 128) inkProcessed++;
      if (lum(original, h.originalCenter) < 128) inkOriginal++;
      // The GUI's mapping of processed points equals the engine's own mapping.
      final mapped = pr.geometry!.toSpace(h.center, CoordinateSpace.original);
      expect((mapped - h.originalCenter).distance, lessThan(1.5), reason: h.id);
    }
    // Filled noteheads are ink at their centre in both images.
    expect(inkProcessed / heads.length, greaterThan(0.95));
    expect(inkOriginal / heads.length, greaterThan(0.9));
    // Staff samples mapped to the original page lie on the original's ink.
    var onInk = 0, total = 0;
    for (final staff in pr.geometry!.staves) {
      for (final line in staff.lines) {
        for (final p in line.points.take(400).toList().asMap().entries.where((e) => e.key % 20 == 0).map((e) => e.value)) {
          total++;
          final q = pr.geometry!.toSpace(p, CoordinateSpace.original);
          // Lines are thin: accept ink within one pixel vertically.
          if ([-1.0, 0.0, 1.0].any((dy) => lum(original, q + Offset(0, dy)) < 140)) onInk++;
        }
      }
    }
    expect(onInk / total, greaterThan(0.8));
  });

  testWidgets('overlays stay aligned with the image under zoom, panning, page and view changes', (tester) async {
    final h = await Harness.start(tester);
    await h.run(() => h.state.openDocument(fx.singlePage));
    await h.idle();
    await h.run(() => h.state.runCurrentPage(Stage.rests, RunMode.upTo));
    await h.idle();
    final s = h.state;
    final sym = s.current!.symbols.firstWhere((x) => x.kind == SymbolKind.notehead);

    Future<void> checkAligned(ScoreView view) async {
      s.setPrimaryView(view);
      await tester.pump();
      await h.waitFor(() => find.byKey(ValueKey('overlay-${view.name}')).evaluate().isNotEmpty, what: view.label);
      final overlayBox = tester.renderObject<RenderBox>(find.byKey(ValueKey('overlay-${view.name}')));
      final image = tester.renderObject<RenderBox>(
          find.descendant(of: find.byType(InteractiveViewer).first, matching: find.byType(RawImage)));
      final center = sym.centerIn(view.space);
      // Same position on screen for the image pixel and the overlay point.
      expect(overlayBox.localToGlobal(center), image.localToGlobal(center));
      expect(overlayBox.size, image.size);
      expect(overlayBox.size, s.spaceSize(0, view.space));
      // And it is where the shared transform puts it.
      final viewer = tester.renderObject<RenderBox>(find.byType(InteractiveViewer).first);
      final expected = viewer.localToGlobal(MatrixUtils.transformPoint(s.transform.value, center));
      expect((overlayBox.localToGlobal(center) - expected).distance, lessThan(0.01));
    }

    await checkAligned(ScoreView.original);
    s.zoomBy(3);
    s.transform.value = s.transform.value.clone()..translateByDouble(-120, -80, 0, 1);
    await tester.pump();
    await checkAligned(ScoreView.original);
    await checkAligned(ScoreView.deskewedBinary);
    await checkAligned(ScoreView.staffRemoved);
    // Window resize.
    await tester.binding.setSurfaceSize(const Size(1200, 800));
    await tester.pump();
    await checkAligned(ScoreView.deskewed);
    // Side-by-side panes share the transform.
    s.setSideBySide(true);
    s.setSecondaryView(ScoreView.binary);
    await tester.pump();
    await h.waitFor(() => find.byType(InteractiveViewer).evaluate().length == 2, what: 'two panes');
    final viewers = find.byType(InteractiveViewer);
    expect(tester.widget<InteractiveViewer>(viewers.at(0)).transformationController,
        same(tester.widget<InteractiveViewer>(viewers.at(1)).transformationController));
    // Layer toggles and opacity.
    s.setOverlay(OverlayLayer.noteheads, false);
    expect(s.visibleSymbols.any((x) => x.kind == SymbolKind.notehead), isFalse);
    s.setOverlayOpacity(0.3);
    await tester.pump();
    expect(s.overlayOpacity, 0.3);
  });
}
