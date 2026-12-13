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
import '../models/signatures.dart';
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
    this.selectedMeasure,
    this.selectedSignature,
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

  /// Measure selected on the page (stage 12).
  final String? selectedMeasure;

  /// Signature selected on the page (step 13).
  final String? selectedSignature;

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

    _paintMeasures(canvas, px);

    // Relationships (centre to centre) below the boxes.
    final byId = {for (final s in visible) s.id: s};
    if (_on(OverlayLayer.relationships)) {
      final paint = Paint()
        ..style = PaintingStyle.stroke
        ..strokeWidth = math.max(1.0, 1.5 * px);
      for (final r in page.relationships) {
        if (r.kind == 'accidental_notehead') continue; // drawn below
        if (r.kind == 'repeat_dot_barline' && !_on(OverlayLayer.repeatDots)) continue;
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
      if (s.kind == SymbolKind.barline) _barlineLines(canvas, s, color, px);
      if (s.kind == SymbolKind.ledgerLine) _ledgerStroke(canvas, s, color, px);
      if (s.isManual && (s.kind == SymbolKind.barline || s.kind == SymbolKind.repeatDot || s.kind == SymbolKind.ledgerLine)) {
        // Manual barlines and dots: a second, outer frame.
        canvas.drawRect(
            r.inflate(3 * px),
            Paint()
              ..style = PaintingStyle.stroke
              ..strokeWidth = math.max(1.0, 1 * px)
              ..color = color.withValues(alpha: 0.8 * opacity));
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

    _paintSignatures(canvas, px);
    _paintLedgerGeometry(canvas, px, byId);
    _paintPitch(canvas, px);
    _paintDuration(canvas, px);
  }

  static Color pitchColor(InterpretedNote n) => n.isManual
      ? pitchManualColor
      : switch (n.status) {
          PitchStatus.resolved => pitchResolvedColor,
          PitchStatus.ambiguous => pitchAmbiguousColor,
          PitchStatus.unresolved => pitchUnresolvedColor,
        };

  /// Step 15: a status frame around ambiguous, unresolved and manual
  /// pitches, and the pitch name of every notehead. Labels are placed at the
  /// first free spot around the head (right, above, below, left, ...) so
  /// they do not overlap each other.
  void _paintPitch(Canvas canvas, double px) {
    final p = page.pitch;
    if (p == null) return;
    final showMarks = _on(OverlayLayer.pitch);
    final showLabels = _on(OverlayLayer.pitchLabels);
    if (!showMarks && !showLabels) return;
    final placed = <Rect>[];
    for (final n in p.notes) {
      final h = page.symbol(n.noteheadId);
      if (h == null) continue;
      final selected = selection.contains(h.id) || hovered == h.id;
      final color = pitchColor(n);
      final r = h.boundsIn(space);
      if (showMarks && (n.status != PitchStatus.resolved || n.isManual || selected)) {
        final paint = Paint()
          ..style = PaintingStyle.stroke
          ..strokeWidth = math.max(1.5, (selected ? 2.5 : 1.8) * px)
          ..color = color.withValues(alpha: opacity);
        final frame = r.inflate(3 * px);
        n.status == PitchStatus.ambiguous ? _dashedRect(canvas, frame, paint, 3 * px) : canvas.drawRect(frame, paint);
      }
      if (!showLabels || !(scale > 0.35 || selected)) continue;
      final tp = _labelPainter(n.label, color, px);
      final w = tp.width, ht = tp.height, gap = 3 * px;
      final spots = [
        Offset(r.right + gap, r.center.dy - ht / 2),
        Offset(r.left, r.top - gap - ht),
        Offset(r.left, r.bottom + gap),
        Offset(r.left - gap - w, r.center.dy - ht / 2),
        Offset(r.right + gap, r.top - gap - ht),
        Offset(r.right + gap, r.bottom + gap),
      ];
      var at = spots.first;
      for (final s in spots) {
        final box = Rect.fromLTWH(s.dx, s.dy, w, ht);
        if (!placed.any((o) => o.overlaps(box))) {
          at = s;
          break;
        }
      }
      placed.add(Rect.fromLTWH(at.dx, at.dy, w, ht));
      tp.paint(canvas, at);
    }
  }

  static Color durationColor(NoteDuration d) => d.isManual
      ? durationManualColor
      : switch (d.status) {
          DurationStatus.resolved => durationResolvedColor,
          DurationStatus.ambiguous => durationAmbiguousColor,
          DurationStatus.unresolved => durationUnresolvedColor,
          DurationStatus.unsupported => durationUnsupportedColor,
        };

  /// Step 16: a status frame around uncertain and manual durations, and
  /// "C4 — Quarter" / "Rest — Half" labels (pitch and duration together),
  /// placed below the symbol where free so they do not cover pitch labels.
  /// Augmentation dot → note links of the selection are drawn dashed.
  void _paintDuration(Canvas canvas, double px) {
    final notes = page.pitch?.notes ?? const <InterpretedNote>[];
    final rests = page.duration?.rests ?? const <InterpretedRest>[];
    final showMarks = _on(OverlayLayer.duration);
    final showLabels = _on(OverlayLayer.durationLabels);
    if (showMarks || showLabels) {
      final placed = <Rect>[];
      void one(String symbolId, NoteDuration? d, String text) {
        final h = page.symbol(symbolId);
        if (h == null || d == null) return;
        final selected = selection.contains(h.id) || hovered == h.id;
        final color = durationColor(d);
        final r = h.boundsIn(space);
        if (showMarks && (d.status != DurationStatus.resolved || d.isManual || selected)) {
          final paint = Paint()
            ..style = PaintingStyle.stroke
            ..strokeWidth = math.max(1.5, (selected ? 2.5 : 1.8) * px)
            ..color = color.withValues(alpha: opacity);
          final frame = r.inflate(5 * px);
          d.status == DurationStatus.resolved || d.isManual
              ? canvas.drawRect(frame, paint)
              : _dashedRect(canvas, frame, paint, 3 * px);
        }
        if (!showLabels || !(scale > 0.35 || selected)) return;
        final tp = _labelPainter(text, color, px);
        final w = tp.width, ht = tp.height, gap = 4 * px;
        final spots = [
          Offset(r.left, r.bottom + gap),
          Offset(r.left, r.bottom + 2 * gap + ht),
          Offset(r.right + gap, r.bottom + gap),
          Offset(r.left, r.top - gap - ht),
          Offset(r.left - gap - w, r.bottom + gap),
        ];
        var at = spots.first;
        for (final s in spots) {
          final box = Rect.fromLTWH(s.dx, s.dy, w, ht);
          if (!placed.any((o) => o.overlaps(box))) {
            at = s;
            break;
          }
        }
        placed.add(Rect.fromLTWH(at.dx, at.dy, w, ht));
        tp.paint(canvas, at);
      }

      for (final n in notes) {
        one(n.noteheadId, n.duration, n.pitchDurationLabel);
      }
      for (final r in rests) {
        one(r.restId, r.duration, r.label);
      }
    }
    // Dot links of selected dots / notes.
    final links = page.duration?.dotTargets ?? const <String, List<String>>{};
    if (!_on(OverlayLayer.augmentationDots)) return;
    final paint = Paint()
      ..style = PaintingStyle.stroke
      ..strokeWidth = math.max(1.0, 1.5 * px)
      ..color = symbolColor(SymbolKind.augmentationDot).withValues(alpha: opacity);
    for (final e in links.entries) {
      final dot = page.symbol(e.key);
      if (dot == null) continue;
      final active = selection.contains(e.key) || e.value.any(selection.contains);
      if (!active) continue;
      for (final t in e.value) {
        final target = page.symbol(t);
        if (target == null) continue;
        _dashed(canvas, dot.boundsIn(space).center, target.boundsIn(space).center, paint, 3 * px);
      }
    }
  }

  /// The fitted centre line of a ledger line (its endpoints, processed
  /// coordinates), over its box.
  void _ledgerStroke(Canvas canvas, RecognizedSymbol s, Color color, double px) {
    final a = s.attributes;
    final g = page.geometry;
    final lx = a['left_x'], ly = a['left_y'], rx = a['right_x'], ry = a['right_y'];
    if (lx == null || ly == null || rx == null || ry == null) return;
    Offset map(Offset p) => g == null ? p : g.toSpace(p, space);
    final paint = Paint()
      ..style = PaintingStyle.stroke
      ..strokeWidth = math.max(1.5, 2.5 * px)
      ..color = color.withValues(alpha: opacity);
    final p1 = map(Offset(lx, ly)), p2 = map(Offset(rx, ry));
    if (s.status != 'recognized') {
      _dashed(canvas, p1, p2, paint, 4 * px);
    } else {
      canvas.drawLine(p1, p2, paint);
    }
  }

  /// Step 14: ledger line → notehead links of the selection, ledger
  /// positions a notehead needs but that were not found (dashed orange,
  /// labelled "inferred": never drawn as detected lines), staff position
  /// labels of noteheads outside the staff, and ambiguous staff
  /// assignments (dashed red frame with the candidate staves).
  void _paintLedgerGeometry(Canvas canvas, double px, Map<String, RecognizedSymbol> byId) {
    final lg = page.ledgerGeometry;
    final showLedgers = _on(OverlayLayer.ledgerLines);
    final showGeometry = _on(OverlayLayer.ledgerGeometry);
    final showAmbiguous = _on(OverlayLayer.staffAmbiguity);
    final g = page.geometry;
    Offset map(Offset p) => g == null ? p : g.toSpace(p, space);
    if (showLedgers) {
      for (final r in page.relationships) {
        if (r.kind != 'ledger_line_notehead') continue;
        final highlighted = selection.contains(r.from) || selection.contains(r.to) || hovered == r.from || hovered == r.to;
        if (!highlighted && !_on(OverlayLayer.relationships)) continue;
        final a = byId[r.from], b = byId[r.to];
        if (a == null || b == null) continue;
        final paint = Paint()
          ..style = PaintingStyle.stroke
          ..strokeWidth = math.max(1.0, (highlighted ? 2.5 : 1.2) * px)
          ..color = (highlighted ? associatedColor : symbolColor(SymbolKind.ledgerLine))
              .withValues(alpha: (highlighted ? 1.0 : 0.6) * opacity);
        final p1 = a.centerIn(space), p2 = b.centerIn(space);
        r.ambiguous ? _dashed(canvas, p1, p2, paint, 3 * px) : canvas.drawLine(p1, p2, paint);
      }
    }
    if (lg == null || (!showGeometry && !showAmbiguous)) return;
    for (final n in lg.noteheads.values) {
      final h = page.symbol(n.notehead);
      if (h == null) continue;
      final hb = h.bounds; // processed
      final selected = selection.contains(h.id) || hovered == h.id;
      if (showGeometry) {
        final il = h.attributes['interline'] ?? hb.height;
        for (final rl in n.requiredLedgers) {
          if (rl.evidence != LedgerEvidence.inferred) continue;
          final paint = Paint()
            ..style = PaintingStyle.stroke
            ..strokeWidth = math.max(1.5, 2 * px)
            ..color = inferredLedgerColor.withValues(alpha: opacity);
          final p1 = map(Offset(hb.left - 0.4 * il, rl.y)), p2 = map(Offset(hb.right + 0.4 * il, rl.y));
          _dashed(canvas, p1, p2, paint, 3 * px);
          if (scale > 0.35 || selected) {
            _label(canvas, 'inferred ${rl.position}', p2 + Offset(3 * px, -6 * px), inferredLedgerColor, px);
          }
        }
        final outside = n.position > 9 || n.position < -1;
        if ((outside || selected) && (scale > 0.5 || selected)) {
          final at = h.boundsIn(space);
          _label(canvas, 'p ${n.position}', at.bottomLeft + Offset(0, 2 * px), staffPositionColor, px);
        }
      }
      if (showAmbiguous && n.assignment == StaffAssignment.ambiguous) {
        final r = h.boundsIn(space).inflate(5 * px);
        final paint = Paint()
          ..style = PaintingStyle.stroke
          ..strokeWidth = math.max(1.5, 2 * px)
          ..color = ambiguousStaffColor.withValues(alpha: opacity);
        _dashedRect(canvas, r, paint, 3 * px);
        final staves = n.candidates.take(2).map((c) => c.staffIndex + 1).join('/');
        _label(canvas, 'staff? ${staves.isEmpty ? '' : staves}', r.topRight + Offset(2 * px, -12 * px),
            ambiguousStaffColor, px);
      }
    }
  }

  /// Key and time signatures, deleted signatures, musical context and
  /// signature warnings (step 13). Not colour-only: every box carries a text
  /// label (type and value), uncertain readings are dashed, corrections are
  /// marked "✎" (manual) or "✓" (verified), deleted ones are crossed out,
  /// warnings carry a "!" badge.
  void _paintSignatures(Canvas canvas, double px) {
    final sig = page.signatures;
    if (sig == null) return;
    final keys = _on(OverlayLayer.keySignatures), times = _on(OverlayLayer.timeSignatures);
    final warnings = _on(OverlayLayer.signatureWarnings);
    Rect? box(Rect? processed, Rect? original) => space == CoordinateSpace.original ? original : processed;
    String mark(String provenance) => switch (provenance) { 'manual' => '✎ ', 'verified' => '✓ ', _ => '' };
    String role(String r) => switch (r) {
          'courtesy' => ' (courtesy)',
          'repeated' => ' (repeated)',
          'restatement' => ' (restated)',
          'change' => ' (change)',
          _ => '',
        };
    void draw(String id, Rect r, Color color, String text, {required bool uncertain, required bool hasWarnings}) {
      final sel = id == selectedSignature;
      canvas.drawRect(r, Paint()..color = color.withValues(alpha: (sel ? 0.28 : 0.10) * opacity));
      final stroke = Paint()
        ..style = PaintingStyle.stroke
        ..strokeWidth = math.max(1.5, 2 * px)
        ..color = color.withValues(alpha: opacity);
      if (uncertain) {
        _dashedRect(canvas, r, stroke, 4 * px);
      } else {
        canvas.drawRect(r, stroke);
      }
      if (sel) {
        canvas.drawRect(
            r.inflate(3 * px),
            Paint()
              ..style = PaintingStyle.stroke
              ..strokeWidth = math.max(2.0, 3 * px)
              ..color = selectionColor);
      }
      _label(canvas, text, r.bottomLeft + Offset(0, 2 * px), color, px);
      if (warnings && hasWarnings) _label(canvas, '!', r.topRight + Offset(1 * px, -12 * px), signatureWarningColor, px);
    }

    if (keys) {
      for (final k in sig.keys) {
        if (k.implicit) continue; // no glyphs: shown by the context layer
        final r = box(k.bounds, k.originalBounds);
        if (r == null) continue;
        draw(k.id, r, keyOccurrenceColor, '${mark(k.provenance)}K ${keyText(k.fifths)}${role(k.role)}',
            uncertain: k.status != 'recognized', hasWarnings: k.warnings.isNotEmpty);
      }
    }
    if (times) {
      for (final t in sig.times) {
        final r = box(t.bounds, t.originalBounds);
        if (r == null) continue;
        final value = t.numerator == null && t.enteredNumerator != null
            ? '${t.enteredNumerator}/${t.enteredDenominator} unsupported'
            : timeText(t.displayType, t.numerator, t.denominator);
        draw(t.id, r, timeOccurrenceColor, '${mark(t.provenance)}T $value${role(t.role)}',
            uncertain: t.status != 'recognized', hasWarnings: t.warnings.isNotEmpty || t.conflicts.isNotEmpty);
      }
    }
    for (final d in sig.deleted) {
      if (!(d.isKey ? keys : times)) continue;
      final r = box(d.bounds, d.originalBounds);
      if (r == null) continue;
      final p = Paint()
        ..style = PaintingStyle.stroke
        ..strokeWidth = math.max(1.0, 1.5 * px)
        ..color = deletedSignatureColor.withValues(alpha: opacity);
      _dashedRect(canvas, r, p, 3 * px);
      canvas.drawLine(r.topLeft, r.bottomRight, p);
      canvas.drawLine(r.topRight, r.bottomLeft, p);
      if (d.correctionId == selectedSignature) {
        canvas.drawRect(
            r.inflate(3 * px),
            Paint()
              ..style = PaintingStyle.stroke
              ..strokeWidth = math.max(2.0, 3 * px)
              ..color = selectionColor);
      }
      _label(canvas, '✕ ${d.isKey ? 'K' : 'T'} deleted', r.bottomLeft + Offset(0, 2 * px), deletedSignatureColor, px);
    }

    // Musical context: the effective clef, key and meter at the start of
    // each measure (and where they change inside it), per staff.
    final g = page.geometry;
    if (g == null || !(_on(OverlayLayer.musicalContext) || warnings)) return;
    for (final c in sig.contexts) {
      final staff = staffIndexOf(c.staffId);
      if (staff < 0 || staff >= g.staves.length) continue;
      final top = g.staves[staff].bounds.top;
      final at = g.toSpace(Offset(c.x, top), space) + Offset(2 * px, -13 * px);
      final problem = c.unresolved || c.conflicts.isNotEmpty;
      if (_on(OverlayLayer.musicalContext)) {
        final text = '${c.clef ?? '?'} · ${keyText(c.fifths)} · ${timeText(c.displayType ?? 'numeric', c.numerator, c.denominator)}'
            '${problem ? ' (${c.status.replaceAll('_', ' ')})' : ''}';
        _label(canvas, text, at, problem ? signatureWarningColor : contextColor, px);
      } else if (problem) {
        _label(canvas, '! ${c.status.replaceAll('_', ' ')}', at, signatureWarningColor, px);
      }
    }
  }

  /// The lines of a barline (thin/heavy) as filled bars, and for a barline
  /// spanning several staves a marker on its left edge.
  void _barlineLines(Canvas canvas, RecognizedSymbol b, Color color, double px) {
    final g = page.geometry;
    final fill = Paint()
      ..style = PaintingStyle.fill
      ..color = color.withValues(alpha: 0.55 * opacity);
    for (final l in b.barlineLines) {
      final r = Rect.fromLTRB(l.x - l.width / 2, l.top, l.x + l.width / 2, l.bottom);
      if (space == CoordinateSpace.original && g != null) {
        final p1 = g.toSpace(Offset(r.left, r.top), space), p2 = g.toSpace(Offset(r.right, r.top), space);
        final p3 = g.toSpace(Offset(r.right, r.bottom), space), p4 = g.toSpace(Offset(r.left, r.bottom), space);
        canvas.drawPath(Path()..addPolygon([p1, p2, p3, p4], true), fill);
      } else {
        canvas.drawRect(r, fill);
      }
    }
    if (b.lastStaff > b.firstStaff) {
      final r = b.boundsIn(space);
      final p = Paint()
        ..style = PaintingStyle.stroke
        ..strokeWidth = math.max(1.0, 2 * px)
        ..color = color.withValues(alpha: opacity);
      canvas.drawLine(r.topLeft - Offset(4 * px, 0), r.bottomLeft - Offset(4 * px, 0), p);
    }
  }

  /// Measures: a faint frame per staff region, the logical number, and
  /// inferred or uncertain boundaries (dashed orange: never shown as
  /// detected barlines).
  void _paintMeasures(Canvas canvas, double px) {
    final ms = page.measures;
    if (ms == null) return;
    final showBoxes = _on(OverlayLayer.measures);
    final showNumbers = _on(OverlayLayer.measureNumbers);
    final showUncertain = _on(OverlayLayer.uncertainBoundaries);
    if (!showBoxes && !showNumbers && !showUncertain) return;
    final g = page.geometry;
    for (var i = 0; i < ms.measures.length; i++) {
      final m = ms.measures[i];
      final sel = m.id == selectedMeasure;
      final base = m.uncertain ? uncertainMeasureColor : measureColor;
      if (showBoxes || sel) {
        final fill = Paint()
          ..style = PaintingStyle.fill
          ..color = base.withValues(alpha: (sel ? 0.22 : (i.isEven ? 0.06 : 0.10)) * opacity);
        final stroke = Paint()
          ..style = PaintingStyle.stroke
          ..strokeWidth = math.max(1.0, (sel ? 3 : 1) * px)
          ..color = (sel ? selectionColor : base).withValues(alpha: (sel ? 1.0 : 0.6) * opacity);
        for (final r in m.regions) {
          final b = space == CoordinateSpace.original ? r.originalBounds : r.bounds;
          canvas.drawRect(b, fill);
          if (m.empty || m.possiblePickup) {
            _dashedRect(canvas, b, stroke, 4 * px);
          } else {
            canvas.drawRect(b, stroke);
          }
        }
      }
      if (showNumbers && m.regions.isNotEmpty) {
        final first = space == CoordinateSpace.original ? m.regions.first.originalBounds : m.regions.first.bounds;
        final flags = [
          if (m.possiblePickup) 'pickup?',
          if (m.empty) 'empty',
          if (m.uncertain) m.status,
          if (ms.provisional) 'provisional',
        ];
        _label(canvas, '${m.logicalIndex}${flags.isEmpty ? '' : ' (${flags.join(', ')})'}',
            first.topLeft + Offset(2 * px, -26 * px), sel ? const Color(0xFF795548) : base, px);
      }
      if (showUncertain) {
        for (final b in [m.left, m.right]) {
          if (!b.inferred && b.complete && b.warnings.isEmpty) continue;
          final p = Paint()
            ..style = PaintingStyle.stroke
            ..strokeWidth = math.max(1.5, 2.5 * px)
            ..color = (b.inferred ? inferredBoundaryColor : uncertainMeasureColor).withValues(alpha: opacity);
          for (final r in m.regions) {
            final top = Offset(b.x, r.bounds.top), bottom = Offset(b.x, r.bounds.bottom);
            final p1 = g == null ? top : g.toSpace(top, space), p2 = g == null ? bottom : g.toSpace(bottom, space);
            _dashed(canvas, p1, p2, p, 5 * px);
          }
        }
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

  void _label(Canvas canvas, String text, Offset at, Color color, double px) =>
      _labelPainter(text, color, px).paint(canvas, at);

  TextPainter _labelPainter(String text, Color color, double px) {
    return TextPainter(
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
      old.selectedMeasure != selectedMeasure ||
      old.selectedSignature != selectedSignature ||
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
