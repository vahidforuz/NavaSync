import 'package:flutter/material.dart';

import '../models/pipeline.dart';
import '../preview/svg_scene.dart';
import '../state/app_state.dart';
import 'app_scope.dart';
import 'page_actions.dart';
import 'panel_header.dart';
import 'pipeline_panel.dart';
import 'theme.dart';

class LeftSidebar extends StatefulWidget {
  const LeftSidebar({super.key, this.onCollapse});

  /// Hides the panel (header collapse button); null: no button.
  final VoidCallback? onCollapse;

  @override
  State<LeftSidebar> createState() => _LeftSidebarState();
}

class _LeftSidebarState extends State<LeftSidebar>
    with TickerProviderStateMixin {
  TabController? _tabs;

  /// Feature 20: the Pipeline tab (individual stages) is one of the
  /// advanced recognition tools; the default interface shows the pages.
  TabController _controller(AppState s, int length) {
    final current = _tabs;
    if (current != null && current.length == length) return current;
    current?.dispose();
    // Reopens on the tab it was closed on.
    final c = TabController(
      length: length,
      vsync: this,
      initialIndex: s.leftPanelTab.clamp(0, length - 1),
    );
    c.addListener(() => s.leftPanelTab = c.index);
    return _tabs = c;
  }

  @override
  void dispose() {
    _tabs?.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final advanced = s.recognitionSettings.advancedTools;
    final tabs = _controller(s, advanced ? 2 : 1);
    return Column(
      children: [
        PanelHeader(
          side: PanelSide.left,
          onCollapse: widget.onCollapse,
          tabBar: TabBar(
            controller: tabs,
            tabs: [
              const Tab(height: 34, text: 'Pages'),
              if (advanced) const Tab(height: 34, text: 'Pipeline'),
            ],
          ),
        ),
        Expanded(
          child: TabBarView(
            controller: tabs,
            children: [const PagesPanel(), if (advanced) const PipelinePanel()],
          ),
        ),
      ],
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
      return Center(
        child: Text('No document', style: theme.textTheme.bodySmall),
      );
    }
    // Step 16.9: in Digital score mode, the pages of the digital score
    // (their number follows the music, not the imported document).
    if (s.pageNavigation.isDigital) return _DigitalPages(state: s);
    return Column(
      children: [
        PageActionsHeader(state: s, page: s.currentPage),
        Expanded(child: _scannedPages(context, s, theme)),
      ],
    );
  }

  Widget _scannedPages(BuildContext context, AppState s, ThemeData theme) {
    return ListView.builder(
      key: const ValueKey('pages-list'),
      padding: const EdgeInsets.all(8),
      itemCount: s.pageCount,
      itemBuilder: (context, i) {
        s.requestThumbnail(i);
        final thumb = s.thumbnails[i];
        final selected = i == s.currentPage;
        final pr = s.page(i);
        final done = pr == null
            ? 0
            : Stage.values
                  .where((st) => pr.state(st) == StageState.completed)
                  .length;
        final restored = pr?.restored ?? false;
        final failed = pr?.errors.isNotEmpty ?? false;
        final blank = s.isBlankPage(i);
        return PageContextMenu(
          state: s,
          page: i,
          child: Padding(
            padding: const EdgeInsets.only(bottom: 8),
            child: Material(
              color: selected
                  ? theme.colorScheme.primaryContainer
                  : theme.colorScheme.surfaceContainerLow,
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
                            ? const Center(
                                child: SizedBox(
                                  width: 20,
                                  height: 20,
                                  child: CircularProgressIndicator(
                                    strokeWidth: 2,
                                  ),
                                ),
                              )
                            : RawImage(image: thumb, fit: BoxFit.contain),
                      ),
                      const SizedBox(height: 4),
                      Row(
                        children: [
                          Text(
                            'Page ${i + 1}',
                            style: theme.textTheme.labelMedium,
                          ),
                          const Spacer(),
                          if (failed)
                            Icon(
                              Icons.error,
                              size: 14,
                              color: theme.colorScheme.error,
                            ),
                          Text(
                            blank
                                ? 'blank page'
                                : restored
                                ? 'restored'
                                : '$done/${Stage.values.length} stages',
                            style: theme.textTheme.labelSmall?.copyWith(
                              color: theme.colorScheme.outline,
                            ),
                          ),
                        ],
                      ),
                    ],
                  ),
                ),
              ),
            ),
          ),
        );
      },
    );
  }
}

