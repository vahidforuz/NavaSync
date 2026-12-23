// Step 24.9-24.15: Performance Evaluation surfaces — the session panel
// (Simple and Advanced), the settings dialog, the report and the export.
// Presentation only: the evaluation runs natively (PerformanceController).

import 'dart:io';

import 'package:file_selector/file_selector.dart';
import 'package:flutter/material.dart';

import '../../metronome/metronome_controller.dart';
import '../../platform/android_storage.dart';
import '../../practice/performance_controller.dart';
import '../../practice/practice_models.dart';
import '../../practice/practice_timeline.dart';
import '../../state/app_state.dart';
import 'performance_overlay.dart';

/// The panel below the toolbar (desktop) or above the score's bottom edge
/// (touch). It never covers the score on desktop; on phones the details
/// open in a bottom sheet.
class PerformancePanel extends StatelessWidget {
  const PerformancePanel({super.key, required this.state, this.compact = false});
  final AppState state;
  final bool compact;

  @override
  Widget build(BuildContext context) {
    final c = state.performance;
    if (!c.panelOpen) return const SizedBox.shrink();
    final theme = Theme.of(context);
    final m = state.metronome;
    return Material(
      key: const ValueKey('performance-panel'),
      color: theme.colorScheme.surfaceContainerLow,
      elevation: compact ? 3 : 0,
      borderRadius: compact ? BorderRadius.circular(14) : null,
      child: Padding(
        padding: const EdgeInsets.fromLTRB(10, 6, 6, 6),
        child: MediaQuery.withClampedTextScaling(
          maxScaleFactor: 1.3,
          child: Column(
            mainAxisSize: MainAxisSize.min,
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: [
              _controls(context, c, m),
              const SizedBox(height: 4),
              _live(context, c),
              // The meaning of the colours (Advanced view: complete legend).
              if (c.feedbackVisible && (compact || !c.settings.advanced))
                Padding(padding: const EdgeInsets.only(top: 4), child: FeedbackLegend(criteria: c.sessionCriteria, brief: true)),
              if (c.criteriaProblem != null || c.error != null || c.notice != null || c.stallReason != null || m.transportNotice != null)
                _message(context, c, m),
              if (c.settings.advanced && !compact && (c.active || c.phase.finished)) ...[
                const Divider(height: 10),
                ConstrainedBox(
                  constraints: const BoxConstraints(maxHeight: 180),
                  child: SingleChildScrollView(child: AdvancedDetails(controller: c)),
                ),
              ],
            ],
          ),
        ),
      ),
    );
  }

  Widget _controls(BuildContext context, PerformanceController c, MetronomeController m) {
    final theme = Theme.of(context);
    final running = c.phase == PracticePhase.listening || c.phase == PracticePhase.countIn;
    return Wrap(
      crossAxisAlignment: WrapCrossAlignment.center,
      spacing: 6,
      runSpacing: 4,
      children: [
        Row(
          mainAxisSize: MainAxisSize.min,
          children: [
            Icon(Icons.insights_rounded, size: 20, color: theme.colorScheme.primary),
            const SizedBox(width: 6),
            Text(compact ? 'Evaluation' : 'Performance Evaluation', style: theme.textTheme.titleSmall),
            const SizedBox(width: 8),
            _PhaseChip(controller: c),
          ],
        ),
        if (!c.active)
          FilledButton.icon(
            key: const ValueKey('pe-start'),
            onPressed: c.phase == PracticePhase.preparing || c.criteriaProblem != null ? null : c.start,
            icon: const Icon(Icons.play_arrow_rounded),
            label: Text(c.phase.finished ? 'Restart' : 'Start'),
          ),
        if (running)
          OutlinedButton.icon(
            key: const ValueKey('pe-pause'),
            onPressed: c.pause,
            icon: const Icon(Icons.pause_rounded),
            label: const Text('Pause'),
          ),
        if (c.phase == PracticePhase.paused)
          FilledButton.icon(
            key: const ValueKey('pe-resume'),
            onPressed: c.resume,
            icon: const Icon(Icons.play_arrow_rounded),
            label: const Text('Resume'),
          ),
        if (c.active)
          OutlinedButton.icon(
            key: const ValueKey('pe-stop'),
            onPressed: c.stop,
            icon: const Icon(Icons.stop_rounded),
            label: const Text('Stop'),
          ),
        if (c.active)
          IconButton(
            key: const ValueKey('pe-restart'),
            tooltip: 'Restart from the beginning of the range',
            onPressed: c.restart,
            icon: const Icon(Icons.replay_rounded),
          ),
        if (!c.active)
          DropdownButton<PracticeMode>(
            key: const ValueKey('pe-mode'),
            value: c.settings.mode,
            isDense: true,
            underline: const SizedBox.shrink(),
            items: [
              for (final mode in PracticeMode.values) DropdownMenuItem(value: mode, child: Text(mode.label)),
            ],
            onChanged: (v) => v == null ? null : c.updateSettings(c.settings.copyWith(mode: v)),
          ),
        CriteriaButtons(controller: c),
        // One tempo for everything: the metronome's. A change during a
        // session is followed by the metronome, the cursor and the evaluation.
        _BpmControl(metronome: m, enabled: true),
        IconButton(
          key: const ValueKey('pe-settings'),
          tooltip: 'Evaluation settings',
          onPressed: c.active ? null : () => showPerformanceSettings(context, state),
          icon: const Icon(Icons.tune_rounded),
        ),
        IconButton(
          key: const ValueKey('pe-advanced'),
          tooltip: c.settings.advanced ? 'Simple view' : 'Advanced view (details and diagnostics)',
          isSelected: c.settings.advanced,
          onPressed: () {
            if (compact && (c.active || c.phase.finished)) {
              _showDetailsSheet(context, c);
            } else {
              c.setAdvanced(!c.settings.advanced);
            }
          },
          icon: const Icon(Icons.analytics_outlined),
        ),
        IconButton(
          key: const ValueKey('pe-overlay'),
          tooltip: c.overlayVisible ? 'Hide performance results on the score' : 'Show performance results on the score',
          isSelected: c.overlayVisible,
          onPressed: () => c.setOverlayVisible(!c.overlayVisible),
          icon: Icon(c.overlayVisible ? Icons.layers_rounded : Icons.layers_clear_rounded),
        ),
        IconButton(
          key: const ValueKey('pe-recognition'),
          tooltip: c.recognitionMarksVisible
              ? 'Hide recognition warnings while practising'
              : 'Show recognition warnings (uncertain notation colours) while practising',
          isSelected: c.recognitionMarksVisible,
          onPressed: () => c.setRecognitionMarksVisible(!c.recognitionMarksVisible),
          icon: Icon(c.recognitionMarksVisible ? Icons.document_scanner_rounded : Icons.document_scanner_outlined),
        ),
        if (c.hasReport)
          TextButton.icon(
            key: const ValueKey('pe-report'),
            onPressed: () => showPerformanceReport(context, state),
            icon: const Icon(Icons.assessment_outlined),
            label: const Text('Report'),
          ),
        IconButton(
          key: const ValueKey('pe-close'),
          tooltip: c.active ? 'Stop and close' : 'Close',
          onPressed: c.closePanel,
          icon: const Icon(Icons.close_rounded),
        ),
      ],
    );
  }

