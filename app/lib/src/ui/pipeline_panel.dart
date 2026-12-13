// Recognition pipeline of the current page: stage states and timings from
// the engine, and controls to run, re-run, reset and cancel stages.

import 'package:flutter/material.dart';

import '../models/pipeline.dart';
import '../models/recognition.dart';
import '../models/signatures.dart';
import '../state/app_state.dart';
import 'app_scope.dart';
import 'left_sidebar.dart';
import 'parameters_dialog.dart';
import 'theme.dart';

class PipelinePanel extends StatelessWidget {
  const PipelinePanel({super.key});

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final theme = Theme.of(context);
    final pr = s.current;
    final doc = s.hasDocument;
    final idle = !s.running;
    final sel = s.selectedStage;
    return Column(
      children: [
        Padding(
          padding: const EdgeInsets.fromLTRB(8, 8, 8, 4),
          child: Wrap(
            spacing: 6,
            runSpacing: 6,
            children: [
              FilledButton.tonalIcon(
                key: const ValueKey('pl-run-page'),
                onPressed: doc && idle ? () => s.runCurrentPage(Stage.last, RunMode.upTo) : null,
                icon: const Icon(Icons.play_arrow, size: 18),
                label: const Text('Run page'),
              ),
              FilledButton.tonalIcon(
                key: const ValueKey('pl-run-all'),
                onPressed: doc && idle ? () => s.runAllPages() : null,
                icon: const Icon(Icons.fast_forward, size: 18),
                label: const Text('All pages'),
              ),
              OutlinedButton.icon(
                key: const ValueKey('pl-cancel'),
                onPressed: s.running && !s.cancelRequested ? s.cancelRun : null,
                icon: const Icon(Icons.stop, size: 18),
                label: const Text('Cancel'),
              ),
            ],
          ),
        ),
        Padding(
          padding: const EdgeInsets.symmetric(horizontal: 8),
          child: Row(
            children: [
              Expanded(
                child: Text(
                  doc ? 'Page ${s.currentPage + 1}${pr?.restored ?? false ? ' · restored results' : ''}' : 'No document',
                  style: theme.textTheme.labelMedium,
                ),
              ),
              IconButton(
                tooltip: 'Recognition parameters…',
                icon: const Icon(Icons.tune, size: 18),
                onPressed: s.engineAvailable ? () => showParametersDialog(context) : null,
              ),
              PopupMenuButton<String>(
                key: const ValueKey('pl-reset-menu'),
                tooltip: 'Reset results',
                enabled: doc && idle,
                icon: const Icon(Icons.restart_alt, size: 18),
                onSelected: (v) => switch (v) {
                  'page' => s.resetResults(page: s.currentPage, from: Stage.import),
                  'all' => s.resetResults(from: Stage.import),
                  _ => s.resetResults(page: s.currentPage, from: sel),
                },
                itemBuilder: (_) => [
                  PopupMenuItem(value: 'from', child: Text('Reset from “${sel.label}” (this page)')),
                  const PopupMenuItem(value: 'page', child: Text('Reset all results of this page')),
                  const PopupMenuItem(value: 'all', child: Text('Reset all results of all pages')),
                ],
              ),
            ],
          ),
        ),
        const Divider(height: 1),
        Expanded(
          child: ListView(
            key: const ValueKey('pipeline-stages'),
            padding: const EdgeInsets.symmetric(vertical: 4),
            children: [
              for (final stage in Stage.values)
                if (stage != Stage.ledgerLines && stage != Stage.pitch && stage != Stage.duration)
                  _StageTile(stage: stage, state: s, page: pr, selected: stage == sel),
              _SignatureStepTile(state: s, page: pr),
              _StageTile(stage: Stage.ledgerLines, state: s, page: pr, selected: sel == Stage.ledgerLines),
              _StageTile(stage: Stage.pitch, state: s, page: pr, selected: sel == Stage.pitch),
              _StageTile(stage: Stage.duration, state: s, page: pr, selected: sel == Stage.duration),
            ],
          ),
        ),
        const Divider(height: 1),
        Padding(
          padding: const EdgeInsets.all(8),
          child: Wrap(
            spacing: 4,
            runSpacing: 4,
            alignment: WrapAlignment.center,
            children: [
              _SmallButton('Run up to', Icons.skip_next, doc && idle ? () => s.runCurrentPage(sel, RunMode.upTo) : null,
                  key: const ValueKey('pl-run-up-to')),
              _SmallButton('Run only', Icons.play_circle_outline,
                  doc && idle && _prerequisiteDone(s, sel) ? () => s.runCurrentPage(sel, RunMode.single) : null,
                  key: const ValueKey('pl-run-single')),
              _SmallButton('Re-run', Icons.replay, doc && idle ? () => s.runCurrentPage(sel, RunMode.rerun) : null,
                  key: const ValueKey('pl-rerun')),
            ],
          ),
        ),
      ],
    );
  }

  static bool _prerequisiteDone(AppState s, Stage st) =>
      st == Stage.import || s.engine?.stageState(s.currentPage, Stage.byId(st.id - 1)) == StageState.completed;
}

