// Main window: application toolbar, resizable/collapsible side panels, the
// central score workspace and the bottom panel.

import 'dart:ui' show AppExitResponse;

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../models/pipeline.dart';
import '../metronome/metronome_panel.dart';
import '../state/app_state.dart';
import '../state/correction.dart';
import 'actions.dart';
import 'app_scope.dart';
import 'app_toolbar.dart';
import 'bottom_panel.dart';
import 'correction_toolbar.dart';
import 'home/recent_tracker.dart';
import 'left_sidebar.dart';
import 'panel_header.dart';
import 'recognition_toolbar.dart';
import 'score_status_bar.dart';
import 'responsive/form_factor.dart';
import 'responsive/responsive_scope.dart';
import 'responsive/touch_workspace.dart';
import 'practice/performance_panel.dart';
import 'right_sidebar.dart';
import 'viewer.dart';

class Workspace extends StatefulWidget {
  const Workspace({super.key});

  @override
  State<Workspace> createState() => _WorkspaceState();
}

class _WorkspaceState extends State<Workspace> {
  late final AppLifecycleListener _lifecycle;
  RecentTracker? _recents;

  @override
  void didChangeDependencies() {
    super.didChangeDependencies();
    final s = AppScope.read(context);
    if (!identical(_recents?.state, s)) {
      _recents?.dispose();
      _recents = RecentTracker(s);
    }
  }

  @override
  void initState() {
    super.initState();
    _lifecycle = AppLifecycleListener(
      onExitRequested: _onExitRequested,
      // Feature 20: in the background an automatic recognition finishes
      // the page in progress and waits (mobile systems suspend background
      // work); it continues when the application is resumed.
      onResume: () => AppScope.read(context).setAppBackgrounded(false),
      onPause: () {
        final s = AppScope.read(context);
        s.setAppBackgrounded(true);
        // Step 24: the microphone is released when the app is not visible.
        s.performance.interrupt('Stopped: the app went to the background.');
        s.metronome.stop();
      },
      onHide: () {
        final s = AppScope.read(context);
        s.performance.interrupt('Stopped: the app window was hidden.');
        s.metronome.stop();
      },
    );
  }

  @override
  void dispose() {
    _recents?.dispose();
    _lifecycle.dispose();
    super.dispose();
  }

  /// Window close: protect unsaved results.
  Future<AppExitResponse> _onExitRequested() async {
    if (!mounted) return AppExitResponse.exit;
    final metronome = AppScope.read(context).metronome;
    final ok = await AppCommands(context).confirmDiscard('Quit MaestroVision');
    if (ok) metronome.disposeNative();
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
      'MaestroVision',
      if (s.hasDocument) s.scoreDisplayName,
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
              final performance = ListenableBuilder(
                // The metronome too: BPM, measure and count-in are its own.
                listenable: Listenable.merge([s.performance, s.metronome]),
                builder: (context, _) => PerformancePanel(
                  state: s,
                  compact: form != FormFactor.desktop,
                ),
              );
              return ResponsiveScope(
                formFactor: form,
                child: form == FormFactor.desktop
                    ? _DesktopShell(
                        state: s,
                        commands: cmd,
                        score: score,
                        metronome: Column(
                          mainAxisSize: MainAxisSize.min,
                          crossAxisAlignment: CrossAxisAlignment.stretch,
                          children: [metronome, performance],
                        ),
                      )
                    : TouchWorkspace(
                        formFactor: form,
                        commands: cmd,
                        score: score,
                        metronome: metronome,
                        performance: performance,
                      ),
              );
            },
          ),
        ),
      ),
    );
  }
}

