// Read-only symbol inspector: filters, selection tools, low-confidence
// navigation and the engine's data for the selected symbols. The engine has
// no persistent correction API, so nothing here edits recognition results.

import 'package:flutter/material.dart';

import '../models/recognition.dart';
import '../state/app_state.dart';
import 'app_scope.dart';
import 'duration_inspector.dart';
import 'pitch_inspector.dart';
import 'right_sidebar.dart';
import 'signature_inspector.dart';
import 'symbol_editor.dart';
import 'theme.dart';

class InspectorPanel extends StatelessWidget {
  const InspectorPanel({super.key});

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final theme = Theme.of(context);
    final pr = s.current;
    if (pr == null || pr.symbols.isEmpty) {
      return Padding(
        padding: const EdgeInsets.all(16),
        child: Text(
          s.hasDocument
              ? 'No recognised symbols on this page yet. Run a recognition stage (noteheads or later).'
              : 'No document.',
          style: theme.textTheme.bodySmall,
        ),
      );
    }
    final low = s.lowConfidenceSymbols;
    final selected = [for (final id in s.selection) if (pr.symbol(id) != null) pr.symbol(id)!];
    return ListView(
      key: const ValueKey('inspector'),
      children: [
        _Filters(state: s, page: pr),
        Padding(
          padding: const EdgeInsets.symmetric(horizontal: 8),
          child: Wrap(
            spacing: 4,
            runSpacing: 4,
            children: [
              TextButton.icon(
                key: const ValueKey('insp-select-all'),
                onPressed: s.selectAll,
                icon: const Icon(Icons.select_all, size: 16),
                label: Text('Select all (${s.visibleSymbols.length})'),
              ),
              TextButton.icon(
                key: const ValueKey('insp-clear'),
                onPressed: s.selection.isEmpty ? null : s.clearSelection,
                icon: const Icon(Icons.deselect, size: 16),
                label: const Text('Clear'),
              ),
            ],
          ),
        ),
        Padding(
          padding: const EdgeInsets.fromLTRB(12, 4, 4, 0),
          child: Row(
            children: [
              Expanded(
                child: Text(
                  'Low confidence (< ${s.lowConfidenceThreshold.toStringAsFixed(2)}) or ambiguous: ${low.length}',
                  style: theme.textTheme.labelMedium,
                ),
              ),
              IconButton(
                key: const ValueKey('insp-prev-low'),
                tooltip: 'Previous (Shift+F3)',
                icon: const Icon(Icons.keyboard_arrow_up),
                onPressed: low.isEmpty ? null : () => s.nextLowConfidence(backwards: true),
              ),
              IconButton(
                key: const ValueKey('insp-next-low'),
                tooltip: 'Next (F3)',
                icon: const Icon(Icons.keyboard_arrow_down),
                onPressed: low.isEmpty ? null : () => s.nextLowConfidence(),
              ),
            ],
          ),
        ),
        Padding(
          padding: const EdgeInsets.symmetric(horizontal: 4),
          child: Slider(
            value: s.lowConfidenceThreshold,
            divisions: 20,
            label: s.lowConfidenceThreshold.toStringAsFixed(2),
            onChanged: s.setLowConfidenceThreshold,
          ),
        ),
        const Divider(),
        if (s.selectedSignature != null)
          SignatureDetails(state: s)
        else if (s.currentMeasure case final Measure m) ...[
          MeasureDetails(measure: m, page: pr, state: s),
          MeasureContextDetails(measure: m, page: pr, state: s),
        ]
        else if (selected.isEmpty && s.correcting)
          ValidationList(state: s)
        else if (selected.isEmpty)
          Padding(
            padding: const EdgeInsets.all(12),
            child: Text('Click a symbol to inspect it. Ctrl+click toggles, Shift+click adds; use the selection '
                'tool to drag a rectangle. With the Measures overlay on, click inside a measure (away from '
                'symbols) to inspect the measure.', style: theme.textTheme.bodySmall),
          )
        else if (selected.length == 1)
          SymbolDetails(symbol: selected.first, page: pr, state: s)
        else
          _SelectionList(symbols: selected, state: s),
      ],
    );
  }
}

