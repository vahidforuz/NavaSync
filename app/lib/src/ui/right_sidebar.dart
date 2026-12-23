import 'package:flutter/material.dart';
import 'package:path/path.dart' as p;

import '../models/pipeline.dart';
import '../state/app_state.dart';
import 'app_scope.dart';
import 'inspector.dart';
import 'overlay_controls.dart';
import 'panel_header.dart';

class RightSidebar extends StatefulWidget {
  const RightSidebar({super.key, this.onCollapse});

  /// Hides the panel (header collapse button); null: no button.
  final VoidCallback? onCollapse;

  @override
  State<RightSidebar> createState() => _RightSidebarState();
}

class _RightSidebarState extends State<RightSidebar> with SingleTickerProviderStateMixin {
  late final TabController _tabs;
  late int _requests;

  @override
  void initState() {
    super.initState();
    final s = AppScope.read(context);
    // Reopens on the tab it was closed on; only requests made after this
    // point ("Edit properties…") bring the inspector forward.
    _requests = s.inspectorRequests;
    _tabs = TabController(length: 3, vsync: this, initialIndex: s.rightPanelTab.clamp(0, 2))
      ..addListener(() => s.rightPanelTab = _tabs.index);
  }

  @override
  void dispose() {
    _tabs.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    // "Edit properties…" brings the inspector to the front.
    if (s.inspectorRequests != _requests) {
      _requests = s.inspectorRequests;
      if (_tabs.index != 0) _tabs.animateTo(0);
    }
    return Column(
        children: [
          PanelHeader(
            side: PanelSide.right,
            onCollapse: widget.onCollapse,
            tabBar: TabBar(controller: _tabs, tabs: const [
              Tab(height: 34, text: 'Inspector'),
              Tab(height: 34, text: 'Properties'),
              Tab(height: 34, text: 'Overlays'),
            ]),
          ),
          Expanded(
              child: TabBarView(
                  controller: _tabs, children: const [InspectorPanel(), PropertiesPanel(), OverlayControls()])),
        ],
    );
  }
}

/// Key/value rows used by the side panels.
class PropertyTable extends StatelessWidget {
  const PropertyTable(this.rows, {super.key, this.title});
  final String? title;
  final List<(String, String)> rows;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    return Padding(
      padding: const EdgeInsets.fromLTRB(12, 8, 12, 4),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: [
          if (title != null)
            Padding(
              padding: const EdgeInsets.only(bottom: 4),
              child: Text(title!, style: theme.textTheme.titleSmall?.copyWith(color: theme.colorScheme.primary)),
            ),
          for (final (k, v) in rows)
            Padding(
              padding: const EdgeInsets.symmetric(vertical: 1.5),
              child: Row(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  SizedBox(width: 120, child: Text(k, style: theme.textTheme.bodySmall?.copyWith(color: theme.colorScheme.outline))),
                  Expanded(child: SelectableText(v, style: theme.textTheme.bodySmall)),
                ],
              ),
            ),
        ],
      ),
    );
  }
}

/// Document, page and recognition properties.
class PropertiesPanel extends StatelessWidget {
  const PropertiesPanel({super.key});

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final info = s.documentInfo;
    if (info == null) return const Center(child: Text('No document'));
    final pages = (info['pages'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>();
    // Blank score creation: score pages map to document pages (-1: a page
    // created here, without a scan).
    final source = s.scorePages.at(s.currentPage)?.source ?? s.currentPage;
    final pm = source >= 0 && source < pages.length ? pages[source] : const <String, dynamic>{};
    final pr = s.current;
    final g = pr?.geometry;
    String n(Object? v, [int digits = 1]) => v is num ? v.toStringAsFixed(digits) : '—';
    return ListView(
      children: [
        PropertyTable(title: 'Document', [
          if (s.isCreatedScore) ...[
            ('Score', s.createdScore!.title),
            if (s.createdScore!.composer.isNotEmpty) ('Composer', s.createdScore!.composer),
            ('Source', 'Created in MaestroVision (no scan)'),
            ('Pages', '${s.pageCount}'),
            ('Project', s.projectPath == null ? '(not saved)' : p.basename(s.projectPath!)),
          ] else ...[
          ('File', p.basename(s.documentPath ?? '')),
          ('Folder', p.dirname(s.documentPath ?? '')),
          ('Format', '${info['source_format'] ?? ''}'),
          ('Pages', '${info['page_count'] ?? s.pageCount}'),
          ('Size', '${((info['file_size_bytes'] as num? ?? 0) / 1024).toStringAsFixed(0)} KiB'),
          if ((info['title'] as String? ?? '').isNotEmpty) ('Title', info['title'] as String),
          ('Project', s.projectPath == null ? '(not saved)' : p.basename(s.projectPath!)),
          if (s.scorePages.hasBlankPages)
            ('Added pages', '${s.scorePages.pages.where((pg) => pg.blank).length} blank'),
          ],
        ]),
        PropertyTable(title: 'Page ${s.currentPage + 1}', [
          ('Pixels', '${pm['pixel_width'] ?? '—'} × ${pm['pixel_height'] ?? '—'}'),
          ('Resolution', '${n(pm['dpi_x'], 0)} dpi${pm['dpi_known'] == false ? ' (assumed)' : ''}'),
          if (pr?.restored ?? false) ('Results', 'restored from project'),
        ]),
        if (g != null)
          PropertyTable(title: 'Geometry (engine)', [
            ('Skew', '${n(g.skewAngle, 2)}°'),
            ('Orientation', '${g.orientation}°'),
            ('Processed size', '${g.processedSize.width.toInt()} × ${g.processedSize.height.toInt()}'),
            ('Staves', '${g.staves.length}'),
            ('Interline', '${n(g.globalInterline, 2)} px'),
          ]),
        if (pr != null && pr.symbols.isNotEmpty)
          PropertyTable(title: 'Recognition', [
            ('Symbols', '${pr.symbols.length}'),
            ('Relationships', '${pr.relationships.length}'),
            ('Last stage', Stage.values.lastWhere((st) => pr.state(st) == StageState.completed || pr.state(st) == StageState.restored, orElse: () => Stage.import).label),
          ]),
      ],
    );
  }
}
