// Central workspace: one or two synchronised score views. Both panes share
// the same TransformationController, so zoom and panning stay in step.

import 'package:flutter/material.dart';

import '../models/pipeline.dart';
import '../state/app_state.dart';
import '../state/annotations.dart';
import 'annotation_ui.dart';
import 'editing/adaptive_toolbars.dart';
import 'app_scope.dart';
import 'correction_panel.dart';
import 'digital_score.dart';
import 'interaction.dart';
import 'overlay_painter.dart';
import 'responsive/form_factor.dart' show TouchPolicy;
import 'responsive/responsive_scope.dart';

class CentralWorkspace extends StatelessWidget {
  const CentralWorkspace({super.key});

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    if (s.engineLoadError != null) {
      return _Message(
        icon: Icons.memory,
        title: 'The MaestroVision engine could not be loaded',
        detail: s.engineLoadError!,
        isError: true,
      );
    }
    if (s.opening) {
      return const _Message(icon: Icons.hourglass_top, title: 'Opening document…', busy: true);
    }
    if (!s.hasDocument) {
      return _Message(
        icon: Icons.library_music_outlined,
        title: s.lastError ?? 'No document open',
        detail: s.lastError == null
            ? 'Open a PDF or an image of a score (File ▸ Open document, Ctrl+O), or a saved project.'
            : null,
        isError: s.lastError != null,
      );
    }
    // Step 16.5.3 viewing modes. Recognition is the existing workspace (with
    // its own synchronised comparison); the digital score pane has its own
    // zoom and panning.
    final mode = s.preview.mode;
    final panes = <Widget>[
      // Blank score creation: a page added here has no scanned original.
      if (mode == ScoreMode.original && s.isBlankPage(s.currentPage))
        Expanded(
          child: _Message(
            icon: Icons.note_add_outlined,
            title: 'Page ${s.currentPage + 1} was added in MaestroVision',
            detail: 'It has no scanned original. Its staves and notes are in the digital score: '
                'choose the Digital view to read and edit it.',
          ),
        )
      else if (mode == ScoreMode.original)
        Expanded(
          child: ScorePane(
            view: ScoreView.original,
            primary: true,
            overlays: false,
            onChanged: (v) {
              s.setPrimaryView(v);
              s.preview.setMode(ScoreMode.recognition);
            },
          ),
        )
      else if (mode == ScoreMode.digital)
        const Expanded(child: DigitalScorePane())
      else ...[
        Expanded(child: ScorePane(view: s.primaryView, primary: true, onChanged: s.setPrimaryView)),
        if (mode == ScoreMode.sideBySide) ...[
          const VerticalDivider(width: 1),
          const Expanded(child: DigitalScorePane()),
        ] else if (s.sideBySide) ...[
          const VerticalDivider(width: 1),
          Expanded(child: ScorePane(view: s.secondaryView, primary: false, onChanged: s.setSecondaryView)),
        ],
      ],
    ];
    // The panel of a proposal goes on the side of the view away from the
    // symbol or region it is about, so that it does not hide it.
    final g = s.current?.geometry;
    final space = s.primaryView.space;
    final Offset? target = s.draft != null
        ? s.draft!.boundsIn(space, g).center
        : s.regionResult == null
            ? null
            : space == CoordinateSpace.processed || g == null
                ? s.regionResult!.region.center
                : g.toSpace(s.regionResult!.region.center, CoordinateSpace.original);
    return LayoutBuilder(builder: (context, box) {
      final onScreen = target == null ? null : MatrixUtils.transformPoint(s.transform.value, target);
      final left = onScreen == null || onScreen.dx > box.maxWidth / 2;
      Widget place(Widget panel) => Positioned(
          key: ValueKey('panel-${left ? 'left' : 'right'}'),
          left: left ? 12 : null,
          right: left ? null : 12,
          bottom: 12,
          child: panel);
      final maxHeight = (box.maxHeight - 24).clamp(120.0, 640.0);
      // Touch layouts: a portrait phone stacks the two panes of a
      // comparison instead of squeezing two unreadable columns.
      final axis = ResponsiveScope.of(context).touchFirst
          ? TouchPolicy.sideBySideAxis(box.biggest)
          : Axis.horizontal;
      final flexPanes = axis == Axis.horizontal
          ? panes
          : [for (final w in panes) w is VerticalDivider ? const Divider(height: 1) : w];
      return Stack(children: [
        Flex(direction: axis, children: flexPanes),
        if (s.draft != null)
          place(DraftPanel(maxHeight: maxHeight))
        else if (s.regionResult != null)
          place(RegionPanel(maxHeight: maxHeight)),
      ]);
    });
  }
}

