// Tablet and mobile workspaces.
//
// Without a document: the home screen (import, recent scores, practice,
// settings). With a document: the score workspace, where the score fills
// the screen and four colour-coded modes (Read indigo, Edit sky blue,
// Annotate purple, Practice emerald) bring their own floating toolbar.
// Phones and portrait tablets switch modes in a rounded bottom bar;
// landscape tablets use a navigation rail with collapsible inline page and
// inspector panels. Technical tools live in the Recognition workspace.
//
// The score widget is passed in by the Workspace under a global key, so a
// change of layout (rotation, resize, split screen) or of mode keeps its
// state: zoom, scroll, selection, annotations and playback. Every button
// calls existing AppState, AppCommands, MetronomeController or
// AnnotationController operations.

import 'package:flutter/material.dart';
import 'package:path/path.dart' as p;

import '../../state/app_state.dart';
import '../actions.dart';
import '../app_menu.dart';
import '../app_scope.dart';
import '../correction_toolbar.dart';
import '../design/components.dart';
import '../design/tokens.dart';
import '../editing/adaptive_toolbars.dart';
import '../home/home_screen.dart' show HomeScreen;
import '../left_sidebar.dart';
import '../mode_selector.dart';
import '../practice/practice_bar.dart';
import '../recognition_toolbar.dart';
import '../score_status_bar.dart';
import '../right_sidebar.dart';
import 'form_factor.dart';
import 'panel_sheets.dart';
import 'recognition_workspace.dart';

/// Accent, icons and description of each workspace mode.
extension WorkspaceModeStyle on WorkspaceMode {
  ModeAccent get accent => switch (this) {
    WorkspaceMode.read => ModeAccent.read,
    WorkspaceMode.edit => ModeAccent.edit,
    WorkspaceMode.annotate => ModeAccent.annotate,
    WorkspaceMode.practice => ModeAccent.practice,
  };

  /// The same icons as the desktop mode selector (one icon per mode, not
  /// changed by the selection).
  IconData get icon => switch (this) {
    WorkspaceMode.read => ScoreModes.readIcon,
    WorkspaceMode.edit => ScoreModes.editIcon,
    WorkspaceMode.annotate => ScoreModes.annotateIcon,
    WorkspaceMode.practice => Icons.av_timer_outlined,
  };

  String get description => switch (this) {
    WorkspaceMode.read => 'Read the score',
    WorkspaceMode.edit => 'Edit notes and rests of the digital score',
    WorkspaceMode.annotate => 'Write and highlight on the score',
    WorkspaceMode.practice => 'Practice with the metronome',
  };

  String get key => switch (this) {
    WorkspaceMode.read => 'nav-read',
    WorkspaceMode.edit => 'nav-edit',
    WorkspaceMode.annotate => 'nav-annotate',
    WorkspaceMode.practice => 'nav-practice',
  };
}

/// The touch modes for the shared mode selector.
final List<ModeOption<WorkspaceMode>> _modeOptions = [
  for (final m in WorkspaceMode.values)
    ModeOption(
      value: m,
      label: m.label,
      icon: m.icon,
      accent: m.accent,
      description: m.description,
      key: ValueKey(m.key),
    ),
];

class TouchWorkspace extends StatelessWidget {
  const TouchWorkspace({
    super.key,
    required this.formFactor,
    required this.commands,
    required this.score,
    required this.metronome,
    this.performance = const SizedBox.shrink(),
  });

  final FormFactor formFactor;
  final AppCommands commands;
  final Widget score;

  /// The desktop metronome panel. Touch layouts use the Practice bar
  /// instead (the same controller), so it is not placed here.
  final Widget metronome;

  /// Step 24: the Performance Evaluation panel (shown above the score's
  /// bottom edge while open; the score stays first).
  final Widget performance;

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final atHome = !s.hasDocument && !s.opening;
    // No cross-fade here: the score subtree has a global key and must
    // never exist twice, even for the length of a transition.
    return atHome
        ? HomeScreen(key: const ValueKey('home'), commands: commands)
        : ScoreWorkspace(
            key: const ValueKey('score-workspace'),
            formFactor: formFactor,
            commands: commands,
            score: score,
            performance: performance,
          );
  }
}

class ScoreWorkspace extends StatefulWidget {
  const ScoreWorkspace({
    super.key,
    required this.formFactor,
    required this.commands,
    required this.score,
    this.performance = const SizedBox.shrink(),
  });
  final FormFactor formFactor;
  final AppCommands commands;
  final Widget score;
  final Widget performance;

  @override
  State<ScoreWorkspace> createState() => _ScoreWorkspaceState();
}

class _ScoreWorkspaceState extends State<ScoreWorkspace> {
  final _scaffold = GlobalKey<ScaffoldState>();
  int? _inspectorRequests;

  // Landscape tablets: inline panels, closed by default in Read and
  // Practice, opened by the user (kept per session).
  bool _pagesOpen = false;
  bool _inspectorOpen = false;

