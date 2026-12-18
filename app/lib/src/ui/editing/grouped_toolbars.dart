// Desktop presentation (Option 1): one row with the Read / Edit / Annotate
// selector, coloured group buttons that open dropdown menus, and Undo /
// Redo. Narrow panes drop labels before anything scrolls.

import 'package:flutter/material.dart';

import '../../models/annotations.dart';
import '../../state/annotations.dart';
import '../../state/app_state.dart';
import '../app_menu.dart';
import '../mode_selector.dart';
import 'tool_groups.dart';

/// The desktop row above a score pane: the mode selector and, in Edit or
/// Annotate mode, that mode's grouped tools.
class DesktopModeToolbar extends StatelessWidget {
  const DesktopModeToolbar({
    super.key,
    required this.state,
    required this.onModeSelected,
    this.musicEditing = false,
    this.unresolved = const [],
  });
  final AppState state;
  final ValueChanged<ScoreInteractionMode> onModeSelected;

  /// The pane edits music (the digital score with a rendered result).
  final bool musicEditing;
  final List<ScoreAnnotation> unresolved;

  @override
  Widget build(BuildContext context) {
    final s = state;
    final theme = Theme.of(context);
    final mode = s.annotations.mode;
    return Container(
      key: const ValueKey('desktop-mode-toolbar'),
      height: 48,
      padding: const EdgeInsets.symmetric(horizontal: 8),
      decoration: BoxDecoration(
        color: theme.colorScheme.surfaceContainerLow,
        border: Border(
          bottom: BorderSide(
            color: theme.colorScheme.outlineVariant.withValues(alpha: 0.6),
          ),
        ),
      ),
      child: LayoutBuilder(
        builder: (context, box) {
          final groups = switch (mode) {
            ScoreInteractionMode.edit when musicEditing => EditContext(
              s,
            ).groups(context),
            ScoreInteractionMode.annotate => AnnotateContext(
              s.annotations,
              unresolved: unresolved,
            ).groups(context),
            _ => const <ToolGroup>[],
          };
          final (undo, redo) = switch (mode) {
            ScoreInteractionMode.edit when musicEditing => (
              EditContext(s).undo,
              EditContext(s).redo,
            ),
            ScoreInteractionMode.annotate => (
              AnnotateContext(s.annotations).undo,
              AnnotateContext(s.annotations).redo,
            ),
            _ => (null, null),
          };
          // The mode selector keeps one size in every mode; only the
          // tools beside it adapt: group labels go first, then the tools
          // scroll. Very narrow panes scroll the whole row instead of
          // shrinking the selector.
          final w = box.maxWidth;
          final selectorW = ModeSelector.segmentedWidth(ScoreModes.all.length);
          final undoW = undo == null ? 0.0 : 96.0;
          final groupLabels = w >= selectorW + 24 + groups.length * 124 + undoW;
          final selector = ModeSelector<ScoreInteractionMode>(
            options: ScoreModes.all,
            selected: mode,
            onSelected: onModeSelected,
          );
          final groupButtons = [
            for (final g in groups)
              ToolGroupButton(
                key: ValueKey(
                  '${mode == ScoreInteractionMode.edit ? 'edit' : 'annotate'}-group-${g.id}',
                ),
                group: g,
                showLabel: groupLabels,
              ),
          ];
          final undoButtons = [
            if (undo != null && redo != null) ...[
              const _Divider(),
              _UndoButton(action: undo),
              _UndoButton(action: redo),
            ],
          ];
          if (w < selectorW + 24 + undoW + 64) {
            return SingleChildScrollView(
              scrollDirection: Axis.horizontal,
              child: Row(
                children: [
                  selector,
                  if (groups.isNotEmpty) const _Divider(),
                  ...groupButtons,
                  ...undoButtons,
                ],
              ),
            );
          }
          return Row(
            children: [
              selector,
              if (groups.isNotEmpty) ...[
                const _Divider(),
                Expanded(
                  child: SingleChildScrollView(
                    scrollDirection: Axis.horizontal,
                    child: Row(children: groupButtons),
                  ),
                ),
              ] else
                const Spacer(),
              ...undoButtons,
            ],
          );
        },
      ),
    );
  }
}

class _UndoButton extends StatelessWidget {
  const _UndoButton({required this.action});
  final AppMenuAction action;

