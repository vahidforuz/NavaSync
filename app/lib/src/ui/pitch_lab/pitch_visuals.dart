// Step 23.5: visual components of the Pitch Detection Lab: the tuner gauge
// (-50..+50 cents), the input level meter, the waveform and the pitch
// history. They only draw engine readings; with no reliable reading the
// gauge shows no needle and gray colours.

import 'dart:math' as math;
import 'dart:typed_data';

import 'package:flutter/material.dart';

import '../../pitch/pitch_models.dart';
import '../design/tokens.dart';

/// Colour of a tuner zone (green, orange, red, gray).
Color tunerColor(BuildContext context, TunerZone zone) {
  final dark = Theme.of(context).brightness == Brightness.dark;
  return switch (zone) {
    TunerZone.inTune => dark ? NavaColors.emeraldLight : NavaColors.emeraldDeep,
    TunerZone.slightlyOff => dark ? NavaColors.amberLight : const Color(0xFFD97706),
    TunerZone.outOfTune => dark ? NavaColors.redLight : NavaColors.redDeep,
    TunerZone.inactive => dark ? NavaColors.slate500 : NavaColors.slate400,
  };
}

IconData tunerIcon(TunerMessage m) => switch (m) {
  TunerMessage.inTune => Icons.check_circle_rounded,
  TunerMessage.tooSharp => Icons.arrow_upward_rounded,
  TunerMessage.tooFlat => Icons.arrow_downward_rounded,
  TunerMessage.lowConfidence => Icons.help_outline_rounded,
  TunerMessage.noSignal => Icons.mic_off_outlined,
  TunerMessage.listening => Icons.hearing_rounded,
  TunerMessage.idle => Icons.mic_none_rounded,
};

/// Semicircular tuner from -50 to +50 cents.
class TunerGauge extends StatelessWidget {
  const TunerGauge({
    super.key,
    required this.readout,
    required this.tolerance,
    required this.warning,
    this.compact = false,
  });
  final TunerReadout readout;
  final double tolerance, warning;
  final bool compact;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final color = tunerColor(context, readout.zone);
    final cents = readout.cents;
    final label = cents == null
        ? readout.message.text
        : '${readout.message.text}, ${cents >= 0 ? '+' : ''}${cents.toStringAsFixed(1)} cents';
    return Semantics(
      label: 'Tuner: $label',
      liveRegion: true,
      child: Column(
        mainAxisSize: MainAxisSize.min,
        children: [
          AspectRatio(
            aspectRatio: compact ? 2.6 : 2.0,
            child: CustomPaint(
              painter: _GaugePainter(
                cents: cents,
                zone: readout.zone,
                tolerance: tolerance,
                warning: warning,
                needle: color,
                scheme: theme.colorScheme,
                green: tunerColor(context, TunerZone.inTune),
                orange: tunerColor(context, TunerZone.slightlyOff),
                red: tunerColor(context, TunerZone.outOfTune),
                textStyle: theme.textTheme.labelSmall!.copyWith(color: theme.colorScheme.onSurfaceVariant),
              ),
            ),
          ),
          const SizedBox(height: NavaSpace.xs),
          Row(
            mainAxisAlignment: MainAxisAlignment.center,
            children: [
              Icon(tunerIcon(readout.message), color: color, size: compact ? 20 : 24),
              const SizedBox(width: NavaSpace.sm),
              Flexible(
                child: Text(
                  readout.message.text,
                  key: const ValueKey('pitch-tuner-message'),
                  overflow: TextOverflow.ellipsis,
                  style: (compact ? theme.textTheme.titleMedium : theme.textTheme.titleLarge)?.copyWith(
                    color: color,
                    fontWeight: FontWeight.w700,
                  ),
                ),
              ),
            ],
          ),
        ],
      ),
    );
  }
}

class _GaugePainter extends CustomPainter {
  _GaugePainter({
    required this.cents,
    required this.zone,
    required this.tolerance,
    required this.warning,
    required this.needle,
    required this.scheme,
    required this.green,
    required this.orange,
    required this.red,
    required this.textStyle,
  });
  final double? cents;
  final TunerZone zone;
  final double tolerance, warning;
  final Color needle, green, orange, red;
  final ColorScheme scheme;
  final TextStyle textStyle;

  // -50 cents → 180° + 20°, +50 → 360° − 20° (a 140° arc).
  static const _sweep = 140 * math.pi / 180;
  double _angle(double c) => -math.pi / 2 + (c.clamp(-50.0, 50.0) / 50) * _sweep / 2;

