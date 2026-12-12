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
    if (a.id != b.id || a.subtype != b.subtype || a.staffIndex != b.staffIndex || a.bounds != b.bounds || a.verified != b.verified) {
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
        _boundsChanged;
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
