// Step 16: written durations as read from the engine (navasync.interpreted_notes/1
// "duration" objects, navasync.interpreted_rests/1, measure rhythm report,
// augmentation dots). No duration is computed here: the engine decides.

/// Exact fraction of a quarter note, as exported by the engine.
class Fraction {
  const Fraction(this.numerator, this.denominator);
  final int numerator;
  final int denominator;

  static Fraction? fromJson(Object? j) {
    if (j is! Map<String, dynamic>) return null;
    final n = (j['numerator'] as num?)?.toInt();
    final d = (j['denominator'] as num?)?.toInt();
    if (n == null || d == null || d == 0) return null;
    return Fraction(n, d);
  }

  /// "3/2", or "4" for whole numbers.
  @override
  String toString() => denominator == 1 ? '$numerator' : '$numerator/$denominator';

  /// "3/2 quarter notes".
  String get quarters => '$this quarter${numerator == denominator ? '' : 's'}';

  @override
  bool operator ==(Object other) =>
      other is Fraction && other.numerator * denominator == numerator * other.denominator;
  @override
  int get hashCode => (numerator / denominator).hashCode;
}

enum DurationStatus {
  resolved('resolved', 'Resolved'),
  ambiguous('ambiguous', 'Ambiguous'),
  unresolved('unresolved', 'Unresolved'),
  unsupported('unsupported', 'Unsupported');

  const DurationStatus(this.engineName, this.label);
  final String engineName;
  final String label;

  static DurationStatus parse(Object? s) =>
      DurationStatus.values.firstWhere((v) => v.engineName == s, orElse: () => DurationStatus.unresolved);
}

enum DurationSource {
  automatic('automatic', 'Automatic'),
  manualOverride('manual_override', 'Manual override'),
  verified('verified', 'Verified');

  const DurationSource(this.engineName, this.label);
  final String engineName;
  final String label;

  static DurationSource parse(Object? s) =>
      DurationSource.values.firstWhere((v) => v.engineName == s, orElse: () => DurationSource.automatic);
}

/// Note types in engine (MusicXML) naming, longest first, with their
/// quarter-note values (display only: the engine computes durations).
const List<(String, String, Fraction)> kNoteTypes = [
  ('breve', 'Breve', Fraction(8, 1)),
  ('whole', 'Whole', Fraction(4, 1)),
  ('half', 'Half', Fraction(2, 1)),
  ('quarter', 'Quarter', Fraction(1, 1)),
  ('eighth', 'Eighth', Fraction(1, 2)),
  ('16th', 'Sixteenth', Fraction(1, 4)),
  ('32nd', 'Thirty-second', Fraction(1, 8)),
  ('64th', 'Sixty-fourth', Fraction(1, 16)),
  ('128th', '128th', Fraction(1, 32)),
];

/// Label of an engine note type ("16th" → "Sixteenth").
String noteTypeLabel(String? type) {
  for (final t in kNoteTypes) {
    if (t.$1 == type) return t.$2;
  }
  return 'Unknown';
}

class DurationCandidate {
  const DurationCandidate({required this.type, required this.dots, required this.label, this.written, this.reason = ''});
  factory DurationCandidate.fromJson(Map<String, dynamic> j) => DurationCandidate(
    type: j['type'] as String?,
    dots: (j['dots'] as num?)?.toInt() ?? 0,
    label: j['label'] as String? ?? 'Unknown',
    written: Fraction.fromJson(j['written']),
    reason: j['reason'] as String? ?? '',
  );
  final String? type;
  final int dots;
  final String label;
  final Fraction? written;
  final String reason;
}

/// The engine's "duration" object of a note or rest.
class NoteDuration {
  const NoteDuration({
    required this.type,
    required this.label,
    required this.base,
    required this.dots,
    required this.written,
    required this.effective,
    required this.tupletActual,
    required this.tupletNormal,
    required this.fullMeasure,
    required this.multiMeasureCount,
    required this.status,
    required this.source,
    required this.manualOverride,
    required this.manuallyVerified,
    required this.automaticLabel,
    required this.stemId,
    required this.beamIds,
    required this.flagIds,
    required this.dotIds,
    required this.beamLevels,
    required this.flagLevels,
    required this.candidates,
    required this.warnings,
  });

