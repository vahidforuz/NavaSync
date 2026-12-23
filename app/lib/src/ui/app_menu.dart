// The application menu: every command of the former File, Edit, View,
// Recognition, Tools and Help menus, grouped into categories, defined once
// and shown two ways:
//  - desktop: the toolbar's three-dot button opens nested menus with icons
//    and keyboard shortcuts ([AppMenuButton]);
//  - tablets and phones: an expandable bottom sheet with large touch rows
//    ([showAppMenuSheet]).
// The entries call the existing commands (AppCommands, AppState); the
// keyboard shortcuts themselves are bound in workspace.dart
// (buildShortcuts) and only displayed here.

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../models/pipeline.dart';
import '../models/score_pages.dart';
import '../state/app_state.dart';
import '../state/correction.dart';
import 'actions.dart';
import 'app_scope.dart';
import 'design/components.dart';
import 'design/tokens.dart';
import 'digital_score.dart' show generateDigitalScore, canRecognizeForScore;
import 'parameters_dialog.dart';
import 'pitch_lab/pitch_lab_screen.dart' show pushPitchLab;
import 'responsive/form_factor.dart';
import 'responsive/panel_sheets.dart';
import 'score_editor_ui.dart' show showScoreLayoutPanel;
import 'workspace.dart' show showAboutNavaSync, showShortcutsDialog;

// =============================================================================
// Model
// =============================================================================

sealed class AppMenuNode {
  const AppMenuNode();
}

/// A command; with [checked] a toggle.
class AppMenuAction extends AppMenuNode {
  const AppMenuAction(
    this.label,
    this.onPressed, {
    this.icon,
    this.shortcut,
    this.checked,
    this.subtitle,
    this.key,
    this.closesMenu = true,
    this.destructive = false,
  });
  final String label;
  final IconData? icon;

  /// Deletes or resets something: shown in red (and named so).
  final bool destructive;

  /// Null: disabled.
  final VoidCallback? onPressed;
  final SingleActivator? shortcut;
  final bool? checked;

  /// Touch sheet only: a second line.
  final String? subtitle;
  final Key? key;

  /// Touch sheet: toggles keep the sheet open; commands close it first.
  final bool closesMenu;
}

/// One of several values (view, theme): radio items or chips.
class AppMenuChoice extends AppMenuNode {
  const AppMenuChoice(
    this.label,
    this.options, {
    this.icon,
    this.enabled = true,
    this.inline = false,
  });
  final String label;
  final IconData? icon;
  final List<AppMenuOption> options;
  final bool enabled;

  /// Desktop: the options directly in the menu under a heading, not in a
  /// submenu (a toolbar category that is mostly this choice).
  final bool inline;
}

class AppMenuOption {
  const AppMenuOption(
    this.label,
    this.selected,
    this.onSelected, {
    this.icon,
    this.color,
  });
  final String label;
  final IconData? icon;

  /// A colour swatch instead of an icon (ink presets).
  final Color? color;
  final bool selected;
  final VoidCallback onSelected;
}

/// A nested group (a submenu on desktop, an indented section on touch).
class AppMenuGroup extends AppMenuNode {
  const AppMenuGroup(this.label, this.children, {this.icon});
  final String label;
  final IconData? icon;
  final List<AppMenuNode> children;
}

/// A value on a range (stroke thickness, opacity).
class AppMenuSlider extends AppMenuNode {
  const AppMenuSlider(
    this.label,
    this.value, {
    required this.min,
    required this.max,
    required this.onChanged,
    this.onChangeEnd,
    this.format,
    this.icon,
    this.key,
  });
  final String label;
  final double value, min, max;
  final ValueChanged<double>? onChanged;
  final ValueChanged<double>? onChangeEnd;
  final String Function(double)? format;
  final IconData? icon;
  final Key? key;
}

class AppMenuDivider extends AppMenuNode {
  const AppMenuDivider();
}

class AppMenuCategory {
  const AppMenuCategory(this.label, this.icon, this.accent, this.children);
  final String label;
  final IconData icon;
  final ModeAccent accent;
  final List<AppMenuNode> children;
}

// =============================================================================
// Undo and redo of the history that matches the current mode
// =============================================================================

/// Undo / Redo of annotations (Annotate), musical edits (Edit) or
/// recognition corrections (Correct): the same history the touch layouts
/// and the editing toolbars use.
class UndoRedoCommands {
  const UndoRedoCommands(this.target, this.undo, this.redo);
  final UndoTarget target;
  final VoidCallback? undo, redo;

  bool get hasTarget => target != UndoTarget.none;

