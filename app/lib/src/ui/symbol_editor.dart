// Inspector editing of recognised symbols (correction mode). Every change is
// sent to the engine as one transaction; the form shows the engine's state.

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../models/recognition.dart';
import '../state/app_state.dart';
import '../state/correction.dart';

/// Editable properties of one symbol: class, staff, box (processed page)
/// and verification, with Apply / Cancel / Mark verified / Delete / Reset.
class SymbolEditor extends StatefulWidget {
  const SymbolEditor({super.key, required this.symbol, required this.state});
  final RecognizedSymbol symbol;
  final AppState state;

  @override
  State<SymbolEditor> createState() => _SymbolEditorState();
}

class _SymbolEditorState extends State<SymbolEditor> {
  late String _subtype;
  late int? _staff;
  late bool _verified;
  // Accidentals: preliminary context (0 local, 1 key signature, 2 unknown)
  // and the courtesy flag.
  late int _context;
  late bool _courtesy;
  // Barlines: staves spanned. Other symbols: the measure they are pinned to
  // (null: assigned automatically).
  late int _firstStaff, _lastStaff;
  late String? _pin;
  final _x = TextEditingController(), _y = TextEditingController();
  final _w = TextEditingController(), _h = TextEditingController();
  String? _error;

  @override
  void initState() {
    super.initState();
    _load();
  }

  @override
  void didUpdateWidget(SymbolEditor old) {
    super.didUpdateWidget(old);
    // Another symbol, or the engine changed this one (undo, drag, menu).
    final a = old.symbol, b = widget.symbol;
    if (a.id != b.id || a.subtype != b.subtype || a.staffIndex != b.staffIndex || a.bounds != b.bounds || a.verified != b.verified ||
        a.attributes['context'] != b.attributes['context'] || a.attributes['courtesy'] != b.attributes['courtesy'] ||
        a.attributes['first_staff'] != b.attributes['first_staff'] || a.attributes['last_staff'] != b.attributes['last_staff'] ||
        a.attributes['measure_anchor'] != b.attributes['measure_anchor']) {
      _load();
    }
  }

  @override
  void dispose() {
    for (final c in [_x, _y, _w, _h]) {
      c.dispose();
    }
    super.dispose();
  }

  void _load() {
    final x = widget.symbol;
    _subtype = x.subtype;
    _staff = x.staffIndex < 0 ? null : x.staffIndex;
    _verified = x.verified;
    _context = (x.attributes['context'] ?? 0).round();
    _courtesy = (x.attributes['courtesy'] ?? 0) != 0;
    _firstStaff = x.firstStaff;
    _lastStaff = x.lastStaff;
    _pin = _pinnedMeasure;
    _x.text = '${x.bounds.left.round()}';
    _y.text = '${x.bounds.top.round()}';
    _w.text = '${x.bounds.width.round()}';
    _h.text = '${x.bounds.height.round()}';
    _error = null;
  }

  Rect? get _bounds {
    final v = [for (final c in [_x, _y, _w, _h]) double.tryParse(c.text.trim())];
    if (v.any((e) => e == null) || v[2]! <= 0 || v[3]! <= 0) return null;
    return Rect.fromLTWH(v[0]!, v[1]!, v[2]!, v[3]!);
  }

  bool get _boundsChanged {
    final b = _bounds, o = widget.symbol.bounds;
    return b != null &&
        (b.left.round() != o.left.round() ||
            b.top.round() != o.top.round() ||
            b.width.round() != o.width.round() ||
            b.height.round() != o.height.round());
  }

  bool get _dirty {
    final x = widget.symbol;
    return _subtype != x.subtype ||
        _staff != (x.staffIndex < 0 ? null : x.staffIndex) ||
        _verified != x.verified ||
        _accidentalChanges.isNotEmpty ||
        _barlineChanges.isNotEmpty ||
        _boundsChanged;
  }

  /// The measure the symbol is pinned to (attribute measure_anchor).
  String? get _pinnedMeasure {
    final x = widget.symbol;
    final anchor = x.attributes['measure_anchor'];
    if (anchor == null) return null;
    return widget.state.current?.measures?.ofSymbol(x.id)?.id;
  }

  Map<String, double?> get _barlineChanges {
    final x = widget.symbol;
    final out = <String, double?>{};
    if (x.kind == SymbolKind.barline) {
      if (_firstStaff != x.firstStaff || _lastStaff != x.lastStaff) {
        out['first_staff'] = _firstStaff.toDouble();
        out['last_staff'] = _lastStaff.toDouble();
      }
    } else if (_pin != _pinnedMeasure) {
      final m = _pin == null ? null : widget.state.current?.measures?.byId(_pin!);
      out['measure_anchor'] = m == null ? null : (m.left.xRight + m.right.xLeft) / 2;
    }
    return out;
  }

