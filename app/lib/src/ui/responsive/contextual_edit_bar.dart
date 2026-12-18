// Contextual editing bar for touch layouts: shown in Edit mode while notes
// or rests of the digital score are selected. Every action calls the
// existing editing operations of AppState (no new editing logic).
// Edits made here are undoable like any other edit.

import 'package:flutter/material.dart';

import '../../state/app_state.dart';
import 'panel_sheets.dart';

class ContextualEditBar extends StatelessWidget {
  const ContextualEditBar({super.key, required this.state});
  final AppState state;

  /// Whether the bar has something to act on.
  static bool visibleFor(AppState s) => s.canEditMusic && s.hasMusicSelection;

  @override
  Widget build(BuildContext context) {
    final s = state;
    final sel = s.selectedMusicEvents;
    final notes = sel.any((e) => e.isNote);
    final theme = Theme.of(context);
    // Results and errors are reported by the operations themselves (the
    // edit message banner of the digital score pane).
    void report(Object? _) {}

    return Material(
      key: const ValueKey('contextual-edit-bar'),
      color: theme.colorScheme.surfaceContainerHigh,
      child: SafeArea(
        top: false,
        bottom: false,
        child: SizedBox(
          height: 64,
          child: ListView(
            scrollDirection: Axis.horizontal,
            padding: const EdgeInsets.symmetric(horizontal: 4),
            children: [
              Center(
                child: Padding(
                  padding: const EdgeInsets.symmetric(horizontal: 8),
                  child: Text(
                    '${sel.length} selected',
                    style: theme.textTheme.labelMedium,
                  ),
                ),
              ),
              _Action(
                icon: Icons.arrow_upward,
                label: 'Pitch up',
                onPressed: notes
                    ? () => report(s.moveSelectedDiatonic(1))
                    : null,
              ),
              _Action(
                icon: Icons.arrow_downward,
                label: 'Pitch down',
                onPressed: notes
                    ? () => report(s.moveSelectedDiatonic(-1))
                    : null,
              ),
              _MenuAction<String>(
                icon: Icons.music_note_outlined,
                label: 'Duration',
                items: [
                  for (final t in kDurationTypes) (t, durationTypeLabel(t)),
                ],
                onSelected: (t) => report(s.setSelectedDuration(type: t)),
              ),
              _MenuAction<AccidentalChoice>(
                icon: Icons.tag,
                label: 'Accidental',
                enabled: notes,
                items: [for (final a in AccidentalChoice.values) (a, a.label)],
                onSelected: (a) => report(s.setSelectedAccidental(a)),
              ),
              _Action(
                icon: Icons.content_copy,
                label: 'Copy',
                onPressed: () => s.copySelection(),
              ),
              _Action(
                icon: Icons.content_paste,
                label: 'Paste',
                onPressed: s.scoreEditor.canPaste ? s.pasteCommand : null,
              ),
              _Action(
                icon: Icons.tune,
                label: 'Properties',
                onPressed: () => showMusicPropertiesSheet(context),
              ),
              _Action(
                icon: Icons.delete_outline,
                label: 'Delete',
                destructive: true,
                onPressed: () => report(s.deleteSelectedEvents()),
              ),
            ],
          ),
        ),
      ),
    );
  }
}

class _Action extends StatelessWidget {
  const _Action({
    required this.icon,
    required this.label,
    required this.onPressed,
    this.destructive = false,
  });
  final IconData icon;
  final String label;
  final VoidCallback? onPressed;
  final bool destructive;

  @override
  Widget build(BuildContext context) {
    final scheme = Theme.of(context).colorScheme;
    final color = onPressed == null
        ? scheme.onSurface.withValues(alpha: 0.38)
        : destructive
        ? scheme.error
        : scheme.onSurface;
    return Tooltip(
      message: label,
      child: InkWell(
        borderRadius: BorderRadius.circular(12),
        onTap: onPressed,
        child: ConstrainedBox(
          constraints: const BoxConstraints(minWidth: 64, minHeight: 56),
          child: Padding(
            padding: const EdgeInsets.symmetric(horizontal: 6),
            child: Column(
              mainAxisAlignment: MainAxisAlignment.center,
              children: [
                Icon(icon, color: color),
                const SizedBox(height: 2),
                Text(
                  label,
                  maxLines: 1,
                  style: Theme.of(context).textTheme.labelSmall
                      ?.copyWith(color: color),
                ),
              ],
            ),
          ),
        ),
      ),
    );
  }
}

class _MenuAction<T> extends StatelessWidget {
  const _MenuAction({
    required this.icon,
    required this.label,
    required this.items,
    required this.onSelected,
    this.enabled = true,
  });
  final IconData icon;
  final String label;
  final List<(T, String)> items;
  final ValueChanged<T> onSelected;
  final bool enabled;

  @override
  Widget build(BuildContext context) => PopupMenuButton<T>(
    tooltip: label,
    enabled: enabled,
    onSelected: onSelected,
    itemBuilder: (_) => [
      for (final (v, text) in items) PopupMenuItem(value: v, child: Text(text)),
    ],
    child: IgnorePointer(
      child: _Action(
        icon: icon,
        label: label,
        onPressed: enabled ? () {} : null,
      ),
    ),
  );
}