/// One pane: a view selector and the zoomable page.
class ScorePane extends StatelessWidget {
  const ScorePane({super.key, required this.view, required this.primary, required this.onChanged, this.overlays = true});
  final ScoreView view;
  final bool primary;

  /// False: the page alone (Original mode), without recognition overlays.
  final bool overlays;
  final ValueChanged<ScoreView> onChanged;

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final theme = Theme.of(context);
    final pageState = s.engine?.stageState(s.currentPage, view.requires);
    final touch = ResponsiveScope.of(context).touchFirst;
    return Column(
      children: [
        // Desktop: the mode selector and the grouped annotation tools
        // (tablets and phones have their own toolbars and mode bar).
        if (primary && s.preview.mode != ScoreMode.sideBySide)
          ?desktopModeToolbar(
            context,
            s,
            onModeSelected: s.setScoreInteractionMode,
          ),
        // The Original view on touch layouts is the plain page: the view
        // strip (a recognition tool) is left to the Recognition view.
        if (!(touch && !overlays))
        Container(
          height: touch ? 44 : 34,
          padding: const EdgeInsets.symmetric(horizontal: 8),
          color: theme.colorScheme.surfaceContainer,
          // Narrow panes (side-by-side in a small window) drop the labels
          // before the view selector shrinks.
          child: LayoutBuilder(builder: (context, box) => Row(
            children: [
              if (box.maxWidth >= 300) ...[
                Text(primary ? 'View' : 'Compare with', style: theme.textTheme.labelMedium),
                const SizedBox(width: 8),
              ],
              Flexible(
                child: DropdownButtonHideUnderline(
                  child: DropdownButton<ScoreView>(
                    key: ValueKey('view-selector-${primary ? 'primary' : 'secondary'}'),
                    value: view,
                    isDense: true,
                    isExpanded: true,
                    style: theme.textTheme.bodyMedium,
                    items: [
                      for (final v in ScoreView.values)
                        DropdownMenuItem(
                          value: v,
                          child: Text(
                            v.label,
                            overflow: TextOverflow.ellipsis,
                            style: TextStyle(
                              color: s.engine?.stageState(s.currentPage, v.requires) == StageState.completed
                                  ? null
                                  : theme.disabledColor,
                            ),
                          ),
                        ),
                    ],
                    onChanged: (v) => v == null ? null : onChanged(v),
                  ),
                ),
              ),
              if (box.maxWidth >= 220) ...[
                const SizedBox(width: 8),
                Tooltip(
                  message: view.space == CoordinateSpace.original
                      ? 'Shown in imported page coordinates'
                      : 'Shown in deskewed (processed) page coordinates',
                  child: Text(
                    view.space == CoordinateSpace.original ? 'imported' : 'deskewed',
                    style: theme.textTheme.labelSmall?.copyWith(color: theme.colorScheme.outline),
                  ),
                ),
              ],
            ],
          )),
        ),
        Expanded(
          child: ClipRect(
            child: _PaneBody(
                view: view, primary: primary, overlays: overlays, available: pageState == StageState.completed),
          ),
        ),
      ],
    );
  }
}

