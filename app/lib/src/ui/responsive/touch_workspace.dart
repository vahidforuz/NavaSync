// Tablet and mobile workspaces. The musical score fills the screen; panels
// open as drawers (tablet) or bottom sheets (mobile); a bottom bar gives
// Read / Edit / Annotate and the metronome. The score widget and the
// metronome panel are passed in by the Workspace with global keys, so a
// change of layout (rotation, window resize, split screen) keeps their
// state: zoom, selection, annotations and playback.

import 'package:flutter/material.dart';
import 'package:path/path.dart' as p;

import '../../metronome/metronome_controller.dart';
import '../../metronome/playback_controls.dart';
import '../../state/annotations.dart';
import '../../state/app_state.dart';
import '../../state/correction.dart';
import '../actions.dart';
import '../app_scope.dart';
import '../correction_toolbar.dart';
import '../left_sidebar.dart';
import '../parameters_dialog.dart';
import '../right_sidebar.dart';
import '../workspace.dart' show showAboutNavaSync, showShortcutsDialog;
import 'contextual_edit_bar.dart';
import 'form_factor.dart';
import 'panel_sheets.dart';

class TouchWorkspace extends StatefulWidget {
  const TouchWorkspace({
    super.key,
    required this.formFactor,
    required this.commands,
    required this.score,
    required this.metronome,
  });

  final FormFactor formFactor;
  final AppCommands commands;
  final Widget score;
  final Widget metronome;

  @override
  State<TouchWorkspace> createState() => _TouchWorkspaceState();
}

class _TouchWorkspaceState extends State<TouchWorkspace> {
  final _scaffold = GlobalKey<ScaffoldState>();
  int? _inspectorRequests;

  bool get _mobile => widget.formFactor == FormFactor.mobile;

  /// "Edit properties…" (context menus) brings the inspector forward: on
  /// touch layouts it lives in a drawer or a sheet.
  void _followInspectorRequests(AppState s) {
    final seen = _inspectorRequests;
    _inspectorRequests = s.inspectorRequests;
    if (seen == null || seen == s.inspectorRequests) return;
    WidgetsBinding.instance.addPostFrameCallback((_) {
      if (!mounted) return;
      _openInspector();
    });
  }

  void _openPages() {
    if (_mobile) {
      showPagesSheet(context);
    } else {
      _scaffold.currentState?.openDrawer();
    }
  }

  void _openInspector() {
    if (_mobile) {
      showInspectorSheet(context);
    } else {
      _scaffold.currentState?.openEndDrawer();
    }
  }

