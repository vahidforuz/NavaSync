// Tablet presentation (Option 2): floating toolbars for touch and stylus.
//
// Edit: the essential tools (select, pan, insert note / rest / chord note,
// the duration, undo and redo) while nothing is selected; with a selection,
// the actions that apply to it (a note, a rest, a chord, a staff line).
// The host keeps it inside the pane and away from the selection
// (FloatingToolbarPlacement).
//
// Annotate: pen, highlighter, text, eraser and selection with ink presets;
// the active tool's settings open on demand above the bar.

import 'package:flutter/material.dart';

import '../../models/annotations.dart';
import '../../state/annotations.dart';
import '../../state/app_state.dart';
import '../app_menu.dart';
import '../app_scope.dart';
import '../design/components.dart';
import '../design/tokens.dart';
import 'tool_groups.dart';
import 'tool_panels.dart';

class FloatingEditToolbar extends StatelessWidget {
  const FloatingEditToolbar({super.key, required this.state});
  final AppState state;

  /// Approximate height, for placement.
  static const double height = 76;

  @override
  Widget build(BuildContext context) {
    final e = EditContext(state);
    const accent = ToolAccents.edit;
    final staffLine = state.selectedStaffLine;
    final children = e.hasSelection
        ? _contextual(context, e)
        : [
            for (final (t, short) in [
              (e.selectTool, 'Select'),
              (e.panTool, 'Pan'),
              (e.insertNoteTool, 'Note'),
              (e.insertRestTool, 'Rest'),
              (e.addToChordTool, 'Chord'),
            ])
              ToolTile(
                action: t,
                label: short,
                selected: t.checked ?? false,
                accent: t == e.selectTool || t == e.panTool
                    ? ToolAccents.selection
                    : accent,
              ),
            const _VDivider(),
            ToolDropdownTile(
              icon: Icons.timelapse_rounded,
              label: e.durationGroup().valueLabel ?? 'Duration',
              nodes: e.durationGroup().children,
              accent: ToolAccents.duration,
              enabled: e.can,
            ),
            if (staffLine != null)
              ToolDropdownTile(
                icon: Icons.view_week_outlined,
                label: 'Staff line',
                nodes: e.measures(context).children,
                accent: ToolAccents.measures,
              ),
          ];
    return FloatingBar(
      key: const ValueKey('floating-edit-toolbar'),
      accent: accent,
      padding: const EdgeInsets.symmetric(horizontal: 6, vertical: 4),
      child: MediaQuery.withClampedTextScaling(
        maxScaleFactor: 1.3,
        child: SingleChildScrollView(
          scrollDirection: Axis.horizontal,
          child: Row(
            mainAxisSize: MainAxisSize.min,
            children: [
              ...children,
              const _VDivider(),
              ToolTile(action: e.undo, label: 'Undo', accent: accent),
              ToolTile(action: e.redo, label: 'Redo', accent: accent),
              ToolTile(
                action: AppMenuAction(
                  'All editing tools',
                  () => showEditToolsSheet(context),
                  icon: Icons.apps_rounded,
                  key: const ValueKey('floating-edit-all'),
                ),
                label: 'All tools',
                accent: accent,
              ),
            ],
          ),
        ),
      ),
    );
  }

  /// The actions for what is selected.
  List<Widget> _contextual(BuildContext context, EditContext e) {
    const accent = ToolAccents.edit;
    final theme = Theme.of(context);
    return [
      // What is selected; tapping it clears the selection.
      Padding(
        padding: const EdgeInsets.symmetric(horizontal: 4),
        child: InputChip(
          key: const ValueKey('floating-edit-selection'),
          label: Text(
            e.selectionLabel,
            style: theme.textTheme.labelLarge?.copyWith(
              color: ToolAccents.selection.foreground(context),
              fontWeight: FontWeight.w700,
            ),
          ),
          backgroundColor: ToolAccents.selection.container(context),
          side: BorderSide.none,
          deleteIcon: const Icon(Icons.close_rounded, size: 18),
          deleteButtonTooltipMessage: 'Clear selection',
          onDeleted: e.s.clearSelection,
          materialTapTargetSize: MaterialTapTargetSize.padded,
        ),
      ),
      if (e.notes) ...[
        ToolTile(action: e.pitchUp, label: 'Pitch up', accent: accent),
        ToolTile(action: e.pitchDown, label: 'Pitch down', accent: accent),
      ],
      ToolDropdownTile(
        icon: Icons.timelapse_rounded,
        label: 'Duration',
        nodes: e.durationGroup().children,
        accent: ToolAccents.duration,
      ),
      if (e.notes)
        ToolDropdownTile(
          icon: Icons.tag_rounded,
          label: 'Accidental',
          nodes: e.accidentals().children,
          accent: accent,
        ),
      if (e.rests)
        ToolTile(action: e.convert, label: 'To note', accent: accent),
      if (e.chord) ...[
        ToolTile(action: e.selectChord, label: 'Whole chord', accent: accent),
        ToolTile(action: e.separateChord, label: 'Separate', accent: accent),
      ],
      ToolTile(action: e.copy, label: 'Copy', accent: accent),
      ToolTile(action: e.delete, label: 'Delete', accent: accent),
      ToolTile(
        action: e.properties(context),
        label: 'Properties',
        accent: accent,
      ),
    ];
  }
}

