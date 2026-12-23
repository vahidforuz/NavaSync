// The desktop application toolbar: one row replacing the former menu bar
// and main toolbar.
//
//   [icon NavaSync | Open Save Undo Redo]  [‹ page ›  Original·Recognition·
//   Digital·Side by side  zoom]  [Recognize/Regenerate  Correct  Metronome |
//   panels | Full screen  ⋮]
//
// It adapts to its width in three tiers; what leaves the row is always in
// the three-dot menu (app_menu.dart), which lists every command. Tablets
// and phones use the touch top bar (responsive/touch_workspace.dart).

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../state/app_state.dart';
import '../state/correction.dart';
import 'actions.dart';
import 'app_menu.dart';
import 'app_scope.dart';
import 'design/components.dart';
import 'design/tokens.dart';
import 'digital_score.dart' show GenerateScoreButton;
import 'pitch_lab/pitch_lab_screen.dart' show openPitchLab;

/// How much of the toolbar fits.
enum ToolbarTier {
  /// Everything, view names with icons.
  full,

  /// View names without icons; zoom, comparison and full screen in menus.
  medium,

  /// Icon-only views; Correct and the diagnostics panel in the menu.
  compact;

  static ToolbarTier of(double width) => width >= 1560
      ? full
      : width >= 1320
      ? medium
      : compact;
}

class AppToolbar extends StatelessWidget {
  const AppToolbar({super.key, required this.commands});
  final AppCommands commands;

  static const height = 52.0;

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final theme = Theme.of(context);
    final dark = theme.brightness == Brightness.dark;
    return Container(
      height: height,
      decoration: BoxDecoration(
        color: dark
            ? theme.colorScheme.surfaceContainerLow
            : NavaColors.slate50,
        border: Border(
          bottom: BorderSide(
            color: theme.colorScheme.outlineVariant.withValues(alpha: 0.6),
          ),
        ),
      ),
      padding: const EdgeInsets.symmetric(horizontal: 10),
      child: LayoutBuilder(
        builder: (context, box) {
          final tier = ToolbarTier.of(box.maxWidth);
          return Row(
            children: [
              _IdentityAndFile(state: s, commands: commands),
              const _Separator(),
              // The centre takes the remaining space; should a translation
              // or font make it too narrow, it scrolls instead of
              // overflowing.
              Expanded(
                child: Center(
                  child: SingleChildScrollView(
                    scrollDirection: Axis.horizontal,
                    child: _Navigation(state: s, tier: tier),
                  ),
                ),
              ),
              const _Separator(),
              _MainActions(state: s, commands: commands, tier: tier),
            ],
          );
        },
      ),
    );
  }
}

// -----------------------------------------------------------------------------
// Left: identity and file actions
// -----------------------------------------------------------------------------

class _IdentityAndFile extends StatelessWidget {
  const _IdentityAndFile({required this.state, required this.commands});
  final AppState state;
  final AppCommands commands;

