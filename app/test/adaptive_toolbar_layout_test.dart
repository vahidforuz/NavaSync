// The Edit and Annotate toolbars' automatic presentation and the placement
// of the floating toolbar (pure rules, no widgets).

import 'dart:ui';

import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/ui/editing/toolbar_layout.dart';
import 'package:navasync_app/src/ui/responsive/form_factor.dart';

void main() {
  ToolbarPresentation at(double w, double h) =>
      ToolbarPresentation.of(FormFactor.of(Size(w, h)));

  test('the presentation follows the workspace size, not the platform', () {
    // Phones, portrait and landscape (short), and a narrow split screen.
    expect(at(390, 844), ToolbarPresentation.bottom);
    expect(at(844, 390), ToolbarPresentation.bottom);
    expect(at(599, 1000), ToolbarPresentation.bottom);
    // Tablets, both orientations, and a desktop window made narrow.
    expect(at(600, 900), ToolbarPresentation.floating);
    expect(at(768, 1024), ToolbarPresentation.floating);
    expect(at(1024, 768), ToolbarPresentation.floating);
    expect(at(1199, 800), ToolbarPresentation.floating);
    // Desktop.
    expect(at(1200, 800), ToolbarPresentation.grouped);
    expect(at(1920, 1080), ToolbarPresentation.grouped);
  });

  group('floating toolbar placement', () {
    const pane = Size(900, 700);
    const h = 76.0;

    test('bottom without a selection or with one away from the bottom', () {
      expect(
        FloatingToolbarPlacement.edgeFor(pane: pane, toolbarHeight: h),
        FloatingEdge.bottom,
      );
      expect(
        FloatingToolbarPlacement.edgeFor(
          pane: pane,
          toolbarHeight: h,
          selection: const Rect.fromLTWH(300, 200, 40, 60),
        ),
        FloatingEdge.bottom,
      );
    });

    test('top when the selection would be under it at the bottom', () {
      expect(
        FloatingToolbarPlacement.edgeFor(
          pane: pane,
          toolbarHeight: h,
          selection: const Rect.fromLTWH(300, 620, 40, 50),
        ),
        FloatingEdge.top,
      );
    });

    test('a selection covering both bands: the edge away from its centre', () {
      expect(
        FloatingToolbarPlacement.edgeFor(
          pane: pane,
          toolbarHeight: h,
          selection: const Rect.fromLTWH(0, 20, 900, 640),
        ),
        FloatingEdge.bottom,
      );
      expect(
        FloatingToolbarPlacement.edgeFor(
          pane: pane,
          toolbarHeight: h,
          selection: const Rect.fromLTWH(0, 60, 900, 640),
        ),
        FloatingEdge.top,
      );
    });
  });
}
