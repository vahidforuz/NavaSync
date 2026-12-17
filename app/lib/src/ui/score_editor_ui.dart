// Step 16.6: editing controls of the digital score — toolbar, musical
// property inspector and context menu. Every action is an engine request
// (AppState.musicEdit...); the score is regenerated afterwards.

import 'package:flutter/material.dart';

import '../state/app_state.dart';
import '../models/score_layout.dart';
import 'staff_line_ui.dart';

/// Edits score presentation without changing musical events.
Future<void> showScoreLayoutPanel(BuildContext context, AppState state) async {
  var draft = state.scoreLayout;
  final count = TextEditingController(text: '${draft.measuresPerSystem}');
  final measures = <String>{
    for (final measure in state.preview.result?.export?.measures ?? const [])
      if (measure.pageIndex != null && measure.measureId != null)
        measureLayoutKey(measure.pageIndex!, measure.measureId!),
  }.toList();
  var selected = measures.contains(state.scoreEditor.layoutMeasure)
      ? state.scoreEditor.layoutMeasure
      : (measures.isEmpty ? null : measures.first);
  await showDialog<void>(
    context: context,
    builder: (dialogContext) => StatefulBuilder(
      builder: (dialogContext, setLocal) => AlertDialog(
        title: const Text('Score Layout'),
        content: SizedBox(
          width: 420,
          child: SingleChildScrollView(
            child: Column(
              mainAxisSize: MainAxisSize.min,
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                const Text(
                  'Layout changes presentation only. Musical notes remain unchanged.',
                ),
                const SizedBox(height: 12),
                TextField(
                  key: const ValueKey('layout-mps'),
                  controller: count,
                  keyboardType: TextInputType.number,
                  decoration: const InputDecoration(
                    labelText: 'Measures per system',
                    helperText: '0 = automatic; 1 to 64 = fixed count',
                  ),
                ),
                const SizedBox(height: 12),
                if (measures.isNotEmpty)
                  DropdownButtonFormField<String>(
                    key: const ValueKey('layout-measure'),
                    initialValue: selected,
                    decoration: const InputDecoration(
                      labelText: 'Measure for manual break',
                    ),
                    items: [
                      for (final key in measures)
                        DropdownMenuItem(value: key, child: Text(key)),
                    ],
                    onChanged: (value) => setLocal(() => selected = value),
                  ),
                if (selected != null) ...[
                  const SizedBox(height: 8),
                  Wrap(
                    spacing: 8,
                    children: [
                      OutlinedButton(
                        onPressed: () =>
                            setLocal(() => draft = draft.withBreak(selected!)),
                        child: const Text('Start new system here'),
                      ),
                      OutlinedButton(
                        onPressed: () => setLocal(
                          () => draft = draft.withoutBreak(selected!),
                        ),
                        child: const Text('Remove break'),
                      ),
                      OutlinedButton(
                        onPressed: () => setLocal(
                          () => draft = draft.moveToNextSystem(
                            selected!,
                            state.renderedSystemKeys,
                          ),
                        ),
                        child: const Text('Move measure to next system'),
                      ),
                      OutlinedButton(
                        onPressed: () => setLocal(
                          () => draft = draft.moveToPreviousSystem(
                            selected!,
                            state.renderedSystemKeys,
                          ),
                        ),
                        child: const Text('Move measure to previous system'),
                      ),
                    ],
                  ),
                ],
                const SizedBox(height: 8),
                Text(
                  'Manual breaks: ${draft.breaks.isEmpty ? 'none' : draft.breaks.join(', ')}',
                ),
              ],
            ),
          ),
        ),
        actions: [
          TextButton(
            onPressed: () => Navigator.pop(dialogContext),
            child: const Text('Cancel'),
          ),
          FilledButton(
            key: const ValueKey('layout-apply'),
            onPressed: () {
              final parsed = int.tryParse(count.text.trim());
              if (parsed == null ||
                  parsed < 0 ||
                  parsed > kMaxMeasuresPerSystem) {
                ScaffoldMessenger.of(context).showSnackBar(
                  const SnackBar(
                    content: Text(
                      'Enter 0 for automatic layout or a whole number from 1 to 64.',
                    ),
                  ),
                );
                return;
              }
              final next = draft.copyWith(measuresPerSystem: parsed);
              if (state.setScoreLayout(next, 'Score layout changed'))
                Navigator.pop(dialogContext);
            },
            child: const Text('Apply'),
          ),
        ],
      ),
    ),
  );
  count.dispose();
}

