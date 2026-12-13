// Step 16.5.3 / 16.5.4: the digital score pane (the score rendered from the
// recognised musical data), its toolbar, diagnostics and selection.

import 'package:file_selector/file_selector.dart';
import 'package:flutter/material.dart';

import '../models/preview.dart';
import '../preview/svg_scene.dart';
import '../state/app_state.dart';
import 'app_scope.dart';

/// "Generate Digital Score" / "Regenerate" (main toolbar and pane).
class GenerateScoreButton extends StatelessWidget {
  const GenerateScoreButton({super.key, this.compact = false});
  final bool compact;

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final pv = s.preview;
    final regenerate = pv.result != null;
    final label = pv.busy ? pv.status.label : (regenerate ? 'Regenerate' : 'Generate Digital Score');
    final enabled = s.canGeneratePreview;
    return Tooltip(
      message: enabled
          ? 'Export the corrected musical data as MusicXML (${pv.config.policy}) and render it offline'
          : s.running
              ? 'Wait for the recognition run to finish'
              : pv.busy
                  ? 'Rendering…'
                  : 'Needs Step 16 (Duration) on ${pv.allPages ? 'at least one page' : 'this page'}',
      child: FilledButton.icon(
        key: ValueKey(compact ? 'preview-generate-pane' : 'tb-generate-score'),
        style: FilledButton.styleFrom(visualDensity: VisualDensity.compact),
        onPressed: enabled
            ? () async {
                if (pv.mode == ScoreMode.original || pv.mode == ScoreMode.recognition) pv.setMode(ScoreMode.digital);
                await s.generatePreview();
              }
            : null,
        icon: pv.busy
            ? const SizedBox(width: 14, height: 14, child: CircularProgressIndicator(strokeWidth: 2))
            : regenerate
                ? const Icon(Icons.refresh, size: 18)
                : const Icon(Icons.music_note, size: 18),
        label: Text(label),
      ),
    );
  }
}

/// Original / Recognition / Digital score / Side by side.
class ScoreModeSelector extends StatelessWidget {
  const ScoreModeSelector({super.key});

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    return SegmentedButton<ScoreMode>(
      key: const ValueKey('tb-score-mode'),
      showSelectedIcon: false,
      style: const ButtonStyle(visualDensity: VisualDensity.compact),
      segments: [
        for (final m in ScoreMode.values)
          ButtonSegment(
            value: m,
            tooltip: m.description,
            label: Text(m.label),
          ),
      ],
      selected: {s.preview.mode},
      onSelectionChanged: s.hasDocument ? (v) => s.preview.setMode(v.first) : null,
    );
  }
}

class DigitalScorePane extends StatefulWidget {
  const DigitalScorePane({super.key});

  @override
  State<DigitalScorePane> createState() => _DigitalScorePaneState();
}

class _DigitalScorePaneState extends State<DigitalScorePane> {
  final _transform = TransformationController();
  Size _viewport = Size.zero;
  Object? _fittedFor; // (result, page, fit) last fitted
  bool _showDiagnostics = false;

  @override
  void dispose() {
    _transform.dispose();
    super.dispose();
  }

  void _fit(SvgScene scene, PreviewFit fit) {
    if (_viewport.isEmpty) return;
    const pad = 16.0;
    final w = (_viewport.width - 2 * pad).clamp(50.0, double.infinity);
    final h = (_viewport.height - 2 * pad).clamp(50.0, double.infinity);
    final k = fit == PreviewFit.width ? w / scene.width : (w / scene.width < h / scene.height ? w / scene.width : h / scene.height);
    final dx = (_viewport.width - scene.width * k) / 2;
    _transform.value = Matrix4.identity()
      ..translateByDouble(dx, pad, 0, 1)
      ..scaleByDouble(k, k, 1, 1);
  }

  void _zoom(double f) {
    final c = _viewport.center(Offset.zero);
    _transform.value = Matrix4.identity()
      ..translateByDouble(c.dx, c.dy, 0, 1)
      ..scaleByDouble(f, f, 1, 1)
      ..translateByDouble(-c.dx, -c.dy, 0, 1)
      ..multiply(_transform.value);
  }