  factory UndoRedoCommands.of(AppState s) {
    final target = ResponsivePolicy.undoTarget(
      mode: s.annotations.mode,
      correcting: s.correcting,
    );
    return switch (target) {
      UndoTarget.annotations => UndoRedoCommands(
        target,
        s.annotations.canUndo ? s.annotations.undo : null,
        s.annotations.canRedo ? s.annotations.redo : null,
      ),
      UndoTarget.music => UndoRedoCommands(
        target,
        (s.canEditMusic && s.canUndoScore) || s.pageUndoNext ? s.undoMusicEdit : null,
        (s.canEditMusic && s.canRedoScore) || s.pageRedoNext ? s.redoMusicEdit : null,
      ),
      UndoTarget.recognition => UndoRedoCommands(
        target,
        s.corrections.canUndo ? s.undoCorrection : null,
        s.corrections.canRedo ? s.redoCorrection : null,
      ),
      // Read mode: page operations (add, duplicate, delete, move) are
      // undone from the score history there too.
      UndoTarget.none when s.pageUndoNext || s.pageRedoNext => UndoRedoCommands(
        UndoTarget.music,
        s.pageUndoNext ? s.undoMusicEdit : null,
        s.pageRedoNext ? s.redoMusicEdit : null,
      ),
      UndoTarget.none => const UndoRedoCommands(UndoTarget.none, null, null),
    };
  }

  /// What is undone, for tooltips.
  String get subject => switch (target) {
    UndoTarget.annotations => 'annotation',
    UndoTarget.music => 'score edit',
    UndoTarget.recognition => 'correction',
    UndoTarget.none => '',
  };

  /// The keyboard shortcuts bound by the workspace (recognition
  /// corrections); the score editor handles its own keys.
  bool get hasShortcuts => target == UndoTarget.recognition;
}

// =============================================================================
// Catalogue
// =============================================================================

const _ctrlO = SingleActivator(LogicalKeyboardKey.keyO, control: true);
const _ctrlShiftO = SingleActivator(
  LogicalKeyboardKey.keyO,
  control: true,
  shift: true,
);
const _ctrlS = SingleActivator(LogicalKeyboardKey.keyS, control: true);
const _ctrlShiftS = SingleActivator(
  LogicalKeyboardKey.keyS,
  control: true,
  shift: true,
);
const _ctrlShiftP = SingleActivator(
  LogicalKeyboardKey.keyP,
  control: true,
  shift: true,
);
const _ctrlW = SingleActivator(LogicalKeyboardKey.keyW, control: true);
const _ctrlN = SingleActivator(LogicalKeyboardKey.keyN, control: true);

IconData scoreModeIcon(ScoreMode m) => switch (m) {
  ScoreMode.original => Icons.image_outlined,
  ScoreMode.recognition => Icons.document_scanner_outlined,
  ScoreMode.digital => Icons.music_note_outlined,
  ScoreMode.sideBySide => Icons.vertical_split_outlined,
};