/// Editing toolbar (second row of the digital score pane).
class ScoreEditToolbar extends StatelessWidget {
  const ScoreEditToolbar({
    super.key,
    required this.state,
    required this.onSave,
  });
  final AppState state;
  final VoidCallback? onSave;

  @override
  Widget build(BuildContext context) {
    final s = state;
    final ed = s.scoreEditor;
    final theme = Theme.of(context);
    final can = s.canEditMusic;
    final sel = can ? s.selectedMusicEvents : const <EditableEvent>[];
    final notes = sel.where((e) => e.isNote).isNotEmpty;
    Widget btn(IconData icon, String tip, VoidCallback? f, {String? key}) =>
        IconButton(
          key: key == null ? null : ValueKey(key),
          icon: Icon(icon, size: 18),
          tooltip: tip,
          onPressed: f,
          visualDensity: VisualDensity.compact,
        );
    Widget sep() =>
        const SizedBox(height: 22, child: VerticalDivider(width: 10));
    return Container(
      height: 40,
      color: theme.colorScheme.surfaceContainerLow,
      padding: const EdgeInsets.symmetric(horizontal: 6),
      child: SingleChildScrollView(
        scrollDirection: Axis.horizontal,
        child: Row(
          children: [
            SegmentedButton<ScoreTool>(
              key: const ValueKey('edit-tool'),
              showSelectedIcon: false,
              style: const ButtonStyle(visualDensity: VisualDensity.compact),
              segments: const [
                ButtonSegment(
                  value: ScoreTool.select,
                  icon: Icon(Icons.near_me, size: 16),
                  tooltip:
                      'Select (drag notes vertically to change their pitch)',
                ),
                ButtonSegment(
                  value: ScoreTool.pan,
                  icon: Icon(Icons.pan_tool, size: 16),
                  tooltip: 'Pan',
                ),
                ButtonSegment(
                  value: ScoreTool.insertNote,
                  icon: Icon(Icons.music_note, size: 16),
                  tooltip: 'Insert note',
                ),
                ButtonSegment(
                  value: ScoreTool.insertRest,
                  icon: Icon(Icons.pause, size: 16),
                  tooltip: 'Insert rest',
                ),
                ButtonSegment(
                  value: ScoreTool.addToChord,
                  icon: Icon(Icons.queue_music, size: 16),
                  tooltip: 'Add Note to Chord (select a note, then click the pitch to add)',
                ),
              ],
              selected: {ed.tool},
              onSelectionChanged: can ? (v) => ed.setTool(v.first) : null,
            ),
            sep(),
            btn(
              Icons.find_replace,
              'Replace the selected event with the chosen duration (note or rest: convert)',
              can && sel.length == 1
                  ? () => s.replaceSelectedEvent(rest: sel.single.isRest)
                  : null,
              key: 'edit-replace',
            ),
            btn(
              Icons.swap_horiz,
              'Convert to rest / note',
              can && sel.length == 1 ? s.convertSelectedEvent : null,
              key: 'edit-convert',
            ),
            btn(
              Icons.delete_outline,
              'Delete (Delete)',
              can && sel.isNotEmpty ? s.deleteSelectedEvents : null,
              key: 'edit-delete',
            ),
            sep(),
            btn(
              Icons.copy_outlined,
              'Copy selected notes or rests (Ctrl+C)',
              can && sel.isNotEmpty ? s.copySelection : null,
              key: 'edit-copy',
            ),
            btn(
              Icons.content_cut,
              'Cut selected notes or rests (Ctrl+X)',
              can && sel.isNotEmpty ? s.cutSelection : null,
              key: 'edit-cut',
            ),
            btn(
              Icons.content_paste,
              'Paste (Ctrl+V)',
              can && ed.canPaste ? s.pasteCommand : null,
              key: 'edit-paste',
            ),
            DropdownButton<PasteMode>(
              key: const ValueKey('edit-paste-mode'),
              value: ed.pasteMode,
              isDense: true,
              items: [
                for (final mode in PasteMode.values)
                  DropdownMenuItem(value: mode, child: Text(mode.label)),
              ],
              onChanged: can
                  ? (mode) {
                      if (mode != null) ed.setPasteMode(mode);
                    }
                  : null,
            ),
            sep(),
            btn(
              Icons.keyboard_arrow_up,
              'Pitch up one step (Up)',
              notes ? () => s.moveSelectedDiatonic(1) : null,
              key: 'edit-step-up',
            ),
            btn(
              Icons.keyboard_arrow_down,
              'Pitch down one step (Down)',
              notes ? () => s.moveSelectedDiatonic(-1) : null,
              key: 'edit-step-down',
            ),
            btn(
              Icons.arrow_upward,
              'Semitone up',
              notes ? () => s.moveSelectedSemitones(1) : null,
              key: 'edit-semi-up',
            ),
            btn(
              Icons.arrow_downward,
              'Semitone down',
              notes ? () => s.moveSelectedSemitones(-1) : null,
              key: 'edit-semi-down',
            ),
            btn(
              Icons.keyboard_double_arrow_up,
              'Octave up (Ctrl+Up)',
              notes ? () => s.moveSelectedOctaves(1) : null,
              key: 'edit-octave-up',
            ),
            btn(
              Icons.keyboard_double_arrow_down,
              'Octave down (Ctrl+Down)',
              notes ? () => s.moveSelectedOctaves(-1) : null,
              key: 'edit-octave-down',
            ),
            sep(),
            Tooltip(
              message: 'Duration of inserted events; applies to the selection when changed',
              child: DropdownButton<String>(
                key: const ValueKey('edit-duration'),
                value: ed.durationType,
                isDense: true,
                underline: const SizedBox.shrink(),
                items: [
                  for (final t in kDurationTypes)
                    DropdownMenuItem(
                      value: t,
                      child: Text(durationTypeLabel(t)),
                    ),
                ],
                onChanged: can
                    ? (v) {
                        if (v == null) return;
                        ed.setDuration(v);
                        if (sel.isNotEmpty) s.setSelectedDuration(type: v);
                      }
                    : null,
              ),
            ),
            const SizedBox(width: 6),
            Tooltip(
              message: 'Accidental of inserted notes; applies to the selected notes when changed',
              child: DropdownButton<AccidentalChoice>(
                key: const ValueKey('edit-accidental'),
                value: ed.accidental,
                isDense: true,
                underline: const SizedBox.shrink(),
                items: [
                  for (final a in AccidentalChoice.values)
                    DropdownMenuItem(value: a, child: Text(a.label)),
                ],
                onChanged: can
                    ? (v) {
                        if (v == null) return;
                        ed.setAccidental(v);
                        if (notes) s.setSelectedAccidental(v);
                      }
                    : null,
              ),
            ),
            btn(
              Icons.more_horiz,
              'Augmentation dots: ${ed.dots} (click to cycle 0–3)',
              can
                  ? () {
                      final d = (ed.dots + 1) % 4;
                      ed.setDots(d);
                      if (sel.isNotEmpty) s.setSelectedDuration(dots: d);
                    }
                  : null,
              key: 'edit-dots',
            ),
            Text('${ed.dots}', style: theme.textTheme.labelSmall),
            sep(),
            // Step 17: chords and voices.
            Tooltip(
              message: 'Voice of new notes and rests, and of Select Voice',
              child: DropdownButton<int?>(
                key: const ValueKey('edit-voice'),
                value: ed.voice,
                isDense: true,
                underline: const SizedBox.shrink(),
                items: [
                  for (final v in <int?>[
                    null,
                    for (var k = 1; k <= kEditorVoiceCount; k++) k,
                  ])
                    DropdownMenuItem<int?>(
                      value: v,
                      child: Text(voiceFilterLabel(v)),
                    ),
                ],
                onChanged: can ? ed.setVoice : null,
              ),
            ),
            btn(
              Icons.select_all,
              'Select Voice (the chosen voice on this page)',
              can && ed.voice != null ? () => s.selectVoice(ed.voice!) : null,
              key: 'edit-select-voice',
            ),
            btn(
              Icons.library_music_outlined,
              'Create Chord from the selected notes',
              can && chordProblem(sel) == null
                  ? s.createChordFromSelection
                  : null,
              key: 'edit-create-chord',
            ),
            btn(
              Icons.unfold_more,
              'Select Chord (the whole chord of the selection)',
              can && sel.any((e) => e.isChord)
                  ? s.selectChordOfSelection
                  : null,
              key: 'edit-select-chord',
            ),
            btn(
              Icons.call_split,
              'Separate from Chord',
              can && sel.any((e) => e.isChord)
                  ? () => s.separateSelectedFromChord(voice: ed.voice)
                  : null,
              key: 'edit-separate-chord',
            ),
            PopupMenuButton<int>(
              key: const ValueKey('edit-move-voice'),
              tooltip: 'Move to Voice',
              enabled: can && sel.isNotEmpty,
              icon: const Icon(Icons.swap_vert, size: 18),
              itemBuilder: (_) => [
                for (var k = 1; k <= kEditorVoiceCount; k++)
                  PopupMenuItem(value: k, child: Text('Move to Voice $k')),
                const PopupMenuDivider(),
                const PopupMenuItem(value: 0, child: Text('Automatic Voice')),
              ],
              onSelected: (v) => s.moveSelectedToVoice(v == 0 ? null : v),
            ),
            btn(
              s.preview.config.colorVoices
                  ? Icons.format_color_fill
                  : Icons.format_color_reset,
              s.preview.config.colorVoices
                  ? 'Hide Voice Colors'
                  : 'Show Voice Colors',
              s.preview.result == null
                  ? null
                  : () => s.setShowVoiceColors(!s.preview.config.colorVoices),
              key: 'edit-voice-colors',
            ),
            sep(),
            // Step 16.9: staff lines.
            btn(
              Icons.playlist_add,
              'Insert Staff Line…',
              can && s.staffLinePage(StaffLinePosition.start) != null
                  ? () => showInsertStaffLineDialog(context, s)
                  : null,
              key: 'edit-insert-staff-line',
            ),
            PopupMenuButton<String>(
              key: const ValueKey('edit-staff-line-menu'),
              tooltip: 'Staff line commands (on the selected staff line: click a measure first)',
              enabled: can,
              icon: const Icon(Icons.view_stream_outlined, size: 18),
              itemBuilder: (_) => staffLineMenuItems(s),
              onSelected: (v) => runStaffLineCommand(context, s, v),
            ),
            sep(),
            btn(
              Icons.undo,
              'Undo (Ctrl+Z)',
              can && s.corrections.canUndo ? s.undoMusicEdit : null,
              key: 'edit-undo',
            ),
            btn(
              Icons.redo,
              'Redo (Ctrl+Shift+Z / Ctrl+Y)',
              can && s.corrections.canRedo ? s.redoMusicEdit : null,
              key: 'edit-redo',
            ),
            btn(
              Icons.save_outlined,
              'Save project (Ctrl+S)',
              onSave,
              key: 'edit-save',
            ),
            btn(
              ed.showEditColors ? Icons.palette : Icons.palette_outlined,
              ed.showEditColors
                  ? 'Clean black-and-white score'
                  : 'Show editing colours',
              () {
                ed.setShowEditColors(!ed.showEditColors);
                s.preview.setConfig(
                  s.preview.config.copyWith(
                    colorProvisional: ed.showEditColors,
                  ),
                );
              },
              key: 'edit-colors',
            ),
          ],
        ),
      ),
    );
  }
}

