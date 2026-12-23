// The Edit and Annotate tools, grouped once and shown three ways
// (adaptive_toolbars.dart): grouped dropdowns on the desktop, a floating
// contextual toolbar on tablets, an expandable bottom toolbar on phones.
//
// Every entry calls the existing editing operations (AppState,
// ScoreEditorController) or the AnnotationController: there is one editing
// system, with one selection, one active tool and one undo history,
// whatever the presentation.

import 'dart:math' as math;

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../../models/annotations.dart';
import '../../state/annotations.dart';
import '../../state/app_state.dart';
import '../app_menu.dart';
import '../design/tokens.dart';
import '../responsive/panel_sheets.dart' show showMusicPropertiesSheet;
import '../score_editor_ui.dart' show showScoreLayoutPanel;
import '../staff_line_ui.dart';

/// A group of tools: one toolbar button (desktop), one bottom-bar category
/// (phones), one section of the "All tools" sheet.
class ToolGroup {
  const ToolGroup({
    required this.id,
    required this.label,
    required this.icon,
    required this.accent,
    required this.children,
    this.primary,
    this.selected = false,
    this.valueLabel,
    this.swatch,
  });

  /// The current ink, shown on the button (Style).
  final Color? swatch;

  /// Stable identifier, used in widget keys such as `edit-group-notes`.
  final String id;
  final String label;
  final IconData icon;
  final ModeAccent accent;
  final List<AppMenuNode> children;

  /// The group's main tool, chosen by the button itself (the arrow opens
  /// the rest); null: the button opens the menu.
  final AppMenuAction? primary;

  /// The active tool belongs to this group.
  final bool selected;

  /// The current value shown on the button (e.g. the duration).
  final String? valueLabel;

  AppMenuCategory get asCategory =>
      AppMenuCategory(label, icon, accent, children);
}

/// The groups' accents: editing blue, annotation purple, selection indigo,
/// duration green, measures orange (destructive entries are red).
abstract final class ToolAccents {
  static const edit = ModeAccent.edit;
  static const annotate = ModeAccent.annotate;
  static const selection = ModeAccent.read;
  static const duration = ModeAccent.practice;
  static const measures = ModeAccent.warning;
}

// =============================================================================
// Edit mode
// =============================================================================

String _cap(String s) =>
    s.isEmpty ? s : '${s[0].toUpperCase()}${s.substring(1)}';

/// The editing state the groups need, computed once per build.
class EditContext {
  EditContext(this.s)
    : ed = s.scoreEditor,
      can = s.canEditMusic,
      sel = s.canEditMusic ? s.selectedMusicEvents : const [] {
    notes = sel.any((e) => e.isNote);
    rests = sel.isNotEmpty && sel.every((e) => e.isRest);
    chord = sel.any((e) => e.isChord);
  }
  final AppState s;
  final ScoreEditController ed;
  final bool can;
  final List<EditableEvent> sel;
  late final bool notes, rests, chord;

  bool get hasSelection => sel.isNotEmpty;
  bool get single => sel.length == 1;

  /// What is selected, in words (the contextual toolbar's title).
  String get selectionLabel {
    if (sel.isEmpty) return 'Nothing selected';
    if (single) {
      final e = sel.single;
      if (e.isChord) return 'Chord note';
      return e.isRest ? 'Rest' : 'Note';
    }
    if (rests) return '${sel.length} rests';
    if (sel.every((e) => e.isNote)) return '${sel.length} notes';
    return '${sel.length} selected';
  }

  // --- Commands (each is the existing operation) ---------------------------

  AppMenuAction tool(ScoreTool t, IconData icon, String tip, {String? key}) =>
      AppMenuAction(
        t == ScoreTool.select
            ? 'Select'
            : t == ScoreTool.pan
            ? 'Pan'
            : _cap(t.label),
        can ? () => ed.setTool(t) : null,
        icon: icon,
        checked: ed.tool == t,
        subtitle: tip,
        closesMenu: true,
        key: ValueKey(key ?? 'edit-tool-${t.name}'),
      );

  AppMenuAction get selectTool => tool(
    ScoreTool.select,
    Icons.near_me_rounded,
    'Select; drag notes vertically to change their pitch',
  );
  AppMenuAction get panTool =>
      tool(ScoreTool.pan, Icons.pan_tool_outlined, 'Move the score');
  AppMenuAction get insertNoteTool => tool(
    ScoreTool.insertNote,
    Icons.music_note_rounded,
    'Tap a staff position to insert a note',
  );
  AppMenuAction get insertRestTool => tool(
    ScoreTool.insertRest,
    Icons.pause_rounded,
    'Tap a position to insert a rest',
  );
  AppMenuAction get addToChordTool => tool(
    ScoreTool.addToChord,
    Icons.queue_music_rounded,
    'Select a note, then tap the pitch to add',
  );

