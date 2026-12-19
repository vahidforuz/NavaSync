// Export of recognition results: the engine's artifacts (processed image,
// staff geometry, recognised symbols, relationships, report, intermediate
// images and engine overlays) per page, and the current view rendered with
// the GUI overlays.

import 'dart:io';
import 'dart:ui' as ui;

import 'package:flutter/material.dart';

import '../models/pipeline.dart';
import '../state/app_state.dart';
import 'app_scope.dart';
import 'overlay_painter.dart';

Future<void> showExportDialog(BuildContext context) =>
    showDialog<void>(context: context, builder: (_) => const ExportDialog());

class ExportDialog extends StatefulWidget {
  const ExportDialog({super.key});

  @override
  State<ExportDialog> createState() => _ExportDialogState();
}

class _ExportDialogState extends State<ExportDialog> {
  bool _allPages = false;
  bool _intermediates = true;
  bool _overlays = true;
  bool _busy = false;
  List<String>? _result;

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    return AlertDialog(
      title: const Text('Export recognition results'),
      content: SizedBox(
        width: 560,
        child: Column(
          mainAxisSize: MainAxisSize.min,
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            const Text('Each page is written to page-NNN/ in the chosen folder: processed.png, '
                'staff_geometry.json (page geometry, deskew transform, staves), page_status.json and '
                'recognition/ recognized_symbols.json, symbol_relationships.json and recognition_report.json. '
                'Pages need at least staff removal (or results restored from a project).'),
            const SizedBox(height: 8),
            RadioGroup<bool>(
              groupValue: _allPages,
              onChanged: (v) => setState(() => _allPages = v ?? false),
              child: Column(children: [
                RadioListTile<bool>(dense: true, value: false, title: Text('Current page (${s.currentPage + 1})')),
                RadioListTile<bool>(dense: true, value: true, title: Text('All pages (${s.pageCount})')),
              ]),
            ),
            CheckboxListTile(
              dense: true,
              value: _intermediates,
              onChanged: (v) => setState(() => _intermediates = v ?? false),
              title: const Text('Original page and intermediate processing images (01_original.png … 10_removal_comparison.png)'),
            ),
            CheckboxListTile(
              dense: true,
              value: _overlays,
              onChanged: (v) => setState(() => _overlays = v ?? false),
              title: const Text('Recognition overlays rendered by the engine (06_noteheads.png … all_detected_symbols.png)'),
            ),
            if (_busy) const LinearProgressIndicator(),
            if (_result != null)
              ConstrainedBox(
                constraints: const BoxConstraints(maxHeight: 160),
                child: SingleChildScrollView(
                  child: SelectableText(_result!.join('\n'), style: Theme.of(context).textTheme.bodySmall),
                ),
              ),
          ],
        ),
      ),
      actions: [
        TextButton(onPressed: _busy ? null : () => Navigator.pop(context), child: Text(_result == null ? 'Cancel' : 'Close')),
        FilledButton(
          key: const ValueKey('export-go'),
          onPressed: _busy || !s.hasDocument || s.running
              ? null
              : () async {
                  final dialogs = AppScope.dialogsOf(context);
                  final dir = await dialogs.chooseDirectory();
                  if (dir == null) return;
                  setState(() => _busy = true);
                  final pages = _allPages ? [for (var i = 0; i < s.pageCount; i++) i] : [s.currentPage];
                  final r = await s.exportResults(dir, pages, intermediates: _intermediates, overlays: _overlays);
                  try {
                    // Android: copies the export to the folder chosen in the system dialog.
                    await dialogs.finishSave(dir);
                  } on FileSystemException catch (e) {
                    r.add('Export could not be copied to the chosen folder: ${e.message}');
                  }
                  if (mounted) {
                    setState(() {
                      _busy = false;
                      _result = r;
                    });
                  }
                },
          child: const Text('Choose folder and export…'),
        ),
      ],
    );
  }
}

/// Renders [view] of the current page with the GUI overlays at full
/// resolution and writes it as PNG.
Future<String?> exportViewPng(AppState s, ScoreView view, String path) async {
  final slot = s.imageSlot(s.currentPage, view);
  final image = slot?.image;
  final page = s.current;
  if (image == null || page == null) return 'The ${view.label} view is not available on this page.';
  final recorder = ui.PictureRecorder();
  final size = Size(image.width.toDouble(), image.height.toDouble());
  final canvas = Canvas(recorder, Offset.zero & size);
  canvas.drawImage(image, Offset.zero, Paint());
  OverlayPainter(
    page: page,
    space: view.space,
    layers: Map.of(s.overlays),
    opacity: s.overlayOpacity,
    visible: s.visibleSymbols,
    selection: Set.of(s.selection),
    associated: s.associatedWithSelection,
    hovered: null,
    scale: 1,
    colorMode: s.colorMode,
    lowConfidenceThreshold: s.lowConfidenceThreshold,
  ).paint(canvas, size);
  final picture = recorder.endRecording();
  final out = await picture.toImage(image.width, image.height);
  final bytes = await out.toByteData(format: ui.ImageByteFormat.png);
  out.dispose();
  picture.dispose();
  if (bytes == null) return 'PNG encoding failed.';
  try {
    await File(path).writeAsBytes(bytes.buffer.asUint8List(), flush: true);
  } on FileSystemException catch (e) {
    return 'Cannot write $path: ${e.message}';
  }
  return null;
}