  AppCommands get _cmd => widget.commands;

  /// "Edit properties…" (context menus) brings the inspector forward.
  void _followInspectorRequests(AppState s, TouchLayout layout) {
    final seen = _inspectorRequests;
    _inspectorRequests = s.inspectorRequests;
    if (seen == null || seen == s.inspectorRequests) return;
    WidgetsBinding.instance.addPostFrameCallback((_) {
      if (!mounted) return;
      _openInspector(layout);
    });
  }

  void _openPages(TouchLayout layout) {
    switch (layout) {
      case TouchLayout.phone:
        showPagesSheet(context);
      case TouchLayout.tabletPortrait:
        _scaffold.currentState?.openDrawer();
      case TouchLayout.tabletLandscape:
        setState(() => _pagesOpen = !_pagesOpen);
    }
  }

  void _openInspector(TouchLayout layout) {
    switch (layout) {
      case TouchLayout.phone:
        showInspectorSheet(context);
      case TouchLayout.tabletPortrait:
        _scaffold.currentState?.openEndDrawer();
      case TouchLayout.tabletLandscape:
        setState(() => _inspectorOpen = true);
    }
  }

  void _setMode(AppState s, WorkspaceMode mode) {
    final m = s.metronome;
    // Practice opens the metronome; other modes close its bar but never
    // stop a running metronome (the mini player keeps it in reach).
    if (mode.metronomeOpen && !m.panelOpen) m.showPanel();
    if (!mode.metronomeOpen && m.panelOpen) m.hidePanel();
    final interaction = mode.interaction;
    final view = ResponsivePolicy.viewForInteraction(
      interaction,
      current: s.preview.mode,
      hasDigitalScore: s.preview.result != null,
    );
    if (view != null) s.preview.setMode(view);
    s.setScoreInteractionMode(interaction);
    // Read and Practice give the width back to the score.
    if (!mode.sidePanelsByDefault && (_inspectorOpen || _pagesOpen)) {
      setState(() => _inspectorOpen = _pagesOpen = false);
    }
    if (mode == WorkspaceMode.edit &&
        s.preview.result == null &&
        s.hasDocument) {
      ScaffoldMessenger.of(context).showSnackBar(
        SnackBar(
          content: Text(
            s.autoRecognition.active
                ? 'Notes are edited on the digital score. It appears as soon as the first page is recognized.'
                : s.canGeneratePreview
                ? 'Notes are edited on the digital score. Generate it first.'
                : 'Notes can be edited once the score has been recognized.',
          ),
          action: s.canGeneratePreview
              ? SnackBarAction(
                  label: 'Generate',
                  onPressed: () async {
                    s.preview.setMode(ScoreMode.digital);
                    await s.generatePreview();
                  },
                )
              : s.recognitionSettings.advancedTools
              ? SnackBarAction(
                  label: 'Recognize',
                  onPressed: () => openRecognitionWorkspace(context),
                )
              : s.autoRecognition.active
              ? null
              : SnackBarAction(
                  label: 'Generate',
                  onPressed: () => s.startAutomaticRecognition(),
                ),
        ),
      );
    }
  }

  _PanelOpenListenable? _panel;

  @override
  void dispose() {
    _panel?.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    if (!identical(_panel?.state, s)) {
      _panel?.dispose();
      _panel = _PanelOpenListenable(s);
    }
    return ListenableBuilder(
      // The mode depends on the metronome panel; the metronome's beats do
      // not reach here (only panelOpen changes matter, and the bars listen
      // to the metronome themselves).
      listenable: _panel!,
      builder: (context, _) => LayoutBuilder(
        builder: (context, box) =>
            _build(context, s, TouchLayout.of(box.biggest), box),
      ),
    );
  }