  AppMenuAction get pitchUp => AppMenuAction(
    'Pitch up one step',
    notes ? () => s.moveSelectedDiatonic(1) : null,
    icon: Icons.keyboard_arrow_up_rounded,
    shortcut: const SingleActivator(LogicalKeyboardKey.arrowUp),
    closesMenu: false,
    key: const ValueKey('edit-step-up'),
  );
  AppMenuAction get pitchDown => AppMenuAction(
    'Pitch down one step',
    notes ? () => s.moveSelectedDiatonic(-1) : null,
    icon: Icons.keyboard_arrow_down_rounded,
    shortcut: const SingleActivator(LogicalKeyboardKey.arrowDown),
    closesMenu: false,
    key: const ValueKey('edit-step-down'),
  );
  AppMenuAction get semitoneUp => AppMenuAction(
    'Semitone up',
    notes ? () => s.moveSelectedSemitones(1) : null,
    icon: Icons.arrow_upward_rounded,
    closesMenu: false,
    key: const ValueKey('edit-semi-up'),
  );
  AppMenuAction get semitoneDown => AppMenuAction(
    'Semitone down',
    notes ? () => s.moveSelectedSemitones(-1) : null,
    icon: Icons.arrow_downward_rounded,
    closesMenu: false,
    key: const ValueKey('edit-semi-down'),
  );
  AppMenuAction get octaveUp => AppMenuAction(
    'Octave up',
    notes ? () => s.moveSelectedOctaves(1) : null,
    icon: Icons.keyboard_double_arrow_up_rounded,
    shortcut: const SingleActivator(LogicalKeyboardKey.arrowUp, control: true),
    closesMenu: false,
    key: const ValueKey('edit-octave-up'),
  );
  AppMenuAction get octaveDown => AppMenuAction(
    'Octave down',
    notes ? () => s.moveSelectedOctaves(-1) : null,
    icon: Icons.keyboard_double_arrow_down_rounded,
    shortcut: const SingleActivator(
      LogicalKeyboardKey.arrowDown,
      control: true,
    ),
    closesMenu: false,
    key: const ValueKey('edit-octave-down'),
  );

  AppMenuAction get replace => AppMenuAction(
    'Replace with chosen duration',
    can && single
        ? () => s.replaceSelectedEvent(rest: sel.single.isRest)
        : null,
    icon: Icons.find_replace_rounded,
    subtitle: 'Note or rest: convert to the duration chosen in Duration',
    key: const ValueKey('edit-replace'),
  );
  AppMenuAction get convert => AppMenuAction(
    rests ? 'Convert to note' : 'Convert to rest / note',
    can && single ? s.convertSelectedEvent : null,
    icon: Icons.swap_horiz_rounded,
    key: const ValueKey('edit-convert'),
  );
  AppMenuAction get delete => AppMenuAction(
    'Delete',
    can && hasSelection ? s.deleteSelectedEvents : null,
    icon: Icons.delete_outline_rounded,
    shortcut: const SingleActivator(LogicalKeyboardKey.delete),
    destructive: true,
    key: const ValueKey('edit-delete'),
  );
  AppMenuAction get createChord => AppMenuAction(
    'Create chord from selection',
    can && chordProblem(sel) == null ? s.createChordFromSelection : null,
    icon: Icons.library_music_outlined,
    key: const ValueKey('edit-create-chord'),
  );
  AppMenuAction get selectChord => AppMenuAction(
    'Select chord',
    can && chord ? s.selectChordOfSelection : null,
    icon: Icons.unfold_more_rounded,
    subtitle: 'The whole chord of the selection',
    key: const ValueKey('edit-select-chord'),
  );
  AppMenuAction get separateChord => AppMenuAction(
    'Separate from chord',
    can && chord ? () => s.separateSelectedFromChord(voice: ed.voice) : null,
    icon: Icons.call_split_rounded,
    key: const ValueKey('edit-separate-chord'),
  );
  AppMenuAction get selectVoice => AppMenuAction(
    ed.voice == null
        ? 'Select voice (choose a voice first)'
        : 'Select voice ${ed.voice}',
    can && ed.voice != null ? () => s.selectVoice(ed.voice!) : null,
    icon: Icons.select_all_rounded,
    subtitle: 'Every note and rest of the chosen voice on this page',
    key: const ValueKey('edit-select-voice'),
  );
  AppMenuAction get clearSelection => AppMenuAction(
    'Clear selection',
    hasSelection ? s.clearSelection : null,
    icon: Icons.deselect_rounded,
    shortcut: const SingleActivator(LogicalKeyboardKey.escape),
    key: const ValueKey('edit-clear-selection'),
  );

