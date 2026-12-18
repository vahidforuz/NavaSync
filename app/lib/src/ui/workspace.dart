// Main window: menu bar, toolbar, resizable/collapsible side panels, the
// central score workspace and the bottom panel.

import 'dart:ui' show AppExitResponse;

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:path/path.dart' as p;

import '../models/pipeline.dart';
import '../metronome/metronome_panel.dart';
import '../state/app_state.dart';
import '../state/correction.dart';
import 'actions.dart';
import 'app_scope.dart';
import 'bottom_panel.dart';
import 'correction_toolbar.dart';
import 'digital_score.dart';
import 'left_sidebar.dart';
import 'parameters_dialog.dart';
import 'responsive/form_factor.dart';
import 'responsive/responsive_scope.dart';
import 'responsive/touch_workspace.dart';
import 'right_sidebar.dart';
import 'viewer.dart';

class Workspace extends StatefulWidget {
  const Workspace({super.key});

  @override
  State<Workspace> createState() => _WorkspaceState();
}

class _WorkspaceState extends State<Workspace> {
  late final AppLifecycleListener _lifecycle;

  @override
  void initState() {
    super.initState();
    _lifecycle = AppLifecycleListener(
      onExitRequested: _onExitRequested,
      onPause: () => AppScope.read(context).metronome.stop(),
      onHide: () => AppScope.read(context).metronome.stop(),
    );
  }

  @override
  void dispose() {
    _lifecycle.dispose();
    super.dispose();
  }

  /// Window close: protect unsaved results.
  Future<AppExitResponse> _onExitRequested() async {
    if (!mounted) return AppExitResponse.exit;
    final ok = await AppCommands(context).confirmDiscard('Quit NavaSync');
    if (ok) AppScope.read(context).metronome.disposeNative();
    return ok ? AppExitResponse.exit : AppExitResponse.cancel;
  }

  // The score and the metronome keep their state (zoom, scroll, gestures,
  // sliders) when the layout changes: global keys move them between shells.
  final _scoreKey = GlobalKey(debugLabel: 'score-workspace');
  final _metronomeKey = GlobalKey(debugLabel: 'metronome-panel');

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final cmd = AppCommands(context);
    final title = [
      'NavaSync',
      if (s.documentPath != null) p.basename(s.projectPath ?? s.documentPath!),
    ].join(' — ');
    return Title(
      title: '${s.dirty ? '• ' : ''}$title',
      color: Theme.of(context).colorScheme.primary,
      child: WorkspaceShortcuts(
        bindings: buildShortcuts(cmd, s),
        child: Focus(
          autofocus: true,
          child: LayoutBuilder(
            builder: (context, box) {
              final form = FormFactor.of(box.biggest);
              final score = KeyedSubtree(
                key: _scoreKey,
                child: const CentralWorkspace(),
              );
              final metronome = KeyedSubtree(
                key: _metronomeKey,
                child: ListenableBuilder(
                  listenable: s.metronome,
                  builder: (context, _) => const MetronomePanel(),
                ),
              );
              return ResponsiveScope(
                formFactor: form,
                child: form == FormFactor.desktop
                    ? _DesktopShell(
                        state: s,
                        commands: cmd,
                        score: score,
                        metronome: metronome,
                      )
                    : TouchWorkspace(
                        formFactor: form,
                        commands: cmd,
                        score: score,
                        metronome: metronome,
                      ),
              );
            },
          ),
        ),
      ),
    );
  }
}

/// Desktop: menu bar, one main toolbar, collapsible and resizable side
/// panels, the bottom panel on demand (and while recognition runs).
class _DesktopShell extends StatelessWidget {
  const _DesktopShell({
    required this.state,
    required this.commands,
    required this.score,
    required this.metronome,
  });
  final AppState state;
  final AppCommands commands;
  final Widget score;
  final Widget metronome;

  @override
  Widget build(BuildContext context) {
    final s = state;
    final focus = s.focusMode;
    return Scaffold(
      body: Column(
        children: [
          if (!focus) ...[
            AppMenuBar(commands: commands),
            const Divider(height: 1),
            ListenableBuilder(
              listenable: s.metronome,
              builder: (context, _) => MainToolbar(commands: commands),
            ),
            const Divider(height: 1),
          ],
          metronome,
          if (s.correcting && s.hasDocument && !focus) ...[
            const CorrectionToolbar(),
            const Divider(height: 1),
          ],
          Expanded(
            child: focus
                ? Stack(
                    children: [
                      Positioned.fill(child: score),
                      Positioned(
                        top: 6,
                        right: 10,
                        child: FilledButton.tonalIcon(
                          key: const ValueKey('exit-fullscreen'),
                          onPressed: () => s.setFocusMode(false),
                          icon: const Icon(Icons.fullscreen_exit),
                          label: const Text('Exit full screen (Esc)'),
                        ),
                      ),
                    ],
                  )
                : _Body(state: s, score: score),
          ),
          if (!focus) StatusBar(state: s),
        ],
      ),
    );
  }
}

