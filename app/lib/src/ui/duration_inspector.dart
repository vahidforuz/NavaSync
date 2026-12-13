// Step 16: duration of a selected note or rest — the engine's interpretation
// (base type, dots, written / effective duration as exact fractions, tuplet,
// rhythmic evidence, measure and time signature, provenance, candidates,
// warnings) and the manual duration and augmentation dot corrections.
// Durations are never computed here: the selector shows the engine's rule
// (base × dot factor × tuplet ratio) and the result comes from the engine.
import 'package:flutter/material.dart';

import '../models/pipeline.dart';
import '../models/recognition.dart';
import '../state/app_state.dart';
import 'right_sidebar.dart';
import 'theme.dart';

const _dotFactors = ['', ' × 3/2', ' × 7/4', ' × 15/8'];
const _tuplets = <(int, int)?>[null, (3, 2), (2, 3), (5, 4), (6, 4), (7, 4)];

Color _statusColor(NoteDuration d) => d.isManual
    ? durationManualColor
    : switch (d.status) {
        DurationStatus.resolved => durationResolvedColor,
        DurationStatus.ambiguous => durationAmbiguousColor,
        DurationStatus.unresolved => durationUnresolvedColor,
        DurationStatus.unsupported => durationUnsupportedColor,
      };

String _fraction(Fraction? f) => f == null ? 'unresolved' : '${f.quarters} (quarter = 1)';

/// Duration section of the symbol inspector (noteheads and rests).
class DurationInspector extends StatelessWidget {
  const DurationInspector({super.key, required this.page, required this.symbol, required this.link, required this.state});
  final PageRecognition page;
  final RecognizedSymbol symbol;
  final Widget Function(String id) link;
  final AppState state;

  @override
  Widget build(BuildContext context) {
    if (page.state(Stage.duration) != StageState.completed) return const SizedBox.shrink();
    final isRest = symbol.kind == SymbolKind.rest;
    final note = isRest ? null : page.pitch?.ofNotehead(symbol.id);
    final rest = isRest ? page.duration?.ofRest(symbol.id) : null;
    final d = isRest ? rest?.duration : note?.duration;
    if (d == null) return const PropertyTable(title: 'Duration', [('—', 'no duration for this symbol')]);
    final theme = Theme.of(context);
    final color = _statusColor(d);
    final measureId = isRest ? rest!.measureId : note!.measureId;
    final rhythm = [
      for (final m in page.duration?.measures ?? const <MeasureRhythm>[])
        if (m.measureId == measureId && m.staffIndex == (isRest ? rest!.staffIndex : note!.staffIndex)) m,
    ];
    final title = isRest ? rest!.label : note!.pitchDurationLabel;
    return Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
      Padding(
        padding: const EdgeInsets.fromLTRB(12, 8, 12, 0),
        child: Wrap(spacing: 8, crossAxisAlignment: WrapCrossAlignment.center, children: [
          Text('Duration', style: theme.textTheme.titleSmall?.copyWith(color: theme.colorScheme.primary)),
          Chip(
            key: ValueKey('duration-status-${symbol.id}'),
            visualDensity: VisualDensity.compact,
            backgroundColor: color.withValues(alpha: 0.15),
            side: BorderSide(color: color),
            label: Text('$title · ${d.status.engineName}${d.isManual ? ' · manual' : ''}'),
          ),
        ]),
      ),
      PropertyTable([
        if (!isRest)
          ('Pitch', note!.status == PitchStatus.unresolved ? 'unresolved' : note.displayName),
        if (isRest) ('Rest class', rest!.restClass),
        ('Base type', noteTypeLabel(d.type)),
        ('Base duration', _fraction(d.base)),
        ('Augmentation dots', '${d.dots}'),
        ('Written duration', _fraction(d.written)),
        ('Effective duration', _fraction(d.effective)),
        ('Tuplet', d.hasTuplet ? '${d.tupletActual}:${d.tupletNormal}' : 'none (not recognised automatically)'),
        if (d.fullMeasure) ('Full-measure rest', d.multiMeasureCount == null ? 'yes' : '${d.multiMeasureCount} measures'),
        if (!isRest) ('Stem', d.stemId ?? 'none'),
        if (!isRest) ('Beams', d.beamIds.isEmpty ? 'none' : '${d.beamIds.join(', ')} (${d.beamLevels} level(s))'),
        if (!isRest) ('Flags', d.flagIds.isEmpty ? 'none' : '${d.flagIds.join(', ')} (${d.flagLevels} level(s))'),
        ('Dot symbols', d.dotIds.isEmpty ? 'none' : d.dotIds.join(', ')),
        ('Measure', measureId ?? 'none'),
        ('Time signature',
            rhythm.isNotEmpty ? (rhythm.first.timeSignature ?? 'unknown') : (rest?.timeSignature ?? 'unknown')),
        if (rhythm.isNotEmpty)
          ('Measure rhythm',
              '${rhythm.first.status}${rhythm.first.total == null ? '' : ' · ${rhythm.first.total} of ${rhythm.first.capacity ?? '?'}'}'),
        ('Source', d.source.label),
        if (d.automaticLabel != null) ('Automatic reading', d.automaticLabel!),
      ]),
      if (d.stemId != null || d.dotIds.isNotEmpty)
        Padding(
          padding: const EdgeInsets.fromLTRB(12, 0, 12, 4),
          child: Wrap(spacing: 4, runSpacing: 4, children: [
            if (d.stemId != null) link(d.stemId!),
            for (final b in d.beamIds) link(b),
            for (final f in d.flagIds) link(f),
            for (final p in d.dotIds) link(p),
          ]),
        ),
      if (d.candidates.isNotEmpty)
        PropertyTable(title: 'Duration candidates', [
          for (final c in d.candidates) (c.label, '${c.written == null ? '' : '${c.written} · '}${c.reason}'),
        ]),
      if (d.warnings.isNotEmpty)
        Padding(
          padding: const EdgeInsets.fromLTRB(12, 0, 12, 4),
          child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
            for (final w in d.warnings)
              Text('⚠ $w', style: theme.textTheme.bodySmall?.copyWith(color: durationAmbiguousColor)),
          ]),
        ),
      if (state.correcting)
        _DurationEditor(key: ValueKey('duration-editor-${symbol.id}'), id: symbol.id, isRest: isRest, duration: d, state: state),
    ]);
  }
}

