// Recognition results as delivered by the engine's JSON documents
// (navasync.symbols/1, navasync.relationships/1, navasync.page/1,
// navasync.page_status/1, navasync.recognition_report/1,
// navasync.measures/1, navasync.extended_staff_geometry/1,
// navasync.staff_assignment/1, navasync.ledger_lines/1).

import 'dart:ui';

import 'pipeline.dart';
import 'duration.dart';
import 'pitch.dart';
import 'signatures.dart';

export 'duration.dart';
export 'pitch.dart';

Rect _rect(Map<String, dynamic>? m) => m == null
    ? Rect.zero
    : Rect.fromLTWH((m['x'] as num).toDouble(), (m['y'] as num).toDouble(), (m['width'] as num).toDouble(),
        (m['height'] as num).toDouble());

Offset _point(List<dynamic>? l) =>
    l == null || l.length < 2 ? Offset.zero : Offset((l[0] as num).toDouble(), (l[1] as num).toDouble());

Size? _size(Map<String, dynamic>? m) =>
    m == null ? null : Size((m['width'] as num).toDouble(), (m['height'] as num).toDouble());

/// Symbol kinds produced by the engine (stable names of SymbolType).
enum SymbolKind {
  notehead('notehead', 'Notehead'),
  stem('stem', 'Stem'),
  beam('beam', 'Beam'),
  flag('flag', 'Flag'),
  clef('clef', 'Clef'),
  rest('rest', 'Rest'),
  accidental('accidental', 'Accidental'),
  barline('barline', 'Barline'),
  repeatDot('repeat_dot', 'Repeat dot'),
  ledgerLine('ledger_line', 'Ledger line'),
  augmentationDot('augmentation_dot', 'Augmentation dot'),
  other('unknown', 'Other');

  const SymbolKind(this.engineName, this.label);
  final String engineName;
  final String label;

  static SymbolKind parse(String name) =>
      SymbolKind.values.firstWhere((k) => k.engineName == name, orElse: () => SymbolKind.other);

  /// The recognition stage that produces this kind.
  Stage? get stage => switch (this) {
        SymbolKind.notehead => Stage.noteheads,
        SymbolKind.stem => Stage.stems,
        SymbolKind.beam || SymbolKind.flag => Stage.beamsFlags,
        SymbolKind.clef => Stage.clefs,
        SymbolKind.rest => Stage.rests,
        SymbolKind.accidental => Stage.accidentals,
        SymbolKind.barline || SymbolKind.repeatDot => Stage.barlines,
        SymbolKind.ledgerLine => Stage.ledgerLines,
        SymbolKind.augmentationDot => Stage.duration,
        SymbolKind.other => null,
      };
}

class Alternative {
  const Alternative(this.label, this.confidence);
  final String label;
  final double confidence;
}

class RecognizedSymbol {
  RecognizedSymbol({
    required this.id,
    required this.kind,
    required this.typeName,
    required this.subtype,
    required this.status,
    required this.pageIndex,
    required this.staffIndex,
    required this.confidence,
    required this.bounds,
    required this.center,
    required this.originalBounds,
    required this.originalCenter,
    required this.alternatives,
    required this.attributes,
    required this.userEdited,
    this.origin = 'automatic',
    this.verified = false,
    this.hasConfidence = true,
  });

  /// A key/time signature correction (shown by the signature layers, not
  /// as an ordinary symbol).
  bool get isSignatureCorrection => typeName == 'key_signature' || typeName == 'time_signature';