class _Filters extends StatelessWidget {
  const _Filters({required this.state, required this.page});
  final AppState state;
  final PageRecognition page;

  @override
  Widget build(BuildContext context) {
    final s = state;
    final theme = Theme.of(context);
    // Key/time signature corrections are shown by the signature layers.
    final symbols = [for (final x in page.symbols) if (!x.isSignatureCorrection) x];
    final kinds = {for (final x in symbols) x.kind}.toList()..sort((a, b) => a.index.compareTo(b.index));
    return Padding(
      padding: const EdgeInsets.fromLTRB(8, 8, 8, 0),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: [
          Text('Filter by type', style: theme.textTheme.labelMedium),
          const SizedBox(height: 4),
          Wrap(
            spacing: 4,
            runSpacing: 4,
            children: [
              for (final k in kinds)
                FilterChip(
                  key: ValueKey('filter-${k.engineName}'),
                  label: Text('${k.label} ${symbols.where((x) => x.kind == k).length}'),
                  avatar: CircleAvatar(backgroundColor: symbolColor(k), radius: 5),
                  selected: s.visibleKinds.contains(k),
                  showCheckmark: false,
                  visualDensity: VisualDensity.compact,
                  onSelected: (v) => s.toggleKind(k, v),
                ),
            ],
          ),
          const SizedBox(height: 6),
          Text('Minimum confidence ${s.minConfidence.toStringAsFixed(2)}', style: theme.textTheme.labelMedium),
          Slider(
            key: const ValueKey('filter-min-confidence'),
            value: s.minConfidence,
            divisions: 20,
            label: s.minConfidence.toStringAsFixed(2),
            onChanged: s.setMinConfidence,
          ),
        ],
      ),
    );
  }
}

class _SelectionList extends StatelessWidget {
  const _SelectionList({required this.symbols, required this.state});
  final List<RecognizedSymbol> symbols;
  final AppState state;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final byKind = <SymbolKind, int>{};
    for (final x in symbols) {
      byKind[x.kind] = (byKind[x.kind] ?? 0) + 1;
    }
    return Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        if (state.correcting) SelectionActions(symbols: symbols, state: state),
        // Step 16: one augmentation dot + one note or rest → link them
        // (replaces the dot's previous association).
        if (state.correcting && symbols.length == 2)
          if (symbols.where((x) => x.kind == SymbolKind.augmentationDot).toList() case [final dot])
            if (symbols.firstWhere((x) => x != dot) case final t
                when t.kind == SymbolKind.notehead || t.kind == SymbolKind.rest)
              Padding(
                padding: const EdgeInsets.fromLTRB(12, 4, 12, 4),
                child: ActionChip(
                  key: const ValueKey('selection-link-dot'),
                  avatar: const Icon(Icons.link, size: 16),
                  label: Text('Link dot ${dot.id} to ${t.id}'),
                  onPressed: () => state.associateAugmentationDot(dot.id, t.id),
                ),
              ),
        PropertyTable(title: '${symbols.length} symbols selected', [
          for (final e in byKind.entries) (e.key.label, '${e.value}'),
          if (symbols.where((x) => x.hasConfidence).toList() case final scored when scored.isNotEmpty)
            (
              'Mean confidence',
              (scored.fold<double>(0, (a, x) => a + x.confidence) / scored.length).toStringAsFixed(3)
            ),
        ]),
        for (final x in symbols.take(200))
          ListTile(
            dense: true,
            visualDensity: VisualDensity.compact,
            leading: CircleAvatar(backgroundColor: symbolColor(x.kind), radius: 5),
            title: Text('${x.id} · ${x.kind.label} ${x.subtype}'),
            trailing: Text(x.hasConfidence ? x.confidence.toStringAsFixed(2) : 'manual', style: theme.textTheme.labelSmall),
            onTap: () {
              state.select(x.id);
              state.centerOn(x.boundsIn(state.primaryView.space));
            },
          ),
        if (symbols.length > 200)
          Padding(padding: const EdgeInsets.all(8), child: Text('… and ${symbols.length - 200} more')),
      ],
    );
  }
}

