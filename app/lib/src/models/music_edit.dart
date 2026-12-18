// Step 16.6: musical editing of the digital score — the Dart side of the
// engine's navasync.music_events/1 and navasync.music_edit/1 documents,
// request builders and the pure geometry / pitch arithmetic the editor uses
// for snapping and for the ghost note. The engine stays authoritative: it
// validates every request and computes the resulting music.

import 'dart:math' as math;

/// How an event came to be: recognised, recognised then corrected, or
/// inserted in the digital score (no image evidence).
enum EventProvenance {
  automatic,
  corrected,
  inserted;

  static EventProvenance parse(String? s) => switch (s) {
    'corrected' => corrected,
    'inserted' => inserted,
    _ => automatic,
  };

  String get label => switch (this) {
    automatic => 'Automatic',
    corrected => 'Corrected',
    inserted => 'Inserted',
  };
}

/// Engine duration type names (MusicXML `type` spelling).
const List<String> kDurationTypes = [
  'breve',
  'whole',
  'half',
  'quarter',
  'eighth',
  '16th',
  '32nd',
  '64th',
];

String durationTypeLabel(String type) => switch (type) {
  'breve' => 'Breve',
  'whole' => 'Whole',
  'half' => 'Half',
  'quarter' => 'Quarter',
  'eighth' => 'Eighth',
  '16th' => 'Sixteenth',
  '32nd' => '32nd',
  '64th' => '64th',
  _ => type,
};

/// Accidental choices of the editor; [context] means "no explicit
/// accidental: use the key signature and the measure".
enum AccidentalChoice {
  context('none', 'None (use context)', null),
  natural('natural', 'Natural', 0),
  sharp('sharp', 'Sharp', 1),
  flat('flat', 'Flat', -1),
  doubleSharp('double_sharp', 'Double sharp', 2),
  doubleFlat('double_flat', 'Double flat', -2);

  const AccidentalChoice(this.engineName, this.label, this.alter);
  final String engineName;
  final String label;
  final int? alter;

  static AccidentalChoice? ofWritten(int? written) {
    if (written == null) return null;
    for (final a in values) {
      if (a.alter == written) return a;
    }
    return null;
  }
}

/// One note or rest as the engine lists it (navasync.music_events/1).
class EditableEvent {
  const EditableEvent({
    required this.id,
    required this.kind,
    required this.provenance,
    required this.staffIndex,
    required this.measureId,
    required this.measureIndex,
    required this.order,
    this.verified = false,
    this.clef,
    this.fifths,
    this.meter,
    this.step,
    this.octave,
    this.alter,
    this.name = '',
    this.midi,
    this.writtenAccidental,
    this.position,
    this.type,
    this.dots = 0,
    this.tupletActual,
    this.tupletNormal,
    this.written,
    this.effective,
    this.fullMeasure = false,
    this.pitchStatus = '',
    this.durationStatus = '',
    this.warnings = const [],
    this.voice,
    this.onset,
    this.eventId,
    this.chordId,
    this.chordMembers = const [],
    this.chordSource = '',
    this.chordConfidence = 0,
    this.voiceSource = '',
    this.voiceConfidence = 0,
    this.voiceAmbiguous = false,
    this.manualVoice = false,
    this.stemDirection = 0,
  });

