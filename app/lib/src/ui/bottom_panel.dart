import 'package:flutter/material.dart';

import '../models/pipeline.dart';
import '../models/recognition.dart';
import '../state/app_state.dart';
import '../state/log.dart';
import 'app_scope.dart';
import 'theme.dart';

class BottomPanel extends StatelessWidget {
  const BottomPanel({super.key});

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final warnings = _allWarnings(s).length;
    final errors = _allErrors(s).length;
    return DefaultTabController(
      length: 5,
      child: Column(
        children: [
          TabBar(
            isScrollable: true,
            tabAlignment: TabAlignment.start,
            tabs: [
              const Tab(height: 30, text: 'Progress'),
              const Tab(height: 30, text: 'Log'),
              Tab(height: 30, text: 'Warnings ($warnings)'),
              Tab(height: 30, text: 'Errors ($errors)'),
              const Tab(height: 30, text: 'Statistics'),
            ],
          ),
          const Expanded(
            child: TabBarView(children: [ProgressView(), LogView(), WarningsView(), ErrorsView(), StatisticsView()]),
          ),
        ],
      ),
    );
  }
}

List<String> _allWarnings(AppState s) {
  final out = <String>[];
  for (var i = 0; i < s.pageCount; i++) {
    final pr = s.page(i);
    if (pr == null) continue;
    for (final w in pr.warnings) {
      out.add('Page ${i + 1} · $w');
    }
  }
  return out;
}

List<String> _allErrors(AppState s) {
  final out = <String>[];
  for (var i = 0; i < s.pageCount; i++) {
    final pr = s.page(i);
    if (pr == null) continue;
    for (final e in pr.errors) {
      out.add('Page ${i + 1} · $e');
    }
  }
  for (final l in s.log.where((l) => l.level == LogLevel.error)) {
    out.add(l.toString());
  }
  return out;
}

class ProgressView extends StatelessWidget {
  const ProgressView({super.key});

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final theme = Theme.of(context);
    final run = s.activeRun;
    if (run == null) {
      return Padding(
        padding: const EdgeInsets.all(12),
        child: Text(s.lastRunSummary ?? 'Idle.', style: theme.textTheme.bodySmall),
      );
    }
    final elapsed = DateTime.now().difference(s.runStarted ?? DateTime.now());
    final planned = s.runStagesPlanned;
    return Padding(
      padding: const EdgeInsets.all(12),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: [
          Text(run.description, style: theme.textTheme.titleSmall),
          const SizedBox(height: 6),
          // Determinate only in completed stages, which the engine reports;
          // there is no progress information inside a stage.
          LinearProgressIndicator(value: planned == 0 ? null : s.runStagesDone / planned),
          const SizedBox(height: 6),
          Text(
            [
              if (s.runPage != null) 'Page ${s.runPage! + 1}',
              if (s.runStage != null) 'stage: ${s.runStage!.label}',
              '${s.runStagesDone} of $planned stages completed',
              '${(elapsed.inMilliseconds / 1000).toStringAsFixed(1)} s',
              if (s.cancelRequested) 'cancelling after the current stage…',
            ].join(' · '),
            style: theme.textTheme.bodySmall,
          ),
        ],
      ),
    );
  }
}

class LogView extends StatelessWidget {
  const LogView({super.key});

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final theme = Theme.of(context);
    final entries = s.log;
    return ListView.builder(
      key: const ValueKey('log-list'),
      reverse: true,
      padding: const EdgeInsets.symmetric(horizontal: 8, vertical: 4),
      itemCount: entries.length,
      itemBuilder: (context, i) {
        final e = entries[entries.length - 1 - i];
        final color = switch (e.level) {
          LogLevel.error => theme.colorScheme.error,
          LogLevel.warning => const Color(0xFFE65100),
          LogLevel.trace || LogLevel.debug => theme.colorScheme.outline,
          _ => null,
        };
        return SelectableText(e.toString(),
            style: theme.textTheme.bodySmall?.copyWith(fontFamily: 'monospace', color: color, fontSize: 12));
      },
    );
  }
}