/// Accidental-specific properties: alteration, preliminary context and the
/// notehead association (status, notehead, provenance).
Widget _accidentalTableFor(PageRecognition page, RecognizedSymbol x, Widget Function(String id) link) {
  final semitones = accidentalSemitones(x.subtype);
  final status = page.accidentalAssociation(x);
  final head = page.accidentalNotehead(x.id);
  final alternatives = [
    for (final r in page.accidentalLinks(x.id))
      if (r.ambiguous) r.to,
  ];
  final ks = x.attributes['key_signature_score'];
  return Builder(builder: (context) {
    final theme = Theme.of(context);
    return Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
      PropertyTable(title: 'Accidental', [
        ('Accidental type', x.subtype.isEmpty ? 'undetermined' : x.subtype.replaceAll('_', ' ')),
        ('Alteration', semitones == null ? '—' : '${semitones > 0 ? '+' : ''}$semitones semitone${semitones.abs() == 1 ? '' : 's'}'),
        ('Classification score', x.hasConfidence ? x.confidence.toStringAsFixed(3) : 'none (manual)'),
        ('Context', AccidentalContext.of(x).label),
        if (ks != null) ('Key signature evidence', ks.toStringAsFixed(2)),
        ('Courtesy', (x.attributes['courtesy'] ?? 0) != 0 ? 'yes' : 'no'),
        ('Association', status.label),
        ('Notehead', head ?? (alternatives.isEmpty ? 'none' : 'undecided')),
      ]),
      if (head != null || alternatives.isNotEmpty)
        Padding(
          padding: const EdgeInsets.fromLTRB(12, 0, 12, 4),
          child: Wrap(spacing: 4, runSpacing: 4, crossAxisAlignment: WrapCrossAlignment.center, children: [
            Text(head != null ? 'Alters' : 'Candidates', style: theme.textTheme.labelSmall),
            if (head != null) link(head),
            for (final a in alternatives) link(a),
          ]),
        ),
    ]);
  });
}

/// Barline-specific properties: type, lines, staves, repeat dots and the
/// measures it bounds.
Widget _barlineTableFor(PageRecognition page, RecognizedSymbol x, Widget Function(String id) link, AppState s) {
  final dots = page.repeatDotsOf(x.id);
  final lines = x.barlineLines;
  final measures = page.measures?.ofBarline(x.id) ?? const <Measure>[];
  return Builder(builder: (context) {
    final theme = Theme.of(context);
    return Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
      PropertyTable(title: 'Barline', [
        ('Barline type', barlineTypeLabel(x.subtype)),
        ('Score', x.hasConfidence ? x.confidence.toStringAsFixed(3) : 'none (manual)'),
        ('Staves', x.firstStaff == x.lastStaff ? 'staff ${x.firstStaff}' : 'staves ${x.firstStaff}–${x.lastStaff}'),
        ('Spans several staves', x.lastStaff > x.firstStaff ? 'yes' : 'no'),
        ('System start', x.systemStart ? 'yes' : 'no'),
        ('Connected between staves', x.connected ? 'yes' : 'no (interrupted)'),
        ('Lines', lines.isEmpty ? '—' : lines.map((l) => l.heavy ? 'heavy' : 'thin').join(' + ')),
        for (var i = 0; i < lines.length; i++)
          ('Line ${i + 1}', 'x ${lines[i].x.toStringAsFixed(1)}, width ${lines[i].width.toStringAsFixed(1)} px, '
              'y ${lines[i].top.round()}–${lines[i].bottom.round()}'),
        ('Repeat dots', dots.isEmpty ? 'none' : '${dots.length}'),
        ('Bounds measures', measures.isEmpty ? '—' : measures.map((m) => '${m.logicalIndex}').join(', ')),
      ]),
      if (dots.isNotEmpty || measures.isNotEmpty)
        Padding(
          padding: const EdgeInsets.fromLTRB(12, 0, 12, 4),
          child: Wrap(spacing: 4, runSpacing: 4, crossAxisAlignment: WrapCrossAlignment.center, children: [
            if (dots.isNotEmpty) Text('Dots', style: theme.textTheme.labelSmall),
            for (final d in dots) link(d),
            if (measures.isNotEmpty) Text('Measures', style: theme.textTheme.labelSmall),
            for (final m in measures)
              ActionChip(
                key: ValueKey('barline-measure-${m.id}'),
                label: Text('measure ${m.logicalIndex}'),
                visualDensity: VisualDensity.compact,
                onPressed: () => s.selectMeasure(m.id),
              ),
          ]),
        ),
    ]);
  });
}