  Widget _build(
    BuildContext context,
    AppState s,
    TouchLayout layout,
    BoxConstraints box,
  ) {
    _followInspectorRequests(s, layout);
    final focus = s.focusMode;
    final mode = WorkspaceMode.of(
      interaction: s.annotations.mode,
      metronomeOpen: s.metronome.panelOpen,
    );
    final rail = layout.usesRail && !focus;
    final panelWidth = TouchPolicy.inlinePanelWidth(
      box.maxWidth - (rail ? 88 : 0),
      panels: (_pagesOpen ? 1 : 0) + (_inspectorOpen ? 1 : 0),
    );
    final scoreArea = _ScoreArea(
      state: s,
      layout: layout,
      mode: mode,
      score: widget.score,
      performance: widget.performance,
      commands: _cmd,
      onMode: (m) => _setMode(s, m),
      onPages: () => _openPages(layout),
    );
    return Scaffold(
      key: _scaffold,
      backgroundColor: NavaColors.canvas(Theme.of(context).brightness),
      drawer: layout == TouchLayout.tabletPortrait
          ? Drawer(
              width: 340,
              child: SafeArea(
                child: Builder(
                  builder: (drawer) => LeftSidebar(
                    onCollapse: () => Scaffold.of(drawer).closeDrawer(),
                  ),
                ),
              ),
            )
          : null,
      endDrawer: layout == TouchLayout.tabletPortrait
          ? Drawer(
              width: 380,
              child: SafeArea(
                child: Builder(
                  builder: (drawer) => RightSidebar(
                    onCollapse: () => Scaffold.of(drawer).closeEndDrawer(),
                  ),
                ),
              ),
            )
          : null,
      appBar: focus
          ? null
          : _TopBar(
              layout: layout,
              mode: mode,
              commands: _cmd,
              onPages: () => _openPages(layout),
              onInspector: () => layout.usesRail
                  ? setState(() => _inspectorOpen = !_inspectorOpen)
                  : _openInspector(layout),
              inspectorOpen: _inspectorOpen,
              pagesOpen: _pagesOpen,
              onMore: () => _showMoreOptions(context, s, layout),
            ),
      body: SafeArea(
        top: focus,
        bottom: false,
        left: !rail,
        child: Row(
          children: [
            if (rail)
              _ModeRail(
                state: s,
                mode: mode,
                onMode: (m) => _setMode(s, m),
                pagesOpen: _pagesOpen,
                inspectorOpen: _inspectorOpen,
                onPages: () => setState(() => _pagesOpen = !_pagesOpen),
                onInspector: () =>
                    setState(() => _inspectorOpen = !_inspectorOpen),
              ),
            if (rail && _pagesOpen && panelWidth > 0)
              _InlinePanel(
                key: const ValueKey('inline-pages'),
                width: panelWidth,
                child: LeftSidebar(
                  onCollapse: () => setState(() => _pagesOpen = false),
                ),
              ),
            Expanded(child: scoreArea),
            if (rail && _inspectorOpen && panelWidth > 0)
              _InlinePanel(
                key: const ValueKey('inline-inspector'),
                width: panelWidth,
                child: RightSidebar(
                  onCollapse: () => setState(() => _inspectorOpen = false),
                ),
              ),
          ],
        ),
      ),
      bottomNavigationBar: focus || rail
          ? null
          : _ModeBar(
              state: s,
              mode: mode,
              compact: layout.isPhone,
              onMode: (m) => _setMode(s, m),
            ),
    );
  }

  /// The three-dot menu: every application command by category (File,
  /// Edit, View, Recognition, Tools, Settings, Help & About), shared with the
  /// desktop menu; here with the touch layout's sheets for pages, the
  /// inspector, export, overlays and the recognition workspace.
  Future<void> _showMoreOptions(
    BuildContext context,
    AppState s,
    TouchLayout layout,
  ) => showAppMenuSheet(
    context,
    title: 'Menu',
    build: (sheet) => appMenuCategories(
      sheet,
      _cmd,
      touch: true,
      onPages: () => _openPages(layout),
      onInspector: () => _openInspector(layout),
      onExport: () => _showExport(context, s),
      onOverlays: () => showOverlaysSheet(context),
      // The recognition workspace (pipeline, log) is an advanced tool.
      onRecognitionWorkspace: s.recognitionSettings.advancedTools
          ? () => openRecognitionWorkspace(context)
          : null,
    ),
  );

  Future<void> _showExport(BuildContext context, AppState s) =>
      showWorkspaceSheet(
        context,
        title: 'Export',
        icon: Icons.ios_share_rounded,
        heightFactor: 0.5,
        child: Builder(
          builder: (sheet) {
            void run(VoidCallback f) {
              Navigator.pop(sheet);
              f();
            }

            return ListView(
              padding: const EdgeInsets.all(12),
              children: [
                ListTile(
                  leading: const IconBadge(
                    icon: Icons.picture_as_pdf_outlined,
                    accent: ModeAccent.danger,
                    size: 40,
                  ),
                  title: const Text('PDF of the score'),
                  subtitle: Text(
                    _cmd.canExportPdf
                        ? 'Clean score with your edits and annotations; save, share or print'
                        : 'Generate the digital score first',
                  ),
                  enabled: _cmd.canExportPdf,
                  onTap: () => run(_cmd.exportPdf),
                ),
                ListTile(
                  leading: const IconBadge(
                    icon: Icons.image_outlined,
                    accent: ModeAccent.annotate,
                    size: 40,
                  ),
                  title: const Text('Image of the current view (PNG)'),
                  subtitle: const Text('The page as shown, with overlays'),
                  onTap: () => run(_cmd.exportViewImage),
                ),
                ListTile(
                  leading: const IconBadge(
                    icon: Icons.data_object_rounded,
                    accent: ModeAccent.read,
                    size: 40,
                  ),
                  title: const Text('Recognition results'),
                  subtitle: const Text(
                    'JSON, images and reports of every stage',
                  ),
                  enabled: !s.running,
                  onTap: () => run(_cmd.exportResults),
                ),
                Padding(
                  padding: const EdgeInsets.fromLTRB(16, 8, 16, 0),
                  child: Text(
                    'MusicXML and SVG exports are in the Edit mode toolbar of the digital score.',
                    style: Theme.of(sheet).textTheme.bodySmall,
                  ),
                ),
              ],
            );
          },
        ),
      );
}