/// Every application command, by category. [touch] adds what the desktop
/// keeps in its permanent panels (pages, inspector, the recognition
/// workspace, the export sheet), passed in by the touch layout.
List<AppMenuCategory> appMenuCategories(
  BuildContext context,
  AppCommands cmd, {
  bool touch = false,
  VoidCallback? onPages,
  VoidCallback? onInspector,
  VoidCallback? onExport,
  VoidCallback? onRecognitionWorkspace,
  VoidCallback? onOverlays,
}) {
  final s = AppScope.of(context);
  final navigator = Navigator.of(context);
  final doc = s.hasDocument;
  final idle = !s.running;
  final docIdle = doc && idle;
  final hasSymbols = s.current?.symbols.isNotEmpty ?? false;
  final undo = UndoRedoCommands.of(s);
  final sel = s.selectedStage;
  final pv = s.preview;
  final regenerate = pv.result != null;
  // Feature 20: the stage-level commands are advanced recognition tools.
  final settingsR = s.recognitionSettings;
  final adv = settingsR.advancedTools;
  final status = s.scoreStatus;

  final file = AppMenuCategory('File', Icons.folder_outlined, ModeAccent.read, [
    AppMenuAction(
      'Open document…',
      s.canImport ? () => cmd.openDocument() : null,
      icon: Icons.folder_open_outlined,
      shortcut: _ctrlO,
      key: const ValueKey('menu-open-document'),
    ),
    AppMenuAction(
      'New score…',
      s.canImport && s.engineAvailable ? () => cmd.newScore() : null,
      icon: Icons.note_add_outlined,
      shortcut: _ctrlN,
      subtitle: 'Blank staff paper: piano, treble or bass',
      key: const ValueKey('menu-new-score'),
    ),
    AppMenuAction(
      'Open project…',
      idle ? () => cmd.openProject() : null,
      icon: Icons.inventory_2_outlined,
      shortcut: _ctrlShiftO,
      key: const ValueKey('menu-open-project'),
    ),
    const AppMenuDivider(),
    AppMenuAction(
      'Save project',
      docIdle ? () => cmd.saveProject() : null,
      icon: Icons.save_outlined,
      shortcut: _ctrlS,
      subtitle: s.dirty ? 'Unsaved changes' : null,
      key: const ValueKey('menu-save'),
    ),
    AppMenuAction(
      'Save project as…',
      docIdle ? () => cmd.saveProject(saveAs: true) : null,
      icon: Icons.save_as_outlined,
      shortcut: _ctrlShiftS,
      key: const ValueKey('menu-save-as'),
    ),
    const AppMenuDivider(),
    if (touch && onExport != null)
      AppMenuAction(
        'Export…',
        doc ? onExport : null,
        icon: Icons.ios_share_rounded,
        subtitle: 'PDF, image of the view, recognition results',
        key: const ValueKey('touch-export'),
      )
    else ...[
      AppMenuAction(
        'Export PDF…',
        cmd.canExportPdf ? cmd.exportPdf : null,
        icon: Icons.picture_as_pdf_outlined,
        shortcut: _ctrlShiftP,
        key: const ValueKey('menu-export-pdf'),
      ),
      AppMenuAction(
        'Export current view with overlays (PNG)…',
        doc ? cmd.exportViewImage : null,
        icon: Icons.image_outlined,
        key: const ValueKey('menu-export-image'),
      ),
      AppMenuAction(
        'Export recognition results…',
        docIdle ? cmd.exportResults : null,
        icon: Icons.file_download_outlined,
        key: const ValueKey('menu-export-results'),
      ),
    ],
    if (touch && onInspector != null)
      AppMenuAction(
        'Document properties',
        doc ? onInspector : null,
        icon: Icons.description_outlined,
        subtitle: 'File, pages, inspector and properties',
      ),
    const AppMenuDivider(),
    AppMenuAction(
      'Close document',
      docIdle ? cmd.closeDocument : null,
      icon: Icons.close_rounded,
      shortcut: _ctrlW,
      key: const ValueKey('menu-close-document'),
    ),
  ]);

  final edit = AppMenuCategory('Edit', Icons.edit_outlined, ModeAccent.edit, [
    AppMenuAction(
      undo.hasTarget ? 'Undo ${undo.subject}' : 'Undo',
      undo.undo,
      icon: Icons.undo_rounded,
      shortcut: undo.hasShortcuts
          ? const SingleActivator(LogicalKeyboardKey.keyZ, control: true)
          : null,
      closesMenu: false,
      key: const ValueKey('menu-undo'),
    ),
    AppMenuAction(
      undo.hasTarget ? 'Redo ${undo.subject}' : 'Redo',
      undo.redo,
      icon: Icons.redo_rounded,
      shortcut: undo.hasShortcuts
          ? const SingleActivator(
              LogicalKeyboardKey.keyZ,
              control: true,
              shift: true,
            )
          : null,
      closesMenu: false,
      key: const ValueKey('menu-redo'),
    ),
    const AppMenuDivider(),
    AppMenuAction(
      'Correct recognition results',
      doc
          ? () {
              if (s.correcting) {
                s.setMode(InteractionMode.inspection);
              } else {
                // Corrections are made on the scanned page.
                if (pv.mode == ScoreMode.digital) {
                  pv.setMode(ScoreMode.recognition);
                }
                s.setMode(InteractionMode.correction);
              }
            }
          : null,
      icon: Icons.edit_note_rounded,
      checked: s.correcting,
      shortcut: const SingleActivator(LogicalKeyboardKey.keyE, control: true),
      subtitle: 'Add, move, delete and link recognised symbols',
      key: const ValueKey('menu-correction-mode'),
    ),
    AppMenuAction(
      'Rectangle selection tool',
      doc && !s.correcting
          ? () => s.setTool(
              s.tool == ViewerTool.select ? ViewerTool.pan : ViewerTool.select,
            )
          : null,
      icon: Icons.highlight_alt,
      checked: s.tool == ViewerTool.select,
      closesMenu: false,
      key: const ValueKey('menu-rectangle-tool'),
    ),
    const AppMenuDivider(),
    AppMenuAction(
      'Select all symbols',
      hasSymbols ? s.selectAll : null,
      icon: Icons.select_all,
      shortcut: const SingleActivator(LogicalKeyboardKey.keyA, control: true),
    ),
    AppMenuAction(
      'Clear selection',
      s.selection.isNotEmpty ? s.clearSelection : null,
      icon: Icons.deselect,
    ),
    const AppMenuDivider(),
    AppMenuAction(
      'Next low-confidence symbol',
      hasSymbols ? () => s.nextLowConfidence() : null,
      icon: Icons.keyboard_arrow_down_rounded,
      shortcut: const SingleActivator(LogicalKeyboardKey.f3),
    ),
    AppMenuAction(
      'Previous low-confidence symbol',
      hasSymbols ? () => s.nextLowConfidence(backwards: true) : null,
      icon: Icons.keyboard_arrow_up_rounded,
      shortcut: const SingleActivator(LogicalKeyboardKey.f3, shift: true),
    ),
    const AppMenuDivider(),
    pageManagementGroup(s, cmd),
  ]);

  final view = AppMenuCategory(
    'View',
    Icons.visibility_outlined,
    ModeAccent.read,
    [
      AppMenuChoice(
        'Score view',
        icon: Icons.view_carousel_outlined,
        enabled: doc,
        [
          for (final m in ScoreMode.shown(
            advanced: s.recognitionSettings.advancedTools,
            current: s.preview.mode,
            created: s.isCreatedScore,
          ))
            AppMenuOption(
              m.label,
              pv.mode == m,
              () => pv.setMode(m),
              icon: scoreModeIcon(m),
            ),
        ],
      ),
      if (touch && onPages != null)
        AppMenuAction(
          'Pages',
          doc ? onPages : null,
          icon: Icons.auto_stories_outlined,
          subtitle: 'Thumbnails and page navigation',
        ),
      AppMenuAction(
        'Page settings…',
        pv.result == null ? null : () => showScoreLayoutPanel(context, s),
        icon: Icons.view_column_outlined,
        subtitle: 'Measures per system and line breaks of the digital score',
      ),
      // Feature 20: the processed page views and the recognition overlays
      // are debugging tools (Settings › Advanced Recognition Tools).
      if (adv) ...[
      const AppMenuDivider(),
      AppMenuGroup('Scanned page views', icon: Icons.layers_outlined, [
        AppMenuChoice('Primary view', [
          for (final v in ScoreView.values)
            AppMenuOption(
              v.label,
              s.primaryView == v,
              () => s.setPrimaryView(v),
            ),
        ]),
        AppMenuChoice('Comparison view', [
          for (final v in ScoreView.values)
            AppMenuOption(
              v.label,
              s.secondaryView == v,
              () => s.setSecondaryView(v),
            ),
        ]),
        AppMenuAction(
          'Compare two page views',
          doc ? () => s.setSideBySide(!s.sideBySide) : null,
          icon: Icons.view_column_outlined,
          checked: s.sideBySide,
          closesMenu: false,
          key: const ValueKey('menu-compare'),
        ),
      ]),
      if (touch && onOverlays != null)
        AppMenuAction(
          'Overlays…',
          doc ? onOverlays : null,
          icon: Icons.layers_outlined,
        )
      else
        AppMenuGroup('Overlays', icon: Icons.layers_outlined, [
          for (final l in OverlayLayer.values)
            AppMenuAction(
              l.label,
              () => s.setOverlay(l, !(s.overlays[l] ?? false)),
              checked: s.overlays[l] ?? false,
              closesMenu: false,
            ),
        ]),
      ],
      const AppMenuDivider(),
      AppMenuAction(
        'Zoom in',
        doc ? () => s.zoomBy(1.25) : null,
        icon: Icons.zoom_in,
        shortcut: const SingleActivator(
          LogicalKeyboardKey.equal,
          control: true,
        ),
        closesMenu: false,
      ),
      AppMenuAction(
        'Zoom out',
        doc ? () => s.zoomBy(0.8) : null,
        icon: Icons.zoom_out,
        shortcut: const SingleActivator(
          LogicalKeyboardKey.minus,
          control: true,
        ),
        closesMenu: false,
      ),
      AppMenuAction(
        'Fit page',
        doc ? s.fitPage : null,
        icon: Icons.fit_screen_outlined,
        shortcut: const SingleActivator(
          LogicalKeyboardKey.digit0,
          control: true,
        ),
      ),
      AppMenuAction(
        'Fit width',
        doc ? s.fitWidth : null,
        icon: Icons.width_full_outlined,
        shortcut: const SingleActivator(
          LogicalKeyboardKey.digit9,
          control: true,
        ),
      ),
      if (!touch) ...[
        const AppMenuDivider(),
        AppMenuAction(
          'Left panel',
          () => s.togglePanel(left: true),
          checked: s.leftVisible,
          closesMenu: false,
          key: const ValueKey('menu-left-panel'),
        ),
        AppMenuAction(
          'Right panel',
          () => s.togglePanel(right: true),
          checked: s.rightVisible,
          closesMenu: false,
          key: const ValueKey('menu-right-panel'),
        ),
        AppMenuAction(
          'Diagnostics panel',
          () => s.togglePanel(bottom: true),
          checked: s.bottomVisible,
          closesMenu: false,
          key: const ValueKey('menu-bottom-panel'),
        ),
      ],
      const AppMenuDivider(),
      AppMenuAction(
        'Full screen',
        doc ? () => s.setFocusMode(true) : null,
        icon: Icons.fullscreen_rounded,
        shortcut: const SingleActivator(LogicalKeyboardKey.f11),
        key: const ValueKey('menu-fullscreen'),
      ),
    ],
  );

  final recognition = AppMenuCategory(
    'Recognition',
    Icons.document_scanner_outlined,
    ModeAccent.warning,
    [
      if (touch && onRecognitionWorkspace != null)
        AppMenuAction(
          'Recognition workspace',
          onRecognitionWorkspace,
          icon: Icons.insights_outlined,
          subtitle: 'Pipeline, progress, log, warnings, statistics, inspector',
          key: const ValueKey('touch-recognition'),
        ),
      if (!adv) ...[
        AppMenuAction(
          'Generate Digital Score',
          s.canGeneratePreview || canRecognizeForScore(s)
              ? () => generateDigitalScore(s)
              : null,
          icon: Icons.auto_awesome_rounded,
          subtitle: 'Recognize the score and generate its digital score',
          key: const ValueKey('menu-generate-digital-score'),
        ),
        AppMenuAction(
          'Cancel Recognition',
          status.canCancel || s.running ? cmd.stop : null,
          icon: Icons.close_rounded,
          shortcut: const SingleActivator(LogicalKeyboardKey.escape),
          key: const ValueKey('menu-cancel-recognition'),
        ),
        AppMenuAction(
          status.retryLabel,
          status.canRetry ? () => s.startAutomaticRecognition() : null,
          icon: Icons.refresh_rounded,
          key: const ValueKey('menu-retry-recognition'),
        ),
      ],
      if (adv) ...[
      AppMenuAction(
        'Run all stages (current page)',
        docIdle ? cmd.runPage : null,
        icon: Icons.play_arrow_rounded,
        shortcut: const SingleActivator(LogicalKeyboardKey.f5),
        key: const ValueKey('menu-run-page'),
      ),
      AppMenuAction(
        'Run all stages (all pages)',
        docIdle ? cmd.runAll : null,
        icon: Icons.fast_forward_rounded,
        shortcut: const SingleActivator(LogicalKeyboardKey.f5, shift: true),
        key: const ValueKey('menu-run-all'),
      ),
      AppMenuAction(
        'Stop',
        s.running ? cmd.stop : null,
        icon: Icons.stop_rounded,
        shortcut: const SingleActivator(LogicalKeyboardKey.escape),
        key: const ValueKey('menu-stop'),
      ),
      const AppMenuDivider(),
      AppMenuGroup('Run up to stage', icon: Icons.playlist_play_rounded, [
        for (final st in Stage.values)
          AppMenuAction(
            st.label,
            docIdle ? () => s.runCurrentPage(st, RunMode.upTo) : null,
          ),
      ]),
      AppMenuAction(
        'Run selected stage only (${sel.label})',
        docIdle ? () => s.runCurrentPage(sel, RunMode.single) : null,
        icon: Icons.play_circle_outline,
      ),
      AppMenuAction(
        'Re-run selected stage (${sel.label})',
        docIdle ? () => s.runCurrentPage(sel, RunMode.rerun) : null,
        icon: Icons.replay_rounded,
      ),
      const AppMenuDivider(),
      AppMenuAction(
        regenerate ? 'Regenerate digital score' : 'Generate digital score',
        s.canGeneratePreview ? () => generateDigitalScore(s) : null,
        icon: regenerate ? Icons.refresh_rounded : Icons.music_note_outlined,
        key: const ValueKey('menu-generate-score'),
      ),
      const AppMenuDivider(),
      AppMenuAction(
        'Reset results of this page',
        docIdle
            ? () => s.resetResults(page: s.currentPage, from: Stage.import)
            : null,
        icon: Icons.restart_alt_rounded,
      ),
      AppMenuAction(
        'Reset results of all pages',
        docIdle ? () => s.resetResults(from: Stage.import) : null,
        icon: Icons.restart_alt_rounded,
      ),
      AppMenuAction(
        'Recognition parameters…',
        s.engineAvailable ? () => showParametersDialog(context) : null,
        icon: Icons.tune_rounded,
        key: const ValueKey('menu-parameters'),
      ),
      ],
    ],
  );

  final tools = AppMenuCategory(
    'Tools',
    Icons.handyman_outlined,
    ModeAccent.practice,
    [
      AppMenuAction(
        'Metronome',
        s.metronome.showPanel,
        icon: Icons.av_timer_rounded,
        key: const ValueKey('menu-metronome'),
      ),
      AppMenuAction(
        'Tap tempo',
        s.metronome.tap,
        icon: Icons.touch_app_outlined,
        shortcut: const SingleActivator(
          LogicalKeyboardKey.keyT,
          control: true,
          shift: true,
        ),
        closesMenu: false,
      ),
      AppMenuAction(
        'Pitch Detection Lab',
        () => pushPitchLab(navigator),
        icon: Icons.graphic_eq_rounded,
        key: const ValueKey('menu-pitch-lab'),
      ),
      const AppMenuDivider(),
      AppMenuAction('Clear log', s.clearLog, icon: Icons.delete_sweep_outlined),
    ],
  );

  final settings = AppMenuCategory(
    'Settings',
    Icons.settings_outlined,
    ModeAccent.annotate,
    [
      AppMenuChoice('Theme', icon: Icons.palette_outlined, [
        AppMenuOption(
          'System',
          s.themeMode == ThemeMode.system,
          () => s.setThemeMode(ThemeMode.system),
          icon: Icons.brightness_auto_outlined,
        ),
        AppMenuOption(
          'Light',
          s.themeMode == ThemeMode.light,
          () => s.setThemeMode(ThemeMode.light),
          icon: Icons.light_mode_outlined,
        ),
        AppMenuOption(
          'Dark',
          s.themeMode == ThemeMode.dark,
          () => s.setThemeMode(ThemeMode.dark),
          icon: Icons.dark_mode_outlined,
        ),
      ]),
      const AppMenuDivider(),
      // Feature 20: recognition settings (stored on the device).
      AppMenuAction(
        'Automatic Recognition',
        () => settingsR.setAutomaticRecognition(!settingsR.automaticRecognition),
        checked: settingsR.automaticRecognition,
        closesMenu: false,
        icon: Icons.auto_awesome_outlined,
        subtitle: 'Recognize imported scores and generate the digital score automatically',
        key: const ValueKey('menu-setting-automatic'),
      ),
      AppMenuAction(
        'Progressive Display',
        () => settingsR.setProgressiveDisplay(!settingsR.progressiveDisplay),
        checked: settingsR.progressiveDisplay,
        closesMenu: false,
        icon: Icons.view_day_outlined,
        subtitle: 'Show recognized pages while the others are being recognized',
        key: const ValueKey('menu-setting-progressive'),
      ),
      AppMenuAction(
        'Advanced Recognition Tools',
        () => settingsR.setAdvancedTools(!settingsR.advancedTools),
        checked: settingsR.advancedTools,
        closesMenu: false,
        icon: Icons.biotech_outlined,
        subtitle: 'Individual recognition stages, pipeline, recognition views and debugging tools',
        key: const ValueKey('menu-setting-advanced'),
      ),
    ],
  );

  final help = AppMenuCategory(
    'Help & About',
    Icons.help_outline_rounded,
    ModeAccent.read,
    [
      AppMenuAction(
        'Keyboard shortcuts',
        () => showShortcutsDialog(context),
        icon: Icons.keyboard_outlined,
        key: const ValueKey('menu-shortcuts'),
      ),
      AppMenuAction(
        'About MaestroVision',
        () => showAboutNavaSync(context),
        icon: Icons.info_outline_rounded,
        key: const ValueKey('menu-about'),
      ),
    ],
  );

  return [file, edit, view, recognition, tools, settings, help];
}