/// Thumbnails of the digital score's rendered pages.
class _DigitalPages extends StatelessWidget {
  const _DigitalPages({required this.state});
  final AppState state;

  @override
  Widget build(BuildContext context) {
    final s = state;
    final theme = Theme.of(context);
    final pv = s.preview;
    final r = pv.result!;
    return ListView.builder(
      key: const ValueKey('digital-pages-list'),
      padding: const EdgeInsets.all(8),
      itemCount: pv.pageCount + 1,
      itemBuilder: (context, k) {
        if (k == 0) {
          return Column(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: [
              PageActionsHeader(state: s, page: s.pageActionTarget),
              Padding(
                padding: const EdgeInsets.only(bottom: 8, left: 8),
                child: Text(
                  s.isCreatedScore
                      ? 'Digital score: ${pv.pageCount} ${pv.pageCount == 1 ? 'page' : 'pages'}'
                      : 'Digital score: ${pv.pageCount} ${pv.pageCount == 1 ? 'page' : 'pages'} '
                            '(score pages: ${s.pageCount})',
                  style: theme.textTheme.labelSmall?.copyWith(
                    color: theme.colorScheme.outline,
                  ),
                ),
              ),
            ],
          );
        }
        final page = k;
        final scene = r.scene(page);
        final selected = page == pv.page;
        return PageContextMenu(
          state: s,
          page: s.sourcePageOfRendered(page),
          child: Padding(
            padding: const EdgeInsets.only(bottom: 8),
            child: Material(
              color: selected
                  ? theme.colorScheme.primaryContainer
                  : theme.colorScheme.surfaceContainerLow,
              borderRadius: BorderRadius.circular(6),
              child: InkWell(
                key: ValueKey('digital-page-thumb-$page'),
                borderRadius: BorderRadius.circular(6),
                onTap: () => pv.setPage(page),
                child: Padding(
                  padding: const EdgeInsets.all(6),
                  child: Column(
                    children: [
                      SizedBox(
                        height: 150,
                        child: scene == null
                            ? Center(
                                child: Icon(
                                  Icons.broken_image_outlined,
                                  color: theme.colorScheme.outline,
                                ),
                              )
                            : FittedBox(
                                fit: BoxFit.contain,
                                child: SizedBox(
                                  width: scene.width,
                                  height: scene.height,
                                  child: RepaintBoundary(
                                    child: CustomPaint(
                                      painter: _ThumbnailPainter(scene),
                                    ),
                                  ),
                                ),
                              ),
                      ),
                      const SizedBox(height: 4),
                      Row(
                        children: [
                          Expanded(
                            child: Text(
                              'Digital page $page',
                              style: theme.textTheme.labelMedium,
                              overflow: TextOverflow.ellipsis,
                            ),
                          ),
                          if (pv.status == PreviewStatus.outdated)
                            Text(
                              'outdated',
                              style: theme.textTheme.labelSmall?.copyWith(
                                color: theme.colorScheme.outline,
                              ),
                            ),
                        ],
                      ),
                    ],
                  ),
                ),
              ),
            ),
          ),
        );
      },
    );
  }
}

class _ThumbnailPainter extends CustomPainter {
  _ThumbnailPainter(this.scene);
  final SvgScene scene;

  @override
  void paint(Canvas canvas, Size size) => paintSvgScene(canvas, scene);

  @override
  bool shouldRepaint(_ThumbnailPainter old) => !identical(old.scene, scene);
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