/// Manual duration: type, dots, tuplet (and full-measure / multi-measure for
/// rests), verification, removal, and the graphical dot corrections.
class _DurationEditor extends StatefulWidget {
  const _DurationEditor(
      {super.key, required this.id, required this.isRest, required this.duration, required this.state});
  final String id;
  final bool isRest;
  final NoteDuration duration;
  final AppState state;

  @override
  State<_DurationEditor> createState() => _DurationEditorState();
}

class _DurationEditorState extends State<_DurationEditor> {
  late String _type;
  late int _dots;
  (int, int)? _tuplet;
  bool _full = false;
  int _multi = 0;

  @override
  void initState() {
    super.initState();
    final d = widget.duration;
    _type = d.type ?? (d.candidates.isNotEmpty ? d.candidates.first.type : null) ?? 'quarter';
    _dots = d.dots.clamp(0, 3);
    _tuplet = d.hasTuplet ? (d.tupletActual!, d.tupletNormal!) : null;
    if (!_tuplets.contains(_tuplet)) _tuplet = null;
    _full = d.fullMeasure && d.multiMeasureCount == null;
    _multi = d.multiMeasureCount ?? 0;
  }

  /// The rule the engine applies, e.g. "1 × 3/2 × 2/3 quarters".
  String get _formula {
    final base = kNoteTypes.firstWhere((t) => t.$1 == _type).$3;
    if (_full || _multi >= 2) return 'measure capacity of the time signature${_multi >= 2 ? ' × $_multi' : ''}';
    final t = _tuplet == null ? '' : ' × ${_tuplet!.$2}/${_tuplet!.$1}';
    return '$base${_dotFactors[_dots]}$t quarter note(s)';
  }