  Widget _live(BuildContext context, PerformanceController c) {
    final theme = Theme.of(context);
    final expected = c.active ? c.expectedNow : null;
    final heard = c.liveNote;
    final measure = c.currentMeasure;
    final style = theme.textTheme.bodyMedium;
    return Wrap(
      spacing: 16,
      runSpacing: 2,
      crossAxisAlignment: WrapCrossAlignment.center,
      children: [
        if (c.microphoneOn)
          Row(
            mainAxisSize: MainAxisSize.min,
            children: [
              Icon(Icons.mic_rounded, size: 18, color: theme.colorScheme.error),
              const SizedBox(width: 4),
              Text('Microphone on', style: style?.copyWith(color: theme.colorScheme.error)),
            ],
          ),
        Text('Expected: ${expected == null ? '—' : expected.rest ? 'rest' : expected.name}', style: style),
        Text('Heard: ${heard == null ? '—' : midiName(heard.midi)}', style: style),
        Text(
          'Measure: ${measure ?? '—'}${c.currentPracticeMeasure == null ? '' : ' · system ${c.currentPracticeMeasure!.system}'}',
          style: style,
        ),
        if (c.active || c.phase.finished)
          SizedBox(
            width: compact ? 90 : 160,
            child: Tooltip(
              message: 'Progress through the evaluated range',
              child: LinearProgressIndicator(value: c.progress, minHeight: 5, borderRadius: BorderRadius.circular(3)),
            ),
          ),
        if (c.phase.finished && c.summary.available)
          Text(
            c.summary.insufficientData ? 'Insufficient data' : 'Score ${c.summary.overall.round()}',
            style: style?.copyWith(fontWeight: FontWeight.w600),
          ),
        if (!c.active && !c.phase.finished && c.timeline.warnings.isNotEmpty)
          Text(c.timeline.warnings.first, style: theme.textTheme.bodySmall),
      ],
    );
  }

  Widget _message(BuildContext context, PerformanceController c, MetronomeController m) {
    final theme = Theme.of(context);
    final problem = c.active ? null : c.criteriaProblem;
    final error = problem != null || c.error != null;
    final text = problem ?? c.error ?? c.stallReason ?? (c.active ? m.transportNotice : null) ?? c.notice ?? m.transportNotice;
    if (text == null) return const SizedBox.shrink();
    return Padding(
      padding: const EdgeInsets.only(top: 4),
      child: Row(
        children: [
          Icon(error ? Icons.error_outline_rounded : Icons.info_outline_rounded,
              size: 16, color: error ? theme.colorScheme.error : theme.colorScheme.onSurfaceVariant),
          const SizedBox(width: 6),
          Expanded(
            child: Text(
              text,
              style: theme.textTheme.bodySmall?.copyWith(color: error ? theme.colorScheme.error : null),
            ),
          ),
        ],
      ),
    );
  }

  void _showDetailsSheet(BuildContext context, PerformanceController c) {
    showModalBottomSheet<void>(
      context: context,
      showDragHandle: true,
      isScrollControlled: true,
      builder: (context) => ListenableBuilder(
        listenable: c,
        builder: (context, _) => SafeArea(
          child: SingleChildScrollView(
            padding: const EdgeInsets.fromLTRB(16, 0, 16, 16),
            child: AdvancedDetails(controller: c),
          ),
        ),
      ),
    );
  }
}

/// The three evaluation criteria as independent toggle buttons, and a reset
/// when they differ from the default. Fixed while a session runs.
class CriteriaButtons extends StatelessWidget {
  const CriteriaButtons({super.key, required this.controller});
  final PerformanceController controller;