class _SmallButton extends StatelessWidget {
  const _SmallButton(this.label, this.icon, this.onPressed, {super.key});
  final String label;
  final IconData icon;
  final VoidCallback? onPressed;

  @override
  Widget build(BuildContext context) => TextButton.icon(
        onPressed: onPressed,
        icon: Icon(icon, size: 16),
        label: Text(label),
        style: TextButton.styleFrom(visualDensity: VisualDensity.compact),
      );
}

class _StageTile extends StatelessWidget {
  const _StageTile({required this.stage, required this.state, required this.page, required this.selected});
  final Stage stage;
  final AppState state;
  final PageRecognition? page;
  final bool selected;

  @override
  Widget build(BuildContext context) {
    final s = state;
    final theme = Theme.of(context);
    final running = s.running && s.runPage == s.currentPage && s.runStage == stage;
    final rec = page?.stages[stage];
    final st = running ? StageState.running : (page?.state(stage) ?? StageState.unavailable);
    final details = <Widget>[
      if (rec != null && rec.error.isNotEmpty)
        Text(rec.error, style: theme.textTheme.bodySmall?.copyWith(color: theme.colorScheme.error)),
      for (final w in rec?.warnings ?? const <String>[])
        Text('⚠ $w', style: theme.textTheme.bodySmall?.copyWith(color: const Color(0xFFE65100))),
    ];
    return Material(
      color: selected ? theme.colorScheme.secondaryContainer.withValues(alpha: 0.6) : Colors.transparent,
      child: InkWell(
        key: ValueKey('stage-${stage.engineName}'),
        onTap: () => s.selectStage(stage),
        child: Padding(
          padding: const EdgeInsets.fromLTRB(10, 6, 6, 6),
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: [
              Row(
                children: [
                  running
                      ? const SizedBox(width: 16, height: 16, child: CircularProgressIndicator(strokeWidth: 2))
                      : StageStateChip(st),
                  const SizedBox(width: 8),
                  Expanded(
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.start,
                      children: [
                        Text('${stage.step}. ${stage.label}', style: theme.textTheme.bodyMedium),
                        Text(
                          [
                            st.label,
                            if (rec != null && rec.elapsedMs > 0 && st != StageState.notStarted)
                              '${rec.elapsedMs.toStringAsFixed(1)} ms',
                            if (rec != null && rec.warnings.isNotEmpty) '${rec.warnings.length} warning(s)',
                          ].join(' · '),
                          style: theme.textTheme.labelSmall?.copyWith(color: stageStateColor(st, theme.colorScheme)),
                        ),
                      ],
                    ),
                  ),
                  PopupMenuButton<RunMode>(
                    key: ValueKey('stage-menu-${stage.engineName}'),
                    tooltip: 'Run ${stage.label}',
                    enabled: s.hasDocument && !s.running,
                    icon: const Icon(Icons.more_vert, size: 18),
                    onSelected: (m) => s.runCurrentPage(stage, m),
                    itemBuilder: (_) => [
                      PopupMenuItem(value: RunMode.upTo, child: Text('Run up to ${stage.label}')),
                      PopupMenuItem(
                        value: RunMode.single,
                        enabled: PipelinePanel._prerequisiteDone(s, stage),
                        child: Text('Run ${stage.label} only'),
                      ),
                      PopupMenuItem(value: RunMode.rerun, child: Text('Re-run ${stage.label}')),
                    ],
                  ),
                ],
              ),
              if (selected && details.isNotEmpty)
                Padding(
                  padding: const EdgeInsets.only(left: 24, top: 4),
                  child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: details),
                ),
              if (selected && stage == Stage.ledgerLines) _LedgerStepDetails(state: s, page: page),
              if (selected && stage == Stage.pitch) _PitchStepDetails(state: s, page: page),
              if (selected && stage == Stage.duration) _DurationStepDetails(state: s, page: page),
              if (selected && stage.isRecognition)
                Padding(
                  padding: const EdgeInsets.only(left: 24, top: 4),
                  child: Text(
                    'Recognition stages are computed together: running this stage also recomputes the '
                    'earlier recognition stages it refines.',
                    style: theme.textTheme.labelSmall?.copyWith(color: theme.colorScheme.outline),
                  ),
                ),
            ],
          ),
        ),
      ),
    );
  }
}

