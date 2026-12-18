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

/// Opens [child] in a modal bottom sheet of [heightFactor] of the screen,
/// with a title row, a close button and room for the on-screen keyboard.
/// Swipe down, tap outside or Close dismiss it.
Future<void> showWorkspaceSheet(
  BuildContext context, {
  required String title,
  required Widget child,
  double heightFactor = 0.72,
}) => showModalBottomSheet<void>(
  context: context,
  isScrollControlled: true,
  useSafeArea: true,
  showDragHandle: true,
  builder: (sheet) {
    final mq = MediaQuery.of(sheet);
    final height = (mq.size.height - mq.padding.top) * heightFactor;
    return Padding(
      // Keeps text fields of the panel above the on-screen keyboard.
      padding: EdgeInsets.only(bottom: mq.viewInsets.bottom),
      child: SizedBox(
        height: height,
        child: Column(
          children: [
            Padding(
              padding: const EdgeInsets.fromLTRB(20, 0, 8, 4),
              child: Row(
                children: [
                  Expanded(
                    child: Text(
                      title,
                      style: Theme.of(sheet).textTheme.titleMedium,
                      overflow: TextOverflow.ellipsis,
                    ),
                  ),
                  IconButton(
                    tooltip: 'Close',
                    icon: const Icon(Icons.close),
                    onPressed: () => Navigator.pop(sheet),
                  ),
                ],
              ),
            ),
            const Divider(height: 1),
            Expanded(child: child),
          ],
        ),
      ),
    );
  },
);

/// Pages (thumbnails and navigation).
Future<void> showPagesSheet(BuildContext context) =>
    showWorkspaceSheet(context, title: 'Pages', child: const PagesPanel());

/// Inspector, Properties and Overlays (the desktop right panel).
Future<void> showInspectorSheet(BuildContext context) => showWorkspaceSheet(
  context,
  title: 'Inspector and properties',
  child: const RightSidebar(),
  heightFactor: 0.8,
);

/// Overlays alone (recognition views).
Future<void> showOverlaysSheet(BuildContext context) => showWorkspaceSheet(
  context,
  title: 'Overlays',
  child: const OverlayControls(),
);

/// Musical properties of the notes and rests selected in Edit mode.
Future<void> showMusicPropertiesSheet(BuildContext context) =>
    showWorkspaceSheet(
      context,
      title: 'Musical properties',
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