/// Notifies only when the metronome panel opens or closes (the Practice
/// mode), not on every beat.
class _PanelOpenListenable extends ChangeNotifier {
  _PanelOpenListenable(this.state) : _open = state.metronome.panelOpen {
    state.metronome.addListener(_tick);
  }
  final AppState state;
  bool _open;

  void _tick() {
    final open = state.metronome.panelOpen;
    if (open != _open) {
      _open = open;
      notifyListeners();
    }
  }

  @override
  void dispose() {
    state.metronome.removeListener(_tick);
    super.dispose();
  }
}

// =============================================================================
// Score area: the score and its floating, mode-specific controls
// =============================================================================

class _ScoreArea extends StatelessWidget {
  const _ScoreArea({
    required this.state,
    required this.layout,
    required this.mode,
    required this.score,
    required this.commands,
    required this.onMode,
    required this.onPages,
    this.performance = const SizedBox.shrink(),
  });
  final AppState state;
  final TouchLayout layout;
  final WorkspaceMode mode;
  final Widget score;
  final Widget performance;
  final AppCommands commands;
  final ValueChanged<WorkspaceMode> onMode;
  final VoidCallback onPages;

  @override
  Widget build(BuildContext context) {
    final s = state;
    final focus = s.focusMode;
    final phone = layout.isPhone;
    final view = s.preview.mode;
    final tapToggles = TouchPolicy.tapTogglesChrome(
      mode: mode,
      view: view,
      correcting: s.correcting,
    );
    // Read mode: a tap on the original page or the digital score shows or
    // hides the controls (double tap still zooms; drags still pan).
    // The wrapper is always there (only its tap handler changes), so the
    // score subtree keeps one stable position in the tree.
    final scoreLayer = GestureDetector(
      key: const ValueKey('score-tap-toggle'),
      behavior: HitTestBehavior.translucent,
      onTap: tapToggles || (focus && mode == WorkspaceMode.read)
          ? () => s.setFocusMode(!s.focusMode)
          : null,
      child: score,
    );
    final showPagePill =
        s.hasDocument &&
        (mode == WorkspaceMode.read ||
            mode == WorkspaceMode.practice && !phone ||
            mode == WorkspaceMode.annotate && view != ScoreMode.digital) &&
        !focus;
    final contextual = focus
        ? null
        : switch (mode) {
            WorkspaceMode.practice => PracticeBar(
              metronome: s.metronome,
              compact: phone,
              onEvaluate: s.hasDocument ? s.performance.openPanel : null,
            ),
            // Tablets: the floating annotation toolbar (the floating edit
            // toolbar lives in the digital score pane, next to the
            // selection it follows).
            WorkspaceMode.annotate => AdaptiveAnnotationToolbar.forSlot(
              context,
              s.annotations,
              ToolbarSlot.areaOverlay,
            ),
            _ => null,
          };
    // Phones: the expandable bottom toolbar of Edit or Annotate, below the
    // score so that it never covers notes.
    final bottomToolbar = focus
        ? null
        : switch (mode) {
            WorkspaceMode.edit => AdaptiveEditToolbar.forSlot(
              context,
              s,
              ToolbarSlot.areaBottom,
            ),
            WorkspaceMode.annotate => AdaptiveAnnotationToolbar.forSlot(
              context,
              s.annotations,
              ToolbarSlot.areaBottom,
            ),
            _ => null,
          };
    return Column(
      children: [
        // Run Current Page / Run All Pages above the score; while a run is
        // in progress it shows its progress and Stop (also in full screen).
        if (s.recognitionSettings.advancedTools && (!focus || s.running))
          RecognitionToolbar(
            showStop: true,
            onDetails: () => openRecognitionWorkspace(
              context,
              tab: RecognitionTab.messages,
            ),
          )
        // Feature 20: progress, Cancel, Retry, Generate Digital Score (also
        // in full screen while a score is being recognized).
        else if (!focus || s.autoRecognition.active)
          const ScoreStatusBar(),
        if (s.correcting && s.hasDocument && !focus) ...[
          const CorrectionToolbar(),
          const Divider(height: 1),
        ],
        Expanded(
          child: Stack(
            children: [
              Positioned.fill(child: ClipRect(child: scoreLayer)),
              if (focus)
                Positioned(top: 8, right: 8, child: _FocusControls(state: s)),
              // The metronome stays in reach while it runs in other modes.
              if (mode != WorkspaceMode.practice || focus)
                Positioned(
                  top: focus ? 68 : 8,
                  right: 8,
                  child: MiniPlayer(
                    metronome: s.metronome,
                    onOpen: () {
                      if (focus) s.setFocusMode(false);
                      onMode(WorkspaceMode.practice);
                    },
                  ),
                ),
              Positioned(
                left: 8,
                right: 8,
                bottom: 8,
                child: Column(
                  mainAxisSize: MainAxisSize.min,
                  children: [
                    AnimatedSwitcher(
                      duration: NavaMotion.of(context, NavaMotion.fast),
                      child: showPagePill
                          ? _PagePill(
                              key: const ValueKey('page-pill'),
                              state: s,
                              commands: commands,
                              compact: phone,
                              onPages: onPages,
                            )
                          : const SizedBox.shrink(),
                    ),
                    // Performance Evaluation: controls always in reach,
                    // details in a bottom sheet on phones.
                    ConstrainedBox(
                      constraints: const BoxConstraints(maxWidth: 980),
                      child: performance,
                    ),
                    if (s.performance.panelOpen) const SizedBox(height: 8),
                    if (contextual != null) const SizedBox(height: 8),
                    AnimatedSwitcher(
                      duration: NavaMotion.of(context, NavaMotion.normal),
                      switchInCurve: NavaMotion.curve,
                      transitionBuilder: (child, a) => FadeTransition(
                        opacity: a,
                        child: SlideTransition(
                          position: Tween(
                            begin: const Offset(0, 0.15),
                            end: Offset.zero,
                          ).animate(a),
                          child: child,
                        ),
                      ),
                      child: contextual == null
                          ? const SizedBox.shrink()
                          : ConstrainedBox(
                              key: ValueKey('contextual-${mode.name}'),
                              constraints: const BoxConstraints(maxWidth: 980),
                              child: contextual,
                            ),
                    ),
                  ],
                ),
              ),
            ],
          ),
        ),
        ?bottomToolbar,
      ],
    );
  }
}