  factory EditableEvent.fromJson(Map<String, dynamic> j) {
    final t = j['tuplet'] as Map<String, dynamic>?;
    return EditableEvent(
      id: j['id'] as String? ?? '',
      kind: j['kind'] as String? ?? 'note',
      provenance: EventProvenance.parse(j['provenance'] as String?),
      staffIndex: (j['staff_index'] as num?)?.toInt() ?? -1,
      measureId: j['measure_id'] as String? ?? '',
      measureIndex: (j['measure_index'] as num?)?.toInt() ?? 0,
      order: (j['order'] as num?)?.toDouble() ?? 0,
      verified: j['verified'] as bool? ?? false,
      clef: j['clef'] as String?,
      fifths: (j['fifths'] as num?)?.toInt(),
      meter: j['meter'] as String?,
      step: j['step'] as String?,
      octave: (j['octave'] as num?)?.toInt(),
      alter: (j['alter'] as num?)?.toInt(),
      name: j['name'] as String? ?? '',
      midi: (j['midi'] as num?)?.toInt(),
      writtenAccidental: (j['written_accidental'] as num?)?.toInt(),
      position: (j['position'] as num?)?.toInt(),
      type: j['type'] as String?,
      dots: (j['dots'] as num?)?.toInt() ?? 0,
      tupletActual: (t?['actual'] as num?)?.toInt(),
      tupletNormal: (t?['normal'] as num?)?.toInt(),
      written: j['written'] as String?,
      effective: j['effective'] as String?,
      fullMeasure: j['full_measure'] as bool? ?? false,
      pitchStatus: j['pitch_status'] as String? ?? '',
      durationStatus: j['duration_status'] as String? ?? '',
      warnings: [
        for (final w in j['warnings'] as List<dynamic>? ?? const [])
          w.toString(),
      ],
      voice: (j['voice'] as num?)?.toInt(),
      onset: j['onset'] as String?,
      eventId: j['event_id'] as String?,
      chordId: j['chord_id'] as String?,
      chordMembers: [
        for (final m in j['chord_members'] as List<dynamic>? ?? const [])
          m.toString(),
      ],
      chordSource: j['chord_source'] as String? ?? '',
      chordConfidence: (j['chord_confidence'] as num?)?.toDouble() ?? 0,
      voiceSource: j['voice_source'] as String? ?? '',
      voiceConfidence: (j['voice_confidence'] as num?)?.toDouble() ?? 0,
      voiceAmbiguous: j['voice_ambiguous'] as bool? ?? false,
      manualVoice: j['manual_voice'] as bool? ?? false,
      stemDirection: (j['stem_direction'] as num?)?.toInt() ?? 0,
    );
  }

  final String id;
  final String kind; // note | rest
  final EventProvenance provenance;
  final int staffIndex;
  final String measureId;
  final int measureIndex;
  final double order; // graphical x on the processed page (orders events)
  final bool verified;
  final String? clef;
  final int? fifths;
  final String? meter;
  final String? step;
  final int? octave;
  final int? alter;
  final String name;
  final int? midi;
  final int? writtenAccidental;
  final int? position; // staff position of the pitch (bottom line 0)
  final String? type;
  final int dots;
  final int? tupletActual;
  final int? tupletNormal;
  final String? written;

  /// Effective quarter-note duration, including recognized tuplets.
  final String? effective;
  final bool fullMeasure;
  final String pitchStatus;
  final String durationStatus;
  final List<String> warnings;

  // Step 17: rhythmic event (engine reconstruction).
  /// Voice (1, 2, ...); null when the event has no measure.
  final int? voice;

  /// Onset from the measure start in quarter notes ("3/2"); null: unknown.
  final String? onset;

  /// The rhythmic event (chord or single note/rest) holding this one.
  final String? eventId;

  /// Set for members of a chord (2+ notes); the same for all members.
  final String? chordId;

  /// Ids of every member of the chord (this one included).
  final List<String> chordMembers;

  /// stem | manual | alignment ('' for a single note).
  final String chordSource;
  final double chordConfidence;

  /// single | stem | beam | pitch | rest_position | overlap | manual
  final String voiceSource;
  final double voiceConfidence;
  final bool voiceAmbiguous;

  /// The user chose the voice.
  final bool manualVoice;

  /// +1 up, -1 down, 0 none.
  final int stemDirection;

  bool get isChord => chordId != null && chordMembers.length >= 2;

  /// The onset as a number of quarter notes (for display and ordering).
  double? get onsetValue {
    final o = onset;
    if (o == null) return null;
    final parts = o.split('/');
    final n = num.tryParse(parts[0]);
    final d = parts.length > 1 ? num.tryParse(parts[1]) : 1;
    if (n == null || d == null || d == 0) return null;
    return n / d;
  }