class _Lines extends StatelessWidget {
  const _Lines(this.lines, this.empty, {this.icon, this.color});
  final List<String> lines;
  final String empty;
  final IconData? icon;
  final Color? color;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    if (lines.isEmpty) {
      return Padding(padding: const EdgeInsets.all(12), child: Text(empty, style: theme.textTheme.bodySmall));
    }
    return ListView.builder(
      padding: const EdgeInsets.symmetric(horizontal: 8, vertical: 4),
      itemCount: lines.length,
      itemBuilder: (context, i) => Row(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: [
          if (icon != null) Padding(padding: const EdgeInsets.only(right: 6, top: 2), child: Icon(icon, size: 14, color: color)),
          Expanded(child: SelectableText(lines[i], style: theme.textTheme.bodySmall)),
        ],
      ),
    );
  }
}

class WarningsView extends StatelessWidget {
  const WarningsView({super.key});
  @override
  Widget build(BuildContext context) =>
      _Lines(_allWarnings(AppScope.of(context)), 'No warnings.', icon: Icons.warning_amber, color: const Color(0xFFE65100));
}

class ErrorsView extends StatelessWidget {
  const ErrorsView({super.key});
  @override
  Widget build(BuildContext context) => _Lines(_allErrors(AppScope.of(context)), 'No errors.',
      icon: Icons.error_outline, color: Theme.of(context).colorScheme.error);
}

/// Statistics of the current page, from the engine's recognition report and
/// stage timings.
class StatisticsView extends StatelessWidget {
  const StatisticsView({super.key});

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final theme = Theme.of(context);
    final pr = s.current;
    if (pr == null) return const SizedBox.shrink();
    final counts = <SymbolKind, List<RecognizedSymbol>>{};
    for (final sym in pr.symbols) {
      counts.putIfAbsent(sym.kind, () => []).add(sym);
    }
    final timings = [
      for (final st in Stage.values)
        if ((pr.stages[st]?.elapsedMs ?? 0) > 0) (st, pr.stages[st]!),
    ];
    final total = timings.fold<double>(0, (a, t) => a + t.$2.elapsedMs);
    final style = theme.textTheme.bodySmall;
    return LayoutBuilder(builder: (context, box) {
      // Each column may use the full width; its lines wrap instead of
      // overflowing in a narrow window.
      final maxWidth = (box.maxWidth - 16).clamp(0.0, double.infinity);
      Widget column(Widget child) => ConstrainedBox(constraints: BoxConstraints(maxWidth: maxWidth), child: child);
      return ListView(
      padding: const EdgeInsets.all(8),
      children: [
        Wrap(
          spacing: 24,
          runSpacing: 8,
          crossAxisAlignment: WrapCrossAlignment.start,
          children: [
            column(Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                Text('Symbols on page ${s.currentPage + 1}${pr.restored ? ' (restored)' : ''}', style: theme.textTheme.labelLarge),
                if (pr.symbols.isEmpty) Text('No recognition results.', style: style),
                for (final e in counts.entries)
                  Row(mainAxisSize: MainAxisSize.min, children: [
                    Container(width: 10, height: 10, color: symbolColor(e.key)),
                    const SizedBox(width: 6),
                    Flexible(
                      child: Text(
                        '${e.key.label}: ${e.value.length} · mean confidence '
                        '${(e.value.fold<double>(0, (a, x) => a + x.confidence) / e.value.length).toStringAsFixed(3)}'
                        ' · ambiguous ${e.value.where((x) => x.status != 'recognized').length}',
                        style: style,
                      ),
                    ),
                  ]),
                if (pr.symbols.isNotEmpty) Text('Relationships: ${pr.relationships.length}', style: style),
              ],
            )),
            column(Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                Text('Stage timings (engine)', style: theme.textTheme.labelLarge),
                if (timings.isEmpty) Text('No stage has run.', style: style),
                for (final (st, rec) in timings) Text('${st.label}: ${rec.elapsedMs.toStringAsFixed(1)} ms', style: style),
                if (timings.isNotEmpty) Text('Total: ${total.toStringAsFixed(1)} ms', style: style),
              ],
            )),
          ],
        ),
      ],
    );
    });
  }
}

/// Recognition warnings of every page (the Warnings tab's count).
int recognitionWarningCount(AppState s) => _allWarnings(s).length;

/// Recognition errors of every page and logged errors (the Errors tab's
/// count).
int recognitionErrorCount(AppState s) => _allErrors(s).length;
