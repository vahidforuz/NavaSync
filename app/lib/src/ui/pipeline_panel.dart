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
              for (final stage in Stage.values) _StageTile(stage: stage, state: s, page: pr, selected: stage == sel),
              _SignatureStepTile(state: s, page: pr),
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
                        Text('${stage.id}. ${stage.label}', style: theme.textTheme.bodyMedium),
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