  AppMenuAction get copy => AppMenuAction(
    'Copy',
    can && hasSelection ? s.copySelection : null,
    icon: Icons.content_copy_rounded,
    shortcut: const SingleActivator(LogicalKeyboardKey.keyC, control: true),
    key: const ValueKey('edit-copy'),
  );
  AppMenuAction get cut => AppMenuAction(
    'Cut',
    can && hasSelection ? s.cutSelection : null,
    icon: Icons.content_cut_rounded,
    shortcut: const SingleActivator(LogicalKeyboardKey.keyX, control: true),
    key: const ValueKey('edit-cut'),
  );
  AppMenuAction get paste => AppMenuAction(
    'Paste',
    can && ed.canPaste ? s.pasteCommand : null,
    icon: Icons.content_paste_rounded,
    shortcut: const SingleActivator(LogicalKeyboardKey.keyV, control: true),
    key: const ValueKey('edit-paste'),
  );
  AppMenuChoice get pasteMode => AppMenuChoice(
    'Paste mode',
    icon: Icons.content_paste_go_rounded,
    enabled: can,
    inline: true,
    [
      for (final m in PasteMode.values)
        AppMenuOption(m.label, ed.pasteMode == m, () => ed.setPasteMode(m)),
    ],
  );

  AppMenuChoice get duration => AppMenuChoice(
    'Duration',
    icon: Icons.timelapse_rounded,
    enabled: can,
    inline: true,
    [
      for (final t in kDurationTypes)
        AppMenuOption(_cap(durationTypeLabel(t)), ed.durationType == t, () {
          ed.setDuration(t);
          if (hasSelection) s.setSelectedDuration(type: t);
        }),
    ],
  );
  AppMenuChoice get dots => AppMenuChoice(
    'Augmentation dots',
    icon: Icons.more_horiz_rounded,
    enabled: can,
    inline: true,
    [
      for (var d = 0; d <= 3; d++)
        AppMenuOption(
          d == 0
              ? 'No dot'
              : d == 1
              ? '1 dot'
              : '$d dots',
          ed.dots == d,
          () {
            ed.setDots(d);
            if (hasSelection) s.setSelectedDuration(dots: d);
          },
        ),
    ],
  );
  AppMenuChoice get accidental => AppMenuChoice(
    'Accidental',
    icon: Icons.tag_rounded,
    enabled: can,
    inline: true,
    [
      for (final a in AccidentalChoice.values)
        AppMenuOption(a.label, ed.accidental == a, () {
          ed.setAccidental(a);
          if (notes) s.setSelectedAccidental(a);
        }),
    ],
  );
  AppMenuAction get keepAccidentals => AppMenuAction(
    'Keep accidentals when moving notes',
    () => ed.setKeepAccidentalOnMove(!ed.keepAccidentalOnMove),
    checked: ed.keepAccidentalOnMove,
    closesMenu: false,
    key: const ValueKey('edit-keep-accidentals'),
  );

  List<AppMenuNode> staffLines(BuildContext context) => [
    for (final c in staffLineCommands(s))
      if (c == null)
        const AppMenuDivider()
      else
        AppMenuAction(
          c.$2,
          can && c.$3 ? () => runStaffLineCommand(context, s, c.$1) : null,
          icon: switch (c.$1) {
            'insert' => Icons.playlist_add_rounded,
            'above' => Icons.vertical_align_top_rounded,
            'below' => Icons.vertical_align_bottom_rounded,
            'start' => Icons.first_page_rounded,
            'end' => Icons.last_page_rounded,
            'add-measure' => Icons.add_box_outlined,
            'remove-measure' => Icons.indeterminate_check_box_outlined,
            'measures' => Icons.view_week_outlined,
            'context' => Icons.music_note_outlined,
            _ => Icons.delete_outline_rounded,
          },
          destructive: c.$1 == 'delete',
          key: ValueKey('edit-staff-line-${c.$1}'),
        ),
  ];
  AppMenuAction get fullMeasureRests => AppMenuAction(
    'Insert full-measure rests (known time signature)',
    () => ed.setFullMeasureRest(!ed.fullMeasureRest),
    checked: ed.fullMeasureRest,
    closesMenu: false,
    key: const ValueKey('edit-full-measure-rests'),
  );
  AppMenuAction pageSettings(BuildContext context) => AppMenuAction(
    'Page settings…',
    s.preview.result == null ? null : () => showScoreLayoutPanel(context, s),
    icon: Icons.view_column_outlined,
    subtitle: 'Measures per system and line breaks',
    key: const ValueKey('edit-page-settings'),
  );