Map<ShortcutActivator, VoidCallback> buildShortcuts(
  AppCommands cmd,
  AppState s,
) => {
  const SingleActivator(LogicalKeyboardKey.keyO, control: true):
      cmd.openDocument,
  const SingleActivator(LogicalKeyboardKey.keyW, control: true):
      cmd.closeDocument,
  const SingleActivator(LogicalKeyboardKey.keyO, control: true, shift: true):
      cmd.openProject,
  const SingleActivator(LogicalKeyboardKey.keyS, control: true):
      cmd.saveProject,
  const SingleActivator(
    LogicalKeyboardKey.keyS,
    control: true,
    shift: true,
  ): () =>
      cmd.saveProject(saveAs: true),
  const SingleActivator(
    LogicalKeyboardKey.keyP,
    control: true,
    shift: true,
  ): () {
    if (cmd.canExportPdf) cmd.exportPdf();
  },
  const SingleActivator(LogicalKeyboardKey.f5): cmd.runPage,
  const SingleActivator(LogicalKeyboardKey.f5, shift: true): cmd.runAll,
  const SingleActivator(LogicalKeyboardKey.f11): () {
    if (s.hasDocument || s.focusMode) s.setFocusMode(!s.focusMode);
  },
  const SingleActivator(LogicalKeyboardKey.escape): () => s.focusMode
      ? s.setFocusMode(false)
      : s.running
      ? cmd.stop()
      : s.correcting
      ? s.cancelCorrectionOperation()
      : s.clearSelection(),
  // Confirm the symbol being added.
  if (s.draft != null)
    const SingleActivator(LogicalKeyboardKey.enter): () => s.confirmDraft(),
  if (s.draft == null && s.regionResult != null)
    const SingleActivator(LogicalKeyboardKey.enter): () =>
        s.applyRegionCandidates(),
  if (s.correcting) ...{
    const SingleActivator(LogicalKeyboardKey.keyZ, control: true):
        s.undoCorrection,
    const SingleActivator(LogicalKeyboardKey.keyZ, control: true, shift: true):
        s.redoCorrection,
    const SingleActivator(LogicalKeyboardKey.keyY, control: true):
        s.redoCorrection,
    if (s.selection.isNotEmpty && s.draft == null) ...{
      const SingleActivator(LogicalKeyboardKey.delete): () =>
          s.deleteSymbols(s.selection.toList()),
      const SingleActivator(LogicalKeyboardKey.backspace): () =>
          s.deleteSymbols(s.selection.toList()),
      // Nudge the selection by one pixel (Shift: ten) on the processed page.
      for (final (key, d) in const [
        (LogicalKeyboardKey.arrowLeft, Offset(-1, 0)),
        (LogicalKeyboardKey.arrowRight, Offset(1, 0)),
        (LogicalKeyboardKey.arrowUp, Offset(0, -1)),
        (LogicalKeyboardKey.arrowDown, Offset(0, 1)),
      ]) ...{
        SingleActivator(key): () =>
            s.moveSymbols(s.selection.toList(), d, CoordinateSpace.processed),
        SingleActivator(key, shift: true): () => s.moveSymbols(
          s.selection.toList(),
          d * 10,
          CoordinateSpace.processed,
        ),
      },
    },
  },
  const SingleActivator(LogicalKeyboardKey.keyE, control: true): () {
    if (s.hasDocument)
      s.setMode(
        s.correcting ? InteractionMode.inspection : InteractionMode.correction,
      );
  },
  // Single-letter tool keys exist only in correction mode.
  if (s.correcting)
    for (final t in CorrectionTool.values)
      if (t.logicalKey != null && availableCorrectionTools.contains(t))
        SingleActivator(t.logicalKey!): () => s.setCorrectionTool(t),
  const SingleActivator(LogicalKeyboardKey.pageUp): cmd.previousPage,
  const SingleActivator(LogicalKeyboardKey.pageDown): cmd.nextPage,
  const SingleActivator(LogicalKeyboardKey.equal, control: true): () =>
      s.zoomBy(1.25),
  const SingleActivator(LogicalKeyboardKey.minus, control: true): () =>
      s.zoomBy(0.8),
  const SingleActivator(LogicalKeyboardKey.digit0, control: true): s.fitPage,
  const SingleActivator(LogicalKeyboardKey.digit9, control: true): s.fitWidth,
  const SingleActivator(LogicalKeyboardKey.keyA, control: true): s.selectAll,
  const SingleActivator(LogicalKeyboardKey.f3): () => s.nextLowConfidence(),
  const SingleActivator(LogicalKeyboardKey.f3, shift: true): () =>
      s.nextLowConfidence(backwards: true),
  const SingleActivator(LogicalKeyboardKey.keyT, control: true, shift: true):
      s.metronome.tap,
};

/// Workspace shortcuts that leave keys to a focused text field (e.g. Ctrl+A
/// selects text there, not symbols).
class WorkspaceShortcuts extends StatelessWidget {
  const WorkspaceShortcuts({
    super.key,
    required this.bindings,
    required this.child,
  });
  final Map<ShortcutActivator, VoidCallback> bindings;
  final Widget child;

  @override
  Widget build(BuildContext context) => Shortcuts(
    shortcuts: {
      for (final e in bindings.entries) e.key: VoidCallbackIntent(e.value),
    },
    child: Actions(
      actions: {VoidCallbackIntent: _UnlessEditingText()},
      child: child,
    ),
  );
}