  @override
  Widget build(BuildContext context) {
    final c = controller;
    final s = c.active ? c.sessionSettings : c.settings;
    return Semantics(
      container: true,
      label: 'Evaluation criteria',
      child: Wrap(
        crossAxisAlignment: WrapCrossAlignment.center,
        spacing: 4,
        runSpacing: 4,
        children: [
          for (final k in EvaluationCriterion.values) _button(context, c, s, k),
          if (!c.active && s.criteria != EvaluationCriteria.defaults)
            IconButton(
              key: const ValueKey('pe-criteria-reset'),
              tooltip: 'Restore the default criteria (Pitch and Timing)',
              visualDensity: VisualDensity.compact,
              onPressed: c.restoreDefaultCriteria,
              icon: const Icon(Icons.settings_backup_restore_rounded, size: 20),
            ),
        ],
      ),
    );
  }

  Widget _button(BuildContext context, PerformanceController c, PracticeSettings s, EvaluationCriterion k) {
    final scheme = Theme.of(context).colorScheme;
    final supported = s.supports(k);
    final on = supported && s.criteria.has(k);
    final state = !supported
        ? 'Not available in Free mode.'
        : c.active
        ? '${on ? 'Evaluated' : 'Not evaluated'} in this session. Stop it to change the criteria.'
        : on
        ? 'On. Click to turn off.'
        : 'Off. Click to turn on.';
    // Selected: filled, bold. Not selected: outline only, regular weight.
    final color = on ? scheme.onPrimary : scheme.onSurfaceVariant;
    return Opacity(
      opacity: supported ? 1 : .45,
      child: FilterChip(
        key: ValueKey('pe-criterion-${k.name}'),
        tooltip: '${k.label}: ${k.question}\n$state',
        selected: on,
        showCheckmark: false,
        visualDensity: VisualDensity.compact,
        avatar: Icon(criterionIcon(k), size: 18, color: color),
        label: Text(k.label),
        labelStyle: TextStyle(color: color, fontWeight: on ? FontWeight.w600 : FontWeight.w400),
        selectedColor: scheme.primary,
        // The colours stay readable while the criteria are fixed.
        disabledColor: on ? scheme.primary : Colors.transparent,
        side: BorderSide(color: on ? scheme.primary : scheme.outline),
        onSelected: c.active || !supported ? null : (v) => c.setCriterion(k, v),
      ),
    );
  }
}

class _PhaseChip extends StatelessWidget {
  const _PhaseChip({required this.controller});
  final PerformanceController controller;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final p = controller.phase;
    final color = switch (p) {
      PracticePhase.listening => theme.colorScheme.error,
      PracticePhase.countIn => theme.colorScheme.tertiary,
      PracticePhase.error => theme.colorScheme.error,
      _ => theme.colorScheme.onSurfaceVariant,
    };
    return Semantics(
      label: 'Evaluation state ${p.label}',
      child: Container(
        padding: const EdgeInsets.symmetric(horizontal: 8, vertical: 2),
        decoration: BoxDecoration(
          border: Border.all(color: color),
          borderRadius: BorderRadius.circular(10),
        ),
        child: Text(p.label, style: theme.textTheme.labelSmall?.copyWith(color: color)),
      ),
    );
  }
}

class _BpmControl extends StatelessWidget {
  const _BpmControl({required this.metronome, required this.enabled});
  final MetronomeController metronome;
  final bool enabled;

  @override
  Widget build(BuildContext context) {
    final m = metronome;
    return Row(
      mainAxisSize: MainAxisSize.min,
      children: [
        IconButton(
          tooltip: 'Slower',
          visualDensity: VisualDensity.compact,
          onPressed: enabled ? () => m.change((x) => x.bpm -= 2) : null,
          icon: const Icon(Icons.remove_rounded, size: 18),
        ),
        Text('${m.bpm} BPM', key: const ValueKey('pe-bpm')),
        IconButton(
          tooltip: 'Faster',
          visualDensity: VisualDensity.compact,
          onPressed: enabled ? () => m.change((x) => x.bpm += 2) : null,
          icon: const Icon(Icons.add_rounded, size: 18),
        ),
      ],
    );
  }
}

/// Advanced details: the selected (or current) note, live measurements,
/// the accuracies of the graded criteria, counts, latency and diagnostics.
class AdvancedDetails extends StatelessWidget {
  const AdvancedDetails({super.key, required this.controller});
  final PerformanceController controller;