  AppMenuChoice get voice => AppMenuChoice(
    'Voice of new notes',
    icon: Icons.record_voice_over_outlined,
    enabled: can,
    [
      for (final v in <int?>[
        null,
        for (var k = 1; k <= kEditorVoiceCount; k++) k,
      ])
        AppMenuOption(voiceFilterLabel(v), ed.voice == v, () => ed.setVoice(v)),
    ],
  );
  AppMenuGroup get moveToVoice =>
      AppMenuGroup('Move to voice', icon: Icons.swap_vert_rounded, [
        for (var k = 1; k <= kEditorVoiceCount; k++)
          AppMenuAction(
            'Voice $k',
            can && hasSelection ? () => s.moveSelectedToVoice(k) : null,
          ),
        const AppMenuDivider(),
        AppMenuAction(
          'Automatic voice',
          can && hasSelection ? () => s.moveSelectedToVoice(null) : null,
        ),
      ]);
  AppMenuAction get voiceColors => AppMenuAction(
    'Show voice colours',
    s.preview.result == null
        ? null
        : () => s.setShowVoiceColors(!s.preview.config.colorVoices),
    checked: s.preview.config.colorVoices,
    closesMenu: false,
    key: const ValueKey('edit-voice-colors'),
  );
  AppMenuAction get editColors => AppMenuAction(
    'Show editing colours',
    () {
      ed.setShowEditColors(!ed.showEditColors);
      s.preview.setConfig(
        s.preview.config.copyWith(colorProvisional: ed.showEditColors),
      );
    },
    checked: ed.showEditColors,
    subtitle: 'Off: a clean black-and-white score',
    closesMenu: false,
    key: const ValueKey('edit-colors'),
  );
  AppMenuAction get verify => AppMenuAction(
    'Verify selection',
    can && hasSelection ? s.verifySelectedEvents : null,
    icon: Icons.verified_outlined,
    key: const ValueKey('edit-verify'),
  );
  AppMenuAction get restore => AppMenuAction(
    'Restore automatic recognition',
    can && hasSelection ? s.restoreSelectedEvents : null,
    icon: Icons.settings_backup_restore_rounded,
    key: const ValueKey('edit-restore'),
  );
  AppMenuAction reset(BuildContext context) => AppMenuAction(
    'Reset musical edits of this page…',
    can ? () => confirmResetMusicEdits(context, s) : null,
    icon: Icons.restart_alt_rounded,
    destructive: true,
    key: const ValueKey('edit-reset'),
  );
  AppMenuAction properties(BuildContext context) => AppMenuAction(
    'Properties',
    can && hasSelection ? () => showMusicPropertiesSheet(context) : null,
    icon: Icons.tune_rounded,
    subtitle: 'Pitch, duration, voice and provenance of the selection',
    key: const ValueKey('edit-properties'),
  );

  AppMenuAction get undo => AppMenuAction(
    'Undo',
    (can && s.canUndoScore) || s.pageUndoNext ? s.undoMusicEdit : null,
    icon: Icons.undo_rounded,
    shortcut: const SingleActivator(LogicalKeyboardKey.keyZ, control: true),
    closesMenu: false,
    key: const ValueKey('edit-undo'),
  );
  AppMenuAction get redo => AppMenuAction(
    'Redo',
    (can && s.canRedoScore) || s.pageRedoNext ? s.redoMusicEdit : null,
    icon: Icons.redo_rounded,
    shortcut: const SingleActivator(
      LogicalKeyboardKey.keyZ,
      control: true,
      shift: true,
    ),
    closesMenu: false,
    key: const ValueKey('edit-redo'),
  );

  // --- Groups ---------------------------------------------------------------

  ToolGroup selection() => ToolGroup(
    id: 'selection',
    label: 'Selection',
    icon: Icons.near_me_rounded,
    accent: ToolAccents.selection,
    primary: ed.tool == ScoreTool.pan ? panTool : selectTool,
    selected: ed.tool == ScoreTool.select || ed.tool == ScoreTool.pan,
    children: [
      selectTool,
      panTool,
      const AppMenuDivider(),
      selectChord,
      selectVoice,
      clearSelection,
    ],
  );

  ToolGroup notesGroup() => ToolGroup(
    id: 'notes',
    label: 'Notes',
    icon: Icons.music_note_rounded,
    accent: ToolAccents.edit,
    // The insert tool in use (note by default).
    primary: switch (ed.tool) {
      ScoreTool.insertRest => insertRestTool,
      ScoreTool.addToChord => addToChordTool,
      _ => insertNoteTool,
    },
    selected: ed.tool.inserts,
    children: [
      insertNoteTool,
      insertRestTool,
      addToChordTool,
      const AppMenuDivider(),
      replace,
      convert,
      createChord,
      separateChord,
      const AppMenuDivider(),
      delete,
    ],
  );

  ToolGroup pitch() => ToolGroup(
    id: 'pitch',
    label: 'Pitch',
    icon: Icons.height_rounded,
    accent: ToolAccents.edit,
    children: [
      pitchUp,
      pitchDown,
      const AppMenuDivider(),
      semitoneUp,
      semitoneDown,
      const AppMenuDivider(),
      octaveUp,
      octaveDown,
    ],
  );