  Map<String, double> get _accidentalChanges {
    final x = widget.symbol;
    if (x.kind != SymbolKind.accidental) return const {};
    return {
      if (_context != (x.attributes['context'] ?? 0).round()) 'context': _context.toDouble(),
      if (_courtesy != ((x.attributes['courtesy'] ?? 0) != 0)) 'courtesy': _courtesy ? 1 : 0,
    };
  }

  void _apply() {
    final x = widget.symbol;
    if (_bounds == null) {
      setState(() => _error = 'The box needs numbers, with a positive width and height.');
      return;
    }
    final ok = widget.state.editSymbol(
      x.id,
      subtype: _subtype != x.subtype ? _subtype : null,
      setStaff: _staff != (x.staffIndex < 0 ? null : x.staffIndex),
      staff: _staff,
      bounds: _boundsChanged ? _bounds : null,
      verified: _verified != x.verified ? _verified : null,
      attributes: {..._accidentalChanges, ..._barlineChanges},
    );
    setState(() => _error = ok ? null : widget.state.correctionMessage);
  }

  @override
  Widget build(BuildContext context) {
    final s = widget.state;
    final x = widget.symbol;
    final theme = Theme.of(context);
    final staves = s.current?.geometry?.staves.length ?? 0;
    final subtypes = {...subtypesOf(x.kind), x.subtype}.where((t) => t.isNotEmpty).toList();
    final editable = s.canCorrect;
    Widget field(String key, String label, TextEditingController c) => Expanded(
          child: Padding(
            padding: const EdgeInsets.only(right: 4),
            child: TextField(
              key: ValueKey('edit-$key'),
              controller: c,
              enabled: editable,
              decoration: InputDecoration(labelText: label, isDense: true, border: const OutlineInputBorder()),
              style: theme.textTheme.bodySmall,
              keyboardType: TextInputType.number,
              inputFormatters: [FilteringTextInputFormatter.allow(RegExp(r'[0-9.\-]'))],
              onChanged: (_) => setState(() {}),
              onSubmitted: (_) => _apply(),
            ),
          ),
        );
    Widget row(String label, Widget child) => Padding(
          padding: const EdgeInsets.symmetric(vertical: 2),
          child: Row(children: [
            SizedBox(width: 92, child: Text(label, style: theme.textTheme.bodySmall?.copyWith(color: theme.colorScheme.outline))),
            Expanded(child: child),
          ]),
        );
    return Container(
      key: const ValueKey('symbol-editor'),
      margin: const EdgeInsets.fromLTRB(8, 4, 8, 4),
      padding: const EdgeInsets.fromLTRB(10, 6, 10, 6),
      decoration: BoxDecoration(
        border: Border.all(color: theme.colorScheme.outlineVariant),
        borderRadius: BorderRadius.circular(6),
      ),
      child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
        Text('Edit (correction mode)', style: theme.textTheme.titleSmall?.copyWith(color: theme.colorScheme.primary)),
        if (!editable)
          Text(s.cannotCorrectReason ?? '', style: theme.textTheme.bodySmall?.copyWith(color: theme.colorScheme.error)),
        row(
          'Classification',
          DropdownButton<String>(
            key: const ValueKey('edit-subtype'),
            isDense: true,
            isExpanded: true,
            value: _subtype,
            items: [for (final t in subtypes) DropdownMenuItem(value: t, child: Text(t))],
            onChanged: editable ? (v) => setState(() => _subtype = v ?? _subtype) : null,
          ),
        ),
        row(
          'Staff',
          DropdownButton<int?>(
            key: const ValueKey('edit-staff'),
            isDense: true,
            isExpanded: true,
            value: _staff,
            items: [
              const DropdownMenuItem<int?>(value: null, child: Text('none')),
              for (var i = 0; i < staves; i++) DropdownMenuItem<int?>(value: i, child: Text('staff $i')),
            ],
            onChanged: editable ? (v) => setState(() => _staff = v) : null,
          ),
        ),
        if (x.kind == SymbolKind.accidental) ...[
          row(
            'Context',
            DropdownButton<int>(
              key: const ValueKey('edit-accidental-context'),
              isDense: true,
              isExpanded: true,
              value: _context.clamp(0, 2),
              items: [for (final c in AccidentalContext.values) DropdownMenuItem(value: c.code, child: Text(c.label))],
              onChanged: editable ? (v) => setState(() => _context = v ?? _context) : null,
            ),
          ),
          CheckboxListTile(
            key: const ValueKey('edit-accidental-courtesy'),
            dense: true,
            contentPadding: EdgeInsets.zero,
            controlAffinity: ListTileControlAffinity.leading,
            title: const Text('Courtesy (cautionary) accidental'),
            value: _courtesy,
            onChanged: editable ? (v) => setState(() => _courtesy = v ?? false) : null,
          ),
        ],
        if (x.kind == SymbolKind.barline && staves > 0) ...[
          row(
            'First staff',
            DropdownButton<int>(
              key: const ValueKey('edit-barline-first-staff'),
              isDense: true,
              isExpanded: true,
              value: _firstStaff.clamp(0, staves - 1),
              items: [for (var i = 0; i < staves; i++) DropdownMenuItem(value: i, child: Text('staff $i'))],
              onChanged: editable
                  ? (v) => setState(() {
                        _firstStaff = v ?? _firstStaff;
                        if (_lastStaff < _firstStaff) _lastStaff = _firstStaff;
                      })
                  : null,
            ),
          ),
          row(
            'Last staff',
            DropdownButton<int>(
              key: const ValueKey('edit-barline-last-staff'),
              isDense: true,
              isExpanded: true,
              value: _lastStaff.clamp(0, staves - 1),
              items: [for (var i = 0; i < staves; i++) DropdownMenuItem(value: i, child: Text('staff $i'))],
              onChanged: editable
                  ? (v) => setState(() {
                        _lastStaff = v ?? _lastStaff;
                        if (_firstStaff > _lastStaff) _firstStaff = _lastStaff;
                      })
                  : null,
            ),
          ),
        ],
        if (x.kind != SymbolKind.barline && x.kind != SymbolKind.repeatDot && (s.current?.measures?.measures.isNotEmpty ?? false))
          row(
            'Measure',
            DropdownButton<String?>(
              key: const ValueKey('edit-measure'),
              isDense: true,
              isExpanded: true,
              value: _pin,
              items: [
                const DropdownMenuItem<String?>(value: null, child: Text('automatic (by position and links)')),
                for (final m in s.current!.measures!.measures)
                  DropdownMenuItem<String?>(value: m.id, child: Text('pin to measure ${m.logicalIndex} (${m.id})')),
              ],
              onChanged: editable ? (v) => setState(() => _pin = v) : null,
            ),
          ),
        const SizedBox(height: 6),
        Text('Box on the processed (deskewed) page, pixels', style: theme.textTheme.labelSmall),
        const SizedBox(height: 4),
        Row(children: [field('x', 'x', _x), field('y', 'y', _y), field('w', 'width', _w), field('h', 'height', _h)]),
        CheckboxListTile(
          key: const ValueKey('edit-verified'),
          dense: true,
          contentPadding: EdgeInsets.zero,
          controlAffinity: ListTileControlAffinity.leading,
          title: const Text('Verified by the user'),
          value: _verified,
          onChanged: editable ? (v) => setState(() => _verified = v ?? false) : null,
        ),
        if (_error != null)
          Text(_error!, key: const ValueKey('edit-error'), style: theme.textTheme.bodySmall?.copyWith(color: theme.colorScheme.error)),
        Wrap(spacing: 6, runSpacing: 4, children: [
          FilledButton(
            key: const ValueKey('edit-apply'),
            onPressed: editable && _dirty ? _apply : null,
            child: const Text('Apply'),
          ),
          OutlinedButton(
            key: const ValueKey('edit-cancel'),
            onPressed: _dirty ? () => setState(_load) : null,
            child: const Text('Cancel'),
          ),
          OutlinedButton.icon(
            key: const ValueKey('edit-verify'),
            onPressed: editable ? () => s.setVerified([x.id], !x.verified) : null,
            icon: Icon(x.verified ? Icons.remove_done : Icons.done_all, size: 16),
            label: Text(x.verified ? 'Unmark verified' : 'Mark verified'),
          ),
          OutlinedButton.icon(
            key: const ValueKey('edit-reset'),
            onPressed: editable && s.canReset(x) ? () => s.resetToAutomatic([x.id]) : null,
            icon: const Icon(Icons.restore, size: 16),
            label: const Text('Reset to automatic'),
          ),
          OutlinedButton.icon(
            key: const ValueKey('edit-delete'),
            style: OutlinedButton.styleFrom(foregroundColor: theme.colorScheme.error),
            onPressed: editable ? () => s.deleteSymbols([x.id]) : null,
            icon: const Icon(Icons.delete_outline, size: 16),
            label: const Text('Delete'),
          ),
        ]),
      ]),
    );
  }
}

