// Step 15: pitch interpretation as computed by the native engine
// (navasync.interpreted_notes/1 and navasync.pitch_candidates/1). No pitch
// is calculated here: these classes only read the engine's results.

import 'duration.dart';

enum PitchStatus {
  resolved('resolved'),
  ambiguous('ambiguous'),
  unresolved('unresolved');

  const PitchStatus(this.engineName);
  final String engineName;

  static PitchStatus parse(Object? v) =>
      PitchStatus.values.firstWhere((s) => s.engineName == v, orElse: () => PitchStatus.unresolved);
}

/// Where the alteration (or the whole pitch) comes from.
enum PitchSource {
  manualOverride('manual_override', 'Manual override'),
  verified('verified', 'Verified by hand'),
  localAccidental('local_accidental', 'Accidental on the note'),
  measureAccidental('measure_accidental', 'Earlier accidental in the measure'),
  keySignature('key_signature', 'Key signature'),
  natural('natural', 'Natural (no alteration applies)'),
  unknown('unknown', 'Unknown');

  const PitchSource(this.engineName, this.label);
  final String engineName;
  final String label;

  static PitchSource parse(Object? v) =>
      PitchSource.values.firstWhere((s) => s.engineName == v, orElse: () => PitchSource.unknown);
}

const List<String> kStepLetters = ['C', 'D', 'E', 'F', 'G', 'A', 'B'];

/// "#", "b", "##", "bb" or "" for an alteration; "?" when unknown.
String alterationSymbol(int? alter) => switch (alter) {
  null => '?',
  2 => '##',
  1 => '#',
  0 => '',
  -1 => 'b',
  -2 => 'bb',
  _ => '?',
};

/// Written pitch as step letter, octave and alteration (null: undetermined).
class WrittenPitch {
  const WrittenPitch(this.step, this.octave, this.alter);
  final String step;
  final int octave;
  final int? alter;

  static WrittenPitch? fromJson(Object? j) {
    if (j is! Map<String, dynamic>) return null;
    return WrittenPitch(j['step'] as String, (j['octave'] as num).toInt(), (j['alter'] as num?)?.toInt());
  }

  int get stepIndex => kStepLetters.indexOf(step);
  String get name => '$step${alterationSymbol(alter)}$octave';
}

class PitchAlternative {
  const PitchAlternative({
    required this.reason,
    required this.staffIndex,
    required this.staffPosition,
    required this.clef,
    required this.pitch,
    required this.displayName,
    required this.midi,
    required this.score,
  });

  factory PitchAlternative.fromJson(Map<String, dynamic> j) => PitchAlternative(
    reason: j['reason'] as String? ?? '',
    staffIndex: (j['staff_index'] as num?)?.toInt() ?? -1,
    staffPosition: (j['staff_position'] as num?)?.toInt() ?? 0,
    clef: j['clef'] as String?,
    pitch: WrittenPitch.fromJson(j['pitch']),
    displayName: j['display_name'] as String? ?? '',
    midi: (j['midi'] as num?)?.toInt(),
    score: (j['score'] as num?)?.toDouble() ?? 0,
  );

  /// position | staff | accidental | simultaneous_accidental | key_signature
  final String reason;
  final int staffIndex;
  final int staffPosition;
  final String? clef;
  final WrittenPitch? pitch;
  final String displayName;
  final int? midi;
  final double score;

  String get reasonLabel => switch (reason) {
    'position' => 'neighbouring staff position',
    'staff' => 'other staff',
    'accidental' => 'uncertain accidental',
    'simultaneous_accidental' => 'simultaneous accidental',
    'key_signature' => 'unknown key signature',
    _ => reason,
  };
}

class InterpretedNote {
  InterpretedNote({
    required this.id,
    required this.noteheadId,
    required this.staffIndex,
    required this.systemIndex,
    required this.staffAssignment,
    required this.measureId,
    required this.logicalMeasureIndex,
    required this.centerX,
    required this.centerY,
    required this.continuousPosition,
    required this.position,
    required this.residual,
    required this.positionUncertainty,
    required this.positionEvidence,
    required this.ledgerLines,
    required this.inferredLedgerPositions,
    required this.contextId,
    required this.clef,
    required this.clefSource,
    required this.fifths,
    required this.keySource,
    required this.pitch,
    required this.displayName,
    required this.midi,
    required this.midiStatus,
    required this.source,
    required this.accidentalId,
    required this.courtesyAccidental,
    required this.carriedFrom,
    required this.status,
    required this.manualOverride,
    required this.manuallyVerified,
    required this.automaticDisplayName,
    required this.confidence,
    required this.warnings,
    this.alternatives = const [],
    this.duration,
  });