  void _setMode(AppState s, ScoreInteractionMode mode) {
    final view = ResponsivePolicy.viewForInteraction(
      mode,
      current: s.preview.mode,
      hasDigitalScore: s.preview.result != null,
    );
    if (view != null) s.preview.setMode(view);
    s.setScoreInteractionMode(mode);
    if (mode == ScoreInteractionMode.edit &&
        s.preview.result == null &&
        s.hasDocument) {
      ScaffoldMessenger.of(context).showSnackBar(
        SnackBar(
          content: Text(
            s.canGeneratePreview
                ? 'Notes are edited on the digital score. Generate it first.'
                : 'Notes can be edited once the recognition has reached the Duration stage.',
          ),
          action: s.canGeneratePreview
              ? SnackBarAction(
                  label: 'Generate',
                  onPressed: () async {
                    s.preview.setMode(ScoreMode.digital);
                    await s.generatePreview();
                  },
                )
              : null,
        ),
      );
    }
  }

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    _followInspectorRequests(s);
    final focus = s.focusMode;
    final editing = s.annotations.mode == ScoreInteractionMode.edit;
    final mq = MediaQuery.of(context);
    return Scaffold(
      key: _scaffold,
      drawer: _mobile
          ? null
          : const Drawer(width: 340, child: SafeArea(child: LeftSidebar())),
      endDrawer: _mobile
          ? null
          : const Drawer(width: 380, child: SafeArea(child: RightSidebar())),
      appBar: focus
          ? null
          : _TopBar(
              mobile: _mobile,
              commands: widget.commands,
              onPages: _openPages,
              onInspector: _openInspector,
            ),
      body: SafeArea(
        top: focus,
        bottom: false,
        child: Column(
          children: [
            if (s.running) _RunStrip(state: s),
            if (!_mobile && !focus) widget.metronome,
            if (s.correcting && s.hasDocument && !focus) ...[
              const CorrectionToolbar(),
              const Divider(height: 1),
            ],
            Expanded(
              child: Stack(
                children: [
                  Positioned.fill(child: widget.score),
                  if (focus)
                    Positioned(
                      top: 8,
                      right: 8,
                      child: _ExitFullScreen(state: s),
                    ),
                ],
              ),
            ),
            // The metronome sits below the score on phones (thumb reach)
            // and never covers it; it scrolls when it is taller than the
            // space allowed.
            if (_mobile || focus)
              ConstrainedBox(
                constraints: BoxConstraints(maxHeight: mq.size.height * 0.42),
                child: SingleChildScrollView(child: widget.metronome),
              ),
            if (editing && ContextualEditBar.visibleFor(s) && !focus)
              ContextualEditBar(state: s),
          ],
        ),
      ),
      bottomNavigationBar: focus
          ? null
          : _BottomBar(
              mobile: _mobile,
              state: s,
              onPages: _openPages,
              onMode: (m) => _setMode(s, m),
              onMore: () => _showMoreTools(context, s),
            ),
    );
  }

  /// "More tools": the less frequent and technical functions.
  Future<void> _showMoreTools(BuildContext context, AppState s) {
    final cmd = widget.commands;
    final doc = s.hasDocument;
    final idle = !s.running;
    return showWorkspaceSheet(
      context,
      title: 'More tools',
      heightFactor: 0.7,
      child: Builder(
        builder: (sheet) {
          void run(VoidCallback f) {
            Navigator.pop(sheet);
            f();
          }

          Widget tile(
            IconData icon,
            String title,
            VoidCallback? f, {
            String? subtitle,
          }) => ListTile(
            leading: Icon(icon),
            title: Text(title),
            subtitle: subtitle == null ? null : Text(subtitle),
            enabled: f != null,
            onTap: f == null ? null : () => run(f),
          );
          return ListView(
            children: [
              tile(Icons.view_list_outlined, 'Pages', _openPages),
              tile(
                Icons.info_outline,
                'Inspector and properties',
                doc ? _openInspector : null,
              ),
              tile(
                Icons.layers_outlined,
                'Overlays',
                doc ? () => showOverlaysSheet(context) : null,
              ),
              tile(
                Icons.monitor_heart_outlined,
                'Recognition and diagnostics',
                () => showDiagnosticsSheet(context),
                subtitle:
                    'Pipeline, progress, log, warnings, errors, statistics',
              ),
              const Divider(),
              tile(
                Icons.play_arrow,
                'Run recognition on this page',
                doc && idle ? cmd.runPage : null,
              ),
              tile(
                Icons.fast_forward,
                'Run recognition on all pages',
                doc && idle ? cmd.runAll : null,
              ),
              tile(Icons.stop, 'Stop recognition', s.running ? cmd.stop : null),
              tile(
                s.correcting ? Icons.check_box : Icons.check_box_outline_blank,
                'Correct recognition results',
                doc
                    ? () => s.setMode(
                        s.correcting
                            ? InteractionMode.inspection
                            : InteractionMode.correction,
                      )
                    : null,
                subtitle: 'Add, move, delete and link recognised symbols',
              ),
              tile(
                Icons.tune,
                'Recognition parameters',
                s.engineAvailable ? () => showParametersDialog(context) : null,
              ),
              const Divider(),
              tile(
                Icons.file_download_outlined,
                'Export recognition results',
                doc && idle ? cmd.exportResults : null,
              ),
              tile(
                Icons.picture_as_pdf_outlined,
                'Export PDF',
                cmd.canExportPdf ? cmd.exportPdf : null,
                subtitle: 'Clean score with your edits; save, share or print',
              ),
              tile(
                Icons.image_outlined,
                'Export current view with overlays (PNG)',
                doc ? cmd.exportViewImage : null,
              ),
              tile(Icons.delete_sweep_outlined, 'Clear log', s.clearLog),
            ],
          );
        },
      ),
    );
  }
}

// =============================================================================
// Top bar
// =============================================================================

class _TopBar extends StatelessWidget implements PreferredSizeWidget {
  const _TopBar({
    required this.mobile,
    required this.commands,
    required this.onPages,
    required this.onInspector,
  });
  final bool mobile;
  final AppCommands commands;
  final VoidCallback onPages;
  final VoidCallback onInspector;