  bool get isNote => kind == 'note';
  bool get isRest => kind == 'rest';
  bool get hasPitch => step != null && octave != null;
  bool get unresolved =>
      pitchStatus == 'unresolved' || durationStatus == 'unresolved';
  String? get tuplet => tupletActual != null && tupletNormal != null
      ? '$tupletActual:$tupletNormal'
      : null;

  String get durationLabel {
    if (type == null) return 'Unknown';
    final d = switch (dots) {
      0 => '',
      1 => 'dotted',
      2 => 'double dotted',
      _ => '$dots dots',
    };
    return '${durationTypeLabel(type!)}${d.isEmpty ? '' : ' ($d)'}${tuplet != null ? ', tuplet $tuplet' : ''}';
  }
}

/// Parses navasync.music_events/1.
List<EditableEvent> parseMusicEvents(Map<String, dynamic>? doc) => [
  for (final e
      in (doc?['events'] as List<dynamic>? ?? const [])
          .cast<Map<String, dynamic>>())
    EditableEvent.fromJson(e),
];

/// Result of an accepted edit (navasync.music_edit/1).
class MusicEditResult {
  const MusicEditResult(
    this.label,
    this.created,
    this.changed,
    this.deleted,
    this.warnings, {
    this.diagnostics = const [],
    this.clipboard,
  });

  factory MusicEditResult.fromJson(Map<String, dynamic> j) {
    List<String> l(String k) => [
      for (final x in j[k] as List<dynamic>? ?? const []) x.toString(),
    ];
    return MusicEditResult(
      j['label'] as String? ?? '',
      l('created'),
      l('changed'),
      l('deleted'),
      l('warnings'),
      diagnostics: MeasureDiagnostic.parse(j['diagnostics']),
      clipboard: MusicClipboard.fromJson(j['clipboard']),
    );
  }

  final String label;
  final List<String> created, changed, deleted, warnings;
  final List<MeasureDiagnostic> diagnostics;
  final MusicClipboard? clipboard;
}

/// Builders of the engine's music edit requests (navasync_c.h).
abstract final class MusicEditRequests {
  static Map<String, dynamic> list() => {'op': 'list'};

  static Map<String, dynamic> insertNote({
    required int staff,
    required String measureId,
    required int position,
    required String type,
    int dots = 0,
    AccidentalChoice accidental = AccidentalChoice.context,
    String? after,
    String? before,
    int? voice,
  }) => {
    'op': 'insert_note',
    'staff': staff,
    'measure_id': measureId,
    'position': position,
    'type': type,
    'dots': dots,
    'accidental': accidental.engineName,
    'after': ?after,
    'before': ?before,
    'voice': ?voice,
  };

  static Map<String, dynamic> insertRest({
    required int staff,
    required String measureId,
    required String type,
    int dots = 0,
    bool fullMeasure = false,
    String? after,
    String? before,
    int? voice,
  }) => {
    'voice': ?voice,
    'op': 'insert_rest',
    'staff': staff,
    'measure_id': measureId,
    'type': fullMeasure ? 'whole' : type,
    'dots': fullMeasure ? 0 : dots,
    if (fullMeasure) 'full_measure': true,
    'after': ?after,
    'before': ?before,
  };

  static Map<String, dynamic> delete(Iterable<String> ids) => {
    'op': 'delete',
    'events': ids.toList(),
  };

  static Map<String, dynamic> moveDiatonic(
    Iterable<String> ids,
    int steps, {
    bool keepAccidental = false,
  }) => {
    'op': 'move',
    'events': ids.toList(),
    'diatonic': steps,
    'accidental_policy': keepAccidental ? 'keep' : 'context',
  };

  static Map<String, dynamic> moveSemitones(
    Iterable<String> ids,
    int semitones,
  ) => {'op': 'move', 'events': ids.toList(), 'semitones': semitones};