/// Ledger-line properties (step 14): position, evidence, endpoints and the
/// noteheads it serves.
Widget _ledgerTableFor(PageRecognition page, RecognizedSymbol x, Widget Function(String id) link) {
  final a = x.attributes;
  final info = page.ledgerGeometry?.ledgerLine(x.id);
  final heads = page.ledgerNoteheads(x.id);
  final pos = a['position']?.round();
  final alt = a['alternative_staff'];
  String n(double? v, [int d = 2]) => v == null ? '—' : v.toStringAsFixed(d);
  return Builder(builder: (context) {
    final theme = Theme.of(context);
    return Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
      PropertyTable(title: 'Ledger line', [
        ('Side', x.subtype.isEmpty ? '—' : x.subtype),
        ('Staff position', pos == null ? 'unknown' : '$pos (${staffPositionLabel(pos)})'),
        ('Continuous position', n(a['position_continuous'], 3)),
        ('Residual', n(a['residual'], 3)),
        ('Evidence', info?.evidence.label ?? (x.isManual ? LedgerEvidence.manual.label : LedgerEvidence.detected.label)),
        ('Left end', '(${n(a['left_x'], 1)}, ${n(a['left_y'], 1)})'),
        ('Right end', '(${n(a['right_x'], 1)}, ${n(a['right_y'], 1)})'),
        ('Thickness', a['thickness_px'] == null ? '—' : '${n(a['thickness_px'], 1)} px'),
        ('Length', a['length_interlines'] == null ? '—' : '${n(a['length_interlines'])} interlines'),
        ('Between staves', (a['between_staves'] ?? 0) != 0 ? 'yes' : 'no'),
        if (alt != null && alt >= 0) ('Alternative staff', '${alt.round()}'),
        ('Noteheads', heads.isEmpty ? 'none' : '${heads.length}'),
      ]),
      if (heads.isNotEmpty)
        Padding(
          padding: const EdgeInsets.fromLTRB(12, 0, 12, 4),
          child: Wrap(spacing: 4, runSpacing: 4, crossAxisAlignment: WrapCrossAlignment.center, children: [
            Text('Supports', style: theme.textTheme.labelSmall),
            for (final h in heads) link(h),
          ]),
        ),
    ]);
  });
}