  @override
  Widget build(BuildContext context) {
    final s = state;
    final cmd = commands;
    final theme = Theme.of(context);
    final idle = s.canImport;
    final undo = UndoRedoCommands.of(s);
    String keys(String k) => undo.hasShortcuts ? ' ($k)' : '';
    return Row(
      mainAxisSize: MainAxisSize.min,
      children: [
        Semantics(
          header: true,
          child: Row(
            mainAxisSize: MainAxisSize.min,
            children: [
              const NavaLogo(size: 30),
              const SizedBox(width: 8),
              Text(
                'MaestroVision',
                key: const ValueKey('tb-app-name'),
                style: theme.textTheme.titleMedium?.copyWith(
                  fontWeight: FontWeight.w800,
                  letterSpacing: -0.3,
                ),
              ),
            ],
          ),
        ),
        const SizedBox(width: 12),
        ToolbarIconButton(
          key: const ValueKey('tb-open'),
          icon: Icons.folder_open_outlined,
          tooltip: 'Open document (Ctrl+O)',
          onPressed: idle ? () => cmd.openDocument() : null,
        ),
        ToolbarIconButton(
          key: const ValueKey('tb-new-score'),
          icon: Icons.note_add_outlined,
          tooltip: 'New score (Ctrl+N)',
          onPressed: idle && s.engineAvailable ? () => cmd.newScore() : null,
        ),
        ToolbarIconButton(
          key: const ValueKey('tb-save'),
          icon: Icons.save_outlined,
          tooltip: s.dirty
              ? 'Save project (Ctrl+S) - unsaved changes'
              : 'Save project (Ctrl+S)',
          badge: s.dirty,
          onPressed: s.hasDocument && idle ? () => cmd.saveProject() : null,
        ),
        ToolbarIconButton(
          key: const ValueKey('tb-undo'),
          icon: Icons.undo_rounded,
          tooltip: undo.hasTarget
              ? 'Undo ${undo.subject}${keys('Ctrl+Z')}'
              : 'Undo (nothing to undo in this mode)',
          onPressed: undo.undo,
        ),
        ToolbarIconButton(
          key: const ValueKey('tb-redo'),
          icon: Icons.redo_rounded,
          tooltip: undo.hasTarget
              ? 'Redo ${undo.subject}${keys('Ctrl+Shift+Z')}'
              : 'Redo (nothing to redo in this mode)',
          onPressed: undo.redo,
        ),
      ],
    );
  }
}

// -----------------------------------------------------------------------------
// Centre: page navigation, view selection, zoom
// -----------------------------------------------------------------------------

class _Navigation extends StatelessWidget {
  const _Navigation({required this.state, required this.tier});
  final AppState state;
  final ToolbarTier tier;

  @override
  Widget build(BuildContext context) {
    final s = state;
    final doc = s.hasDocument;
    final nav = s.pageNavigation;
    final mode = s.preview.mode;
    // The digital score has its own zoom and fit controls in its pane; the
    // page zoom is for the scanned-page views.
    final scanned = mode != ScoreMode.digital;
    return Row(
      mainAxisSize: MainAxisSize.min,
      children: [
        _Pill(
          children: [
            ToolbarIconButton(
              key: const ValueKey('tb-prev'),
              icon: Icons.chevron_left_rounded,
              tooltip: '${nav.previousTooltip} (PgUp)',
              onPressed: doc && nav.canPrevious
                  ? () => s.goToNavigationPage(nav.index - 1)
                  : null,
            ),
            PageField(state: s),
            ToolbarIconButton(
              key: const ValueKey('tb-next'),
              icon: Icons.chevron_right_rounded,
              tooltip: '${nav.nextTooltip} (PgDn)',
              onPressed: doc && nav.canNext
                  ? () => s.goToNavigationPage(nav.index + 1)
                  : null,
            ),
          ],
        ),
        const SizedBox(width: 12),
        ViewSegmentedControl(state: s, tier: tier),
        if (scanned) ...[
          const SizedBox(width: 12),
          if (tier == ToolbarTier.full) ...[
            ToolbarIconButton(
              key: const ValueKey('tb-fit-page'),
              icon: Icons.fit_screen_outlined,
              tooltip: 'Fit page (Ctrl+0)',
              onPressed: doc ? s.fitPage : null,
            ),
            ToolbarIconButton(
              key: const ValueKey('tb-fit-width'),
              icon: Icons.width_full_outlined,
              tooltip: 'Fit width (Ctrl+9)',
              onPressed: doc ? s.fitWidth : null,
            ),
          ],
          _ZoomMenu(state: s, withFit: tier != ToolbarTier.full),
          if (tier == ToolbarTier.full && mode != ScoreMode.sideBySide)
            ToolbarIconButton(
              key: const ValueKey('tb-compare'),
              icon: Icons.view_column_outlined,
              tooltip: s.sideBySide
                  ? 'Show one page view'
                  : 'Compare two page views side by side',
              selected: s.sideBySide,
              onPressed: doc ? () => s.setSideBySide(!s.sideBySide) : null,
            ),
        ],
      ],
    );
  }
}

