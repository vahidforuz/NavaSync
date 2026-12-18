// Responsive layout rules (pure; tested in test/responsive_layout_test.dart).
//
// The layout is chosen from the logical size of the workspace, never from
// the operating system: a narrow desktop window gets the tablet layout and
// a tablet in split-screen gets the mobile one.

import 'dart:math' as math;

import 'package:flutter/widgets.dart' show Axis, Size;

import '../../state/preview_controller.dart' show ScoreMode;
import '../../state/annotations.dart' show ScoreInteractionMode;

enum FormFactor {
  mobile,
  tablet,
  desktop;

  /// Below this width: mobile.
  static const double mobileMaxWidth = 600;

  /// From this width: desktop.
  static const double desktopMinWidth = 1200;

  /// A landscape phone (e.g. 844 × 390) is short, not wide: it keeps the
  /// one-handed mobile layout so the score is not squeezed between bars.
  static const double shortHeight = 480;
  static const double shortMaxWidth = 960;

  static FormFactor of(Size size) {
    if (size.width < mobileMaxWidth) return mobile;
    if (size.height < shortHeight && size.width < shortMaxWidth) return mobile;
    if (size.width < desktopMinWidth) return tablet;
    return desktop;
  }

  /// Touch first: large targets, drawers and sheets instead of panels.
  bool get touchFirst => this != desktop;

  /// Minimum interactive size (Material guideline for touch: 48).
  double get minTarget => touchFirst ? 48 : 32;

  String get label => switch (this) {
    mobile => 'Mobile',
    tablet => 'Tablet',
    desktop => 'Desktop',
  };
}

/// Layout decisions shared by the three shells.
abstract final class ResponsivePolicy {
  /// The score keeps at least this share of the width on desktop.
  static const double minScoreShare = 0.45;
  static const double minScoreWidth = 360;
  static const double minLeft = 180, minRight = 220;

  /// Side panel widths that fit [available], shrinking both proportionally
  /// (not below their minimum) so the score keeps its share. A panel that
  /// is hidden has width 0. If even the minimums do not fit, the right
  /// panel is dropped first, then the left one (returned as 0).
  static ({double left, double right}) fitSidePanels({
    required double available,
    required double left,
    required double right,
    required bool leftVisible,
    required bool rightVisible,
  }) {
    var l = leftVisible ? left : 0.0;
    var r = rightVisible ? right : 0.0;
    final score = math.max(minScoreWidth, available * minScoreShare);
    final room = available - score;
    if (l + r <= room) return (left: l, right: r);
    final minL = leftVisible ? minLeft : 0.0;
    final minR = rightVisible ? minRight : 0.0;
    if (minL + minR <= room) {
      // Shrink the part above the minimums proportionally.
      final extra = l + r - minL - minR;
      final keep = room - minL - minR;
      final f = extra <= 0 ? 0.0 : keep / extra;
      return (left: minL + (l - minL) * f, right: minR + (r - minR) * f);
    }
    if (minL <= room && leftVisible) return (left: minL, right: 0);
    if (minR <= room && rightVisible) return (left: 0, right: minR);
    return (left: 0, right: 0);
  }

  /// The technical bottom panel (progress, log, warnings, errors,
  /// statistics): shown when the user opened it, and automatically while a
  /// recognition runs, never in full-screen reading.
  static bool showBottomPanel({
    required bool visible,
    required bool running,
    required bool focusMode,
  }) => !focusMode && (visible || running);

  /// Edit mode works on the digital score: when one exists and another view
  /// is shown, switch to it. Returns null when the view stays.
  static ScoreMode? viewForInteraction(
    ScoreInteractionMode mode, {
    required ScoreMode current,
    required bool hasDigitalScore,
  }) {
    if (mode != ScoreInteractionMode.edit || !hasDigitalScore) return null;
    return current == ScoreMode.digital ? null : ScoreMode.digital;
  }