/// Extended-staff position of a notehead (step 14): staff assignment and
/// its candidates, position, required ledger lines and their evidence. An
/// ambiguous assignment offers its candidate staves as one-click choices.
Widget _staffPositionTableFor(
    PageRecognition page, RecognizedSymbol x, Widget Function(String id) link, AppState s) {
  final n = page.ledgerGeometry?.notehead(x.id);
  if (n == null) return const SizedBox.shrink();
  return Builder(builder: (context) {
    final theme = Theme.of(context);
    return Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
      PropertyTable(title: 'Staff position', [
        ('Staff', n.staffIndex == null ? 'none' : '${n.staffIndex}'),
        ('Assignment', n.assignment.label),
        ('Position', '${n.position} (${staffPositionLabel(n.position)})'),
        ('Continuous position', n.continuousPosition.toStringAsFixed(3)),
        ('Residual', n.residual.toStringAsFixed(3)),
        ('Uncertainty', n.uncertainty.toStringAsFixed(2)),
        ('Measured from', n.reference.replaceAll('_', ' ')),
        for (final r in n.requiredLedgers)
          ('Ledger ${r.position}', r.ledgerId == null ? r.evidence.label : '${r.evidence.label} (${r.ledgerId})'),
        for (final c in n.candidates)
          ('Candidate staff ${c.staffIndex}',
              'score ${c.score.toStringAsFixed(2)}, position ${c.position}, ledgers ${c.ledgersFound}/${c.ledgersRequired}'
                  '${c.stemSupport ? ', stem' : ''}'),
      ]),
      if (n.ledgerLines.isNotEmpty)
        Padding(
          padding: const EdgeInsets.fromLTRB(12, 0, 12, 4),
          child: Wrap(spacing: 4, runSpacing: 4, crossAxisAlignment: WrapCrossAlignment.center, children: [
            Text('Ledger lines', style: theme.textTheme.labelSmall),
            for (final l in n.ledgerLines) link(l),
          ]),
        ),
      if (s.correcting && n.candidates.length > 1)
        Padding(
          padding: const EdgeInsets.fromLTRB(12, 0, 12, 4),
          child: Wrap(spacing: 4, runSpacing: 4, crossAxisAlignment: WrapCrossAlignment.center, children: [
            Text('Assign to', style: theme.textTheme.labelSmall),
            for (final c in n.candidates)
              ActionChip(
                key: ValueKey('assign-staff-${x.id}-${c.staffIndex}'),
                label: Text('staff ${c.staffIndex}'),
                visualDensity: VisualDensity.compact,
                // A user decision: the staff is set and the notehead verified,
                // so recalculations keep it.
                onPressed: () => s.editSymbol(x.id, setStaff: true, staff: c.staffIndex, verified: true),
              ),
          ]),
        ),
    ]);
  });
}

/// One reconstructed measure: number, staves, boundaries, symbols, flags.
class MeasureDetails extends StatelessWidget {
  const MeasureDetails({super.key, required this.measure, required this.page, required this.state});
  final Measure measure;
  final PageRecognition page;
  final AppState state;

  String _boundary(MeasureBoundary b) {
    if (b.inferred) return 'inferred: system ${b.key.endsWith('end') ? 'end' : 'start'} without a barline';
    final parts = <String>[
      b.barlineIds.join(' + '),
      barlineTypeLabel(b.type).toLowerCase(),
      if (!b.complete) 'misses some staves',
      if (b.verified) 'verified',
      'uncertainty ${b.uncertainty.toStringAsFixed(2)}',
    ];
    return parts.join(' · ');
  }

