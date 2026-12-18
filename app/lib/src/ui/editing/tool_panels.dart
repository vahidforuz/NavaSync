// Touch renderings of tool groups shared by the floating (tablet) and
// bottom (phone) toolbars: compact panels of tiles, chips and sliders,
// touch-sized dropdowns, and the "All tools" sheet. 48 logical pixel
// targets throughout.

import 'package:flutter/material.dart';

import '../app_menu.dart';
import '../design/tokens.dart';

/// Tool nodes as a touch panel: commands as icon tiles in a wrapping grid,
/// toggles as filter chips, choices as choice chips, sliders as rows,
/// nested groups as expandable sections.
class ToolPanel extends StatelessWidget {
  const ToolPanel({super.key, required this.nodes, required this.accent});
  final List<AppMenuNode> nodes;
  final ModeAccent accent;

  @override
  Widget build(BuildContext context) {
    final children = <Widget>[];
    var tiles = <Widget>[];
    var chips = <Widget>[];
    void flush() {
      if (tiles.isNotEmpty) {
        children.add(Wrap(spacing: 4, runSpacing: 4, children: tiles));
        tiles = [];
      }
      if (chips.isNotEmpty) {
        children.add(
          Padding(
            padding: const EdgeInsets.symmetric(vertical: 4),
            child: Wrap(spacing: 8, runSpacing: 4, children: chips),
          ),
        );
        chips = [];
      }
    }

    for (final n in nodes) {
      switch (n) {
        case AppMenuAction(checked: final bool checked):
          if (tiles.isNotEmpty) flush();
          chips.add(
            FilterChip(
              key: n.key,
              avatar: n.icon == null ? null : Icon(n.icon, size: 18),
              label: Text(n.label),
              tooltip: n.subtitle,
              selected: checked,
              selectedColor: accent.container(context),
              materialTapTargetSize: MaterialTapTargetSize.padded,
              onSelected: n.onPressed == null ? null : (_) => n.onPressed!(),
            ),
          );
        case AppMenuAction():
          if (chips.isNotEmpty) flush();
          tiles.add(ToolTile(action: n, accent: accent));
        case AppMenuChoice():
          flush();
          children.add(_ChoiceRow(choice: n, accent: accent));
        case AppMenuSlider():
          flush();
          children.addAll(touchMenuNodes(context, n, (_) {}));
        case AppMenuGroup():
          flush();
          children.add(
            ExpansionTile(
              leading: Icon(n.icon ?? Icons.folder_outlined),
              title: Text(n.label),
              shape: const Border(),
              collapsedShape: const Border(),
              tilePadding: const EdgeInsets.symmetric(horizontal: 8),
              childrenPadding: const EdgeInsets.only(left: 8, bottom: 8),
              expandedCrossAxisAlignment: CrossAxisAlignment.start,
              children: [ToolPanel(nodes: n.children, accent: accent)],
            ),
          );
        case AppMenuDivider():
          flush();
          children.add(const SizedBox(height: 6));
      }
    }
    flush();
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      mainAxisSize: MainAxisSize.min,
      children: children,
    );
  }
}

class _ChoiceRow extends StatelessWidget {
  const _ChoiceRow({required this.choice, required this.accent});
  final AppMenuChoice choice;
  final ModeAccent accent;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    return Padding(
      padding: const EdgeInsets.symmetric(vertical: 4),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: [
          Padding(
            padding: const EdgeInsets.only(left: 4, bottom: 4),
            child: Text(
              choice.label,
              style: theme.textTheme.labelMedium?.copyWith(
                color: theme.colorScheme.onSurfaceVariant,
                fontWeight: FontWeight.w700,
              ),
            ),
          ),
          Wrap(
            spacing: 6,
            runSpacing: 4,
            children: [
              for (final o in choice.options)
                o.color != null
                    ? _SwatchButton(option: o, enabled: choice.enabled)
                    : ChoiceChip(
                        avatar: o.icon == null ? null : Icon(o.icon, size: 18),
                        label: Text(o.label),
                        selected: o.selected,
                        selectedColor: accent.container(context),
                        materialTapTargetSize: MaterialTapTargetSize.padded,
                        onSelected: choice.enabled
                            ? (_) => o.onSelected()
                            : null,
                      ),
            ],
          ),
        ],
      ),
    );
  }
}

/// A colour preset: a 48 px round target, ticked when selected (not
/// colour alone).
class _SwatchButton extends StatelessWidget {
  const _SwatchButton({required this.option, required this.enabled});
  final AppMenuOption option;
  final bool enabled;

  @override
  Widget build(BuildContext context) => InkSwatch(
    color: option.color!,
    name: option.label,
    selected: option.selected,
    onTap: enabled ? option.onSelected : null,
  );
}

/// A round ink swatch with a 48 px target.
class InkSwatch extends StatelessWidget {
  const InkSwatch({
    super.key,
    required this.color,
    required this.name,
    required this.selected,
    required this.onTap,
    this.size = 30,
  });
  final Color color;
  final String name;
  final bool selected;
  final VoidCallback? onTap;
  final double size;

