// Keeps the recent-documents list in step with the open document: an entry
// is recorded when a score or project is opened or saved as a project, and
// a small thumbnail of its first page is stored once it is available.

import 'dart:convert';
import 'dart:ui' as ui;

import 'package:flutter/foundation.dart';
import 'package:flutter/painting.dart';

import '../../state/app_state.dart';

class RecentTracker {
  RecentTracker(this.state) {
    state.addListener(_changed);
    _changed();
  }

  final AppState state;
  String? _recordedKey;
  String? _thumbnailFor;

  /// Width of the stored thumbnail (PNG, a few kilobytes).
  static const thumbnailWidth = 132.0;

  void dispose() => state.removeListener(_changed);

  void _changed() {
    final s = state;
    // A created score is listed once saved as a project (it has no document).
    final document = s.documentPath ?? s.projectPath;
    if (!s.hasDocument || document == null) {
      _recordedKey = null;
      return;
    }
    final key = '${s.projectPath ?? ''}|$document|${s.pageCount}';
    if (key != _recordedKey) {
      _recordedKey = key;
      _thumbnailFor = null;
      s.recents.record(
        documentPath: document,
        projectPath: s.projectPath,
        pages: s.pageCount,
      );
      s.requestThumbnail(0);
    }
    final thumb = s.thumbnails[0];
    final entryKey = s.projectPath ?? document;
    if (thumb != null && _thumbnailFor != entryKey) {
      _thumbnailFor = entryKey;
      _storeThumbnail(entryKey, thumb);
    }
  }

  Future<void> _storeThumbnail(String key, ui.Image image) async {
    try {
      final png = await encodeThumbnail(image, thumbnailWidth);
      if (png != null) await state.recents.setThumbnail(key, base64Encode(png));
    } catch (e) {
      debugPrint('Recent thumbnail not stored: $e');
    }
  }

  /// [image] scaled to [width] (never up) on white paper, as PNG bytes.
  static Future<Uint8List?> encodeThumbnail(
    ui.Image image,
    double width,
  ) async {
    final scale = image.width <= width ? 1.0 : width / image.width;
    final w = (image.width * scale).round().clamp(1, 4096);
    final h = (image.height * scale).round().clamp(1, 4096);
    final recorder = ui.PictureRecorder();
    final canvas = Canvas(recorder);
    final dst = Rect.fromLTWH(0, 0, w.toDouble(), h.toDouble());
    canvas.drawRect(dst, Paint()..color = const Color(0xFFFFFFFF));
    paintImage(
      canvas: canvas,
      rect: dst,
      image: image,
      fit: BoxFit.fill,
      filterQuality: FilterQuality.medium,
    );
    final scaled = await recorder.endRecording().toImage(w, h);
    try {
      final data = await scaled.toByteData(format: ui.ImageByteFormat.png);
      return data?.buffer.asUint8List();
    } finally {
      scaled.dispose();
    }
  }
}