  static Map<String, dynamic> moveOctaves(Iterable<String> ids, int octaves) =>
      {'op': 'move', 'events': ids.toList(), 'octaves': octaves};

  static Map<String, dynamic> setPitch(
    Iterable<String> ids,
    String step,
    int octave,
    AccidentalChoice accidental,
  ) => {
    'op': 'set_pitch',
    'events': ids.toList(),
    'step': step,
    'octave': octave,
    'accidental': accidental.engineName,
  };

  static Map<String, dynamic> setAccidental(
    Iterable<String> ids,
    AccidentalChoice accidental,
  ) => {
    'op': 'set_accidental',
    'events': ids.toList(),
    'accidental': accidental.engineName,
  };

  /// Changes only what is given (type, dots, tuplet; [clearTuplet] removes it).
  static Map<String, dynamic> setDuration(
    Iterable<String> ids, {
    String? type,
    int? dots,
    int? tupletActual,
    int? tupletNormal,
    bool clearTuplet = false,
  }) => {
    'op': 'set_duration',
    'events': ids.toList(),
    'type': ?type,
    'dots': ?dots,
    if (clearTuplet) 'tuplet': null,
    if (!clearTuplet && tupletActual != null && tupletNormal != null)
      'tuplet': {'actual': tupletActual, 'normal': tupletNormal},
  };

  static Map<String, dynamic> replaceWithRest(
    String id, {
    String? type,
    int? dots,
  }) => {
    'op': 'replace',
    'event': id,
    'with': {'kind': 'rest', 'type': ?type, 'dots': ?dots},
  };

  static Map<String, dynamic> replaceWithNote(
    String id, {
    required int position,
    String? type,
    int? dots,
    AccidentalChoice accidental = AccidentalChoice.context,
  }) => {
    'op': 'replace',
    'event': id,
    'with': {
      'kind': 'note',
      'position': position,
      'accidental': accidental.engineName,
      'type': ?type,
      'dots': ?dots,
    },
  };

  // --- Step 17: chords and voices ---

  /// A new note at [position] in the chord of note [event] (same onset and duration).
  static Map<String, dynamic> addToChord(
    String event,
    int position, {
    AccidentalChoice accidental = AccidentalChoice.context,
  }) => {
    'op': 'add_to_chord',
    'event': event,
    'position': position,
    'accidental': accidental.engineName,
  };

  /// Merges notes of one staff and measure with one duration into a chord.
  static Map<String, dynamic> makeChord(Iterable<String> ids) => {
    'op': 'make_chord',
    'events': ids.toList(),
  };

  /// Takes notes out of their chord, optionally into [voice].
  static Map<String, dynamic> separateFromChord(
    Iterable<String> ids, {
    int? voice,
  }) => {'op': 'separate_from_chord', 'events': ids.toList(), 'voice': ?voice};

  /// Moves notes (whole chords), and rests to [voice]; null: automatic voice.
  static Map<String, dynamic> setVoice(Iterable<String> ids, int? voice) => {
    'op': 'set_voice',
    'events': ids.toList(),
    'voice': voice,
  };

  static Map<String, dynamic> verify(Iterable<String> ids) => {
    'op': 'verify',
    'events': ids.toList(),
  };
  static Map<String, dynamic> restore(Iterable<String> ids) => {
    'op': 'restore',
    'events': ids.toList(),
  };
  static Map<String, dynamic> resetEdits() => {
    'op': 'reset_edits',
    'confirm': true,
  };

  static Map<String, dynamic> validateOnly(Map<String, dynamic> request) => {
    ...request,
    'validate_only': true,
  };
}

// --- pitch arithmetic (display only; the engine computes the real result) ---

const String _letters = 'CDEFGAB';