  ToolGroup durationGroup() => ToolGroup(
    id: 'duration',
    label: 'Duration',
    icon: Icons.timelapse_rounded,
    accent: ToolAccents.duration,
    valueLabel:
        _cap(durationTypeLabel(ed.durationType)) +
        (ed.dots == 0 ? '' : ' ${'.' * ed.dots}'),
    children: [duration, const AppMenuDivider(), dots],
  );

  ToolGroup accidentals() => ToolGroup(
    id: 'accidentals',
    label: 'Accidentals',
    icon: Icons.tag_rounded,
    accent: ToolAccents.edit,
    valueLabel: ed.accidental.label,
    children: [accidental, const AppMenuDivider(), keepAccidentals],
  );

  ToolGroup measures(BuildContext context) => ToolGroup(
    id: 'measures',
    label: 'Measures',
    icon: Icons.view_week_outlined,
    accent: ToolAccents.measures,
    children: [
      ...staffLines(context),
      const AppMenuDivider(),
      fullMeasureRests,
      pageSettings(context),
    ],
  );

  ToolGroup clipboard() => ToolGroup(
    id: 'clipboard',
    label: 'Clipboard',
    icon: Icons.content_paste_rounded,
    accent: ToolAccents.edit,
    children: [copy, cut, paste, const AppMenuDivider(), pasteMode],
  );

  ToolGroup more(BuildContext context) => ToolGroup(
    id: 'more',
    label: 'More tools',
    icon: Icons.more_horiz_rounded,
    accent: ToolAccents.edit,
    children: [
      properties(context),
      const AppMenuDivider(),
      voice,
      moveToVoice,
      voiceColors,
      editColors,
      const AppMenuDivider(),
      verify,
      restore,
      reset(context),
    ],
  );

  /// Every editing group (desktop toolbar order).
  List<ToolGroup> groups(BuildContext context) => [
    selection(),
    notesGroup(),
    pitch(),
    durationGroup(),
    accidentals(),
    measures(context),
    clipboard(),
    more(context),
  ];
}

Future<void> confirmResetMusicEdits(BuildContext context, AppState s) async {
  final ok = await showDialog<bool>(
    context: context,
    builder: (c) => AlertDialog(
      title: const Text('Reset musical edits'),
      content: const Text(
        'Remove every inserted note and rest of this page and every pitch, '
        'duration and accidental edit? Other corrections are kept. This can be undone.',
      ),
      actions: [
        TextButton(
          onPressed: () => Navigator.pop(c, false),
          child: const Text('Cancel'),
        ),
        FilledButton(
          onPressed: () => Navigator.pop(c, true),
          child: const Text('Reset'),
        ),
      ],
    ),
  );
  if (ok ?? false) s.resetMusicEdits();
}

// =============================================================================
// Annotate mode
// =============================================================================

/// Ink presets: the design system's inks and orange.
const kInkPresets = <(String, Color)>[
  ...NavaColors.inkPresets,
  ('Orange', Color(0xFFEA580C)),
];

/// The annotation state the groups need.
class AnnotateContext {
  AnnotateContext(this.c, {this.unresolved = const []});
  final AnnotationController c;
  final List<ScoreAnnotation> unresolved;

  ScoreAnnotation? get selected => c.selected;
  bool get textSelected => c.selected?.kind == AnnotationKind.text;

  void _apply(ScoreAnnotation Function(ScoreAnnotation a) f) {
    final a = c.selected;
    if (a != null) c.update(f(a));
  }

  void setColor(Color color) {
    c.setColor(color);
    _apply((a) => a.copyWith(color: color));
  }

  AppMenuAction tool(
    AnnotationTool t,
    String label,
    IconData icon, {
    String? subtitle,
  }) => AppMenuAction(
    label,
    () => c.setTool(t),
    icon: icon,
    checked: c.tool == t,
    subtitle: subtitle,
    key: ValueKey('annotate-${t.name}'),
  );

  AppMenuAction get pen => tool(AnnotationTool.pen, 'Pen', Icons.edit_rounded);
  AppMenuAction get pencil =>
      tool(AnnotationTool.pencil, 'Pencil', Icons.create_outlined);
  AppMenuAction get highlighter => tool(
    AnnotationTool.highlighter,
    'Highlighter',
    Icons.border_color_rounded,
  );
  AppMenuAction get text =>
      tool(AnnotationTool.text, 'Text comment', Icons.text_fields_rounded);
  AppMenuAction get eraser =>
      tool(AnnotationTool.eraser, 'Eraser', Icons.auto_fix_normal_rounded);
  AppMenuAction get select => tool(
    AnnotationTool.select,
    'Select or move',
    Icons.near_me_rounded,
    subtitle: 'Select an annotation to move it or change it',
  );