class _UnlessEditingText extends Action<VoidCallbackIntent> {
  bool get _editing =>
      primaryFocus?.context?.findAncestorStateOfType<EditableTextState>() !=
      null;

  @override
  bool isEnabled(VoidCallbackIntent intent) => !_editing;

  @override
  bool consumesKey(VoidCallbackIntent intent) => !_editing;

  @override
  Object? invoke(VoidCallbackIntent intent) {
    intent.callback();
    return null;
  }
}

class _Body extends StatelessWidget {
  const _Body({required this.state, required this.score});
  final AppState state;
  final Widget score;

  @override
  Widget build(BuildContext context) {
    final s = state;
    final bottom = ResponsivePolicy.showBottomPanel(
      visible: s.bottomVisible,
      running: s.running,
      focusMode: s.focusMode,
    );
    return LayoutBuilder(
      builder: (context, box) {
        // Side panels give way before the score does.
        final fit = ResponsivePolicy.fitSidePanels(
          available: box.maxWidth,
          left: s.leftWidth,
          right: s.rightWidth,
          leftVisible: s.leftVisible,
          rightVisible: s.rightVisible,
        );
        final maxBottom = (box.maxHeight * 0.5).clamp(90.0, 600.0);
        return Row(
          children: [
            if (fit.left > 0) ...[
              SizedBox(width: fit.left, child: const LeftSidebar()),
              PanelSplitter(
                axis: Axis.horizontal,
                onDrag: (d) => s.resizePanel(left: fit.left + d),
              ),
            ],
            Expanded(
              child: Column(
                children: [
                  Expanded(child: score),
                  if (bottom) ...[
                    PanelSplitter(
                      axis: Axis.vertical,
                      onDrag: (d) => s.resizePanel(bottom: s.bottomHeight - d),
                    ),
                    SizedBox(
                      height: s.bottomHeight.clamp(90.0, maxBottom),
                      child: const BottomPanel(),
                    ),
                  ],
                ],
              ),
            ),
            if (fit.right > 0) ...[
              PanelSplitter(
                axis: Axis.horizontal,
                onDrag: (d) => s.resizePanel(right: fit.right - d),
              ),
              SizedBox(width: fit.right, child: const RightSidebar()),
            ],
          ],
        );
      },
    );
  }
}

/// Draggable divider between panels.
class PanelSplitter extends StatelessWidget {
  const PanelSplitter({super.key, required this.axis, required this.onDrag});
  final Axis axis; // horizontal: resizes widths (vertical bar)
  final ValueChanged<double> onDrag;

  @override
  Widget build(BuildContext context) {
    final color = Theme.of(context).colorScheme.outlineVariant;
    final horizontal = axis == Axis.horizontal;
    return MouseRegion(
      cursor: horizontal
          ? SystemMouseCursors.resizeColumn
          : SystemMouseCursors.resizeRow,
      child: GestureDetector(
        behavior: HitTestBehavior.opaque,
        onHorizontalDragUpdate: horizontal ? (d) => onDrag(d.delta.dx) : null,
        onVerticalDragUpdate: horizontal ? null : (d) => onDrag(d.delta.dy),
        child: SizedBox(
          width: horizontal ? 6 : double.infinity,
          height: horizontal ? double.infinity : 6,
          child: Center(
            child: Container(
              width: horizontal ? 1 : double.infinity,
              height: horizontal ? double.infinity : 1,
              color: color,
            ),
          ),
        ),
      ),
    );
  }
}

// =============================================================================
// Menu bar
// =============================================================================

class AppMenuBar extends StatelessWidget {
  const AppMenuBar({super.key, required this.commands});
  final AppCommands commands;

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final cmd = commands;
    final doc = s.hasDocument;
    final idle = !s.running;
    MenuItemButton item(
      String label,
      VoidCallback? onPressed, {
      IconData? icon,
      MenuSerializableShortcut? shortcut,
      Key? key,
    }) => MenuItemButton(
      key: key,
      leadingIcon: icon == null
          ? const SizedBox(width: 18)
          : Icon(icon, size: 18),
      shortcut: shortcut,
      onPressed: onPressed,
      child: Text(label),
    );
    Widget check(String label, bool value, ValueChanged<bool> onChanged) =>
        CheckboxMenuButton(
          value: value,
          onChanged: (v) => onChanged(v ?? false),
          child: Text(label),
        );
    Widget radio<T>(
      String label,
      T value,
      T group,
      ValueChanged<T> onChanged,
    ) => RadioMenuButton<T>(
      value: value,
      groupValue: group,
      onChanged: (v) => v == null ? null : onChanged(v),
      child: Text(label),
    );

