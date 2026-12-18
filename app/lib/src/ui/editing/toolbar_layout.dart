// Which presentation the Edit and Annotate toolbars use, and where a
// floating toolbar goes. Pure rules (tested in
// test/adaptive_toolbar_layout_test.dart).
//
// The presentation follows the workspace's form factor, which comes from
// its logical size (FormFactor.of: LayoutBuilder in the workspace), never
// from the operating system: resizing a desktop window, rotating a tablet
// or using split screen switches it automatically.

import 'dart:ui' show Rect, Size;

import '../responsive/form_factor.dart';

enum ToolbarPresentation {
  /// Desktop (1200 and wider): one row of coloured grouped buttons with
  /// dropdown menus.
  grouped,

  /// Tablets (600 to 1199): a floating, contextual toolbar.
  floating,

  /// Phones (below 600, and short landscape phones): a bottom toolbar of
  /// categories with an expandable panel.
  bottom;

  static ToolbarPresentation of(FormFactor f) => switch (f) {
    FormFactor.desktop => grouped,
    FormFactor.tablet => floating,
    FormFactor.mobile => bottom,
  };
}

/// Where a floating toolbar sits in its pane.
enum FloatingEdge { top, bottom }

abstract final class FloatingToolbarPlacement {
  /// Margin between the toolbar and the pane's edge.
  static const double margin = 12;

  /// The edge for a toolbar of [toolbarHeight] in a pane of [pane] size, so
  /// that it does not cover [selection] (the selected objects' bounds on
  /// screen, pane coordinates; null: nothing selected). The bottom edge is
  /// the default (in reach of the thumb); the top edge is used when the
  /// selection would be under the toolbar there and is free at the top.
  static FloatingEdge edgeFor({
    required Size pane,
    required double toolbarHeight,
    Rect? selection,
  }) {
    if (selection == null) return FloatingEdge.bottom;
    final bottomBand = Rect.fromLTRB(
      0,
      pane.height - toolbarHeight - 2 * margin,
      pane.width,
      pane.height,
    );
    if (!selection.overlaps(bottomBand)) return FloatingEdge.bottom;
    final topBand = Rect.fromLTRB(0, 0, pane.width, toolbarHeight + 2 * margin);
    if (!selection.overlaps(topBand)) return FloatingEdge.top;
    // Covered either way: keep it where the selection's centre is not.
    return selection.center.dy > pane.height / 2
        ? FloatingEdge.top
        : FloatingEdge.bottom;
  }
}
