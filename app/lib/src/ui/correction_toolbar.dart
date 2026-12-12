// Toolbar of correction mode: tools, undo/redo and the active tool's hint.

import 'package:flutter/material.dart';

import '../state/app_state.dart';
import '../state/correction.dart';
import 'app_scope.dart';

class CorrectionToolbar extends StatelessWidget {
  const CorrectionToolbar({super.key});

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final theme = Theme.of(context);
    final scheme = theme.colorScheme;
    final editable = s.hasDocument && !s.running;
    Widget tool(CorrectionTool t) {
      final available = availableCorrectionTools.contains(t);
      final selected = s.correctionTool == t;
      return Tooltip(
        message: available ? t.tooltip : '${t.label}\nNot available yet.',
        waitDuration: const Duration(milliseconds: 400),
        child: IconButton(
          key: ValueKey('ct-${t.name}'),
          isSelected: selected,
          visualDensity: VisualDensity.compact,
          icon: Icon(t.icon, size: 19),
          style: selected
              ? IconButton.styleFrom(backgroundColor: scheme.primaryContainer, foregroundColor: scheme.onPrimaryContainer)
              : null,
          onPressed: available && editable ? () => s.setCorrectionTool(t) : null,
        ),
      );
    }

    final groups = <List<CorrectionTool>>[
      [CorrectionTool.select, CorrectionTool.pan],
      [
        CorrectionTool.addNotehead,
        CorrectionTool.addStem,
        CorrectionTool.addBeam,
        CorrectionTool.addFlag,
        CorrectionTool.addClef,
        CorrectionTool.addRest,
      ],
      [CorrectionTool.move, CorrectionTool.resize, CorrectionTool.delete],
      [CorrectionTool.link, CorrectionTool.unlink],
      [CorrectionTool.recognizeRegion],
    ];
    final c = s.corrections;
    return Container(
      key: const ValueKey('correction-toolbar'),
      height: 42,
      color: scheme.tertiaryContainer.withValues(alpha: 0.45),
      padding: const EdgeInsets.symmetric(horizontal: 8),
      child: Row(
        children: [
          Icon(Icons.edit_note, size: 20, color: scheme.tertiary),
          const SizedBox(width: 4),
          Text('Correction mode', style: theme.textTheme.labelLarge?.copyWith(color: scheme.tertiary)),
          const SizedBox(width: 8),
          Expanded(
            child: SingleChildScrollView(
              scrollDirection: Axis.horizontal,
              child: Row(children: [
                for (final g in groups) ...[
                  const SizedBox(height: 24, child: VerticalDivider(width: 12)),
                  ...g.map(tool),
                ],
                const SizedBox(height: 24, child: VerticalDivider(width: 12)),
                Tooltip(
                  message: c.canUndo ? 'Undo ${c.undoLabel} (Ctrl+Z)' : 'Nothing to undo',
                  child: IconButton(
                    key: const ValueKey('ct-undo'),
                    visualDensity: VisualDensity.compact,
                    icon: const Icon(Icons.undo, size: 19),
                    onPressed: editable && c.canUndo ? s.undoCorrection : null,
                  ),
                ),
                Tooltip(
                  message: c.canRedo ? 'Redo ${c.redoLabel} (Ctrl+Shift+Z)' : 'Nothing to redo',
                  child: IconButton(
                    key: const ValueKey('ct-redo'),
                    visualDensity: VisualDensity.compact,
                    icon: const Icon(Icons.redo, size: 19),
                    onPressed: editable && c.canRedo ? s.redoCorrection : null,
                  ),
                ),
                const SizedBox(width: 12),
                if (s.correctionTool == CorrectionTool.addStem) ...[
                  FilterChip(
                    key: const ValueKey('snap-to-ink'),
                    label: const Text('Snap to ink'),
                    visualDensity: VisualDensity.compact,
                    selected: s.snapToInk,
                    onSelected: (v) {
                      s.snapToInk = v;
                      s.changed();
                    },
                  ),
                  const SizedBox(width: 8),
                ],
                if (s.correctionTool == CorrectionTool.addBeam) ...[
                  FilledButton.tonal(
                    key: const ValueKey('beam-from-stems'),
                    onPressed: s.selectedStems.isEmpty || s.correctionBusy ? null : s.assistBeamFromSelection,
                    child: Text('Beam the selected stems (${s.selectedStems.length})'),
                  ),
                  const SizedBox(width: 8),
                ],
                ConstrainedBox(
                  constraints: const BoxConstraints(maxWidth: 520),
                  child: Text(
                    s.correctionMessage ?? s.correctionTool.hint,
                    key: const ValueKey('ct-hint'),
                    overflow: TextOverflow.ellipsis,
                    style: theme.textTheme.bodySmall,
                  ),
                ),
              ]),
            ),
          ),
          TextButton.icon(
            key: const ValueKey('ct-exit'),
            icon: const Icon(Icons.close, size: 16),
            label: const Text('Exit correction mode'),
            onPressed: () => s.setMode(InteractionMode.inspection),
          ),
        ],
      ),
    );
  }
}