  factory RecognizedSymbol.fromJson(Map<String, dynamic> j) => RecognizedSymbol(
        id: j['id'] as String,
        kind: SymbolKind.parse(j['type'] as String? ?? ''),
        typeName: j['type'] as String? ?? 'unknown',
        subtype: j['subtype'] as String? ?? '',
        status: j['status'] as String? ?? 'recognized',
        pageIndex: (j['page_index'] as num?)?.toInt() ?? 0,
        staffIndex: (j['staff_index'] as num?)?.toInt() ?? -1,
        // Manual symbols have no recognition confidence (null).
        confidence: (j['confidence'] as num?)?.toDouble() ?? 0,
        hasConfidence: j['confidence'] != null,
        bounds: _rect(j['bounds'] as Map<String, dynamic>?),
        center: _point(j['center'] as List<dynamic>?),
        originalBounds: _rect(j['original_bounds'] as Map<String, dynamic>?),
        originalCenter: _point(j['original_center'] as List<dynamic>?),
        alternatives: [
          for (final a in (j['alternatives'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
            Alternative(a['label'] as String? ?? '', (a['confidence'] as num?)?.toDouble() ?? 0),
        ],
        attributes: {
          for (final e in (j['attributes'] as Map<String, dynamic>? ?? const {}).entries)
            e.key: (e.value as num).toDouble(),
        },
        userEdited: j['user_edited'] as bool? ?? false,
        origin: j['origin'] as String? ?? 'automatic',
        verified: j['verified'] as bool? ?? false,
      );

  final String id;
  final SymbolKind kind;
  final String typeName;
  final String subtype;
  final String status; // recognized | ambiguous | unresolved
  final int pageIndex;
  final int staffIndex;
  final double confidence;
  final Rect bounds; // processed (deskewed) page
  final Offset center;
  final Rect originalBounds; // imported page
  final Offset originalCenter;
  final List<Alternative> alternatives;
  final Map<String, double> attributes;
  final bool userEdited;

  /// "automatic" (a recogniser) or "manual" (added by a user).
  final String origin;

  /// Confirmed as correct by a user.
  final bool verified;

  /// False for manual symbols, which carry no recognition confidence.
  final bool hasConfidence;

  bool get isManual => origin == 'manual';

  /// Human-readable provenance.
  String get provenance => isManual
      ? 'manually added'
      : userEdited
          ? 'automatic, modified by the user'
          : 'automatic detection';

  Rect boundsIn(CoordinateSpace space) => space == CoordinateSpace.original ? originalBounds : bounds;
  Offset centerIn(CoordinateSpace space) => space == CoordinateSpace.original ? originalCenter : center;
}

class SymbolRelationship {
  const SymbolRelationship(this.from, this.to, this.kind, this.confidence, this.ambiguous, {this.manual = false});
  factory SymbolRelationship.fromJson(Map<String, dynamic> j) => SymbolRelationship(
        j['from'] as String,
        j['to'] as String,
        j['kind'] as String? ?? '',
        (j['confidence'] as num?)?.toDouble() ?? 0,
        j['ambiguous'] as bool? ?? false,
        manual: j['manual'] as bool? ?? false,
      );
  final String from;
  final String to;
  final String kind; // notehead_stem | beam_stem | flag_stem | clef_staff | accidental_notehead | repeat_dot_barline
  final double confidence;
  final bool ambiguous;

  /// Created or confirmed by a user.
  final bool manual;
}

/// Accidental classes (subtypes of [SymbolKind.accidental]) with their
/// alteration in semitones.
const accidentalTypes = ['sharp', 'flat', 'natural', 'double_sharp', 'double_flat'];
int? accidentalSemitones(String type) => switch (type) {
      'sharp' => 1,
      'flat' => -1,
      'natural' => 0,
      'double_sharp' => 2,
      'double_flat' => -2,
      _ => null,
    };

/// Preliminary context of an accidental (attribute "context"): a local
/// alteration, a potential key-signature member, or undecided.
enum AccidentalContext {
  local(0, 'Local accidental'),
  keySignature(1, 'Potential key signature'),
  unknown(2, 'Unknown');

  const AccidentalContext(this.code, this.label);
  final int code;
  final String label;

  static AccidentalContext of(RecognizedSymbol s) => switch ((s.attributes['context'] ?? 0).round()) {
        1 => AccidentalContext.keySignature,
        2 => AccidentalContext.unknown,
        _ => AccidentalContext.local,
      };
}

/// Association state of an accidental with a notehead (derived from the
/// relationships like the engine's accidentalAssociationStatus()).
enum AccidentalAssociation {
  unassociated('unassociated', 'Unassociated'),
  associated('associated', 'Associated'),
  ambiguous('ambiguous', 'Ambiguous'),
  keySignature('key_signature', 'Potential key signature'),
  manual('manually_associated', 'Manually associated');

  const AccidentalAssociation(this.engineName, this.label);
  final String engineName;
  final String label;
}

/// Barline types (subtypes of [SymbolKind.barline]); "unknown" marks a
/// barline whose line pattern could not be classified.
const barlineTypes = ['single', 'double', 'final', 'start_repeat', 'end_repeat', 'end_start_repeat', 'unknown'];

String barlineTypeLabel(String type) => switch (type) {
      'single' => 'Single',
      'double' => 'Double',
      'final' => 'Final',
      'start_repeat' => 'Start repeat',
      'end_repeat' => 'End repeat',
      'end_start_repeat' => 'End + start repeat',
      _ => 'Unknown / ambiguous',
    };

/// Repeat-dot sides a barline type expects (left, right).
(bool, bool) barlineDotSides(String type) => switch (type) {
      'start_repeat' => (false, true),
      'end_repeat' => (true, false),
      'end_start_repeat' => (true, true),
      _ => (false, false),
    };

/// One vertical line of a barline (attributes line{i}_*).
class BarlineLine {
  const BarlineLine(this.x, this.width, this.top, this.bottom, this.heavy);
  final double x, width, top, bottom;
  final bool heavy;
}

/// Barline-specific view of a [RecognizedSymbol] of kind barline.
extension BarlineView on RecognizedSymbol {
  int get firstStaff => (attributes['first_staff'] ?? staffIndex.toDouble()).round();
  int get lastStaff => (attributes['last_staff'] ?? attributes['first_staff'] ?? staffIndex.toDouble()).round();
  bool get systemStart => (attributes['system_start'] ?? 0) > 0.5;
  bool get connected => (attributes['connected'] ?? 1) > 0.5;
  List<BarlineLine> get barlineLines {
    final n = (attributes['lines'] ?? 0).round();
    return [
      for (var i = 0; i < n; i++)
        BarlineLine(attributes['line${i}_x'] ?? center.dx, attributes['line${i}_width'] ?? 1,
            attributes['line${i}_top_y'] ?? bounds.top, attributes['line${i}_bottom_y'] ?? bounds.bottom,
            (attributes['line${i}_heavy'] ?? 0) > 0.5),
    ];
  }
}

/// A measure boundary (navasync.measures/1 "left_boundary"/"right_boundary"
/// and system "boundaries").
class MeasureBoundary {
  MeasureBoundary({
    required this.key,
    required this.source,
    required this.barlineIds,
    required this.type,
    required this.staffIds,
    required this.complete,
    required this.xLeft,
    required this.xRight,
    required this.verified,
    required this.uncertainty,
    required this.warnings,
  });
  factory MeasureBoundary.fromJson(Map<String, dynamic> j) => MeasureBoundary(
        key: j['key'] as String? ?? '',
        source: j['source'] as String? ?? 'observed',
        barlineIds: (j['barline_ids'] as List<dynamic>? ?? const []).cast<String>(),
        type: j['type'] as String? ?? 'none',
        staffIds: (j['staff_ids'] as List<dynamic>? ?? const []).cast<String>(),
        complete: j['complete'] as bool? ?? true,
        xLeft: (j['x_left'] as num?)?.toDouble() ?? 0,
        xRight: (j['x_right'] as num?)?.toDouble() ?? 0,
        verified: j['verified'] as bool? ?? false,
        uncertainty: (j['uncertainty'] as num?)?.toDouble() ?? 0,
        warnings: (j['warnings'] as List<dynamic>? ?? const []).cast<String>(),
      );
  final String key;

  /// "observed" (a barline) or "inferred" (a system end without one).
  final String source;
  final List<String> barlineIds;
  final String type;
  final List<String> staffIds;

  /// False when the barline misses some staves of the system.
  final bool complete;
  final double xLeft, xRight; // processed coordinates
  final bool verified;
  final double uncertainty;
  final List<String> warnings;

  bool get inferred => source == 'inferred';
  double get x => (xLeft + xRight) / 2;
}

/// The part of a measure on one staff.
class MeasureRegion {
  MeasureRegion(this.staffId, this.bounds, this.originalBounds, this.symbolIds);
  final String staffId;
  final Rect bounds;
  final Rect originalBounds;
  final List<String> symbolIds;
}

/// One reconstructed measure (navasync.measures/1).
class Measure {
  Measure({
    required this.id,
    required this.logicalIndex,
    required this.displayedNumber,
    required this.systemId,
    required this.staffIds,
    required this.left,
    required this.right,
    required this.regions,
    required this.symbolIds,
    required this.status,
    required this.uncertainty,
    required this.verified,
    required this.possiblePickup,
    required this.empty,
    required this.warnings,
  });
  factory Measure.fromJson(Map<String, dynamic> j) => Measure(
        id: j['id'] as String? ?? '',
        logicalIndex: (j['logical_index'] as num?)?.toInt() ?? 0,
        displayedNumber: j['displayed_number']?.toString(),
        systemId: j['system_id'] as String? ?? '',
        staffIds: (j['staff_ids'] as List<dynamic>? ?? const []).cast<String>(),
        left: MeasureBoundary.fromJson(j['left_boundary'] as Map<String, dynamic>? ?? const {}),
        right: MeasureBoundary.fromJson(j['right_boundary'] as Map<String, dynamic>? ?? const {}),
        regions: [
          for (final r in (j['regions'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
            MeasureRegion(r['staff_id'] as String? ?? '', _rect(r['bounds'] as Map<String, dynamic>?),
                _rect(r['original_bounds'] as Map<String, dynamic>?),
                (r['symbol_ids'] as List<dynamic>? ?? const []).cast<String>()),
        ],
        symbolIds: (j['symbol_ids'] as List<dynamic>? ?? const []).cast<String>(),
        status: j['boundary_status'] as String? ?? 'resolved',
        uncertainty: (j['uncertainty'] as num?)?.toDouble() ?? 0,
        verified: j['verified'] as bool? ?? false,
        possiblePickup: j['possible_pickup'] as bool? ?? false,
        empty: j['empty'] as bool? ?? false,
        warnings: (j['warnings'] as List<dynamic>? ?? const []).cast<String>(),
      );

  final String id;

  /// Logical number in the document (1-based); independent of printed numbers.
  final int logicalIndex;
  final String? displayedNumber;
  final String systemId;
  final List<String> staffIds;
  final MeasureBoundary left, right;
  final List<MeasureRegion> regions;
  final List<String> symbolIds;

  /// resolved | partial | inferred | ambiguous
  final String status;
  final double uncertainty;
  final bool verified;
  final bool possiblePickup;
  final bool empty;
  final List<String> warnings;

  bool get uncertain => status != 'resolved';

  /// Union of the staff regions in [space].
  Rect boundsIn(CoordinateSpace space) {
    Rect? r;
    for (final g in regions) {
      final b = space == CoordinateSpace.original ? g.originalBounds : g.bounds;
      r = r == null ? b : r.expandToInclude(b);
    }
    return r ?? Rect.zero;
  }
}

/// navasync.measures/1 of a page.
class MeasureSet {
  MeasureSet({
    required this.measures,
    required this.firstLogicalIndex,
    required this.provisional,
    required this.unassigned,
    required this.uncertainSystems,
    required this.warnings,
  });
  factory MeasureSet.fromJson(Map<String, dynamic> j) {
    final uncertain = <String>{};
    for (final sy in (j['systems'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>()) {
      if (sy['grouping_uncertain'] as bool? ?? false) uncertain.add(sy['system_id'] as String? ?? '');
    }
    return MeasureSet(
      measures: [
        for (final m in (j['measures'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>()) Measure.fromJson(m),
      ],
      firstLogicalIndex: (j['first_logical_index'] as num?)?.toInt() ?? 1,
      provisional: j['numbering_provisional'] as bool? ?? false,
      unassigned: (j['unassigned_symbol_ids'] as List<dynamic>? ?? const []).cast<String>(),
      uncertainSystems: uncertain,
      warnings: (j['warnings'] as List<dynamic>? ?? const []).cast<String>(),
    );
  }
  final List<Measure> measures;
  final int firstLogicalIndex;

  /// True when earlier pages have not been processed to stage 12, so the
  /// logical numbers may still change.
  final bool provisional;
  final List<String> unassigned;
  final Set<String> uncertainSystems;
  final List<String> warnings;

  Measure? byId(String id) {
    for (final m in measures) {
      if (m.id == id) return m;
    }
    return null;
  }

  /// The measure symbol [id] is assigned to.
  Measure? ofSymbol(String id) {
    for (final m in measures) {
      if (m.symbolIds.contains(id)) return m;
    }
    return null;
  }

  /// Measures bounded by barline [id].
  List<Measure> ofBarline(String id) => [
        for (final m in measures)
          if (m.left.barlineIds.contains(id) || m.right.barlineIds.contains(id)) m,
      ];
}

/// One staff line as sampled by the engine (processed coordinates).
class StaffLineGeometry {
  StaffLineGeometry(this.points);
  final List<Offset> points;
}

class StaffGeometry {
  StaffGeometry(this.index, this.system, this.confidence, this.bounds, this.interline, this.lines);
  final int index;
  final int system;
  final double confidence;
  final Rect bounds;
  final double interline;
  final List<StaffLineGeometry> lines;
}

/// 2x3 affine transform.
class Affine {
  const Affine(this.a, this.b, this.c, this.d, this.e, this.f);
  static const identity = Affine(1, 0, 0, 0, 1, 0);
  factory Affine.fromJson(List<dynamic>? rows) {
    if (rows == null || rows.length != 2) return identity;
    final r0 = (rows[0] as List).map((v) => (v as num).toDouble()).toList();
    final r1 = (rows[1] as List).map((v) => (v as num).toDouble()).toList();
    return Affine(r0[0], r0[1], r0[2], r1[0], r1[1], r1[2]);
  }
  final double a, b, c, d, e, f;
  Offset apply(Offset p) => Offset(a * p.dx + b * p.dy + c, d * p.dx + e * p.dy + f);
}

/// navasync.page/1: deskew decision, transforms and staff geometry.
class PageGeometry {
  PageGeometry({
    required this.originalSize,
    required this.processedSize,
    required this.forward,
    required this.inverse,
    required this.skewAngle,
    required this.orientation,
    required this.staves,
    required this.globalInterline,
    required this.raw,
  });

  factory PageGeometry.fromJson(Map<String, dynamic> j) {
    final deskew = j['deskew'] as Map<String, dynamic>? ?? const {};
    final transform = deskew['transform'] as Map<String, dynamic>? ?? const {};
    final staff = j['staff_detection'] as Map<String, dynamic>? ?? const {};
    final staves = <StaffGeometry>[];
    for (final s in (staff['staves'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>()) {
      final g = s['geometry'] as Map<String, dynamic>? ?? const {};
      staves.add(StaffGeometry(
        (s['index'] as num?)?.toInt() ?? staves.length,
        (s['system'] as num?)?.toInt() ?? 0,
        (s['confidence'] as num?)?.toDouble() ?? 0,
        _rect(s['bounds'] as Map<String, dynamic>?),
        (g['interline'] as num?)?.toDouble() ?? 0,
        [
          for (final l in (s['lines'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
            StaffLineGeometry([
              for (final p in (l['points'] as List<dynamic>? ?? const []).cast<List<dynamic>>())
                Offset((p[0] as num).toDouble(), (p[1] as num).toDouble()),
            ]),
        ],
      ));
    }
    return PageGeometry(
      originalSize: _size(j['original_size'] as Map<String, dynamic>?) ??
          _size(transform['source_size'] as Map<String, dynamic>?) ??
          Size.zero,
      processedSize: _size(transform['target_size'] as Map<String, dynamic>?) ?? Size.zero,
      forward: Affine.fromJson(transform['forward'] as List<dynamic>?),
      inverse: Affine.fromJson(transform['inverse'] as List<dynamic>?),
      skewAngle: (deskew['skew_angle_deg'] as num?)?.toDouble() ?? 0,
      orientation: (deskew['orientation_deg'] as num?)?.toInt() ?? 0,
      staves: staves,
      globalInterline: (staff['global_interline'] as num?)?.toDouble() ?? 0,
      raw: j,
    );
  }

  final Size originalSize;
  final Size processedSize;
  final Affine forward; // original -> processed
  final Affine inverse; // processed -> original
  final double skewAngle;
  final int orientation;
  final List<StaffGeometry> staves;
  final double globalInterline;
  final Map<String, dynamic> raw;

  Offset toSpace(Offset processedPoint, CoordinateSpace space) =>
      space == CoordinateSpace.original ? inverse.apply(processedPoint) : processedPoint;

  /// Inverse of [toSpace]: a point of [space] in processed coordinates.
  Offset fromSpace(Offset point, CoordinateSpace space) =>
      space == CoordinateSpace.original ? forward.apply(point) : point;
}

class StageStatus {
  StageStatus(this.stage, this.state, this.elapsedMs, this.totalMs, this.error, this.warnings);
  factory StageStatus.fromJson(Map<String, dynamic> j) => StageStatus(
        Stage.byId((j['stage'] as num).toInt()),
        StageState.fromName(j['state'] as String? ?? ''),
        (j['elapsed_ms'] as num?)?.toDouble() ?? 0,
        (j['total_ms'] as num?)?.toDouble() ?? 0,
        j['error'] as String? ?? '',
        (j['warnings'] as List<dynamic>? ?? const []).cast<String>(),
      );
  Map<String, dynamic> toJson() => {
        'stage': stage.id,
        'name': stage.engineName,
        'state': switch (state) {
          StageState.notStarted => 'not_started',
          StageState.running => 'running',
          StageState.completed => 'completed',
          StageState.failed => 'failed',
          StageState.cancelled => 'cancelled',
          StageState.stale => 'stale',
          StageState.restored => 'restored',
          StageState.unavailable => 'unavailable',
        },
        'elapsed_ms': elapsedMs,
        'total_ms': totalMs,
        'error': error,
        'warnings': warnings,
      };
  StageStatus withState(StageState s) => StageStatus(stage, s, elapsedMs, totalMs, error, warnings);

  final Stage stage;
  final StageState state;
  final double elapsedMs;
  final double totalMs;
  final String error;
  final List<String> warnings;
}

/// Everything the GUI knows about one page's recognition.
/// Keys of a Step 13 bundle (one engine JSON document each).
const signatureBundleKeys = ['key_signatures', 'time_signatures', 'musical_context', 'signature_report'];

SignatureRecognitionResult signaturesFromBundle(Map<String, dynamic> b) {
  Map<String, dynamic> m(String k) => b[k] is Map<String, dynamic> ? b[k] as Map<String, dynamic> : const {};
  return SignatureRecognitionResult.fromNative(
      m('key_signatures'), m('time_signatures'), m('musical_context'), m('signature_report'));
}

// --- Step 14: ledger lines and extended staff geometry -------------------------------

/// Kind of evidence behind a ledger line (navasync.ledger_lines/1 "evidence").
/// An inferred ledger is a position a notehead needs but no line was found
/// for: it is never a physical line.
enum LedgerEvidence {
  detected('detected', 'Detected'),
  manual('manual', 'Manual'),
  inferred('inferred', 'Inferred (no line found)');

  const LedgerEvidence(this.engineName, this.label);
  final String engineName;
  final String label;

  static LedgerEvidence parse(String? s) =>
      LedgerEvidence.values.firstWhere((e) => e.engineName == s, orElse: () => LedgerEvidence.inferred);
}

/// How a notehead's staff was decided.
enum StaffAssignment {
  automatic('automatic', 'Automatic'),
  ambiguous('ambiguous', 'Ambiguous'),
  manual('manual', 'Manual'),
  unassigned('unassigned', 'Unassigned');

  const StaffAssignment(this.engineName, this.label);
  final String engineName;
  final String label;

  static StaffAssignment parse(String? s) =>
      StaffAssignment.values.firstWhere((e) => e.engineName == s, orElse: () => StaffAssignment.unassigned);
}

/// Staff positions: bottom line 0, middle line 4, top line 8; first ledger
/// line above 10, below -2.
bool isLedgerPosition(int p) => p.isEven && (p >= 10 || p <= -2);

String staffPositionLabel(int p) {
  if (p >= 0 && p <= 8) return p.isEven ? 'line ${p ~/ 2 + 1}' : 'space ${(p + 1) ~/ 2}';
  if (p > 8) return p.isEven ? 'ledger ${(p - 8) ~/ 2} above' : 'space above ledger ${(p - 9) ~/ 2}';
  return p.isEven ? 'ledger ${-p ~/ 2} below' : 'space below ledger ${(-p - 1) ~/ 2}';
}

/// A ledger position a notehead needs (navasync.extended_staff_geometry/1).
class RequiredLedger {
  const RequiredLedger(this.position, this.evidence, this.ledgerId, this.y);
  final int position;
  final LedgerEvidence evidence;
  final String? ledgerId; // null when inferred
  final double y;
}

/// One candidate staff of a notehead (navasync.staff_assignment/1).
class StaffCandidate {
  const StaffCandidate(this.staffIndex, this.score, this.position, this.ledgersRequired, this.ledgersFound,
      this.stemSupport);
  final int staffIndex;
  final double score;
  final int position;
  final int ledgersRequired;
  final int ledgersFound;
  final bool stemSupport;
}

/// Staff position of a notehead in the extended staff geometry.
class NoteheadStaffPosition {
  NoteheadStaffPosition({
    required this.notehead,
    required this.staffIndex,
    required this.assignment,
    required this.position,
    required this.continuousPosition,
    required this.residual,
    required this.uncertainty,
    required this.reference,
    required this.requiredLedgers,
    required this.ledgerLines,
    required this.warnings,
    this.candidates = const [],
    this.recognizedStaffIndex,
  });

  factory NoteheadStaffPosition.fromJson(Map<String, dynamic> j, Map<String, dynamic>? assignment) =>
      NoteheadStaffPosition(
        notehead: j['notehead'] as String? ?? '',
        staffIndex: (j['staff_index'] as num?)?.toInt(),
        assignment: StaffAssignment.parse(j['staff_assignment'] as String?),
        position: (j['position'] as num?)?.toInt() ?? 0,
        continuousPosition: (j['position_continuous'] as num?)?.toDouble() ?? 0,
        residual: (j['residual'] as num?)?.toDouble() ?? 0,
        uncertainty: (j['uncertainty'] as num?)?.toDouble() ?? 0,
        reference: j['reference'] as String? ?? '',
        requiredLedgers: [
          for (final r in (j['required_ledgers'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
            RequiredLedger((r['position'] as num?)?.toInt() ?? 0, LedgerEvidence.parse(r['evidence'] as String?),
                r['ledger_line'] as String?, (r['y'] as num?)?.toDouble() ?? 0),
        ],
        ledgerLines: (j['ledger_lines'] as List<dynamic>? ?? const []).cast<String>(),
        warnings: (j['warnings'] as List<dynamic>? ?? const []).cast<String>(),
        recognizedStaffIndex: (assignment?['recognized_staff_index'] as num?)?.toInt(),
        candidates: [
          for (final c in (assignment?['candidates'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
            StaffCandidate(
              (c['staff_index'] as num?)?.toInt() ?? -1,
              (c['score'] as num?)?.toDouble() ?? 0,
              (c['position'] as num?)?.toInt() ?? 0,
              (c['ledgers_required'] as num?)?.toInt() ?? 0,
              (c['ledgers_found'] as num?)?.toInt() ?? 0,
              c['stem_support'] as bool? ?? false,
            ),
        ],
      );

  final String notehead;
  final int? staffIndex;
  final StaffAssignment assignment;
  final int position;
  final double continuousPosition;
  final double residual;
  final double uncertainty;

  /// "staff_lines", "ledger_line" or "extrapolated".
  final String reference;
  final List<RequiredLedger> requiredLedgers;
  final List<String> ledgerLines;
  final List<String> warnings;
  final List<StaffCandidate> candidates;
  final int? recognizedStaffIndex;

  bool get hasMissingEvidence => requiredLedgers.any((r) => r.evidence == LedgerEvidence.inferred);
}

/// One ledger line as described by navasync.ledger_lines/1.
class LedgerLineInfo {
  const LedgerLineInfo({
    required this.id,
    required this.staffIndex,
    required this.position,
    required this.continuousPosition,
    required this.residual,
    required this.evidence,
    required this.noteheads,
    required this.warnings,
  });

  factory LedgerLineInfo.fromJson(Map<String, dynamic> j) => LedgerLineInfo(
        id: j['id'] as String? ?? '',
        staffIndex: (j['staff_index'] as num?)?.toInt(),
        position: (j['position'] as num?)?.toInt() ?? 0,
        continuousPosition: (j['position_continuous'] as num?)?.toDouble() ?? 0,
        residual: (j['residual'] as num?)?.toDouble() ?? 0,
        evidence: LedgerEvidence.parse(j['evidence'] as String?),
        noteheads: (j['noteheads'] as List<dynamic>? ?? const []).cast<String>(),
        warnings: (j['warnings'] as List<dynamic>? ?? const []).cast<String>(),
      );

  final String id;
  final int? staffIndex;
  final int position;
  final double continuousPosition;
  final double residual;
  final LedgerEvidence evidence;
  final List<String> noteheads;
  final List<String> warnings;
}

/// Positional range of one staff in the extended geometry.
class ExtendedStaffInfo {
  const ExtendedStaffInfo(this.staffIndex, this.minPosition, this.maxPosition, this.observed, this.inferred,
      this.ambiguousNoteheads);
  final int staffIndex;
  final int minPosition;
  final int maxPosition;
  final List<int> observed;
  final List<int> inferred;
  final int ambiguousNoteheads;
}

/// Step 14 results of a page: the bundle {extended_staff_geometry,
/// staff_assignment, ledger_lines} as read from the engine or a project.
class LedgerGeometry {
  LedgerGeometry({required this.staves, required this.noteheads, required this.ledgerLines, required this.warnings});

  factory LedgerGeometry.fromBundle(Map<String, dynamic> b) {
    final geo = b['extended_staff_geometry'] as Map<String, dynamic>? ?? const {};
    final assignment = b['staff_assignment'] as Map<String, dynamic>? ?? const {};
    final lines = b['ledger_lines'] as Map<String, dynamic>? ?? const {};
    final byHead = <String, Map<String, dynamic>>{
      for (final a in (assignment['noteheads'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
        a['notehead'] as String? ?? '': a,
    };
    final heads = [
      for (final n in (geo['noteheads'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
        NoteheadStaffPosition.fromJson(n, byHead[n['notehead']]),
    ];
    return LedgerGeometry(
      staves: [
        for (final s in (geo['staves'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
          ExtendedStaffInfo(
            (s['staff_index'] as num?)?.toInt() ?? 0,
            (s['min_position'] as num?)?.toInt() ?? 0,
            (s['max_position'] as num?)?.toInt() ?? 8,
            (s['observed_ledger_positions'] as List<dynamic>? ?? const []).map((e) => (e as num).toInt()).toList(),
            (s['inferred_ledger_positions'] as List<dynamic>? ?? const []).map((e) => (e as num).toInt()).toList(),
            (s['ambiguous_noteheads'] as num?)?.toInt() ?? 0,
          ),
      ],
      noteheads: {for (final h in heads) h.notehead: h},
      ledgerLines: {
        for (final l in (lines['ledger_lines'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
          l['id'] as String? ?? '': LedgerLineInfo.fromJson(l),
      },
      warnings: (geo['warnings'] as List<dynamic>? ?? const []).cast<String>(),
    );
  }

  final List<ExtendedStaffInfo> staves;
  final Map<String, NoteheadStaffPosition> noteheads;
  final Map<String, LedgerLineInfo> ledgerLines;
  final List<String> warnings;

  NoteheadStaffPosition? notehead(String id) => noteheads[id];
  LedgerLineInfo? ledgerLine(String id) => ledgerLines[id];

  /// Noteheads whose staff is ambiguous.
  List<NoteheadStaffPosition> get ambiguous =>
      [for (final n in noteheads.values) if (n.assignment == StaffAssignment.ambiguous) n];

  /// Noteheads needing a ledger line that was not found.
  List<NoteheadStaffPosition> get missingEvidence => [for (final n in noteheads.values) if (n.hasMissingEvidence) n];
}

class PageRecognition {
  PageRecognition({
    required this.pageIndex,
    required this.stages,
    this.originalSize,
    this.processedSize,
    this.geometry,
    this.symbols = const [],
    this.relationships = const [],
    this.report,
    this.symbolsJson,
    this.relationshipsJson,
    this.measuresJson,
    this.signaturesJson,
    this.ledgerJson,
    this.pitchJson,
    this.restored = false,
  })  : measures = measuresJson == null ? null : MeasureSet.fromJson(measuresJson),
        signatures = signaturesJson == null ? null : signaturesFromBundle(signaturesJson),
        ledgerGeometry = ledgerJson == null ? null : LedgerGeometry.fromBundle(ledgerJson),
        pitch = pitchJson == null ? null : PitchInterpretation.fromBundle(pitchJson),
        duration = pitchJson == null ? null : DurationInterpretation.fromBundle(pitchJson) {
    for (final s in symbols) {
      _byId[s.id] = s;
    }
  }

  final int pageIndex;
  final Map<Stage, StageStatus> stages;
  final Size? originalSize;
  final Size? processedSize;
  final PageGeometry? geometry;
  final List<RecognizedSymbol> symbols;
  final List<SymbolRelationship> relationships;
  final Map<String, dynamic>? report;
  final Map<String, dynamic>? symbolsJson;
  final Map<String, dynamic>? relationshipsJson;

  /// navasync.measures/1 (stage 12) and its parsed form.
  final Map<String, dynamic>? measuresJson;
  final MeasureSet? measures;

  /// Step 13 results as read from the engine (see [signatureBundle]): key
  /// and time signatures, musical context and the signature report.
  final Map<String, dynamic>? signaturesJson;
  final SignatureRecognitionResult? signatures;

  /// Step 14 results (see [LedgerGeometry.fromBundle]): extended staff
  /// geometry, staff assignment and ledger line descriptions.
  final Map<String, dynamic>? ledgerJson;
  final LedgerGeometry? ledgerGeometry;

  /// Step 15 results (see [PitchInterpretation.fromBundle]): interpreted
  /// notes, their alternatives and the pitch report.
  final Map<String, dynamic>? pitchJson;
  final PitchInterpretation? pitch;

  /// Step 16 rests, measure rhythm and dot links (same bundle as [pitch];
  /// note durations are in [pitch]'s notes). Null before the duration stage.
  final DurationInterpretation? duration;

  /// True when this data comes from a project file rather than the engine.
  final bool restored;
  final Map<String, RecognizedSymbol> _byId = {};

  RecognizedSymbol? symbol(String id) => _byId[id];

  StageState state(Stage s) => stages[s]?.state ?? StageState.notStarted;

  List<SymbolRelationship> relationshipsOf(String id) =>
      [for (final r in relationships) if (r.from == id || r.to == id) r];

  /// Noteheads ledger line [id] is associated with.
  List<String> ledgerNoteheads(String id) =>
      [for (final r in relationships) if (r.kind == 'ledger_line_notehead' && r.from == id) r.to];

  /// Ledger lines associated with notehead [id].
  List<String> noteheadLedgers(String id) =>
      [for (final r in relationships) if (r.kind == 'ledger_line_notehead' && r.to == id) r.from];

  /// Interpretation warnings of a ledger line, computed here so that they
  /// follow corrections (and exist for restored results); the engine's
  /// geometry warnings are added when available.
  List<String> ledgerWarnings(RecognizedSymbol l) {
    final out = <String>[];
    final heads = ledgerNoteheads(l.id);
    final pos = l.attributes['position']?.round();
    if (l.staffIndex < 0 || pos == null) {
      out.add('no staff position');
    } else if (!isLedgerPosition(pos)) {
      out.add('not at a ledger position (position $pos)');
    }
    if (heads.isEmpty) out.add('no associated notehead');
    if (l.status == 'ambiguous' && !l.verified) out.add('uncertain detection');
    final alt = l.attributes['alternative_staff'];
    if (alt != null && alt >= 0 && !l.verified) out.add('could also belong to staff ${alt.round() + 1}');
    final info = ledgerGeometry?.ledgerLine(l.id);
    for (final w in info?.warnings ?? const <String>[]) {
      if (!out.contains(w)) out.add(w);
    }
    return out;
  }

  /// Notehead links of accidental [id] (firm first).
  List<SymbolRelationship> accidentalLinks(String id) => [
        for (final r in relationships)
          if (r.kind == 'accidental_notehead' && r.from == id && !r.ambiguous) r,
        for (final r in relationships)
          if (r.kind == 'accidental_notehead' && r.from == id && r.ambiguous) r,
      ];

  /// The notehead accidental [id] is firmly associated with, if any.
  String? accidentalNotehead(String id) {
    for (final r in relationships) {
      if (r.kind == 'accidental_notehead' && r.from == id && !r.ambiguous) return r.to;
    }
    return null;
  }

  /// The accidental altering notehead [id], if any.
  String? noteheadAccidental(String id) {
    for (final r in relationships) {
      if (r.kind == 'accidental_notehead' && r.to == id && !r.ambiguous) return r.from;
    }
    return null;
  }

  /// Interpretation warnings of an accidental (the engine's
  /// accidentalWarnings(), computed here so that they follow corrections and
  /// also exist for results restored from a project file).
  List<String> accidentalWarnings(RecognizedSymbol a) {
    final out = <String>[];
    final links = [for (final r in relationships) if (r.kind == 'accidental_notehead' && r.from == a.id) r];
    final ctx = AccidentalContext.of(a);
    if (accidentalSemitones(a.subtype) == null) out.add('class not determined');
    if (a.status == 'ambiguous' && !a.verified) {
      out.add(a.alternatives.isEmpty
          ? 'classification ambiguous'
          : 'classification ambiguous with ${a.alternatives.first.label}');
    }
    if (ctx == AccidentalContext.keySignature && links.isNotEmpty) {
      out.add('marked as a potential key signature accidental but associated with a notehead');
    }
    if (ctx == AccidentalContext.unknown) out.add('may belong to a key signature: context undecided');
    if (ctx != AccidentalContext.keySignature && links.isEmpty) out.add('no associated notehead');
    if (links.length > 1 || links.any((r) => r.ambiguous)) out.add('association ambiguous: several noteheads fit');
    if ((a.attributes['key_signature_score'] ?? 0) >= 0.45 && ctx == AccidentalContext.local && !a.userEdited) {
      out.add('near the start of the staff: check it is not part of the key signature');
    }
    final il = a.attributes['interline'] ?? 0;
    for (final r in links) {
      final h = symbol(r.to);
      if (h == null || il <= 0) continue;
      final gap = (h.bounds.left - a.bounds.right) / il;
      final dy = ((a.attributes['reference_y'] ?? a.center.dy) - h.center.dy).abs() / il;
      if (gap < -0.35 || gap > 6.0 || dy > 0.9) {
        out.add('associated notehead ${h.id} is not to its right at the same height');
      }
    }
    return out;
  }

  AccidentalAssociation accidentalAssociation(RecognizedSymbol acc) {
    var links = 0;
    var ambiguous = false, manual = false;
    for (final r in relationships) {
      if (r.kind != 'accidental_notehead' || r.from != acc.id) continue;
      links++;
      ambiguous = ambiguous || r.ambiguous;
      manual = manual || r.manual;
    }
    if (links == 0) {
      return AccidentalContext.of(acc) == AccidentalContext.keySignature
          ? AccidentalAssociation.keySignature
          : AccidentalAssociation.unassociated;
    }
    if (manual && links == 1) return AccidentalAssociation.manual;
    if (ambiguous || links > 1) return AccidentalAssociation.ambiguous;
    return AccidentalAssociation.associated;
  }

  /// Repeat dots linked to barline [id].
  List<String> repeatDotsOf(String id) => [
        for (final r in relationships)
          if (r.kind == 'repeat_dot_barline' && r.to == id) r.from,
      ];

  /// The barline repeat dot [id] belongs to.
  String? dotBarline(String id) {
    for (final r in relationships) {
      if (r.kind == 'repeat_dot_barline' && r.from == id) return r.to;
    }
    return null;
  }

  /// Interpretation warnings of a barline (follow corrections; computed here
  /// like [accidentalWarnings]).
  List<String> barlineWarnings(RecognizedSymbol b) {
    final out = <String>[];
    if (b.subtype == 'unknown' || !barlineTypes.contains(b.subtype)) out.add('type not determined');
    if (b.status == 'ambiguous' && !b.verified) {
      out.add(b.alternatives.isEmpty
          ? 'classification ambiguous'
          : 'classification ambiguous with ${b.alternatives.first.label}');
    }
    final dots = [for (final id in repeatDotsOf(b.id)) symbol(id)].whereType<RecognizedSymbol>().toList();
    final (wantLeft, wantRight) = barlineDotSides(b.subtype);
    final left = dots.where((d) => d.center.dx < b.center.dx).length;
    final right = dots.length - left;
    if (wantLeft && left == 0) out.add('repeat dots expected on the left are missing');
    if (wantRight && right == 0) out.add('repeat dots expected on the right are missing');
    if (!wantLeft && left > 0) out.add('repeat dots on the left do not match the type');
    if (!wantRight && right > 0) out.add('repeat dots on the right do not match the type');
    if (b.lastStaff < b.firstStaff) out.add('staff range is inverted');
    return out;
  }

  /// Symbols connected to [id] through relationships, up to [depth] hops
  /// (notehead → stem → beam/flag with the default depth of 2).
  Set<String> associated(String id, {int depth = 2}) {
    final seen = <String>{id};
    var frontier = <String>{id};
    for (var i = 0; i < depth; i++) {
      final next = <String>{};
      for (final r in relationships) {
        if (frontier.contains(r.from) && seen.add(r.to)) next.add(r.to);
        if (frontier.contains(r.to) && seen.add(r.from)) next.add(r.from);
      }
      frontier = next;
    }
    seen.remove(id);
    return seen;
  }

  List<String> get warnings => [
        for (final s in stages.values)
          for (final w in s.warnings) '${s.stage.label}: $w',
      ];

  List<String> get errors => [
        for (final s in stages.values)
          if (s.error.isNotEmpty) '${s.stage.label}: ${s.error}',
      ];
}