    return MenuBar(
      style: const MenuStyle(
        elevation: WidgetStatePropertyAll(0),
        padding: WidgetStatePropertyAll(EdgeInsets.symmetric(horizontal: 4)),
      ),
      children: [
        SubmenuButton(
          menuChildren: [
            item(
              'Open document…',
              idle ? () => cmd.openDocument() : null,
              icon: Icons.folder_open,
              shortcut: const SingleActivator(
                LogicalKeyboardKey.keyO,
                control: true,
              ),
              key: const ValueKey('menu-open-document'),
            ),
            ...fileMenuExtras(context, cmd),
            item(
              'Close document',
              doc && idle ? cmd.closeDocument : null,
              icon: Icons.close,
              shortcut: const SingleActivator(
                LogicalKeyboardKey.keyW,
                control: true,
              ),
            ),
          ],
          child: const Text('File'),
        ),
        SubmenuButton(
          menuChildren: editMenu(context, cmd),
          child: const Text('Edit'),
        ),
        SubmenuButton(
          menuChildren: [
            SubmenuButton(
              menuChildren: [
                for (final v in ScoreView.values)
                  radio<ScoreView>(v.label, v, s.primaryView, s.setPrimaryView),
              ],
              child: const Text('Primary view'),
            ),
            SubmenuButton(
              menuChildren: [
                for (final v in ScoreView.values)
                  radio<ScoreView>(
                    v.label,
                    v,
                    s.secondaryView,
                    s.setSecondaryView,
                  ),
              ],
              child: const Text('Comparison view'),
            ),
            check('Side-by-side comparison', s.sideBySide, s.setSideBySide),
            ...viewMenuExtras(context),
            const Divider(),
            item(
              'Zoom in',
              doc ? () => s.zoomBy(1.25) : null,
              icon: Icons.zoom_in,
              shortcut: const SingleActivator(
                LogicalKeyboardKey.equal,
                control: true,
              ),
            ),
            item(
              'Zoom out',
              doc ? () => s.zoomBy(0.8) : null,
              icon: Icons.zoom_out,
              shortcut: const SingleActivator(
                LogicalKeyboardKey.minus,
                control: true,
              ),
            ),
            item(
              'Fit page',
              doc ? s.fitPage : null,
              icon: Icons.fit_screen,
              shortcut: const SingleActivator(
                LogicalKeyboardKey.digit0,
                control: true,
              ),
            ),
            item(
              'Fit width',
              doc ? s.fitWidth : null,
              icon: Icons.width_full,
              shortcut: const SingleActivator(
                LogicalKeyboardKey.digit9,
                control: true,
              ),
            ),
            const Divider(),
            check(
              'Left sidebar',
              s.leftVisible,
              (_) => s.togglePanel(left: true),
            ),
            check(
              'Right sidebar',
              s.rightVisible,
              (_) => s.togglePanel(right: true),
            ),
            check(
              'Bottom panel',
              s.bottomVisible,
              (_) => s.togglePanel(bottom: true),
            ),
            const Divider(),
            SubmenuButton(
              menuChildren: [
                radio<ThemeMode>(
                  'System',
                  ThemeMode.system,
                  s.themeMode,
                  s.setThemeMode,
                ),
                radio<ThemeMode>(
                  'Light',
                  ThemeMode.light,
                  s.themeMode,
                  s.setThemeMode,
                ),
                radio<ThemeMode>(
                  'Dark',
                  ThemeMode.dark,
                  s.themeMode,
                  s.setThemeMode,
                ),
              ],
              child: const Text('Theme'),
            ),
          ],
          child: const Text('View'),
        ),
        SubmenuButton(
          menuChildren: [
            item(
              'Run all stages (current page)',
              doc && idle ? cmd.runPage : null,
              icon: Icons.play_arrow,
              shortcut: const SingleActivator(LogicalKeyboardKey.f5),
            ),
            item(
              'Run all stages (all pages)',
              doc && idle ? cmd.runAll : null,
              icon: Icons.fast_forward,
              shortcut: const SingleActivator(
                LogicalKeyboardKey.f5,
                shift: true,
              ),
            ),
            ...recognitionMenuExtras(context, cmd),
            item(
              'Stop',
              s.running ? cmd.stop : null,
              icon: Icons.stop,
              shortcut: const SingleActivator(LogicalKeyboardKey.escape),
            ),
          ],
          child: const Text('Recognition'),
        ),
        SubmenuButton(
          menuChildren: [
            item('Metronome', s.metronome.showPanel, icon: Icons.av_timer),
            ...toolsMenu(context, cmd),
            item('Clear log', s.clearLog, icon: Icons.delete_sweep_outlined),
          ],
          child: const Text('Tools'),
        ),
        SubmenuButton(
          menuChildren: [
            item(
              'Keyboard shortcuts',
              () => showShortcutsDialog(context),
              icon: Icons.keyboard,
            ),
            item(
              'About NavaSync',
              () => showAboutNavaSync(context),
              icon: Icons.info_outline,
            ),
          ],
          child: const Text('Help'),
        ),
      ],
    );
  }
}