  factory InterpretedNote.fromJson(Map<String, dynamic> j, {List<PitchAlternative> alternatives = const []}) {
    final sp = j['staff_position'] as Map<String, dynamic>?;
    final key = j['key_signature'] as Map<String, dynamic>?;
    final acc = j['accidental'] as Map<String, dynamic>?;
    // Engine form: "center": [x, y] (processed coordinates).
    final c = j['center'];
    double coord(int i, String k) => switch (c) {
      final List<dynamic> l when l.length > i => (l[i] as num).toDouble(),
      final Map<String, dynamic> m => (m[k] as num?)?.toDouble() ?? 0,
      _ => 0,
    };
    return InterpretedNote(
      id: j['id'] as String,
      noteheadId: j['source_notehead_id'] as String,
      staffIndex: (j['staff_index'] as num?)?.toInt(),
      systemIndex: (j['system_index'] as num?)?.toInt(),
      staffAssignment: j['staff_assignment'] as String? ?? 'unassigned',
      measureId: j['measure_id'] as String?,
      logicalMeasureIndex: (j['logical_measure_index'] as num?)?.toInt(),
      centerX: coord(0, 'x'),
      centerY: coord(1, 'y'),
      continuousPosition: (sp?['continuous'] as num?)?.toDouble(),
      position: (sp?['quantized'] as num?)?.toInt(),
      residual: (sp?['residual'] as num?)?.toDouble(),
      positionUncertainty: (sp?['uncertainty'] as num?)?.toDouble() ?? 1,
      positionEvidence: sp?['evidence'] as String? ?? 'none',
      ledgerLines: [for (final l in sp?['ledger_lines'] as List<dynamic>? ?? const []) l as String],
      inferredLedgerPositions: [
        for (final p in sp?['inferred_ledger_positions'] as List<dynamic>? ?? const []) (p as num).toInt(),
      ],
      contextId: j['context_id'] as String?,
      clef: j['clef'] as String?,
      clefSource: j['clef_source'] as String?,
      fifths: (key?['fifths'] as num?)?.toInt(),
      keySource: key?['source'] as String?,
      pitch: WrittenPitch.fromJson(j['pitch']),
      displayName: j['display_name'] as String? ?? 'unknown',
      midi: (j['midi'] as num?)?.toInt(),
      midiStatus: j['midi_status'] as String? ?? 'unavailable',
      source: PitchSource.parse(j['pitch_source']),
      accidentalId: acc?['id'] as String?,
      courtesyAccidental: acc?['courtesy'] as bool? ?? false,
      carriedFrom: j['accidental_carried_from'] as String?,
      status: PitchStatus.parse(j['status']),
      manualOverride: j['manual_override'] as bool? ?? false,
      manuallyVerified: j['manually_verified'] as bool? ?? false,
      automaticDisplayName: j['automatic_display_name'] as String?,
      confidence: (j['confidence'] as num?)?.toDouble() ?? 0,
      warnings: [for (final w in j['warnings'] as List<dynamic>? ?? const []) w as String],
      alternatives: alternatives,
      duration: NoteDuration.fromJson(j['duration']),
    );
  }

  final String id;
  final String noteheadId;
  final int? staffIndex;
  final int? systemIndex;
  final String staffAssignment;
  final String? measureId;
  final int? logicalMeasureIndex;
  final double centerX;
  final double centerY;
  final double? continuousPosition;
  final int? position;
  final double? residual;
  final double positionUncertainty;

  /// staff_lines | ledger_lines | staff_geometry | none
  final String positionEvidence;
  final List<String> ledgerLines;
  final List<int> inferredLedgerPositions;
  final String? contextId;
  final String? clef;
  final String? clefSource;
  final int? fifths;
  final String? keySource;
  final WrittenPitch? pitch;
  final String displayName;
  final int? midi;

  /// valid | out_of_range | unavailable
  final String midiStatus;
  final PitchSource source;
  final String? accidentalId;
  final bool courtesyAccidental;
  final String? carriedFrom;
  final PitchStatus status;
  final bool manualOverride;
  final bool manuallyVerified;
  final String? automaticDisplayName;
  final double confidence;
  final List<String> warnings;
  final List<PitchAlternative> alternatives;

  /// Step 16 duration (null until the duration stage has run).
  final NoteDuration? duration;

  bool get isManual => manualOverride || manuallyVerified;

  /// "C4 — Quarter", "F#4 — Dotted quarter" (pitch and duration are independent).
  String get pitchDurationLabel => '${status == PitchStatus.unresolved ? '?' : displayName} — ${duration?.shortLabel ?? 'duration not interpreted'}';

  /// Label drawn next to the notehead.
  String get label {
    final base = status == PitchStatus.unresolved ? '?' : displayName;
    return '$base${isManual ? '*' : ''}${status == PitchStatus.ambiguous ? '?' : ''}';
  }

  String get positionEvidenceLabel => switch (positionEvidence) {
    'staff_lines' => 'staff lines',
    'ledger_lines' => 'observed ledger lines',
    'staff_geometry' => 'staff geometry (ledger line not found)',
    _ => 'none',
  };
}

/// Step 15 results of one page: the bundle read from the engine
/// ({"interpreted_notes": ..., "pitch_candidates": ..., "pitch_report": ...}).
class PitchInterpretation {
  PitchInterpretation(this.notes, this.warnings, this.report) {
    for (final n in notes) {
      _byHead[n.noteheadId] = n;
    }
  }

  factory PitchInterpretation.fromBundle(Map<String, dynamic> bundle) {
    final alternatives = <String, List<PitchAlternative>>{};
    final cand = bundle['pitch_candidates'] as Map<String, dynamic>?;
    for (final c in (cand?['notes'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>()) {
      alternatives[c['id'] as String] = [
        for (final a in (c['alternatives'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
          PitchAlternative.fromJson(a),
      ];
    }
    final notesJson = bundle['interpreted_notes'] as Map<String, dynamic>?;
    final notes = [
      for (final n in (notesJson?['notes'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
        InterpretedNote.fromJson(n, alternatives: alternatives[n['id']] ?? const []),
    ];
    return PitchInterpretation(
      notes,
      [for (final w in notesJson?['warnings'] as List<dynamic>? ?? const []) w as String],
      bundle['pitch_report'] as Map<String, dynamic>?,
    );
  }

  final List<InterpretedNote> notes;
  final List<String> warnings;
  final Map<String, dynamic>? report;
  final Map<String, InterpretedNote> _byHead = {};

  /// The note of a notehead symbol id ("N12").
  InterpretedNote? ofNotehead(String id) => _byHead[id];

  int count(PitchStatus s) => notes.where((n) => n.status == s).length;
  int get manualCount => notes.where((n) => n.isManual).length;
  List<InterpretedNote> get uncertain => [for (final n in notes) if (n.status != PitchStatus.resolved) n];
}