  @override
  Size get preferredSize => const Size.fromHeight(56);

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final cmd = commands;
    final theme = Theme.of(context);
    final doc = s.hasDocument;
    final idle = !s.running;
    final name = doc
        ? p.basename(s.projectPath ?? s.documentPath!)
        : 'NavaSync';
    final status = !doc
        ? null
        : s.running
        ? 'Recognising…'
        : s.dirty
        ? 'Unsaved changes'
        : (s.projectPath != null ? 'Saved' : 'Not saved as a project');
    return AppBar(
      toolbarHeight: 56,
      titleSpacing: mobile && doc ? 0 : null,
      leading: mobile
          ? (doc
                ? IconButton(
                    key: const ValueKey('touch-close'),
                    tooltip: 'Close document',
                    icon: const Icon(Icons.arrow_back),
                    onPressed: idle ? cmd.closeDocument : null,
                  )
                : null)
          : IconButton(
              key: const ValueKey('touch-pages-drawer'),
              tooltip: 'Pages and pipeline',
              icon: const Icon(Icons.menu),
              onPressed: onPages,
            ),
      title: Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        mainAxisSize: MainAxisSize.min,
        children: [
          Text(
            name,
            maxLines: 1,
            overflow: TextOverflow.ellipsis,
            style: theme.textTheme.titleMedium,
          ),
          if (status != null)
            Text(
              status,
              key: const ValueKey('touch-save-status'),
              maxLines: 1,
              overflow: TextOverflow.ellipsis,
              style: theme.textTheme.labelSmall?.copyWith(
                color: s.dirty
                    ? theme.colorScheme.tertiary
                    : theme.colorScheme.onSurfaceVariant,
              ),
            ),
        ],
      ),
      actions: [
        if (!mobile) ...[
          _UndoRedo(state: s),
          _ViewMenu(state: s),
          if (!doc)
            IconButton(
              tooltip: 'Open document',
              icon: const Icon(Icons.folder_open),
              onPressed: idle ? () => cmd.openDocument() : null,
            ),
        ],
        if (!doc && mobile)
          IconButton(
            key: const ValueKey('touch-open'),
            tooltip: 'Open document',
            icon: const Icon(Icons.folder_open),
            onPressed: idle ? () => cmd.openDocument() : null,
          ),
        if (doc)
          IconButton(
            key: const ValueKey('touch-save'),
            tooltip: s.dirty
                ? 'Save project (unsaved changes)'
                : 'Save project',
            icon: Badge(
              isLabelVisible: s.dirty,
              smallSize: 8,
              child: const Icon(Icons.save_outlined),
            ),
            onPressed: idle ? () => cmd.saveProject() : null,
          ),
        if (!mobile)
          IconButton(
            tooltip: 'Inspector and properties',
            icon: const Icon(Icons.info_outline),
            onPressed: doc ? onInspector : null,
          ),
        if (!mobile)
          IconButton(
            key: const ValueKey('touch-fullscreen'),
            tooltip: 'Full-screen reading',
            icon: const Icon(Icons.fullscreen),
            onPressed: doc ? () => s.setFocusMode(true) : null,
          ),
        _MoreMenu(mobile: mobile, commands: cmd),
      ],
    );
  }
}

/// Undo / Redo of the history that matches the current mode: annotations,
/// musical edits or recognition corrections.
class _UndoRedo extends StatelessWidget {
  const _UndoRedo({required this.state});
  final AppState state;

  @override
  Widget build(BuildContext context) {
    final s = state;
    final target = ResponsivePolicy.undoTarget(
      mode: s.annotations.mode,
      correcting: s.correcting,
    );
    final (VoidCallback? undo, VoidCallback? redo) = switch (target) {
      UndoTarget.annotations => (
        s.annotations.canUndo ? s.annotations.undo : null,
        s.annotations.canRedo ? s.annotations.redo : null,
      ),
      UndoTarget.music => (
        s.canEditMusic && s.corrections.canUndo ? s.undoMusicEdit : null,
        s.canEditMusic && s.corrections.canRedo ? s.redoMusicEdit : null,
      ),
      UndoTarget.recognition => (
        s.corrections.canUndo ? s.undoCorrection : null,
        s.corrections.canRedo ? s.redoCorrection : null,
      ),
      UndoTarget.none => (null, null),
    };
    return Row(
      mainAxisSize: MainAxisSize.min,
      children: [
        IconButton(
          key: const ValueKey('touch-undo'),
          tooltip: 'Undo',
          icon: const Icon(Icons.undo),
          onPressed: undo,
        ),
        IconButton(
          key: const ValueKey('touch-redo'),
          tooltip: 'Redo',
          icon: const Icon(Icons.redo),
          onPressed: redo,
        ),
      ],
    );
  }
}

