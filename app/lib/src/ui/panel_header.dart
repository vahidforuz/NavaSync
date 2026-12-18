// The tab header of a side panel with its collapse button (desktop panel
// headers, tablet drawers and inline panels). The button is omitted where
// the container has its own way to close (bottom sheets).

import 'package:flutter/material.dart';

import 'responsive/responsive_scope.dart';

enum PanelSide { left, right }

class PanelHeader extends StatelessWidget {
  const PanelHeader({
    super.key,
    required this.tabBar,
    required this.side,
    this.onCollapse,
  });
  final TabBar tabBar;
  final PanelSide side;

  /// Hides the panel; null: no collapse button.
  final VoidCallback? onCollapse;

  @override
  Widget build(BuildContext context) {
    if (onCollapse == null) return tabBar;
    final touch = ResponsiveScope.of(context).touchFirst;
    final left = side == PanelSide.left;
    return Row(
      children: [
        Expanded(child: tabBar),
        Padding(
          padding: const EdgeInsets.symmetric(horizontal: 2),
          child: IconButton(
            key: ValueKey(
              left ? 'collapse-left-panel' : 'collapse-right-panel',
            ),
            tooltip: left ? 'Hide left panel' : 'Hide right panel',
            onPressed: onCollapse,
            // Points towards the edge the panel collapses into.
            icon: Icon(
              left
                  ? Icons.keyboard_double_arrow_left
                  : Icons.keyboard_double_arrow_right,
              size: touch ? 22 : 18,
            ),
            visualDensity: touch
                ? VisualDensity.standard
                : VisualDensity.compact,
            constraints: touch
                ? const BoxConstraints(minWidth: 48, minHeight: 48)
                : const BoxConstraints(minWidth: 30, minHeight: 30),
            padding: EdgeInsets.zero,
          ),
        ),
      ],
    );
  }
}
