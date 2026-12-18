// The Recognition workspace: every technical OMR tool in one dedicated
// full-screen page (touch layouts), away from the musician-facing score
// workspace. The panels are the existing desktop ones (pipeline, progress,
// log, warnings, errors, statistics, inspector, properties, overlays); the
// overview cards call the existing AppState / AppCommands operations. The
// score workspace stays mounted underneath: nothing is reloaded.

import 'package:flutter/material.dart';

import '../../models/pipeline.dart';
import '../../state/app_state.dart';
import '../../state/correction.dart';
import '../actions.dart';
import '../app_scope.dart';
import '../bottom_panel.dart';
import '../design/components.dart';
import '../design/tokens.dart';
import '../digital_score.dart' show GenerateScoreButton;
import '../overlay_controls.dart';
import '../parameters_dialog.dart';
import '../pipeline_panel.dart';
import '../right_sidebar.dart';

/// What the musician should know about the recognition: page warnings,
/// errors and an uncertain digital score.
class RecognitionHealth {
  const RecognitionHealth(this.warnings, this.errors, this.uncertainScore);
  final int warnings, errors;
  final bool uncertainScore;

  static RecognitionHealth of(AppState s) {
    if (!s.hasDocument) return const RecognitionHealth(0, 0, false);
    final pv = s.preview;
    final d = pv.result?.diagnostics;
    return RecognitionHealth(
      recognitionWarningCount(s),
      recognitionErrorCount(s),
      pv.status == PreviewStatus.readyWithWarnings ||
          pv.outdated ||
          (d?.draftIncomplete ?? false),
    );
  }

  bool get needsAttention => errors > 0 || warnings > 0 || uncertainScore;

  String get shortLabel => errors > 0
      ? '$errors error${errors == 1 ? '' : 's'}'
      : warnings > 0
      ? '$warnings warning${warnings == 1 ? '' : 's'}'
      : 'Check score';

  String get description => [
    if (errors > 0) '$errors recognition error${errors == 1 ? '' : 's'}',
    if (warnings > 0) '$warnings warning${warnings == 1 ? '' : 's'}',
    if (uncertainScore) 'the digital score has uncertain or incomplete results',
  ].join(', ');
}

/// Tabs of the workspace.
enum RecognitionTab {
  overview('Overview', Icons.dashboard_outlined),
  pipeline('Pipeline', Icons.account_tree_outlined),
  messages('Messages', Icons.forum_outlined),
  inspector('Inspector', Icons.info_outline_rounded),
  overlays('Overlays', Icons.layers_outlined);

  const RecognitionTab(this.label, this.icon);
  final String label;
  final IconData icon;
}

Future<void> openRecognitionWorkspace(
  BuildContext context, {
  RecognitionTab tab = RecognitionTab.overview,
}) => Navigator.of(context).push(
  MaterialPageRoute<void>(
    builder: (_) => RecognitionWorkspacePage(initialTab: tab),
  ),
);

class RecognitionWorkspacePage extends StatelessWidget {
  const RecognitionWorkspacePage({
    super.key,
    this.initialTab = RecognitionTab.overview,
  });
  final RecognitionTab initialTab;

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    return DefaultTabController(
      length: RecognitionTab.values.length,
      initialIndex: initialTab.index,
      child: Scaffold(
        appBar: AppBar(
          leading: IconButton(
            key: const ValueKey('recognition-back'),
            tooltip: 'Back to the score',
            icon: const Icon(Icons.arrow_back_rounded),
            onPressed: () => Navigator.pop(context),
          ),
          title: const Text('Recognition'),
          actions: [
            if (s.running)
              Padding(
                padding: const EdgeInsets.only(right: 8),
                child: TextButton.icon(
                  onPressed: s.cancelRun,
                  icon: const Icon(Icons.stop_rounded),
                  label: const Text('Stop'),
                ),
              ),
          ],
          bottom: TabBar(
            isScrollable: true,
            tabAlignment: TabAlignment.start,
            tabs: [
              for (final t in RecognitionTab.values)
                Tab(icon: Icon(t.icon, size: 20), text: t.label, height: 60),
            ],
          ),
        ),
        body: Column(
          children: [
            if (s.running) const LinearProgressIndicator(minHeight: 3),
            const Expanded(
              child: TabBarView(
                children: [
                  _Overview(),
                  PipelinePanel(),
                  BottomPanel(),
                  RightSidebar(),
                  OverlayControls(),
                ],
              ),
            ),
          ],
        ),
      ),
    );
  }
}

class _Overview extends StatelessWidget {
  const _Overview();

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final cmd = AppCommands(context);
    final theme = Theme.of(context);
    final health = RecognitionHealth.of(s);
    final doc = s.hasDocument;
    final idle = !s.running;
    final done = s.current == null
        ? 0
        : Stage.values
              .where((st) => s.current!.state(st) == StageState.completed)
              .length;
    void back(VoidCallback f) {
      Navigator.pop(context);
      f();
    }

    Widget action(
      IconData icon,
      String title,
      String subtitle,
      VoidCallback? onTap, {
      ModeAccent accent = ModeAccent.read,
      Key? key,
    }) => ListTile(
      key: key,
      enabled: onTap != null,
      leading: IconBadge(icon: icon, accent: accent, size: 40),
      title: Text(title),
      subtitle: Text(subtitle),
      minVerticalPadding: 10,
      onTap: onTap,
    );