/// Musical properties of the selected notes and rests ("Mixed" when the
/// selection disagrees).
class MusicInspector extends StatelessWidget {
  const MusicInspector({super.key, required this.events});
  final List<EditableEvent> events;

  static String mixed<T>(Iterable<T> values, String Function(T) show) {
    final set = values.map(show).toSet();
    if (set.isEmpty) return '–';
    return set.length == 1 ? set.single : 'Mixed';
  }

  /// Rows shown for [events] (pure; tested).
  static List<(String, String)> rows(List<EditableEvent> events) {
    if (events.isEmpty) return const [];
    final notes = events.where((e) => e.isNote).toList();
    return [
      (
        'Selected',
        events.length == 1 ? events.single.id : '${events.length} events',
      ),
      ('Kind', mixed(events, (e) => e.isNote ? 'Note' : 'Rest')),
      if (notes.isNotEmpty)
        ('Pitch', mixed(notes, (e) => e.name.isEmpty ? 'Unknown' : e.name)),
      if (notes.isNotEmpty)
        (
          'Accidental',
          mixed(
            notes,
            (e) =>
                AccidentalChoice.ofWritten(e.writtenAccidental)?.label ??
                'From context',
          ),
        ),
      ('Duration', mixed(events, (e) => e.durationLabel)),
      (
        'Voice',
        mixed(
          events,
          (e) =>
              e.voice == null ? 'Unknown' : rhythmSummary(e).split(' · ').first,
        ),
      ),
      (
        'Onset',
        mixed(events, (e) => e.onset == null ? 'Unknown' : '${e.onset} beats'),
      ),
      if (notes.isNotEmpty)
        (
          'Chord',
          mixed(
            notes,
            (e) => e.isChord
                ? '${e.chordMembers.length} notes (${e.chordSource})'
                : 'No',
          ),
        ),
      ('Staff', mixed(events, (e) => '${e.staffIndex + 1}')),
      ('Measure', mixed(events, (e) => '${e.measureIndex}')),
      ('Clef', mixed(events, (e) => e.clef ?? 'Unknown')),
      (
        'Key',
        mixed(
          events,
          (e) => e.fifths == null ? 'Unknown' : '${e.fifths} fifths',
        ),
      ),
      ('Time signature', mixed(events, (e) => e.meter ?? 'Unknown')),
      ('Source', mixed(events, (e) => e.provenance.label)),
      ('Verified', mixed(events, (e) => e.verified ? 'Yes' : 'No')),
    ];
  }

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final warnings = {for (final e in events) ...e.warnings}.toList();
    return Container(
      key: const ValueKey('music-inspector'),
      width: 230,
      color: theme.colorScheme.surfaceContainerLowest,
      padding: const EdgeInsets.all(8),
      child: ListView(
        children: [
          Text('Musical properties', style: theme.textTheme.titleSmall),
          const SizedBox(height: 6),
          if (events.isEmpty)
            Text(
              'Select notes or rests in the digital score.',
              style: theme.textTheme.bodySmall,
            ),
          for (final (k, v) in rows(events))
            Padding(
              padding: const EdgeInsets.symmetric(vertical: 2),
              child: Row(
                children: [
                  SizedBox(
                    width: 92,
                    child: Text(k, style: theme.textTheme.labelSmall),
                  ),
                  Expanded(child: Text(v, style: theme.textTheme.bodySmall)),
                ],
              ),
            ),
          if (events.any((e) => e.provenance == EventProvenance.inserted))
            Padding(
              padding: const EdgeInsets.only(top: 6),
              child: Text(
                'Inserted events have no image evidence on the scanned page.',
                style: theme.textTheme.bodySmall?.copyWith(
                  fontStyle: FontStyle.italic,
                ),
              ),
            ),
          for (final w in warnings.take(6))
            Padding(
              padding: const EdgeInsets.only(top: 4),
              child: Text(
                w,
                style: theme.textTheme.bodySmall?.copyWith(
                  color: theme.colorScheme.error,
                ),
              ),
            ),
        ],
      ),
    );
  }
}