  @override
  void paint(Canvas canvas, Size size) {
    final r = math.min(size.width / 2, size.height * 0.95) - 8;
    final centre = Offset(size.width / 2, size.height - 6);
    final rect = Rect.fromCircle(center: centre, radius: r);
    final active = zone != TunerZone.inactive;
    final band = r * 0.10;
    void arc(double from, double to, Color c) {
      canvas.drawArc(
        rect.deflate(band / 2),
        _angle(from),
        _angle(to) - _angle(from),
        false,
        Paint()
          ..style = PaintingStyle.stroke
          ..strokeWidth = band
          ..color = active ? c.withValues(alpha: 0.85) : c.withValues(alpha: 0.25),
      );
    }

    arc(-50, -warning, red);
    arc(-warning, -tolerance, orange);
    arc(-tolerance, tolerance, green);
    arc(tolerance, warning, orange);
    arc(warning, 50, red);

    // Ticks every 10 cents, labels at -50, -25, 0, 25, 50.
    final tick = Paint()
      ..color = scheme.outline
      ..strokeWidth = 1.5;
    for (var c = -50; c <= 50; c += 5) {
      final a = _angle(c.toDouble());
      final long = c % 10 == 0;
      final outer = r - band - 3;
      final inner = outer - (long ? 10 : 5);
      canvas.drawLine(
        centre + Offset(math.cos(a), math.sin(a)) * inner,
        centre + Offset(math.cos(a), math.sin(a)) * outer,
        tick,
      );
      if (c % 25 == 0) {
        final tp = TextPainter(
          text: TextSpan(text: c > 0 ? '+$c' : '$c', style: textStyle),
          textDirection: TextDirection.ltr,
        )..layout();
        final p = centre + Offset(math.cos(a), math.sin(a)) * (inner - 14);
        tp.paint(canvas, p - Offset(tp.width / 2, tp.height / 2));
      }
    }

    // Needle only for a reliable note.
    final c = cents;
    if (c != null) {
      final a = _angle(c);
      final tip = centre + Offset(math.cos(a), math.sin(a)) * (r - band * 0.4);
      canvas.drawLine(
        centre,
        tip,
        Paint()
          ..color = needle
          ..strokeWidth = 4
          ..strokeCap = StrokeCap.round,
      );
    }
    canvas.drawCircle(centre, 7, Paint()..color = c == null ? scheme.outlineVariant : needle);
  }

  @override
  bool shouldRepaint(_GaugePainter old) =>
      old.cents != cents ||
      old.zone != zone ||
      old.tolerance != tolerance ||
      old.warning != warning ||
      old.needle != needle ||
      old.scheme != scheme;
}

/// Horizontal input level meter in dBFS (-90..0) with the noise floor and
/// the silence threshold marked.
class LevelMeter extends StatelessWidget {
  const LevelMeter({
    super.key,
    required this.levelDb,
    required this.noiseFloorDb,
    required this.silenceDb,
    this.clipped = false,
  });
  final double? levelDb, noiseFloorDb;
  final double silenceDb;
  final bool clipped;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final l = levelDb;
    final text = l == null ? '—' : '${l.toStringAsFixed(0)} dBFS';
    return Semantics(
      label: 'Input level $text${clipped ? ', clipping' : ''}',
      child: Row(
        children: [
          Expanded(
            child: SizedBox(
              height: 14,
              child: CustomPaint(
                painter: _LevelPainter(
                  level: l,
                  floor: noiseFloorDb,
                  silence: silenceDb,
                  scheme: theme.colorScheme,
                  ok: tunerColor(context, TunerZone.inTune),
                  hot: tunerColor(context, TunerZone.slightlyOff),
                  clip: tunerColor(context, TunerZone.outOfTune),
                ),
              ),
            ),
          ),
          const SizedBox(width: NavaSpace.sm),
          SizedBox(
            width: 86,
            child: Text(
              clipped ? 'Clipping' : text,
              textAlign: TextAlign.end,
              style: theme.textTheme.labelMedium?.copyWith(
                color: clipped ? tunerColor(context, TunerZone.outOfTune) : null,
                fontFeatures: const [FontFeature.tabularFigures()],
              ),
            ),
          ),
        ],
      ),
    );
  }
}

class _LevelPainter extends CustomPainter {
  _LevelPainter({
    required this.level,
    required this.floor,
    required this.silence,
    required this.scheme,
    required this.ok,
    required this.hot,
    required this.clip,
  });
  final double? level, floor;
  final double silence;
  final ColorScheme scheme;
  final Color ok, hot, clip;

