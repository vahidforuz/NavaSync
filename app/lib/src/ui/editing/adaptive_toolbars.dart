// The Edit and Annotate toolbars choose their presentation automatically
// from the workspace's form factor (no setting): grouped on the desktop,
// floating on tablets, a bottom toolbar on phones (toolbar_layout.dart).
//
// Each presentation has its place in the layout, so the hosts ask for the
// toolbar of their slot and get it only when that slot is the right one:
//  - paneTop:      above a score pane (desktop grouped row);
//  - paneOverlay:  floating over the digital score pane (tablet Edit, kept
//                  away from the selection);
//  - areaOverlay:  floating over the score area (tablet Annotate, also on
//                  the scanned page);
//  - areaBottom:   below the score area (phone Edit and Annotate).
// All presentations call the same commands (tool_groups.dart), so changing
// the layout keeps the tool, selection, ink, history and document.

import 'package:flutter/material.dart';

import '../../models/annotations.dart';
import '../../state/annotations.dart';
import '../../state/app_state.dart';
import '../responsive/responsive_scope.dart';
import 'bottom_toolbars.dart';
import 'floating_toolbars.dart';
import 'grouped_toolbars.dart';
import 'toolbar_layout.dart';

export 'toolbar_layout.dart';

enum ToolbarSlot { paneTop, paneOverlay, areaOverlay, areaBottom }

extension ToolbarSlots on ToolbarPresentation {
  ToolbarSlot get editSlot => switch (this) {
    ToolbarPresentation.grouped => ToolbarSlot.paneTop,
    ToolbarPresentation.floating => ToolbarSlot.paneOverlay,
    ToolbarPresentation.bottom => ToolbarSlot.areaBottom,
  };

  ToolbarSlot get annotateSlot => switch (this) {
    ToolbarPresentation.grouped => ToolbarSlot.paneTop,
    ToolbarPresentation.floating => ToolbarSlot.areaOverlay,
    ToolbarPresentation.bottom => ToolbarSlot.areaBottom,
  };
}

ToolbarPresentation toolbarPresentationOf(BuildContext context) =>
    ToolbarPresentation.of(ResponsiveScope.of(context));

/// The editing toolbar for [slot], or null when this layout puts it
/// elsewhere (or there is nothing to edit).
class AdaptiveEditToolbar {
  const AdaptiveEditToolbar._();

  /// Music can be edited: Edit mode on a rendered digital score.
  static bool active(AppState s) =>
      s.canEditMusic &&
      s.preview.result != null &&
      s.annotations.mode == ScoreInteractionMode.edit;

  static Widget? forSlot(BuildContext context, AppState s, ToolbarSlot slot) {
    if (!active(s)) return null;
    final p = toolbarPresentationOf(context);
    if (p.editSlot != slot) return null;
    return switch (p) {
      // The desktop row also carries the mode selector: DesktopModeToolbar.
      ToolbarPresentation.grouped => null,
      ToolbarPresentation.floating => FloatingEditToolbar(state: s),
      ToolbarPresentation.bottom => BottomEditToolbar(state: s),
    };
  }
}

/// The annotation toolbar for [slot], or null.
class AdaptiveAnnotationToolbar {
  const AdaptiveAnnotationToolbar._();

  static Widget? forSlot(
    BuildContext context,
    AnnotationController c,
    ToolbarSlot slot, {
    List<ScoreAnnotation> unresolved = const [],
  }) {
    if (c.mode != ScoreInteractionMode.annotate) return null;
    final p = toolbarPresentationOf(context);
    if (p.annotateSlot != slot) return null;
    return switch (p) {
      ToolbarPresentation.grouped => null,
      ToolbarPresentation.floating => FloatingAnnotationToolbar(
        controller: c,
        unresolved: unresolved,
      ),
      ToolbarPresentation.bottom => BottomAnnotationToolbar(
        controller: c,
        unresolved: unresolved,
      ),
    };
  }
}

/// The desktop row above a score pane (mode selector and grouped tools),
/// only in the grouped presentation.
Widget? desktopModeToolbar(
  BuildContext context,
  AppState s, {
  required ValueChanged<ScoreInteractionMode> onModeSelected,
  bool musicEditing = false,
  List<ScoreAnnotation> unresolved = const [],
}) => toolbarPresentationOf(context) == ToolbarPresentation.grouped
    ? DesktopModeToolbar(
        state: s,
        onModeSelected: onModeSelected,
        musicEditing: musicEditing,
        unresolved: unresolved,
      )
    : null;