/// Context menu of a rendered note or rest.
Future<void> showScoreContextMenu(
  BuildContext context,
  AppState s,
  Offset globalPosition,
) async {
  final sel = s.selectedMusicEvents;
  if (sel.isEmpty) return;
  final one = sel.length == 1 ? sel.single : null;
  final notes = sel.any((e) => e.isNote);
  final overlay = Overlay.of(context).context.findRenderObject() as RenderBox;
  final choice = await showMenu<String>(
    context: context,
    position: RelativeRect.fromRect(
      globalPosition & const Size(1, 1),
      Offset.zero & overlay.size,
    ),
    items: [
      PopupMenuItem(
        value: 'start-metronome',
        enabled: one != null,
        child: const Text('Start Metronome Here'),
      ),
      const PopupMenuDivider(),
      PopupMenuItem(
        value: 'pitch',
        enabled: notes,
        child: const Text('Edit Pitch…'),
      ),
      const PopupMenuItem(value: 'duration', child: Text('Change Duration…')),
      PopupMenuItem(
        value: 'accidental',
        enabled: notes,
        child: const Text('Change Accidental…'),
      ),
      PopupMenuItem(
        value: 'replace',
        enabled: one != null,
        child: const Text('Replace Note'),
      ),
      PopupMenuItem(
        value: 'convert',
        enabled: one != null,
        child: Text(
          one?.isRest ?? false ? 'Convert to Note' : 'Convert to Rest',
        ),
      ),
      PopupMenuItem(
        value: 'before',
        enabled: one != null,
        child: const Text('Insert Before'),
      ),
      PopupMenuItem(
        value: 'after',
        enabled: one != null,
        child: const Text('Insert After'),
      ),
      const PopupMenuDivider(),
      // Step 17: chords and voices.
      PopupMenuItem(
        value: 'add-chord',
        enabled: s.chordAnchor != null,
        child: const Text('Add Note to Chord'),
      ),
      PopupMenuItem(
        value: 'create-chord',
        enabled: chordProblem(sel) == null,
        child: const Text('Create Chord'),
      ),
      PopupMenuItem(
        value: 'select-chord',
        enabled: sel.any((e) => e.isChord),
        child: const Text('Select Chord'),
      ),
      PopupMenuItem(
        value: 'separate',
        enabled: sel.any((e) => e.isChord),
        child: const Text('Separate from Chord'),
      ),
      for (var k = 1; k <= kEditorVoiceCount; k++)
        PopupMenuItem(value: 'voice-$k', child: Text('Move to Voice $k')),
      const PopupMenuItem(value: 'voice-auto', child: Text('Automatic Voice')),
      if (one?.voice != null)
        PopupMenuItem(
          value: 'select-voice',
          child: Text('Select Voice ${one!.voice}'),
        ),
      const PopupMenuDivider(),
      const PopupMenuItem(value: 'delete', child: Text('Delete')),
      const PopupMenuItem(value: 'verify', child: Text('Verify')),
      const PopupMenuItem(
        value: 'restore',
        child: Text('Restore Automatic Recognition'),
      ),
    ],
  );
  if (choice == null || !context.mounted) return;
  final ed = s.scoreEditor;
  switch (choice) {
    case 'start-metronome':
      s.metronome.showPanel();
      s.metronome.startAtEvent(one!.id, s.preview.page);
    case 'pitch':
      await _pitchDialog(context, s);
    case 'duration':
      await _durationDialog(context, s);
    case 'accidental':
      final a = await _choose<AccidentalChoice>(context, 'Change Accidental', {
        for (final a in AccidentalChoice.values) a: a.label,
      });
      if (a != null) s.setSelectedAccidental(a);
    case 'replace':
      s.replaceSelectedEvent(rest: one!.isRest);
    case 'convert':
      s.convertSelectedEvent();
    case 'before' || 'after':
      final e = one!;
      final insertRest = ed.tool == ScoreTool.insertRest;
      s.musicEdit(
        insertRest
            ? MusicEditRequests.insertRest(
                staff: e.staffIndex,
                measureId: e.measureId,
                type: ed.durationType,
                dots: ed.dots,
                after: choice == 'after' ? e.id : null,
                before: choice == 'before' ? e.id : null,
              )
            : MusicEditRequests.insertNote(
                staff: e.staffIndex,
                measureId: e.measureId,
                position: e.position ?? 4,
                type: ed.durationType,
                dots: ed.dots,
                accidental: ed.accidental,
                after: choice == 'after' ? e.id : null,
                before: choice == 'before' ? e.id : null,
              ),
      );
    case 'add-chord':
      ed.setTool(ScoreTool.addToChord);
      s.correctionMessage =
          'Click the pitch to add to the chord (Esc or Select tool to finish).';
    case 'create-chord':
      s.createChordFromSelection();
    case 'select-chord':
      s.selectChordOfSelection();
    case 'separate':
      s.separateSelectedFromChord(voice: ed.voice);
    case 'voice-auto':
      s.moveSelectedToVoice(null);
    case 'select-voice':
      s.selectVoice(one!.voice!);
    case final v when v.startsWith('voice-'):
      s.moveSelectedToVoice(int.parse(v.substring(6)));
    case 'delete':
      s.deleteSelectedEvents();
    case 'verify':
      s.verifySelectedEvents();
    case 'restore':
      s.restoreSelectedEvents();
  }
}