/// Page navigation (and, for the scanned page views, zoom and fit) as a
/// floating pill. The digital score has its own zoom controls in its pane.
class _PagePill extends StatelessWidget {
  const _PagePill({
    super.key,
    required this.state,
    required this.commands,
    required this.compact,
    required this.onPages,
  });
  final AppState state;
  final AppCommands commands;
  final bool compact;
  final VoidCallback onPages;

  @override
  Widget build(BuildContext context) {
    final s = state;
    final nav = s.pageNavigation;
    final theme = Theme.of(context);
    final scanned =
        s.preview.mode == ScoreMode.original ||
        s.preview.mode == ScoreMode.recognition;
    return FloatingBar(
      padding: const EdgeInsets.symmetric(horizontal: 2, vertical: 2),
      child: MediaQuery.withClampedTextScaling(
        maxScaleFactor: 1.3,
        child: Row(
          mainAxisSize: MainAxisSize.min,
          children: [
            ToolButton(
              key: const ValueKey('pill-prev'),
              icon: Icons.chevron_left_rounded,
              tooltip: nav.previousTooltip,
              onPressed: nav.canPrevious ? commands.previousPage : null,
            ),
            Tooltip(
              message: 'Pages',
              child: InkWell(
                key: const ValueKey('pill-pages'),
                borderRadius: BorderRadius.circular(NavaRadii.md),
                onTap: onPages,
                child: ConstrainedBox(
                  constraints: const BoxConstraints(
                    minHeight: 48,
                    minWidth: 64,
                  ),
                  child: Center(
                    child: Padding(
                      padding: const EdgeInsets.symmetric(horizontal: 8),
                      child: Text(
                        nav.count == 0
                            ? '–'
                            : '${nav.index + 1} / ${nav.count}',
                        style: theme.textTheme.labelLarge?.copyWith(
                          fontWeight: FontWeight.w800,
                        ),
                      ),
                    ),
                  ),
                ),
              ),
            ),
            ToolButton(
              key: const ValueKey('pill-next'),
              icon: Icons.chevron_right_rounded,
              tooltip: nav.nextTooltip,
              onPressed: nav.canNext ? commands.nextPage : null,
            ),
            if (scanned) ...[
              if (!compact)
                ToolButton(
                  icon: Icons.zoom_out_rounded,
                  tooltip: 'Zoom out',
                  onPressed: () => s.zoomBy(0.8),
                ),
              if (!compact)
                ToolButton(
                  icon: Icons.zoom_in_rounded,
                  tooltip: 'Zoom in',
                  onPressed: () => s.zoomBy(1.25),
                ),
              ToolButton(
                key: const ValueKey('pill-fit-width'),
                icon: Icons.width_full_outlined,
                tooltip: 'Fit width',
                onPressed: s.fitWidth,
              ),
              if (!compact)
                ToolButton(
                  key: const ValueKey('pill-fit-page'),
                  icon: Icons.fit_screen_outlined,
                  tooltip: 'Fit page',
                  onPressed: s.fitPage,
                ),
            ],
            ToolButton(
              key: const ValueKey('touch-fullscreen'),
              icon: Icons.fullscreen_rounded,
              tooltip: 'Full-screen reading',
              onPressed: () => s.setFocusMode(true),
            ),
          ],
        ),
      ),
    );
  }
}