// =============================================================================
// Desktop: nested menus
// =============================================================================

/// The three-dot button of the desktop toolbar: one submenu per category,
/// with icons and shortcuts.
class AppMenuButton extends StatelessWidget {
  const AppMenuButton({super.key, required this.commands});
  final AppCommands commands;

  @override
  Widget build(BuildContext context) {
    final categories = appMenuCategories(context, commands);
    return MenuAnchor(
      key: const ValueKey('app-menu'),
      alignmentOffset: const Offset(0, 6),
      menuChildren: [
        for (final c in categories)
          SubmenuButton(
            key: ValueKey('app-menu-${c.label.split(' ').first.toLowerCase()}'),
            leadingIcon: _CategoryIcon(category: c),
            menuChildren: [
              for (final n in c.children) ...desktopMenuNodes(context, n),
            ],
            child: Text(c.label),
          ),
      ],
      builder: (context, controller, _) => IconButton(
        key: const ValueKey('tb-menu'),
        tooltip:
            'Menu: file, edit, view, recognition, tools, settings and help',
        icon: const Icon(Icons.more_vert_rounded),
        isSelected: controller.isOpen,
        onPressed: () =>
            controller.isOpen ? controller.close() : controller.open(),
      ),
    );
  }
}

class _CategoryIcon extends StatelessWidget {
  const _CategoryIcon({required this.category});
  final AppMenuCategory category;