  double _x(double db, double w) => ((db + 90) / 90).clamp(0.0, 1.0) * w;

  @override
  void paint(Canvas canvas, Size size) {
    final rr = RRect.fromRectAndRadius(Offset.zero & size, const Radius.circular(4));
    canvas.drawRRect(rr, Paint()..color = scheme.surfaceContainerHighest);
    final l = level;
    if (l != null) {
      final x = _x(l, size.width);
      final c = l > -3 ? clip : (l > -12 ? hot : ok);
      canvas.save();
      canvas.clipRRect(rr);
      canvas.drawRect(Rect.fromLTWH(0, 0, x, size.height), Paint()..color = c);
      canvas.restore();
    }
    final mark = Paint()
      ..color = scheme.onSurfaceVariant
      ..strokeWidth = 2;
    final sx = _x(silence, size.width);
    canvas.drawLine(Offset(sx, 0), Offset(sx, size.height), mark);
    final f = floor;
    if (f != null && f > -90) {
      final fx = _x(f, size.width);
      canvas.drawLine(
        Offset(fx, size.height * 0.25),
        Offset(fx, size.height * 0.75),
        mark..color = scheme.primary,
      );
    }
  }

  @override
  bool shouldRepaint(_LevelPainter old) => old.level != level || old.floor != floor || old.scheme != scheme;
}

/// The newest analysed samples (min/max per pixel column).
class WaveformView extends StatelessWidget {
  const WaveformView({super.key, required this.samples, this.height = 96});
  final Float32List samples;
  final double height;

  @override
  Widget build(BuildContext context) {
    final scheme = Theme.of(context).colorScheme;
    return Semantics(
      label: 'Audio waveform',
      child: SizedBox(
        height: height,
        child: ClipRRect(
          borderRadius: BorderRadius.circular(NavaRadii.sm),
          child: ColoredBox(
            color: scheme.surfaceContainerHighest.withValues(alpha: 0.5),
            child: CustomPaint(
              size: Size.infinite,
              painter: _WavePainter(samples, scheme.primary, scheme.outlineVariant),
            ),
          ),
        ),
      ),
    );
  }
}

class _WavePainter extends CustomPainter {
  _WavePainter(this.samples, this.color, this.axis);
  final Float32List samples;
  final Color color, axis;

  @override
  void paint(Canvas canvas, Size size) {
    final mid = size.height / 2;
    canvas.drawLine(Offset(0, mid), Offset(size.width, mid), Paint()..color = axis);
    if (samples.isEmpty || size.width < 2) return;
    // Auto-scale to the peak (at least -40 dBFS full height) so quiet
    // signals stay visible; the level meter shows the absolute level.
    var peak = 0.01;
    for (final v in samples) {
      final a = v.abs();
      if (a > peak) peak = a;
    }
    final columns = size.width.floor();
    final per = samples.length / columns;
    final p = Paint()
      ..color = color
      ..strokeWidth = 1;
    for (var x = 0; x < columns; x++) {
      final from = (x * per).floor();
      final to = math.min(samples.length, ((x + 1) * per).ceil());
      var lo = 0.0, hi = 0.0;
      for (var i = from; i < to; i++) {
        final v = samples[i];
        if (v < lo) lo = v;
        if (v > hi) hi = v;
      }
      canvas.drawLine(
        Offset(x + 0.5, mid - hi / peak * mid * 0.92),
        Offset(x + 0.5, mid - lo / peak * mid * 0.92 + 0.5),
        p,
      );
    }
  }

  @override
  bool shouldRepaint(_WavePainter old) => !identical(old.samples, samples) || old.color != color;
}

/// Pitch over the last [seconds]: voiced frames as dots on a note axis
/// (stable filled, unstable hollow), note events as bars.
class PitchHistoryChart extends StatelessWidget {
  const PitchHistoryChart({
    super.key,
    required this.readings,
    required this.events,
    this.current,
    this.seconds = 8,
    this.height = 180,
  });
  final List<PitchReading> readings;
  final List<NoteEventRecord> events;
  final NoteEventRecord? current;
  final double seconds, height;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    return Semantics(
      label: 'Pitch history of the last ${seconds.toStringAsFixed(0)} seconds',
      child: SizedBox(
        height: height,
        child: ClipRRect(
          borderRadius: BorderRadius.circular(NavaRadii.sm),
          child: ColoredBox(
            color: theme.colorScheme.surfaceContainerHighest.withValues(alpha: 0.5),
            child: CustomPaint(
              size: Size.infinite,
              painter: _HistoryPainter(
                readings: readings,
                events: [...events, ?current],
                seconds: seconds,
                scheme: theme.colorScheme,
                stable: tunerColor(context, TunerZone.inTune),
                label: theme.textTheme.labelSmall!.copyWith(color: theme.colorScheme.onSurfaceVariant),
                count: readings.length,
              ),
            ),
          ),
        ),
      ),
    );
  }
}

