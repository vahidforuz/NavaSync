// Dialog to enter or edit a key or time signature correction: value,
// display, courtesy/repeated role and association (staff, effective
// measure). The values are sent to the engine, which validates them and
// recomputes the musical context.

import 'package:flutter/material.dart';

import '../models/recognition.dart';
import '../models/signatures.dart';
import '../state/app_state.dart';

/// Shows the dialog; returns the edited values, or null when cancelled.
Future<SignatureEdit?> showSignatureDialog(
  BuildContext context,
  AppState state,
  SignatureEdit initial, {
  required String title,
  String? message,
  bool focusAssociation = false,
}) =>
    showDialog<SignatureEdit>(
      context: context,
      builder: (_) => SignatureDialog(
        state: state,
        initial: initial,
        title: title,
        message: message,
        focusAssociation: focusAssociation,
      ),
    );

class SignatureDialog extends StatefulWidget {
  const SignatureDialog({
    super.key,
    required this.state,
    required this.initial,
    required this.title,
    this.message,
    this.focusAssociation = false,
  });
  final AppState state;
  final SignatureEdit initial;
  final String title;
  final String? message;
  final bool focusAssociation;

  @override
  State<SignatureDialog> createState() => _SignatureDialogState();
}

class _SignatureDialogState extends State<SignatureDialog> {
  late final SignatureEdit e = SignatureEdit(
    isKey: widget.initial.isKey,
    staffIndex: widget.initial.staffIndex,
    bounds: widget.initial.bounds,
    fifths: widget.initial.fifths,
    cancelled: widget.initial.cancelled,
    unknown: widget.initial.unknown,
    display: widget.initial.display,
    numerator: widget.initial.numerator,
    denominator: widget.initial.denominator,
    courtesy: widget.initial.courtesy,
    repeated: widget.initial.repeated,
    effectiveX: widget.initial.effectiveX,
    verified: widget.initial.verified,
  );
  late final TextEditingController num = TextEditingController(text: e.numerator?.toString() ?? '');
  late final TextEditingController den = TextEditingController(text: e.denominator?.toString() ?? '');

  @override
  void dispose() {
    num.dispose();
    den.dispose();
    super.dispose();
  }