  @override
  Widget build(BuildContext context) => Container(
    width: 26,
    height: 26,
    decoration: BoxDecoration(
      color: category.accent.container(context),
      borderRadius: BorderRadius.circular(8),
    ),
    child: Icon(
      category.icon,
      size: 16,
      color: category.accent.foreground(context),
    ),
  );
}

const _noIcon = SizedBox(width: 18);

/// A round colour swatch (ink presets).
class MenuSwatch extends StatelessWidget {
  const MenuSwatch({super.key, required this.color, this.size = 18});
  final Color color;
  final double size;

  @override
  Widget build(BuildContext context) => Container(
    width: size,
    height: size,
    decoration: BoxDecoration(
      color: color,
      shape: BoxShape.circle,
      border: Border.all(
        color: Theme.of(context).colorScheme.outline.withValues(alpha: 0.6),
      ),
    ),
  );
}

Widget _optionLead(AppMenuOption o, {double size = 18}) => o.color != null
    ? MenuSwatch(color: o.color!, size: size)
    : o.icon != null
    ? Icon(o.icon, size: size)
    : SizedBox(width: size);

/// The desktop rendering of menu nodes (dropdowns and submenus).
List<Widget> desktopMenuNodes(BuildContext context, AppMenuNode n) {
  final danger = ModeAccent.danger.foreground(context);
  return switch (n) {
    AppMenuDivider() => const [Divider(height: 9)],
    AppMenuAction(checked: final bool checked) => [
      CheckboxMenuButton(
        key: n.key,
        value: checked,
        shortcut: n.shortcut,
        closeOnActivate: n.closesMenu,
        onChanged: n.onPressed == null ? null : (_) => n.onPressed!(),
        child: Text(n.label),
      ),
    ],
    AppMenuAction() => [
      MenuItemButton(
        key: n.key,
        leadingIcon: n.icon == null
            ? _noIcon
            : Icon(n.icon, size: 18, color: n.destructive ? danger : null),
        shortcut: n.shortcut,
        closeOnActivate: n.closesMenu,
        onPressed: n.onPressed,
        child: Text(
          n.label,
          style: n.destructive && n.onPressed != null
              ? TextStyle(color: danger)
              : null,
        ),
      ),
    ],
    AppMenuChoice(inline: true) => [
      Padding(
        padding: const EdgeInsets.fromLTRB(12, 6, 12, 2),
        child: Text(
          n.label,
          style: Theme.of(context).textTheme.labelSmall?.copyWith(
            color: Theme.of(context).colorScheme.onSurfaceVariant,
            fontWeight: FontWeight.w700,
          ),
        ),
      ),
      for (final o in n.options)
        Semantics(
          selected: o.selected,
          child: MenuItemButton(
            leadingIcon: _optionLead(o),
            trailingIcon: o.selected
                ? const Icon(Icons.check_rounded, size: 18)
                : const SizedBox(width: 18),
            onPressed: n.enabled ? o.onSelected : null,
            child: Text(
              o.label,
              style: o.selected
                  ? const TextStyle(fontWeight: FontWeight.w700)
                  : null,
            ),
          ),
        ),
    ],
    AppMenuChoice() => [
      SubmenuButton(
        leadingIcon: n.icon == null ? _noIcon : Icon(n.icon, size: 18),
        menuChildren: [
          for (final o in n.options)
            RadioMenuButton<bool>(
              value: true,
              groupValue: o.selected,
              onChanged: n.enabled ? (_) => o.onSelected() : null,
              trailingIcon: o.color == null ? null : _optionLead(o),
              child: Text(o.label),
            ),
        ],
        child: Text(n.label),
      ),
    ],
    AppMenuSlider() => [_MenuSlider(node: n, dense: true)],
    AppMenuGroup() => [
      SubmenuButton(
        leadingIcon: n.icon == null ? _noIcon : Icon(n.icon, size: 18),
        menuChildren: [
          for (final c in n.children) ...desktopMenuNodes(context, c),
        ],
        child: Text(n.label),
      ),
    ],
  };
}

