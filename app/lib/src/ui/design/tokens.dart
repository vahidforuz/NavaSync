// NavaSync design tokens: colours, radii, spacing and motion shared by the
// theme and the custom components. One accent per workspace mode (Read
// indigo, Edit sky blue, Annotate purple, Practice emerald); the score paper
// stays white in every theme.

import 'package:flutter/material.dart';

abstract final class NavaColors {
  // Brand and mode accents (the "solid" tones; see [ModeAccent] for the
  // tones used for text and icons in each theme).
  static const indigo = Color(0xFF6366F1);
  static const sky = Color(0xFF0EA5E9);
  static const purple = Color(0xFFA855F7);
  static const emerald = Color(0xFF10B981);
  static const amber = Color(0xFFF59E0B);
  static const red = Color(0xFFEF4444);

  // Deeper tones: at least 4.5:1 against white, for text and icons.
  static const indigoDeep = Color(0xFF4F46E5);
  static const skyDeep = Color(0xFF0369A1);
  static const purpleDeep = Color(0xFF7E22CE);
  static const emeraldDeep = Color(0xFF047857);
  static const amberDeep = Color(0xFFB45309);
  static const redDeep = Color(0xFFB91C1C);

  // Lighter tones: at least 4.5:1 against the dark surfaces.
  static const indigoLight = Color(0xFFA5B4FC);
  static const skyLight = Color(0xFF7DD3FC);
  static const purpleLight = Color(0xFFD8B4FE);
  static const emeraldLight = Color(0xFF6EE7B7);
  static const amberLight = Color(0xFFFCD34D);
  static const redLight = Color(0xFFFCA5A5);

  // Neutrals (slate).
  static const slate50 = Color(0xFFF8FAFC);
  static const slate100 = Color(0xFFF1F5F9);
  static const slate200 = Color(0xFFE2E8F0);
  static const slate300 = Color(0xFFCBD5E1);
  static const slate400 = Color(0xFF94A3B8);
  static const slate500 = Color(0xFF64748B);
  static const slate600 = Color(0xFF475569);
  static const slate700 = Color(0xFF334155);
  static const slate800 = Color(0xFF1E293B);
  static const slate900 = Color(0xFF0F172A);
  static const slate950 = Color(0xFF020617);

  /// The score paper: white in light and dark themes (imported pages and
  /// notation are never inverted).
  static const paper = Colors.white;

  /// The area around the score page: a soft tint, never a heavy grey.
  static Color canvas(Brightness b) =>
      b == Brightness.dark ? const Color(0xFF172033) : const Color(0xFFE9EEF5);

  /// Annotation ink presets (Annotate mode).
  static const inkPresets = <(String, Color)>[
    ('Black', Color(0xFF111827)),
    ('Blue', Color(0xFF2563EB)),
    ('Red', Color(0xFFDC2626)),
    ('Green', Color(0xFF16A34A)),
    ('Purple', Color(0xFF9333EA)),
    ('Yellow', Color(0xFFFACC15)),
  ];
}

/// The colours of one accent in both themes.
@immutable
class ModeAccent {
  const ModeAccent({
    required this.solid,
    required this.deep,
    required this.light,
  });

  /// Filled backgrounds (large buttons, indicators).
  final Color solid;

  /// Text and icons on light surfaces.
  final Color deep;

  /// Text and icons on dark surfaces.
  final Color light;

  static const read = ModeAccent(
    solid: NavaColors.indigo,
    deep: NavaColors.indigoDeep,
    light: NavaColors.indigoLight,
  );
  static const edit = ModeAccent(
    solid: NavaColors.sky,
    deep: NavaColors.skyDeep,
    light: NavaColors.skyLight,
  );
  static const annotate = ModeAccent(
    solid: NavaColors.purple,
    deep: NavaColors.purpleDeep,
    light: NavaColors.purpleLight,
  );
  static const practice = ModeAccent(
    solid: NavaColors.emerald,
    deep: NavaColors.emeraldDeep,
    light: NavaColors.emeraldLight,
  );
  static const warning = ModeAccent(
    solid: NavaColors.amber,
    deep: NavaColors.amberDeep,
    light: NavaColors.amberLight,
  );
  static const danger = ModeAccent(
    solid: NavaColors.red,
    deep: NavaColors.redDeep,
    light: NavaColors.redLight,
  );

  /// Readable text and icon colour on the theme's surfaces.
  Color foreground(BuildContext context) =>
      Theme.of(context).brightness == Brightness.dark ? light : deep;

  /// A soft tinted background (selected states, chips, banners).
  Color container(BuildContext context) =>
      Theme.of(context).brightness == Brightness.dark
      ? solid.withValues(alpha: 0.24)
      : solid.withValues(alpha: 0.13);
}

abstract final class NavaRadii {
  static const double sm = 10;
  static const double md = 14;
  static const double lg = 20;
  static const double xl = 28;
}

abstract final class NavaSpace {
  static const double xs = 4;
  static const double sm = 8;
  static const double md = 12;
  static const double lg = 16;
  static const double xl = 24;
  static const double xxl = 32;
}

/// Lightweight motion that honours the system's reduced-motion setting.
abstract final class NavaMotion {
  static const fast = Duration(milliseconds: 120);
  static const normal = Duration(milliseconds: 200);
  static const slow = Duration(milliseconds: 280);
  static const curve = Curves.easeOutCubic;

  static Duration of(BuildContext context, Duration d) =>
      MediaQuery.maybeDisableAnimationsOf(context) ?? false ? Duration.zero : d;
}

/// Soft elevation for floating toolbars and cards (one subtle shadow).
List<BoxShadow> navaShadow(BuildContext context, {double strength = 1}) {
  final dark = Theme.of(context).brightness == Brightness.dark;
  return [
    BoxShadow(
      color: (dark ? Colors.black : NavaColors.slate900).withValues(
        alpha: (dark ? 0.45 : 0.10) * strength,
      ),
      blurRadius: 18 * strength,
      offset: Offset(0, 6 * strength),
    ),
  ];
}