class _ViewMenu extends StatelessWidget {
  const _ViewMenu({required this.state});
  final AppState state;

  @override
  Widget build(BuildContext context) {
    final s = state;
    return PopupMenuButton<ScoreMode>(
      key: const ValueKey('touch-view'),
      tooltip: 'View: ${s.preview.mode.label}',
      enabled: s.hasDocument,
      icon: const Icon(Icons.visibility_outlined),
      initialValue: s.preview.mode,
      onSelected: s.preview.setMode,
      itemBuilder: (_) => [
        for (final m in ScoreMode.values)
          CheckedPopupMenuItem(
            value: m,
            checked: s.preview.mode == m,
            child: Text(m.label),
          ),
      ],
    );
  }
}

class _MoreMenu extends StatelessWidget {
  const _MoreMenu({required this.mobile, required this.commands});
  final bool mobile;
  final AppCommands commands;

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final cmd = commands;
    final doc = s.hasDocument;
    final idle = !s.running;
    final target = ResponsivePolicy.undoTarget(
      mode: s.annotations.mode,
      correcting: s.correcting,
    );
    PopupMenuItem<VoidCallback> item(
      String label,
      VoidCallback? f, {
      IconData? icon,
    }) => PopupMenuItem<VoidCallback>(
      value: f,
      enabled: f != null,
      child: ListTile(
        dense: true,
        contentPadding: EdgeInsets.zero,
        leading: Icon(icon ?? Icons.circle_outlined, size: 20),
        title: Text(label),
      ),
    );
    PopupMenuItem<VoidCallback> check(String label, bool v, VoidCallback f) =>
        CheckedPopupMenuItem<VoidCallback>(
          value: f,
          checked: v,
          child: Text(label),
        );
    return PopupMenuButton<VoidCallback>(
      key: const ValueKey('touch-more'),
      tooltip: 'More options',
      icon: const Icon(Icons.more_vert),
      onSelected: (f) => f(),
      itemBuilder: (_) => [
        item(
          'Open document…',
          idle ? () => cmd.openDocument() : null,
          icon: Icons.folder_open,
        ),
        item(
          'Open project…',
          idle ? () => cmd.openProject() : null,
          icon: Icons.inventory_2_outlined,
        ),
        item(
          'Save project as…',
          doc && idle ? () => cmd.saveProject(saveAs: true) : null,
          icon: Icons.save_as_outlined,
        ),
        if (!mobile)
          item(
            'Close document',
            doc && idle ? cmd.closeDocument : null,
            icon: Icons.close,
          ),
        if (mobile) ...[
          const PopupMenuDivider(),
          item('Undo', switch (target) {
            UndoTarget.annotations when s.annotations.canUndo =>
              s.annotations.undo,
            UndoTarget.music when s.canEditMusic && s.corrections.canUndo =>
              s.undoMusicEdit,
            UndoTarget.recognition when s.corrections.canUndo =>
              s.undoCorrection,
            _ => null,
          }, icon: Icons.undo),
          item('Redo', switch (target) {
            UndoTarget.annotations when s.annotations.canRedo =>
              s.annotations.redo,
            UndoTarget.music when s.canEditMusic && s.corrections.canRedo =>
              s.redoMusicEdit,
            UndoTarget.recognition when s.corrections.canRedo =>
              s.redoCorrection,
            _ => null,
          }, icon: Icons.redo),
          const PopupMenuDivider(),
          for (final m in ScoreMode.values)
            check('View: ${m.label}', s.preview.mode == m, () {
              if (doc) s.preview.setMode(m);
            }),
          item(
            'Full-screen reading',
            doc ? () => s.setFocusMode(true) : null,
            icon: Icons.fullscreen,
          ),
        ],
        const PopupMenuDivider(),
        for (final (label, mode) in const [
          ('Theme: system', ThemeMode.system),
          ('Theme: light', ThemeMode.light),
          ('Theme: dark', ThemeMode.dark),
        ])
          check(label, s.themeMode == mode, () => s.setThemeMode(mode)),
        const PopupMenuDivider(),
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
    );
  }
}

// =============================================================================
// Bottom bar
// =============================================================================