  AppMenuAction get partialEraser => AppMenuAction(
    'Partial stroke eraser',
    () => c.setPartialEraser(!c.partialEraser),
    checked: c.partialEraser,
    subtitle: 'Off: erases whole strokes',
    closesMenu: false,
    key: const ValueKey('annotate-partial-eraser'),
  );
  AppMenuAction get deleteSelected => AppMenuAction(
    'Delete selected annotation',
    c.selectedId == null ? null : c.deleteSelected,
    icon: Icons.delete_outline_rounded,
    destructive: true,
    key: const ValueKey('annotate-delete'),
  );
  AppMenuAction get fingerNavigates => AppMenuAction(
    'Finger pans, stylus draws',
    () => c.setFingerNavigates(!c.fingerNavigates),
    checked: c.fingerNavigates,
    subtitle: 'With a stylus: your finger scrolls and zooms',
    closesMenu: false,
    key: const ValueKey('annotate-finger'),
  );
  AppMenuAction get visibility => AppMenuAction(
    'Show annotations',
    () => c.setVisible(!c.visible),
    checked: c.visible,
    closesMenu: false,
    key: const ValueKey('annotate-visible'),
  );

  AppMenuChoice get colors =>
      AppMenuChoice('Colour', icon: Icons.palette_outlined, inline: true, [
        for (final (name, color) in kInkPresets)
          AppMenuOption(
            name,
            c.color.toARGB32() == color.toARGB32(),
            () => setColor(color),
            color: color,
          ),
      ]);
  AppMenuAction customColor(BuildContext context) => AppMenuAction(
    'Custom colour…',
    () => pickCustomInk(context, this),
    icon: Icons.colorize_rounded,
    key: const ValueKey('annotate-custom-color'),
  );
  AppMenuSlider get thickness => AppMenuSlider(
    'Thickness',
    c.thickness,
    min: 0.5,
    max: 30,
    icon: Icons.line_weight_rounded,
    onChanged: c.setThickness,
    onChangeEnd: (v) => _apply((a) => a.copyWith(thickness: v)),
    format: (v) => v.toStringAsFixed(1),
    key: const ValueKey('annotate-thickness'),
  );
  AppMenuSlider get opacity => AppMenuSlider(
    'Opacity',
    c.opacity,
    min: 0.05,
    max: 1,
    icon: Icons.opacity_rounded,
    onChanged: c.setOpacity,
    onChangeEnd: (v) => _apply((a) => a.copyWith(opacity: v)),
    format: (v) => '${(v * 100).round()}%',
    key: const ValueKey('annotate-opacity'),
  );

  /// Font and frame of the selected text comment.
  List<AppMenuNode> get textStyle => !textSelected
      ? const []
      : [
          AppMenuAction(
            'Larger text',
            () => _apply((a) => a.copyWith(fontSize: a.fontSize + 2)),
            icon: Icons.text_increase_rounded,
            closesMenu: false,
          ),
          AppMenuAction(
            'Smaller text',
            () => _apply(
              (a) => a.copyWith(fontSize: math.max(6, a.fontSize - 2)),
            ),
            icon: Icons.text_decrease_rounded,
            closesMenu: false,
          ),
          AppMenuChoice('Alignment', inline: true, [
            for (final (al, name, icon) in const [
              (TextAlign.left, 'Align left', Icons.format_align_left_rounded),
              (
                TextAlign.center,
                'Align center',
                Icons.format_align_center_rounded,
              ),
              (
                TextAlign.right,
                'Align right',
                Icons.format_align_right_rounded,
              ),
            ])
              AppMenuOption(
                name,
                c.selected?.align == al,
                () => _apply((a) => a.copyWith(align: al)),
                icon: icon,
              ),
          ]),
          AppMenuAction(
            'Border',
            () => _apply((a) => a.copyWith(border: !a.border)),
            checked: c.selected?.border ?? false,
            closesMenu: false,
          ),
          AppMenuAction(
            'Background',
            () => _apply(
              (a) => a.copyWith(
                background: a.background == null || a.background!.a == 0
                    ? Colors.white70
                    : Colors.transparent,
              ),
            ),
            checked:
                c.selected?.background != null &&
                c.selected!.background!.a != 0,
            closesMenu: false,
          ),
        ];

  AppMenuChoice get anchor =>
      AppMenuChoice('Anchor', icon: Icons.anchor_rounded, [
        for (final v in AnchorKind.values)
          AppMenuOption('${_cap(v.name)} anchor', c.anchor == v, () {
            c.setAnchor(v);
            if (c.selected != null) c.startReassign();
          }),
      ]);