/// Desktop: the application toolbar, collapsible and resizable side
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
          // One modern toolbar (the former menu bar and main toolbar);
          // every menu command is in its three-dot menu.
          if (!focus)
            ListenableBuilder(
              listenable: Listenable.merge([s.metronome, s.performance]),
              builder: (context, _) => AppToolbar(commands: commands),
            ),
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
  const SingleActivator(LogicalKeyboardKey.keyN, control: true): cmd.newScore,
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
    if (s.hasDocument) {
      s.setMode(
        s.correcting ? InteractionMode.inspection : InteractionMode.correction,
      );
    }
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
            // The side panels slide closed and open (the score takes the
            // space); their tab, filters and width come back with them.
            CollapsibleSidePanel(
              key: const ValueKey('left-panel'),
              side: PanelSide.left,
              shown: s.leftVisible && fit.left > 0,
              width: fit.left,
              child: LeftSidebar(onCollapse: () => s.togglePanel(left: true)),
            ),
            if (fit.left > 0)
              PanelSplitter(
                axis: Axis.horizontal,
                onDrag: (d) => s.resizePanel(left: fit.left + d),
              ),
            Expanded(
              child: Column(
                children: [
                  // Run Current Page / Run All Pages, directly above the
                  // score whatever the side panels do.
                  // Feature 20: the score status (progress, Cancel, Retry,
                  // Generate Digital Score); the stage-level toolbar only
                  // with the advanced recognition tools.
                  if (s.recognitionSettings.advancedTools)
                    RecognitionToolbar(
                      onDetails: () {
                        if (!s.bottomVisible) s.togglePanel(bottom: true);
                      },
                    )
                  else
                    ScoreStatusBar(
                      onDetails: () {
                        if (!s.bottomVisible) s.togglePanel(bottom: true);
                      },
                    ),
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
            if (fit.right > 0)
              PanelSplitter(
                axis: Axis.horizontal,
                onDrag: (d) => s.resizePanel(right: fit.right - d),
              ),
            CollapsibleSidePanel(
              key: const ValueKey('right-panel'),
              side: PanelSide.right,
              shown: s.rightVisible && fit.right > 0,
              width: fit.right,
              child: RightSidebar(onCollapse: () => s.togglePanel(right: true)),
            ),
          ],
        );
      },
    );
  }
}

/// A desktop side panel that slides closed and open. While shown it
/// follows [width] immediately (dragging the splitter); hiding and showing
/// animate briefly (instant with reduced motion). The panel is removed from
/// the tree once closed, so a hidden panel costs nothing; it reopens at its
/// previous width and tab.
class CollapsibleSidePanel extends StatefulWidget {
  const CollapsibleSidePanel({
    super.key,
    required this.side,
    required this.shown,
    required this.width,
    required this.child,
  });
  final PanelSide side;
  final bool shown;
  final double width;
  final Widget child;

  @override
  State<CollapsibleSidePanel> createState() => _CollapsibleSidePanelState();
}

class _CollapsibleSidePanelState extends State<CollapsibleSidePanel>
    with SingleTickerProviderStateMixin {
  late final AnimationController _open = AnimationController(
    vsync: this,
    duration: const Duration(milliseconds: 160),
    value: widget.shown ? 1 : 0,
  );
  late double _width = widget.width;

  @override
  void didUpdateWidget(CollapsibleSidePanel old) {
    super.didUpdateWidget(old);
    if (widget.shown && widget.width > 0) _width = widget.width;
    if (widget.shown != old.shown) {
      final instant = MediaQuery.maybeDisableAnimationsOf(context) ?? false;
      if (instant) {
        _open.value = widget.shown ? 1 : 0;
      } else if (widget.shown) {
        _open.forward();
      } else {
        _open.reverse();
      }
    }
  }

  @override
  void dispose() {
    _open.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => AnimatedBuilder(
    animation: _open,
    builder: (context, child) {
      final t = Curves.easeOutCubic.transform(_open.value);
      if (t == 0 || _width <= 0) return const SizedBox.shrink();
      return SizedBox(
        width: _width * t,
        child: ClipRect(
          // The content keeps its full width while sliding: no reflow.
          child: OverflowBox(
            alignment: widget.side == PanelSide.left
                ? Alignment.centerRight
                : Alignment.centerLeft,
            minWidth: _width,
            maxWidth: _width,
            child: child,
          ),
        ),
      );
    },
    child: widget.child,
  );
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
    applicationName: 'MaestroVision',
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
    ('Ctrl+O / Ctrl+Shift+O', 'Open document / Open project'),
    ('Ctrl+W', 'Close document'),
    ('Ctrl+S / Ctrl+Shift+S', 'Save project / Save project as'),
    ('Ctrl+Shift+P', 'Export PDF of the digital score'),
    ('F5 / Shift+F5', 'Run all stages on this page / all pages'),
    ('Ctrl+E', 'Correct recognition results (on / off)'),
    ('Ctrl+Z / Ctrl+Shift+Z', 'Undo / redo a correction'),
    ('Esc', 'Leave full screen, stop recognition, or clear the selection'),
    ('F11', 'Full-screen reading'),
    ('PgUp / PgDn', 'Previous / next page'),
    ('Ctrl+= / Ctrl+-', 'Zoom in / out'),
    ('Ctrl+0 / Ctrl+9', 'Fit page / fit width'),
    ('Ctrl+A', 'Select all visible symbols'),
    ('F3 / Shift+F3', 'Next / previous low-confidence symbol'),
    ('Ctrl+Shift+T', 'Tap tempo (metronome)'),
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