/// A labelled slider row (menus and touch panels).
class _MenuSlider extends StatelessWidget {
  const _MenuSlider({required this.node, this.dense = false});
  final AppMenuSlider node;
  final bool dense;

  @override
  Widget build(BuildContext context) {
    final n = node;
    final theme = Theme.of(context);
    final v = n.value.clamp(n.min, n.max).toDouble();
    final shown = n.format?.call(v) ?? v.toStringAsFixed(1);
    return Padding(
      key: n.key,
      padding: EdgeInsets.fromLTRB(dense ? 12 : 16, 4, dense ? 8 : 12, 4),
      child: SizedBox(
        width: dense ? 260 : null,
        child: Row(
          children: [
            if (n.icon != null) ...[
              Icon(n.icon, size: dense ? 18 : 22),
              const SizedBox(width: 8),
            ],
            SizedBox(
              width: dense ? 70 : 88,
              child: Text(n.label, style: theme.textTheme.bodyMedium),
            ),
            Expanded(
              child: Slider(
                value: v,
                min: n.min,
                max: n.max,
                label: shown,
                semanticFormatterCallback: (x) =>
                    '${n.label} ${n.format?.call(x) ?? x.toStringAsFixed(1)}',
                onChanged: n.onChanged,
                onChangeEnd: n.onChangeEnd,
              ),
            ),
            SizedBox(
              width: 40,
              child: Text(
                shown,
                textAlign: TextAlign.end,
                style: theme.textTheme.labelMedium,
              ),
            ),
          ],
        ),
      ),
    );
  }
}

