// Manual correction of recognition results: interaction mode, tools and the
// correction-status visualisation.
//
// The C++ engine owns the recognition data. Everything here is GUI state
// (which tool is active, how overlays are coloured); every change to the
// symbol model goes through the engine (see CorrectionController).

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../models/pipeline.dart';
import '../models/recognition.dart';

/// Inspection is read-only; correction mode lets the user change results.
enum InteractionMode { inspection, correction }

/// Tools of the correction toolbar.
enum CorrectionTool {
  select('Select', 'V',
      'Select symbols: click, Ctrl/Shift+click, or drag a rectangle. Right-click a symbol for its menu.'),
  pan('Pan', 'H', 'Drag to move the page (the mouse wheel zooms).'),
  addNotehead('Add notehead', 'N',
      'Click a missed notehead to detect it there, or drag a box around it to place it manually.'),
  addStem('Add stem', 'S',
      'Drag along a missing stem, or click it; the stem snaps to the vertical ink unless "Snap to ink" is off.'),
  addBeam('Add beam', 'B',
      'Drag along the centre of a missing beam, or click stems to choose them and press "Beam the selected stems".'),
  addFlag('Add flag', 'F', 'Click the free end of a stem whose flag is missing.'),
  addClef('Add clef', 'C', 'Drag a box around a missed clef.'),
  addRest('Add rest', 'R', 'Drag a box around a missed rest.'),
  addAccidental('Add accidental', 'A',
      'Click a missed accidental to detect it there, or drag a box around it to place it manually.'),
  addBarline('Add barline', 'L',
      'Click a missed barline to detect it there (type, staves and repeat dots), or drag along it from top to bottom.'),
  addLedgerLine('Add ledger line', 'G',
      'Click a missed ledger line to snap to its ink, or drag along it. With no ink there the line is placed at the nearest ledger position (forced addition).'),
  move('Move symbol', null, 'Drag a symbol to move it.'),
  resize('Resize symbol', null,
      'Select a symbol, then drag one of its corners or edges.'),
  delete('Delete symbol', null,
      'Click a symbol to delete its recognition record (the image is not changed).'),
  link('Link symbols', null,
      'Click two symbols to connect them (notehead–stem, beam–stem, flag–stem, accidental–notehead, ledger line–notehead).'),
  unlink('Unlink symbols', null, 'Click two connected symbols to remove their relationship.'),
  recognizeRegion('Re-recognize region', null,
      'Drag a rectangle: recognition runs only there and proposes the symbols it finds.'),
  addKeySignature('Add key signature', 'K',
      'Drag a box around a key signature: it is read there (or entered by you) and replaces what was recognised.'),
  addTimeSignature('Add time signature', 'T',
      'Drag a box around a time signature: it is read there (or entered by you) and replaces what was recognised.');

  const CorrectionTool(this.label, this.key, this.hint);
  final String label;

  /// Toolbar icon. Returned from code (not stored in the enum constants) so
  /// that release builds keep these glyphs when they tree-shake the icon
  /// font: icons that appear only in enhanced-enum constants are dropped.
  IconData get icon => switch (this) {
        select => Icons.near_me_outlined,
        pan => Icons.pan_tool_outlined,
        addNotehead => Icons.circle,
        addStem => Icons.horizontal_rule,
        addBeam => Icons.view_stream_outlined,
        addFlag => Icons.flag_outlined,
        addClef => Icons.music_note_outlined,
        addRest => Icons.pause_outlined,
        addAccidental => Icons.tag,
        addBarline => Icons.view_column_outlined,
        addLedgerLine => Icons.short_text,
        move => Icons.open_with,
        resize => Icons.aspect_ratio,
        delete => Icons.delete_outline,
        link => Icons.link,
        unlink => Icons.link_off,
        recognizeRegion => Icons.document_scanner_outlined,
        addKeySignature => Icons.tag_outlined,
        addTimeSignature => Icons.more_time,
      };

  /// Single-key shortcut (letter), if any.
  final String? key;
  final String hint;

  String get tooltip => key == null ? '$label\n$hint' : '$label ($key)\n$hint';