  @override
  Widget build(BuildContext context) {
    final scheme = Theme.of(context).colorScheme;
    return Tooltip(
      message: name,
      child: Semantics(
        button: true,
        selected: selected,
        label: '$name ink',
        excludeSemantics: true,
        child: InkWell(
          key: ValueKey('ink-$name'),
          customBorder: const CircleBorder(),
          onTap: onTap,
          child: SizedBox(
            width: 48,
            height: 48,
            child: Center(
              child: Container(
                width: size,
                height: size,
                decoration: BoxDecoration(
                  color: color,
                  shape: BoxShape.circle,
                  border: Border.all(
                    color: selected
                        ? ModeAccent.annotate.foreground(context)
                        : scheme.outlineVariant,
                    width: selected ? 3 : 1,
                  ),
                ),
                child: selected
                    ? Icon(
                        Icons.check_rounded,
                        size: size * 0.6,
                        color: color.computeLuminance() > 0.5
                            ? Colors.black
                            : Colors.white,
                      )
                    : null,
              ),
            ),
          ),
        ),
      ),
    );
  }
}

/// A command as a touch tile: icon over a short label, at least 64 × 56.
class ToolTile extends StatelessWidget {
  const ToolTile({
    super.key,
    required this.action,
    required this.accent,
    this.onPressed,
    this.label,
    this.selected = false,
  });
  final AppMenuAction action;
  final ModeAccent accent;

  /// Replaces the action's own callback (e.g. to close a panel first).
  final VoidCallback? onPressed;

  /// A shorter label than the action's.
  final String? label;
  final bool selected;

  @override
  Widget build(BuildContext context) {
    final a = action;
    final theme = Theme.of(context);
    final enabled = a.onPressed != null;
    final fg = !enabled
        ? theme.colorScheme.onSurface.withValues(alpha: 0.38)
        : a.destructive
        ? ModeAccent.danger.foreground(context)
        : accent.foreground(context);
    return Semantics(
      button: true,
      enabled: enabled,
      selected: selected,
      label: a.label,
      excludeSemantics: true,
      child: Tooltip(
        message: a.subtitle == null ? a.label : '${a.label}: ${a.subtitle}',
        child: Material(
          color: selected ? accent.container(context) : Colors.transparent,
          shape: RoundedRectangleBorder(
            borderRadius: BorderRadius.circular(NavaRadii.md),
          ),
          clipBehavior: Clip.antiAlias,
          child: InkWell(
            key: a.key,
            onTap: enabled ? (onPressed ?? a.onPressed) : null,
            child: ConstrainedBox(
              constraints: const BoxConstraints(
                minWidth: 64,
                maxWidth: 104,
                minHeight: 56,
              ),
              child: Padding(
                padding: const EdgeInsets.symmetric(horizontal: 6, vertical: 4),
                child: Column(
                  mainAxisSize: MainAxisSize.min,
                  mainAxisAlignment: MainAxisAlignment.center,
                  children: [
                    Icon(a.icon ?? Icons.chevron_right_rounded, color: fg),
                    const SizedBox(height: 2),
                    Text(
                      label ?? a.label,
                      maxLines: 2,
                      textAlign: TextAlign.center,
                      overflow: TextOverflow.ellipsis,
                      style: theme.textTheme.labelSmall?.copyWith(
                        color: fg,
                        fontWeight: selected
                            ? FontWeight.w800
                            : FontWeight.w600,
                        height: 1.1,
                      ),
                    ),
                  ],
                ),
              ),
            ),
          ),
        ),
      ),
    );
  }
}

/// A tile that opens a touch-sized dropdown of [nodes] (duration,
/// accidental, staff line commands).
class ToolDropdownTile extends StatelessWidget {
  const ToolDropdownTile({
    super.key,
    required this.icon,
    required this.label,
    required this.nodes,
    required this.accent,
    this.enabled = true,
  });
  final IconData icon;
  final String label;
  final List<AppMenuNode> nodes;
  final ModeAccent accent;
  final bool enabled;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    return Theme(
      // Touch: 48 px menu rows.
      data: theme.copyWith(
        menuButtonTheme: const MenuButtonThemeData(
          style: ButtonStyle(
            minimumSize: WidgetStatePropertyAll(Size(200, 48)),
            padding: WidgetStatePropertyAll(
              EdgeInsets.symmetric(horizontal: 16),
            ),
          ),
        ),
      ),
      child: MenuAnchor(
        menuChildren: [for (final n in nodes) ...desktopMenuNodes(context, n)],
        builder: (context, controller, _) => ToolTile(
          action: AppMenuAction(
            label,
            enabled
                ? () =>
                      controller.isOpen ? controller.close() : controller.open()
                : null,
            icon: icon,
          ),
          selected: controller.isOpen,
          accent: accent,
        ),
      ),
    );
  }
}

/// Every group of a mode in one sheet (the tablet's "All tools").
Future<void> showAllToolsSheet(
  BuildContext context, {
  required String title,
  required List<AppMenuCategory> Function(BuildContext sheet) build,
  Set<String> expanded = const {},
}) => showAppMenuSheet(context, title: title, build: build, expanded: expanded);
