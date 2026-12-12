// Panel of the symbol being added (the draft): how it was found, its class,
// staff and size, duplicate warnings, and Add / Cancel.

import 'package:flutter/material.dart';

import '../models/recognition.dart';
import '../state/app_state.dart';
import '../state/correction.dart';
import 'app_scope.dart';

String methodLabel(String method) => switch (method) {
      'detector' => 'detected',
      'candidate' => 'rejected candidate',
      'ink' => 'estimated from the ink',
      'none' => 'no detection',
      _ => 'drawn by hand',
    };

class DraftPanel extends StatelessWidget {
  const DraftPanel({super.key, this.maxHeight = 600});

  /// Height available (the panel scrolls its details when taller).
  final double maxHeight;

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final d = s.draft;
    if (d == null) return const SizedBox.shrink();
    final theme = Theme.of(context);
    final staves = s.current?.geometry?.staves.length ?? 0;
    final blockedByDuplicate = d.duplicates.isNotEmpty && !d.allowDuplicate;
    final staffItems = <int?>[
      null,
      if (d.staffIndex != null) d.staffIndex,
      ...d.staffAlternatives.where((x) => x != d.staffIndex),
      for (var i = 0; i < staves; i++)
        if (i != d.staffIndex && !d.staffAlternatives.contains(i)) i,
    ];
    return Card(
      key: const ValueKey('draft-panel'),
      elevation: 6,
      child: Container(
        width: 380,
        constraints: BoxConstraints(maxHeight: maxHeight),
        padding: const EdgeInsets.fromLTRB(14, 10, 14, 8),
        // Details scroll; the actions stay visible.
        child: Column(mainAxisSize: MainAxisSize.min, crossAxisAlignment: CrossAxisAlignment.end, children: [
          Flexible(
            child: SingleChildScrollView(
              child: Column(
          mainAxisSize: MainAxisSize.min,
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            Row(children: [
              Icon(Icons.add_circle_outline, size: 18, color: CorrectionStatus.manual.color),
              const SizedBox(width: 6),
              Expanded(
                child: Text('New ${d.kind.label.toLowerCase()} — ${methodLabel(d.method)}',
                    style: theme.textTheme.titleSmall),
              ),
              if (s.correctionBusy) const SizedBox(width: 14, height: 14, child: CircularProgressIndicator(strokeWidth: 2)),
            ]),
            if (d.message.isNotEmpty)
              Padding(
                padding: const EdgeInsets.only(top: 4),
                child: Text(d.message, key: const ValueKey('draft-message'), style: theme.textTheme.bodySmall),
              ),
            if (d.detectorConfidence != null && d.method == 'detector')
              Text('Detector score ${d.detectorConfidence!.toStringAsFixed(2)} (not stored: manual symbols have no confidence)',
                  style: theme.textTheme.bodySmall?.copyWith(color: theme.colorScheme.outline)),
            const SizedBox(height: 8),
            Row(children: [
              SizedBox(width: 82, child: Text('Class', style: theme.textTheme.labelMedium)),
              Expanded(
                child: DropdownButton<String>(
                  key: const ValueKey('draft-subtype'),
                  isDense: true,
                  isExpanded: true,
                  value: d.subtypes.contains(d.subtype) ? d.subtype : null,
                  items: [for (final t in d.subtypes) DropdownMenuItem(value: t, child: Text(t))],
                  onChanged: (v) => v == null ? null : s.setDraftSubtype(v),
                ),
              ),
            ]),
            Row(children: [
              SizedBox(width: 82, child: Text('Staff', style: theme.textTheme.labelMedium)),
              Expanded(
                child: DropdownButton<int?>(
                  key: const ValueKey('draft-staff'),
                  isDense: true,
                  isExpanded: true,
                  value: d.staffIndex,
                  items: [
                    for (final i in staffItems)
                      DropdownMenuItem(
                        value: i,
                        child: Text(i == null
                            ? 'none'
                            : 'staff $i${i == d.staffIndex ? '' : d.staffAlternatives.contains(i) ? ' (also close)' : ''}'),
                      ),
                  ],
                  onChanged: (v) => s.updateDraft((x) => x.staffIndex = v),
                ),
              ),
            ]),
            if (d.kind == SymbolKind.beam)
              Row(children: [
                SizedBox(width: 82, child: Text('Beam level', style: theme.textTheme.labelMedium)),
                Expanded(
                  child: DropdownButton<int>(
                    key: const ValueKey('draft-level'),
                    isDense: true,
                    isExpanded: true,
                    value: d.level.clamp(1, 6),
                    items: [
                      for (var i = 1; i <= 6; i++)
                        DropdownMenuItem(value: i, child: Text(i == 1 ? '1 (outermost)' : '$i')),
                    ],
                    onChanged: (v) => s.updateDraft((x) => x.attributes['level'] = (v ?? 1).toDouble()),
                  ),
                ),
              ]),
            if (d.kind == SymbolKind.accidental) ...[
              Row(children: [
                SizedBox(width: 82, child: Text('Context', style: theme.textTheme.labelMedium)),
                Expanded(
                  child: DropdownButton<int>(
                    key: const ValueKey('draft-accidental-context'),
                    isDense: true,
                    isExpanded: true,
                    value: (d.attributes['context'] ?? 0).round().clamp(0, 2),
                    items: [
                      for (final c in AccidentalContext.values) DropdownMenuItem(value: c.code, child: Text(c.label)),
                    ],
                    onChanged: (v) => s.updateDraft((x) {
                      x.attributes['context'] = (v ?? 0).toDouble();
                      // A key-signature member alters no single notehead.
                      if (v == AccidentalContext.keySignature.code) {
                        for (final l in x.links) {
                          if (l.kind == 'accidental_notehead') l.enabled = false;
                        }
                      }
                    }),
                  ),
                ),
              ]),
              CheckboxListTile(
                key: const ValueKey('draft-accidental-courtesy'),
                dense: true,
                contentPadding: EdgeInsets.zero,
                visualDensity: VisualDensity.compact,
                controlAffinity: ListTileControlAffinity.leading,
                value: (d.attributes['courtesy'] ?? 0) != 0,
                title: Text('Courtesy (cautionary) accidental', style: theme.textTheme.bodySmall),
                onChanged: (v) => s.updateDraft((x) => x.attributes['courtesy'] = v ?? false ? 1 : 0),
              ),
            ],
            if (d.kind == SymbolKind.barline) ...[
              for (final (label, key, attr) in const [
                ('First staff', 'draft-barline-first-staff', 'first_staff'),
                ('Last staff', 'draft-barline-last-staff', 'last_staff'),
              ])
                Row(children: [
                  SizedBox(width: 82, child: Text(label, style: theme.textTheme.labelMedium)),
                  Expanded(
                    child: DropdownButton<int>(
                      key: ValueKey(key),
                      isDense: true,
                      isExpanded: true,
                      value: (d.attributes[attr] ?? d.staffIndex ?? 0).round().clamp(0, staves == 0 ? 0 : staves - 1),
                      items: [
                        for (var i = 0; i < (staves == 0 ? 1 : staves); i++)
                          DropdownMenuItem(value: i, child: Text('staff $i')),
                      ],
                      onChanged: (v) => s.updateDraft((x) {
                        x.attributes[attr] = (v ?? 0).toDouble();
                        final f = x.attributes['first_staff'] ?? 0, l = x.attributes['last_staff'] ?? f;
                        if (l < f) x.attributes[attr == 'first_staff' ? 'last_staff' : 'first_staff'] = v!.toDouble();
                        x.staffIndex = (x.attributes['first_staff'] ?? 0).round();
                      }),
                    ),
                  ),
                ]),
              if (d.extras.isNotEmpty)
                CheckboxListTile(
                  key: const ValueKey('draft-barline-dots'),
                  dense: true,
                  contentPadding: EdgeInsets.zero,
                  visualDensity: VisualDensity.compact,
                  controlAffinity: ListTileControlAffinity.leading,
                  value: d.addExtras,
                  title: Text(
                      'Also add the ${d.extras.length} repeat dot${d.extras.length == 1 ? '' : 's'} found beside it',
                      style: theme.textTheme.bodySmall),
                  onChanged: (v) => s.updateDraft((x) => x.addExtras = v ?? false),
                ),
            ],
            if (d.links.isNotEmpty) ...[
              const SizedBox(height: 4),
              Text('Relationships to create', style: theme.textTheme.labelMedium),
              for (final l in d.links)
                CheckboxListTile(
                  key: ValueKey('draft-link-${l.other}'),
                  dense: true,
                  contentPadding: EdgeInsets.zero,
                  visualDensity: VisualDensity.compact,
                  controlAffinity: ListTileControlAffinity.leading,
                  value: l.enabled,
                  title: Text('${l.kind.replaceAll('_', '–')} with ${l.other}', style: theme.textTheme.bodySmall),
                  subtitle: l.reason.isEmpty ? null : Text(l.reason, style: theme.textTheme.bodySmall),
                  onChanged: (v) => s.updateDraft((_) => l.enabled = v ?? false),
                ),
            ] else if (const {SymbolKind.stem, SymbolKind.beam, SymbolKind.flag, SymbolKind.accidental}.contains(d.kind))
              Text('No relationship suggested: link it later if needed.',
                  style: theme.textTheme.bodySmall?.copyWith(color: theme.colorScheme.outline)),
            Padding(
              padding: const EdgeInsets.only(top: 4),
              child: Text(
                'Box ${d.bounds.width.round()} × ${d.bounds.height.round()} px at '
                '(${d.bounds.left.round()}, ${d.bounds.top.round()}) on the processed page. '
                'Drag inside the box to move it, or its handles to resize it.',
                style: theme.textTheme.bodySmall?.copyWith(color: theme.colorScheme.outline),
              ),
            ),
            if (d.duplicates.isNotEmpty) ...[
              const SizedBox(height: 6),
              Container(
                padding: const EdgeInsets.all(6),
                decoration: BoxDecoration(
                  color: CorrectionStatus.modified.color.withValues(alpha: 0.12),
                  borderRadius: BorderRadius.circular(4),
                ),
                child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
                  Text('Possible duplicate of ${d.duplicates.join(', ')} (outlined in orange).',
                      key: const ValueKey('draft-duplicate'), style: theme.textTheme.bodySmall),
                  Wrap(spacing: 8, crossAxisAlignment: WrapCrossAlignment.center, children: [
                    TextButton(
                      key: const ValueKey('draft-use-existing'),
                      onPressed: () => s.useExistingInstead(d.duplicates.first),
                      child: Text('Select ${d.duplicates.first} instead'),
                    ),
                    Row(mainAxisSize: MainAxisSize.min, children: [
                      Checkbox(
                        key: const ValueKey('draft-allow-duplicate'),
                        value: d.allowDuplicate,
                        onChanged: (v) => s.updateDraft((x) => x.allowDuplicate = v ?? false),
                      ),
                      Flexible(child: Text('Add anyway (intended overlap)', style: theme.textTheme.bodySmall)),
                    ]),
                  ]),
                ]),
              ),
            ],
            if (d.error != null)
              Padding(
                padding: const EdgeInsets.only(top: 6),
                child: Text(d.error!,
                    key: const ValueKey('draft-error'),
                    style: theme.textTheme.bodySmall?.copyWith(color: theme.colorScheme.error)),
              ),
          ],
              ),
            ),
          ),
          const SizedBox(height: 4),
            Wrap(alignment: WrapAlignment.end, spacing: 8, runSpacing: 4, children: [
              TextButton(key: const ValueKey('draft-cancel'), onPressed: s.cancelDraft, child: const Text('Cancel (Esc)')),
              FilledButton(
                key: const ValueKey('draft-confirm'),
                onPressed: s.correctionBusy || blockedByDuplicate || d.subtype.isEmpty ? null : () => s.confirmDraft(),
                child: const Text('Add (Enter)'),
              ),
            ]),
        ]),
      ),
    );
  }
}

