import 'package:flutter/material.dart';

import '../models/recognition.dart';
import '../state/app_state.dart';
import '../state/correction.dart';
import 'app_scope.dart';
import 'theme.dart';

/// Visibility and opacity of the GUI overlays, with the colour legend.
class OverlayControls extends StatelessWidget {
  const OverlayControls({super.key});

  static Color? layerColor(OverlayLayer l) => switch (l) {
        OverlayLayer.staffLines => staffLineColor,
        OverlayLayer.noteheads => symbolColor(SymbolKind.notehead),
        OverlayLayer.stems => symbolColor(SymbolKind.stem),
        OverlayLayer.beams => symbolColor(SymbolKind.beam),
        OverlayLayer.flags => symbolColor(SymbolKind.flag),
        OverlayLayer.clefs => symbolColor(SymbolKind.clef),
        OverlayLayer.rests => symbolColor(SymbolKind.rest),
        OverlayLayer.accidentals => symbolColor(SymbolKind.accidental),
        OverlayLayer.barlines => symbolColor(SymbolKind.barline),
        OverlayLayer.repeatDots => symbolColor(SymbolKind.repeatDot),
        OverlayLayer.measures || OverlayLayer.measureNumbers => measureColor,
        OverlayLayer.uncertainBoundaries => inferredBoundaryColor,
        OverlayLayer.relationships => const Color(0xFF6D4C41),
        _ => null,
      };

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final theme = Theme.of(context);
    return ListView(
      padding: const EdgeInsets.symmetric(vertical: 8),
      children: [
        for (final l in OverlayLayer.values)
          CheckboxListTile(
            key: ValueKey('overlay-toggle-${l.name}'),
            dense: true,
            value: s.overlays[l] ?? false,
            onChanged: (v) => s.setOverlay(l, v ?? false),
            title: Text(l.label),
            secondary: layerColor(l) == null
                ? const SizedBox(width: 14)
                : Container(width: 14, height: 14, decoration: BoxDecoration(color: layerColor(l), borderRadius: BorderRadius.circular(3))),
          ),
        const Divider(),
        Padding(
          padding: const EdgeInsets.fromLTRB(16, 4, 16, 4),
          child: Text('Colour symbols', style: theme.textTheme.labelMedium),
        ),
        Padding(
          padding: const EdgeInsets.symmetric(horizontal: 12),
          child: SegmentedButton<OverlayColorMode>(
            key: const ValueKey('color-mode'),
            showSelectedIcon: false,
            segments: const [
              ButtonSegment(value: OverlayColorMode.symbolType, label: Text('By type')),
              ButtonSegment(value: OverlayColorMode.correctionStatus, label: Text('By correction status')),
            ],
            selected: {s.colorMode},
            onSelectionChanged: (v) => s.setColorMode(v.first),
          ),
        ),
        const CorrectionLegend(),
        const Divider(),
        Padding(
          padding: const EdgeInsets.fromLTRB(16, 8, 16, 0),
          child: Text('Overlay opacity ${(s.overlayOpacity * 100).round()}%', style: theme.textTheme.labelMedium),
        ),
        Slider(
          key: const ValueKey('overlay-opacity'),
          value: s.overlayOpacity,
          min: 0.05,
          max: 1,
          onChanged: s.setOverlayOpacity,
        ),
        Padding(
          padding: const EdgeInsets.fromLTRB(16, 8, 16, 8),
          child: Text(
            'Dashed boxes: ambiguous or unresolved symbols. Dashed links: ambiguous relationships. '
            'Accidentals: magenta when local, indigo when a potential key signature, orange without a notehead; '
            'an arrow points to the notehead an accidental alters. '
            'Barlines: blue with their thin and heavy lines filled, a bar on the left when they span several staves, '
            'a double frame when added manually; repeat dots cyan. Measures: one frame per staff, red when a '
            'boundary is uncertain, dashed when empty or a possible pickup; dashed orange lines are inferred '
            'boundaries (system ends without a barline), never detections. Click inside a measure to select it. '
            'Overlays use the engine\'s deskewed coordinates on processed views and its original-page '
            'coordinates (inverse deskew transform) on the original, greyscale and binarised views.',
            style: theme.textTheme.bodySmall?.copyWith(color: theme.colorScheme.outline),
          ),
        ),
      ],
    );
  }
}

/// Legend and visibility switches of the correction states. The colours are
/// used when symbols are coloured by correction status; the switches filter
/// symbols in either colour mode.
class CorrectionLegend extends StatelessWidget {
  const CorrectionLegend({super.key});

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final theme = Theme.of(context);
    return Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        for (final c in CorrectionStatus.values)
          CheckboxListTile(
            key: ValueKey('status-toggle-${c.name}'),
            dense: true,
            value: s.statusLayers[c] ?? true,
            onChanged: (v) => s.setStatusLayer(c, v ?? true),
            title: Text(c.label),
            secondary: _Swatch(color: c.color, dashed: c == CorrectionStatus.lowConfidence, check: c == CorrectionStatus.verified),
          ),
        Padding(
          padding: const EdgeInsets.fromLTRB(16, 0, 16, 4),
          child: Text(
            'Low confidence: below ${s.lowConfidenceThreshold.toStringAsFixed(2)} (Inspector). '
            'Selected symbols get a highlighted outline; dashed links are ambiguous relationships.',
            style: theme.textTheme.bodySmall?.copyWith(color: theme.colorScheme.outline),
          ),
        ),
      ],
    );
  }
}

class _Swatch extends StatelessWidget {
  const _Swatch({required this.color, this.dashed = false, this.check = false});
  final Color color;
  final bool dashed;
  final bool check;

  @override
  Widget build(BuildContext context) => Container(
        width: 16,
        height: 14,
        decoration: BoxDecoration(
          color: color.withValues(alpha: 0.15),
          border: Border.all(color: color, width: dashed ? 1 : 2),
          borderRadius: BorderRadius.circular(2),
        ),
        child: check ? Icon(Icons.check, size: 11, color: color) : (dashed ? Icon(Icons.more_horiz, size: 11, color: color) : null),
      );
}