/// Step 13: key/time signatures and musical context. Computed by the engine
/// together with stage 12, so it is run with that stage; its state is
/// summarised from the engine's results.
class _SignatureStepTile extends StatefulWidget {
  const _SignatureStepTile({required this.state, required this.page});
  final AppState state;
  final PageRecognition? page;

  @override
  State<_SignatureStepTile> createState() => _SignatureStepTileState();
}

class _SignatureStepTileState extends State<_SignatureStepTile> {
  bool expanded = false;

  @override
  Widget build(BuildContext context) {
    final s = widget.state, pr = widget.page;
    final theme = Theme.of(context);
    final barlines = pr?.stages[Stage.barlines];
    final status = signatureStepStatus(
      barlines: (barlines?.state ?? StageState.notStarted).name,
      running: s.running && s.runPage == s.currentPage && s.runStage == Stage.barlines,
      result: pr?.signatures,
      error: barlines?.error ?? '',
    );
    final (icon, color) = switch (status.state) {
      SignatureStepState.notExecuted => (Icons.radio_button_unchecked, theme.colorScheme.outline),
      SignatureStepState.processing => (Icons.hourglass_top, theme.colorScheme.primary),
      SignatureStepState.completed => (Icons.check_circle, const Color(0xFF2E7D32)),
      SignatureStepState.completedWithWarnings => (Icons.warning_amber, const Color(0xFFE65100)),
      SignatureStepState.failed => (Icons.error, theme.colorScheme.error),
    };
    return InkWell(
      key: const ValueKey('stage-signatures'),
      onTap: () => setState(() => expanded = !expanded),
      child: Padding(
        padding: const EdgeInsets.fromLTRB(10, 6, 6, 6),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            Row(children: [
              status.state == SignatureStepState.processing
                  ? const SizedBox(width: 16, height: 16, child: CircularProgressIndicator(strokeWidth: 2))
                  : Tooltip(message: status.state.label, child: Icon(icon, size: 16, color: color)),
              const SizedBox(width: 8),
              Expanded(
                child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
                  Text('13. Key & time signatures, context', style: theme.textTheme.bodyMedium),
                  Text(
                    [status.state.label, if (pr?.restored ?? false) 'restored'].join(' · '),
                    key: const ValueKey('signature-step-state'),
                    style: theme.textTheme.labelSmall?.copyWith(color: color),
                  ),
                ]),
              ),
              IconButton(
                key: const ValueKey('signature-step-run'),
                tooltip: 'Run up to Step 13 (runs stage 12, barlines)',
                icon: const Icon(Icons.play_arrow, size: 18),
                onPressed: s.hasDocument && !s.running ? () => s.runCurrentPage(Stage.barlines, RunMode.upTo) : null,
              ),
            ]),
            if (expanded)
              Padding(
                padding: const EdgeInsets.only(left: 24, top: 4),
                child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
                  for (final d in status.details) Text(d, style: theme.textTheme.bodySmall),
                  Text('Computed by the engine together with stage 12 (barlines).',
                      style: theme.textTheme.labelSmall?.copyWith(color: theme.colorScheme.outline)),
                ]),
              ),
          ],
        ),
      ),
    );
  }
}