  @override
  Widget build(BuildContext context) {
    final c = controller;
    final theme = Theme.of(context);
    final index = c.selectedNote ?? (c.currentIndex >= 0 ? c.currentIndex - 1 : null);
    final note = index != null && index >= 0 && index < c.timeline.notes.length ? c.timeline.notes[index] : null;
    final r = index == null ? null : c.results[index];
    final s = c.summary;
    final on = c.sessionCriteria;
    String pct(MetricSummary m) => !m.enabled ? 'not evaluated' : m.available ? '${m.percent.toStringAsFixed(0)} %' : 'n/a';
    final rows = <(String, String)>[
      if (note != null) ('Note', '${note.name} (measure ${note.measure})'),
      if (r != null) ...[
        ('Pitch', r.pitch == PitchVerdict.played ? 'played (pitch not evaluated)' : r.pitch.key.replaceAll('_', ' ')),
        ('Expected / detected', '${r.expectedHz.toStringAsFixed(1)} Hz / ${r.detectedHz > 0 ? '${r.detectedHz.toStringAsFixed(1)} Hz (${midiName(r.detectedMidi)})' : '—'}'),
        if (r.pitch == PitchVerdict.correct) ('Intonation', '${r.cents >= 0 ? '+' : ''}${r.cents.toStringAsFixed(1)} cents (spread ${r.centsSpread.toStringAsFixed(1)}), ${r.intonation.key.replaceAll('_', ' ')}'),
        if (r.timing.measured) ('Timing error', '${r.timingErrorMs >= 0 ? '+' : ''}${r.timingErrorMs.toStringAsFixed(0)} ms (${r.timing.key.replaceAll('_', ' ')})'),
        if (on.evaluateDuration) ('Duration', '${r.detectedDurationMs.toStringAsFixed(0)} of ${r.expectedDurationMs.toStringAsFixed(0)} ms (${r.duration.key.replaceAll('_', ' ')})'),
        ('Confidence', '${(r.confidence * 100).toStringAsFixed(0)} % detection, ${(r.alignmentConfidence * 100).toStringAsFixed(0)} % alignment'),
        if (r.contextCorrected) ('Score context', 'octave resolved with acoustic evidence (raw ${midiName(r.rawMidi)})'),
        if (r.reason.isNotEmpty) ('Reason', r.reason),
        ('Status', r.isFinal ? 'final' : 'provisional'),
      ],
      if (note != null && !note.evaluable) ('Not evaluated', note.exclusion),
      ('Live', c.liveNote == null ? '—' : '${c.liveNote!.frequencyHz.toStringAsFixed(1)} Hz, ${c.liveNote!.cents.toStringAsFixed(0)} cents, ${(c.liveNote!.confidence * 100).toStringAsFixed(0)} %'),
      ('Accuracy', 'pitch ${pct(s.pitch)} · timing ${pct(s.rhythm)} · intonation ${pct(s.intonation)} · duration ${pct(s.duration)}'),
      ('Counts', '${on.evaluatePitch ? '${s.correct} correct, ${s.wrong} wrong, ${s.octaveErrors} octave' : '${s.played} played'}, ${s.missed} missed, ${s.extraNotes} extra, ${s.uncertain} uncertain'),
      ('Coverage', '${(s.coverage * 100).toStringAsFixed(0)} % (${c.timeline.excludedCount} notes not evaluable)'),
      ('Latency', 'feedback p50 ${c.live.feedbackLatencyMsP50.toStringAsFixed(0)} ms / p95 ${c.live.feedbackLatencyMsP95.toStringAsFixed(0)} ms; evaluation p95 ${c.live.updateMsP95.toStringAsFixed(2)} ms; capture ${c.live.captureLatencyMs < 0 ? 'unknown' : '${c.live.captureLatencyMs.toStringAsFixed(0)} ms'}'),
      ('Diagnostics', '${c.settings.algorithm == 1 ? 'MPM' : 'YIN'}, ${c.live.frames} frames, ${c.live.notes} notes, ${c.live.ignoredDetections} clicks ignored, ${c.live.overruns} overruns, staff ${c.timeline.staff + 1} voice ${c.timeline.voice}'),
    ];
    return Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        for (final (k, v) in rows)
          Padding(
            padding: const EdgeInsets.symmetric(vertical: 1.5),
            child: Text.rich(
              TextSpan(children: [
                TextSpan(text: '$k: ', style: theme.textTheme.bodySmall?.copyWith(fontWeight: FontWeight.w600)),
                TextSpan(text: v, style: theme.textTheme.bodySmall),
              ]),
            ),
          ),
        const SizedBox(height: 6),
        FeedbackLegend(criteria: on),
        Theme(
          data: theme.copyWith(dividerColor: Colors.transparent),
          child: ExpansionTile(
            key: const ValueKey('pe-diagnostics'),
            tilePadding: EdgeInsets.zero,
            dense: true,
            title: Text('Diagnostics', style: theme.textTheme.labelLarge),
            children: [
              for (final (k, v) in c.diagnosticsRows())
                Align(
                  alignment: Alignment.centerLeft,
                  child: Padding(
                    padding: const EdgeInsets.symmetric(vertical: 1),
                    child: Text.rich(
                      TextSpan(children: [
                        TextSpan(text: '$k: ', style: theme.textTheme.bodySmall?.copyWith(fontWeight: FontWeight.w600)),
                        TextSpan(text: v, style: theme.textTheme.bodySmall),
                      ]),
                    ),
                  ),
                ),
            ],
          ),
        ),
      ],
    );
  }
}

/// What the colours on the score mean with the graded criteria. [brief]:
/// only the verdicts.
class FeedbackLegend extends StatelessWidget {
  const FeedbackLegend({super.key, required this.criteria, this.brief = false});
  final EvaluationCriteria criteria;
  final bool brief;

  static const _verdicts = {FeedbackKind.correct, FeedbackKind.incorrect, FeedbackKind.timing, FeedbackKind.missed};

  @override
  Widget build(BuildContext context) => Wrap(
    spacing: 10,
    runSpacing: 4,
    children: [
      for (final k in FeedbackKind.legend(criteria))
        if (!brief || _verdicts.contains(k)) _LegendItem(kind: k, label: k.labelFor(criteria)),
    ],
  );
}

class _LegendItem extends StatelessWidget {
  const _LegendItem({required this.kind, required this.label});
  final FeedbackKind kind;
  final String label;
  @override
  Widget build(BuildContext context) {
    final color = feedbackColor(kind, Theme.of(context).brightness);
    return Row(
      mainAxisSize: MainAxisSize.min,
      children: [
        Icon(feedbackIcon(kind), size: 14, color: color),
        const SizedBox(width: 3),
        Text(label, style: Theme.of(context).textTheme.labelSmall),
      ],
    );
  }
}