/// Diatonic index (octave * 7 + step) of a clef's bottom staff line, as the
/// engine (pitch.hpp clefBottomLineIndex): treble E4, bass G2, alto F3,
/// tenor D3; null for unknown clefs.
int? clefBottomLine(String? clef) => switch (clef) {
  'treble' => 4 * 7 + 2,
  'bass' => 2 * 7 + 4,
  'alto' => 3 * 7 + 3,
  'tenor' => 3 * 7 + 1,
  _ => null,
};

int _floorDiv(int a, int b) => (a / b).floor();

/// Pitch name (e.g. "F#5") at a staff [position] under [clef]; null when the
/// clef is unknown. [alter] is shown when given.
String? pitchNameAt(String? clef, int position, {int? alter}) {
  final bottom = clefBottomLine(clef);
  if (bottom == null) return null;
  final idx = bottom + position;
  final step = _letters[idx - 7 * _floorDiv(idx, 7)];
  return '$step${alterSign(alter ?? 0)}${_floorDiv(idx, 7)}';
}

String alterSign(int alter) => switch (alter) {
  2 => '##',
  1 => '#',
  -1 => 'b',
  -2 => 'bb',
  _ => '',
};

/// Staff position of a pitch under a clef (bottom line 0).
int? positionOfPitch(String? clef, String step, int octave) {
  final bottom = clefBottomLine(clef);
  final s = _letters.indexOf(step);
  if (bottom == null || s < 0) return null;
  return octave * 7 + s - bottom;
}

/// Ledger-line positions needed to show a note at [position] (lines below
/// the staff are -2, -4, ...; above, 10, 12, ...).
List<int> ledgerPositions(int position) => [
  for (var p = -2; p >= position; p -= 2) p,
  for (var p = 10; p <= position; p += 2) p,
];

/// Staff positions the editor allows (five ledger lines each way).
const int kMinEditPosition = -12;
const int kMaxEditPosition = 20;

// --- staff geometry from the rendered SVG ---

/// One rendered staff of one rendered measure: its line ordinates and its
/// horizontal extent, in SVG page units, and the native staff and measure it
/// shows (from the preview's source map).
class StaffSlot {
  const StaffSlot({
    required this.lineYs,
    required this.left,
    required this.right,
    required this.renderedPage,
    required this.sourcePage,
    required this.staffIndex,
    required this.measureId,
    required this.musicXmlMeasureId,
  });

  final List<double> lineYs; // top to bottom
  final double left, right;
  final int renderedPage; // 1-based
  final int sourcePage; // scanned page
  final int staffIndex;
  final String measureId;
  final String musicXmlMeasureId;

  double get top => lineYs.first;
  double get bottom => lineYs.last;

  /// Half the distance between staff lines: one diatonic step.
  double get halfSpace =>
      lineYs.length < 2 ? 0 : (bottom - top) / (lineYs.length - 1) / 2;

  /// Nearest staff position at ordinate [y] (bottom line 0, top line 8).
  int positionAt(double y) =>
      halfSpace <= 0 ? 0 : ((bottom - y) / halfSpace).round();

  double yForPosition(int position) => bottom - position * halfSpace;

  bool containsX(double x) => x >= left && x <= right;

  /// Vertical distance from [y] to the staff (0 inside it).
  double distanceY(double y) =>
      y < top ? top - y : (y > bottom ? y - bottom : 0);
}

/// The slot under (x, y) on [renderedPage]: the staff whose measure contains
/// x and whose lines are nearest to y, within [reach] half-spaces (ledger
/// space); null elsewhere.
StaffSlot? slotAt(
  List<StaffSlot> slots,
  int renderedPage,
  double x,
  double y, {
  double reach = 8,
}) {
  StaffSlot? best;
  var bestD = double.infinity;
  for (final s in slots) {
    if (s.renderedPage != renderedPage || !s.containsX(x)) continue;
    final d = s.distanceY(y);
    if (d <= reach * s.halfSpace && d < bestD) {
      best = s;
      bestD = d;
    }
  }
  return best;
}