/// Step 14 summary and controls: ledger lines found, noteheads with an
/// ambiguous staff or a needed ledger line that was not found, and the
/// recalculation on the corrected symbols (undoable).
/// Step 15 summary: pitch counts by status, jumps to uncertain notes and
/// manual corrections, and recalculation.
class _PitchStepDetails extends StatelessWidget {
  const _PitchStepDetails({required this.state, required this.page});
  final AppState state;
  final PageRecognition? page;

  @override
  Widget build(BuildContext context) {
    final s = state;
    final theme = Theme.of(context);
    final p = page?.pitch;
    final completed = page?.state(Stage.pitch) == StageState.completed;
    Widget jump(InterpretedNote n, Color color) => ActionChip(
          key: ValueKey('pitch-issue-${n.noteheadId}'),
          label: Text('${n.noteheadId} ${n.label}'),
          labelStyle: theme.textTheme.labelSmall?.copyWith(color: color),
          visualDensity: VisualDensity.compact,
          onPressed: () {
            s.select(n.noteheadId);
            final x = page?.symbol(n.noteheadId);
            if (x != null) s.centerOn(x.boundsIn(s.primaryView.space));
          },
        );
    final ambiguous = [for (final n in p?.notes ?? const <InterpretedNote>[]) if (n.status == PitchStatus.ambiguous) n];
    final unresolved = [for (final n in p?.notes ?? const <InterpretedNote>[]) if (n.status == PitchStatus.unresolved) n];
    final manual = [for (final n in p?.notes ?? const <InterpretedNote>[]) if (n.isManual) n];
    return Padding(
      key: const ValueKey('pitch-step-details'),
      padding: const EdgeInsets.only(left: 24, top: 4),
      child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
        if (p == null)
          Text(completed ? 'No interpretation available.' : 'Not executed (needs barlines and measures).',
              style: theme.textTheme.bodySmall)
        else ...[
          Text('${p.notes.length} note(s): ${p.count(PitchStatus.resolved)} resolved, '
              '${ambiguous.length} ambiguous, ${unresolved.length} unresolved, ${manual.length} manual',
              key: const ValueKey('pitch-counts'), style: theme.textTheme.bodySmall),
          if (unresolved.isNotEmpty)
            Text('⚠ ${unresolved.length} pitch(es) without clef or staff: no pitch given',
                style: theme.textTheme.bodySmall?.copyWith(color: pitchUnresolvedColor)),
          if (ambiguous.isNotEmpty)
            Text('⚠ ${ambiguous.length} pitch(es) with alternatives (position, staff, key or accidental)',
                style: theme.textTheme.bodySmall?.copyWith(color: pitchAmbiguousColor)),
          if (unresolved.isNotEmpty || ambiguous.isNotEmpty || manual.isNotEmpty)
            Padding(
              padding: const EdgeInsets.only(top: 2),
              child: Wrap(spacing: 4, runSpacing: 4, children: [
                for (final n in unresolved.take(12)) jump(n, pitchUnresolvedColor),
                for (final n in ambiguous.take(12)) jump(n, pitchAmbiguousColor),
                for (final n in manual.take(12)) jump(n, pitchManualColor),
              ]),
            ),
        ],
        const SizedBox(height: 4),
        _SmallButton('Recalculate', Icons.refresh, completed ? s.recalculatePitches : null,
            key: const ValueKey('pitch-recalculate')),
        Text('Derived from the corrected noteheads, staves, ledger lines, clefs, keys, accidentals and measures; '
            'manual pitches are kept. Durations: step 16.',
            style: theme.textTheme.labelSmall?.copyWith(color: theme.colorScheme.outline)),
      ]),
    );
  }
}

/// Step 16 summary: durations by status, dots, measure rhythm diagnostics
/// (with jumps), and recalculation.
class _DurationStepDetails extends StatelessWidget {
  const _DurationStepDetails({required this.state, required this.page});
  final AppState state;
  final PageRecognition? page;