class _BottomBar extends StatelessWidget {
  const _BottomBar({
    required this.mobile,
    required this.state,
    required this.onPages,
    required this.onMode,
    required this.onMore,
  });
  final bool mobile;
  final AppState state;
  final VoidCallback onPages;
  final ValueChanged<ScoreInteractionMode> onMode;
  final VoidCallback onMore;

  @override
  Widget build(BuildContext context) => ListenableBuilder(
    listenable: state.metronome,
    builder: (context, _) => _build(context),
  );

  Widget _build(BuildContext context) {
    final s = state;
    final doc = s.hasDocument;
    final mode = s.annotations.mode;
    final m = s.metronome;
    Widget dest(
      String key,
      IconData icon,
      IconData selectedIcon,
      String label,
      bool selected,
      VoidCallback? onTap,
    ) => Expanded(
      child: _NavItem(
        key: ValueKey(key),
        icon: icon,
        selectedIcon: selectedIcon,
        label: label,
        selected: selected,
        onTap: onTap,
      ),
    );
    final scheme = Theme.of(context).colorScheme;
    // Large system text still fits the fixed-height bar: labels scale up to
    // 1.4×; the tooltips and semantics labels carry the full text.
    return MediaQuery.withClampedTextScaling(
      maxScaleFactor: 1.4,
      child: Material(
        color: scheme.surfaceContainer,
        child: SafeArea(
          top: false,
          child: SizedBox(
            height: 68,
            child: Row(
              children: [
                if (!mobile)
                  dest(
                    'nav-pages',
                    Icons.view_list_outlined,
                    Icons.view_list,
                    'Pages',
                    false,
                    doc ? onPages : null,
                  ),
                dest(
                  'nav-read',
                  Icons.chrome_reader_mode_outlined,
                  Icons.chrome_reader_mode,
                  'Read',
                  mode == ScoreInteractionMode.read,
                  doc ? () => onMode(ScoreInteractionMode.read) : null,
                ),
                dest(
                  'nav-edit',
                  Icons.edit_outlined,
                  Icons.edit,
                  'Edit',
                  mode == ScoreInteractionMode.edit,
                  doc ? () => onMode(ScoreInteractionMode.edit) : null,
                ),
                dest(
                  'nav-annotate',
                  Icons.draw_outlined,
                  Icons.draw,
                  'Annotate',
                  mode == ScoreInteractionMode.annotate,
                  doc ? () => onMode(ScoreInteractionMode.annotate) : null,
                ),
                if (!mobile)
                  dest(
                    'nav-metronome',
                    Icons.av_timer_outlined,
                    Icons.av_timer,
                    'Metronome',
                    m.panelOpen,
                    () => m.panelOpen ? m.hidePanel() : m.showPanel(),
                  ),
                dest(
                  'nav-more',
                  Icons.more_horiz,
                  Icons.more_horiz,
                  mobile ? 'More' : 'More tools',
                  false,
                  onMore,
                ),
                if (mobile)
                  Padding(
                    padding: const EdgeInsets.only(right: 8, left: 4),
                    child: _MobileMetronomeControl(metronome: m),
                  ),
              ],
            ),
          ),
        ),
      ),
    );
  }
}

/// Phones: the dedicated playback control at the end of the bottom bar.
/// While the metronome panel is closed it opens it; once open, the panel
/// (above the bar) carries Play/Pause and Stop.
class _MobileMetronomeControl extends StatelessWidget {
  const _MobileMetronomeControl({required this.metronome});
  final MetronomeController metronome;

  @override
  Widget build(BuildContext context) => ListenableBuilder(
    listenable: metronome,
    builder: (context, _) {
      final m = metronome;
      if (m.panelOpen) {
        return IconButton.filledTonal(
          key: const ValueKey('nav-metronome'),
          tooltip: 'Hide metronome',
          iconSize: 24,
          constraints: const BoxConstraints(minWidth: 48, minHeight: 48),
          icon: const Icon(Icons.keyboard_arrow_down),
          onPressed: m.hidePanel,
        );
      }
      return IconButton(
        key: const ValueKey('nav-metronome'),
        tooltip: 'Metronome',
        style: IconButton.styleFrom(
          backgroundColor: PlaybackColors.play,
          foregroundColor: PlaybackColors.icon,
          fixedSize: const Size(48, 48),
        ),
        icon: const Icon(Icons.av_timer),
        onPressed: m.showPanel,
      );
    },
  );
}

