import 'package:flutter/material.dart';

import '../models/pipeline.dart';
import '../models/recognition.dart';

import 'design/tokens.dart';

/// The NavaSync colour scheme: indigo navigation, sky-blue editing, purple
/// annotation, emerald practice; soft slate surfaces and white cards.
ColorScheme navaColorScheme(Brightness brightness) {
  final dark = brightness == Brightness.dark;
  final base = ColorScheme.fromSeed(
    seedColor: NavaColors.indigo,
    brightness: brightness,
  );
  return dark
      ? base.copyWith(
          primary: NavaColors.indigoLight,
          onPrimary: const Color(0xFF1E1B4B),
          primaryContainer: const Color(0xFF3730A3),
          onPrimaryContainer: const Color(0xFFE0E7FF),
          secondary: NavaColors.skyLight,
          onSecondary: const Color(0xFF082F49),
          secondaryContainer: const Color(0xFF075985),
          onSecondaryContainer: const Color(0xFFE0F2FE),
          tertiary: NavaColors.purpleLight,
          onTertiary: const Color(0xFF3B0764),
          tertiaryContainer: const Color(0xFF6B21A8),
          onTertiaryContainer: const Color(0xFFF3E8FF),
          error: NavaColors.redLight,
          onError: const Color(0xFF450A0A),
          errorContainer: const Color(0xFF7F1D1D),
          onErrorContainer: const Color(0xFFFEE2E2),
          surface: NavaColors.slate900,
          onSurface: NavaColors.slate100,
          onSurfaceVariant: NavaColors.slate300,
          outline: NavaColors.slate500,
          outlineVariant: NavaColors.slate700,
          surfaceContainerLowest: const Color(0xFF0B1120),
          surfaceContainerLow: const Color(0xFF131C31),
          surfaceContainer: NavaColors.slate800,
          surfaceContainerHigh: const Color(0xFF263449),
          surfaceContainerHighest: NavaColors.slate700,
          inverseSurface: NavaColors.slate100,
          onInverseSurface: NavaColors.slate900,
          surfaceTint: Colors.transparent,
        )
      : base.copyWith(
          primary: NavaColors.indigoDeep,
          onPrimary: Colors.white,
          primaryContainer: const Color(0xFFE0E7FF),
          onPrimaryContainer: const Color(0xFF312E81),
          secondary: NavaColors.skyDeep,
          onSecondary: Colors.white,
          secondaryContainer: const Color(0xFFE0F2FE),
          onSecondaryContainer: const Color(0xFF0C4A6E),
          tertiary: NavaColors.purpleDeep,
          onTertiary: Colors.white,
          tertiaryContainer: const Color(0xFFF3E8FF),
          onTertiaryContainer: const Color(0xFF581C87),
          error: const Color(0xFFDC2626),
          onError: Colors.white,
          errorContainer: const Color(0xFFFEE2E2),
          onErrorContainer: const Color(0xFF7F1D1D),
          surface: NavaColors.slate50,
          onSurface: NavaColors.slate900,
          onSurfaceVariant: NavaColors.slate600,
          outline: NavaColors.slate400,
          outlineVariant: NavaColors.slate200,
          surfaceContainerLowest: Colors.white,
          surfaceContainerLow: Colors.white,
          surfaceContainer: NavaColors.slate100,
          surfaceContainerHigh: const Color(0xFFEAEFF5),
          surfaceContainerHighest: NavaColors.slate200,
          inverseSurface: NavaColors.slate800,
          onInverseSurface: NavaColors.slate50,
          surfaceTint: Colors.transparent,
        );
}

