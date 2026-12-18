// Responsive layout rules (pure; tested in test/responsive_layout_test.dart).
//
// The layout is chosen from the logical size of the workspace, never from
// the operating system: a narrow desktop window gets the tablet layout and
// a tablet in split-screen gets the mobile one.

import 'dart:math' as math;

import 'package:flutter/widgets.dart' show Size;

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