/// Menu entries contributed by later features (project files, pipeline
/// control, selection, export). Each returns the entries it supports.
List<Widget> fileMenuExtras(BuildContext context, AppCommands cmd) {
  final s = AppScope.of(context);
  final doc = s.hasDocument;
  final idle = !s.running;
  return [
    MenuItemButton(
      leadingIcon: const Icon(Icons.inventory_2_outlined, size: 18),
      shortcut: const SingleActivator(
        LogicalKeyboardKey.keyO,
        control: true,
        shift: true,
      ),
      onPressed: idle ? () => cmd.openProject() : null,
      child: const Text('Open project…'),
    ),
    const Divider(),
    MenuItemButton(
      key: const ValueKey('menu-save'),
      leadingIcon: const Icon(Icons.save_outlined, size: 18),
      shortcut: const SingleActivator(LogicalKeyboardKey.keyS, control: true),
      onPressed: doc && idle ? () => cmd.saveProject() : null,
      child: const Text('Save project'),
    ),
    MenuItemButton(
      leadingIcon: const SizedBox(width: 18),
      shortcut: const SingleActivator(
        LogicalKeyboardKey.keyS,
        control: true,
        shift: true,
      ),
      onPressed: doc && idle ? () => cmd.saveProject(saveAs: true) : null,
      child: const Text('Save project as…'),
    ),
    const Divider(),
    MenuItemButton(
      leadingIcon: const Icon(Icons.file_download_outlined, size: 18),
      onPressed: doc && idle ? cmd.exportResults : null,
      child: const Text('Export recognition results…'),
    ),
    MenuItemButton(
      key: const ValueKey('menu-export-pdf'),
      leadingIcon: const Icon(Icons.picture_as_pdf_outlined, size: 18),
      shortcut: const SingleActivator(
        LogicalKeyboardKey.keyP,
        control: true,
        shift: true,
      ),
      onPressed: cmd.canExportPdf ? cmd.exportPdf : null,
      child: const Text('Export PDF…'),
    ),
    MenuItemButton(
      leadingIcon: const Icon(Icons.image_outlined, size: 18),
      onPressed: doc ? cmd.exportViewImage : null,
      child: const Text('Export current view with overlays (PNG)…'),
    ),
    const Divider(),
  ];
}

List<Widget> editMenu(BuildContext context, AppCommands cmd) {
  final s = AppScope.of(context);
  final has = s.current?.symbols.isNotEmpty ?? false;
  return [
    MenuItemButton(
      key: const ValueKey('menu-correction-mode'),
      leadingIcon: Icon(
        s.correcting ? Icons.check_box : Icons.check_box_outline_blank,
        size: 18,
      ),
      shortcut: const SingleActivator(LogicalKeyboardKey.keyE, control: true),
      onPressed: s.hasDocument
          ? () => s.setMode(
              s.correcting
                  ? InteractionMode.inspection
                  : InteractionMode.correction,
            )
          : null,
      child: const Text('Correction mode'),
    ),
    const Divider(),
    MenuItemButton(
      leadingIcon: const Icon(Icons.select_all, size: 18),
      shortcut: const SingleActivator(LogicalKeyboardKey.keyA, control: true),
      onPressed: has ? s.selectAll : null,
      child: const Text('Select all symbols'),
    ),
    MenuItemButton(
      leadingIcon: const Icon(Icons.deselect, size: 18),
      onPressed: s.selection.isNotEmpty ? s.clearSelection : null,
      child: const Text('Clear selection'),
    ),
    const Divider(),
    MenuItemButton(
      leadingIcon: const Icon(Icons.keyboard_arrow_down, size: 18),
      shortcut: const SingleActivator(LogicalKeyboardKey.f3),
      onPressed: has ? () => s.nextLowConfidence() : null,
      child: const Text('Next low-confidence symbol'),
    ),
    MenuItemButton(
      leadingIcon: const Icon(Icons.keyboard_arrow_up, size: 18),
      shortcut: const SingleActivator(LogicalKeyboardKey.f3, shift: true),
      onPressed: has ? () => s.nextLowConfidence(backwards: true) : null,
      child: const Text('Previous low-confidence symbol'),
    ),
    const Divider(),
    CheckboxMenuButton(
      value: s.tool == ViewerTool.select,
      onChanged: (v) =>
          s.setTool(v == true ? ViewerTool.select : ViewerTool.pan),
      child: const Text('Rectangle selection tool'),
    ),
    const MenuItemButton(
      onPressed: null,
      child: Text('Recognition results are read-only'),
    ),
  ];
}

List<Widget> viewMenuExtras(BuildContext context) {
  final s = AppScope.of(context);
  return [
    SubmenuButton(
      menuChildren: [
        for (final l in OverlayLayer.values)
          CheckboxMenuButton(
            value: s.overlays[l] ?? false,
            onChanged: (v) => s.setOverlay(l, v ?? false),
            child: Text(l.label),
          ),
      ],
      child: const Text('Overlays'),
    ),
  ];
}