// --- settings --------------------------------------------------------------------------

Future<void> showPerformanceSettings(BuildContext context, AppState state) => showDialog<void>(
  context: context,
  builder: (context) => _SettingsDialog(state: state),
);

class _SettingsDialog extends StatefulWidget {
  const _SettingsDialog({required this.state});
  final AppState state;
  @override
  State<_SettingsDialog> createState() => _SettingsDialogState();
}

class _SettingsDialogState extends State<_SettingsDialog> {
  late PracticeSettings s = widget.state.performance.settings;
  late final _from = TextEditingController(text: '${s.fromMeasure}');
  late final _to = TextEditingController(text: s.toMeasure == 0 ? '' : '${s.toMeasure}');
  late final _latency = TextEditingController(text: s.latencyMs.toStringAsFixed(0));
  late final _a4 = TextEditingController(text: s.referenceA4.toStringAsFixed(1));

  @override
  void dispose() {
    _from.dispose();
    _to.dispose();
    _latency.dispose();
    _a4.dispose();
    super.dispose();
  }

  Widget _slider(String label, double value, double min, double max, String Function(double) text, ValueChanged<double> on) =>
      Row(
        children: [
          SizedBox(width: 150, child: Text(label)),
          Expanded(
            child: Slider(value: value.clamp(min, max), min: min, max: max, onChanged: (v) => setState(() => on(v))),
          ),
          SizedBox(width: 70, child: Text(text(value), textAlign: TextAlign.end)),
        ],
      );

