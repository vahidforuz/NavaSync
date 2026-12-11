import 'package:flutter/material.dart';

import '../models/pipeline.dart';
import 'app_scope.dart';
import 'pipeline_panel.dart';
import 'theme.dart';

class LeftSidebar extends StatelessWidget {
  const LeftSidebar({super.key});

  @override
  Widget build(BuildContext context) {
    return const DefaultTabController(
      length: 2,
      child: Column(
        children: [
          TabBar(
            tabs: [
              Tab(height: 34, text: 'Pages'),
              Tab(height: 34, text: 'Pipeline'),
            ],
          ),
          Expanded(child: TabBarView(children: [PagesPanel(), PipelinePanel()])),
        ],
      ),
    );
  }
}

class PagesPanel extends StatelessWidget {
  const PagesPanel({super.key});

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final theme = Theme.of(context);
    if (!s.hasDocument) {
      return Center(child: Text('No document', style: theme.textTheme.bodySmall));
    }
    return ListView.builder(
      key: const ValueKey('pages-list'),
      padding: const EdgeInsets.all(8),
      itemCount: s.pageCount,
      itemBuilder: (context, i) {
        s.requestThumbnail(i);
        final thumb = s.thumbnails[i];
        final selected = i == s.currentPage;
        final pr = s.page(i);
        final done = pr == null ? 0 : Stage.values.where((st) => pr.state(st) == StageState.completed).length;
        final restored = pr?.restored ?? false;
        final failed = pr?.errors.isNotEmpty ?? false;
        return Padding(
          padding: const EdgeInsets.only(bottom: 8),
          child: Material(
            color: selected ? theme.colorScheme.primaryContainer : theme.colorScheme.surfaceContainerLow,
            borderRadius: BorderRadius.circular(6),
            child: InkWell(
              key: ValueKey('page-thumb-$i'),
              borderRadius: BorderRadius.circular(6),
              onTap: () => s.goToPage(i),
              child: Padding(
                padding: const EdgeInsets.all(6),
                child: Column(
                  children: [
                    SizedBox(
                      height: 150,
                      child: thumb == null
                          ? const Center(child: SizedBox(width: 20, height: 20, child: CircularProgressIndicator(strokeWidth: 2)))
                          : RawImage(image: thumb, fit: BoxFit.contain),
                    ),
                    const SizedBox(height: 4),
                    Row(
                      children: [
                        Text('Page ${i + 1}', style: theme.textTheme.labelMedium),
                        const Spacer(),
                        if (failed) Icon(Icons.error, size: 14, color: theme.colorScheme.error),
                        Text(
                          restored ? 'restored' : '$done/${Stage.values.length} stages',
                          style: theme.textTheme.labelSmall?.copyWith(color: theme.colorScheme.outline),
                        ),
                      ],
                    ),
                  ],
                ),
              ),
            ),
          ),
        );
      },
    );
  }
}

/// Compact stage state indicator.
class StageStateChip extends StatelessWidget {
  const StageStateChip(this.state, {super.key});
  final StageState state;

  @override
  Widget build(BuildContext context) {
    final c = stageStateColor(state, Theme.of(context).colorScheme);
    return Tooltip(
      message: state.label,
      child: Icon(stageStateIcon(state), size: 16, color: c),
    );
  }
}