/// Candidates of a region re-recognition: accept or reject each, then apply.
class RegionPanel extends StatelessWidget {
  const RegionPanel({super.key, this.maxHeight = 600});
  final double maxHeight;

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final r = s.regionResult;
    if (r == null) return const SizedBox.shrink();
    final theme = Theme.of(context);
    final accepted = r.candidates.where((c) => c.accepted).length;
    String status(RegionCandidateInfo c) {
      if (c.isProtected) return 'matches verified ${c.duplicateOf}: kept';
      if (c.duplicateOf != null) return c.accepted ? 'replaces ${c.duplicateOf}' : 'matches ${c.duplicateOf}';
      if (c.previouslyRejected) return c.accepted ? 'new (you deleted it before)' : 'deleted before: not added';
      return 'new';
    }

    return Card(
      key: const ValueKey('region-panel'),
      elevation: 6,
      child: Container(
        width: 400,
        constraints: BoxConstraints(maxHeight: maxHeight),
        padding: const EdgeInsets.fromLTRB(14, 10, 14, 8),
        child: Column(mainAxisSize: MainAxisSize.min, crossAxisAlignment: CrossAxisAlignment.start, children: [
          Text('Re-recognised region — ${r.candidates.length} candidate(s)', style: theme.textTheme.titleSmall),
          Text(
            'Stages: ${r.stages.map((x) => regionStageNames[x] ?? x).join(', ')}. New detections are accepted by '
            'default; a match can replace the existing symbol; verified symbols are never replaced.',
            style: theme.textTheme.bodySmall,
          ),
          Wrap(spacing: 4, children: [
            TextButton(
                key: const ValueKey('rr-accept-new'),
                onPressed: () => s.acceptAllNewCandidates(),
                child: const Text('Accept all new')),
            TextButton(
                key: const ValueKey('rr-reject-all'),
                onPressed: () => s.acceptAllNewCandidates(accepted: false),
                child: const Text('Reject all')),
          ]),
          Flexible(
            child: ListView(shrinkWrap: true, children: [
              if (r.candidates.isEmpty) Text('Nothing was recognised here.', style: theme.textTheme.bodySmall),
              for (final c in r.candidates)
                CheckboxListTile(
                  key: ValueKey('rr-cand-${c.key}'),
                  dense: true,
                  contentPadding: EdgeInsets.zero,
                  visualDensity: VisualDensity.compact,
                  controlAffinity: ListTileControlAffinity.leading,
                  value: c.accepted,
                  onChanged: c.isProtected ? null : (v) => s.setCandidateAccepted(c, v ?? false),
                  title: Text(
                    '${c.symbol.kind.label} ${c.symbol.subtype} · ${c.symbol.confidence.toStringAsFixed(2)}',
                    style: theme.textTheme.bodySmall,
                  ),
                  subtitle: Text(status(c), style: theme.textTheme.bodySmall),
                  secondary: IconButton(
                    tooltip: 'Show',
                    icon: const Icon(Icons.center_focus_strong, size: 16),
                    onPressed: () => s.centerOn(c.symbol.boundsIn(s.primaryView.space)),
                  ),
                ),
            ]),
          ),
          const SizedBox(height: 4),
          Wrap(alignment: WrapAlignment.end, spacing: 8, children: [
            TextButton(key: const ValueKey('rr-cancel'), onPressed: s.cancelCorrectionOperation, child: const Text('Cancel (Esc)')),
            FilledButton(
              key: const ValueKey('rr-apply'),
              onPressed: accepted == 0 ? null : () => s.applyRegionCandidates(),
              child: Text('Apply $accepted (Enter)'),
            ),
          ]),
        ]),
      ),
    );
  }
}