// =============================================================================
// Top bar
// =============================================================================

class _TopBar extends StatelessWidget implements PreferredSizeWidget {
  const _TopBar({
    required this.layout,
    required this.mode,
    required this.commands,
    required this.onPages,
    required this.onInspector,
    required this.onMore,
    required this.inspectorOpen,
    required this.pagesOpen,
  });
  final TouchLayout layout;
  final WorkspaceMode mode;
  final AppCommands commands;
  final VoidCallback onPages;
  final VoidCallback onInspector;
  final VoidCallback onMore;
  final bool inspectorOpen, pagesOpen;

  @override
  Size get preferredSize => const Size.fromHeight(64);

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final cmd = commands;
    final theme = Theme.of(context);
    final phone = layout.isPhone;
    final doc = s.hasDocument;
    final idle = !s.running;
    final name = doc
        ? p.basenameWithoutExtension(s.projectPath ?? s.documentPath!)
        : (s.opening ? 'Opening…' : 'MaestroVision');
    final (IconData statusIcon, String status, ModeAccent statusAccent) = !doc
        ? (Icons.hourglass_top_rounded, 'Opening the score…', ModeAccent.read)
        : s.running
        ? (Icons.autorenew_rounded, 'Recognising…', ModeAccent.read)
        : s.dirty
        ? (Icons.edit_rounded, 'Unsaved changes', ModeAccent.warning)
        : s.projectPath != null
        ? (Icons.cloud_done_outlined, 'Saved', ModeAccent.practice)
        : (Icons.save_outlined, 'Not saved yet', ModeAccent.read);
    final health = RecognitionHealth.of(s);
    final undoRedo = _UndoRedo(state: s);
    final width = MediaQuery.sizeOf(context).width;
    // Phones: Back, the title, Save and the menu always fit; Undo and Redo
    // join them where there is room (they are also in the menu's Edit).
    final showUndo = undoRedo.hasTarget && (!phone || width >= 380);
    final segmentedView = !phone && width >= 980;
    // Narrow tablets keep the title readable: icon-only warning, and Pages
    // and Inspector move to the More sheet.
    final compactActions = phone || width < 700;
    return AppBar(
      toolbarHeight: 64,
      titleSpacing: 0,
      backgroundColor: theme.colorScheme.surfaceContainerLow,
      leading: IconButton(
        key: const ValueKey('touch-close'),
        tooltip: 'Back to the library (close the score)',
        icon: const Icon(Icons.arrow_back_rounded),
        onPressed: doc && idle ? cmd.closeDocument : null,
      ),
      title: Row(
        children: [
          if (!phone) ...[const NavaLogo(size: 30), const SizedBox(width: 10)],
          Flexible(
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              mainAxisSize: MainAxisSize.min,
              children: [
                Text(
                  name,
                  maxLines: 1,
                  overflow: TextOverflow.ellipsis,
                  style: theme.textTheme.titleMedium?.copyWith(
                    fontWeight: FontWeight.w700,
                  ),
                ),
                Semantics(
                  label: 'Save status: $status',
                  excludeSemantics: true,
                  child: Row(
                    mainAxisSize: MainAxisSize.min,
                    children: [
                      Icon(
                        statusIcon,
                        size: 14,
                        color: statusAccent.foreground(context),
                      ),
                      const SizedBox(width: 4),
                      Flexible(
                        child: Text(
                          status,
                          key: const ValueKey('touch-save-status'),
                          maxLines: 1,
                          overflow: TextOverflow.ellipsis,
                          style: theme.textTheme.labelSmall?.copyWith(
                            color: statusAccent.foreground(context),
                            fontWeight: FontWeight.w600,
                          ),
                        ),
                      ),
                    ],
                  ),
                ),
              ],
            ),
          ),
          if (segmentedView && doc) ...[
            const SizedBox(width: 12),
            _ViewSelector(state: s),
          ],
        ],
      ),
      actions: [
        if (health.needsAttention)
          Padding(
            padding: const EdgeInsets.symmetric(horizontal: 4),
            child: compactActions
                ? IconButton(
                    key: const ValueKey('touch-recognition-warning'),
                    tooltip: 'Review recognition: ${health.description}',
                    icon: Icon(
                      health.errors > 0
                          ? Icons.error_outline_rounded
                          : Icons.warning_amber_rounded,
                      color:
                          (health.errors > 0
                                  ? ModeAccent.danger
                                  : ModeAccent.warning)
                              .foreground(context),
                    ),
                    onPressed: () => openRecognitionWorkspace(
                      context,
                      tab: RecognitionTab.overview,
                    ),
                  )
                : StatusPill(
                    key: const ValueKey('touch-recognition-warning'),
                    icon: health.errors > 0
                        ? Icons.error_outline_rounded
                        : Icons.warning_amber_rounded,
                    label: health.shortLabel,
                    accent: health.errors > 0
                        ? ModeAccent.danger
                        : ModeAccent.warning,
                    tooltip: 'Review recognition: ${health.description}',
                    onTap: () => openRecognitionWorkspace(
                      context,
                      tab: RecognitionTab.overview,
                    ),
                  ),
          ),
        if (showUndo) undoRedo,
        if (!segmentedView && !phone && doc) _ViewMenuButton(state: s),
        IconButton(
          key: const ValueKey('touch-save'),
          tooltip: s.dirty ? 'Save project (unsaved changes)' : 'Save project',
          icon: Badge(
            isLabelVisible: s.dirty,
            smallSize: 8,
            backgroundColor: NavaColors.amber,
            child: const Icon(Icons.save_outlined),
          ),
          onPressed: doc && idle ? () => cmd.saveProject() : null,
        ),
        if (layout == TouchLayout.tabletPortrait && !compactActions) ...[
          IconButton(
            key: const ValueKey('touch-pages-drawer'),
            tooltip: 'Pages',
            icon: const Icon(Icons.auto_stories_outlined),
            onPressed: doc ? onPages : null,
          ),
          IconButton(
            key: const ValueKey('touch-inspector'),
            tooltip: 'Inspector and properties',
            icon: const Icon(Icons.info_outline_rounded),
            onPressed: doc ? onInspector : null,
          ),
        ],
        IconButton(
          key: const ValueKey('touch-more'),
          tooltip: 'Menu',
          icon: const Icon(Icons.more_vert_rounded),
          onPressed: onMore,
        ),
        const SizedBox(width: 4),
      ],
    );
  }
}