List<Widget> recognitionMenuExtras(BuildContext context, AppCommands cmd) {
  final s = AppScope.of(context);
  final doc = s.hasDocument && !s.running;
  final sel = s.selectedStage;
  return [
    const Divider(),
    SubmenuButton(
      menuChildren: [
        for (final st in Stage.values)
          MenuItemButton(
            onPressed: doc ? () => s.runCurrentPage(st, RunMode.upTo) : null,
            child: Text(st.label),
          ),
      ],
      child: const Text('Run up to stage'),
    ),
    MenuItemButton(
      leadingIcon: const Icon(Icons.play_circle_outline, size: 18),
      onPressed: doc ? () => s.runCurrentPage(sel, RunMode.single) : null,
      child: Text('Run selected stage only (${sel.label})'),
    ),
    MenuItemButton(
      leadingIcon: const Icon(Icons.replay, size: 18),
      onPressed: doc ? () => s.runCurrentPage(sel, RunMode.rerun) : null,
      child: Text('Re-run selected stage (${sel.label})'),
    ),
    const Divider(),
    MenuItemButton(
      leadingIcon: const Icon(Icons.restart_alt, size: 18),
      onPressed: doc
          ? () => s.resetResults(page: s.currentPage, from: Stage.import)
          : null,
      child: const Text('Reset results of this page'),
    ),
    MenuItemButton(
      leadingIcon: const SizedBox(width: 18),
      onPressed: doc ? () => s.resetResults(from: Stage.import) : null,
      child: const Text('Reset results of all pages'),
    ),
    MenuItemButton(
      leadingIcon: const Icon(Icons.tune, size: 18),
      onPressed: s.engineAvailable ? () => showParametersDialog(context) : null,
      child: const Text('Parameters…'),
    ),
    const Divider(),
  ];
}

List<Widget> toolsMenu(BuildContext context, AppCommands cmd) {
  final s = AppScope.of(context);
  return [
    MenuItemButton(
      leadingIcon: const Icon(Icons.file_download_outlined, size: 18),
      onPressed: s.hasDocument && !s.running ? cmd.exportResults : null,
      child: const Text('Export recognition results…'),
    ),
    MenuItemButton(
      leadingIcon: const Icon(Icons.tune, size: 18),
      onPressed: s.engineAvailable ? () => showParametersDialog(context) : null,
      child: const Text('Recognition parameters…'),
    ),
  ];
}

// =============================================================================
// Toolbar
// =============================================================================

class MainToolbar extends StatelessWidget {
  const MainToolbar({super.key, required this.commands});
  final AppCommands commands;

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final cmd = commands;
    final doc = s.hasDocument;
    final idle = !s.running;
    Widget btn(
      IconData icon,
      String tip,
      VoidCallback? onPressed, {
      Key? key,
    }) => IconButton(
      key: key,
      icon: Icon(icon, size: 20),
      tooltip: tip,
      onPressed: onPressed,
      visualDensity: VisualDensity.compact,
    );
    const gap = SizedBox(width: 6);
    const sep = SizedBox(height: 24, child: VerticalDivider(width: 12));
    return SizedBox(
      height: 42,
      child: SingleChildScrollView(
        scrollDirection: Axis.horizontal,
        padding: const EdgeInsets.symmetric(horizontal: 6),
        child: Row(
          children: [
            btn(
              Icons.folder_open,
              'Open document (Ctrl+O)',
              idle ? () => cmd.openDocument() : null,
              key: const ValueKey('tb-open'),
            ),
            btn(
              Icons.close,
              'Close document (Ctrl+W)',
              doc && idle ? cmd.closeDocument : null,
              key: const ValueKey('tb-close'),
            ),
            ...toolbarFileExtras(context, cmd),
            sep,
            btn(
              Icons.play_arrow,
              'Run all stages on this page (F5)',
              doc && idle ? cmd.runPage : null,
              key: const ValueKey('tb-run'),
            ),
            btn(
              Icons.stop,
              'Stop after the current stage (Esc)',
              s.running ? cmd.stop : null,
              key: const ValueKey('tb-stop'),
            ),
            sep,
            btn(
              Icons.navigate_before,
              s.pageNavigation.previousTooltip,
              doc && s.pageNavigation.canPrevious ? cmd.previousPage : null,
              key: const ValueKey('tb-prev'),
            ),
            _PageField(state: s),
            btn(
              Icons.navigate_next,
              s.pageNavigation.nextTooltip,
              doc && s.pageNavigation.canNext ? cmd.nextPage : null,
              key: const ValueKey('tb-next'),
            ),
            // The digital score has its own zoom and fit controls in its
            // pane; the page zoom is shown only for the scanned-page views.
            if (s.preview.mode != ScoreMode.digital) ...[
              sep,
              btn(
                Icons.zoom_out,
                'Zoom out (Ctrl+-)',
                doc ? () => s.zoomBy(0.8) : null,
              ),
              SizedBox(
                width: 52,
                child: Text(
                  doc ? '${(s.zoom * 100).round()}%' : '',
                  textAlign: TextAlign.center,
                  style: Theme.of(context).textTheme.labelMedium,
                ),
              ),
              btn(
                Icons.zoom_in,
                'Zoom in (Ctrl+=)',
                doc ? () => s.zoomBy(1.25) : null,
              ),
              btn(
                Icons.fit_screen,
                'Fit page (Ctrl+0)',
                doc ? s.fitPage : null,
                key: const ValueKey('tb-fit-page'),
              ),
              btn(
                Icons.width_full,
                'Fit width (Ctrl+9)',
                doc ? s.fitWidth : null,
                key: const ValueKey('tb-fit-width'),
              ),
            ],
            sep,
            btn(
              s.sideBySide
                  ? Icons.view_agenda_outlined
                  : Icons.view_column_outlined,
              s.sideBySide ? 'Single view' : 'Side-by-side comparison',
              doc ? () => s.setSideBySide(!s.sideBySide) : null,
              key: const ValueKey('tb-compare'),
            ),
            ...toolbarViewExtras(context),
            sep,
            // Step 16.5.3: viewing modes and the digital score.
            const ScoreModeSelector(),
            gap,
            const GenerateScoreButton(),
            gap,
            btn(
              Icons.av_timer,
              'Metronome',
              s.metronome.showPanel,
              key: const ValueKey('tb-metronome'),
            ),
            if (s.metronome.running && !s.metronome.panelOpen)
              btn(
                Icons.stop_circle_outlined,
                'Stop metronome',
                s.metronome.stop,
              ),
            sep,
            _PanelToggle(
              key: const ValueKey('tb-left-panel'),
              icon: Icons.view_sidebar_outlined,
              flip: true,
              tip: 'Pages and pipeline panel',
              on: s.leftVisible,
              onPressed: () => s.togglePanel(left: true),
            ),
            _PanelToggle(
              key: const ValueKey('tb-bottom-panel'),
              icon: Icons.terminal,
              tip: 'Progress, log, warnings, errors and statistics',
              on: s.bottomVisible,
              onPressed: () => s.togglePanel(bottom: true),
            ),
            _PanelToggle(
              key: const ValueKey('tb-right-panel'),
              icon: Icons.view_sidebar_outlined,
              tip: 'Inspector, properties and overlays panel',
              on: s.rightVisible,
              onPressed: () => s.togglePanel(right: true),
            ),
            btn(
              Icons.fullscreen,
              'Full-screen reading (F11)',
              doc ? () => s.setFocusMode(true) : null,
              key: const ValueKey('tb-fullscreen'),
            ),
          ],
        ),
      ),
    );
  }
}