  @override
  Widget build(BuildContext context) {
    final s = state;
    final m = measure;
    final theme = Theme.of(context);
    final ms = page.measures!;
    final staffOf = {for (final r in m.regions) r.staffId: r.symbolIds.length};
    final grouping = ms.uncertainSystems.contains(m.systemId);
    final warnings = <String>[
      ...m.warnings,
      ...m.left.warnings,
      ...m.right.warnings,
      if (grouping) 'staff grouping of this system is uncertain',
      if (ms.provisional) 'numbering provisional: earlier pages have not been processed to stage 12',
    ];
    Widget boundaryLink(MeasureBoundary b) => b.barlineIds.isEmpty
        ? const SizedBox.shrink()
        : Wrap(spacing: 4, children: [
            for (final id in b.barlineIds)
              ActionChip(
                key: ValueKey('measure-boundary-$id'),
                label: Text(id),
                visualDensity: VisualDensity.compact,
                onPressed: () {
                  s.select(id);
                  final x = page.symbol(id);
                  if (x != null) s.centerOn(x.boundsIn(s.primaryView.space));
                },
              ),
          ]);
    return Column(
      key: ValueKey('measure-details-${m.id}'),
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Padding(
          padding: const EdgeInsets.fromLTRB(12, 4, 12, 0),
          child: Row(children: [
            const CircleAvatar(backgroundColor: measureColor, radius: 7),
            const SizedBox(width: 8),
            Text('Measure ${m.logicalIndex}', style: theme.textTheme.titleMedium),
            const SizedBox(width: 8),
            Expanded(child: Text(m.id, style: theme.textTheme.bodyMedium)),
            IconButton(
              tooltip: 'Centre in view',
              icon: const Icon(Icons.center_focus_strong, size: 18),
              onPressed: () => s.centerOn(m.boundsIn(s.primaryView.space)),
            ),
            IconButton(
              key: const ValueKey('measure-close'),
              tooltip: 'Close',
              icon: const Icon(Icons.close, size: 18),
              onPressed: () => s.selectMeasure(null),
            ),
          ]),
        ),
        PropertyTable([
          ('Logical number', '${m.logicalIndex}${ms.provisional ? ' (provisional)' : ''}'),
          ('Printed number', m.displayedNumber ?? 'not read'),
          ('System', m.systemId),
          ('Staves', m.staffIds.join(', ')),
          ('Boundary status', m.status),
          ('Uncertainty', m.uncertainty.toStringAsFixed(2)),
          ('Left boundary', _boundary(m.left)),
          ('Right boundary', _boundary(m.right)),
          ('Symbols', '${m.symbolIds.length}'),
          for (final e in staffOf.entries) ('  on ${e.key}', '${e.value}'),
          ('Possible pickup', m.possiblePickup ? 'yes (kept: check it)' : 'no'),
          ('Empty', m.empty ? 'yes (kept)' : 'no'),
          ('Verified', m.verified ? 'yes' : 'no'),
        ]),
        Padding(
          padding: const EdgeInsets.fromLTRB(12, 0, 12, 4),
          child: Wrap(spacing: 8, runSpacing: 4, crossAxisAlignment: WrapCrossAlignment.center, children: [
            Text('Left', style: theme.textTheme.labelSmall),
            boundaryLink(m.left),
            Text('Right', style: theme.textTheme.labelSmall),
            boundaryLink(m.right),
            TextButton(
              key: const ValueKey('measure-select-symbols'),
              onPressed: m.symbolIds.isEmpty ? null : () => s.selectMany(m.symbolIds.where((id) => page.symbol(id) != null)),
              child: Text('Select its ${m.symbolIds.length} symbols'),
            ),
          ]),
        ),
        PropertyTable(title: 'Measure warnings', warnings.isEmpty ? [('—', 'none')] : [for (final w in warnings) ('⚠', w)]),
        Padding(
          padding: const EdgeInsets.all(12),
          child: Text(
            'Measures follow from the barlines: add a barline (Add barline tool) to split a measure, delete one to '
            'merge two. To move a symbol to another measure, select it and choose the measure in its editor.',
            style: theme.textTheme.labelSmall?.copyWith(color: theme.colorScheme.outline),
          ),
        ),
      ],
    );
  }
}

/// Everything the engine reports about one symbol.
class SymbolDetails extends StatelessWidget {
  const SymbolDetails({super.key, required this.symbol, required this.page, required this.state});
  final RecognizedSymbol symbol;
  final PageRecognition page;
  final AppState state;

  String _r(Rect r) => 'x ${r.left.toInt()}, y ${r.top.toInt()}, ${r.width.toInt()} × ${r.height.toInt()}';
  Widget _accidentalTable(RecognizedSymbol x, Widget Function(String id) link) => _accidentalTableFor(page, x, link);
  String _p(Offset o) => '(${o.dx.toStringAsFixed(1)}, ${o.dy.toStringAsFixed(1)})';