/// Number of diatonic steps of a vertical drag by [dy] (SVG units, down
/// positive) on a staff with [halfSpace].
int dragSteps(double dy, double halfSpace) =>
    halfSpace <= 0 ? 0 : (-dy / halfSpace).round();

/// Where to insert at x in a staff-measure: after the last event left of x
/// (or before the first one); [orderedXs] are (event id, rendered x) pairs.
({String? after, String? before}) insertionAnchor(
  List<(String, double)> orderedXs,
  double x,
) {
  if (orderedXs.isEmpty) return (after: null, before: null);
  final sorted = [...orderedXs]..sort((a, b) => a.$2.compareTo(b.$2));
  String? after;
  for (final e in sorted) {
    if (e.$2 <= x) after = e.$1;
  }
  if (after != null) return (after: after, before: null);
  return (after: null, before: sorted.first.$1);
}

/// Clamp helper used by keyboard editing.
int clampPosition(int p) =>
    math.max(kMinEditPosition, math.min(kMaxEditPosition, p));

// --- Step 16.7: musical clipboard ---------------------------------------------

/// Paste modes: insert at a destination (default) or replace explicitly
/// selected events.
enum PasteMode {
  insert('Insert'),
  replace('Replace');

  const PasteMode(this.label);
  final String label;
}

/// The structured musical clipboard (navasync.music_clipboard/1 from the
/// engine). It holds pitches, durations, chord groups and relative measure /
/// staff placement — never ids, image boxes or recognition confidences.
class MusicClipboard {
  const MusicClipboard(this.payload);

  /// Null when [j] is not a clipboard document.
  static MusicClipboard? fromJson(Object? j) =>
      j is Map<String, dynamic> &&
          j['format'] == 'navasync.music_clipboard/1' &&
          j['events'] is List
      ? MusicClipboard(j)
      : null;

  final Map<String, dynamic> payload;

  List<Map<String, dynamic>> get events =>
      (payload['events'] as List<dynamic>).cast<Map<String, dynamic>>();
  int get notes => events.where((e) => e['kind'] == 'note').length;
  int get rests => events.where((e) => e['kind'] == 'rest').length;
  int get measures => {for (final e in events) e['measure_index']}.length;
  int get staves => {for (final e in events) e['staff_in_system']}.length;
  bool get isEmpty => events.isEmpty;

  /// "3 notes, 1 rest in 2 measures".
  String get summary {
    String n(int v, String w) => '$v $w${v == 1 ? '' : 's'}';
    final parts = [
      if (notes > 0) n(notes, 'note'),
      if (rests > 0) n(rests, 'rest'),
    ];
    return '${parts.join(', ')}${measures > 1 ? ' in ${n(measures, 'measure')}' : ''}'
        '${staves > 1 ? ' on ${n(staves, 'staff')}'.replaceAll('staffs', 'staves') : ''}';
  }

  /// Adds the events of [other] (e.g. copied from another scanned page): the
  /// engine orders events by measure, page and position.
  MusicClipboard merge(MusicClipboard other) => MusicClipboard({
    ...payload,
    'events': [...events, ...other.events],
  });
}

extension ClipboardRequests on MusicClipboard {
  Map<String, dynamic> pasteRequest({
    required PasteMode mode,
    int? staff,
    String? measureId,
    String? after,
    String? before,
    String? position,
    List<String> replace = const [],
    ({String step, int octave, int alter})? atPitch,
    bool validateOnly = false,
  }) => {
    'op': 'paste',
    'mode': mode.name,
    'clipboard': payload,
    if (mode == PasteMode.replace) 'replace': replace,
    if (mode == PasteMode.insert)
      'destination': {
        'staff': staff,
        'measure_id': measureId,
        'after': ?after,
        'before': ?before,
        'position': ?position,
      },
    if (atPitch != null)
      'at_pitch': {
        'step': atPitch.step,
        'octave': atPitch.octave,
        'alter': atPitch.alter,
      },
    if (validateOnly) 'validate_only': true,
  };
}