Future<T?> _choose<T>(
  BuildContext context,
  String title,
  Map<T, String> options,
) => showDialog<T>(
  context: context,
  builder: (c) => SimpleDialog(
    title: Text(title),
    children: [
      for (final o in options.entries)
        SimpleDialogOption(
          onPressed: () => Navigator.pop(c, o.key),
          child: Text(o.value),
        ),
    ],
  ),
);

Future<void> _pitchDialog(BuildContext context, AppState s) async {
  final first = s.selectedMusicEvents.firstWhere((e) => e.isNote);
  var step = first.step ?? 'C';
  var octave = first.octave ?? 4;
  var acc =
      AccidentalChoice.ofWritten(first.writtenAccidental) ??
      AccidentalChoice.context;
  final ok = await showDialog<bool>(
    context: context,
    builder: (c) => StatefulBuilder(
      builder: (c, set) => AlertDialog(
        title: const Text('Edit Pitch'),
        content: Row(
          mainAxisSize: MainAxisSize.min,
          children: [
            DropdownButton<String>(
              value: step,
              items: [
                for (final l in 'CDEFGAB'.split(''))
                  DropdownMenuItem(value: l, child: Text(l)),
              ],
              onChanged: (v) => set(() => step = v ?? step),
            ),
            const SizedBox(width: 8),
            DropdownButton<int>(
              value: octave,
              items: [
                for (var o = 0; o <= 8; o++)
                  DropdownMenuItem(value: o, child: Text('Octave $o')),
              ],
              onChanged: (v) => set(() => octave = v ?? octave),
            ),
            const SizedBox(width: 8),
            DropdownButton<AccidentalChoice>(
              value: acc,
              items: [
                for (final a in AccidentalChoice.values)
                  DropdownMenuItem(value: a, child: Text(a.label)),
              ],
              onChanged: (v) => set(() => acc = v ?? acc),
            ),
          ],
        ),
        actions: [
          TextButton(
            onPressed: () => Navigator.pop(c, false),
            child: const Text('Cancel'),
          ),
          FilledButton(
            onPressed: () => Navigator.pop(c, true),
            child: const Text('Apply'),
          ),
        ],
      ),
    ),
  );
  if (ok ?? false) s.setSelectedPitch(step, octave, acc);
}

