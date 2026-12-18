// The desktop panels (pages, pipeline, inspector, properties, overlays,
// progress, log, warnings, errors, statistics, musical properties) shown as
// dismissible bottom sheets on touch layouts. The panel widgets themselves
// are the desktop ones: no logic is duplicated.

import 'package:flutter/material.dart';

import '../../state/app_state.dart';
import '../app_scope.dart';
import '../bottom_panel.dart';
import '../left_sidebar.dart';
import '../overlay_controls.dart';
import '../pipeline_panel.dart';
import '../right_sidebar.dart';
import '../inspector.dart';
import '../score_editor_ui.dart';
import '../design/tokens.dart';

/// Opens [child] in a modal bottom sheet of [heightFactor] of the screen,
/// with a drag handle, a title row, an Expand / Collapse button, a close
/// button and room for the on-screen keyboard. Swipe down, tap outside or
/// Close dismiss it. Opening and closing a sheet never touches the
/// document, the selection or the view.
Future<void> showWorkspaceSheet(
  BuildContext context, {
  required String title,
  required Widget child,
  double heightFactor = 0.72,
  IconData? icon,
}) => showModalBottomSheet<void>(
  context: context,
  isScrollControlled: true,
  useSafeArea: true,
  showDragHandle: true,
  builder: (sheet) => _ExpandableSheet(
    title: title,
    icon: icon,
    heightFactor: heightFactor,
    child: child,
  ),
);

class _ExpandableSheet extends StatefulWidget {
  const _ExpandableSheet({
    required this.title,
    required this.heightFactor,
    required this.child,
    this.icon,
  });
  final String title;
  final double heightFactor;
  final Widget child;
  final IconData? icon;

  @override
  State<_ExpandableSheet> createState() => _ExpandableSheetState();
}

class _ExpandableSheetState extends State<_ExpandableSheet> {
  bool _expanded = false;

  @override
  Widget build(BuildContext context) {
    final mq = MediaQuery.of(context);
    final theme = Theme.of(context);
    final canExpand = widget.heightFactor < 0.92;
    final factor = _expanded ? 0.95 : widget.heightFactor;
    final height = (mq.size.height - mq.padding.top) * factor;
    return Padding(
      // Keeps text fields of the panel above the on-screen keyboard.
      padding: EdgeInsets.only(bottom: mq.viewInsets.bottom),
      child: AnimatedContainer(
        duration: NavaMotion.of(context, NavaMotion.normal),
        curve: NavaMotion.curve,
        height: height,
        child: Column(
          children: [
            Padding(
              padding: const EdgeInsets.fromLTRB(20, 0, 8, 6),
              child: Row(
                children: [
                  if (widget.icon != null) ...[
                    Icon(widget.icon, color: theme.colorScheme.primary),
                    const SizedBox(width: 10),
                  ],
                  Expanded(
                    child: Semantics(
                      header: true,
                      child: Text(
                        widget.title,
                        style: theme.textTheme.titleLarge,
                        overflow: TextOverflow.ellipsis,
                      ),
                    ),
                  ),
                  if (canExpand)
                    IconButton(
                      tooltip: _expanded ? 'Collapse' : 'Expand',
                      icon: Icon(
                        _expanded
                            ? Icons.close_fullscreen_rounded
                            : Icons.open_in_full_rounded,
                      ),
                      onPressed: () => setState(() => _expanded = !_expanded),
                    ),
                  IconButton(
                    tooltip: 'Close',
                    icon: const Icon(Icons.close_rounded),
                    onPressed: () => Navigator.pop(context),
                  ),
                ],
              ),
            ),
            const Divider(height: 1),
            Expanded(child: widget.child),
          ],
        ),
      ),
    );
  }
}

/// Pages (thumbnails and navigation).
Future<void> showPagesSheet(BuildContext context) => showWorkspaceSheet(
  context,
  title: 'Pages',
  icon: Icons.auto_stories_outlined,
  child: const PagesPanel(),
);

/// Inspector, Properties and Overlays (the desktop right panel).
Future<void> showInspectorSheet(BuildContext context) => showWorkspaceSheet(
  context,
  title: 'Inspector and properties',
  icon: Icons.info_outline_rounded,
  child: const RightSidebar(),
  heightFactor: 0.8,
);

/// Overlays alone (recognition views).
Future<void> showOverlaysSheet(BuildContext context) => showWorkspaceSheet(
  context,
  title: 'Overlays',
  icon: Icons.layers_outlined,
  child: const OverlayControls(),
);

/// Musical properties of the notes and rests selected in Edit mode.
Future<void> showMusicPropertiesSheet(BuildContext context) =>
    showWorkspaceSheet(
      context,
      title: 'Musical properties',
      icon: Icons.music_note_outlined,
      heightFactor: 0.55,
      child: const _MusicProperties(),
    );

class _MusicProperties extends StatelessWidget {
  const _MusicProperties();

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    return Align(
      alignment: Alignment.topCenter,
      child: SizedBox(
        width: 420,
        child: MusicInspector(events: s.selectedMusicEvents),
      ),
    );
  }
}

/// The technical OMR information in one place: pipeline stages, progress,
/// log, warnings, errors, statistics, overlays and the symbol inspector.
Future<void> showDiagnosticsSheet(BuildContext context, {int initialTab = 0}) =>
    showWorkspaceSheet(
      context,
      title: 'Recognition and diagnostics',
      icon: Icons.insights_outlined,
      heightFactor: 0.85,
      child: DiagnosticsPanel(initialTab: initialTab),
    );

class DiagnosticsPanel extends StatelessWidget {
  const DiagnosticsPanel({super.key, this.initialTab = 0});
  final int initialTab;

  static const tabs = ['Pipeline', 'Messages', 'Overlays', 'Symbols'];

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    return DefaultTabController(
      length: tabs.length,
      initialIndex: initialTab.clamp(0, tabs.length - 1),
      child: Column(
        children: [
          TabBar(
            isScrollable: true,
            tabAlignment: TabAlignment.start,
            tabs: [
              for (final t in tabs)
                Tab(text: t == 'Messages' ? _messagesLabel(s) : t),
            ],
          ),
          const Expanded(
            child: TabBarView(
              children: [
                PipelinePanel(),
                BottomPanel(),
                OverlayControls(),
                InspectorPanel(),
              ],
            ),
          ),
        ],
      ),
    );
  }

  static String _messagesLabel(AppState s) =>
      s.running ? 'Messages (running)' : 'Messages';
}