  /// Pointer shape while the tool is active.
  MouseCursor get cursor => switch (this) {
        select => SystemMouseCursors.basic,
        pan => SystemMouseCursors.grab,
        addNotehead || addStem || addBeam || addFlag || addClef || addRest || addAccidental || addBarline || addLedgerLine =>
          SystemMouseCursors.precise,
        move => SystemMouseCursors.move,
        resize => SystemMouseCursors.resizeUpLeftDownRight,
        delete => SystemMouseCursors.click,
        link || unlink => SystemMouseCursors.alias,
        recognizeRegion || addKeySignature || addTimeSignature => SystemMouseCursors.cell,
      };

  /// Tools that draw on the page (panning is disabled while they are active).
  bool get drawsOnPage => this != pan;

  LogicalKeyboardKey? get logicalKey => switch (key) {
        'V' => LogicalKeyboardKey.keyV,
        'H' => LogicalKeyboardKey.keyH,
        'N' => LogicalKeyboardKey.keyN,
        'S' => LogicalKeyboardKey.keyS,
        'B' => LogicalKeyboardKey.keyB,
        'F' => LogicalKeyboardKey.keyF,
        'C' => LogicalKeyboardKey.keyC,
        'R' => LogicalKeyboardKey.keyR,
        'A' => LogicalKeyboardKey.keyA,
        'L' => LogicalKeyboardKey.keyL,
        'G' => LogicalKeyboardKey.keyG,
        'K' => LogicalKeyboardKey.keyK,
        'T' => LogicalKeyboardKey.keyT,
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
  CorrectionTool.addNotehead,
  CorrectionTool.addStem,
  CorrectionTool.addBeam,
  CorrectionTool.addFlag,
  CorrectionTool.addClef,
  CorrectionTool.addRest,
  CorrectionTool.addAccidental,
  CorrectionTool.addBarline,
  CorrectionTool.move,
  CorrectionTool.resize,
  CorrectionTool.delete,
  CorrectionTool.link,
  CorrectionTool.unlink,
  CorrectionTool.recognizeRegion,
  CorrectionTool.addKeySignature,
  CorrectionTool.addTimeSignature,
};

/// A validation issue of the corrected symbol graph (engine).
class GraphIssueInfo {
  const GraphIssueInfo(this.severity, this.code, this.message, this.symbols);
  factory GraphIssueInfo.fromJson(Map<String, dynamic> j) => GraphIssueInfo(
        j['severity'] as String? ?? 'warning',
        j['code'] as String? ?? '',
        j['message'] as String? ?? '',
        [for (final s in (j['symbols'] as List<dynamic>? ?? const [])) s as String],
      );
  final String severity; // error | warning
  final String code;
  final String message;
  final List<String> symbols;
  bool get isError => severity == 'error';
}

/// Correction history and provenance of one page, as reported by the engine
/// (navasync.corrections/1).
class CorrectionInfo {
  const CorrectionInfo({
    this.canUndo = false,
    this.canRedo = false,
    this.undoLabel,
    this.redoLabel,
    this.history = const [],
    this.manual = 0,
    this.modified = 0,
    this.verified = 0,
    this.deletedAutomatic = 0,
    this.issues = const [],
    this.review = const [],
    this.earlierHistory = const [],
  });