/// A toolbar toggle for a panel: highlighted and marked "shown" in its
/// tooltip when on (not colour alone).
class _PanelToggle extends StatelessWidget {
  const _PanelToggle({
    super.key,
    required this.icon,
    required this.tip,
    required this.on,
    required this.onPressed,
    this.flip = false,
  });
  final IconData icon;
  final String tip;
  final bool on;
  final VoidCallback onPressed;
  final bool flip;

  @override
  Widget build(BuildContext context) {
    Widget i = Icon(icon, size: 20);
    if (flip) i = Transform.flip(flipX: true, child: i);
    return IconButton(
      icon: i,
      isSelected: on,
      tooltip: '$tip (${on ? 'shown' : 'hidden'})',
      onPressed: onPressed,
      visualDensity: VisualDensity.compact,
      style: IconButton.styleFrom(
        backgroundColor: on
            ? Theme.of(context).colorScheme.secondaryContainer
            : null,
      ),
    );
  }
}

List<Widget> toolbarFileExtras(BuildContext context, AppCommands cmd) {
  final s = AppScope.of(context);
  return [
    IconButton(
      key: const ValueKey('tb-save'),
      icon: const Icon(Icons.save_outlined, size: 20),
      tooltip: 'Save project (Ctrl+S)',
      visualDensity: VisualDensity.compact,
      onPressed: s.hasDocument && !s.running ? () => cmd.saveProject() : null,
    ),
  ];
}

List<Widget> toolbarViewExtras(BuildContext context) {
  final s = AppScope.of(context);
  return [
    const SizedBox(height: 24, child: VerticalDivider(width: 12)),
    Tooltip(
      message: s.correcting ? 'Back to read-only inspection (Ctrl+E)' : 'Correct recognition results: add, move, delete and link symbols (Ctrl+E)',
      child: FilterChip(
        key: const ValueKey('tb-correct'),
        avatar: const Icon(Icons.edit_note, size: 18),
        label: const Text('Correct'),
        selected: s.correcting,
        visualDensity: VisualDensity.compact,
        onSelected: s.hasDocument
            ? (v) => s.setMode(
                v ? InteractionMode.correction : InteractionMode.inspection,
              )
            : null,
      ),
    ),
    if (!s.correcting) ...[
      const SizedBox(width: 8),
      SegmentedButton<ViewerTool>(
        key: const ValueKey('tb-tool'),
        showSelectedIcon: false,
        style: const ButtonStyle(visualDensity: VisualDensity.compact),
        segments: const [
          ButtonSegment(
            value: ViewerTool.pan,
            icon: Icon(Icons.pan_tool_outlined, size: 18),
            tooltip: 'Pan and select',
          ),
          ButtonSegment(
            value: ViewerTool.select,
            icon: Icon(Icons.highlight_alt, size: 18),
            tooltip: 'Rectangle selection',
          ),
        ],
        selected: {s.tool},
        onSelectionChanged: (v) => s.setTool(v.first),
      ),
    ],
  ];
}

class _PageField extends StatefulWidget {
  const _PageField({required this.state});
  final AppState state;

  @override
  State<_PageField> createState() => _PageFieldState();
}

class _PageFieldState extends State<_PageField> {
  final _controller = TextEditingController();
  final _focus = FocusNode();

