// Inspector of key/time signatures (step 13) and of the musical context of
// a measure. Everything shown comes from the engine (navasync.key_signatures,
// time_signatures and musical_context); nothing is interpreted here.

import 'package:flutter/material.dart';

import '../models/pipeline.dart';
import '../models/recognition.dart';
import '../models/signatures.dart';
import '../state/app_state.dart';
import 'right_sidebar.dart';
import 'signature_dialog.dart';
import 'theme.dart';

String _provenance(String p) => switch (p) {
      'manual' => 'manual (corrected or added by the user)',
      'verified' => 'verified by the user',
      _ => 'automatic',
    };

String _box(Rect? r) =>
    r == null ? '—' : '${r.left.round()}, ${r.top.round()} · ${r.width.round()} × ${r.height.round()}';

/// Properties and actions of the selected signature.
class SignatureDetails extends StatelessWidget {
  const SignatureDetails({super.key, required this.state});
  final AppState state;

  @override
  Widget build(BuildContext context) {
    final s = state;
    final theme = Theme.of(context);
    final k = s.selectedKey, t = s.selectedTime, d = s.selectedDeleted;
    final id = s.selectedSignature ?? '';
    final List<(String, String)> rows;
    final List<String> warnings;
    final String title;
    final Color color;
    if (k != null) {
      title = 'Key signature $id';
      color = keyOccurrenceColor;
      rows = [
        ('Value', keyValueText(k)),
        ('Fifths', k.fifths?.toString() ?? 'unknown'),
        if (k.alterations.isNotEmpty) ('Alterations', k.alterations.entries.map((e) => '${e.key}${e.value > 0 ? '♯' : '♭'}').join(' ')),
        ('Mode', 'not determined (major or minor cannot be told from the key signature alone)'),
        ('Status', k.status),
        ('Role', k.role),
        ('Implicit', k.implicit ? 'yes (no accidentals written)' : 'no'),
        ('Cancellation naturals', '${k.cancelled}'),
        ('Clef used', k.clef.isEmpty ? 'none recognised' : k.clef),
        ('Anchor', k.anchor),
        ('Score', k.score.toStringAsFixed(3)),
        ('Provenance', _provenance(k.provenance)),
        ('Verified', k.userConfirmed ? 'yes' : 'no'),
        if (k.correctionId != null) ('Correction', k.correctionId!),
        if (k.replaces.isNotEmpty) ('Replaces', k.replaces.join(', ')),
        ('Staff', k.staffId),
        ('System', k.systemId),
        ('Measure', k.measureId ?? '—'),
        if (k.effectiveX != null) ('Takes effect at x', k.effectiveX!.toStringAsFixed(0)),
        ('Bounds (processed)', _box(k.bounds)),
        ('Bounds (original)', _box(k.originalBounds)),
        ('Members', k.members.isEmpty ? '—' : k.members.join(', ')),
        if (k.cancellations.isNotEmpty) ('Naturals', k.cancellations.join(', ')),
        if (k.alternatives.isNotEmpty)
          ('Alternatives', k.alternatives.map((a) => '${keyText(a.fifths)} (${a.score.toStringAsFixed(2)})').join(', ')),
      ];
      warnings = k.warnings;
    } else if (t != null) {
      title = 'Time signature $id';
      color = timeOccurrenceColor;
      rows = [
        ('Value', timeText(t.displayType, t.numerator, t.denominator)),
        if (t.enteredNumerator != null)
          ('Entered value', '${t.enteredNumerator}/${t.enteredDenominator} (not a supported meter)'),
        ('Display', t.displayType),
        ('Status', t.status),
        ('Role', t.role),
        ('Score', t.score.toStringAsFixed(3)),
        ('Provenance', _provenance(t.provenance)),
        ('Verified', t.verified ? 'yes' : 'no'),
        if (t.correctionId != null) ('Correction', t.correctionId!),
        if (t.replaces.isNotEmpty) ('Replaces', t.replaces.join(', ')),
        ('Staff', t.staffId),
        ('System', t.systemId),
        ('Measure', t.measureId == null ? '—' : '${t.measureId} (number ${t.measureIndex})'),
        if (t.effectiveX != null) ('Takes effect at x', t.effectiveX!.toStringAsFixed(0)),
        ('Bounds (processed)', _box(t.bounds)),
        ('Bounds (original)', _box(t.originalBounds)),
        if (t.alternatives.isNotEmpty)
          ('Alternatives',
              t.alternatives.map((a) => '${a.numerator}/${a.denominator} (${a.score.toStringAsFixed(2)})').join(', ')),
        if (t.conflicts.isNotEmpty) ('Overlapping symbols', t.conflicts.join(', ')),
      ];
      warnings = t.warnings;
    } else if (d != null) {
      title = 'Deleted ${d.isKey ? 'key' : 'time'} signature';
      color = deletedSignatureColor;
      rows = [
        ('Correction', d.correctionId),
        ('Staff', d.staffId),
        ('Suppresses', d.replaces.isEmpty ? 'nothing detected here now' : d.replaces.join(', ')),
        ('Bounds (processed)', _box(d.bounds)),
      ];
      warnings = const [];
    } else {
      return const SizedBox.shrink();
    }
    // Where it takes effect, as resolved by the engine (context changes).
    final page = s.current?.pageIndex ?? 0;
    final changes = [
      for (final c in s.currentSignatures?.changes ?? const <MusicalContextChange>[])
        if (c.occurrenceId == 'P${page + 1}:$id') c
    ];
    if (changes.isNotEmpty) {
      rows.add(('Effective position',
          changes.map((c) => 'x ${c.effectiveX.toStringAsFixed(0)} (${c.applied ? 'applied' : 'not applied'}, ${c.role})').join('; ')));
    }
    final editable = s.canCorrect;
    return Column(
      key: ValueKey('signature-details-$id'),
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Padding(
          padding: const EdgeInsets.fromLTRB(12, 4, 12, 0),
          child: Row(children: [
            CircleAvatar(backgroundColor: color, radius: 7),
            const SizedBox(width: 8),
            Expanded(child: Text(title, style: theme.textTheme.titleMedium)),
            IconButton(
              tooltip: 'Centre in view',
              icon: const Icon(Icons.center_focus_strong, size: 18),
              onPressed: () {
                final r = s.primaryView.space == CoordinateSpace.original
                    ? (k?.originalBounds ?? t?.originalBounds ?? d?.originalBounds)
                    : (k?.bounds ?? t?.bounds ?? d?.bounds);
                if (r != null) s.centerOn(r);
              },
            ),
            IconButton(
              key: const ValueKey('signature-close'),
              tooltip: 'Close',
              icon: const Icon(Icons.close, size: 18),
              onPressed: () => s.selectSignature(null),
            ),
          ]),
        ),
        PropertyTable(rows),
        PropertyTable(title: 'Warnings', warnings.isEmpty ? [('—', 'none')] : [for (final w in warnings) ('⚠', w)]),
        Padding(
          padding: const EdgeInsets.fromLTRB(12, 0, 12, 8),
          child: editable
              ? Wrap(spacing: 4, runSpacing: 4, children: [
                  if (d == null) ...[
                    OutlinedButton.icon(
                      key: const ValueKey('insp-sig-edit'),
                      onPressed: () => editSelectedSignature(context, s),
                      icon: const Icon(Icons.edit_outlined, size: 16),
                      label: const Text('Edit'),
                    ),
                    OutlinedButton.icon(
                      key: const ValueKey('insp-sig-verify'),
                      onPressed: () => s.verifySignature(id),
                      icon: const Icon(Icons.verified_outlined, size: 16),
                      label: const Text('Verify'),
                    ),
                    OutlinedButton.icon(
                      key: const ValueKey('insp-sig-association'),
                      onPressed: () => editSelectedSignature(context, s, association: true),
                      icon: const Icon(Icons.account_tree_outlined, size: 16),
                      label: const Text('Association'),
                    ),
                  ],
                  OutlinedButton.icon(
                    key: const ValueKey('insp-sig-delete'),
                    onPressed: () => deleteSelectedSignature(context, s),
                    icon: Icon(d == null ? Icons.delete_outline : Icons.restore_from_trash_outlined, size: 16),
                    label: Text(d == null ? 'Delete' : 'Restore'),
                  ),
                ])
              : Text(
                  s.correcting
                      ? (s.cannotCorrectReason ?? '')
                      : 'Switch to correction mode to edit, verify or delete signatures.',
                  style: theme.textTheme.labelSmall?.copyWith(color: theme.colorScheme.outline),
                ),
        ),
      ],
    );
  }
}

