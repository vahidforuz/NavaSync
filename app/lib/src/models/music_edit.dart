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
const List<String> kDurationTypes = ['breve', 'whole', 'half', 'quarter', 'eighth', '16th', '32nd', '64th'];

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
    this.fullMeasure = false,
    this.pitchStatus = '',
    this.durationStatus = '',
    this.warnings = const [],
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
      fullMeasure: j['full_measure'] as bool? ?? false,
      pitchStatus: j['pitch_status'] as String? ?? '',
      durationStatus: j['duration_status'] as String? ?? '',
      warnings: [for (final w in j['warnings'] as List<dynamic>? ?? const []) w.toString()],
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
  final bool fullMeasure;
  final String pitchStatus;
  final String durationStatus;
  final List<String> warnings;

  bool get isNote => kind == 'note';
  bool get isRest => kind == 'rest';
  bool get hasPitch => step != null && octave != null;
  bool get unresolved => pitchStatus == 'unresolved' || durationStatus == 'unresolved';
  String? get tuplet => tupletActual != null && tupletNormal != null ? '$tupletActual:$tupletNormal' : null;

  String get durationLabel {
    if (type == null) return 'Unknown';
    final d = switch (dots) { 0 => '', 1 => 'dotted', 2 => 'double dotted', _ => '$dots dots' };
    return '${durationTypeLabel(type!)}${d.isEmpty ? '' : ' ($d)'}${tuplet != null ? ', tuplet $tuplet' : ''}';
  }
}

