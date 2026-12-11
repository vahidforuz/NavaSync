import 'package:flutter/material.dart';

import '../models/pipeline.dart';
import 'app_scope.dart';
import 'left_sidebar.dart';

/// Recognition pipeline of the current page: state and time of each stage.
class PipelinePanel extends StatelessWidget {
  const PipelinePanel({super.key});

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final theme = Theme.of(context);
    final pr = s.current;
    return ListView(
      padding: const EdgeInsets.symmetric(vertical: 4),
      children: [
        for (final stage in Stage.values)
          ListTile(
            dense: true,
            leading: StageStateChip(
                s.running && s.runPage == s.currentPage && s.runStage == stage ? StageState.running : (pr?.state(stage) ?? StageState.unavailable)),
            title: Text('${stage.id}. ${stage.label}'),
            subtitle: Text(stage.description, style: theme.textTheme.labelSmall),
            trailing: (pr?.stages[stage]?.elapsedMs ?? 0) > 0
                ? Text('${pr!.stages[stage]!.elapsedMs.toStringAsFixed(1)} ms', style: theme.textTheme.labelSmall)
                : null,
          ),
      ],
    );
  }
}