/// Original / Recognition / Digital / Side by side, the selected view in
/// indigo.
class ViewSegmentedControl extends StatelessWidget {
  const ViewSegmentedControl({
    super.key,
    required this.state,
    required this.tier,
  });
  final AppState state;
  final ToolbarTier tier;

  static String shortLabel(ScoreMode m) =>
      m == ScoreMode.digital ? 'Digital' : m.label;

  @override
  Widget build(BuildContext context) {
    final s = state;
    final accent = ModeAccent.read;
    final theme = Theme.of(context);
    final icons = tier != ToolbarTier.medium;
    final labels = tier != ToolbarTier.compact;
    return SegmentedButton<ScoreMode>(
      key: const ValueKey('tb-score-mode'),
      showSelectedIcon: false,
      style: ButtonStyle(
        visualDensity: VisualDensity.compact,
        tapTargetSize: MaterialTapTargetSize.shrinkWrap,
        padding: const WidgetStatePropertyAll(
          EdgeInsets.symmetric(horizontal: 8),
        ),
        shape: WidgetStatePropertyAll(
          RoundedRectangleBorder(borderRadius: BorderRadius.circular(10)),
        ),
        side: WidgetStatePropertyAll(
          BorderSide(color: theme.colorScheme.outlineVariant),
        ),
        backgroundColor: WidgetStateProperty.resolveWith(
          (st) => st.contains(WidgetState.selected)
              ? (theme.brightness == Brightness.dark
                    ? accent.container(context)
                    : const Color(0xFFE0E7FF))
              : null,
        ),
        foregroundColor: WidgetStateProperty.resolveWith(
          (st) => st.contains(WidgetState.disabled)
              ? null
              : st.contains(WidgetState.selected)
              ? accent.foreground(context)
              : theme.colorScheme.onSurfaceVariant,
        ),
        textStyle: WidgetStatePropertyAll(
          theme.textTheme.labelLarge?.copyWith(fontWeight: FontWeight.w600),
        ),
      ),
      segments: [
        for (final m in ScoreMode.shown(
            advanced: s.recognitionSettings.advancedTools,
            current: s.preview.mode,
            created: s.isCreatedScore,
          ))
          ButtonSegment(
            value: m,
            tooltip: labels ? m.description : '${m.label}: ${m.description}',
            icon: icons ? Icon(scoreModeIcon(m), size: 18) : null,
            label: labels ? Text(shortLabel(m)) : null,
          ),
      ],
      selected: {s.preview.mode},
      onSelectionChanged: s.hasDocument
          ? (v) => s.preview.setMode(v.first)
          : null,
    );
  }
}

/// The zoom level of the scanned page; opens zoom (and, when the fit
/// buttons are not on the toolbar, fit) commands.
class _ZoomMenu extends StatelessWidget {
  const _ZoomMenu({required this.state, required this.withFit});
  final AppState state;
  final bool withFit;

  @override
  Widget build(BuildContext context) {
    final s = state;
    final doc = s.hasDocument;
    MenuItemButton item(
      String label,
      IconData icon,
      VoidCallback? f,
      SingleActivator shortcut, {
      Key? key,
    }) => MenuItemButton(
      key: key,
      leadingIcon: Icon(icon, size: 18),
      shortcut: shortcut,
      closeOnActivate: false,
      onPressed: f,
      child: Text(label),
    );
    return MenuAnchor(
      menuChildren: [
        item(
          'Zoom in',
          Icons.zoom_in,
          doc ? () => s.zoomBy(1.25) : null,
          const SingleActivator(LogicalKeyboardKey.equal, control: true),
          key: const ValueKey('tb-zoom-in'),
        ),
        item(
          'Zoom out',
          Icons.zoom_out,
          doc ? () => s.zoomBy(0.8) : null,
          const SingleActivator(LogicalKeyboardKey.minus, control: true),
          key: const ValueKey('tb-zoom-out'),
        ),
        if (withFit) ...[
          const Divider(height: 9),
          item(
            'Fit page',
            Icons.fit_screen_outlined,
            doc ? s.fitPage : null,
            const SingleActivator(LogicalKeyboardKey.digit0, control: true),
          ),
          item(
            'Fit width',
            Icons.width_full_outlined,
            doc ? s.fitWidth : null,
            const SingleActivator(LogicalKeyboardKey.digit9, control: true),
          ),
        ],
      ],
      builder: (context, controller, _) => Tooltip(
        message: withFit
            ? 'Zoom: zoom in or out, fit page or width'
            : 'Zoom: zoom in or out',
        child: TextButton(
          key: const ValueKey('tb-zoom'),
          style: TextButton.styleFrom(
            visualDensity: VisualDensity.compact,
            minimumSize: const Size(56, 36),
            padding: const EdgeInsets.symmetric(horizontal: 8),
            shape: RoundedRectangleBorder(
              borderRadius: BorderRadius.circular(10),
            ),
            foregroundColor: Theme.of(context).colorScheme.onSurfaceVariant,
          ),
          onPressed: doc
              ? () => controller.isOpen ? controller.close() : controller.open()
              : null,
          child: Text(doc ? '${(s.zoom * 100).round()}%' : '–'),
        ),
      ),
    );
  }
}