/// Actions on several selected symbols (correction mode).
class SelectionActions extends StatelessWidget {
  const SelectionActions({super.key, required this.symbols, required this.state});
  final List<RecognizedSymbol> symbols;
  final AppState state;

  @override
  Widget build(BuildContext context) {
    final s = state;
    final ids = [for (final x in symbols) x.id];
    final editable = s.canCorrect;
    final kinds = {for (final x in symbols) x.kind};
    final allVerified = symbols.every((x) => x.verified);
    final staves = s.current?.geometry?.staves.length ?? 0;
    return Padding(
      key: const ValueKey('selection-actions'),
      padding: const EdgeInsets.fromLTRB(12, 4, 12, 4),
      child: Wrap(spacing: 6, runSpacing: 4, crossAxisAlignment: WrapCrossAlignment.center, children: [
        OutlinedButton.icon(
          key: const ValueKey('bulk-verify'),
          onPressed: editable ? () => s.setVerified(ids, !allVerified) : null,
          icon: Icon(allVerified ? Icons.remove_done : Icons.done_all, size: 16),
          label: Text(allVerified ? 'Unmark verified' : 'Mark verified'),
        ),
        OutlinedButton.icon(
          key: const ValueKey('bulk-reset'),
          onPressed: editable && symbols.any(s.canReset) ? () => s.resetToAutomatic(ids) : null,
          icon: const Icon(Icons.restore, size: 16),
          label: const Text('Reset to automatic'),
        ),
        OutlinedButton.icon(
          key: const ValueKey('bulk-delete'),
          onPressed: editable ? () => s.deleteSymbols(ids) : null,
          icon: const Icon(Icons.delete_outline, size: 16),
          label: Text('Delete ${ids.length}'),
        ),
        SizedBox(
          width: 190,
          child: DropdownButton<int>(
          key: const ValueKey('bulk-staff'),
          hint: const Text('Assign to staff', overflow: TextOverflow.ellipsis),
          isExpanded: true,
          isDense: true,
          value: null,
          items: [
            const DropdownMenuItem(value: -1, child: Text('no staff')),
            for (var i = 0; i < staves; i++) DropdownMenuItem(value: i, child: Text('staff $i')),
          ],
          onChanged: editable ? (v) => v == null ? null : s.assignStaff(ids, v < 0 ? null : v) : null,
        )),
        if (kinds.length == 1 && subtypesOf(kinds.single).isNotEmpty)
          SizedBox(
            width: 190,
            child: DropdownButton<String>(
            key: const ValueKey('bulk-class'),
            hint: const Text('Change classification', overflow: TextOverflow.ellipsis),
            isExpanded: true,
            isDense: true,
            value: null,
            items: [for (final t in subtypesOf(kinds.single)) DropdownMenuItem(value: t, child: Text(t))],
            onChanged: editable ? (v) => v == null ? null : s.changeClass(ids, v) : null,
          )),
      ]),
    );
  }
}

