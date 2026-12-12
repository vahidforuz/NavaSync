// Recognition overlays drawn by the GUI from the engine's results, in the
// coordinate space of the displayed image:
//  * processed (deskewed) views use the symbols' `bounds`/`center` and the
//    staff samples as delivered;
//  * original-page views use `original_bounds`/`original_center` and map
//    staff samples and relationship anchors through the engine's inverse
//    deskew transform.
// Painting happens inside the InteractiveViewer child, so zoom, panning and
// window resizing transform image and overlay together.

import 'dart:math' as math;

import 'package:flutter/material.dart';

import '../models/pipeline.dart';
import '../models/recognition.dart';
import '../state/app_state.dart';
import '../state/correction.dart';
import 'theme.dart';

class OverlayPainter extends CustomPainter {
  OverlayPainter({
    required this.page,
    required this.space,
    required this.layers,
    required this.opacity,
    required this.visible,
    required this.selection,
    required this.associated,
    required this.hovered,
    required this.scale,
    this.colorMode = OverlayColorMode.symbolType,
    this.lowConfidenceThreshold = 0.6,
    this.unresolved = const {},
  });

  final PageRecognition page;
  final CoordinateSpace space;
  final Map<OverlayLayer, bool> layers;
  final double opacity;
  final List<RecognizedSymbol> visible;
  final Set<String> selection;
  final Set<String> associated;
  final String? hovered;
  final double scale; // current zoom, keeps strokes and labels legible
  final OverlayColorMode colorMode;
  final double lowConfidenceThreshold;

  /// Symbols with unresolved or ambiguous relationships (engine validation),
  /// outlined with a dashed frame in the correction-status colouring.
  final Set<String> unresolved;

  bool _on(OverlayLayer l) => layers[l] ?? false;