  @override
  Widget build(BuildContext context) {
    final s = state;
    final x = symbol;
    final theme = Theme.of(context);
    final rels = page.relationshipsOf(x.id);
    final associated = page.associated(x.id).toList()..sort();
    final warnings = <String>[
      if (x.status != 'recognized') 'Recognition status: ${x.status}',
      if (x.hasConfidence && x.confidence < s.lowConfidenceThreshold)
        'Confidence below ${s.lowConfidenceThreshold.toStringAsFixed(2)}',
      // Validation of the (corrected) symbol graph by the engine.
      for (final i in s.corrections.issuesOf(x.id)) i.message,
      if (x.staffIndex < 0 && s.corrections.issuesOf(x.id).every((i) => i.code != 'symbol_without_staff'))
        'Not associated with a staff',
      for (final r in rels)
        if (r.ambiguous) 'Ambiguous ${r.kind.replaceAll('_', '–')} relationship ${r.from} → ${r.to}',
      for (final w in page.warnings)
        if (RegExp('\\b${RegExp.escape(x.id)}\\b').hasMatch(w)) w,
      if (x.kind == SymbolKind.accidental)
        for (final w in page.accidentalWarnings(x))
          if (!s.corrections.issuesOf(x.id).any((i) => i.message == w)) 'Accidental: $w',
      if (x.kind == SymbolKind.barline)
        for (final w in page.barlineWarnings(x))
          if (!s.corrections.issuesOf(x.id).any((i) => i.message == w)) 'Barline: $w',
      if (x.kind == SymbolKind.ledgerLine)
        for (final w in page.ledgerWarnings(x))
          if (!s.corrections.issuesOf(x.id).any((i) => i.message == w)) 'Ledger line: $w',
      if (x.kind == SymbolKind.notehead)
        for (final w in page.ledgerGeometry?.notehead(x.id)?.warnings ?? const <String>[]) 'Staff position: $w',
    ];
    final measure = x.kind == SymbolKind.barline ? null : page.measures?.ofSymbol(x.id);
    Widget link(String id) {
      final other = page.symbol(id);
      return ActionChip(
        key: ValueKey('assoc-$id'),
        avatar: other == null ? null : CircleAvatar(backgroundColor: symbolColor(other.kind), radius: 5),
        label: Text(other == null ? id : '$id ${other.kind.label.toLowerCase()}'),
        visualDensity: VisualDensity.compact,
        onPressed: other == null
            ? null
            : () {
                s.select(id);
                s.centerOn(other.boundsIn(s.primaryView.space));
              },
      );
    }

    return Column(
      key: ValueKey('details-${x.id}'),
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Padding(
          padding: const EdgeInsets.fromLTRB(12, 4, 12, 0),
          child: Row(
            children: [
              CircleAvatar(backgroundColor: symbolColor(x.kind), radius: 7),
              const SizedBox(width: 8),
              Text(x.id, style: theme.textTheme.titleMedium),
              const SizedBox(width: 8),
              Expanded(child: Text('${x.kind.label} · ${x.subtype}', style: theme.textTheme.bodyMedium)),
              IconButton(
                tooltip: 'Centre in view',
                icon: const Icon(Icons.center_focus_strong, size: 18),
                onPressed: () => s.centerOn(x.boundsIn(s.primaryView.space)),
              ),
            ],
          ),
        ),
        if (s.correcting) SymbolEditor(symbol: x, state: s),
        PropertyTable([
          ('Identifier', x.id),
          ('Type', x.typeName),
          ('Class', x.subtype.isEmpty ? '—' : x.subtype),
          ('Status', x.status),
          ('Confidence', x.hasConfidence ? x.confidence.toStringAsFixed(3) : 'none (manual symbol)'),
          ('Detection source', x.provenance),
          ('Verified', x.verified ? 'yes' : 'no'),
          ('Page', '${x.pageIndex + 1}'),
          ('Staff', x.staffIndex < 0 ? 'none' : '${x.staffIndex}'),
          ('Bounds (deskewed)', _r(x.bounds)),
          ('Centre (deskewed)', _p(x.center)),
          ('Bounds (original)', _r(x.originalBounds)),
          ('Centre (original)', _p(x.originalCenter)),
          if (page.restored) ('Source', 'restored from project'),
          if (page.measures != null && x.kind != SymbolKind.barline)
            ('Measure', measure == null
                ? 'unassigned'
                : '${measure.logicalIndex}${x.attributes.containsKey('measure_anchor') ? ' (pinned by the user)' : ''}'),
        ]),
        if (measure != null)
          Padding(
            padding: const EdgeInsets.fromLTRB(12, 0, 12, 4),
            child: ActionChip(
              key: ValueKey('symbol-measure-${measure.id}'),
              label: Text('Inspect measure ${measure.logicalIndex}'),
              visualDensity: VisualDensity.compact,
              onPressed: () => s.selectMeasure(measure.id),
            ),
          ),
        if (x.kind == SymbolKind.accidental) _accidentalTable(x, link),
        if (x.kind == SymbolKind.barline) _barlineTableFor(page, x, link, s),
        if (x.kind == SymbolKind.ledgerLine) _ledgerTableFor(page, x, link),
        if (x.kind == SymbolKind.notehead) _staffPositionTableFor(page, x, link, s),
        if (x.kind == SymbolKind.notehead) PitchInspector(page: page, notehead: x, link: link, state: s),
        if (x.kind == SymbolKind.notehead || x.kind == SymbolKind.rest)
          DurationInspector(page: page, symbol: x, link: link, state: s),
        if (x.kind == SymbolKind.augmentationDot) AugmentationDotInspector(page: page, dot: x, link: link, state: s),
        PropertyTable(
          title: 'Alternative classifications',
          x.alternatives.isEmpty
              ? [('—', 'none reported')]
              : [for (final a in x.alternatives) (a.label, a.confidence.toStringAsFixed(3))],
        ),
        Padding(
          padding: const EdgeInsets.fromLTRB(12, 8, 12, 4),
          child: Text('Associated symbols', style: theme.textTheme.titleSmall?.copyWith(color: theme.colorScheme.primary)),
        ),
        Padding(
          padding: const EdgeInsets.symmetric(horizontal: 12),
          child: associated.isEmpty
              ? Text('None', style: theme.textTheme.bodySmall)
              : Wrap(spacing: 4, runSpacing: 4, children: [for (final id in associated) link(id)]),
        ),
        if (s.correcting)
          RelationshipEditor(symbol: x, state: s)
        else
          PropertyTable(
          title: 'Relationships',
          rels.isEmpty
              ? [('—', 'none')]
              : [
                  for (final r in rels)
                    (
                      r.kind.replaceAll('_', ' → '),
                      '${r.from} → ${r.to} · ${r.confidence.toStringAsFixed(2)}${r.ambiguous ? ' · ambiguous' : ''}'
                    ),
                ],
        ),
        PropertyTable(
          title: 'Attributes (engine)',
          [for (final e in x.attributes.entries) (e.key, e.value == e.value.roundToDouble() ? e.value.toInt().toString() : e.value.toStringAsFixed(3))],
        ),
        PropertyTable(title: 'Recognition warnings', warnings.isEmpty ? [('—', 'none')] : [for (final w in warnings) ('⚠', w)]),
        if (!s.correcting)
          Padding(
            padding: const EdgeInsets.all(12),
            child: Text(
              'Inspection mode is read-only: enter correction mode (Edit ▸ Correction mode, Ctrl+E) to edit symbols.',
              style: theme.textTheme.labelSmall?.copyWith(color: theme.colorScheme.outline),
            ),
          ),
      ],
    );
  }
}