/// Builders of the clipboard requests that read the selection.
abstract final class ClipboardOps {
  static Map<String, dynamic> copy(Iterable<String> ids) => {
    'op': 'copy',
    'events': ids.toList(),
  };
  static Map<String, dynamic> cut(Iterable<String> ids) => {
    'op': 'cut',
    'events': ids.toList(),
  };
  static Map<String, dynamic> duplicate(Iterable<String> ids) => {
    'op': 'duplicate',
    'events': ids.toList(),
  };
}

/// One affected staff-measure after a paste (diagnostics; nothing is fixed
/// automatically).
class MeasureDiagnostic {
  const MeasureDiagnostic(
    this.measureId,
    this.staffIndex,
    this.measureIndex,
    this.status,
    this.message,
  );

  static List<MeasureDiagnostic> parse(Object? j) => [
    for (final d
        in (j as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
      MeasureDiagnostic(
        d['measure_id'] as String? ?? '',
        (d['staff_index'] as num?)?.toInt() ?? -1,
        (d['measure_index'] as num?)?.toInt() ?? 0,
        d['status'] as String? ?? '',
        d['message'] as String? ?? '',
      ),
  ];

  final String measureId;
  final int staffIndex;
  final int measureIndex;
  final String status;
  final String message;

  bool get isProblem => message.isNotEmpty;
}

// --- Step 17: voice and chord selection (pure) ---

/// Voices offered by the editor (the engine accepts more; see kMaxVoiceNumber).
const int kEditorVoiceCount = 4;

/// The voice filter of the editing toolbar: null = All Voices.
String voiceFilterLabel(int? voice) =>
    voice == null ? 'All Voices' : 'Voice $voice';

/// [ids] extended with every member of their chords.
List<String> expandToChords(Iterable<String> ids, List<EditableEvent> events) {
  final byId = {for (final e in events) e.id: e};
  final out = <String>[];
  final seen = <String>{};
  for (final id in ids) {
    final e = byId[id];
    final members = e != null && e.isChord ? e.chordMembers : [id];
    for (final m in members) {
      if (seen.add(m)) out.add(m);
    }
  }
  return out;
}

/// Events of [voice] (all voices when null), optionally limited to one
/// staff and measure, in score order.
List<String> eventsOfVoice(
  List<EditableEvent> events,
  int? voice, {
  int? staff,
  String? measureId,
}) => [
  for (final e in events)
    if ((voice == null || e.voice == voice) &&
        (staff == null || e.staffIndex == staff) &&
        (measureId == null || e.measureId == measureId))
      e.id,
];

/// Whether the selected events can form one chord: two or more notes of one
/// staff and measure with one written duration.
String? chordProblem(List<EditableEvent> selected) {
  final notes = selected.where((e) => e.isNote).toList();
  if (notes.length < 2) return 'Select two or more notes.';
  if (notes.length != selected.length) {
    return 'Rests cannot be part of a chord.';
  }
  final first = notes.first;
  for (final n in notes) {
    if (n.staffIndex != first.staffIndex || n.measureId != first.measureId) {
      return 'Chord notes must be on one staff in one measure.';
    }
    if (n.type != first.type ||
        n.dots != first.dots ||
        n.tuplet != first.tuplet) {
      return 'Give the notes one duration first.';
    }
  }
  if (notes.every((n) => n.isChord && n.chordId == first.chordId)) {
    return 'These notes already form a chord.';
  }
  return null;
}

/// "Voice 2 · onset 3/2 · chord of 3" for the inspector.
String rhythmSummary(EditableEvent e) {
  final parts = <String>[
    if (e.voice != null)
      'Voice ${e.voice}${e.manualVoice
          ? ' (set by hand)'
          : e.voiceAmbiguous
          ? ' (uncertain)'
          : ''}',
    if (e.onset != null) 'onset ${e.onset} beats',
    if (e.isChord) 'chord of ${e.chordMembers.length}',
  ];
  return parts.join(' · ');
}