  @override
  void paint(Canvas canvas, Size size) {
    final px = 1 / scale.clamp(0.05, 50); // one screen pixel in image units
    final geometry = page.geometry;

    if (_on(OverlayLayer.staffLines) && geometry != null) {
      final paint = Paint()
        ..color = staffLineColor.withValues(alpha: 0.75 * opacity)
        ..style = PaintingStyle.stroke
        ..strokeWidth = math.max(1.0, 1.5 * px);
      for (final staff in geometry.staves) {
        for (final line in staff.lines) {
          if (line.points.length < 2) continue;
          final path = Path();
          for (var i = 0; i < line.points.length; i++) {
            final q = geometry.toSpace(line.points[i], space);
            i == 0 ? path.moveTo(q.dx, q.dy) : path.lineTo(q.dx, q.dy);
          }
          canvas.drawPath(path, paint);
        }
        if (_on(OverlayLayer.labels)) {
          final anchor = geometry.toSpace(staff.bounds.topLeft, space);
          _label(canvas, 'staff ${staff.index}', anchor + Offset(0, -14 * px), staffLineColor, px);
        }
      }
    }

    // Relationships (centre to centre) below the boxes.
    final byId = {for (final s in visible) s.id: s};
    if (_on(OverlayLayer.relationships)) {
      final paint = Paint()
        ..style = PaintingStyle.stroke
        ..strokeWidth = math.max(1.0, 1.5 * px);
      for (final r in page.relationships) {
        if (r.kind == 'accidental_notehead') continue; // drawn below
        final a = byId[r.from], b = byId[r.to];
        if (a == null || b == null) continue;
        final highlighted = selection.contains(r.from) || selection.contains(r.to);
        paint.color = (highlighted ? associatedColor : const Color(0xFF6D4C41)).withValues(
            alpha: (highlighted ? 1.0 : 0.55) * opacity);
        final p1 = a.centerIn(space), p2 = b.centerIn(space);
        if (r.ambiguous) {
          _dashed(canvas, p1, p2, paint, 4 * px);
        } else {
          canvas.drawLine(p1, p2, paint);
        }
      }
    }

    // Accidental → notehead links: an arrow from the accidental's right edge
    // to the notehead it alters (dashed: ambiguous candidates). Shown with
    // the relationship layer, and always for a selected or hovered
    // accidental or notehead.
    final accidentalsOn = _on(OverlayLayer.accidentals);
    for (final r in page.relationships) {
      if (r.kind != 'accidental_notehead' || !accidentalsOn) continue;
      final a = byId[r.from], b = byId[r.to];
      if (a == null || b == null) continue;
      final highlighted = selection.contains(r.from) || selection.contains(r.to) || hovered == r.from || hovered == r.to;
      if (!highlighted && !_on(OverlayLayer.relationships)) continue;
      final ra = a.boundsIn(space), rb = b.boundsIn(space);
      final p1 = Offset(ra.right, ra.center.dy), p2 = Offset(rb.left, rb.center.dy);
      final paint = Paint()
        ..style = PaintingStyle.stroke
        ..strokeWidth = math.max(highlighted ? 2.0 : 1.0, (highlighted ? 3.0 : 1.5) * px)
        ..color = (highlighted ? associatedColor : symbolColor(SymbolKind.accidental))
            .withValues(alpha: (highlighted ? 1.0 : 0.7) * opacity);
      if (r.ambiguous) {
        _dashed(canvas, p1, p2, paint, 4 * px);
      } else {
        canvas.drawLine(p1, p2, paint);
      }
      _arrowHead(canvas, p1, p2, paint, 6 * px);
    }

    final boxPaint = Paint()..style = PaintingStyle.stroke;
    final fillPaint = Paint()..style = PaintingStyle.fill;
    for (final s in visible) {
      final layer = OverlayLayer.forKind(s.kind);
      if (layer != null && !_on(layer)) continue;
      final r = s.boundsIn(space);
      final status = CorrectionStatus.of(s, lowConfidenceThreshold);
      final byStatus = colorMode == OverlayColorMode.correctionStatus;
      final color = byStatus ? status.color : _typeColor(s);
      final isSel = selection.contains(s.id);
      final isAssoc = associated.contains(s.id);
      final isHover = hovered == s.id;
      fillPaint.color = color.withValues(alpha: (isSel ? 0.30 : 0.12) * opacity);
      canvas.drawRect(r, fillPaint);
      boxPaint
        ..color = color.withValues(alpha: opacity)
        ..strokeWidth = math.max(1.0, 1.5 * px);
      final dashed = byStatus ? status == CorrectionStatus.lowConfidence : s.status != 'recognized';
      if (dashed) {
        _dashedRect(canvas, r, boxPaint, 3 * px);
      } else {
        canvas.drawRect(r, boxPaint);
      }
      if (s.verified) _check(canvas, r, px);
      if (byStatus && unresolved.contains(s.id)) {
        _dashedRect(
            canvas,
            r.inflate(4 * px),
            Paint()
              ..style = PaintingStyle.stroke
              ..strokeWidth = math.max(1.0, 1.5 * px)
              ..color = unresolvedColor.withValues(alpha: opacity),
            3 * px);
      }
      if (isAssoc || isSel || isHover) {
        final hp = Paint()
          ..style = PaintingStyle.stroke
          ..strokeWidth = math.max(2.0, 3 * px)
          ..color = isSel ? selectionColor : (isHover ? hoverColor : associatedColor);
        canvas.drawRect(r.inflate(2 * px), hp);
      }
      final parts = <String>[
        if (_on(OverlayLayer.labels)) s.id,
        if (_on(OverlayLayer.confidence)) s.hasConfidence ? s.confidence.toStringAsFixed(2) : 'manual',
      ];
      if (parts.isNotEmpty && (scale > 0.35 || isSel)) {
        _label(canvas, parts.join(' '), r.topLeft + Offset(0, -12 * px), color, px);
      }
    }

  }

  /// Colour by symbol type; accidentals by their preliminary role (potential
  /// key signature, without a notehead, or local and associated).
  Color _typeColor(RecognizedSymbol s) {
    if (s.kind != SymbolKind.accidental) return symbolColor(s.kind);
    return switch (page.accidentalAssociation(s)) {
      AccidentalAssociation.keySignature => keySignatureColor,
      AccidentalAssociation.unassociated => unassociatedAccidentalColor,
      _ => symbolColor(SymbolKind.accidental),
    };
  }