ThemeData buildTheme(Brightness brightness) {
  final scheme = navaColorScheme(brightness);
  final base = ThemeData(
    colorScheme: scheme,
    useMaterial3: true,
    brightness: brightness,
  );
  final text = base.textTheme.copyWith(
    displaySmall: base.textTheme.displaySmall?.copyWith(
      fontWeight: FontWeight.w800,
      letterSpacing: -0.5,
    ),
    headlineMedium: base.textTheme.headlineMedium?.copyWith(
      fontWeight: FontWeight.w800,
      letterSpacing: -0.4,
    ),
    headlineSmall: base.textTheme.headlineSmall?.copyWith(
      fontWeight: FontWeight.w700,
      letterSpacing: -0.2,
    ),
    titleLarge: base.textTheme.titleLarge?.copyWith(fontWeight: FontWeight.w700),
    titleMedium: base.textTheme.titleMedium?.copyWith(
      fontWeight: FontWeight.w600,
    ),
    titleSmall: base.textTheme.titleSmall?.copyWith(fontWeight: FontWeight.w600),
    labelLarge: base.textTheme.labelLarge?.copyWith(fontWeight: FontWeight.w600),
  );
  final rounded = RoundedRectangleBorder(
    borderRadius: BorderRadius.circular(NavaRadii.md),
  );
  return base.copyWith(
    textTheme: text,
    visualDensity: VisualDensity.compact,
    scaffoldBackgroundColor: scheme.surface,
    canvasColor: scheme.surface,
    dividerTheme: DividerThemeData(color: scheme.outlineVariant, space: 1, thickness: 1),
    tooltipTheme: TooltipThemeData(
      waitDuration: const Duration(milliseconds: 500),
      decoration: BoxDecoration(
        color: scheme.inverseSurface,
        borderRadius: BorderRadius.circular(8),
      ),
      textStyle: TextStyle(color: scheme.onInverseSurface, fontSize: 12),
    ),
    // Design system: soft slate surfaces, white rounded cards, one subtle
    // shadow for floating elements, colour reserved for meaning (modes,
    // selection, status).
    appBarTheme: AppBarTheme(
      backgroundColor: scheme.surface,
      foregroundColor: scheme.onSurface,
      elevation: 0,
      scrolledUnderElevation: 0,
      surfaceTintColor: Colors.transparent,
      centerTitle: false,
      titleTextStyle: text.titleMedium?.copyWith(color: scheme.onSurface),
    ),
    cardTheme: CardThemeData(
      color: scheme.surfaceContainerLowest,
      surfaceTintColor: Colors.transparent,
      elevation: 0,
      shape: RoundedRectangleBorder(
        borderRadius: BorderRadius.circular(NavaRadii.lg),
        side: BorderSide(color: scheme.outlineVariant.withValues(alpha: 0.6)),
      ),
    ),
    bottomSheetTheme: BottomSheetThemeData(
      backgroundColor: scheme.surfaceContainerLow,
      surfaceTintColor: Colors.transparent,
      showDragHandle: true,
      dragHandleColor: scheme.outline,
      modalBackgroundColor: scheme.surfaceContainerLow,
      shape: const RoundedRectangleBorder(
        borderRadius: BorderRadius.vertical(top: Radius.circular(NavaRadii.xl)),
      ),
    ),
    dialogTheme: DialogThemeData(
      backgroundColor: scheme.surfaceContainerLow,
      surfaceTintColor: Colors.transparent,
      shape: RoundedRectangleBorder(
        borderRadius: BorderRadius.circular(NavaRadii.xl),
      ),
    ),
    drawerTheme: DrawerThemeData(
      backgroundColor: scheme.surfaceContainerLow,
      surfaceTintColor: Colors.transparent,
      shape: const RoundedRectangleBorder(
        borderRadius: BorderRadius.horizontal(right: Radius.circular(NavaRadii.lg)),
      ),
      endShape: const RoundedRectangleBorder(
        borderRadius: BorderRadius.horizontal(left: Radius.circular(NavaRadii.lg)),
      ),
    ),
    navigationBarTheme: NavigationBarThemeData(
      backgroundColor: scheme.surfaceContainerLow,
      surfaceTintColor: Colors.transparent,
      indicatorColor: scheme.primaryContainer,
      elevation: 0,
      height: 72,
      labelTextStyle: WidgetStateProperty.resolveWith(
        (states) => text.labelMedium?.copyWith(
          fontWeight: states.contains(WidgetState.selected)
              ? FontWeight.w700
              : FontWeight.w500,
          color: states.contains(WidgetState.selected)
              ? scheme.onSurface
              : scheme.onSurfaceVariant,
        ),
      ),
    ),
    navigationRailTheme: NavigationRailThemeData(
      backgroundColor: scheme.surfaceContainerLow,
      indicatorColor: scheme.primaryContainer,
      selectedLabelTextStyle: text.labelMedium?.copyWith(
        fontWeight: FontWeight.w700,
        color: scheme.onSurface,
      ),
      unselectedLabelTextStyle: text.labelMedium?.copyWith(
        color: scheme.onSurfaceVariant,
      ),
    ),
    snackBarTheme: SnackBarThemeData(
      behavior: SnackBarBehavior.floating,
      shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(NavaRadii.md)),
    ),
    filledButtonTheme: FilledButtonThemeData(
      style: FilledButton.styleFrom(shape: const StadiumBorder()),
    ),
    outlinedButtonTheme: OutlinedButtonThemeData(
      style: OutlinedButton.styleFrom(
        shape: const StadiumBorder(),
        side: BorderSide(color: scheme.outlineVariant),
      ),
    ),
    textButtonTheme: TextButtonThemeData(
      style: TextButton.styleFrom(shape: const StadiumBorder()),
    ),
    segmentedButtonTheme: SegmentedButtonThemeData(
      style: ButtonStyle(
        side: WidgetStatePropertyAll(BorderSide(color: scheme.outlineVariant)),
        shape: const WidgetStatePropertyAll(StadiumBorder()),
      ),
    ),
    chipTheme: ChipThemeData(
      shape: const StadiumBorder(),
      side: BorderSide(color: scheme.outlineVariant),
      backgroundColor: scheme.surfaceContainerLowest,
      selectedColor: scheme.primaryContainer,
    ),
    inputDecorationTheme: InputDecorationTheme(
      border: OutlineInputBorder(
        borderRadius: BorderRadius.circular(NavaRadii.sm),
        borderSide: BorderSide(color: scheme.outlineVariant),
      ),
      enabledBorder: OutlineInputBorder(
        borderRadius: BorderRadius.circular(NavaRadii.sm),
        borderSide: BorderSide(color: scheme.outlineVariant),
      ),
      focusedBorder: OutlineInputBorder(
        borderRadius: BorderRadius.circular(NavaRadii.sm),
        borderSide: BorderSide(color: scheme.primary, width: 2),
      ),
    ),
    listTileTheme: ListTileThemeData(shape: rounded, iconColor: scheme.onSurfaceVariant),
    popupMenuTheme: PopupMenuThemeData(
      surfaceTintColor: Colors.transparent,
      color: scheme.surfaceContainerLow,
      elevation: 6,
      shape: rounded,
    ),
    menuTheme: MenuThemeData(
      style: MenuStyle(
        backgroundColor: WidgetStatePropertyAll(scheme.surfaceContainerLow),
        surfaceTintColor: const WidgetStatePropertyAll(Colors.transparent),
        shape: WidgetStatePropertyAll(rounded),
      ),
    ),
    menuButtonTheme: const MenuButtonThemeData(
      style: ButtonStyle(
        minimumSize: WidgetStatePropertyAll(Size(180, 34)),
        padding: WidgetStatePropertyAll(EdgeInsets.symmetric(horizontal: 12)),
        textStyle: WidgetStatePropertyAll(TextStyle(fontSize: 13)),
      ),
    ),
    tabBarTheme: TabBarThemeData(
      dividerColor: scheme.outlineVariant,
      labelStyle: text.labelLarge,
      indicatorSize: TabBarIndicatorSize.label,
    ),
    progressIndicatorTheme: ProgressIndicatorThemeData(
      color: scheme.primary,
      linearTrackColor: scheme.primaryContainer,
    ),
  );
}