  factory CorrectionInfo.fromJson(Map<String, dynamic> j) {
    final summary = j['summary'] as Map<String, dynamic>? ?? const {};
    int n(String k) => (summary[k] as num?)?.toInt() ?? 0;
    String? label(String k) => (j[k] as String?)?.isEmpty ?? true ? null : j[k] as String;
    return CorrectionInfo(
      canUndo: j['can_undo'] as bool? ?? false,
      canRedo: j['can_redo'] as bool? ?? false,
      undoLabel: label('undo_label'),
      redoLabel: label('redo_label'),
      history: [
        for (final h in (j['history'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
          (h['label'] as String? ?? '', DateTime.fromMillisecondsSinceEpoch((h['time_ms'] as num?)?.toInt() ?? 0)),
      ],
      manual: n('manual'),
      modified: n('modified'),
      verified: n('verified'),
      deletedAutomatic: n('deleted_automatic'),
      issues: [
        for (final i in (j['issues'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>()) GraphIssueInfo.fromJson(i),
        // Notes of the last reprocessing are listed with the issues.
        for (final i in (j['review'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>()) GraphIssueInfo.fromJson(i),
      ],
      review: [
        for (final i in (j['review'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>()) GraphIssueInfo.fromJson(i)
      ],
      earlierHistory: [
        for (final h in (j['earlier_history'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
          (h['label'] as String? ?? '', DateTime.fromMillisecondsSinceEpoch((h['time_ms'] as num?)?.toInt() ?? 0)),
      ],
    );
  }

  static const empty = CorrectionInfo();

  final bool canUndo;
  final bool canRedo;
  final String? undoLabel;
  final String? redoLabel;
  final List<(String, DateTime)> history;
  final int manual;
  final int modified;
  final int verified;
  final int deletedAutomatic;
  final List<GraphIssueInfo> issues;

  /// Notes of the last reprocessing (corrections that could not be placed
  /// reliably); also part of [issues].
  final List<GraphIssueInfo> review;

  /// Corrections made before the page was last processed again (not
  /// undoable; informational).
  final List<(String, DateTime)> earlierHistory;

  /// The page differs from its automatic result.
  bool get hasCorrections => manual + modified + verified + deletedAutomatic > 0 || canUndo || earlierHistory.isNotEmpty;

  /// Issues that involve [id].
  List<GraphIssueInfo> issuesOf(String id) => [for (final i in issues) if (i.symbols.contains(id)) i];

  /// Validation codes about missing or ambiguous relationships.
  static const relationshipCodes = {
    'notehead_without_stem',
    'stem_without_notehead',
    'flag_without_stem',
    'flag_on_several_stems',
    'beam_unattached',
    'ambiguous_relationship',
    'accidental_without_notehead',
    'accidental_on_several_noteheads',
    'accidental_association_implausible',
    'key_signature_accidental_linked',
    'notehead_with_several_accidentals',
  };

  /// Symbols with unresolved or ambiguous relationships.
  Set<String> get unresolved => {
        for (final i in issues)
          if (relationshipCodes.contains(i.code)) ...i.symbols
      };
}

/// A relationship suggested for a symbol being added; [newIsFrom] when the
/// new symbol is its source (beam/flag → stem), else its target
/// (notehead → stem).
class DraftLink {
  DraftLink(this.other, this.kind, this.newIsFrom, this.reason);
  final String other;
  final String kind;
  final bool newIsFrom;
  final String reason;
  bool enabled = true;

  Map<String, dynamic> toOperation() => {
        'op': 'relate',
        'from': newIsFrom ? r'$0' : other,
        'to': newIsFrom ? other : r'$0',
        'kind': kind,
      };
}

/// Recognition stages offered for region re-recognition (engine names).
const regionStageNames = {
  'noteheads': 'Noteheads',
  'stems': 'Stems',
  'beams_flags': 'Beams and flags',
  'clefs': 'Clefs',
  'rests': 'Rests',
  'accidentals': 'Accidentals',
  'barlines': 'Barlines and repeat dots',
  'ledger_lines': 'Ledger lines',
};

/// One detection of a region re-recognition.
class RegionCandidateInfo {
  RegionCandidateInfo(this.key, this.symbol, this.duplicateOf, this.isProtected, {this.previouslyRejected = false})
      // New detections are accepted by default; duplicates are not (the
      // user may let one replace the existing symbol), nor detections the
      // user deleted before; protected ones can only be rejected.
      : accepted = duplicateOf == null && !previouslyRejected;
  final String key; // "c0", "c1", ...
  final RecognizedSymbol symbol;
  final String? duplicateOf;
  final bool isProtected;
  final bool previouslyRejected;
  bool accepted;

  bool get replaces => accepted && duplicateOf != null;
}

/// navasync.region_candidates/1.
class RegionCandidates {
  RegionCandidates(this.region, this.stages, this.candidates, this.relationships);
  factory RegionCandidates.fromJson(Map<String, dynamic> j) {
    final r = j['region'] as Map<String, dynamic>;
    return RegionCandidates(
      Rect.fromLTWH((r['x'] as num).toDouble(), (r['y'] as num).toDouble(), (r['width'] as num).toDouble(),
          (r['height'] as num).toDouble()),
      [for (final x in (j['stages'] as List<dynamic>? ?? const [])) x as String],
      [
        for (final c in (j['candidates'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
          RegionCandidateInfo(c['key'] as String, RecognizedSymbol.fromJson(c['symbol'] as Map<String, dynamic>),
              c['duplicate_of'] as String?, c['protected'] as bool? ?? false,
              previouslyRejected: c['previously_rejected'] as bool? ?? false),
      ],
      [
        for (final x in (j['relationships'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
          (x['from'] as String, x['to'] as String, x['kind'] as String),
      ],
    );
  }

  /// Region on the processed page.
  final Rect region;
  final List<String> stages;
  final List<RegionCandidateInfo> candidates;
  final List<(String, String, String)> relationships;

  RegionCandidateInfo? byKey(String key) => candidates.where((c) => c.key == key).firstOrNull;
  int get newCount => candidates.where((c) => c.duplicateOf == null).length;
}

/// Relationship suggestions of one symbol (navasync.link_suggestions/1).
class LinkSuggestionsInfo {
  LinkSuggestionsInfo(this.id, this.links, this.staffIndex, this.staffAlternatives);
  factory LinkSuggestionsInfo.fromJson(Map<String, dynamic> j) {
    final id = j['id'] as String;
    return LinkSuggestionsInfo(
      id,
      [
        for (final l in (j['links'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
          l['from'] == id
              ? DraftLink(l['to'] as String, l['kind'] as String, true, l['reason'] as String? ?? '')
              : DraftLink(l['from'] as String, l['kind'] as String, false, l['reason'] as String? ?? ''),
      ],
      (j['staff_index'] as num?)?.toInt() ?? -1,
      [for (final a in (j['staff_alternatives'] as List<dynamic>? ?? const [])) (a as num).toInt()],
    );
  }
  final String id;
  final List<DraftLink> links;
  final int staffIndex;
  final List<int> staffAlternatives;
}

/// Attributes the engine derives from geometry, class and staff (never sent
/// back, so a changed class or position re-derives them).
const derivedAttributes = {
  'staff_step',
  'line_step',
  'hooks',
  'shape',
  'reference_step',
  'reference_line',
  'measured_step',
  'change',
  'count',
  'length_interlines',
  'width_px',
  'semitones',
  'reference_x',
  'reference_y',
  'interline',
  // Ledger lines (re-derived by the engine from the box and endpoints).
  'position',
  'position_continuous',
  'residual',
  'thickness_px',
  'between_staves',
  'alternative_staff',
  // Step 15 manual pitch (bound to this notehead's position: never copied
  // to another symbol; edited through the pitch inspector).
  'pitch_step',
  'pitch_octave',
  'pitch_alter',
  'pitch_override',
  'pitch_verified',
};

/// A symbol being added: proposed by the engine (assisted detection) or
/// drawn by the user, adjustable until confirmed. Geometry is kept in
/// processed (deskewed) page coordinates, like the engine's model; boxes
/// drawn on the original page are converted (centre mapped, size kept).
class SymbolDraft {
  SymbolDraft({
    required this.kind,
    required this.subtype,
    required this.bounds,
    this.staffIndex,
    this.staffAlternatives = const [],
    this.duplicates = const [],
    this.method = 'manual',
    this.message = '',
    this.detectorConfidence,
    Map<String, double>? attributes,
    List<DraftLink>? links,
    this.anchor,
    List<RecognizedSymbol>? extras,
    this.extraKind = 'repeat_dot_barline',
  })  : attributes = attributes ?? {},
        links = links ?? [],
        extras = extras ?? [];

  /// From a navasync.proposal/1 document.
  factory SymbolDraft.fromProposal(Map<String, dynamic> j) {
    final sym = RecognizedSymbol.fromJson(j['symbol'] as Map<String, dynamic>);
    return SymbolDraft(
      kind: sym.kind,
      subtype: sym.subtype,
      bounds: sym.bounds,
      staffIndex: sym.staffIndex < 0 ? null : sym.staffIndex,
      staffAlternatives: [for (final s in (j['staff_alternatives'] as List<dynamic>? ?? const [])) (s as num).toInt()],
      duplicates: [for (final d in (j['duplicates'] as List<dynamic>? ?? const [])) d as String],
      method: j['method'] as String? ?? 'manual',
      message: j['message'] as String? ?? '',
      detectorConfidence: (j['detector_confidence'] as num?)?.toDouble(),
      attributes: Map.of(sym.attributes)..removeWhere((k, _) => derivedAttributes.contains(k)),
      links: [
        for (final l in (j['links'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
          l['from'] == r'$new'
              ? DraftLink(l['to'] as String, l['kind'] as String, true, l['reason'] as String? ?? '')
              : DraftLink(l['from'] as String, l['kind'] as String, false, l['reason'] as String? ?? ''),
      ],
      extras: [
        for (final x in (j['extra_symbols'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
          RecognizedSymbol.fromJson(x['symbol'] as Map<String, dynamic>),
      ],
      extraKind: ((j['extra_symbols'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>().firstOrNull?['link_kind']
              as String?) ??
          'repeat_dot_barline',
    );
  }

  final SymbolKind kind;
  String subtype;
  Rect bounds; // processed page
  int? staffIndex; // null: none
  List<int> staffAlternatives;
  List<String> duplicates;
  String method; // detector | candidate | ink | none | manual
  String message;
  final double? detectorConfidence;
  Map<String, double> attributes;

  /// Suggested relationships, created on confirmation when enabled.
  List<DraftLink> links;

  /// Stem a flag draft hangs from (re-proposed when its count changes).
  String? anchor;

  /// Symbols proposed with it (a barline's repeat dots), added in the same
  /// transaction and linked to it with [extraKind] when [addExtras].
  final List<RecognizedSymbol> extras;
  final String extraKind;
  bool addExtras = true;

  /// Changes the class; a stem's head and free ends follow its direction.
  void setSubtype(String value) {
    if (kind == SymbolKind.stem && value != subtype && {'up', 'down'}.contains(value)) {
      final top = bounds.top, bottom = bounds.bottom;
      final up = value == 'up';
      attributes['head_end_y'] = up ? bottom : top;
      attributes['free_end_y'] = up ? top : bottom;
      attributes['head_end_x'] = attributes['free_end_x'] = bounds.center.dx;
    }
    subtype = value;
  }

  /// Beam level (1 = outermost).
  int get level => (attributes['level'] ?? 1).round();

  /// Explicit override of the duplicate warning (e.g. a unison).
  bool allowDuplicate = false;

  /// Error of the last attempt to add it, shown with the draft.
  String? error;

  Rect boundsIn(CoordinateSpace space, PageGeometry? g) {
    if (space == CoordinateSpace.processed || g == null) return bounds;
    final c = g.toSpace(bounds.center, space);
    return Rect.fromCenter(center: c, width: bounds.width, height: bounds.height);
  }

  /// Sets the geometry from a rectangle drawn in [space]. Points stored as
  /// attributes (stem ends, beam ends) move and scale with the box.
  void setBoundsFrom(Rect r, CoordinateSpace space, PageGeometry? g) {
    final c = g == null ? r.center : g.fromSpace(r.center, space);
    final old = bounds;
    bounds = Rect.fromCenter(center: c, width: r.width.abs().clamp(2, 4000), height: r.height.abs().clamp(2, 4000));
    double mapX(double x) => old.width == 0 ? bounds.center.dx : bounds.left + (x - old.left) * bounds.width / old.width;
    double mapY(double y) => old.height == 0 ? bounds.center.dy : bounds.top + (y - old.top) * bounds.height / old.height;
    for (final k in attributes.keys.toList()) {
      if (!k.endsWith('_x') && !k.endsWith('_y')) continue;
      attributes[k] = k.endsWith('_x') ? mapX(attributes[k]!) : mapY(attributes[k]!);
    }
    if (attributes.containsKey('left_x') && attributes.containsKey('right_x')) {
      final dx = attributes['right_x']! - attributes['left_x']!;
      if (dx.abs() > 0) attributes['slope'] = (attributes['right_y']! - attributes['left_y']!) / dx;
    }
  }

  /// Subtypes offered for this kind (the classes the engine recognises).
  List<String> get subtypes => subtypesOf(kind);
}

/// Classes of each symbol kind, as produced by the engine's recognisers.
List<String> subtypesOf(SymbolKind kind) => switch (kind) {
      SymbolKind.notehead => const ['filled', 'half', 'whole', 'hollow'],
      SymbolKind.stem => const ['up', 'down', 'unknown'],
      SymbolKind.beam => const ['full', 'partial'],
      SymbolKind.flag => const ['single', 'double', 'triple', 'quadruple'],
      SymbolKind.clef => const ['treble', 'bass', 'alto', 'tenor'],
      SymbolKind.rest => const ['whole', 'half', 'quarter', 'eighth', 'sixteenth', 'thirty_second'],
      SymbolKind.accidental => accidentalTypes,
      SymbolKind.barline => barlineTypes,
      SymbolKind.repeatDot => const ['dot'],
      SymbolKind.ledgerLine => const ['above', 'below'],
      SymbolKind.augmentationDot => const ['augmentation'],
      SymbolKind.other => const [],
    };
