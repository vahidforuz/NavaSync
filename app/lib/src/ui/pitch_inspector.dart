// Step 15: pitch of a selected notehead — interpretation details from the
// engine (MIDI, staff position, clef, key, accidental, provenance,
// alternatives, warnings) and the manual pitch correction controls.
import 'package:flutter/material.dart';

import '../models/pipeline.dart';
import '../models/recognition.dart';
import '../models/signatures.dart';
import '../state/app_state.dart';
import 'right_sidebar.dart';
import 'theme.dart';

const _alterations = <(int, String)>[(-2, 'bb'), (-1, 'b'), (0, '♮ none'), (1, '#'), (2, '##')];

String _midiText(InterpretedNote n) => switch (n.midiStatus) {
  'valid' => '${n.midi}',
  'out_of_range' => 'outside 0..127 (not available)',
  _ => 'not available (pitch incomplete)',
};

/// Pitch section of the symbol inspector (noteheads only).
class PitchInspector extends StatelessWidget {
  const PitchInspector({super.key, required this.page, required this.notehead, required this.link, required this.state});
  final PageRecognition page;
  final RecognizedSymbol notehead;
  final Widget Function(String id) link;
  final AppState state;

  @override
  Widget build(BuildContext context) {
    final n = page.pitch?.ofNotehead(notehead.id);
    if (n == null) {
      if (page.state(Stage.pitch) != StageState.completed) return const SizedBox.shrink();
      return const PropertyTable(title: 'Pitch', [('—', 'no interpretation for this notehead')]);
    }
    final theme = Theme.of(context);
    final statusColor = n.isManual
        ? pitchManualColor
        : switch (n.status) {
            PitchStatus.resolved => pitchResolvedColor,
            PitchStatus.ambiguous => pitchAmbiguousColor,
            PitchStatus.unresolved => pitchUnresolvedColor,
          };
    final sp = n.position;
    return Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
      Padding(
        padding: const EdgeInsets.fromLTRB(12, 8, 12, 0),
        child: Row(children: [
          Text('Pitch', style: theme.textTheme.titleSmall?.copyWith(color: theme.colorScheme.primary)),
          const SizedBox(width: 8),
          Chip(
            key: ValueKey('pitch-status-${n.id}'),
            visualDensity: VisualDensity.compact,
            backgroundColor: statusColor.withValues(alpha: 0.15),
            side: BorderSide(color: statusColor),
            label: Text('${n.displayName} · ${n.status.engineName}${n.isManual ? ' · manual' : ''}'),
          ),
        ]),
      ),
      PropertyTable([
        ('Written pitch', n.pitch == null ? 'unknown' : n.displayName),
        if (n.pitch != null) ('Step / octave', '${n.pitch!.step} / ${n.pitch!.octave}'),
        if (n.pitch != null) ('Alteration', n.pitch!.alter == null ? 'unknown' : '${n.pitch!.alter}'),
        ('MIDI', _midiText(n)),
        ('Source', n.source.label),
        if (n.automaticDisplayName != null) ('Automatic reading', n.automaticDisplayName!),
        ('Staff', n.staffIndex == null ? 'none' : '${n.staffIndex} (${n.staffAssignment})'),
        if (sp != null) ('Staff position', '$sp (${staffPositionLabel(sp)})'),
        if (n.residual != null) ('Residual', n.residual!.toStringAsFixed(3)),
        ('Position uncertainty', n.positionUncertainty.toStringAsFixed(2)),
        ('Position from', n.positionEvidenceLabel),
        if (n.inferredLedgerPositions.isNotEmpty) ('Ledger lines not found', n.inferredLedgerPositions.join(', ')),
        ('Clef', n.clef == null ? 'unknown' : '${n.clef}${n.clefSource == null ? '' : ' (${n.clefSource})'}'),
        ('Key signature',
            n.fifths == null ? 'unknown' : '${keyText(n.fifths)}${n.keySource == null ? '' : ' (${n.keySource})'}'),
        ('Measure', n.measureId == null ? 'none' : '${n.logicalMeasureIndex ?? '?'} (${n.measureId})'),
        ('Duration', n.duration?.shortLabel ?? 'not interpreted (run step 16)'),
        ('Confidence', n.confidence.toStringAsFixed(2)),
      ]),
      if (n.accidentalId != null || n.carriedFrom != null)
        Padding(
          padding: const EdgeInsets.fromLTRB(12, 0, 12, 4),
          child: Wrap(spacing: 4, runSpacing: 4, crossAxisAlignment: WrapCrossAlignment.center, children: [
            if (n.accidentalId != null) ...[
              Text(n.courtesyAccidental ? 'Courtesy accidental' : 'Accidental', style: theme.textTheme.labelSmall),
              link(n.accidentalId!),
            ],
            if (n.carriedFrom != null) ...[
              Text('Alteration carried from', style: theme.textTheme.labelSmall),
              link(n.carriedFrom!.replaceFirst('note_', '')),
            ],
          ]),
        ),
      if (n.alternatives.isNotEmpty)
        PropertyTable(title: 'Pitch alternatives', [
          for (final a in n.alternatives)
            (a.displayName, '${a.reasonLabel} · staff ${a.staffIndex}, position ${a.staffPosition}'
                '${a.midi == null ? '' : ' · MIDI ${a.midi}'} · score ${a.score.toStringAsFixed(2)}'),
        ]),
      if (n.warnings.isNotEmpty)
        Padding(
          padding: const EdgeInsets.fromLTRB(12, 0, 12, 4),
          child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
            for (final w in n.warnings)
              Text('⚠ $w', style: theme.textTheme.bodySmall?.copyWith(color: pitchAmbiguousColor)),
          ]),
        ),
      if (state.correcting) _PitchEditor(key: ValueKey('pitch-editor-${n.id}'), note: n, state: state),
    ]);
  }
}