  @override
  Widget build(BuildContext context) {
    final s = state;
    final theme = Theme.of(context);
    final completed = page?.state(Stage.duration) == StageState.completed;
    final notes = [for (final n in page?.pitch?.notes ?? const <InterpretedNote>[]) if (n.duration != null) n];
    final rests = page?.duration?.rests ?? const <InterpretedRest>[];
    final all = <(String, NoteDuration, String)>[
      for (final n in notes) (n.noteheadId, n.duration!, n.pitchDurationLabel),
      for (final r in rests) if (r.duration != null) (r.restId, r.duration!, r.label),
    ];
    int count(bool Function(NoteDuration) f) => all.where((e) => f(e.$2)).length;
    final uncertain = [for (final e in all) if (e.$2.status != DurationStatus.resolved && !e.$2.isManual) e];
    final manual = [for (final e in all) if (e.$2.isManual) e];
    final issues = page?.duration?.issues ?? const <MeasureRhythm>[];
    Widget jump(String id, String label, Color color) => ActionChip(
          key: ValueKey('duration-issue-$id'),
          label: Text('$id $label'),
          labelStyle: theme.textTheme.labelSmall?.copyWith(color: color),
          visualDensity: VisualDensity.compact,
          onPressed: () {
            s.select(id);
            final x = page?.symbol(id);
            if (x != null) s.centerOn(x.boundsIn(s.primaryView.space));
          },
        );
    final dots = page?.duration?.dotTargets ?? const <String, List<String>>{};
    // Polyphonic (non-sequential) measures are listed apart, never as overfilled.
    int measureCount(String status) =>
        (page?.duration?.measures ?? const <MeasureRhythm>[]).where((m) => m.status == status).length;
    return Padding(
      key: const ValueKey('duration-step-details'),
      padding: const EdgeInsets.only(left: 24, top: 4),
      child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
        if (!completed || page?.duration == null)
          Text(completed ? 'No interpretation available.' : 'Not executed (needs the pitch step).',
              style: theme.textTheme.bodySmall)
        else ...[
          Text('Notes: ${notes.where((n) => n.duration!.status == DurationStatus.resolved).length} of ${notes.length} '
              'resolved · rests: ${rests.where((r) => r.duration?.status == DurationStatus.resolved).length} of '
              '${rests.length} resolved',
              key: const ValueKey('duration-counts'), style: theme.textTheme.bodySmall),
          Text('${count((d) => d.status == DurationStatus.ambiguous)} ambiguous, '
              '${count((d) => d.status == DurationStatus.unresolved)} unresolved, '
              '${count((d) => d.status == DurationStatus.unsupported)} unsupported, ${manual.length} manual',
              style: theme.textTheme.bodySmall),
          Text('${dots.length} augmentation dot(s), '
              '${dots.values.where((t) => t.length > 1).length} ambiguous',
              style: theme.textTheme.bodySmall),
          Text(
              'Measures: ${[
                for (final st in const ['complete', 'incomplete', 'overfilled', 'not_sequential', 'unknown_meter', 'unresolved_events'])
                  if (measureCount(st) > 0) '${measureCount(st)} ${st.replaceAll('_', ' ')}',
              ].join(', ')}',
              key: const ValueKey('duration-measure-counts'),
              style: theme.textTheme.bodySmall),
          for (final m in issues.take(8))
            Text('⚠ measure ${m.logicalIndex}, staff ${m.staffIndex}: ${m.warnings.isEmpty ? m.status : m.warnings.first}',
                style: theme.textTheme.bodySmall?.copyWith(
                    color: m.status == 'overfilled' ? durationUnresolvedColor : durationAmbiguousColor)),
          if (issues.length > 8)
            Text('… ${issues.length - 8} more measure(s) to check', style: theme.textTheme.bodySmall),
          if (uncertain.isNotEmpty || manual.isNotEmpty)
            Padding(
              padding: const EdgeInsets.only(top: 2),
              child: Wrap(spacing: 4, runSpacing: 4, children: [
                for (final e in uncertain.take(12)) jump(e.$1, e.$3, (e.$2.status == DurationStatus.ambiguous ? durationAmbiguousColor : durationUnresolvedColor)),
                for (final e in manual.take(12)) jump(e.$1, e.$3, durationManualColor),
              ]),
            ),
        ],
        const SizedBox(height: 4),
        _SmallButton('Recalculate', Icons.refresh, completed ? s.recalculateDurations : null,
            key: const ValueKey('duration-recalculate')),
        Text('Derived from the corrected noteheads, stems, beams, flags, rests, dots, measures and time '
            'signatures; manual durations are kept. Totals are preliminary (no voices; tuplets only by hand).',
            style: theme.textTheme.labelSmall?.copyWith(color: theme.colorScheme.outline)),
      ]),
    );
  }
}