/// All editing groups in one sheet (tablets and phones).
Future<void> showEditToolsSheet(BuildContext context) => showAllToolsSheet(
  context,
  title: 'Editing tools',
  expanded: const {'Notes'},
  build: (sheet) => [
    for (final g in EditContext(AppScope.of(sheet)).groups(sheet)) g.asCategory,
  ],
);

/// All annotation groups in one sheet (tablets and phones).
Future<void> showAnnotationToolsSheet(
  BuildContext context,
  AnnotationController c, {
  List<ScoreAnnotation> unresolved = const [],
}) => showAllToolsSheet(
  context,
  title: 'Annotation tools',
  expanded: const {'Style'},
  build: (sheet) {
    AppScope.of(sheet);
    return [
      for (final g in AnnotateContext(c, unresolved: unresolved).groups(sheet))
        g.asCategory,
    ];
  },
);

// =============================================================================
// Annotate
// =============================================================================

class FloatingAnnotationToolbar extends StatefulWidget {
  const FloatingAnnotationToolbar({
    super.key,
    required this.controller,
    this.unresolved = const [],
  });
  final AnnotationController controller;
  final List<ScoreAnnotation> unresolved;

  @override
  State<FloatingAnnotationToolbar> createState() =>
      _FloatingAnnotationToolbarState();
}

class _FloatingAnnotationToolbarState extends State<FloatingAnnotationToolbar> {
  bool _settings = false;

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
    final tools = [
      (
        drawing ? (c.tool == AnnotationTool.pencil ? a.pencil : a.pen) : a.pen,
        'Pen',
      ),
      (a.highlighter, 'Highlight'),
      (a.text, 'Text'),
      (a.eraser, 'Eraser'),
      (a.select, 'Select'),
    ];
    final settings = a.settingsFor(context, c.tool);
    return FloatingBar(
      key: const ValueKey('floating-annotation-toolbar'),
      accent: accent,
      child: MediaQuery.withClampedTextScaling(
        maxScaleFactor: 1.3,
        child: Column(
          mainAxisSize: MainAxisSize.min,
          crossAxisAlignment: CrossAxisAlignment.stretch,
          children: [
            AnimatedSize(
              duration: NavaMotion.of(context, NavaMotion.normal),
              curve: NavaMotion.curve,
              alignment: Alignment.bottomCenter,
              child: _settings && settings.isNotEmpty
                  ? ConstrainedBox(
                      constraints: BoxConstraints(
                        maxHeight: MediaQuery.sizeOf(context).height * 0.4,
                        maxWidth: 560,
                      ),
                      child: SingleChildScrollView(
                        padding: const EdgeInsets.fromLTRB(8, 8, 8, 4),
                        child: ToolPanel(nodes: settings, accent: accent),
                      ),
                    )
                  : const SizedBox(width: double.infinity),
            ),
            SingleChildScrollView(
              scrollDirection: Axis.horizontal,
              child: Row(
                mainAxisSize: MainAxisSize.min,
                children: [
                  for (final (t, short) in tools)
                    ToolTile(
                      action: t,
                      label: short,
                      selected: t.checked ?? false,
                      accent: t == a.eraser ? ModeAccent.danger : accent,
                    ),
                  const _VDivider(),
                  for (final (name, color) in kInkPresets.take(5))
                    InkSwatch(
                      color: color,
                      name: name,
                      size: 26,
                      selected: c.color.toARGB32() == color.toARGB32(),
                      onTap: () => a.setColor(color),
                    ),
                  const _VDivider(),
                  ToolTile(action: a.undo, label: 'Undo', accent: accent),
                  ToolTile(action: a.redo, label: 'Redo', accent: accent),
                  ToolTile(
                    action: AppMenuAction(
                      _settings ? 'Hide tool settings' : 'Tool settings',
                      settings.isEmpty
                          ? null
                          : () => setState(() => _settings = !_settings),
                      icon: Icons.tune_rounded,
                      key: const ValueKey('floating-annotation-settings'),
                    ),
                    label: 'Settings',
                    selected: _settings,
                    accent: accent,
                  ),
                  ToolTile(
                    action: AppMenuAction(
                      'All annotation tools: layers, anchors, visibility',
                      () => showAnnotationToolsSheet(
                        context,
                        c,
                        unresolved: widget.unresolved,
                      ),
                      icon: Icons.apps_rounded,
                      key: const ValueKey('floating-annotation-all'),
                    ),
                    label: 'All tools',
                    accent: accent,
                  ),
                ],
              ),
            ),
          ],
        ),
      ),
    );
  }
}

class _VDivider extends StatelessWidget {
  const _VDivider();

  @override
  Widget build(BuildContext context) => Container(
    width: 1,
    height: 32,
    margin: const EdgeInsets.symmetric(horizontal: 4),
    color: Theme.of(context).colorScheme.outlineVariant,
  );
}
