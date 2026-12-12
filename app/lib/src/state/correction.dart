// Manual correction of recognition results: interaction mode, tools and the
// correction-status visualisation.
//
// The C++ engine owns the recognition data. Everything here is GUI state
// (which tool is active, how overlays are coloured); every change to the
// symbol model goes through the engine (see CorrectionController).

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../models/recognition.dart';

/// Inspection is read-only; correction mode lets the user change results.
enum InteractionMode { inspection, correction }

/// Tools of the correction toolbar.
enum CorrectionTool {
  select('Select', Icons.near_me_outlined, 'V',
      'Select symbols: click, Ctrl/Shift+click, or drag a rectangle. Right-click a symbol for its menu.'),
  pan('Pan', Icons.pan_tool_outlined, 'H', 'Drag to move the page (the mouse wheel zooms).'),
  addNotehead('Add notehead', Icons.circle, 'N',
      'Click a missed notehead to detect it there, or drag a box around it to place it manually.'),
  addStem('Add stem', Icons.horizontal_rule, 'S', 'Drag from one end of a missing stem to the other.'),
  addBeam('Add beam', Icons.view_stream_outlined, 'B', 'Drag along the centre of a missing beam, from left to right.'),
  addFlag('Add flag', Icons.flag_outlined, null, 'Click the free end of a stem whose flag is missing.'),
  addClef('Add clef', Icons.music_note_outlined, null, 'Drag a box around a missed clef.'),
  addRest('Add rest', Icons.pause_outlined, null, 'Drag a box around a missed rest.'),
  move('Move symbol', Icons.open_with, null, 'Drag a symbol to move it.'),
  resize('Resize symbol', Icons.aspect_ratio, null,
      'Select a symbol, then drag one of its corners or edges.'),
  delete('Delete symbol', Icons.delete_outline, null,
      'Click a symbol to delete its recognition record (the image is not changed).'),
  link('Link symbols', Icons.link, null, 'Click two symbols to connect them (notehead–stem, beam–stem, flag–stem).'),
  unlink('Unlink symbols', Icons.link_off, null, 'Click two connected symbols to remove their relationship.'),
  recognizeRegion('Re-recognize region', Icons.document_scanner_outlined, null,
      'Drag a rectangle: recognition runs only there and proposes the symbols it finds.');

  const CorrectionTool(this.label, this.icon, this.key, this.hint);
  final String label;
  final IconData icon;

  /// Single-key shortcut (letter), if any.
  final String? key;
  final String hint;

  String get tooltip => key == null ? '$label\n$hint' : '$label ($key)\n$hint';

  /// Pointer shape while the tool is active.
  MouseCursor get cursor => switch (this) {
        select => SystemMouseCursors.basic,
        pan => SystemMouseCursors.grab,
        addNotehead || addStem || addBeam || addFlag || addClef || addRest => SystemMouseCursors.precise,
        move => SystemMouseCursors.move,
        resize => SystemMouseCursors.resizeUpLeftDownRight,
        delete => SystemMouseCursors.click,
        link || unlink => SystemMouseCursors.alias,
        recognizeRegion => SystemMouseCursors.cell,
      };

  /// Tools that draw on the page (panning is disabled while they are active).
  bool get drawsOnPage => this != pan;

  LogicalKeyboardKey? get logicalKey => switch (key) {
        'V' => LogicalKeyboardKey.keyV,
        'H' => LogicalKeyboardKey.keyH,
        'N' => LogicalKeyboardKey.keyN,
        'S' => LogicalKeyboardKey.keyS,
        'B' => LogicalKeyboardKey.keyB,
        _ => null,
      };
}

/// How symbol overlays are coloured.
enum OverlayColorMode {
  symbolType('By symbol type'),
  correctionStatus('By correction status');

  const OverlayColorMode(this.label);
  final String label;
}

/// Correction state of a symbol, for colouring and filtering.
enum CorrectionStatus {
  automatic('Automatic detection', Color(0xFF1E88E5)),
  lowConfidence('Low-confidence automatic detection', Color(0xFFD32F2F)),
  manual('Manually added', Color(0xFF2E7D32)),
  modified('Automatic, modified by the user', Color(0xFFEF6C00)),
  verified('Verified by the user', Color(0xFF00897B));

  const CorrectionStatus(this.label, this.color);
  final String label;
  final Color color;

  /// Status of [s]; verification takes precedence, then origin and edits.
  static CorrectionStatus of(RecognizedSymbol s, double lowConfidenceThreshold) {
    if (s.verified) return verified;
    if (s.isManual) return manual;
    if (s.userEdited) return modified;
    if (s.confidence < lowConfidenceThreshold) return lowConfidence;
    return automatic;
  }
}

/// Tools whose behaviour is implemented (the others are shown disabled).
const Set<CorrectionTool> availableCorrectionTools = {
  CorrectionTool.select,
  CorrectionTool.pan,
};

/// Correction history and provenance of one page, as reported by the engine.
class CorrectionInfo {
  const CorrectionInfo({
    this.canUndo = false,
    this.canRedo = false,
    this.undoLabel,
    this.redoLabel,
  });

  static const empty = CorrectionInfo();

  final bool canUndo;
  final bool canRedo;
  final String? undoLabel;
  final String? redoLabel;
}