class _LedgerStepDetails extends StatelessWidget {
  const _LedgerStepDetails({required this.state, required this.page});
  final AppState state;
  final PageRecognition? page;

  @override
  Widget build(BuildContext context) {
    final s = state;
    final theme = Theme.of(context);
    final lg = page?.ledgerGeometry;
    final ledgers = page?.symbols.where((x) => x.kind == SymbolKind.ledgerLine).toList() ?? const [];
    final ambiguous = lg?.ambiguous ?? const <NoteheadStaffPosition>[];
    final missing = lg?.missingEvidence ?? const <NoteheadStaffPosition>[];
    final unassociated = [for (final l in ledgers) if (page!.ledgerNoteheads(l.id).isEmpty) l];
    final completed = page?.state(Stage.ledgerLines) == StageState.completed;
    final enabled = completed && s.canCorrect && !s.correctionBusy;
    Widget jump(String id, String label, Color color) => ActionChip(
          key: ValueKey('ledger-issue-$id'),
          label: Text(label),
          labelStyle: theme.textTheme.labelSmall?.copyWith(color: color),
          visualDensity: VisualDensity.compact,
          onPressed: () {
            s.select(id);
            final x = page?.symbol(id);
            if (x != null) s.centerOn(x.boundsIn(s.primaryView.space));
          },
        );
    return Padding(
      key: const ValueKey('ledger-step-details'),
      padding: const EdgeInsets.only(left: 24, top: 4),
      child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
        if (lg == null)
          Text(completed ? 'No geometry available.' : 'Not executed.', style: theme.textTheme.bodySmall)
        else ...[
          Text('${ledgers.length} ledger line(s), ${lg.noteheads.length} notehead position(s)',
              style: theme.textTheme.bodySmall),
          if (ambiguous.isNotEmpty)
            Text('⚠ ${ambiguous.length} notehead(s) with an ambiguous staff',
                key: const ValueKey('ledger-ambiguous-count'),
                style: theme.textTheme.bodySmall?.copyWith(color: ambiguousStaffColor)),
          if (missing.isNotEmpty)
            Text('⚠ ${missing.length} notehead(s) need a ledger line that was not found (position inferred)',
                style: theme.textTheme.bodySmall?.copyWith(color: inferredLedgerColor)),
          if (unassociated.isNotEmpty)
            Text('⚠ ${unassociated.length} ledger line(s) without a notehead',
                style: theme.textTheme.bodySmall?.copyWith(color: const Color(0xFFE65100))),
          if (ambiguous.isNotEmpty || missing.isNotEmpty || unassociated.isNotEmpty)
            Padding(
              padding: const EdgeInsets.only(top: 2),
              child: Wrap(spacing: 4, runSpacing: 4, children: [
                for (final n in ambiguous.take(12)) jump(n.notehead, '${n.notehead} staff?', ambiguousStaffColor),
                for (final n in missing.take(12)) jump(n.notehead, '${n.notehead} inferred', inferredLedgerColor),
                for (final l in unassociated.take(12)) jump(l.id, '${l.id} unlinked', const Color(0xFFE65100)),
              ]),
            ),
        ],
        const SizedBox(height: 4),
        Wrap(spacing: 4, runSpacing: 4, children: [
          _SmallButton('Recalculate links', Icons.link, enabled ? () => s.recalculateLedgerLines(redetect: false) : null,
              key: const ValueKey('ledger-recalculate-links')),
          _SmallButton('Re-detect', Icons.refresh, enabled ? () => s.recalculateLedgerLines() : null,
              key: const ValueKey('ledger-redetect')),
        ]),
        Text('Uses the corrected noteheads; manual, edited and verified ledger lines are kept and deleted ones '
            'stay deleted. Undoable.',
            style: theme.textTheme.labelSmall?.copyWith(color: theme.colorScheme.outline)),
      ]),
    );
  }
}