  Future<void> _export(AppState s, {required bool withSvg}) async {
    final dir = await getDirectoryPath(confirmButtonText: 'Export here');
    if (dir == null || !mounted) return;
    final error = withSvg ? await s.exportDigitalScore(dir) : await s.exportMusicXmlOnly(dir);
    if (!mounted) return;
    ScaffoldMessenger.of(context).showSnackBar(SnackBar(
      content: Text(error == null
          ? (withSvg
              ? 'Exported preview_score.musicxml, preview_page_*.svg and the render reports to $dir'
              : 'Exported preview_score.musicxml, its source map and export report to $dir')
          : 'Export failed: $error'),
    ));
  }

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final pv = s.preview;
    final theme = Theme.of(context);
    final r = pv.result;
    final scene = r?.scene(pv.page);
    final d = r?.diagnostics;
    if (scene != null) {
      final key = (identityHashCode(r), pv.page, pv.fit);
      if (_fittedFor != key) {
        _fittedFor = key;
        WidgetsBinding.instance.addPostFrameCallback((_) {
          if (mounted) _fit(scene, pv.fit);
        });
      }
    }
    Widget iconBtn(IconData icon, String tip, VoidCallback? f, {Key? key}) =>
        IconButton(key: key, icon: Icon(icon, size: 18), tooltip: tip, onPressed: f, visualDensity: VisualDensity.compact);
    final statusColor = switch (pv.status) {
      PreviewStatus.ready => const Color(0xFF2E7D32),
      PreviewStatus.readyWithWarnings || PreviewStatus.outdated => const Color(0xFFE65100),
      PreviewStatus.failed || PreviewStatus.noRenderableEvents => theme.colorScheme.error,
      _ => theme.colorScheme.outline,
    };
    final toolbar = Container(
      height: 40,
      color: theme.colorScheme.surfaceContainer,
      padding: const EdgeInsets.symmetric(horizontal: 6),
      child: SingleChildScrollView(
        scrollDirection: Axis.horizontal,
        child: Row(children: [
          Text('Digital score', style: theme.textTheme.labelMedium),
          const SizedBox(width: 8),
          Text(pv.status.label, key: const ValueKey('preview-status'),
              style: theme.textTheme.labelSmall?.copyWith(color: statusColor)),
          const SizedBox(width: 8),
          const GenerateScoreButton(compact: true),
          const SizedBox(width: 4),
          iconBtn(Icons.navigate_before, 'Previous rendered page', pv.page > 1 ? () => pv.setPage(pv.page - 1) : null,
              key: const ValueKey('preview-prev')),
          Text(pv.pageCount == 0 ? '–' : '${pv.page} / ${pv.pageCount}', style: theme.textTheme.labelMedium),
          iconBtn(Icons.navigate_next, 'Next rendered page', pv.page < pv.pageCount ? () => pv.setPage(pv.page + 1) : null,
              key: const ValueKey('preview-next')),
          iconBtn(Icons.zoom_out, 'Zoom out', scene == null ? null : () => _zoom(0.8)),
          iconBtn(Icons.zoom_in, 'Zoom in', scene == null ? null : () => _zoom(1.25)),
          iconBtn(Icons.width_full, 'Fit width', scene == null
              ? null
              : () {
                  pv.setFit(PreviewFit.width);
                  _fit(scene, PreviewFit.width);
                }),
          iconBtn(Icons.fit_screen, 'Fit page', scene == null
              ? null
              : () {
                  pv.setFit(PreviewFit.page);
                  _fit(scene, PreviewFit.page);
                }),
          PopupMenuButton<String>(
            key: const ValueKey('preview-export'),
            tooltip: 'Export',
            icon: const Icon(Icons.download, size: 18),
            enabled: s.canGeneratePreview,
            onSelected: (v) => _export(s, withSvg: v == 'svg'),
            itemBuilder: (_) => const [
              PopupMenuItem(value: 'xml', child: Text('Export MusicXML…')),
              PopupMenuItem(value: 'svg', child: Text('Export MusicXML and SVG pages…')),
            ],
          ),
          PopupMenuButton<String>(
            key: const ValueKey('preview-settings'),
            tooltip: 'Preview settings',
            icon: const Icon(Icons.settings, size: 18),
            onSelected: (v) {
              switch (v) {
                case 'draft' || 'strict':
                  pv.setConfig(pv.config.copyWith(policy: v));
                case 'marks':
                  pv.setConfig(pv.config.copyWith(omissionMarks: !pv.config.omissionMarks));
                case 'all':
                  pv.setAllPages(!pv.allPages);
                case 'auto':
                  pv.setAutoRegenerate(!pv.autoRegenerate);
              }
            },
            itemBuilder: (_) => [
              CheckedPopupMenuItem(value: 'draft', checked: pv.config.policy == 'draft',
                  child: const Text('Draft: every event with pitch and duration')),
              CheckedPopupMenuItem(value: 'strict', checked: pv.config.policy == 'strict',
                  child: const Text('Strict: complete, resolved measures only')),
              CheckedPopupMenuItem(value: 'marks', checked: pv.config.omissionMarks,
                  child: const Text('Show “N omitted” marks in the score')),
              const PopupMenuDivider(),
              CheckedPopupMenuItem(value: 'all', checked: pv.allPages, child: const Text('All pages (off: current page)')),
              CheckedPopupMenuItem(value: 'auto', checked: pv.autoRegenerate,
                  child: const Text('Regenerate automatically after corrections')),
            ],
          ),
          iconBtn(Icons.info_outline, _showDiagnostics ? 'Hide preview diagnostics' : 'Show preview diagnostics',
              r == null && pv.error == null ? null : () => setState(() => _showDiagnostics = !_showDiagnostics),
              key: const ValueKey('preview-diagnostics')),
        ]),
      ),
    );

