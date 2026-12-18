// Phone presentation (Option 3): a bottom toolbar of categories; the chosen
// category's actions open in a panel above it (collapsible; tapping the
// category again closes it). The host places it below the score, so it
// never covers notes: the score gets the remaining height.

import 'dart:math' as math;

import 'package:flutter/material.dart';

import '../../models/annotations.dart';
import '../../state/annotations.dart';
import '../../state/app_state.dart';
import '../app_menu.dart';
import '../design/tokens.dart';
import 'tool_groups.dart';
import 'tool_panels.dart';

/// One category of the bottom bar.
class _Category {
  const _Category({
    required this.id,
    required this.label,
    required this.icon,
    required this.accent,
    required this.nodes,
    this.active = false,
    this.onSelect,
  });
  final String id;
  final String label;
  final IconData icon;
  final ModeAccent accent;
  final List<AppMenuNode> nodes;

  /// Its tool is in use (shown on the button, not by colour alone).
  final bool active;

  /// Called when the category is opened (selects its tool).
  final VoidCallback? onSelect;
}

/// The shared bar and panel.
class _BottomToolbar extends StatelessWidget {
  const _BottomToolbar({
    required this.barKey,
    required this.categories,
    required this.open,
    required this.onOpen,
    required this.undo,
    required this.redo,
  });
  final Key barKey;
  final List<_Category> categories;
  final String? open;
  final ValueChanged<String?> onOpen;
  final AppMenuAction undo, redo;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final current = categories.where((c) => c.id == open).firstOrNull;
    final height = MediaQuery.sizeOf(context).height;
    return Material(
      key: barKey,
      color: theme.colorScheme.surfaceContainerLow,
      elevation: 3,
      shadowColor: Colors.black26,
      child: SafeArea(
        top: false,
        child: MediaQuery.withClampedTextScaling(
          maxScaleFactor: 1.3,
          child: Column(
            mainAxisSize: MainAxisSize.min,
            children: [
              AnimatedSize(
                duration: NavaMotion.of(context, NavaMotion.normal),
                curve: NavaMotion.curve,
                alignment: Alignment.bottomCenter,
                child: current == null
                    ? const SizedBox(width: double.infinity)
                    : Column(
                        key: ValueKey('bottom-panel-${current.id}'),
                        mainAxisSize: MainAxisSize.min,
                        crossAxisAlignment: CrossAxisAlignment.stretch,
                        children: [
                          _PanelHeader(
                            category: current,
                            undo: undo,
                            redo: redo,
                            onClose: () => onOpen(null),
                          ),
                          ConstrainedBox(
                            // Short (landscape) screens keep most of the
                            // height for the score.
                            constraints: BoxConstraints(
                              maxHeight: math.min(260, height * 0.32),
                            ),
                            child: SingleChildScrollView(
                              padding: const EdgeInsets.fromLTRB(8, 0, 8, 8),
                              child: ToolPanel(
                                nodes: current.nodes,
                                accent: current.accent,
                              ),
                            ),
                          ),
                          Divider(
                            height: 1,
                            color: theme.colorScheme.outlineVariant,
                          ),
                        ],
                      ),
              ),
              SizedBox(
                height: 60,
                child: Row(
                  children: [
                    for (final c in categories)
                      Expanded(
                        child: _CategoryButton(
                          category: c,
                          open: c.id == open,
                          onTap: () {
                            c.onSelect?.call();
                            onOpen(c.id == open ? null : c.id);
                          },
                        ),
                      ),
                  ],
                ),
              ),
            ],
          ),
        ),
      ),
    );
  }
}

class _PanelHeader extends StatelessWidget {
  const _PanelHeader({
    required this.category,
    required this.undo,
    required this.redo,
    required this.onClose,
  });
  final _Category category;
  final AppMenuAction undo, redo;
  final VoidCallback onClose;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final fg = category.accent.foreground(context);
    return Padding(
      padding: const EdgeInsets.fromLTRB(16, 4, 4, 0),
      child: Row(
        children: [
          Icon(category.icon, size: 20, color: fg),
          const SizedBox(width: 8),
          Expanded(
            child: Text(
              category.label,
              style: theme.textTheme.titleSmall?.copyWith(
                color: fg,
                fontWeight: FontWeight.w700,
              ),
            ),
          ),
          IconButton(
            key: undo.key,
            tooltip: undo.label,
            icon: const Icon(Icons.undo_rounded),
            onPressed: undo.onPressed,
          ),
          IconButton(
            key: redo.key,
            tooltip: redo.label,
            icon: const Icon(Icons.redo_rounded),
            onPressed: redo.onPressed,
          ),
          IconButton(
            key: const ValueKey('bottom-panel-collapse'),
            tooltip: 'Collapse',
            icon: const Icon(Icons.keyboard_arrow_down_rounded),
            onPressed: onClose,
          ),
        ],
      ),
    );
  }
}

class _CategoryButton extends StatelessWidget {
  const _CategoryButton({
    required this.category,
    required this.open,
    required this.onTap,
  });
  final _Category category;
  final bool open;
  final VoidCallback onTap;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final c = category;
    final on = open || c.active;
    final fg = on
        ? c.accent.foreground(context)
        : theme.colorScheme.onSurfaceVariant;
    return Semantics(
      button: true,
      selected: c.active,
      expanded: open,
      label: c.label,
      excludeSemantics: true,
      child: Tooltip(
        message: open ? 'Close ${c.label}' : c.label,
        child: InkWell(
          key: ValueKey('bottom-category-${c.id}'),
          onTap: onTap,
          child: Column(
            mainAxisAlignment: MainAxisAlignment.center,
            children: [
              AnimatedContainer(
                duration: NavaMotion.of(context, NavaMotion.fast),
                width: 52,
                height: 30,
                decoration: BoxDecoration(
                  color: on ? c.accent.container(context) : Colors.transparent,
                  borderRadius: BorderRadius.circular(15),
                ),
                child: Icon(c.icon, size: 22, color: fg),
              ),
              const SizedBox(height: 2),
              Text(
                c.label,
                maxLines: 1,
                overflow: TextOverflow.ellipsis,
                style: theme.textTheme.labelSmall?.copyWith(
                  color: fg,
                  fontWeight: on ? FontWeight.w800 : FontWeight.w500,
                ),
              ),
            ],
          ),
        ),
      ),
    );
  }
}