    return LayoutBuilder(
      builder: (context, box) {
        final two = box.maxWidth >= 760;
        final status = NavaCard(
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: [
              Row(
                children: [
                  const IconBadge(
                    icon: Icons.auto_awesome_rounded,
                    accent: ModeAccent.read,
                  ),
                  const SizedBox(width: NavaSpace.md),
                  Expanded(
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.start,
                      children: [
                        Text('Status', style: theme.textTheme.titleMedium),
                        Text(
                          s.running
                              ? '${s.activeRun?.description ?? 'Recognition'}'
                                    '${s.runStage != null ? ' · ${s.runStage!.label}' : ''}'
                              : s.lastRunSummary ??
                                    (s.engineAvailable
                                        ? 'Ready'
                                        : 'Engine not available'),
                          style: theme.textTheme.bodySmall,
                        ),
                      ],
                    ),
                  ),
                ],
              ),
              const SizedBox(height: NavaSpace.md),
              Text(
                'Page ${s.currentPage + 1}: $done of ${Stage.values.length} stages complete',
                style: theme.textTheme.labelLarge,
              ),
              const SizedBox(height: 6),
              ClipRRect(
                borderRadius: BorderRadius.circular(8),
                child: LinearProgressIndicator(
                  minHeight: 8,
                  value: s.running && s.runStagesPlanned > 0
                      ? s.runStagesDone / s.runStagesPlanned
                      : done / Stage.values.length,
                ),
              ),
              const SizedBox(height: NavaSpace.md),
              Wrap(
                spacing: NavaSpace.sm,
                runSpacing: NavaSpace.sm,
                children: [
                  StatusPill(
                    icon: Icons.warning_amber_rounded,
                    label: '${health.warnings} warnings',
                    accent: health.warnings > 0
                        ? ModeAccent.warning
                        : ModeAccent.practice,
                    onTap: () =>
                        DefaultTabController.of(context)
                            .animateTo(RecognitionTab.messages.index),
                  ),
                  StatusPill(
                    icon: Icons.error_outline_rounded,
                    label: '${health.errors} errors',
                    accent: health.errors > 0
                        ? ModeAccent.danger
                        : ModeAccent.practice,
                    onTap: () =>
                        DefaultTabController.of(context)
                            .animateTo(RecognitionTab.messages.index),
                  ),
                  StatusPill(
                    icon: health.uncertainScore
                        ? Icons.help_outline_rounded
                        : Icons.check_circle_outline_rounded,
                    label: 'Digital score: ${s.preview.status.label}',
                    accent: health.uncertainScore
                        ? ModeAccent.warning
                        : ModeAccent.read,
                  ),
                ],
              ),
              const SizedBox(height: NavaSpace.md),
              const Align(
                alignment: Alignment.centerLeft,
                child: GenerateScoreButton(),
              ),
            ],
          ),
        );
        final actions = NavaCard(
          padding: const EdgeInsets.symmetric(vertical: NavaSpace.sm),
          child: Column(
            children: [
              action(
                Icons.play_arrow_rounded,
                'Recognise this page',
                'Run every stage on page ${s.currentPage + 1}',
                doc && idle ? cmd.runPage : null,
                accent: ModeAccent.practice,
                key: const ValueKey('recognition-run-page'),
              ),
              action(
                Icons.fast_forward_rounded,
                'Recognise all pages',
                'Run every stage on the ${s.pageCount} pages',
                doc && idle ? cmd.runAll : null,
                accent: ModeAccent.practice,
              ),
              action(
                Icons.stop_rounded,
                'Stop',
                'Stop after the current stage',
                s.running ? cmd.stop : null,
                accent: ModeAccent.danger,
              ),
              action(
                Icons.edit_note_rounded,
                s.correcting
                    ? 'Finish correcting'
                    : 'Correct recognition results',
                'Add, move, delete and link recognised symbols on the page',
                doc
                    ? () => back(() {
                        if (s.correcting) {
                          s.setMode(InteractionMode.inspection);
                        } else {
                          s.preview.setMode(ScoreMode.recognition);
                          s.setMode(InteractionMode.correction);
                        }
                      })
                    : null,
                accent: ModeAccent.edit,
              ),
              action(
                Icons.tune_rounded,
                'Recognition parameters',
                'Thresholds and options of the engine',
                s.engineAvailable ? () => showParametersDialog(context) : null,
              ),
              action(
                Icons.file_download_outlined,
                'Export recognition results',
                'JSON, images and reports of every stage',
                doc && idle ? cmd.exportResults : null,
              ),
              action(
                Icons.delete_sweep_outlined,
                'Clear log',
                'Remove the messages of the log',
                s.clearLog,
              ),
            ],
          ),
        );
        return ListView(
          padding: const EdgeInsets.all(NavaSpace.lg),
          children: [
            if (health.needsAttention)
              Padding(
                padding: const EdgeInsets.only(bottom: NavaSpace.md),
                child: NavaCard(
                  color: ModeAccent.warning.container(context),
                  child: Row(
                    children: [
                      Icon(
                        Icons.warning_amber_rounded,
                        color: ModeAccent.warning.foreground(context),
                      ),
                      const SizedBox(width: NavaSpace.md),
                      Expanded(
                        child: Text(
                          'Please review: ${health.description}.',
                          style: theme.textTheme.bodyMedium?.copyWith(
                            color: ModeAccent.warning.foreground(context),
                            fontWeight: FontWeight.w600,
                          ),
                        ),
                      ),
                    ],
                  ),
                ),
              ),
            if (two)
              Row(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  Expanded(child: status),
                  const SizedBox(width: NavaSpace.lg),
                  Expanded(child: actions),
                ],
              )
            else ...[
              status,
              const SizedBox(height: NavaSpace.lg),
              actions,
            ],
          ],
        );
      },
    );
  }
}