  static NoteDuration? fromJson(Object? json) {
    if (json is! Map<String, dynamic>) return null;
    final j = json;
    final tuplet = j['tuplet'] as Map<String, dynamic>?;
    List<String> ids(String k) => [for (final v in j[k] as List<dynamic>? ?? const []) v as String];
    return NoteDuration(
      type: j['type'] as String?,
      label: j['label'] as String? ?? 'Unknown',
      base: Fraction.fromJson(j['base']),
      dots: (j['dots'] as num?)?.toInt() ?? 0,
      written: Fraction.fromJson(j['written']),
      effective: Fraction.fromJson(j['effective']),
      tupletActual: (tuplet?['actual_notes'] as num?)?.toInt(),
      tupletNormal: (tuplet?['normal_notes'] as num?)?.toInt(),
      fullMeasure: j['full_measure'] as bool? ?? false,
      multiMeasureCount: (j['multi_measure_count'] as num?)?.toInt(),
      status: DurationStatus.parse(j['status']),
      source: DurationSource.parse(j['source']),
      manualOverride: j['manual_override'] as bool? ?? false,
      manuallyVerified: j['manually_verified'] as bool? ?? false,
      automaticLabel: j['automatic_label'] as String?,
      stemId: j['source_stem_id'] as String?,
      beamIds: ids('source_beam_ids'),
      flagIds: ids('source_flag_ids'),
      dotIds: ids('augmentation_dot_ids'),
      beamLevels: (j['beam_levels'] as num?)?.toInt() ?? 0,
      flagLevels: (j['flag_levels'] as num?)?.toInt() ?? 0,
      candidates: [
        for (final c in (j['candidates'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
          DurationCandidate.fromJson(c),
      ],
      warnings: [for (final w in j['warnings'] as List<dynamic>? ?? const []) w as String],
    );
  }

  final String? type;
  final String label;
  final Fraction? base;
  final int dots;
  final Fraction? written;
  final Fraction? effective;
  final int? tupletActual;
  final int? tupletNormal;
  final bool fullMeasure;
  final int? multiMeasureCount;
  final DurationStatus status;
  final DurationSource source;
  final bool manualOverride;
  final bool manuallyVerified;
  final String? automaticLabel;
  final String? stemId;
  final List<String> beamIds;
  final List<String> flagIds;
  final List<String> dotIds;
  final int beamLevels;
  final int flagLevels;
  final List<DurationCandidate> candidates;
  final List<String> warnings;

  bool get isManual => manualOverride || manuallyVerified;
  bool get hasTuplet => tupletActual != null && tupletNormal != null;

  /// Short label with markers: "*" manual, "?" uncertain.
  String get shortLabel {
    final base = multiMeasureCount != null
        ? '$multiMeasureCount measures'
        : fullMeasure
            ? 'Full measure'
            : (status == DurationStatus.unresolved || status == DurationStatus.unsupported) && type == null
                ? '?'
                : label;
    final tuplet = hasTuplet ? ' ($tupletActual:$tupletNormal)' : '';
    final uncertain = status != DurationStatus.resolved && !isManual && base != '?';
    return '$base$tuplet${isManual ? '*' : ''}${uncertain ? '?' : ''}';
  }
}

/// A rest of navasync.interpreted_rests/1.
class InterpretedRest {
  const InterpretedRest({
    required this.id,
    required this.restId,
    required this.staffIndex,
    required this.measureId,
    required this.restClass,
    required this.left,
    required this.top,
    required this.width,
    required this.height,
    required this.timeSignature,
    required this.duration,
  });

  factory InterpretedRest.fromJson(Map<String, dynamic> j) {
    final b = j['bounds'] as Map<String, dynamic>? ?? const {};
    final ts = j['time_signature'] as Map<String, dynamic>?;
    double v(String k) => (b[k] as num?)?.toDouble() ?? 0;
    return InterpretedRest(
      id: j['id'] as String,
      restId: j['source_rest_id'] as String,
      staffIndex: (j['staff_index'] as num?)?.toInt(),
      measureId: j['measure_id'] as String?,
      restClass: j['rest_class'] as String? ?? 'unknown',
      left: v('x'),
      top: v('y'),
      width: v('width'),
      height: v('height'),
      timeSignature: ts == null ? null : '${ts['numerator']}/${ts['denominator']}',
      duration: NoteDuration.fromJson(j['duration']),
    );
  }

  final String id;
  final String restId;
  final int? staffIndex;
  final String? measureId;
  final String restClass;
  final double left, top, width, height;
  final String? timeSignature;
  final NoteDuration? duration;

  /// "Rest — Half".
  String get label => 'Rest — ${duration?.shortLabel ?? '?'}';
}

/// One staff of one measure of navasync.measure_rhythm_report/1.
class MeasureRhythm {
  const MeasureRhythm({
    required this.measureId,
    required this.logicalIndex,
    required this.staffIndex,
    required this.timeSignature,
    required this.capacity,
    required this.total,
    required this.status,
    required this.possiblePickup,
    required this.warnings,
  });

  factory MeasureRhythm.fromJson(Map<String, dynamic> j) {
    final ts = j['time_signature'] as Map<String, dynamic>?;
    return MeasureRhythm(
      measureId: j['measure_id'] as String? ?? '',
      logicalIndex: (j['logical_index'] as num?)?.toInt() ?? 0,
      staffIndex: (j['staff_index'] as num?)?.toInt() ?? -1,
      timeSignature: ts == null ? null : '${ts['numerator']}/${ts['denominator']}',
      capacity: Fraction.fromJson(j['capacity']),
      total: Fraction.fromJson(j['total']),
      status: j['status'] as String? ?? 'unknown',
      possiblePickup: j['possible_pickup'] as bool? ?? false,
      warnings: [for (final w in j['warnings'] as List<dynamic>? ?? const []) w as String],
    );
  }

  final String measureId;
  final int logicalIndex;
  final int staffIndex;
  final String? timeSignature;
  final Fraction? capacity;
  final Fraction? total;
  final String status;
  final bool possiblePickup;
  final List<String> warnings;

  bool get isIssue => status == 'incomplete' || status == 'overfilled' || status == 'unresolved_events' ||
      status == 'unknown_meter';
}

/// Step 16 part of a page bundle: rests, measure rhythm, dot links.
class DurationInterpretation {
  DurationInterpretation(this.rests, this.measures, this.dotTargets, this.report) {
    for (final r in rests) {
      _byRest[r.restId] = r;
    }
  }

  /// Null when the bundle has no Step 16 data (duration stage not run).
  static DurationInterpretation? fromBundle(Map<String, dynamic> bundle) {
    final restsJson = bundle['interpreted_rests'] as Map<String, dynamic>?;
    if (restsJson == null) return null;
    final rhythm = bundle['measure_rhythm'] as Map<String, dynamic>?;
    final dots = bundle['augmentation_dots'] as Map<String, dynamic>?;
    final targets = <String, List<String>>{};
    for (final d in (dots?['dots'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>()) {
      targets[d['id'] as String] = [
        for (final t in (d['targets'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>()) t['id'] as String,
      ];
    }
    return DurationInterpretation(
      [
        for (final r in (restsJson['rests'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
          InterpretedRest.fromJson(r),
      ],
      [
        for (final m in (rhythm?['measures'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
          MeasureRhythm.fromJson(m),
      ],
      targets,
      bundle['duration_report'] as Map<String, dynamic>?,
    );
  }

  final List<InterpretedRest> rests;
  final List<MeasureRhythm> measures;

  /// Augmentation dot id → note/rest symbol ids it is linked to.
  final Map<String, List<String>> dotTargets;
  final Map<String, dynamic>? report;
  final Map<String, InterpretedRest> _byRest = {};

  InterpretedRest? ofRest(String id) => _byRest[id];
  List<MeasureRhythm> get issues => [for (final m in measures) if (m.isIssue) m];
}

// --- navasync.musical_data/1 (preparation for step 16.5) ---------------------------

/// One note or rest of a staff-measure, in graphical (left-to-right) order.
/// Graphical order is not an onset; no voice or chord is implied.
class MusicalEvent {
  const MusicalEvent({
    required this.kind,
    required this.id,
    required this.sourceId,
    required this.graphicalOrder,
    required this.x,
    required this.step,
    required this.octave,
    required this.alter,
    required this.midi,
    required this.pitchStatus,
    required this.stemId,
    required this.duration,
  });

  factory MusicalEvent.fromJson(Map<String, dynamic> j) {
    final p = j['pitch'] as Map<String, dynamic>?;
    return MusicalEvent(
      kind: j['kind'] as String? ?? 'note',
      id: j['id'] as String? ?? '',
      sourceId: j['source_id'] as String? ?? '',
      graphicalOrder: (j['graphical_order'] as num?)?.toInt() ?? 0,
      x: (j['x'] as num?)?.toDouble() ?? 0,
      step: p?['step'] as String?,
      octave: (p?['octave'] as num?)?.toInt(),
      alter: (p?['alter'] as num?)?.toInt(),
      midi: (j['midi'] as num?)?.toInt(),
      pitchStatus: j['pitch_status'] as String?,
      stemId: j['stem_id'] as String?,
      duration: NoteDuration.fromJson(j['duration']),
    );
  }

  final String kind; // "note" | "rest"
  final String id;
  final String sourceId;
  final int graphicalOrder;
  final double x;
  final String? step;
  final int? octave;
  final int? alter;
  final int? midi;
  final String? pitchStatus;
  final String? stemId;
  final NoteDuration? duration;

  bool get isRest => kind == 'rest';
}

class MusicalMeasure {
  const MusicalMeasure({
    required this.measureId,
    required this.logicalIndex,
    required this.possiblePickup,
    required this.clef,
    required this.keyFifths,
    required this.timeSignature,
    required this.capacity,
    required this.events,
  });

  factory MusicalMeasure.fromJson(Map<String, dynamic> j) {
    final ts = j['time_signature'] as Map<String, dynamic>?;
    return MusicalMeasure(
      measureId: j['measure_id'] as String? ?? '',
      logicalIndex: (j['logical_index'] as num?)?.toInt() ?? 0,
      possiblePickup: j['possible_pickup'] as bool? ?? false,
      clef: j['clef'] as String?,
      keyFifths: (j['key_fifths'] as num?)?.toInt(),
      timeSignature: ts == null ? null : '${ts['numerator']}/${ts['denominator']}',
      capacity: Fraction.fromJson(ts?['capacity']),
      events: [
        for (final e in (j['events'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
          MusicalEvent.fromJson(e),
      ],
    );
  }

  final String measureId;
  final int logicalIndex;
  final bool possiblePickup;
  final String? clef;
  final int? keyFifths;
  final String? timeSignature;
  final Fraction? capacity;
  final List<MusicalEvent> events;
}

/// navasync.musical_data/1 of one page: systems → staves → measures with
/// their effective clef, key and meter and the events in graphical order.
class MusicalData {
  const MusicalData(this.pageIndex, this.staves, this.unmeasured, this.warnings);

  static MusicalData? fromJson(Map<String, dynamic>? j) {
    if (j == null || j['format'] != 'navasync.musical_data/1') return null;
    final staves = <(int, int, List<MusicalMeasure>)>[];
    for (final sys in (j['systems'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>()) {
      for (final st in (sys['staves'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>()) {
        staves.add((
          (sys['system_index'] as num?)?.toInt() ?? 0,
          (st['staff_index'] as num?)?.toInt() ?? 0,
          [
            for (final m in (st['measures'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
              MusicalMeasure.fromJson(m),
          ],
        ));
      }
    }
    return MusicalData(
      (j['page_index'] as num?)?.toInt() ?? 0,
      staves,
      [for (final u in j['unmeasured_events'] as List<dynamic>? ?? const []) u as String],
      [for (final w in j['warnings'] as List<dynamic>? ?? const []) w as String],
    );
  }

  final int pageIndex;

  /// (system index, staff index, measures).
  final List<(int, int, List<MusicalMeasure>)> staves;

  /// Notes / rests outside any measure (kept, not dropped).
  final List<String> unmeasured;
  final List<String> warnings;
}