Future<void> _durationDialog(BuildContext context, AppState s) async {
  final first = s.selectedMusicEvents.first;
  var type = first.type ?? s.scoreEditor.durationType;
  var dots = first.dots;
  var tuplet = first.tuplet != null;
  var actual = first.tupletActual ?? 3, normal = first.tupletNormal ?? 2;
  final ok = await showDialog<bool>(
    context: context,
    builder: (c) => StatefulBuilder(
      builder: (c, set) => AlertDialog(
        title: const Text('Change Duration'),
        content: Column(
          mainAxisSize: MainAxisSize.min,
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            DropdownButton<String>(
              value: kDurationTypes.contains(type) ? type : 'quarter',
              items: [
                for (final t in kDurationTypes)
                  DropdownMenuItem(value: t, child: Text(durationTypeLabel(t))),
              ],
              onChanged: (v) => set(() => type = v ?? type),
            ),
            DropdownButton<int>(
              value: dots,
              items: [
                for (var d = 0; d <= 3; d++)
                  DropdownMenuItem(value: d, child: Text('$d dot(s)')),
              ],
              onChanged: (v) => set(() => dots = v ?? dots),
            ),
            CheckboxListTile(
              contentPadding: EdgeInsets.zero,
              value: tuplet,
              title: const Text('Tuplet'),
              onChanged: (v) => set(() => tuplet = v ?? false),
            ),
            if (tuplet)
              Row(
                children: [
                  DropdownButton<int>(
                    value: actual,
                    items: [
                      for (var a = 2; a <= 9; a++)
                        DropdownMenuItem(value: a, child: Text('$a')),
                    ],
                    onChanged: (v) => set(() => actual = v ?? actual),
                  ),
                  const Text(' in the time of '),
                  DropdownButton<int>(
                    value: normal,
                    items: [
                      for (var n = 2; n <= 8; n++)
                        DropdownMenuItem(value: n, child: Text('$n')),
                    ],
                    onChanged: (v) => set(() => normal = v ?? normal),
                  ),
                ],
              ),
          ],
        ),
        actions: [
          TextButton(
            onPressed: () => Navigator.pop(c, false),
            child: const Text('Cancel'),
          ),
          FilledButton(
            onPressed: () => Navigator.pop(c, true),
            child: const Text('Apply'),
          ),
        ],
      ),
    ),
  );
  if (ok ?? false) {
    s.setSelectedDuration(
      type: type,
      dots: dots,
      tupletActual: tuplet ? actual : null,
      tupletNormal: tuplet ? normal : null,
      clearTuplet: !tuplet,
    );
  }
}