/// Relationships of one symbol in correction mode: remove one, keep one of
/// several ambiguous candidates, and the engine's suggestions.
class RelationshipEditor extends StatelessWidget {
  const RelationshipEditor({super.key, required this.symbol, required this.state});
  final RecognizedSymbol symbol;
  final AppState state;

  @override
  Widget build(BuildContext context) {
    final s = state;
    final x = symbol;
    final theme = Theme.of(context);
    final pr = s.current!;
    final rels = pr.relationshipsOf(x.id);
    final editable = s.canCorrect;
    final sugg = s.linkSuggestions?.id == x.id ? s.linkSuggestions : null;
    final unresolved = [
      for (final i in s.corrections.issuesOf(x.id))
        if (CorrectionInfo.relationshipCodes.contains(i.code)) i
    ];
    String label(String id) {
      final o = pr.symbol(id);
      return o == null ? id : '$id ${o.kind.label.toLowerCase()}';
    }

    return Padding(
      key: const ValueKey('relationship-editor'),
      padding: const EdgeInsets.fromLTRB(12, 8, 8, 4),
      child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
        Text('Relationships', style: theme.textTheme.titleSmall?.copyWith(color: theme.colorScheme.primary)),
        if (rels.isEmpty) Text('None', style: theme.textTheme.bodySmall),
        for (final r in rels)
          Builder(builder: (context) {
            final other = r.from == x.id ? r.to : r.from;
            return Row(children: [
              Expanded(
                child: InkWell(
                  onTap: () => s.setHovered(other),
                  child: Text(
                    '${r.kind.replaceAll('_', '–')} · ${r.from == x.id ? '→' : '←'} ${label(other)}'
                    '${r.ambiguous ? ' · ambiguous' : ''}',
                    style: theme.textTheme.bodySmall?.copyWith(
                        color: r.ambiguous ? CorrectionStatus.lowConfidence.color : null),
                  ),
                ),
              ),
              if (r.ambiguous)
                TextButton(
                  key: ValueKey('rel-keep-$other'),
                  onPressed: editable ? () => s.resolveRelationship(r.from, r.to, r.kind) : null,
                  child: const Text('Keep this one'),
                ),
              IconButton(
                key: ValueKey('rel-remove-$other'),
                tooltip: 'Remove this relationship',
                visualDensity: VisualDensity.compact,
                icon: const Icon(Icons.link_off, size: 16),
                onPressed: editable ? () => s.unlinkSymbols(r.from, r.to) : null,
              ),
            ]);
          }),
        if (unresolved.isNotEmpty) ...[
          const SizedBox(height: 4),
          for (final i in unresolved)
            Text('Unresolved: ${i.message}',
                style: theme.textTheme.bodySmall?.copyWith(color: OverlayColors.unresolved)),
        ],
        const SizedBox(height: 4),
        OutlinedButton.icon(
          key: const ValueKey('rel-suggest'),
          onPressed: editable ? () => s.suggestLinks(x.id) : null,
          icon: const Icon(Icons.auto_fix_high, size: 16),
          label: const Text('Suggest relationships'),
        ),
        if (sugg != null) ...[
          if (sugg.links.isEmpty)
            Text('No geometric candidate found.', key: const ValueKey('sugg-none'), style: theme.textTheme.bodySmall),
          for (final l in sugg.links)
            Row(children: [
              Expanded(
                child: Text('${l.kind.replaceAll('_', '–')} with ${label(l.other)} — ${l.reason}',
                    style: theme.textTheme.bodySmall),
              ),
              TextButton(
                key: ValueKey('sugg-link-${l.other}'),
                onPressed: editable ? () => s.acceptSuggestion(x.id, l) : null,
                child: const Text('Link'),
              ),
            ]),
          if (sugg.staffIndex >= 0 && sugg.staffIndex != x.staffIndex)
            Row(children: [
              Expanded(child: Text('Nearest staff: ${sugg.staffIndex}', style: theme.textTheme.bodySmall)),
              TextButton(
                key: const ValueKey('sugg-staff'),
                onPressed: editable ? () => s.assignStaff([x.id], sugg.staffIndex) : null,
                child: const Text('Assign'),
              ),
            ]),
        ],
      ]),
    );
  }
}

