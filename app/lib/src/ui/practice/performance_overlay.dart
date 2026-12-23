// Step 24.9: Performance Evaluation feedback drawn over the digital score.
// A separate, non-interactive layer: the notation, the recognition results,
// the annotations and the MusicXML are never changed. Colours are paired
// with icons so that the categories do not rely on colour alone.

import 'package:flutter/material.dart';

import '../../models/preview.dart' as score_model show RenderBox;
import '../../practice/performance_controller.dart';
import '../../practice/practice_models.dart';

/// Colour of each feedback category (light and dark themes).
Color feedbackColor(FeedbackKind k, Brightness b) {
  final dark = b == Brightness.dark;
  return switch (k) {
    FeedbackKind.current => dark ? const Color(0xff64b5f6) : const Color(0xff1565c0),
    FeedbackKind.correct => dark ? const Color(0xff81c784) : const Color(0xff2e7d32),
    FeedbackKind.incorrect => dark ? const Color(0xffef9a9a) : const Color(0xffc62828),
    FeedbackKind.timing => dark ? const Color(0xffffb74d) : const Color(0xffe65100),
    FeedbackKind.intonation => dark ? const Color(0xffce93d8) : const Color(0xff7b1fa2),
    FeedbackKind.missed => dark ? const Color(0xffbdbdbd) : const Color(0xff757575),
    FeedbackKind.uncertain => dark ? const Color(0xff90a4ae) : const Color(0xff546e7a),
    FeedbackKind.notEvaluated => dark ? const Color(0xff9e9e9e) : const Color(0xff9e9e9e),
    FeedbackKind.pending => dark ? const Color(0xff9e9e9e) : const Color(0xff9e9e9e),
  };
}

IconData feedbackIcon(FeedbackKind k) => switch (k) {
  FeedbackKind.current => Icons.play_arrow_rounded,
  FeedbackKind.correct => Icons.check_rounded,
  FeedbackKind.incorrect => Icons.close_rounded,
  FeedbackKind.timing => Icons.schedule_rounded,
  FeedbackKind.intonation => Icons.tune_rounded,
  FeedbackKind.missed => Icons.close_rounded,
  FeedbackKind.uncertain => Icons.question_mark_rounded,
  FeedbackKind.notEvaluated => Icons.block_rounded,
  // Not an hourglass: that is the Duration criterion.
  FeedbackKind.pending => Icons.more_horiz_rounded,
};

IconData criterionIcon(EvaluationCriterion c) => switch (c) {
  EvaluationCriterion.pitch => Icons.music_note_rounded,
  EvaluationCriterion.timing => Icons.timer_outlined,
  EvaluationCriterion.duration => Icons.hourglass_bottom_rounded,
};

/// Uncertain and not-evaluated notes are outlined with dashes.
bool feedbackDashed(FeedbackKind k) => k == FeedbackKind.uncertain || k == FeedbackKind.notEvaluated;

/// Draws performance feedback as its own layer: outlines around the
/// rendered notes and a badge (icon in a filled circle) above each one, so
/// it cannot be confused with the notation or with recognition marks.
class PerformanceOverlayPainter extends CustomPainter {
  PerformanceOverlayPainter(this.controller, this.page, this.boxes, this.brightness) : super(repaint: controller);

  final PerformanceController controller;
  final int page;
  final Map<String, score_model.RenderBox> boxes;
  final Brightness brightness;

  @override
  void paint(Canvas canvas, Size size) {
    final c = controller;
    if (!c.feedbackVisible || c.timeline.notes.isEmpty) return;
    // Mapping check for the diagnostics (stable note keys "page|id", the
    // same keys as the rendered note boxes on every system and page).
    c.reportOverlayMapping(page, boxes.containsKey);
    for (var i = 0; i < c.timeline.notes.length; i++) {
      final n = c.timeline.notes[i];
      final box = boxes[n.key];
      if (box == null) continue; // on another page (or reported as unmapped)
      // Ahead of the cursor: nothing. Passed but not final: "being evaluated".
      final kind = c.overlayKind(i);
      if (kind == null) continue;
      final r = c.results[i];
      final provisional = kind == FeedbackKind.pending || (r != null && !r.isFinal && kind != FeedbackKind.current);
      _note(canvas, Rect.fromLTWH(box.x, box.y, box.width, box.height), kind, provisional, c.selectedNote == i,
          r == null ? const [] : r.problems.where((p) => p != kind).toList());
    }
  }

  void _note(Canvas canvas, Rect box, FeedbackKind kind, bool provisional, bool selected, List<FeedbackKind> more) {
    final color = feedbackColor(kind, brightness);
    final rect = box.inflate(kind == FeedbackKind.current ? 4 : 2.5);
    final rr = RRect.fromRectAndRadius(rect, const Radius.circular(3));
    final dashed = feedbackDashed(kind);
    if (!dashed) {
      canvas.drawRRect(rr, Paint()..color = color.withValues(alpha: kind == FeedbackKind.current ? .22 : .16));
    }
    final stroke = Paint()
      ..color = color.withValues(alpha: provisional ? .5 : 1)
      ..style = PaintingStyle.stroke
      ..strokeWidth = kind == FeedbackKind.current ? 2.5 : 1.6;
    if (dashed) {
      _dashed(canvas, rect, stroke);
    } else {
      canvas.drawRRect(rr, stroke);
    }
    if (selected) {
      canvas.drawRRect(
        rr.inflate(3),
        Paint()
          ..color = color
          ..style = PaintingStyle.stroke
          ..strokeWidth = 1,
      );
    }
    if (kind == FeedbackKind.current) return; // the blue box is the cue
    // Badge: the category icon in a filled circle above the note.
    final radius = (box.height * .45).clamp(5.0, 8.0);
    final centre = Offset(rect.center.dx, rect.top - radius - 1.5);
    canvas.drawCircle(centre, radius, Paint()..color = color.withValues(alpha: provisional ? .55 : 1));
    final icon = feedbackIcon(kind);
    final tp = TextPainter(
      text: TextSpan(
        text: String.fromCharCode(icon.codePoint),
        style: TextStyle(
          fontFamily: icon.fontFamily,
          package: icon.fontPackage,
          fontSize: radius * 1.6,
          color: brightness == Brightness.dark ? const Color(0xff101010) : Colors.white,
        ),
      ),
      textDirection: TextDirection.ltr,
    )..layout();
    tp.paint(canvas, centre - Offset(tp.width / 2, tp.height / 2));
    tp.dispose();
    // Further problems of the same note: small dots after the badge.
    for (var k = 0; k < more.length; k++) {
      canvas.drawCircle(
        Offset(centre.dx + radius + 4 + 6.0 * k, centre.dy),
        2.4,
        Paint()..color = feedbackColor(more[k], brightness),
      );
    }
  }

  void _dashed(Canvas canvas, Rect r, Paint paint) {
    const dash = 3.0, gap = 2.5;
    void line(Offset a, Offset b) {
      final length = (b - a).distance;
      final dir = (b - a) / length;
      for (var t = 0.0; t < length; t += dash + gap) {
        canvas.drawLine(a + dir * t, a + dir * (t + dash).clamp(0, length), paint);
      }
    }

    line(r.topLeft, r.topRight);
    line(r.topRight, r.bottomRight);
    line(r.bottomRight, r.bottomLeft);
    line(r.bottomLeft, r.topLeft);
  }

  @override
  bool shouldRepaint(covariant PerformanceOverlayPainter old) =>
      old.controller != controller || old.page != page || old.boxes != boxes || old.brightness != brightness;
}
