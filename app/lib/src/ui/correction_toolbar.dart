// Toolbar of correction mode: tools, undo/redo and the active tool's hint.

import 'package:flutter/material.dart';

import '../state/app_state.dart';
import '../state/correction.dart';
import 'app_scope.dart';
import 'signature_dialog.dart';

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
        CorrectionTool.addAccidental,
        CorrectionTool.addBarline,
        CorrectionTool.addLedgerLine,
      ],
      [CorrectionTool.move, CorrectionTool.resize, CorrectionTool.delete],
      [CorrectionTool.link, CorrectionTool.unlink],
      [CorrectionTool.recognizeRegion],
      [CorrectionTool.addKeySignature, CorrectionTool.addTimeSignature],
    ];
    final sigSelected = s.selectedSignature != null && s.canCorrect;
    final deletedSelected = s.selectedDeleted != null;
    Widget action(String key, String tip, IconData icon, VoidCallback? onPressed) => Tooltip(
          message: tip,
          waitDuration: const Duration(milliseconds: 400),
          child: IconButton(
            key: ValueKey(key),
            visualDensity: VisualDensity.compact,
            icon: Icon(icon, size: 19),
            onPressed: editable ? onPressed : null,
          ),
        );
    final signatureActions = [
      action('ct-sig-edit', 'Edit signature\nChange the value of the selected key or time signature.', Icons.edit_outlined,
          sigSelected && !deletedSelected ? () => editSelectedSignature(context, s) : null),
      action(
          'ct-sig-delete',
          deletedSelected
              ? 'Restore signature\nBring back the deleted signature.'
              : 'Delete signature\nDelete the selected key or time signature (stays deleted after reprocessing).',
          deletedSelected ? Icons.restore_from_trash_outlined : Icons.delete_sweep_outlined,
          sigSelected ? () => deleteSelectedSignature(context, s) : null),
      action('ct-sig-verify', 'Verify signature\nConfirm the selected signature as correct.', Icons.verified_outlined,
          sigSelected && !deletedSelected ? () => s.verifySignature(s.selectedSignature!) : null),
      action('ct-sig-association', 'Correct association\nStaff, effective measure, courtesy or repeated role.',
          Icons.account_tree_outlined,
          sigSelected && !deletedSelected ? () => editSelectedSignature(context, s, association: true) : null),
    ];
    final c = s.corrections;
    final optionsRow = Container(
      key: const ValueKey('correction-options'),
      height: 36,
      color: scheme.tertiaryContainer.withValues(alpha: 0.25),
      padding: const EdgeInsets.symmetric(horizontal: 12),
      child: Row(children: [
        Expanded(
          child: SingleChildScrollView(
            scrollDirection: Axis.horizontal,
            child: Row(children: [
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
              if (s.correctionTool == CorrectionTool.recognizeRegion) ...[
                for (final e in regionStageNames.entries)
                  Padding(
                    padding: const EdgeInsets.only(right: 4),
                    child: FilterChip(
                      key: ValueKey('rr-stage-${e.key}'),
                      label: Text(e.value),
                      visualDensity: VisualDensity.compact,
                      selected: s.regionStages.contains(e.key),
                      onSelected: (v) => s.setRegionStage(e.key, v),
                    ),
                  ),
                const SizedBox(width: 4),
              ],
              if (s.selectedSignature != null ||
                  s.correctionTool == CorrectionTool.addKeySignature ||
                  s.correctionTool == CorrectionTool.addTimeSignature) ...[
                Text('Signature:', style: theme.textTheme.labelMedium),
                ...signatureActions,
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
              Text(
                s.correctionMessage ?? s.correctionTool.hint,
                key: const ValueKey('ct-hint'),
                style: theme.textTheme.bodySmall,
              ),
            ]),
          ),
        ),
      ]),
    );
    final toolsRow = Container(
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
                PopupMenuButton<int>(
                  key: const ValueKey('ct-history'),
                  tooltip: 'Correction history',
                  enabled: c.history.isNotEmpty || c.canRedo || c.earlierHistory.isNotEmpty,
                  icon: const Icon(Icons.history, size: 19),
                  itemBuilder: (_) => [
                    if (c.canRedo)
                      PopupMenuItem<int>(enabled: false, height: 30, child: Text('Redo: ${c.redoLabel ?? ''}')),
                    for (final (i, (label, time)) in c.history.reversed.indexed)
                      PopupMenuItem<int>(
                        key: ValueKey('hist-$i'),
                        value: i,
                        height: 34,
                        child: Text(
                          '${i == 0 ? '● ' : ''}$label  ·  ${time.hour.toString().padLeft(2, '0')}:'
                          '${time.minute.toString().padLeft(2, '0')}:${time.second.toString().padLeft(2, '0')}',
                          overflow: TextOverflow.ellipsis,
                        ),
                      ),
                    if (c.history.isNotEmpty)
                      PopupMenuItem<int>(
                        key: const ValueKey('hist-all'),
                        value: c.history.length,
                        height: 34,
                        child: const Text('Undo all corrections of this page'),
                      ),
                    if (c.earlierHistory.isNotEmpty) ...[
                      const PopupMenuDivider(),
                      PopupMenuItem<int>(
                        enabled: false,
                        height: 28,
                        child: Text('Before the page was last processed (kept, not undoable):',
                            style: theme.textTheme.labelSmall),
                      ),
                      for (final (label, _) in c.earlierHistory.reversed.take(12))
                        PopupMenuItem<int>(
                            enabled: false, height: 26, child: Text(label, overflow: TextOverflow.ellipsis)),
                    ],
                  ],
                  // Entry i (0 = latest): go back to the state right after it.
                  onSelected: (i) => s.undoSteps(i),
                ),
                PopupMenuButton<String>(
                  key: const ValueKey('ct-page'),
                  tooltip: 'Reprocess or discard corrections',
                  enabled: !s.running,
                  icon: const Icon(Icons.published_with_changes, size: 19),
                  itemBuilder: (_) => [
                    const PopupMenuItem(
                      key: ValueKey('page-reprocess'),
                      value: 'reprocess',
                      child: Text('Reprocess page, keeping corrections'),
                    ),
                    PopupMenuItem(
                      key: const ValueKey('page-region'),
                      value: 'region',
                      enabled: editable,
                      child: const Text('Reprocess a region…'),
                    ),
                    PopupMenuItem(
                      key: const ValueKey('page-discard'),
                      value: 'discard',
                      enabled: c.hasCorrections || (s.current?.restored ?? false),
                      child: const Text('Discard all corrections of this page…'),
                    ),
                  ],
                  onSelected: (v) async {
                    switch (v) {
                      case 'reprocess':
                        await s.reprocessKeepingCorrections();
                      case 'region':
                        s.setCorrectionTool(CorrectionTool.recognizeRegion);
                      case 'discard':
                        if (await confirmDiscardCorrections(context, s.currentPage)) s.discardCorrections();
                    }
                  },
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
    return Column(
      key: const ValueKey('correction-toolbar'),
      mainAxisSize: MainAxisSize.min,
      children: [toolsRow, optionsRow],
    );
  }
}

/// Asks before dropping a page's corrections (they cannot be undone).
Future<bool> confirmDiscardCorrections(BuildContext context, int page) async {
  final r = await showDialog<bool>(
    context: context,
    builder: (context) => AlertDialog(
      title: const Text('Discard corrections?'),
      content: Text('Every manual correction of page ${page + 1} (added, changed, verified and deleted symbols, '
          'relationships) is removed and the automatic result is shown again. This cannot be undone.'),
      actions: [
        TextButton(
            key: const ValueKey('discard-no'), onPressed: () => Navigator.pop(context, false), child: const Text('Cancel')),
        FilledButton(
            key: const ValueKey('discard-yes'),
            onPressed: () => Navigator.pop(context, true),
            child: const Text('Discard corrections')),
      ],
    ),
  );
  return r ?? false;
}