// =============================================================================
// Edit
// =============================================================================

class BottomEditToolbar extends StatefulWidget {
  const BottomEditToolbar({super.key, required this.state});
  final AppState state;

  @override
  State<BottomEditToolbar> createState() => _BottomEditToolbarState();
}

class _BottomEditToolbarState extends State<BottomEditToolbar> {
  String? _open;

  @override
  Widget build(BuildContext context) {
    final e = EditContext(widget.state);
    final notes = e.notesGroup();
    final pitch = e.pitch();
    final accidentals = e.accidentals();
    final clipboard = e.clipboard();
    final more = e.more(context);
    final selection = e.selection();
    return _BottomToolbar(
      barKey: const ValueKey('bottom-edit-toolbar'),
      open: _open,
      onOpen: (id) => setState(() => _open = id),
      undo: e.undo,
      redo: e.redo,
      categories: [
        _Category(
          id: 'notes',
          label: 'Notes',
          icon: Icons.music_note_rounded,
          accent: ToolAccents.edit,
          active: notes.selected,
          // Tools first (insert or select), then what acts on a selection.
          nodes: [...selection.children.take(2), ...notes.children],
        ),
        _Category(
          id: 'pitch',
          label: 'Pitch',
          icon: Icons.height_rounded,
          accent: ToolAccents.edit,
          nodes: [
            ...pitch.children,
            const AppMenuDivider(),
            ...accidentals.children,
          ],
        ),
        _Category(
          id: 'duration',
          label: 'Duration',
          icon: Icons.timelapse_rounded,
          accent: ToolAccents.duration,
          nodes: e.durationGroup().children,
        ),
        _Category(
          id: 'measures',
          label: 'Measures',
          icon: Icons.view_week_outlined,
          accent: ToolAccents.measures,
          nodes: e.measures(context).children,
        ),
        _Category(
          id: 'more',
          label: 'More',
          icon: Icons.more_horiz_rounded,
          accent: ToolAccents.edit,
          nodes: [
            ...clipboard.children,
            const AppMenuDivider(),
            ...selection.children.skip(3),
            const AppMenuDivider(),
            ...more.children,
          ],
        ),
      ],
    );
  }
}

// =============================================================================
// Annotate
// =============================================================================

class BottomAnnotationToolbar extends StatefulWidget {
  const BottomAnnotationToolbar({
    super.key,
    required this.controller,
    this.unresolved = const [],
  });
  final AnnotationController controller;
  final List<ScoreAnnotation> unresolved;

  @override
  State<BottomAnnotationToolbar> createState() =>
      _BottomAnnotationToolbarState();
}

class _BottomAnnotationToolbarState extends State<BottomAnnotationToolbar> {
  String? _open;

  @override
  Widget build(BuildContext context) => ListenableBuilder(
    listenable: widget.controller,
    builder: (context, _) => _build(context),
  );

  Widget _build(BuildContext context) {
    final c = widget.controller;
    final a = AnnotateContext(c, unresolved: widget.unresolved);
    const accent = ToolAccents.annotate;
    final drawing =
        c.tool == AnnotationTool.pen || c.tool == AnnotationTool.pencil;
    return _BottomToolbar(
      barKey: const ValueKey('bottom-annotation-toolbar'),
      open: _open,
      onOpen: (id) => setState(() => _open = id),
      undo: a.undo,
      redo: a.redo,
      categories: [
        // Choosing a tool shows only its settings.
        _Category(
          id: 'pen',
          label: c.tool == AnnotationTool.pencil ? 'Pencil' : 'Pen',
          icon: c.tool == AnnotationTool.pencil
              ? Icons.create_outlined
              : Icons.edit_rounded,
          accent: accent,
          active: drawing,
          onSelect: drawing ? null : () => c.setTool(AnnotationTool.pen),
          nodes: a.settingsFor(context, AnnotationTool.pen),
        ),
        _Category(
          id: 'highlight',
          label: 'Highlight',
          icon: Icons.border_color_rounded,
          accent: accent,
          active: c.tool == AnnotationTool.highlighter,
          onSelect: () => c.setTool(AnnotationTool.highlighter),
          nodes: a.settingsFor(context, AnnotationTool.highlighter),
        ),
        _Category(
          id: 'text',
          label: 'Text',
          icon: Icons.text_fields_rounded,
          accent: accent,
          active: c.tool == AnnotationTool.text,
          onSelect: () => c.setTool(AnnotationTool.text),
          nodes: a.settingsFor(context, AnnotationTool.text),
        ),
        _Category(
          id: 'eraser',
          label: 'Eraser',
          icon: Icons.auto_fix_normal_rounded,
          accent: ModeAccent.danger,
          active: c.tool == AnnotationTool.eraser,
          onSelect: () => c.setTool(AnnotationTool.eraser),
          nodes: a.settingsFor(context, AnnotationTool.eraser),
        ),
        _Category(
          id: 'more',
          label: 'More',
          icon: Icons.more_horiz_rounded,
          accent: accent,
          active: c.tool == AnnotationTool.select,
          nodes: a.more(context).children,
        ),
      ],
    );
  }
}