/// Distinct colour per symbol kind (also used by the overlay legend).
Color symbolColor(SymbolKind k) => switch (k) {
      SymbolKind.notehead => const Color(0xFFE53935), // red
      SymbolKind.stem => const Color(0xFF1E88E5), // blue
      SymbolKind.beam => const Color(0xFF8E24AA), // purple
      SymbolKind.flag => const Color(0xFFFB8C00), // orange
      SymbolKind.clef => const Color(0xFF00897B), // teal
      SymbolKind.rest => const Color(0xFF43A047), // green
      SymbolKind.accidental => const Color(0xFFD81B60), // magenta
      SymbolKind.barline => const Color(0xFF1565C0), // blue
      SymbolKind.repeatDot => const Color(0xFF00ACC1), // cyan
      SymbolKind.ledgerLine => const Color(0xFF6D4C41), // brown
      SymbolKind.augmentationDot => const Color(0xFFC8143C), // crimson
      SymbolKind.other => const Color(0xFF757575),
    };

const Color staffLineColor = Color(0xFF00ACC1);
const Color selectionColor = Color(0xFFFFD600);
const Color associatedColor = Color(0xFFFF4081);
const Color hoverColor = Color(0xFF00E5FF);

/// Accidental overlay colours by context / association (the engine's
/// 11_accidentals.png uses the same scheme).
const Color keySignatureColor = Color(0xFF3949AB); // indigo: potential key signature
const Color unassociatedAccidentalColor = Color(0xFFE65100); // dark orange: needs a notehead