  /// Which history the shell's Undo/Redo buttons act on.
  static UndoTarget undoTarget({
    required ScoreInteractionMode mode,
    required bool correcting,
  }) {
    if (mode == ScoreInteractionMode.annotate) return UndoTarget.annotations;
    if (correcting) return UndoTarget.recognition;
    if (mode == ScoreInteractionMode.edit) return UndoTarget.music;
    return UndoTarget.none;
  }

  /// The side music inspector next to the digital score in Edit mode needs
  /// width; narrower panes use the contextual bar and a sheet instead.
  static bool sideMusicInspector(FormFactor f, double paneWidth) =>
      f == FormFactor.desktop || (f == FormFactor.tablet && paneWidth >= 900);
}

enum UndoTarget { none, music, recognition, annotations }

/// The four workspace modes of the touch layouts. Read, Edit and Annotate
/// are the shared [ScoreInteractionMode]s; Practice is reading with the
/// metronome open (no separate state: playback, zoom and selection are the
/// same in every mode).
enum WorkspaceMode {
  read('Read'),
  edit('Edit'),
  annotate('Annotate'),
  practice('Practice');

  const WorkspaceMode(this.label);
  final String label;

  static WorkspaceMode of({
    required ScoreInteractionMode interaction,
    required bool metronomeOpen,
  }) => switch (interaction) {
    ScoreInteractionMode.edit => edit,
    ScoreInteractionMode.annotate => annotate,
    ScoreInteractionMode.read => metronomeOpen ? practice : read,
  };

  /// The score interaction of this mode.
  ScoreInteractionMode get interaction => switch (this) {
    edit => ScoreInteractionMode.edit,
    annotate => ScoreInteractionMode.annotate,
    read || practice => ScoreInteractionMode.read,
  };

  /// Whether the metronome panel is open in this mode. Leaving Practice
  /// closes the panel but never stops a running metronome.
  bool get metronomeOpen => this == practice;

  /// Side panels (pages, inspector) stay closed by default in Read and
  /// Practice: the score comes first.
  bool get sidePanelsByDefault => this == edit;
}

/// Touch layouts: one-handed phone, tablet in portrait, tablet in landscape
/// (navigation rail and inline side panels).
enum TouchLayout {
  phone,
  tabletPortrait,
  tabletLandscape;

  /// Landscape tablets from this width get the navigation rail.
  static const double railMinWidth = 900;

  static TouchLayout of(Size size) {
    final form = FormFactor.of(size);
    if (form == FormFactor.mobile) return phone;
    if (size.width >= railMinWidth && size.width > size.height) {
      return tabletLandscape;
    }
    return tabletPortrait;
  }

  bool get isPhone => this == phone;
  bool get usesRail => this == tabletLandscape;
}

/// Touch-layout decisions (pure; tested in test/responsive_layout_test.dart).
abstract final class TouchPolicy {
  /// Width of an inline side panel on a landscape tablet, or 0 when the
  /// score would keep less than [ResponsivePolicy.minScoreWidth] + 200.
  static double inlinePanelWidth(double available, {required int panels}) {
    if (panels <= 0) return 0;
    final w = (available * 0.28).clamp(260.0, 360.0);
    final score = available - w * panels;
    return score >= ResponsivePolicy.minScoreWidth + 200 ? w : 0;
  }

  /// Side by side: two panes next to each other only where both keep a
  /// readable width; a portrait phone stacks them.
  static Axis sideBySideAxis(Size pane) =>
      pane.width < 600 && pane.height > pane.width
      ? Axis.vertical
      : Axis.horizontal;

  /// Read mode on touch: a tap on the score shows or hides the controls
  /// (full-screen reading), only in the views where a tap does nothing
  /// else (the original page and the digital score).
  static bool tapTogglesChrome({
    required WorkspaceMode mode,
    required ScoreMode view,
    required bool correcting,
  }) =>
      mode == WorkspaceMode.read &&
      !correcting &&
      (view == ScoreMode.original || view == ScoreMode.digital);
}