    final banners = <Widget>[
      if (pv.busy) const LinearProgressIndicator(minHeight: 2),
      if (pv.outdated)
        _Banner(
          key: const ValueKey('preview-outdated'),
          color: const Color(0xFFFFF3E0),
          text: 'Outdated: the recognition changed after this score was rendered.',
          action: TextButton(onPressed: s.canGeneratePreview ? s.generatePreview : null, child: const Text('Regenerate')),
        ),
      if (d != null && d.draftIncomplete)
        const _Banner(
            key: ValueKey('preview-draft-banner'), color: Color(0xFFFFF8E1), text: PreviewDiagnostics.draftBanner),
      if (d != null && d.emptyReason != null && scene != null)
        _Banner(key: const ValueKey('preview-no-notes'), color: const Color(0xFFFFEBEE), text: d.emptyReason!),
      if (_showDiagnostics && (d != null || pv.error != null))
        _Diagnostics(diagnostics: d, error: pv.error, onOmission: s.selectOmittedEvent),
    ];

    Widget body;
    if (pv.status == PreviewStatus.failed && r == null) {
      body = _Centered(
          icon: Icons.error_outline, title: 'The digital score could not be generated', detail: pv.error, error: true);
    } else if (r == null) {
      body = _Centered(
        icon: Icons.library_music_outlined,
        title: pv.busy ? pv.status.label : 'No digital score yet',
        detail: pv.busy
            ? null
            : s.canGeneratePreview
                ? 'Click “Generate Digital Score” to render the recognised notes and rests as notation.'
                : 'Run the recognition through Step 16 (Duration), then generate the digital score.',
      );
    } else if (d?.emptyReason != null && scene == null) {
      body = _Centered(icon: Icons.music_off_outlined, title: 'Nothing to render', detail: d!.emptyReason);
    } else if (scene == null) {
      body = _Centered(
          icon: Icons.broken_image_outlined,
          title: 'Rendered page ${pv.page} cannot be displayed',
          detail: r.sceneError(pv.page),
          error: true);
    } else {
      final highlights = <RenderMapEntry>{
        ...s.renderedSelection.where((e) => e.renderedPage == pv.page),
        if (pv.selectedEntry case final e? when e.renderedPage == pv.page) e,
      };
      body = LayoutBuilder(builder: (context, box) {
        _viewport = box.biggest;
        return InteractiveViewer(
          transformationController: _transform,
          constrained: false,
          minScale: 0.05,
          maxScale: 20,
          boundaryMargin: const EdgeInsets.all(double.infinity),
          child: GestureDetector(
            key: const ValueKey('preview-canvas'),
            behavior: HitTestBehavior.opaque,
            onTapUp: (t) => s.selectRenderedEvent(pv.selectAt(t.localPosition.dx, t.localPosition.dy)),
            child: SizedBox(
              width: scene.width,
              height: scene.height,
              child: RepaintBoundary(
                child: CustomPaint(painter: _ScorePainter(scene, highlights.toList(), theme.colorScheme.primary)),
              ),
            ),
          ),
        );
      });
    }
    return Column(children: [
      toolbar,
      ...banners,
      Expanded(child: ClipRect(child: Container(color: const Color(0xFFE0E0E0), child: body))),
    ]);
  }
}

class _ScorePainter extends CustomPainter {
  _ScorePainter(this.scene, this.highlights, this.color);
  final SvgScene scene;
  final List<RenderMapEntry> highlights;
  final Color color;