class _HistoryPainter extends CustomPainter {
  _HistoryPainter({
    required this.readings,
    required this.events,
    required this.seconds,
    required this.scheme,
    required this.stable,
    required this.label,
    required this.count,
  });
  final List<PitchReading> readings;
  final List<NoteEventRecord> events;
  final double seconds;
  final ColorScheme scheme;
  final Color stable;
  final TextStyle label;
  final int count;

  static const _names = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];

  @override
  void paint(Canvas canvas, Size size) {
    const left = 34.0;
    final plotW = size.width - left - 4;
    if (plotW <= 10 || readings.isEmpty) {
      final tp = TextPainter(
        text: TextSpan(text: 'No readings yet', style: label),
        textDirection: TextDirection.ltr,
      )..layout(maxWidth: size.width);
      tp.paint(canvas, Offset((size.width - tp.width) / 2, (size.height - tp.height) / 2));
      return;
    }
    final end = readings.last.timestampMs;
    final start = end - seconds * 1000;
    // Vertical range: the voiced notes in view, at least one octave.
    var lo = 1e9, hi = -1e9;
    for (final r in readings) {
      if (r.timestampMs < start || !r.voiced) continue;
      final m = 69 + 12 * math.log(r.frequencyHz / 440) / math.ln2;
      lo = math.min(lo, m);
      hi = math.max(hi, m);
    }
    if (lo > hi) {
      lo = 57;
      hi = 72;
    }
    final mid = (lo + hi) / 2;
    final span = math.max(12.0, hi - lo + 4);
    final top = mid + span / 2, bottom = mid - span / 2;
    double y(double midi) => 6 + (top - midi) / (top - bottom) * (size.height - 12);
    double x(double ms) => left + (ms - start) / (seconds * 1000) * plotW;

    // Note grid: every semitone line faint, C and labelled notes stronger.
    final grid = Paint()..strokeWidth = 1;
    final step = span > 30 ? 12 : (span > 18 ? 2 : 1);
    for (var m = bottom.ceil(); m <= top.floor(); m++) {
      final isC = m % 12 == 0;
      grid.color = scheme.outlineVariant.withValues(alpha: isC ? 0.9 : 0.35);
      canvas.drawLine(Offset(left, y(m.toDouble())), Offset(size.width, y(m.toDouble())), grid);
      if (m % step == 0 || isC) {
        final tp = TextPainter(
          text: TextSpan(text: '${_names[m % 12]}${m ~/ 12 - 1}', style: label),
          textDirection: TextDirection.ltr,
        )..layout();
        if (y(m.toDouble()) - tp.height / 2 > 0 && y(m.toDouble()) + tp.height / 2 < size.height) {
          tp.paint(canvas, Offset(2, y(m.toDouble()) - tp.height / 2));
        }
      }
    }
    // Note events.
    final bar = Paint()..color = scheme.primary.withValues(alpha: 0.22);
    for (final e in events) {
      if (e.offsetMs < start) continue;
      final r = Rect.fromLTRB(
        math.max(left, x(e.onsetMs)),
        y(e.midi + 0.4),
        math.min(size.width, x(e.offsetMs)),
        y(e.midi - 0.4),
      );
      if (r.width > 0) canvas.drawRRect(RRect.fromRectAndRadius(r, const Radius.circular(3)), bar);
    }
    // Frames.
    final dotStable = Paint()..color = stable;
    final dotUnstable = Paint()
      ..color = scheme.onSurfaceVariant
      ..style = PaintingStyle.stroke
      ..strokeWidth = 1;
    for (final r in readings) {
      if (r.timestampMs < start || !r.voiced) continue;
      final m = 69 + 12 * math.log(r.frequencyHz / 440) / math.ln2;
      final p = Offset(x(r.timestampMs), y(m));
      if (r.status == FrameStatus.stable) {
        canvas.drawCircle(p, 2.2, dotStable);
      } else {
        canvas.drawCircle(p, 2.2, dotUnstable);
      }
    }
  }

  @override
  bool shouldRepaint(_HistoryPainter old) =>
      old.count != count || !identical(old.readings.lastOrNull, readings.lastOrNull) || old.scheme != scheme;
}