/// Validation of the page's (corrected) symbol graph: click an issue to
/// select its symbols.
class ValidationList extends StatelessWidget {
  const ValidationList({super.key, required this.state});
  final AppState state;

  @override
  Widget build(BuildContext context) {
    final s = state;
    final theme = Theme.of(context);
    final issues = s.corrections.issues;
    final errors = issues.where((i) => i.isError).length;
    return Column(
      key: const ValueKey('validation-list'),
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Padding(
          padding: const EdgeInsets.fromLTRB(12, 8, 12, 4),
          child: Text(
            'Validation: $errors error(s), ${issues.length - errors} warning(s)',
            style: theme.textTheme.titleSmall?.copyWith(color: theme.colorScheme.primary),
          ),
        ),
        for (final (n, i) in issues.take(300).indexed)
          ListTile(
            key: ValueKey('issue-$n'),
            dense: true,
            visualDensity: VisualDensity.compact,
            leading: Icon(i.isError ? Icons.error_outline : Icons.warning_amber,
                size: 18, color: i.isError ? theme.colorScheme.error : OverlayColors.unresolved),
            title: Text(i.message, style: theme.textTheme.bodySmall),
            onTap: () {
              final ids = [for (final id in i.symbols) if (s.current?.symbol(id) != null) id];
              if (ids.isEmpty) return;
              s.selectMany(ids);
              s.centerOn(s.current!.symbol(ids.first)!.boundsIn(s.primaryView.space));
            },
          ),
        if (issues.length > 300)
          Padding(padding: const EdgeInsets.all(8), child: Text('… and ${issues.length - 300} more')),
      ],
    );
  }
}

/// Colours shared by the correction widgets.
abstract final class OverlayColors {
  static const unresolved = Color(0xFF8E24AA);
}