  void _arrowHead(Canvas canvas, Offset from, Offset to, Paint paint, double size) {
    final d = to - from;
    final len = d.distance;
    if (len < 1e-6) return;
    final u = d / len, n = Offset(-u.dy, u.dx);
    final path = Path()
      ..moveTo(to.dx, to.dy)
      ..lineTo((to - u * size + n * size * 0.5).dx, (to - u * size + n * size * 0.5).dy)
      ..moveTo(to.dx, to.dy)
      ..lineTo((to - u * size - n * size * 0.5).dx, (to - u * size - n * size * 0.5).dy);
    canvas.drawPath(path, paint);
  }

  /// Dashed frame of symbols whose relationships are unresolved or ambiguous.
  static const Color unresolvedColor = Color(0xFF8E24AA);

/// Small check mark at the top-right corner of a verified symbol.
  void _check(Canvas canvas, Rect r, double px) {
    final o = r.topRight + Offset(-1 * px, 1 * px);
    final u = 3.0 * px;
    final path = Path()
      ..moveTo(o.dx - 3 * u, o.dy + 1.5 * u)
      ..lineTo(o.dx - 1.8 * u, o.dy + 2.7 * u)
      ..lineTo(o.dx, o.dy);
    canvas.drawPath(
        path,
        Paint()
          ..style = PaintingStyle.stroke
          ..strokeWidth = math.max(1.5, 2 * px)
          ..color = CorrectionStatus.verified.color.withValues(alpha: opacity));
  }

  void _label(Canvas canvas, String text, Offset at, Color color, double px) {
    final tp = TextPainter(
      text: TextSpan(
        text: text,
        style: TextStyle(
          fontSize: 10.5 * px,
          color: Colors.white,
          fontWeight: FontWeight.w600,
          background: Paint()..color = color.withValues(alpha: 0.85 * opacity),
        ),
      ),
      textDirection: TextDirection.ltr,
    )..layout();
    tp.paint(canvas, at);
  }

  void _dashed(Canvas canvas, Offset a, Offset b, Paint paint, double dash) {
    final d = b - a;
    final len = d.distance;
    if (len == 0) return;
    final dir = d / len;
    for (var t = 0.0; t < len; t += dash * 2) {
      canvas.drawLine(a + dir * t, a + dir * math.min(t + dash, len), paint);
    }
  }

  void _dashedRect(Canvas canvas, Rect r, Paint paint, double dash) {
    _dashed(canvas, r.topLeft, r.topRight, paint, dash);
    _dashed(canvas, r.topRight, r.bottomRight, paint, dash);
    _dashed(canvas, r.bottomRight, r.bottomLeft, paint, dash);
    _dashed(canvas, r.bottomLeft, r.topLeft, paint, dash);
  }

  @override
  bool shouldRepaint(OverlayPainter old) =>
      old.page != page ||
      old.space != space ||
      old.opacity != opacity ||
      old.visible != visible ||
      old.hovered != hovered ||
      old.scale != scale ||
      old.colorMode != colorMode ||
      old.lowConfidenceThreshold != lowConfidenceThreshold ||
      old.unresolved.length != unresolved.length ||
      !old.unresolved.containsAll(unresolved) ||
      old.selection.length != selection.length ||
      !old.selection.containsAll(selection) ||
      old.associated.length != associated.length ||
      old.layers.toString() != layers.toString();
}

/// Rubber band of the rectangle selection.
class SelectionRectPainter extends CustomPainter {
  SelectionRectPainter(this.rect, this.scale);
  final Rect rect;
  final double scale;

  @override
  void paint(Canvas canvas, Size size) {
    final px = 1 / scale.clamp(0.05, 50);
    canvas.drawRect(rect, Paint()..color = selectionColor.withValues(alpha: 0.15));
    canvas.drawRect(
        rect,
        Paint()
          ..color = selectionColor
          ..style = PaintingStyle.stroke
          ..strokeWidth = 1.5 * px);
  }

  @override
  bool shouldRepaint(SelectionRectPainter old) => old.rect != rect || old.scale != scale;
}