  @override
  void paint(Canvas canvas, Size size) {
    paintSvgScene(canvas, scene);
    final fill = Paint()..color = color.withValues(alpha: 0.18);
    final stroke = Paint()
      ..color = color
      ..style = PaintingStyle.stroke
      ..strokeWidth = 1.2;
    for (final e in highlights) {
      final b = e.box;
      if (b == null) continue;
      final r = Rect.fromLTWH(b.x - 2, b.y - 2, b.width + 4, b.height + 4);
      canvas.drawRect(r, fill);
      canvas.drawRect(r, stroke);
    }
  }

  @override
  bool shouldRepaint(_ScorePainter old) =>
      old.scene != scene || old.color != color || old.highlights.length != highlights.length ||
      !Iterable.generate(highlights.length).every((i) => identical(old.highlights[i], highlights[i]));
}

class _Banner extends StatelessWidget {
  const _Banner({super.key, required this.color, required this.text, this.action});
  final Color color;
  final String text;
  final Widget? action;

  @override
  Widget build(BuildContext context) => Container(
        color: color,
        padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 4),
        child: Row(children: [
          const Icon(Icons.warning_amber, size: 16, color: Color(0xFFE65100)),
          const SizedBox(width: 6),
          Expanded(child: Text(text, style: Theme.of(context).textTheme.bodySmall?.copyWith(color: Colors.black87))),
          ?action,
        ]),
      );
}

class _Diagnostics extends StatelessWidget {
  const _Diagnostics({required this.diagnostics, required this.error, required this.onOmission});
  final PreviewDiagnostics? diagnostics;
  final String? error;
  final void Function(PreviewOmission) onOmission;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final d = diagnostics;
    final warnings = d?.warnings ?? const <String>[];
    return ConstrainedBox(
      key: const ValueKey('preview-diagnostics-panel'),
      constraints: const BoxConstraints(maxHeight: 320),
      child: Container(
        width: double.infinity,
        color: theme.colorScheme.surfaceContainerLow,
        child: ListView(
          padding: const EdgeInsets.all(8),
          shrinkWrap: true,
          children: [
            if (error != null) Text('Error: $error', style: TextStyle(color: theme.colorScheme.error)),
            for (final l in d?.lines ?? const <String>[]) Text(l, style: theme.textTheme.bodySmall),
            // Omission reasons, grouped; each entry selects its source symbol.
            for (final g in (d?.omissions ?? const <OmissionCategory, List<PreviewOmission>>{}).entries)
              ExpansionTile(
                key: ValueKey('preview-omissions-${g.key.name}'),
                dense: true,
                tilePadding: EdgeInsets.zero,
                title: Text('${g.key.label}: ${g.value.length} omitted', style: theme.textTheme.labelMedium),
                children: [
                  for (final o in g.value.take(200))
                    InkWell(
                      onTap: () => onOmission(o),
                      child: Padding(
                        padding: const EdgeInsets.symmetric(vertical: 1),
                        child: Text(
                          '${omissionSourceSymbol(o).isEmpty ? o.id : omissionSourceSymbol(o)} · page ${o.pageIndex + 1}'
                          ' · staff ${o.staffIndex + 1} · ${o.measureId.isEmpty ? 'no measure' : o.measureId}'
                          ' — ${o.reason}',
                          style: theme.textTheme.bodySmall,
                        ),
                      ),
                    ),
                  if (g.value.length > 200)
                    Text('… ${g.value.length - 200} more', style: theme.textTheme.bodySmall),
                ],
              ),
            if (warnings.isNotEmpty) ...[
              const SizedBox(height: 4),
              Text('${warnings.length} warning(s)', style: theme.textTheme.labelMedium),
              for (final w in warnings.take(100))
                Text('⚠ $w', style: theme.textTheme.bodySmall?.copyWith(color: const Color(0xFFE65100))),
              if (warnings.length > 100) Text('… ${warnings.length - 100} more', style: theme.textTheme.bodySmall),
            ],
          ],
        ),
      ),
    );
  }
}

class _Centered extends StatelessWidget {
  const _Centered({required this.icon, required this.title, this.detail, this.error = false});
  final IconData icon;
  final String title;
  final String? detail;
  final bool error;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    return Center(
      child: Padding(
        padding: const EdgeInsets.all(24),
        child: Column(mainAxisSize: MainAxisSize.min, children: [
          Icon(icon, size: 40, color: error ? theme.colorScheme.error : theme.colorScheme.outline),
          const SizedBox(height: 8),
          Text(title, style: theme.textTheme.titleMedium, textAlign: TextAlign.center),
          if (detail != null) ...[
            const SizedBox(height: 6),
            Text(detail!, style: theme.textTheme.bodySmall, textAlign: TextAlign.center),
          ],
        ]),
      ),
    );
  }
}
