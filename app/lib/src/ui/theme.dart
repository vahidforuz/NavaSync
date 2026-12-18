import 'package:flutter/material.dart';

import '../models/pipeline.dart';
import '../models/recognition.dart';

const Color _seed = Color(0xFF3558A8);

ThemeData buildTheme(Brightness brightness) {
  final scheme = ColorScheme.fromSeed(seedColor: _seed, brightness: brightness);
  return ThemeData(
    colorScheme: scheme,
    useMaterial3: true,
    visualDensity: VisualDensity.compact,
    scaffoldBackgroundColor: scheme.surface,
    dividerTheme: DividerThemeData(color: scheme.outlineVariant, space: 1, thickness: 1),
    tooltipTheme: const TooltipThemeData(waitDuration: Duration(milliseconds: 500)),
    // Design system: neutral surfaces, restrained blue for navigation and
    // selected tools, rounded controls, flat (no decorative shadows).
    appBarTheme: AppBarTheme(
      backgroundColor: scheme.surface,
      foregroundColor: scheme.onSurface,
      elevation: 0,
      scrolledUnderElevation: 0,
      surfaceTintColor: Colors.transparent,
      shape: Border(bottom: BorderSide(color: scheme.outlineVariant)),
    ),
    bottomSheetTheme: BottomSheetThemeData(
      backgroundColor: scheme.surfaceContainerLow,
      surfaceTintColor: Colors.transparent,
      showDragHandle: true,
      shape: const RoundedRectangleBorder(
        borderRadius: BorderRadius.vertical(top: Radius.circular(20)),
      ),
    ),
    drawerTheme: DrawerThemeData(
      backgroundColor: scheme.surfaceContainerLow,
      surfaceTintColor: Colors.transparent,
    ),
    snackBarTheme: const SnackBarThemeData(behavior: SnackBarBehavior.floating),
    filledButtonTheme: FilledButtonThemeData(
      style: FilledButton.styleFrom(shape: const StadiumBorder()),
    ),
    outlinedButtonTheme: OutlinedButtonThemeData(
      style: OutlinedButton.styleFrom(shape: const StadiumBorder()),
    ),
    popupMenuTheme: PopupMenuThemeData(
      surfaceTintColor: Colors.transparent,
      color: scheme.surfaceContainer,
      shape: RoundedRectangleBorder(borderRadius: BorderRadius.circular(12)),
    ),
    menuButtonTheme: const MenuButtonThemeData(
      style: ButtonStyle(
        minimumSize: WidgetStatePropertyAll(Size(180, 34)),
        padding: WidgetStatePropertyAll(EdgeInsets.symmetric(horizontal: 12)),
        textStyle: WidgetStatePropertyAll(TextStyle(fontSize: 13)),
      ),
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