  @override
  Widget build(BuildContext context) {
    final m = widget.state.metronome;
    final invalid = s.validate();
    return AlertDialog(
      title: const Text('Evaluation settings'),
      scrollable: true,
      content: SizedBox(
        width: 520,
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          mainAxisSize: MainAxisSize.min,
          children: [
            Text('Preset (tolerances only)', style: Theme.of(context).textTheme.titleSmall),
            const SizedBox(height: 6),
            SegmentedButton<PracticePreset>(
              segments: [
                for (final p in PracticePreset.values.where((p) => p != PracticePreset.custom))
                  ButtonSegment(value: p, label: Text(p.label)),
              ],
              selected: {if (s.matchesPreset && s.preset != PracticePreset.custom) s.preset},
              emptySelectionAllowed: true,
              onSelectionChanged: (v) => setState(() => s = v.isEmpty ? s : s.withPreset(v.first)),
            ),
            const SizedBox(height: 8),
            _slider('Timing tolerance', s.timingToleranceBeats, .05, .5, (v) => '${(v * 100).round()} % beat',
                (v) => s = s.copyWith(timingToleranceBeats: v, preset: PracticePreset.custom)),
            _slider('Timing minimum', s.timingMinMs, 10, 200, (v) => '${v.round()} ms',
                (v) => s = s.copyWith(timingMinMs: v, timingMaxMs: v > s.timingMaxMs ? v : null, preset: PracticePreset.custom)),
            _slider('Timing maximum', s.timingMaxMs, 20, 400, (v) => '${v.round()} ms',
                (v) => s = s.copyWith(timingMaxMs: v, timingMinMs: v < s.timingMinMs ? v : null, preset: PracticePreset.custom)),
            _slider('In tune (excellent)', s.intonationExcellentCents, 3, 30, (v) => '±${v.round()} c',
                (v) => s = s.copyWith(intonationExcellentCents: v, preset: PracticePreset.custom)),
            _slider('Good', s.intonationGoodCents, s.intonationExcellentCents, 50, (v) => '±${v.round()} c',
                (v) => s = s.copyWith(intonationGoodCents: v, preset: PracticePreset.custom)),
            _slider('Needs improvement', s.intonationFairCents, s.intonationGoodCents, 80, (v) => '±${v.round()} c',
                (v) => s = s.copyWith(intonationFairCents: v, preset: PracticePreset.custom)),
            _slider('Duration tolerance', s.durationTolerance, .05, .6, (v) => '±${(v * 100).round()} %',
                (v) => s = s.copyWith(durationTolerance: v, preset: PracticePreset.custom)),
            Text(
              'Each tolerance applies only while its criterion (Pitch, Timing, Duration) is on in the evaluation panel.',
              style: Theme.of(context).textTheme.bodySmall,
            ),
            SwitchListTile(
              contentPadding: EdgeInsets.zero,
              title: const Text('Strict (only reliable passages)'),
              subtitle: const Text('Off (Flexible): unreliable notes are skipped individually and never penalised.'),
              value: s.strict,
              onChanged: (v) => setState(() => s = s.copyWith(strict: v)),
            ),
            SwitchListTile(
              contentPadding: EdgeInsets.zero,
              title: const Text('Score-aware detection'),
              subtitle: const Text('Uses the expected note to resolve octave ambiguities, only with acoustic evidence.'),
              value: s.scoreAware,
              onChanged: (v) => setState(() => s = s.copyWith(scoreAware: v)),
            ),
            const Divider(),
            Text('Range', style: Theme.of(context).textTheme.titleSmall),
            Wrap(
              spacing: 8,
              crossAxisAlignment: WrapCrossAlignment.center,
              children: [
                DropdownButton<PracticeScopeKind>(
                  value: s.scope,
                  items: [for (final k in PracticeScopeKind.values) DropdownMenuItem(value: k, child: Text(k.label))],
                  onChanged: (v) => setState(() => s = s.copyWith(scope: v)),
                ),
                if (s.scope == PracticeScopeKind.measures) ...[
                  SizedBox(
                    width: 70,
                    child: TextField(
                      controller: _from,
                      decoration: const InputDecoration(labelText: 'From'),
                      keyboardType: TextInputType.number,
                      onChanged: (v) => setState(() => s = s.copyWith(fromMeasure: int.tryParse(v) ?? 1)),
                    ),
                  ),
                  SizedBox(
                    width: 70,
                    child: TextField(
                      controller: _to,
                      decoration: const InputDecoration(labelText: 'To', hintText: 'end'),
                      keyboardType: TextInputType.number,
                      onChanged: (v) => setState(() => s = s.copyWith(toMeasure: int.tryParse(v) ?? 0)),
                    ),
                  ),
                ],
                DropdownButton<int>(
                  value: s.staff,
                  items: [
                    const DropdownMenuItem(value: -1, child: Text('Staff: automatic')),
                    for (var i = 0; i < 8; i++) DropdownMenuItem(value: i, child: Text('Staff ${i + 1}')),
                  ],
                  onChanged: (v) => setState(() => s = s.copyWith(staff: v)),
                ),
                DropdownButton<int>(
                  value: s.voice,
                  items: [
                    const DropdownMenuItem(value: -1, child: Text('Voice: automatic')),
                    for (var i = 1; i <= 4; i++) DropdownMenuItem(value: i, child: Text('Voice $i')),
                  ],
                  onChanged: (v) => setState(() => s = s.copyWith(voice: v)),
                ),
              ],
            ),
            const Divider(),
            Text('Instrument and timing', style: Theme.of(context).textTheme.titleSmall),
            DropdownButton<Transposition>(
              isExpanded: true,
              value: s.transposition,
              items: [for (final t in Transposition.values) DropdownMenuItem(value: t, child: Text(t.label))],
              onChanged: (v) => setState(() => s = s.copyWith(transposition: v)),
            ),
            Wrap(
              spacing: 12,
              crossAxisAlignment: WrapCrossAlignment.center,
              children: [
                SizedBox(
                  width: 110,
                  child: TextField(
                    controller: _a4,
                    decoration: const InputDecoration(labelText: 'A4 (Hz)'),
                    keyboardType: const TextInputType.numberWithOptions(decimal: true),
                    onChanged: (v) => setState(() => s = s.copyWith(referenceA4: double.tryParse(v) ?? s.referenceA4)),
                  ),
                ),
                SizedBox(
                  width: 170,
                  child: TextField(
                    controller: _latency,
                    decoration: const InputDecoration(
                      labelText: 'Latency compensation (ms)',
                      helperText: 'Audio input + output delay',
                    ),
                    keyboardType: const TextInputType.numberWithOptions(signed: true),
                    onChanged: (v) => setState(() => s = s.copyWith(latencyMs: double.tryParse(v) ?? s.latencyMs)),
                  ),
                ),
                DropdownButton<int>(
                  value: s.algorithm,
                  items: const [
                    DropdownMenuItem(value: 0, child: Text('YIN')),
                    DropdownMenuItem(value: 1, child: Text('McLeod (MPM)')),
                  ],
                  onChanged: (v) => setState(() => s = s.copyWith(algorithm: v)),
                ),
              ],
            ),
            const Divider(),
            Text('Metronome (shared with Follow Score)', style: Theme.of(context).textTheme.titleSmall),
            ListenableBuilder(
              listenable: m,
              builder: (context, _) => Column(
                children: [
                  Row(
                    children: [
                      const Expanded(child: Text('Count-in (bars)')),
                      DropdownButton<int>(
                        value: m.countIn.clamp(0, 4),
                        items: [for (var i = 0; i <= 4; i++) DropdownMenuItem(value: i, child: Text('$i'))],
                        onChanged: (v) => m.change((x) => x.countIn = v ?? 0),
                      ),
                    ],
                  ),
                  SwitchListTile(
                    contentPadding: EdgeInsets.zero,
                    title: const Text('Audible metronome'),
                    subtitle: const Text('Off: visual beat only. Use headphones to keep clicks out of the microphone.'),
                    value: m.followSound && !m.visualOnly,
                    onChanged: (v) => m.change((x) {
                      x.followSound = v;
                      if (v) x.visualOnly = false;
                    }),
                  ),
                ],
              ),
            ),
            if (invalid != null)
              Text(invalid, style: TextStyle(color: Theme.of(context).colorScheme.error)),
          ],
        ),
      ),
      actions: [
        TextButton(onPressed: () => Navigator.pop(context), child: const Text('Cancel')),
        FilledButton(
          onPressed: invalid != null
              ? null
              : () {
                  widget.state.performance.updateSettings(s);
                  Navigator.pop(context);
                },
          child: const Text('Apply'),
        ),
      ],
    );
  }
}

// --- report ------------------------------------------------------------------------------

Future<void> showPerformanceReport(BuildContext context, AppState state) {
  final phone = MediaQuery.sizeOf(context).width < 600;
  final body = ListenableBuilder(
    listenable: state.performance,
    builder: (context, _) => PerformanceReportView(state: state),
  );
  return phone
      ? Navigator.of(context).push(MaterialPageRoute<void>(
          fullscreenDialog: true,
          builder: (context) => Scaffold(appBar: AppBar(title: const Text('Performance report')), body: body),
        ))
      : showDialog<void>(
          context: context,
          builder: (context) => Dialog(
            child: ConstrainedBox(
              constraints: const BoxConstraints(maxWidth: 760, maxHeight: 720),
              child: Column(
                children: [
                  ListTile(
                    title: const Text('Performance report'),
                    trailing: IconButton(icon: const Icon(Icons.close), onPressed: () => Navigator.pop(context)),
                  ),
                  Expanded(child: body),
                ],
              ),
            ),
          ),
        );
}