// =============================================================================
// Touch: expandable bottom sheet
// =============================================================================

/// The touch menu: one expandable section per category, rows of at least
/// 48 logical pixels. [build] gives the categories (rebuilt with the state,
/// so toggles show their new value while the sheet stays open).
Future<void> showAppMenuSheet(
  BuildContext context, {
  required List<AppMenuCategory> Function(BuildContext sheet) build,
  String title = 'Menu',
  Set<String> expanded = const {'View'},
}) => showWorkspaceSheet(
  context,
  title: title,
  icon: Icons.more_horiz_rounded,
  heightFactor: 0.8,
  child: Builder(
    builder: (sheet) {
      // Rebuilds with the application state.
      AppScope.of(sheet);
      final categories = build(sheet);
      void run(AppMenuAction a) {
        if (a.closesMenu) Navigator.pop(sheet);
        a.onPressed!();
      }

      return ListView(
        key: const ValueKey('app-menu-sheet'),
        padding: const EdgeInsets.fromLTRB(8, 0, 8, 24),
        children: [
          for (final c in categories)
            ExpansionTile(
              key: PageStorageKey('app-menu-${c.label}'),
              initiallyExpanded: expanded.contains(c.label),
              leading: IconBadge(icon: c.icon, accent: c.accent, size: 40),
              title: Text(
                c.label,
                style: const TextStyle(fontWeight: FontWeight.w600),
              ),
              shape: const Border(),
              collapsedShape: const Border(),
              childrenPadding: const EdgeInsets.only(left: 12, bottom: 8),
              children: [
                for (final n in c.children) ..._touchNode(sheet, n, run),
              ],
            ),
        ],
      );
    },
  ),
);