/// Measure overlay colours (the engine's 12_measures.png uses the same idea:
/// resolved measures blue-grey, uncertain ones red, inferred boundaries
/// orange and dashed).
const Color measureColor = Color(0xFF546E7A);

// Step 13 overlays (always with a text label; never colour alone).
const Color keyOccurrenceColor = Color(0xFF283593); // dark indigo: key signature
const Color timeOccurrenceColor = Color(0xFF00695C); // dark teal: time signature
const Color contextColor = Color(0xFF455A64); // blue grey: effective context
const Color signatureWarningColor = Color(0xFFC62828); // red: unresolved / warning
const Color deletedSignatureColor = Color(0xFF757575); // grey: deleted by the user
const Color uncertainMeasureColor = Color(0xFFC62828);
const Color inferredBoundaryColor = Color(0xFFEF6C00);

IconData stageStateIcon(StageState s) => switch (s) {
      StageState.notStarted => Icons.radio_button_unchecked,
      StageState.running => Icons.autorenew,
      StageState.completed => Icons.check_circle,
      StageState.failed => Icons.error,
      StageState.cancelled => Icons.cancel,
      StageState.unavailable => Icons.block,
      StageState.stale => Icons.history,
      StageState.restored => Icons.inventory_2_outlined,
    };

Color stageStateColor(StageState s, ColorScheme c) => switch (s) {
      StageState.completed => const Color(0xFF2E7D32),
      StageState.running => c.primary,
      StageState.failed => c.error,
      StageState.cancelled => const Color(0xFFEF6C00),
      StageState.stale => const Color(0xFFF9A825),
      StageState.restored => c.tertiary,
      _ => c.outline,
    };

// Step 14 overlays (the engine's 14_*.png use the same idea): inferred
// ledger positions dashed orange, ambiguous staff assignments red, a
// notehead's staff position label in dark brown.
const Color inferredLedgerColor = Color(0xFFEF6C00); // orange, dashed: needed but not found
const Color ambiguousStaffColor = Color(0xFFC62828); // red: staff assignment ambiguous
const Color staffPositionColor = Color(0xFF4E342E); // dark brown: position labels

// Step 15 pitch overlay (as 15_pitch_interpretation.png): resolved green,
// ambiguous orange (dashed, "?"), unresolved red ("?"), manual blue ("*").
// Never colour-only: every label carries the name and its markers.
const Color pitchResolvedColor = Color(0xFF2E7D32);
const Color pitchAmbiguousColor = Color(0xFFEF6C00);
const Color pitchUnresolvedColor = Color(0xFFC62828);
const Color pitchManualColor = Color(0xFF1565C0);

// Step 16 duration overlay (as 16_duration_interpretation.png): resolved
// green, ambiguous orange, unresolved red, unsupported purple, manual blue.
const Color durationResolvedColor = Color(0xFF2E7D32);
const Color durationAmbiguousColor = Color(0xFFEF6C00);
const Color durationUnresolvedColor = Color(0xFFC62828);
const Color durationUnsupportedColor = Color(0xFF8E24AA);
const Color durationManualColor = Color(0xFF1565C0);