class _NavItem extends StatelessWidget {
  const _NavItem({
    super.key,
    required this.icon,
    required this.selectedIcon,
    required this.label,
    required this.selected,
    required this.onTap,
  });
  final IconData icon, selectedIcon;
  final String label;
  final bool selected;
  final VoidCallback? onTap;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final scheme = theme.colorScheme;
    final enabled = onTap != null;
    final fg = !enabled
        ? scheme.onSurface.withValues(alpha: 0.38)
        : selected
        ? scheme.onSecondaryContainer
        : scheme.onSurfaceVariant;
    return Semantics(
      button: true,
      selected: selected,
      label: label,
      excludeSemantics: true,
      child: Tooltip(
        message: label,
        child: InkWell(
          onTap: onTap,
          customBorder: const StadiumBorder(),
          child: ConstrainedBox(
            constraints: const BoxConstraints(minHeight: 56),
            child: Column(
              mainAxisAlignment: MainAxisAlignment.center,
              children: [
                // The selected destination has a filled pill, a filled icon
                // and a bold label: never colour alone.
                AnimatedContainer(
                  duration: const Duration(milliseconds: 150),
                  width: 56,
                  height: 30,
                  decoration: BoxDecoration(
                    color: selected
                        ? scheme.secondaryContainer
                        : Colors.transparent,
                    borderRadius: BorderRadius.circular(15),
                  ),
                  child: Icon(selected ? selectedIcon : icon, color: fg),
                ),
                const SizedBox(height: 3),
                Text(
                  label,
                  maxLines: 1,
                  overflow: TextOverflow.ellipsis,
                  style: theme.textTheme.labelSmall?.copyWith(
                    color: fg,
                    fontWeight: selected ? FontWeight.w700 : FontWeight.w500,
                  ),
                ),
              ],
            ),
          ),
        ),
      ),
    );
  }
}

// =============================================================================
// Small pieces
// =============================================================================

/// A recognition is running: a thin progress line and what is happening,
/// tappable for the diagnostics.
class _RunStrip extends StatelessWidget {
  const _RunStrip({required this.state});
  final AppState state;

  @override
  Widget build(BuildContext context) {
    final s = state;
    final theme = Theme.of(context);
    final text =
        '${s.activeRun?.description ?? 'Recognition'}'
        '${s.runStage != null ? ' — ${s.runStage!.label}' : ''}'
        '${s.runPage != null ? ' (page ${s.runPage! + 1})' : ''}';
    return Material(
      color: theme.colorScheme.surfaceContainerHigh,
      child: InkWell(
        onTap: () => showDiagnosticsSheet(context, initialTab: 1),
        child: Column(
          mainAxisSize: MainAxisSize.min,
          children: [
            const LinearProgressIndicator(minHeight: 2),
            SizedBox(
              height: 36,
              child: Row(
                children: [
                  const SizedBox(width: 12),
                  Expanded(
                    child: Text(
                      text,
                      maxLines: 1,
                      overflow: TextOverflow.ellipsis,
                      style: theme.textTheme.labelMedium,
                    ),
                  ),
                  TextButton(onPressed: s.cancelRun, child: const Text('Stop')),
                ],
              ),
            ),
          ],
        ),
      ),
    );
  }
}

class _ExitFullScreen extends StatelessWidget {
  const _ExitFullScreen({required this.state});
  final AppState state;

  @override
  Widget build(BuildContext context) => ListenableBuilder(
    listenable: state.metronome,
    builder: (context, _) => _build(context),
  );

  Widget _build(BuildContext context) => Material(
    color: Theme.of(context).colorScheme.surfaceContainerHigh
        .withValues(alpha: 0.92),
    shape: const StadiumBorder(),
    elevation: 1,
    child: Row(
      mainAxisSize: MainAxisSize.min,
      children: [
        IconButton(
          tooltip: state.metronome.panelOpen ? 'Hide metronome' : 'Metronome',
          icon: const Icon(Icons.av_timer),
          onPressed: state.metronome.panelOpen
              ? state.metronome.hidePanel
              : state.metronome.showPanel,
        ),
        IconButton(
          key: const ValueKey('exit-fullscreen'),
          tooltip: 'Exit full-screen reading (Esc)',
          icon: const Icon(Icons.fullscreen_exit),
          onPressed: () => state.setFocusMode(false),
        ),
      ],
    ),
  );
}