/// The touch rendering of menu nodes (sheets and expandable panels):
/// rows of at least 48 logical pixels.
List<Widget> touchMenuNodes(
  BuildContext context,
  AppMenuNode n,
  void Function(AppMenuAction) run,
) => _touchNode(context, n, run);

List<Widget> _touchNode(
  BuildContext context,
  AppMenuNode n,
  void Function(AppMenuAction) run,
) {
  final theme = Theme.of(context);
  return switch (n) {
    AppMenuDivider() => const [Divider(height: 12, indent: 16, endIndent: 16)],
    AppMenuAction(checked: final bool checked) => [
      SwitchListTile(
        key: n.key,
        secondary: n.icon == null ? null : Icon(n.icon),
        title: Text(n.label),
        subtitle: n.subtitle == null ? null : Text(n.subtitle!),
        value: checked,
        onChanged: n.onPressed == null ? null : (_) => run(n),
      ),
    ],
    AppMenuAction() => [
      ListTile(
        key: n.key,
        minTileHeight: 52,
        leading: Icon(
          n.icon ?? Icons.chevron_right_rounded,
          color: n.destructive && n.onPressed != null
              ? ModeAccent.danger.foreground(context)
              : null,
        ),
        textColor: n.destructive ? ModeAccent.danger.foreground(context) : null,
        title: Text(n.label),
        subtitle: n.subtitle == null ? null : Text(n.subtitle!),
        enabled: n.onPressed != null,
        onTap: n.onPressed == null ? null : () => run(n),
      ),
    ],
    AppMenuChoice() => [
      Padding(
        padding: const EdgeInsets.fromLTRB(16, 8, 16, 4),
        child: Text(n.label, style: theme.textTheme.labelLarge),
      ),
      Padding(
        padding: const EdgeInsets.fromLTRB(12, 0, 12, 8),
        child: Wrap(
          spacing: 8,
          runSpacing: 8,
          children: [
            for (final o in n.options)
              ChoiceChip(
                avatar: o.color != null
                    ? MenuSwatch(color: o.color!)
                    : o.icon == null
                    ? null
                    : Icon(o.icon, size: 18),
                tooltip: o.label,
                label: Text(o.label),
                selected: o.selected,
                materialTapTargetSize: MaterialTapTargetSize.padded,
                onSelected: n.enabled ? (_) => o.onSelected() : null,
              ),
          ],
        ),
      ),
    ],
    AppMenuSlider() => [_MenuSlider(node: n)],
    AppMenuGroup() => [
      ExpansionTile(
        leading: Icon(n.icon ?? Icons.folder_outlined),
        title: Text(n.label),
        shape: const Border(),
        collapsedShape: const Border(),
        childrenPadding: const EdgeInsets.only(left: 12),
        children: [for (final c in n.children) ..._touchNode(context, c, run)],
      ),
    ],
  };
}


/// Blank score creation: Add Blank Page, Duplicate, Delete, Move Up / Down
/// for the page in view (menu bar, touch menu).
AppMenuGroup pageManagementGroup(AppState s, AppCommands cmd) {
  final can = s.canManagePages;
  final target = s.hasDocument ? s.pageActionTarget : 0;
  return AppMenuGroup('Pages', icon: Icons.auto_stories_outlined, [
    AppMenuAction(
      'Add blank page after page ${target + 1}…',
      can ? () => cmd.addBlankPage(position: BlankPagePosition.after) : null,
      icon: Icons.note_add_outlined,
      key: const ValueKey('menu-add-blank-page'),
    ),
    AppMenuAction(
      'Add blank page before page ${target + 1}…',
      can ? () => cmd.addBlankPage(position: BlankPagePosition.before) : null,
      icon: Icons.post_add_outlined,
      key: const ValueKey('menu-add-blank-page-before'),
    ),
    AppMenuAction(
      'Add blank page at the end…',
      can ? () => cmd.addBlankPage(position: BlankPagePosition.end) : null,
      icon: Icons.playlist_add_outlined,
      key: const ValueKey('menu-add-blank-page-end'),
    ),
    const AppMenuDivider(),
    AppMenuAction(
      'Duplicate page ${target + 1}',
      can ? () => cmd.duplicatePage(target) : null,
      icon: Icons.content_copy_outlined,
      key: const ValueKey('menu-duplicate-page'),
    ),
    AppMenuAction(
      'Move page ${target + 1} up',
      s.canMovePage(-1, target) ? () => cmd.movePage(-1, target) : null,
      icon: Icons.arrow_upward_rounded,
      key: const ValueKey('menu-move-page-up'),
    ),
    AppMenuAction(
      'Move page ${target + 1} down',
      s.canMovePage(1, target) ? () => cmd.movePage(1, target) : null,
      icon: Icons.arrow_downward_rounded,
      key: const ValueKey('menu-move-page-down'),
    ),
    AppMenuAction(
      'Delete page ${target + 1}…',
      s.canDeletePage ? () => cmd.deletePage(target) : null,
      icon: Icons.delete_outline_rounded,
      destructive: true,
      key: const ValueKey('menu-delete-page'),
    ),
  ]);
}
