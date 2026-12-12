// Read-only symbol inspector: filters, selection tools, low-confidence
// navigation and the engine's data for the selected symbols. The engine has
// no persistent correction API, so nothing here edits recognition results.

import 'package:flutter/material.dart';

import '../models/recognition.dart';
import '../state/app_state.dart';
import 'app_scope.dart';
import 'right_sidebar.dart';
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
        if (selected.isEmpty && s.correcting)
          ValidationList(state: s)
        else if (selected.isEmpty)
          Padding(
            padding: const EdgeInsets.all(12),
            child: Text('Click a symbol to inspect it. Ctrl+click toggles, Shift+click adds; use the selection '
                'tool to drag a rectangle.', style: theme.textTheme.bodySmall),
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
    final kinds = {for (final x in page.symbols) x.kind}.toList()..sort((a, b) => a.index.compareTo(b.index));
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
                  label: Text('${k.label} ${page.symbols.where((x) => x.kind == k).length}'),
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
    ];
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
        ]),
        if (x.kind == SymbolKind.accidental) _accidentalTable(x, link),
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