/// The musical context of a measure, per staff: effective clef, key and
/// meter with their status and the occurrences they come from.
class MeasureContextDetails extends StatelessWidget {
  const MeasureContextDetails({super.key, required this.measure, required this.page, required this.state});
  final Measure measure;
  final PageRecognition page;
  final AppState state;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final sig = page.signatures;
    if (sig == null) {
      return Padding(
        padding: const EdgeInsets.all(12),
        child: Text('Musical context: not available (run the barline stage).', style: theme.textTheme.bodySmall),
      );
    }
    final contexts = sig.contextsOf(measure.id);
    Widget source(String label, String? id, String? provenance) => id == null || id.isEmpty
        ? Text('$label: no source', style: theme.textTheme.labelSmall)
        : ActionChip(
            key: ValueKey('ctx-source-$id'),
            visualDensity: VisualDensity.compact,
            avatar: const Icon(Icons.my_location, size: 14),
            label: Text('$label: $id${provenance == null || provenance == 'automatic' ? '' : ' ($provenance)'}'),
            tooltip: 'Go to the occurrence this context comes from',
            onPressed: () => state.goToSource(id),
          );
    return Column(
      key: ValueKey('measure-context-${measure.id}'),
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Padding(
          padding: const EdgeInsets.fromLTRB(12, 8, 12, 0),
          child: Text('Musical context', style: theme.textTheme.titleSmall),
        ),
        if (contexts.isEmpty)
          Padding(
            padding: const EdgeInsets.all(12),
            child: Text('No context reported for this measure.', style: theme.textTheme.bodySmall),
          ),
        if (sig.changes.any((ch) => contexts.any((c) => c.id == ch.contextId)))
          PropertyTable(title: 'Changes in this measure', [
            for (final ch in sig.changes)
              if (contexts.any((c) => c.id == ch.contextId))
                (ch.kind, '${ch.occurrenceId} · ${ch.role} · x ${ch.effectiveX.toStringAsFixed(0)}'
                    '${ch.applied ? '' : ' · not applied'}${ch.warnings.isEmpty ? '' : ' · ⚠ ${ch.warnings.join('; ')}'}'),
          ]),
        for (final c in contexts) ...[
          PropertyTable(title: '${c.staffId} · from x ${c.x.toStringAsFixed(0)}', [
            ('Status', c.status.replaceAll('_', ' ')),
            ('Clef', c.clef ?? 'unknown'),
            ('Key', c.fifths == null ? 'unknown' : '${keyText(c.fifths)} — ${keyName(c.fifths!)}'),
            ('Meter', timeText(c.displayType ?? 'numeric', c.numerator, c.denominator)),
            ('Inherited', [
              if (c.keySource != null && !c.keySource!.startsWith('P${page.pageIndex + 1}:')) 'key from an earlier page',
              if (c.timeSource != null && !c.timeSource!.startsWith('P${page.pageIndex + 1}:')) 'meter from an earlier page',
            ].join(', ').ifEmpty('from this page')),
            for (final w in c.conflicts) ('Conflict', w),
            for (final w in c.warnings) ('⚠', w),
          ]),
          Padding(
            padding: const EdgeInsets.fromLTRB(12, 0, 12, 4),
            child: Wrap(spacing: 4, runSpacing: 4, children: [
              source('Clef', c.clefSource, c.clefProvenance),
              source('Key', c.keySource, c.keyProvenance),
              source('Meter', c.timeSource, c.timeProvenance),
            ]),
          ),
        ],
      ],
    );
  }
}

extension on String {
  String ifEmpty(String other) => isEmpty ? other : this;
}
