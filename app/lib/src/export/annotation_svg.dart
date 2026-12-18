import 'package:flutter/material.dart';

import '../models/annotations.dart';
import '../models/music_edit.dart';
import '../models/preview.dart';
import '../state/annotations.dart';

String _escape(String value) => value
    .replaceAll('&', '&amp;')
    .replaceAll('<', '&lt;')
    .replaceAll('>', '&gt;')
    .replaceAll('"', '&quot;')
    .replaceAll("'", '&apos;');
String _number(num n) => n.toStringAsFixed(3);
String _rgb(Color color) =>
    '#${color.toARGB32().toRadixString(16).padLeft(8, '0').substring(2)}';

/// What [composeAnnotatedSvg] drew and could not place (Step 21.5).
class AnnotationExportStats {
  /// Drawn annotations (summed over pages) and those anchored to a page
  /// rather than to a measure or note.
  int placed = 0, pageAnchored = 0;
}

/// Adds vector ink after notation without changing the underlying SVG.
/// Page coordinates in the editor begin at (0,0); the SVG viewBox may not.
String composeAnnotatedSvg(
  String source,
  AnnotationController controller, {
  required int page,
  required Size size,
  required RenderedScore score,
  required List<StaffSlot> slots,
  required Offset viewBoxOrigin,
  Set<String>? layerIds,
  // Step 21.5: stroke widths and font sizes are in the units of the render
  // they were drawn on; a render at another scale multiplies them by
  // `inkScale` so they keep their size relative to the music.
  double inkScale = 1,
  AnnotationExportStats? stats,
}) {
  final end = source.lastIndexOf('</svg>');
  if (end < 0) throw const FormatException('SVG has no closing element');
  final out = StringBuffer(
    '<g id="navasync-annotations" transform="translate(${_number(viewBoxOrigin.dx)} ${_number(viewBoxOrigin.dy)})">',
  );
  for (final a in controller.items) {
    if (a.document != 'digital' ||
        !(layerIds?.contains(a.layerId) ?? controller.canSee(a.layerId))) {
      continue;
    }
    final r = controller.resolve(
      a,
      document: 'digital',
      page: page,
      size: size,
      score: score,
      slots: slots,
    );
    if (r == null) continue;
    stats?.placed++;
    if (a.anchor == AnchorKind.page) stats?.pageAnchored++;
    final fontSize = a.fontSize * inkScale, thickness = a.thickness * inkScale;
    final points = a.points
        .map((p) => AnnotationCoordinates.fromLocal(Offset(p.x, p.y), r))
        .toList();
    final color = _rgb(a.color), opacity = _number(a.opacity);
    if (a.kind == AnnotationKind.text) {
      final first = points.first;
      final width = a.width * r.width, height = a.height * r.height;
      if (a.background != null && a.background!.a > 0) {
        out.write(
          '<rect x="${_number(first.dx)}" y="${_number(first.dy)}" width="${_number(width)}" height="${_number(height)}" fill="${_rgb(a.background!)}" fill-opacity="${_number(a.background!.a)}"/>',
        );
      }
      if (a.border) {
        out.write(
          '<rect x="${_number(first.dx)}" y="${_number(first.dy)}" width="${_number(width)}" height="${_number(height)}" fill="none" stroke="$color"/>',
        );
      }
      final lines = a.text.split('\n');
      for (var i = 0; i < lines.length; i++) {
        final y = first.dy + fontSize * (i + 1) * 1.2;
        if (y > first.dy + height) break;
        final x =
            first.dx +
            (a.align == TextAlign.center
                ? width / 2
                : a.align == TextAlign.right
                ? width
                : 0);
        final anchor = a.align == TextAlign.center
            ? 'middle'
            : a.align == TextAlign.right
            ? 'end'
            : 'start';
        out.write(
          '<text x="${_number(x)}" y="${_number(y)}" text-anchor="$anchor" font-family="sans-serif" font-size="${_number(fontSize)}" fill="$color" fill-opacity="$opacity">${_escape(lines[i])}</text>',
        );
      }
    } else {
      if (points.length == 1) {
        out.write(
          '<circle cx="${_number(points.first.dx)}" cy="${_number(points.first.dy)}" r="${_number(thickness / 2)}" fill="$color" fill-opacity="$opacity"/>',
        );
      } else {
        for (var i = 1; i < points.length; i++) {
          final width =
              thickness * (a.points[i - 1].pressure + a.points[i].pressure) / 2;
          out.write(
            '<path d="M ${_number(points[i - 1].dx)} ${_number(points[i - 1].dy)} L ${_number(points[i].dx)} ${_number(points[i].dy)}" fill="none" stroke="$color" stroke-opacity="$opacity" stroke-width="${_number(width)}" stroke-linecap="round"/>',
          );
        }
      }
    }
  }
  out.write('</g>');
  return source.replaceRange(end, end, out.toString());
}