/// Manual pitch correction: explicit override (step, octave, alteration),
/// verification, removal, and the graphical alternative (move the notehead
/// one staff position, which is not an override).
class _PitchEditor extends StatefulWidget {
  const _PitchEditor({super.key, required this.note, required this.state});
  final InterpretedNote note;
  final AppState state;

  @override
  State<_PitchEditor> createState() => _PitchEditorState();
}

class _PitchEditorState extends State<_PitchEditor> {
  late String _step;
  late int _octave;
  late int _alter;

  @override
  void initState() {
    super.initState();
    final p = widget.note.pitch;
    _step = p?.step ?? 'C';
    _octave = p?.octave ?? 4;
    _alter = p?.alter ?? 0;
  }

  @override
  Widget build(BuildContext context) {
    final n = widget.note;
    final s = widget.state;
    final id = n.noteheadId;
    final theme = Theme.of(context);
    return Padding(
      padding: const EdgeInsets.fromLTRB(12, 4, 12, 8),
      child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
        Text('Correct pitch', style: theme.textTheme.labelMedium),
        Wrap(spacing: 8, crossAxisAlignment: WrapCrossAlignment.center, children: [
          DropdownButton<String>(
            key: const ValueKey('pitch-step'),
            value: _step,
            items: [for (final l in kStepLetters) DropdownMenuItem(value: l, child: Text(l))],
            onChanged: (v) => setState(() => _step = v ?? _step),
          ),
          DropdownButton<int>(
            key: const ValueKey('pitch-alter'),
            value: _alter,
            items: [for (final (v, t) in _alterations) DropdownMenuItem(value: v, child: Text(t))],
            onChanged: (v) => setState(() => _alter = v ?? _alter),
          ),
          DropdownButton<int>(
            key: const ValueKey('pitch-octave'),
            value: _octave.clamp(-1, 9),
            items: [for (var o = -1; o <= 9; o++) DropdownMenuItem(value: o, child: Text('octave $o'))],
            onChanged: (v) => setState(() => _octave = v ?? _octave),
          ),
          FilledButton.tonal(
            key: const ValueKey('pitch-set'),
            onPressed: s.correctionBusy ? null : () => s.setPitch(id, _step, _octave, _alter),
            child: Text('Set $_step${alterationSymbol(_alter)}$_octave'),
          ),
        ]),
        const SizedBox(height: 4),
        Wrap(spacing: 4, runSpacing: 4, children: [
          ActionChip(
            key: const ValueKey('pitch-verify'),
            avatar: const Icon(Icons.check, size: 16),
            label: const Text('Verify'),
            visualDensity: VisualDensity.compact,
            // An undetermined pitch cannot be confirmed: set it instead.
            onPressed: n.pitch?.alter == null || n.manuallyVerified ? null : () => s.verifyPitch(id),
          ),
          ActionChip(
            key: const ValueKey('pitch-clear'),
            avatar: const Icon(Icons.undo, size: 16),
            label: Text(n.manualOverride ? 'Remove override' : 'Restore automatic'),
            visualDensity: VisualDensity.compact,
            onPressed: n.isManual ? () => s.clearPitch(id) : null,
          ),
          ActionChip(
            key: const ValueKey('pitch-move-up'),
            avatar: const Icon(Icons.arrow_upward, size: 16),
            label: const Text('Position +1'),
            tooltip: 'Move the notehead up one staff position (graphical correction)',
            visualDensity: VisualDensity.compact,
            onPressed: () => s.moveNoteheadPosition(id, 1),
          ),
          ActionChip(
            key: const ValueKey('pitch-move-down'),
            avatar: const Icon(Icons.arrow_downward, size: 16),
            label: const Text('Position −1'),
            tooltip: 'Move the notehead down one staff position (graphical correction)',
            visualDensity: VisualDensity.compact,
            onPressed: () => s.moveNoteheadPosition(id, -1),
          ),
        ]),
        if (n.alternatives.isNotEmpty)
          Padding(
            padding: const EdgeInsets.only(top: 4),
            child: Wrap(spacing: 4, runSpacing: 4, crossAxisAlignment: WrapCrossAlignment.center, children: [
              Text('Use alternative', style: theme.textTheme.labelSmall),
              for (final a in n.alternatives)
                if (a.pitch?.alter != null)
                  ActionChip(
                    key: ValueKey('pitch-alt-${a.displayName}-${a.reason}'),
                    label: Text(a.displayName),
                    visualDensity: VisualDensity.compact,
                    onPressed: () => s.setPitch(id, a.pitch!.step, a.pitch!.octave, a.pitch!.alter!),
                  ),
            ]),
          ),
      ]),
    );
  }
}