  @override
  Widget build(BuildContext context) {
    final shortcut = action.shortcut;
    final keys = shortcut == null
        ? ''
        : ' (Ctrl+${shortcut.shift ? 'Shift+' : ''}Z)';
    return IconButton(
      key: action.key,
      tooltip: '${action.label}$keys',
      icon: Icon(action.icon, size: 20),
      onPressed: action.onPressed,
      style: IconButton.styleFrom(
        visualDensity: VisualDensity.compact,
        shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(10)),
      ),
    );
  }
}

/// A group of tools as one rounded button: with a main tool, the button
/// chooses it and its arrow opens the menu; otherwise the button opens the
/// menu. Selected (the active tool is in the group): tinted in the group's
/// colour and marked by its weight, not colour alone.
class ToolGroupButton extends StatelessWidget {
  const ToolGroupButton({
    super.key,
    required this.group,
    this.showLabel = true,
  });
  final ToolGroup group;
  final bool showLabel;

  @override
  Widget build(BuildContext context) {
    final g = group;
    final theme = Theme.of(context);
    final fg = g.accent.foreground(context);
    final bg = g.selected
        ? g.accent.container(context)
        : g.accent.container(context).withValues(alpha: 0.35);
    final radius = BorderRadius.circular(10);
    final label = g.valueLabel == null
        ? g.label
        : '${g.label}: ${g.valueLabel}';
    final primary = g.primary;
    Widget content() => Row(
      mainAxisSize: MainAxisSize.min,
      children: [
        if (g.swatch != null)
          MenuSwatch(color: g.swatch!)
        else
          Icon(primary?.icon ?? g.icon, size: 18, color: fg),
        if (showLabel) ...[
          const SizedBox(width: 6),
          Text(
            g.valueLabel ?? g.label,
            style: theme.textTheme.labelLarge?.copyWith(
              color: fg,
              fontWeight: g.selected ? FontWeight.w800 : FontWeight.w600,
            ),
          ),
        ],
      ],
    );
    return Padding(
      padding: const EdgeInsets.symmetric(horizontal: 3),
      child: MenuAnchor(
        alignmentOffset: const Offset(0, 4),
        menuChildren: [
          for (final n in g.children) ...desktopMenuNodes(context, n),
        ],
        builder: (context, controller, _) {
          void toggle() =>
              controller.isOpen ? controller.close() : controller.open();
          final arrow = Icon(
            controller.isOpen
                ? Icons.expand_less_rounded
                : Icons.expand_more_rounded,
            size: 18,
            color: fg,
          );
          return Semantics(
            selected: g.selected,
            child: Material(
              color: bg,
              shape: RoundedRectangleBorder(borderRadius: radius),
              clipBehavior: Clip.antiAlias,
              child: SizedBox(
                height: 36,
                child: Row(
                  mainAxisSize: MainAxisSize.min,
                  children: [
                    Tooltip(
                      message: primary == null
                          ? label
                          : '${primary.label} (${g.label}; the arrow shows more)',
                      child: InkWell(
                        onTap: primary == null ? toggle : primary.onPressed,
                        child: Padding(
                          padding: EdgeInsets.only(
                            left: 10,
                            right: primary == null ? 2 : 8,
                          ),
                          child: Center(
                            child: primary == null
                                ? Row(
                                    mainAxisSize: MainAxisSize.min,
                                    children: [content(), arrow],
                                  )
                                : content(),
                          ),
                        ),
                      ),
                    ),
                    if (primary != null) ...[
                      Container(
                        width: 1,
                        height: 20,
                        color: fg.withValues(alpha: 0.25),
                      ),
                      Tooltip(
                        message: '${g.label}: more',
                        child: InkWell(
                          onTap: toggle,
                          child: Padding(
                            padding: const EdgeInsets.symmetric(horizontal: 4),
                            child: Center(child: arrow),
                          ),
                        ),
                      ),
                    ] else
                      const SizedBox(width: 6),
                  ],
                ),
              ),
            ),
          );
        },
      ),
    );
  }
}

class _Divider extends StatelessWidget {
  const _Divider();

  @override
  Widget build(BuildContext context) => Container(
    width: 1,
    height: 24,
    margin: const EdgeInsets.symmetric(horizontal: 8),
    color: Theme.of(context).colorScheme.outlineVariant.withValues(alpha: 0.7),
  );
}