class PerformanceReportView extends StatelessWidget {
  const PerformanceReportView({super.key, required this.state});
  final AppState state;

  @override
  Widget build(BuildContext context) {
    final c = state.performance;
    final s = c.summary;
    final theme = Theme.of(context);
    final on = c.sessionCriteria;
    if (!s.available) return const Center(child: Text('No evaluation yet.'));
    Widget metric(String name, MetricSummary m) => Card.outlined(
      child: Padding(
        padding: const EdgeInsets.all(10),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            Text(name, style: theme.textTheme.labelMedium),
            Text(
              !m.enabled ? 'Not evaluated' : m.available ? '${m.percent.toStringAsFixed(0)} %' : 'Not available',
              style: m.enabled ? theme.textTheme.titleLarge : theme.textTheme.titleMedium?.copyWith(color: theme.disabledColor),
            ),
            Text(
              !m.enabled
                  ? 'not part of the score'
                  : m.available
                  ? '${m.good} of ${m.measured} · ${m.weight > 0 ? 'weight ${m.effectiveWeight.toStringAsFixed(0)} %' : 'information only'}'
                  : 'too few measurable notes',
              style: theme.textTheme.bodySmall,
            ),
          ],
        ),
      ),
    );
    final recs = recommendations(s, bpm: c.bpmUsed.toDouble());
    final range = c.difficultRange();
    return ListView(
      padding: const EdgeInsets.all(16),
      children: [
        Row(
          crossAxisAlignment: CrossAxisAlignment.end,
          children: [
            Text(
              s.insufficientData ? 'Insufficient data' : s.overall.toStringAsFixed(0),
              key: const ValueKey('pe-overall'),
              style: theme.textTheme.displaySmall,
            ),
            const SizedBox(width: 8),
            if (!s.insufficientData) Text('/ 100', style: theme.textTheme.titleMedium),
            const Spacer(),
            Text('${c.bpmMin == c.bpmMax ? '${c.bpmUsed}' : '${c.bpmMin}–${c.bpmMax}'} BPM · ${c.sessionSettings.mode.label} · ${c.sessionSettings.preset.label}',
                style: theme.textTheme.bodySmall),
          ],
        ),
        Text('Evaluated: ${on.label}', key: const ValueKey('pe-report-criteria'), style: theme.textTheme.bodySmall),
        Text(
          'Coverage ${(s.coverage * 100).toStringAsFixed(0)} %: ${s.evaluatedNotes} of ${s.expectedNotes} notes evaluated'
          '${s.excluded > 0 ? ', ${s.excluded} not evaluable (score information unreliable)' : ''}'
          '${s.extraPenalty > 0 ? ' · extra-note penalty −${s.extraPenalty.toStringAsFixed(1)}' : ''}',
          style: theme.textTheme.bodySmall,
        ),
        if (s.weightNote.isNotEmpty) Text(s.weightNote, style: theme.textTheme.bodySmall),
        if (c.notice != null) Text(c.notice!, style: theme.textTheme.bodySmall),
        const SizedBox(height: 10),
        Wrap(
          spacing: 8,
          runSpacing: 8,
          children: [
            SizedBox(width: 165, child: metric('Pitch', s.pitch)),
            SizedBox(width: 165, child: metric('Timing', s.rhythm)),
            SizedBox(width: 165, child: metric('Duration', s.duration)),
            if (on.evaluatePitch) SizedBox(width: 165, child: metric('Intonation', s.intonation)),
          ],
        ),
        const SizedBox(height: 10),
        Text(
          '${on.evaluatePitch ? '${s.correct} correct · ${s.wrong} wrong · ${s.octaveErrors} octave' : '${s.played} played'} · ${s.missed} missed · '
          '${s.uncertain} uncertain · ${s.excluded} not evaluated · ${s.extraNotes} extra'
          '${on.evaluateTiming ? ' · ${s.early} early · ${s.late} late' : ''}',
          style: theme.textTheme.bodyMedium,
        ),
        const SizedBox(height: 12),
        Text('Recommendations', style: theme.textTheme.titleSmall),
        for (final r in recs)
          Padding(
            padding: const EdgeInsets.only(top: 4),
            child: Row(
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [const Text('•  '), Expanded(child: Text(r))],
            ),
          ),
        const SizedBox(height: 12),
        Wrap(
          spacing: 8,
          runSpacing: 8,
          children: [
            FilledButton.icon(
              key: const ValueKey('pe-retry'),
              onPressed: () {
                Navigator.maybePop(context);
                c.updateSettings(c.settings.copyWith(scope: PracticeScopeKind.entireScore));
                c.start();
              },
              icon: const Icon(Icons.replay_rounded),
              label: const Text('Retry entire'),
            ),
            OutlinedButton.icon(
              key: const ValueKey('pe-retry-passage'),
              onPressed: () async {
                final picked = await _pickRange(context, c.timeline);
                if (picked == null || !context.mounted) return;
                Navigator.maybePop(context);
                c.retryMeasures(picked.$1, picked.$2);
              },
              icon: const Icon(Icons.content_cut_rounded),
              label: const Text('Retry passage'),
            ),
            OutlinedButton.icon(
              key: const ValueKey('pe-difficult'),
              onPressed: range == null
                  ? null
                  : () {
                      Navigator.maybePop(context);
                      c.retryMeasures(range.$1, range.$2);
                    },
              icon: const Icon(Icons.fitness_center_rounded),
              label: Text(range == null ? 'Practice difficult measures' : 'Practice measures ${range.$1}–${range.$2}'),
            ),
            OutlinedButton.icon(
              onPressed: () => Navigator.maybePop(context),
              icon: const Icon(Icons.library_music_outlined),
              label: const Text('Return to score'),
            ),
            OutlinedButton.icon(
              key: const ValueKey('pe-export-json'),
              onPressed: () => _export(context, state, json: true),
              icon: const Icon(Icons.data_object_rounded),
              label: const Text('Export JSON'),
            ),
            OutlinedButton.icon(
              key: const ValueKey('pe-export-csv'),
              onPressed: () => _export(context, state, json: false),
              icon: const Icon(Icons.table_chart_outlined),
              label: const Text('Export CSV'),
            ),
          ],
        ),
        const SizedBox(height: 16),
        Text('Measures', style: theme.textTheme.titleSmall),
        if (s.difficultMeasures.isEmpty) const Text('No problems found in any measure.'),
        for (final m in s.measures.where((m) => m.hasProblems || m.uncertain > 0))
          ListTile(
            dense: true,
            contentPadding: EdgeInsets.zero,
            leading: CircleAvatar(radius: 14, child: Text('${m.number}', style: const TextStyle(fontSize: 11))),
            title: Text(m.problemLabels.join(', ')),
            subtitle: Text('${on.evaluatePitch ? '${m.correct} of ${m.evaluated} correct' : '${m.played} of ${m.evaluated} played'}${m.excluded > 0 ? ', ${m.excluded} not evaluable' : ''}'),
            trailing: const Icon(Icons.chevron_right_rounded),
            onTap: () {
              _showMeasure(state, m.number);
              Navigator.maybePop(context);
            },
          ),
      ],
    );
  }
}