// -----------------------------------------------------------------------------
// Right: main actions, panels and the menu
// -----------------------------------------------------------------------------

class _MainActions extends StatelessWidget {
  const _MainActions({
    required this.state,
    required this.commands,
    required this.tier,
  });
  final AppState state;
  final AppCommands commands;
  final ToolbarTier tier;

  @override
  Widget build(BuildContext context) {
    final s = state;
    final cmd = commands;
    final doc = s.hasDocument;
    final mode = s.preview.mode;
    final digitalView =
        mode == ScoreMode.digital || mode == ScoreMode.sideBySide;
    final m = s.metronome;
    return Row(
      mainAxisSize: MainAxisSize.min,
      children: [
        // The main action of the view: recognition on the scanned page,
        // (re)generation of the digital score; Stop while recognising.
        if (s.running || s.autoRecognition.active)
          FilledButton.tonalIcon(
            key: const ValueKey('tb-stop'),
            style: FilledButton.styleFrom(
              visualDensity: VisualDensity.compact,
              backgroundColor: ModeAccent.danger.container(context),
              foregroundColor: ModeAccent.danger.foreground(context),
            ),
            onPressed: cmd.stop,
            icon: const Icon(Icons.stop_rounded, size: 18),
            label: Text(s.autoRecognition.active ? 'Cancel' : 'Stop'),
          )
        // Feature 20: the default interface has one score action (Generate
        // Digital Score runs the complete pipeline when needed); per-stage
        // recognition belongs to the advanced tools.
        else if (digitalView || !s.recognitionSettings.advancedTools)
          const GenerateScoreButton()
        else
          Tooltip(
            message: 'Run all recognition stages on this page (F5)',
            child: FilledButton.icon(
              key: const ValueKey('tb-run'),
              style: FilledButton.styleFrom(
                visualDensity: VisualDensity.compact,
                backgroundColor: NavaColors.indigo,
                foregroundColor: Colors.white,
              ),
              onPressed: doc ? cmd.runPage : null,
              icon: const Icon(Icons.play_arrow_rounded, size: 18),
              label: const Text('Recognize'),
            ),
          ),
        if (tier != ToolbarTier.compact) ...[
          const SizedBox(width: 8),
          Tooltip(
            message: s.correcting ? 'Back to read-only inspection (Ctrl+E)' : 'Correct recognition results: add, move, delete and link symbols (Ctrl+E)',
            child: FilterChip(
              key: const ValueKey('tb-correct'),
              avatar: const Icon(Icons.edit_note_rounded, size: 18),
              label: const Text('Correct'),
              selected: s.correcting,
              showCheckmark: false,
              visualDensity: VisualDensity.compact,
              selectedColor: ModeAccent.edit.container(context),
              shape: RoundedRectangleBorder(
                borderRadius: BorderRadius.circular(10),
              ),
              onSelected: doc
                  ? (v) {
                      // Corrections are made on the scanned page.
                      if (v && mode == ScoreMode.digital) {
                        s.preview.setMode(ScoreMode.recognition);
                      }
                      s.setMode(
                        v
                            ? InteractionMode.correction
                            : InteractionMode.inspection,
                      );
                    }
                  : null,
            ),
          ),
        ],
        const SizedBox(width: 4),
        ToolbarIconButton(
          key: const ValueKey('tb-metronome'),
          icon: Icons.av_timer_rounded,
          tooltip: m.panelOpen ? 'Metronome (open)' : 'Metronome',
          selected: m.panelOpen,
          accent: ModeAccent.practice,
          onPressed: m.showPanel,
        ),
        if (m.running && !m.panelOpen)
          ToolbarIconButton(
            key: const ValueKey('tb-metronome-stop'),
            icon: Icons.stop_circle_outlined,
            tooltip: 'Stop metronome',
            accent: ModeAccent.practice,
            onPressed: m.stop,
          ),
        ToolbarIconButton(
          key: const ValueKey('tb-performance'),
          icon: Icons.insights_rounded,
          tooltip: s.performance.active
              ? 'Performance Evaluation (listening)'
              : 'Performance Evaluation: play along with the score and get feedback',
          selected: s.performance.panelOpen,
          accent: ModeAccent.practice,
          onPressed: doc ? s.performance.openPanel : null,
        ),
        ToolbarIconButton(
          key: const ValueKey('tb-pitch-lab'),
          icon: Icons.graphic_eq_rounded,
          tooltip: 'Pitch Detection Lab',
          accent: ModeAccent.practice,
          onPressed: () => openPitchLab(context),
        ),
        const _Separator(),
        PanelToggleButton(
          key: const ValueKey('tb-left-panel'),
          icon: Icons.view_sidebar_outlined,
          flip: true,
          tip: 'left panel (pages and pipeline)',
          on: s.leftVisible,
          onPressed: () => s.togglePanel(left: true),
        ),
        if (tier != ToolbarTier.compact)
          PanelToggleButton(
            key: const ValueKey('tb-bottom-panel'),
            icon: Icons.terminal_rounded,
            tip: 'diagnostics panel (progress, log, warnings, errors and statistics)',
            on: s.bottomVisible,
            onPressed: () => s.togglePanel(bottom: true),
          ),
        PanelToggleButton(
          key: const ValueKey('tb-right-panel'),
          icon: Icons.view_sidebar_outlined,
          tip: 'right panel (inspector, properties and overlays)',
          on: s.rightVisible,
          onPressed: () => s.togglePanel(right: true),
        ),
        if (tier != ToolbarTier.compact)
          ToolbarIconButton(
            key: const ValueKey('tb-fullscreen'),
            icon: Icons.fullscreen_rounded,
            tooltip: 'Full screen (F11)',
            onPressed: doc ? () => s.setFocusMode(true) : null,
          ),
        const SizedBox(width: 2),
        AppMenuButton(commands: cmd),
      ],
    );
  }
}

