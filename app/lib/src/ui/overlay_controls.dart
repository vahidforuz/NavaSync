import 'package:flutter/material.dart';

import '../models/recognition.dart';
import '../state/app_state.dart';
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
            'Overlays use the engine\'s deskewed coordinates on processed views and its original-page '
            'coordinates (inverse deskew transform) on the original, greyscale and binarised views.',
            style: theme.textTheme.bodySmall?.copyWith(color: theme.colorScheme.outline),
          ),
        ),
      ],
    );
  }
}