/// Undo / Redo of the history that matches the current mode: annotations,
/// musical edits or recognition corrections.
class _UndoRedo extends StatelessWidget {
  const _UndoRedo({required this.state});
  final AppState state;

  bool get hasTarget => UndoRedoCommands.of(state).hasTarget;

  @override
  Widget build(BuildContext context) {
    final c = UndoRedoCommands.of(state);
    return Row(
      mainAxisSize: MainAxisSize.min,
      children: [
        IconButton(
          key: const ValueKey('touch-undo'),
          tooltip: 'Undo ${c.subject}',
          icon: const Icon(Icons.undo_rounded),
          onPressed: c.undo,
        ),
        IconButton(
          key: const ValueKey('touch-redo'),
          tooltip: 'Redo ${c.subject}',
          icon: const Icon(Icons.redo_rounded),
          onPressed: c.redo,
        ),
      ],
    );
  }
}

/// Original / Recognition / Digital score / Side by side as a segmented
/// control (wide tablets; narrower layouts use [_ViewMenuButton] and the
/// menu's View section).
class _ViewSelector extends StatelessWidget {
  const _ViewSelector({required this.state});
  final AppState state;

  static IconData icon(ScoreMode m) => scoreModeIcon(m);

  @override
  Widget build(BuildContext context) {
    final s = state;
    return SegmentedButton<ScoreMode>(
      key: const ValueKey('touch-view-segmented'),
      showSelectedIcon: false,
      style: const ButtonStyle(visualDensity: VisualDensity.compact),
      segments: [
        for (final m in ScoreMode.shown(
            advanced: s.recognitionSettings.advancedTools,
            current: s.preview.mode,
          ))
          ButtonSegment(
            value: m,
            icon: Icon(icon(m), size: 18),
            label: Text(m == ScoreMode.digital ? 'Digital' : m.label),
            tooltip: m.description,
          ),
      ],
      selected: {s.preview.mode},
      onSelectionChanged: s.hasDocument
          ? (v) => s.preview.setMode(v.first)
          : null,
    );
  }
}

class _ViewMenuButton extends StatelessWidget {
  const _ViewMenuButton({required this.state});
  final AppState state;

  @override
  Widget build(BuildContext context) {
    final s = state;
    return PopupMenuButton<ScoreMode>(
      key: const ValueKey('touch-view'),
      tooltip: 'View: ${s.preview.mode.label}',
      enabled: s.hasDocument,
      icon: Icon(_ViewSelector.icon(s.preview.mode)),
      initialValue: s.preview.mode,
      onSelected: s.preview.setMode,
      itemBuilder: (_) => [
        for (final m in ScoreMode.shown(
            advanced: s.recognitionSettings.advancedTools,
            current: s.preview.mode,
          ))
          CheckedPopupMenuItem(
            value: m,
            checked: s.preview.mode == m,
            child: Text(m.label),
          ),
      ],
    );
  }
}

// =============================================================================
// Mode bar (phones and portrait tablets) and mode rail (landscape tablets)
// =============================================================================

class _ModeBar extends StatelessWidget {
  const _ModeBar({
    required this.state,
    required this.mode,
    required this.compact,
    required this.onMode,
  });
  final AppState state;
  final WorkspaceMode mode;
  final bool compact;
  final ValueChanged<WorkspaceMode> onMode;