  List<Measure> get _measures {
    final staffId = 'staff_${(e.staffIndex + 1).toString().padLeft(3, '0')}';
    return [
      for (final m in widget.state.current?.measures?.measures ?? const <Measure>[])
        if (m.staffIds.contains(staffId)) m,
    ];
  }

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final staves = widget.state.current?.geometry?.staves.length ?? 0;
    final measures = _measures;
    final effectiveMeasure = e.effectiveX == null
        ? null
        : measures.where((m) => (m.left.x - e.effectiveX!).abs() < 2).map((m) => m.id).firstOrNull;
    final problem = e.problem;
    return AlertDialog(
      key: const ValueKey('signature-dialog'),
      title: Text(widget.title),
      content: SizedBox(
        width: 440,
        child: SingleChildScrollView(
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.start,
            mainAxisSize: MainAxisSize.min,
            children: [
              if (widget.message != null)
                Padding(
                  padding: const EdgeInsets.only(bottom: 8),
                  child: Text('Recognition: ${widget.message}', style: theme.textTheme.bodySmall),
                ),
              CheckboxListTile(
                key: const ValueKey('sig-unknown'),
                dense: true,
                contentPadding: EdgeInsets.zero,
                value: e.unknown,
                title: const Text('Unknown value (a signature is here, its value is not known)'),
                onChanged: (v) => setState(() => e.unknown = v ?? false),
              ),
              if (e.isKey) ...[
                DropdownButtonFormField<int>(
                  key: const ValueKey('sig-key'),
                  initialValue: e.unknown ? null : e.fifths,
                  isExpanded: true,
                  decoration: const InputDecoration(labelText: 'Key signature'),
                  items: [
                    for (var f = -7; f <= 7; f++) DropdownMenuItem(value: f, child: Text(keyName(f))),
                  ],
                  onChanged: e.unknown ? null : (v) => setState(() => e.fifths = v),
                ),
                DropdownButtonFormField<int>(
                  key: const ValueKey('sig-cancelled'),
                  initialValue: e.cancelled,
                  decoration: const InputDecoration(labelText: 'Naturals cancelling the previous key'),
                  items: [for (var n = 0; n <= 7; n++) DropdownMenuItem(value: n, child: Text('$n'))],
                  onChanged: (v) => setState(() => e.cancelled = v ?? 0),
                ),
              ] else ...[
                const SizedBox(height: 4),
                SegmentedButton<String>(
                  key: const ValueKey('sig-display'),
                  showSelectedIcon: false,
                  segments: const [
                    ButtonSegment(value: 'numeric', label: Text('Numeric')),
                    ButtonSegment(value: 'common', label: Text('Common (C)')),
                    ButtonSegment(value: 'cut', label: Text('Cut (¢)')),
                  ],
                  selected: {e.display},
                  onSelectionChanged: (v) => setState(() {
                    e.display = v.first;
                    if (e.display == 'common') {
                      num.text = '4';
                      den.text = '4';
                    } else if (e.display == 'cut') {
                      num.text = '2';
                      den.text = '2';
                    }
                    e.numerator = int.tryParse(num.text);
                    e.denominator = int.tryParse(den.text);
                  }),
                ),
                Row(
                  children: [
                    Expanded(
                      child: TextField(
                        key: const ValueKey('sig-numerator'),
                        controller: num,
                        enabled: !e.unknown,
                        keyboardType: TextInputType.number,
                        decoration: const InputDecoration(labelText: 'Numerator'),
                        onChanged: (v) => setState(() => e.numerator = int.tryParse(v)),
                      ),
                    ),
                    const SizedBox(width: 12),
                    Expanded(
                      child: TextField(
                        key: const ValueKey('sig-denominator'),
                        controller: den,
                        enabled: !e.unknown,
                        keyboardType: TextInputType.number,
                        decoration: const InputDecoration(labelText: 'Denominator'),
                        onChanged: (v) => setState(() => e.denominator = int.tryParse(v)),
                      ),
                    ),
                  ],
                ),
                Padding(
                  padding: const EdgeInsets.only(top: 4),
                  child: Text(
                    'A value that is not a usual meter (e.g. a denominator that is not a power of two) is kept as '
                    'entered and reported as unsupported.',
                    style: theme.textTheme.bodySmall?.copyWith(color: theme.colorScheme.outline),
                  ),
                ),
              ],
              const Divider(height: 24),
              Text('Role and association', style: theme.textTheme.labelLarge),
              Row(
                children: [
                  Expanded(
                    child: CheckboxListTile(
                      key: const ValueKey('sig-courtesy'),
                      dense: true,
                      contentPadding: EdgeInsets.zero,
                      value: e.courtesy,
                      title: const Text('Courtesy'),
                      onChanged: (v) => setState(() {
                        e.courtesy = v ?? false;
                        if (e.courtesy) e.repeated = false;
                      }),
                    ),
                  ),
                  Expanded(
                    child: CheckboxListTile(
                      key: const ValueKey('sig-repeated'),
                      dense: true,
                      contentPadding: EdgeInsets.zero,
                      value: e.repeated,
                      title: const Text('Repeated (no change)'),
                      onChanged: (v) => setState(() {
                        e.repeated = v ?? false;
                        if (e.repeated) e.courtesy = false;
                      }),
                    ),
                  ),
                ],
              ),
              DropdownButtonFormField<int>(
                key: const ValueKey('sig-staff'),
                initialValue: e.staffIndex >= 0 && e.staffIndex < staves ? e.staffIndex : null,
                autofocus: widget.focusAssociation,
                decoration: const InputDecoration(labelText: 'Staff'),
                items: [for (var i = 0; i < staves; i++) DropdownMenuItem(value: i, child: Text('Staff ${i + 1}'))],
                onChanged: (v) => setState(() {
                  e.staffIndex = v ?? -1;
                  e.effectiveX = null;
                }),
              ),
              DropdownButtonFormField<String?>(
                key: const ValueKey('sig-effective'),
                initialValue: effectiveMeasure,
                isExpanded: true,
                decoration: const InputDecoration(labelText: 'Takes effect'),
                items: [
                  const DropdownMenuItem<String?>(value: null, child: Text('Where it is written (default)')),
                  for (final m in measures)
                    DropdownMenuItem<String?>(
                      value: m.id,
                      child: Text('From the start of measure ${m.displayedNumber ?? m.logicalIndex}'),
                    ),
                ],
                onChanged: (id) => setState(() {
                  final m = measures.where((x) => x.id == id).firstOrNull;
                  e.effectiveX = m?.left.x;
                }),
              ),
              CheckboxListTile(
                key: const ValueKey('sig-verified'),
                dense: true,
                contentPadding: EdgeInsets.zero,
                value: e.verified,
                title: const Text('Mark as verified'),
                onChanged: (v) => setState(() => e.verified = v ?? false),
              ),
              if (problem != null)
                Text(problem, style: theme.textTheme.bodySmall?.copyWith(color: theme.colorScheme.error)),
            ],
          ),
        ),
      ),
      actions: [
        TextButton(
          key: const ValueKey('sig-cancel'),
          onPressed: () => Navigator.pop(context),
          child: const Text('Cancel'),
        ),
        FilledButton(
          key: const ValueKey('sig-save'),
          onPressed: problem == null ? () => Navigator.pop(context, e) : null,
          child: const Text('Save'),
        ),
      ],
    );
  }
}

/// Edits the selected signature occurrence (value, or its association).
Future<void> editSelectedSignature(BuildContext context, AppState s, {bool association = false}) async {
  final id = s.selectedSignature;
  final k = s.selectedKey, t = s.selectedTime;
  if (id == null || (k == null && t == null)) return;
  final initial = k != null ? SignatureEdit.ofKey(k) : SignatureEdit.ofTime(t!);
  final what = k != null ? 'key' : 'time';
  final result = await showSignatureDialog(context, s, initial,
      title: association ? 'Correct the association of $what signature $id' : 'Edit $what signature $id',
      focusAssociation: association);
  if (result != null) s.editSignature(id, result);
}

/// Deletes the selected signature after confirmation (or restores a deleted
/// one).
Future<void> deleteSelectedSignature(BuildContext context, AppState s) async {
  final id = s.selectedSignature;
  if (id == null) return;
  if (s.selectedDeleted != null) {
    s.restoreDeletedSignature(id);
    return;
  }
  final yes = await showDialog<bool>(
    context: context,
    builder: (c) => AlertDialog(
      title: Text('Delete signature $id?'),
      content: const Text(
          'The recognition record is deleted (the image is not changed). It stays deleted when the page is '
          'processed again; the deletion can be undone.'),
      actions: [
        TextButton(key: const ValueKey('sig-delete-no'), onPressed: () => Navigator.pop(c, false), child: const Text('Cancel')),
        FilledButton(key: const ValueKey('sig-delete-yes'), onPressed: () => Navigator.pop(c, true), child: const Text('Delete')),
      ],
    ),
  );
  if (yes ?? false) s.deleteSignature(id);
}
