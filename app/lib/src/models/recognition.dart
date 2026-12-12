// Recognition results as delivered by the engine's JSON documents
// (navasync.symbols/1, navasync.relationships/1, navasync.page/1,
// navasync.page_status/1, navasync.recognition_report/1).

import 'dart:ui';

import 'pipeline.dart';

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
  const SymbolRelationship(this.from, this.to, this.kind, this.confidence, this.ambiguous);
  factory SymbolRelationship.fromJson(Map<String, dynamic> j) => SymbolRelationship(
        j['from'] as String,
        j['to'] as String,
        j['kind'] as String? ?? '',
        (j['confidence'] as num?)?.toDouble() ?? 0,
        j['ambiguous'] as bool? ?? false,
      );
  final String from;
  final String to;
  final String kind; // notehead_stem | beam_stem | flag_stem | clef_staff
  final double confidence;
  final bool ambiguous;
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
    this.restored = false,
  }) {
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

  /// True when this data comes from a project file rather than the engine.
  final bool restored;
  final Map<String, RecognizedSymbol> _byId = {};

  RecognizedSymbol? symbol(String id) => _byId[id];

  StageState state(Stage s) => stages[s]?.state ?? StageState.notStarted;

  List<SymbolRelationship> relationshipsOf(String id) =>
      [for (final r in relationships) if (r.from == id || r.to == id) r];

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
