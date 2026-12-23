// Step 16.6: editing controls of the digital score — toolbar, musical
// property inspector and context menu. Every action is an engine request
// (AppState.musicEdit...); the score is regenerated afterwards.

import 'package:flutter/material.dart';

import '../state/app_state.dart';
import '../models/score_layout.dart';
import 'dialog_controllers.dart';

/// Edits score presentation without changing musical events.
Future<void> showScoreLayoutPanel(BuildContext context, AppState state) async {
  var draft = state.scoreLayout;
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
    builder: (_) => DialogTextControllers(
      initial: ['${draft.measuresPerSystem}'],
      builder: (_, controllers, pop) => StatefulBuilder(
        builder: (dialogContext, setLocal) {
          final count = controllers.single;
          return AlertDialog(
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
                            onPressed: () => setLocal(
                              () => draft = draft.withBreak(selected!),
                            ),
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
                            child: const Text(
                              'Move measure to previous system',
                            ),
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
              TextButton(onPressed: pop, child: const Text('Cancel')),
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
                  if (state.setScoreLayout(next, 'Score layout changed')) {
                    pop();
                  }
                },
                child: const Text('Apply'),
              ),
            ],
          );
        },
      ),
    ),
  );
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