  @override
  Widget build(BuildContext context) {
    final s = widget.state;
    final id = widget.id;
    final d = widget.duration;
    final theme = Theme.of(context);
    return Padding(
      padding: const EdgeInsets.fromLTRB(12, 4, 12, 8),
      child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
        Text('Correct duration', style: theme.textTheme.labelMedium),
        Wrap(spacing: 8, crossAxisAlignment: WrapCrossAlignment.center, children: [
          DropdownButton<String>(
            key: const ValueKey('duration-type'),
            value: _type,
            items: [for (final t in kNoteTypes) DropdownMenuItem(value: t.$1, child: Text('${t.$2} (${t.$3})'))],
            onChanged: (v) => setState(() => _type = v ?? _type),
          ),
          DropdownButton<int>(
            key: const ValueKey('duration-dots'),
            value: _dots,
            items: [for (var i = 0; i <= 3; i++) DropdownMenuItem(value: i, child: Text('$i dot(s)'))],
            onChanged: (v) => setState(() => _dots = v ?? _dots),
          ),
          DropdownButton<(int, int)?>(
            key: const ValueKey('duration-tuplet'),
            value: _tuplet,
            items: [
              for (final t in _tuplets)
                DropdownMenuItem(value: t, child: Text(t == null ? 'no tuplet' : '${t.$1}:${t.$2}')),
            ],
            onChanged: (v) => setState(() => _tuplet = v),
          ),
          if (widget.isRest)
            FilterChip(
              key: const ValueKey('duration-full-measure'),
              label: const Text('Full measure'),
              selected: _full,
              onSelected: (v) => setState(() {
                _full = v;
                if (v) _multi = 0;
              }),
            ),
          if (widget.isRest)
            DropdownButton<int>(
              key: const ValueKey('duration-multi-measure'),
              value: _multi,
              items: [
                const DropdownMenuItem(value: 0, child: Text('single measure')),
                for (final m in const [2, 3, 4, 5, 6, 8, 10, 12, 16, 20, 24, 32])
                  DropdownMenuItem(value: m, child: Text('$m measures')),
              ],
              onChanged: (v) => setState(() {
                _multi = v ?? 0;
                if (_multi >= 2) _full = false;
              }),
            ),
        ]),
        Text('= $_formula', key: const ValueKey('duration-formula'), style: theme.textTheme.bodySmall),
        const SizedBox(height: 4),
        Wrap(spacing: 4, runSpacing: 4, children: [
          FilledButton.tonal(
            key: const ValueKey('duration-set'),
            onPressed: s.correctionBusy
                ? null
                : () => s.setDuration(id, _type, _dots,
                    tupletActual: _tuplet?.$1, tupletNormal: _tuplet?.$2, fullMeasure: _full, multiMeasure: _multi),
            child: const Text('Set duration'),
          ),
          ActionChip(
            key: const ValueKey('duration-verify'),
            avatar: const Icon(Icons.check, size: 16),
            label: const Text('Verify'),
            visualDensity: VisualDensity.compact,
            onPressed: d.type == null || d.manuallyVerified ? null : () => s.verifyDuration(id),
          ),
          ActionChip(
            key: const ValueKey('duration-clear'),
            avatar: const Icon(Icons.undo, size: 16),
            label: Text(d.manualOverride ? 'Remove override' : 'Restore automatic'),
            visualDensity: VisualDensity.compact,
            onPressed: d.isManual ? () => s.clearDuration(id) : null,
          ),
          ActionChip(
            key: const ValueKey('duration-add-dot'),
            avatar: const Icon(Icons.fiber_manual_record, size: 12),
            label: const Text('Add dot'),
            tooltip: 'Add an augmentation dot (graphical correction)',
            visualDensity: VisualDensity.compact,
            onPressed: d.dotIds.length >= 3 ? null : () => s.addAugmentationDot(id),
          ),
          for (final dot in d.dotIds)
            ActionChip(
              key: ValueKey('duration-delete-dot-$dot'),
              avatar: const Icon(Icons.delete_outline, size: 16),
              label: Text('Delete $dot'),
              visualDensity: VisualDensity.compact,
              onPressed: () => s.deleteAugmentationDot(dot),
            ),
        ]),
        if (d.candidates.any((c) => c.type != null))
          Padding(
            padding: const EdgeInsets.only(top: 4),
            child: Wrap(spacing: 4, runSpacing: 4, crossAxisAlignment: WrapCrossAlignment.center, children: [
              Text('Use candidate', style: theme.textTheme.labelSmall),
              for (final c in d.candidates)
                if (c.type != null)
                  ActionChip(
                    key: ValueKey('duration-candidate-${c.type}-${c.dots}-${c.reason}'),
                    label: Text(c.label),
                    visualDensity: VisualDensity.compact,
                    onPressed: () => s.setDuration(id, c.type!, c.dots),
                  ),
            ]),
          ),
      ]),
    );
  }
}

/// Augmentation dot section: the notes or rests it is linked to (several
/// when ambiguous: choose one), and deletion.
class AugmentationDotInspector extends StatelessWidget {
  const AugmentationDotInspector({super.key, required this.page, required this.dot, required this.link, required this.state});
  final PageRecognition page;
  final RecognizedSymbol dot;
  final Widget Function(String id) link;
  final AppState state;

  @override
  Widget build(BuildContext context) {
    final targets = page.duration?.dotTargets[dot.id] ?? const <String>[];
    final theme = Theme.of(context);
    return Padding(
      padding: const EdgeInsets.fromLTRB(12, 4, 12, 8),
      child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
        if (state.correcting)
          Text('To link the dot to another note or rest, Shift+click it too and use "Link dot".',
              style: theme.textTheme.labelSmall?.copyWith(color: theme.colorScheme.outline)),
        Text(
          targets.isEmpty
              ? 'Not linked to a note or rest'
              : targets.length > 1
                  ? 'Ambiguous: may belong to ${targets.length} notes/rests'
                  : 'Augmentation dot of',
          style: theme.textTheme.labelMedium,
        ),
        Wrap(spacing: 4, runSpacing: 4, crossAxisAlignment: WrapCrossAlignment.center, children: [
          for (final t in targets) link(t),
          if (state.correcting && targets.length > 1)
            for (final t in targets)
              ActionChip(
                key: ValueKey('dot-associate-$t'),
                label: Text('Keep $t'),
                visualDensity: VisualDensity.compact,
                onPressed: () => state.associateAugmentationDot(dot.id, t),
              ),
          if (state.correcting)
            ActionChip(
              key: const ValueKey('dot-delete'),
              avatar: const Icon(Icons.delete_outline, size: 16),
              label: const Text('Delete dot'),
              visualDensity: VisualDensity.compact,
              onPressed: () => state.deleteAugmentationDot(dot.id),
            ),
        ]),
      ]),
    );
  }
}