// -----------------------------------------------------------------------------
// Pieces
// -----------------------------------------------------------------------------

/// A 36 px rounded icon button of the toolbar; [selected] shows a soft
/// tinted background in [accent].
class ToolbarIconButton extends StatelessWidget {
  const ToolbarIconButton({
    super.key,
    required this.icon,
    required this.tooltip,
    required this.onPressed,
    this.selected = false,
    this.badge = false,
    this.accent = ModeAccent.read,
    this.flip = false,
  });
  final IconData icon;
  final String tooltip;
  final VoidCallback? onPressed;
  final bool selected, badge, flip;
  final ModeAccent accent;

  @override
  Widget build(BuildContext context) {
    Widget i = Icon(icon, size: 20);
    if (flip) i = Transform.flip(flipX: true, child: i);
    if (badge) {
      i = Badge(smallSize: 8, backgroundColor: NavaColors.amber, child: i);
    }
    return IconButton(
      icon: i,
      tooltip: tooltip,
      isSelected: selected,
      onPressed: onPressed,
      style:
          IconButton.styleFrom(
            visualDensity: VisualDensity.compact,
            minimumSize: const Size(36, 36),
            shape: RoundedRectangleBorder(
              borderRadius: BorderRadius.circular(10),
            ),
            foregroundColor: Theme.of(context).colorScheme.onSurfaceVariant,
            backgroundColor: selected ? accent.container(context) : null,
          ).copyWith(
            foregroundColor: selected
                ? WidgetStatePropertyAll(accent.foreground(context))
                : null,
          ),
    );
  }
}