  @override
  void dispose() {
    _controller.dispose();
    _focus.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final s = widget.state;
    final nav = s.pageNavigation;
    final text = s.hasDocument && nav.count > 0 ? '${nav.index + 1}' : '';
    if (_controller.text != text && !_focus.hasFocus) {
      _controller.text = text;
    }
    return Row(
      children: [
        SizedBox(
          width: 44,
          height: 30,
          child: TextField(
            key: const ValueKey('tb-page-field'),
            controller: _controller,
            focusNode: _focus,
            enabled: s.hasDocument,
            textAlign: TextAlign.center,
            style: Theme.of(context).textTheme.bodyMedium,
            keyboardType: TextInputType.number,
            inputFormatters: [FilteringTextInputFormatter.digitsOnly],
            decoration: const InputDecoration(
              isDense: true,
              border: OutlineInputBorder(),
              contentPadding: EdgeInsets.all(6),
            ),
            onSubmitted: (v) {
              final n = int.tryParse(v);
              if (n != null) s.goToNavigationPage(n - 1);
              _controller.text = '${s.pageNavigation.index + 1}';
            },
          ),
        ),
        Padding(
          padding: const EdgeInsets.symmetric(horizontal: 6),
          child: Tooltip(
            message: nav.isDigital
                ? 'Pages of the digital score'
                : 'Pages of the imported document',
            child: Text(
              s.hasDocument
                  ? '/ ${nav.count}${nav.isDigital ? ' (digital)' : ''}'
                  : '',
              style: Theme.of(context).textTheme.labelMedium,
            ),
          ),
        ),
      ],
    );
  }
}

// =============================================================================
// Status bar and dialogs
// =============================================================================

class StatusBar extends StatelessWidget {
  const StatusBar({super.key, required this.state});
  final AppState state;

  @override
  Widget build(BuildContext context) {
    final s = state;
    final theme = Theme.of(context);
    final style = theme.textTheme.labelSmall;
    return Container(
      height: 24,
      padding: const EdgeInsets.symmetric(horizontal: 10),
      color: theme.colorScheme.surfaceContainerHighest,
      child: Row(
        children: [
          if (s.running) ...[
            const SizedBox(
              width: 12,
              height: 12,
              child: CircularProgressIndicator(strokeWidth: 2),
            ),
            const SizedBox(width: 6),
            Text(
              '${s.activeRun!.description}${s.runStage != null ? ' — ${s.runStage!.label}' : ''}'
              '${s.runPage != null ? ' (page ${s.runPage! + 1})' : ''}',
              style: style,
            ),
          ] else
            Text(
              s.lastRunSummary ??
                  (s.engineAvailable ? 'Ready' : 'Engine not available'),
              style: style,
            ),
          const Spacer(),
          if (s.dirty)
            Text(
              'Unsaved changes',
              style: style?.copyWith(color: theme.colorScheme.tertiary),
            ),
          if (s.hasDocument) ...[
            const SizedBox(width: 16),
            Text(
              s.pageNavigation.statusText,
              key: const ValueKey('status-page'),
              style: style,
            ),
          ],
        ],
      ),
    );
  }
}

void showAboutNavaSync(BuildContext context) {
  final s = AppScope.read(context);
  showAboutDialog(
    context: context,
    applicationName: 'NavaSync',
    applicationVersion:
        'Application $kAppVersion · Engine ${s.engine?.engineVersion ?? 'not loaded'}',
    children: [
      const Text(
        'Offline optical music recognition. All processing runs locally in the C++ engine.',
      ),
      const SizedBox(height: 8),
      SelectableText(
        'Engine library: ${s.engine?.libraryPath ?? s.engineLoadError ?? '—'}',
      ),
      Text(
        'PDF import: ${s.engine?.pdfSupported == true ? 'available' : 'not available in this build'}',
      ),
    ],
  );
}

void showShortcutsDialog(BuildContext context) {
  const rows = [
    ('Ctrl+O', 'Open document'),
    ('Ctrl+W', 'Close document'),
    ('Ctrl+S / Ctrl+Shift+S', 'Save project / Save project as'),
    ('F5 / Shift+F5', 'Run all stages on this page / all pages'),
    ('Esc', 'Leave full screen, stop recognition, or clear the selection'),
    ('F11', 'Full-screen reading'),
    ('PgUp / PgDn', 'Previous / next page'),
    ('Ctrl+= / Ctrl+-', 'Zoom in / out'),
    ('Ctrl+0 / Ctrl+9', 'Fit page / fit width'),
    ('Ctrl+A', 'Select all visible symbols'),
    ('F3 / Shift+F3', 'Next / previous low-confidence symbol'),
    ('Ctrl+click, Shift+click', 'Toggle / add symbol to the selection'),
    ('Drag (selection tool)', 'Rectangle selection'),
  ];
  showDialog<void>(
    context: context,
    builder: (c) => AlertDialog(
      title: const Text('Keyboard shortcuts'),
      content: SizedBox(
        width: 460,
        child: Column(
          mainAxisSize: MainAxisSize.min,
          children: [
            for (final (k, v) in rows)
              Padding(
                padding: const EdgeInsets.symmetric(vertical: 2),
                child: Row(
                  children: [
                    SizedBox(
                      width: 190,
                      child: Text(
                        k,
                        style: const TextStyle(fontWeight: FontWeight.w600),
                      ),
                    ),
                    Expanded(child: Text(v)),
                  ],
                ),
              ),
          ],
        ),
      ),
      actions: [
        TextButton(
          onPressed: () => Navigator.pop(c),
          child: const Text('Close'),
        ),
      ],
    ),
  );
}