  AppMenuGroup layers(
    BuildContext context,
  ) => AppMenuGroup('Layers', icon: Icons.layers_outlined, [
    AppMenuChoice('Active layer', inline: true, [
      for (final l in c.layers)
        AppMenuOption(
          '${l.name}${l.visible ? '' : ' (hidden)'}${l.locked ? ' (locked)' : ''}',
          l.id == c.activeLayer,
          () => c.setActiveLayer(l.id),
        ),
    ]),
    const AppMenuDivider(),
    AppMenuAction(
      'New layer…',
      () => annotationLayerCommand(context, c, 'new'),
      icon: Icons.add_rounded,
    ),
    AppMenuAction(
      'Rename active layer…',
      () => annotationLayerCommand(context, c, 'rename'),
      icon: Icons.drive_file_rename_outline_rounded,
    ),
    AppMenuAction(
      'Show or hide active layer',
      () => annotationLayerCommand(context, c, 'toggle'),
      icon: Icons.visibility_outlined,
    ),
    AppMenuAction(
      'Lock or unlock active layer',
      () => annotationLayerCommand(context, c, 'lock'),
      icon: Icons.lock_outline_rounded,
    ),
    AppMenuAction(
      'Delete active layer…',
      () => annotationLayerCommand(context, c, 'delete'),
      icon: Icons.delete_outline_rounded,
      destructive: true,
    ),
  ]);

  List<AppMenuNode> get selectedAnnotation => selected == null
      ? const []
      : [
          AppMenuAction(
            'Reassign anchor (then tap the target)',
            c.startReassign,
            icon: Icons.anchor_rounded,
            key: const ValueKey('annotate-reassign'),
          ),
          AppMenuGroup('Move to layer', icon: Icons.drive_file_move_outline, [
            for (final l in c.layers)
              AppMenuAction(
                l.name,
                () => _apply((a) => a.copyWith(layerId: l.id)),
              ),
          ]),
        ];

  List<AppMenuNode> get unresolvedAnchors => unresolved.isEmpty
      ? const []
      : [
          AppMenuGroup(
            '${unresolved.length} unresolved anchor${unresolved.length == 1 ? '' : 's'}',
            icon: Icons.link_off_rounded,
            [
              for (final a in unresolved)
                AppMenuAction('Reassign ${a.kind.name} annotation', () {
                  c.select(a.id);
                  c.startReassign();
                }),
            ],
          ),
        ];

  AppMenuAction get undo => AppMenuAction(
    'Undo annotation',
    c.canUndo ? c.undo : null,
    icon: Icons.undo_rounded,
    closesMenu: false,
    key: const ValueKey('annotate-undo'),
  );
  AppMenuAction get redo => AppMenuAction(
    'Redo annotation',
    c.canRedo ? c.redo : null,
    icon: Icons.redo_rounded,
    closesMenu: false,
    key: const ValueKey('annotate-redo'),
  );

  /// Thickness, opacity and colour (the Style group, and the settings of
  /// the drawing tools).
  List<AppMenuNode> style(BuildContext context) => [
    colors,
    customColor(context),
    const AppMenuDivider(),
    thickness,
    opacity,
  ];

  // --- Groups ---------------------------------------------------------------

  ToolGroup draw(BuildContext context) => ToolGroup(
    id: 'draw',
    label: 'Draw',
    icon: Icons.edit_rounded,
    accent: ToolAccents.annotate,
    primary: c.tool == AnnotationTool.pencil ? pencil : pen,
    selected: c.tool == AnnotationTool.pen || c.tool == AnnotationTool.pencil,
    children: [pen, pencil, const AppMenuDivider(), fingerNavigates],
  );

  ToolGroup highlight(BuildContext context) => ToolGroup(
    id: 'highlight',
    label: 'Highlight',
    icon: Icons.border_color_rounded,
    accent: ToolAccents.annotate,
    primary: highlighter,
    selected: c.tool == AnnotationTool.highlighter,
    children: [highlighter, const AppMenuDivider(), colors, opacity],
  );

  ToolGroup textGroup(BuildContext context) => ToolGroup(
    id: 'text',
    label: 'Text',
    icon: Icons.text_fields_rounded,
    accent: ToolAccents.annotate,
    primary: text,
    selected: c.tool == AnnotationTool.text,
    children: [
      text,
      if (textStyle.isNotEmpty) ...[const AppMenuDivider(), ...textStyle],
    ],
  );

  ToolGroup erase(BuildContext context) => ToolGroup(
    id: 'erase',
    label: 'Erase',
    icon: Icons.auto_fix_normal_rounded,
    accent: ModeAccent.danger,
    primary: eraser,
    selected: c.tool == AnnotationTool.eraser,
    children: [eraser, partialEraser, const AppMenuDivider(), deleteSelected],
  );

  ToolGroup styleGroup(BuildContext context) => ToolGroup(
    id: 'style',
    label: 'Style',
    icon: Icons.palette_outlined,
    accent: ToolAccents.annotate,
    swatch: c.color,
    children: style(context),
  );

  ToolGroup more(BuildContext context) => ToolGroup(
    id: 'more',
    label: 'More tools',
    icon: Icons.more_horiz_rounded,
    accent: ToolAccents.annotate,
    selected: c.tool == AnnotationTool.select,
    children: [
      select,
      ...selectedAnnotation,
      const AppMenuDivider(),
      anchor,
      layers(context),
      ...unresolvedAnchors,
      const AppMenuDivider(),
      visibility,
      fingerNavigates,
    ],
  );