/// A panel toggle: tinted while the panel is shown, and "Hide …" or
/// "Show …" in its tooltip (the state in words, not colour alone). The
/// panels' own collapse buttons change the same state.
class PanelToggleButton extends StatelessWidget {
  const PanelToggleButton({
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
  Widget build(BuildContext context) => ToolbarIconButton(
    icon: icon,
    flip: flip,
    tooltip: '${on ? 'Hide' : 'Show'} $tip',
    selected: on,
    onPressed: onPressed,
  );
}

class _Separator extends StatelessWidget {
  const _Separator();

  @override
  Widget build(BuildContext context) => Container(
    width: 1,
    height: 24,
    margin: const EdgeInsets.symmetric(horizontal: 6),
    color: Theme.of(context).colorScheme.outlineVariant.withValues(alpha: 0.7),
  );
}

/// A softly tinted rounded group (page navigation).
class _Pill extends StatelessWidget {
  const _Pill({required this.children});
  final List<Widget> children;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    return Container(
      height: 38,
      padding: const EdgeInsets.symmetric(horizontal: 2),
      decoration: BoxDecoration(
        color: theme.brightness == Brightness.dark
            ? theme.colorScheme.surfaceContainerHighest
            : Colors.white,
        borderRadius: BorderRadius.circular(12),
        border: Border.all(color: theme.colorScheme.outlineVariant),
      ),
      child: Row(mainAxisSize: MainAxisSize.min, children: children),
    );
  }
}

/// The page number field: the shown page, editable; Enter goes there.
class PageField extends StatefulWidget {
  const PageField({super.key, required this.state});
  final AppState state;

  @override
  State<PageField> createState() => _PageFieldState();
}

class _PageFieldState extends State<PageField> {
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
    final theme = Theme.of(context);
    final text = s.hasDocument && nav.count > 0 ? '${nav.index + 1}' : '';
    if (_controller.text != text && !_focus.hasFocus) {
      _controller.text = text;
    }
    return Row(
      mainAxisSize: MainAxisSize.min,
      children: [
        SizedBox(
          width: 40,
          height: 28,
          child: TextField(
            key: const ValueKey('tb-page-field'),
            controller: _controller,
            focusNode: _focus,
            enabled: s.hasDocument,
            textAlign: TextAlign.center,
            style: theme.textTheme.bodyMedium?.copyWith(
              fontWeight: FontWeight.w600,
            ),
            keyboardType: TextInputType.number,
            inputFormatters: [FilteringTextInputFormatter.digitsOnly],
            decoration: InputDecoration(
              isDense: true,
              filled: true,
              fillColor: theme.colorScheme.surfaceContainerHigh,
              border: OutlineInputBorder(
                borderRadius: BorderRadius.circular(8),
                borderSide: BorderSide.none,
              ),
              contentPadding: const EdgeInsets.symmetric(
                horizontal: 4,
                vertical: 6,
              ),
            ),
            onSubmitted: (v) {
              final n = int.tryParse(v);
              if (n != null) s.goToNavigationPage(n - 1);
              _controller.text = '${s.pageNavigation.index + 1}';
            },
          ),
        ),
        Padding(
          padding: const EdgeInsets.only(left: 6, right: 2),
          child: Tooltip(
            message: nav.isDigital
                ? 'Pages of the digital score'
                : 'Pages of the imported document',
            child: Text(
              s.hasDocument
                  ? '/ ${nav.count}${nav.isDigital ? ' digital' : ''}'
                  : '/ –',
              style: theme.textTheme.labelMedium?.copyWith(
                color: theme.colorScheme.onSurfaceVariant,
              ),
            ),
          ),
        ),
      ],
    );
  }
}