/// Parses navasync.music_events/1.
List<EditableEvent> parseMusicEvents(Map<String, dynamic>? doc) => [
      for (final e in (doc?['events'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
        EditableEvent.fromJson(e),
    ];

/// Result of an accepted edit (navasync.music_edit/1).
class MusicEditResult {
  const MusicEditResult(this.label, this.created, this.changed, this.deleted, this.warnings,
      {this.diagnostics = const [], this.clipboard});

  factory MusicEditResult.fromJson(Map<String, dynamic> j) {
    List<String> l(String k) => [for (final x in j[k] as List<dynamic>? ?? const []) x.toString()];
    return MusicEditResult(j['label'] as String? ?? '', l('created'), l('changed'), l('deleted'), l('warnings'),
        diagnostics: MeasureDiagnostic.parse(j['diagnostics']),
        clipboard: MusicClipboard.fromJson(j['clipboard']));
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
  }) =>
      {
        'op': 'insert_note',
        'staff': staff,
        'measure_id': measureId,
        'position': position,
        'type': type,
        'dots': dots,
        'accidental': accidental.engineName,
        'after': ?after,
        'before': ?before,
      };

  static Map<String, dynamic> insertRest({
    required int staff,
    required String measureId,
    required String type,
    int dots = 0,
    bool fullMeasure = false,
    String? after,
    String? before,
  }) =>
      {
        'op': 'insert_rest',
        'staff': staff,
        'measure_id': measureId,
        'type': fullMeasure ? 'whole' : type,
        'dots': fullMeasure ? 0 : dots,
        if (fullMeasure) 'full_measure': true,
        'after': ?after,
        'before': ?before,
      };

  static Map<String, dynamic> delete(Iterable<String> ids) => {'op': 'delete', 'events': ids.toList()};

  static Map<String, dynamic> moveDiatonic(Iterable<String> ids, int steps, {bool keepAccidental = false}) => {
        'op': 'move',
        'events': ids.toList(),
        'diatonic': steps,
        'accidental_policy': keepAccidental ? 'keep' : 'context',
      };

  static Map<String, dynamic> moveSemitones(Iterable<String> ids, int semitones) =>
      {'op': 'move', 'events': ids.toList(), 'semitones': semitones};

  static Map<String, dynamic> moveOctaves(Iterable<String> ids, int octaves) =>
      {'op': 'move', 'events': ids.toList(), 'octaves': octaves};

  static Map<String, dynamic> setPitch(Iterable<String> ids, String step, int octave, AccidentalChoice accidental) => {
        'op': 'set_pitch',
        'events': ids.toList(),
        'step': step,
        'octave': octave,
        'accidental': accidental.engineName,
      };

  static Map<String, dynamic> setAccidental(Iterable<String> ids, AccidentalChoice accidental) =>
      {'op': 'set_accidental', 'events': ids.toList(), 'accidental': accidental.engineName};

  /// Changes only what is given (type, dots, tuplet; [clearTuplet] removes it).
  static Map<String, dynamic> setDuration(Iterable<String> ids,
          {String? type, int? dots, int? tupletActual, int? tupletNormal, bool clearTuplet = false}) =>
      {
        'op': 'set_duration',
        'events': ids.toList(),
        'type': ?type,
        'dots': ?dots,
        if (clearTuplet) 'tuplet': null,
        if (!clearTuplet && tupletActual != null && tupletNormal != null)
          'tuplet': {'actual': tupletActual, 'normal': tupletNormal},
      };

  static Map<String, dynamic> replaceWithRest(String id, {String? type, int? dots}) => {
        'op': 'replace',
        'event': id,
        'with': {'kind': 'rest', 'type': ?type, 'dots': ?dots},
      };

  static Map<String, dynamic> replaceWithNote(String id,
          {required int position,
          String? type,
          int? dots,
          AccidentalChoice accidental = AccidentalChoice.context}) =>
      {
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

  static Map<String, dynamic> verify(Iterable<String> ids) => {'op': 'verify', 'events': ids.toList()};
  static Map<String, dynamic> restore(Iterable<String> ids) => {'op': 'restore', 'events': ids.toList()};
  static Map<String, dynamic> resetEdits() => {'op': 'reset_edits', 'confirm': true};

  static Map<String, dynamic> validateOnly(Map<String, dynamic> request) => {...request, 'validate_only': true};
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

String alterSign(int alter) => switch (alter) { 2 => '##', 1 => '#', -1 => 'b', -2 => 'bb', _ => '' };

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
  double get halfSpace => lineYs.length < 2 ? 0 : (bottom - top) / (lineYs.length - 1) / 2;

  /// Nearest staff position at ordinate [y] (bottom line 0, top line 8).
  int positionAt(double y) => halfSpace <= 0 ? 0 : ((bottom - y) / halfSpace).round();

  double yForPosition(int position) => bottom - position * halfSpace;

  bool containsX(double x) => x >= left && x <= right;

  /// Vertical distance from [y] to the staff (0 inside it).
  double distanceY(double y) => y < top ? top - y : (y > bottom ? y - bottom : 0);
}

/// The slot under (x, y) on [renderedPage]: the staff whose measure contains
/// x and whose lines are nearest to y, within [reach] half-spaces (ledger
/// space); null elsewhere.
StaffSlot? slotAt(List<StaffSlot> slots, int renderedPage, double x, double y, {double reach = 8}) {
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
int dragSteps(double dy, double halfSpace) => halfSpace <= 0 ? 0 : (-dy / halfSpace).round();

/// Where to insert at x in a staff-measure: after the last event left of x
/// (or before the first one); [orderedXs] are (event id, rendered x) pairs.
({String? after, String? before}) insertionAnchor(List<(String, double)> orderedXs, double x) {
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
int clampPosition(int p) => math.max(kMinEditPosition, math.min(kMaxEditPosition, p));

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
      j is Map<String, dynamic> && j['format'] == 'navasync.music_clipboard/1' && j['events'] is List
          ? MusicClipboard(j)
          : null;

  final Map<String, dynamic> payload;

  List<Map<String, dynamic>> get events => (payload['events'] as List<dynamic>).cast<Map<String, dynamic>>();
  int get notes => events.where((e) => e['kind'] == 'note').length;
  int get rests => events.where((e) => e['kind'] == 'rest').length;
  int get measures => {for (final e in events) e['measure_index']}.length;
  int get staves => {for (final e in events) e['staff_in_system']}.length;
  bool get isEmpty => events.isEmpty;

  /// "3 notes, 1 rest in 2 measures".
  String get summary {
    String n(int v, String w) => '$v $w${v == 1 ? '' : 's'}';
    final parts = [if (notes > 0) n(notes, 'note'), if (rests > 0) n(rests, 'rest')];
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
  }) =>
      {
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
        if (atPitch != null) 'at_pitch': {'step': atPitch.step, 'octave': atPitch.octave, 'alter': atPitch.alter},
        if (validateOnly) 'validate_only': true,
      };
}

/// Builders of the clipboard requests that read the selection.
abstract final class ClipboardOps {
  static Map<String, dynamic> copy(Iterable<String> ids) => {'op': 'copy', 'events': ids.toList()};
  static Map<String, dynamic> cut(Iterable<String> ids) => {'op': 'cut', 'events': ids.toList()};
  static Map<String, dynamic> duplicate(Iterable<String> ids) => {'op': 'duplicate', 'events': ids.toList()};
}

/// One affected staff-measure after a paste (diagnostics; nothing is fixed
/// automatically).
class MeasureDiagnostic {
  const MeasureDiagnostic(this.measureId, this.staffIndex, this.measureIndex, this.status, this.message);

  static List<MeasureDiagnostic> parse(Object? j) => [
        for (final d in (j as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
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