  List<ToolGroup> groups(BuildContext context) => [
    draw(context),
    highlight(context),
    textGroup(context),
    erase(context),
    styleGroup(context),
    more(context),
  ];

  /// The settings that matter for the active tool (tablet and phone
  /// panels): drawing style for pens, opacity and colour for the
  /// highlighter, text options, eraser options, the selection's options.
  List<AppMenuNode> settingsFor(BuildContext context, AnnotationTool t) =>
      switch (t) {
        AnnotationTool.pen || AnnotationTool.pencil => [
          AppMenuChoice('Pen type', inline: true, [
            AppMenuOption(
              'Pen',
              c.tool == AnnotationTool.pen,
              () => c.setTool(AnnotationTool.pen),
              icon: Icons.edit_rounded,
            ),
            AppMenuOption(
              'Pencil',
              c.tool == AnnotationTool.pencil,
              () => c.setTool(AnnotationTool.pencil),
              icon: Icons.create_outlined,
            ),
          ]),
          ...style(context),
        ],
        AnnotationTool.highlighter => style(context),
        AnnotationTool.text => [
          colors,
          customColor(context),
          if (textStyle.isNotEmpty) ...[const AppMenuDivider(), ...textStyle],
        ],
        AnnotationTool.eraser => [partialEraser, deleteSelected],
        AnnotationTool.select => [
          ...selectedAnnotation,
          if (selected != null) ...[
            deleteSelected,
            const AppMenuDivider(),
            ...style(context),
          ],
          anchor,
        ],
      };
}

// --- Dialogs (moved unchanged from the former annotation toolbar) -----------

Future<String?> askAnnotationText(
  BuildContext context,
  String title,
  String value,
) async {
  final input = TextEditingController(text: value);
  final result = await showDialog<String>(
    context: context,
    builder: (d) => AlertDialog(
      title: Text(title),
      content: TextField(
        controller: input,
        autofocus: true,
        maxLines: title == 'Edit comment' ? 6 : 1,
      ),
      actions: [
        TextButton(
          onPressed: () => Navigator.pop(d),
          child: const Text('Cancel'),
        ),
        FilledButton(
          onPressed: () => Navigator.pop(d, input.text),
          child: const Text('Save'),
        ),
      ],
    ),
  );
  input.dispose();
  return result;
}

Future<void> pickCustomInk(BuildContext context, AnnotateContext a) async {
  final raw = await askAnnotationText(
    context,
    'Custom color (RGB hex)',
    '#${a.c.color.toARGB32().toRadixString(16).padLeft(8, '0').substring(2)}',
  );
  if (raw == null) return;
  final hex = raw.trim().replaceFirst('#', '');
  if (!RegExp(r'^[0-9a-fA-F]{6}([0-9a-fA-F]{2})?$').hasMatch(hex)) {
    if (context.mounted) {
      ScaffoldMessenger.of(context).showSnackBar(
        const SnackBar(content: Text('Enter 6 or 8 hexadecimal digits.')),
      );
    }
    return;
  }
  a.setColor(
    Color(
      hex.length == 6
          ? 0xFF000000 | int.parse(hex, radix: 16)
          : int.parse(hex, radix: 16),
    ),
  );
}

Future<void> annotationLayerCommand(
  BuildContext context,
  AnnotationController c,
  String value,
) async {
  switch (value) {
    case 'new':
      final name = await askAnnotationText(context, 'New layer', '');
      if (name != null) c.addLayer(name);
    case 'rename':
      final layer = c.layerOf(c.activeLayer);
      if (layer != null) {
        final name = await askAnnotationText(
          context,
          'Rename layer',
          layer.name,
        );
        if (name != null && name.trim().isNotEmpty) {
          c.updateLayer(layer.copyWith(name: name.trim()));
        }
      }
    case 'delete':
      final ok = await showDialog<bool>(
        context: context,
        builder: (d) => AlertDialog(
          title: const Text('Delete annotation layer?'),
          content: const Text('All annotations in this layer will be deleted.'),
          actions: [
            TextButton(
              onPressed: () => Navigator.pop(d, false),
              child: const Text('Cancel'),
            ),
            FilledButton(
              onPressed: () => Navigator.pop(d, true),
              child: const Text('Delete'),
            ),
          ],
        ),
      );
      if (ok == true) c.deleteLayer(c.activeLayer);
    case 'toggle':
      final l = c.layerOf(c.activeLayer);
      if (l != null) c.updateLayer(l.copyWith(visible: !l.visible));
    case 'lock':
      final l = c.layerOf(c.activeLayer);
      if (l != null) c.updateLayer(l.copyWith(locked: !l.locked));
  }
}