class _PaneBody extends StatelessWidget {
  const _PaneBody({required this.view, required this.primary, required this.available, this.overlays = true});
  final ScoreView view;
  final bool primary;
  final bool overlays;
  final bool available;

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final page = s.currentPage;
    if (!available) {
      final importing = s.running && s.runPage == page && s.runStage == Stage.import;
      final restored = s.current?.restored ?? false;
      final needs = view.requires;
      return _Message(
        icon: importing ? Icons.hourglass_top : Icons.visibility_off_outlined,
        busy: importing,
        title: importing
            ? 'Loading page ${page + 1}…'
            : view == ScoreView.original
                ? 'Page ${page + 1} is not loaded'
                : '${view.label} is not available',
        detail: importing
            ? null
            : view == ScoreView.original
                ? (s.running ? 'It will be loaded after the current run.' : 'Use Recognition ▸ Run to load it.')
                : restored
                    ? 'This page shows results restored from the project. Intermediate images are not stored in '
                        'projects: run “${needs.label}” again to regenerate them.'
                    : 'Run the “${needs.label}” stage on this page to see this view.',
        action: s.running || importing
            ? null
            : TextButton.icon(
                icon: const Icon(Icons.play_arrow),
                label: Text('Run up to ${needs.label}'),
                onPressed: () => s.runCurrentPage(needs, RunMode.upTo),
              ),
      );
    }
    final slot = s.imageSlot(page, view);
    if (slot == null || slot.loading) {
      return const _Message(icon: Icons.image_outlined, title: 'Rendering image…', busy: true);
    }
    if (slot.error != null) {
      return _Message(icon: Icons.broken_image_outlined, title: 'Image not available', detail: slot.error, isError: true);
    }
    final image = slot.image!;
    return LayoutBuilder(builder: (context, constraints) {
      if (primary) s.viewportSize = constraints.biggest;
      return InteractiveViewer(
        transformationController: s.transform,
        constrained: false,
        minScale: 0.02,
        maxScale: 16,
        boundaryMargin: const EdgeInsets.all(double.infinity),
        panEnabled: s.annotations.mode == ScoreInteractionMode.read ||
            (s.annotations.mode != ScoreInteractionMode.annotate && s.panActive),
        child: SizedBox(
          width: image.width.toDouble(),
          height: image.height.toDouble(),
          child: AnnotationSurface(
            controller: s.annotations,
            viewportTransform: s.transform,
            document: view.space == CoordinateSpace.original
                ? 'original'
                : view.name,
            page: page,
            size: Size(image.width.toDouble(), image.height.toDouble()),
            child: Stack(
            fit: StackFit.expand,
            children: [
              RawImage(image: image, filterQuality: FilterQuality.medium, fit: BoxFit.fill),
              if (overlays) ScoreOverlay(view: view),
              if (overlays && s.annotations.mode == ScoreInteractionMode.edit)
                SymbolInteractionLayer(view: view),
            ],
          ),
          ),
        ),
      );
    });
  }
}

class _Message extends StatelessWidget {
  const _Message({required this.icon, required this.title, this.detail, this.isError = false, this.busy = false, this.action});
  final IconData icon;
  final String title;
  final String? detail;
  final bool isError;
  final bool busy;
  final Widget? action;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final color = isError ? theme.colorScheme.error : theme.colorScheme.outline;
    return Center(
      child: ConstrainedBox(
        constraints: const BoxConstraints(maxWidth: 520),
        child: Padding(
          padding: const EdgeInsets.all(24),
          child: Column(
            mainAxisSize: MainAxisSize.min,
            children: [
              if (busy) const SizedBox(width: 36, height: 36, child: CircularProgressIndicator()) else Icon(icon, size: 48, color: color),
              const SizedBox(height: 12),
              Text(title, textAlign: TextAlign.center, style: theme.textTheme.titleMedium?.copyWith(color: isError ? color : null)),
              if (detail != null) ...[
                const SizedBox(height: 8),
                SelectableText(detail!, textAlign: TextAlign.center, style: theme.textTheme.bodySmall),
              ],
              if (action != null) ...[const SizedBox(height: 12), action!],
            ],
          ),
        ),
      ),
    );
  }
}

/// GUI overlay of one pane, repainted when the zoom changes so that strokes
/// and labels keep a constant on-screen size.
class ScoreOverlay extends StatelessWidget {
  const ScoreOverlay({super.key, required this.view});
  final ScoreView view;

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final page = s.current;
    if (page == null) return const SizedBox.shrink();
    final visible = s.visibleSymbols;
    final selection = Set<String>.of(s.selection);
    final associated = s.associatedWithSelection;
    final layers = Map<OverlayLayer, bool>.of(s.overlays);
    return IgnorePointer(
      child: ListenableBuilder(
        listenable: s.transform,
        builder: (context, _) => CustomPaint(
          key: ValueKey('overlay-${view.name}'),
          painter: OverlayPainter(
            page: page,
            space: view.space,
            layers: layers,
            opacity: s.overlayOpacity,
            visible: visible,
            selection: selection,
            associated: associated,
            hovered: s.hovered,
            scale: s.zoom,
            colorMode: s.colorMode,
            lowConfidenceThreshold: s.lowConfidenceThreshold,
            unresolved: s.unresolvedSymbols,
            selectedMeasure: s.selectedMeasure,
            selectedSignature: s.selectedSignature,
          ),
        ),
      ),
    );
  }
}