  @override
  Widget build(BuildContext context) {
    final scheme = Theme.of(context).colorScheme;
    final doc = state.hasDocument;
    // Large system text still fits the bar: labels scale up to 1.3×; the
    // tooltips and semantics labels carry the full text.
    return MediaQuery.withClampedTextScaling(
      maxScaleFactor: 1.3,
      child: Material(
        color: scheme.surfaceContainerLow,
        child: SafeArea(
          top: false,
          child: Padding(
            padding: const EdgeInsets.fromLTRB(8, 6, 8, 6),
            child: Center(
              heightFactor: 1,
              child: ConstrainedBox(
                constraints: const BoxConstraints(maxWidth: 560),
                child: ModeSelector<WorkspaceMode>(
                  options: _modeOptions,
                  selected: mode,
                  layout: ModeSelectorLayout.bar,
                  onSelected: doc ? onMode : null,
                ),
              ),
            ),
          ),
        ),
      ),
    );
  }
}

class _ModeRail extends StatelessWidget {
  const _ModeRail({
    required this.state,
    required this.mode,
    required this.onMode,
    required this.pagesOpen,
    required this.inspectorOpen,
    required this.onPages,
    required this.onInspector,
  });
  final AppState state;
  final WorkspaceMode mode;
  final ValueChanged<WorkspaceMode> onMode;
  final bool pagesOpen, inspectorOpen;
  final VoidCallback onPages, onInspector;

  @override
  Widget build(BuildContext context) {
    final scheme = Theme.of(context).colorScheme;
    final doc = state.hasDocument;
    return Material(
      color: scheme.surfaceContainerLow,
      child: SafeArea(
        right: false,
        child: SizedBox(
          width: 88,
          child: LayoutBuilder(
            builder: (context, box) => SingleChildScrollView(
              child: ConstrainedBox(
                constraints: BoxConstraints(minHeight: box.maxHeight),
                child: Column(
                  children: [
                    const SizedBox(height: 12),
                    ModeSelector<WorkspaceMode>(
                      options: _modeOptions,
                      selected: mode,
                      layout: ModeSelectorLayout.rail,
                      onSelected: doc ? onMode : null,
                    ),
                    const SizedBox(height: 12),
                    Divider(
                      indent: 20,
                      endIndent: 20,
                      color: scheme.outlineVariant,
                    ),
                    const SizedBox(height: 8),
                    ToolButton(
                      key: const ValueKey('rail-pages'),
                      icon: Icons.auto_stories_outlined,
                      selectedIcon: Icons.auto_stories,
                      tooltip: pagesOpen
                          ? 'Hide left panel'
                          : 'Show left panel',
                      label: 'Pages',
                      selected: pagesOpen,
                      onPressed: doc ? onPages : null,
                    ),
                    const SizedBox(height: 4),
                    ToolButton(
                      key: const ValueKey('rail-inspector'),
                      icon: Icons.info_outline_rounded,
                      selectedIcon: Icons.info_rounded,
                      tooltip: inspectorOpen
                          ? 'Hide right panel'
                          : 'Show right panel',
                      label: 'Inspector',
                      selected: inspectorOpen,
                      onPressed: doc ? onInspector : null,
                    ),
                    const SizedBox(height: 12),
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

/// A collapsible side panel of the landscape tablet layout.
class _InlinePanel extends StatelessWidget {
  const _InlinePanel({super.key, required this.width, required this.child});
  final double width;

  /// A side panel with its own tab header and collapse button.
  final Widget child;

  @override
  Widget build(BuildContext context) => Container(
    width: width,
    margin: const EdgeInsets.all(8),
    decoration: BoxDecoration(
      color: Theme.of(context).colorScheme.surfaceContainerLow,
      borderRadius: BorderRadius.circular(NavaRadii.lg),
      boxShadow: navaShadow(context, strength: 0.6),
    ),
    clipBehavior: Clip.antiAlias,
    child: child,
  );
}

// =============================================================================
// Small pieces
// =============================================================================

/// Full-screen reading: page turns and the way out.
class _FocusControls extends StatelessWidget {
  const _FocusControls({required this.state});
  final AppState state;

  @override
  Widget build(BuildContext context) {
    final s = state;
    final nav = s.pageNavigation;
    return FloatingBar(
      padding: const EdgeInsets.all(2),
      child: Row(
        mainAxisSize: MainAxisSize.min,
        children: [
          ToolButton(
            icon: Icons.chevron_left_rounded,
            tooltip: nav.previousTooltip,
            onPressed: nav.canPrevious
                ? () => s.goToNavigationPage(nav.index - 1)
                : null,
          ),
          ToolButton(
            icon: Icons.chevron_right_rounded,
            tooltip: nav.nextTooltip,
            onPressed: nav.canNext
                ? () => s.goToNavigationPage(nav.index + 1)
                : null,
          ),
          ToolButton(
            key: const ValueKey('exit-fullscreen'),
            icon: Icons.fullscreen_exit_rounded,
            tooltip: 'Exit full-screen reading (Esc)',
            onPressed: () => s.setFocusMode(false),
          ),
        ],
      ),
    );
  }
}