/// Shows measure [number] on the score and selects its first problem note.
void _showMeasure(AppState state, int number) {
  final c = state.performance;
  final measure = c.timeline.measures.where((m) => m.number == number).firstOrNull;
  if (measure == null) return;
  state.metronome.setStartPosition(measure.startQuarters);
  if (measure.renderedPage > 0) state.preview.setPage(measure.renderedPage);
  for (var i = 0; i < c.timeline.notes.length; i++) {
    final n = c.timeline.notes[i];
    if (n.measure != number || n.rest) continue;
    final r = c.results[i];
    if (r != null && r.problems.isNotEmpty) {
      c.selectNote(i);
      return;
    }
  }
  c.selectNote(null);
}

Future<(int, int)?> _pickRange(BuildContext context, PracticeTimeline t) async {
  if (t.measures.isEmpty) return null;
  final first = t.measures.first.number, last = t.measures.last.number;
  var range = RangeValues(first.toDouble(), last.toDouble());
  return showDialog<(int, int)>(
    context: context,
    builder: (context) => StatefulBuilder(
      builder: (context, set) => AlertDialog(
        title: const Text('Retry passage'),
        content: Column(
          mainAxisSize: MainAxisSize.min,
          children: [
            Text('Measures ${range.start.round()} to ${range.end.round()}'),
            if (last > first)
              RangeSlider(
                values: range,
                min: first.toDouble(),
                max: last.toDouble(),
                divisions: last - first,
                onChanged: (v) => set(() => range = v),
              ),
          ],
        ),
        actions: [
          TextButton(onPressed: () => Navigator.pop(context), child: const Text('Cancel')),
          FilledButton(
            onPressed: () => Navigator.pop(context, (range.start.round(), range.end.round())),
            child: const Text('Start'),
          ),
        ],
      ),
    ),
  );
}

Future<void> _export(BuildContext context, AppState state, {required bool json}) async {
  final messenger = ScaffoldMessenger.of(context);
  final ext = json ? 'json' : 'csv';
  final mime = json ? 'application/json' : 'text/csv';
  final stamp = DateTime.now().toIso8601String().replaceAll(':', '-').split('.').first;
  final name = 'performance-evaluation-$stamp.$ext';
  try {
    final export = state.performance.export(title: state.documentPath ?? 'Score');
    final content = json ? export.toJson() : export.toCsv();
    String? path;
    if (Platform.isAndroid) {
      path = await AndroidStorage.instance.chooseSaveFile(name, mime);
    } else {
      final location = await getSaveLocation(
        suggestedName: name,
        acceptedTypeGroups: [XTypeGroup(label: ext.toUpperCase(), extensions: [ext], mimeTypes: [mime])],
        confirmButtonText: 'Save',
      );
      path = location?.path;
      if (path != null && !path.toLowerCase().endsWith('.$ext')) path = '$path.$ext';
    }
    if (path == null) return;
    await File(path).writeAsString(content);
    if (Platform.isAndroid && AndroidStorage.instance.isStaged(path)) {
      await AndroidStorage.instance.commit(path);
    }
    messenger.showSnackBar(SnackBar(content: Text('Exported the evaluation as ${ext.toUpperCase()}.')));
  } catch (e) {
    messenger.showSnackBar(SnackBar(content: Text('Export failed: $e')));
  }
}
