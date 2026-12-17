// Step 16.9: staff lines (systems) of the digital score, as the engine lists
// them (navasync.staff_lines/1), and the requests that insert, delete and
// restructure inserted staff lines. Pure Dart: the engine is the authority
// on the music; an inserted line is a correction of the page (one undo step
// per request, saved with the project).

import 'package:flutter/foundation.dart';

/// Clefs an inserted staff line can use.
const List<String> kStaffLineClefs = ['treble', 'bass', 'alto', 'tenor'];

String clefLabel(String clef) => switch (clef) {
      'treble' => 'Treble',
      'bass' => 'Bass',
      'alto' => 'Alto',
      'tenor' => 'Tenor',
      _ => clef,
    };

/// "C major / A minor", "2 sharps (D major)", ... for -7..7.
String keyLabel(int fifths) {
  const majors = ['C♭', 'G♭', 'D♭', 'A♭', 'E♭', 'B♭', 'F', 'C', 'G', 'D', 'A', 'E', 'B', 'F♯', 'C♯'];
  final major = majors[fifths + 7];
  if (fifths == 0) return 'No sharps or flats (C major)';
  final n = fifths.abs();
  final kind = fifths > 0 ? (n == 1 ? 'sharp' : 'sharps') : (n == 1 ? 'flat' : 'flats');
  return '$n $kind ($major major)';
}

/// Where new staff lines go.
enum StaffLinePosition {
  start('At the beginning'),
  end('At the end'),
  above('Above the selected staff line'),
  below('Below the selected staff line');

  const StaffLinePosition(this.label);
  final String label;
  String get engineName => name;
  bool get needsAnchor => this == above || this == below;
}

@immutable
class StaffLineTime {
  const StaffLineTime(this.beats, this.beatType, {this.symbol = 'numeric'});

  static StaffLineTime? fromJson(Object? raw) {
    if (raw is! Map) return null;
    final b = raw['beats'], t = raw['beat_type'];
    if (b is! num || t is! num) return null;
    return StaffLineTime(b.toInt(), t.toInt(), symbol: raw['symbol'] as String? ?? 'numeric');
  }

  final int beats, beatType;
  /// numeric, common or cut.
  final String symbol;

  Map<String, dynamic> toJson() => {'beats': beats, 'beat_type': beatType, 'symbol': symbol};

  String get label => switch (symbol) {
        'common' => 'Common time (4/4)',
        'cut' => 'Cut time (2/2)',
        _ => '$beats/$beatType',
      };

  @override
  bool operator ==(Object other) =>
      other is StaffLineTime && other.beats == beats && other.beatType == beatType && other.symbol == symbol;
  @override
  int get hashCode => Object.hash(beats, beatType, symbol);
}

/// Time signatures offered by the insertion dialog.
const List<StaffLineTime> kStaffLineTimes = [
  StaffLineTime(4, 4),
  StaffLineTime(4, 4, symbol: 'common'),
  StaffLineTime(3, 4),
  StaffLineTime(2, 4),
  StaffLineTime(2, 2),
  StaffLineTime(2, 2, symbol: 'cut'),
  StaffLineTime(3, 8),
  StaffLineTime(6, 8),
  StaffLineTime(9, 8),
  StaffLineTime(12, 8),
  StaffLineTime(5, 4),
  StaffLineTime(3, 2),
];

/// Clef per staff (top to bottom), key and time at a place (null: unknown,
/// or in `settings`: inherited).
@immutable
class StaffLineContext {
  const StaffLineContext({this.clefs = const [], this.fifths, this.time});

  factory StaffLineContext.fromJson(Object? raw) {
    if (raw is! Map) return const StaffLineContext();
    return StaffLineContext(
      clefs: [for (final c in raw['clefs'] as List<dynamic>? ?? const []) c as String?],
      fifths: (raw['fifths'] as num?)?.toInt(),
      time: StaffLineTime.fromJson(raw['time']),
    );
  }

  final List<String?> clefs;
  final int? fifths;
  final StaffLineTime? time;

  String? clefOf(int staff) => staff < clefs.length ? clefs[staff] : null;
  bool get complete => clefs.isNotEmpty && clefs.every((c) => c != null) && fifths != null && time != null;
}

/// One staff line (system) of a scanned page, detected or inserted.
@immutable
class StaffLineSystem {
  const StaffLineSystem({
    required this.position,
    required this.systemIndex,
    required this.inserted,
    required this.id,
    required this.staves,
    required this.measures,
    required this.events,
    required this.startContext,
    required this.endContext,
    this.settings,
  });

  factory StaffLineSystem.fromJson(Map<String, dynamic> j) => StaffLineSystem(
        position: (j['position'] as num?)?.toInt() ?? 0,
        systemIndex: (j['system_index'] as num?)?.toInt() ?? -1,
        inserted: j['inserted'] as bool? ?? false,
        id: j['id'] as String?,
        staves: [for (final s in j['staves'] as List<dynamic>? ?? const []) (s as num).toInt()],
        measures: [
          for (final m in (j['measures'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
            (id: m['id'] as String? ?? '', logicalIndex: (m['logical_index'] as num?)?.toInt() ?? 0),
        ],
        events: (j['events'] as num?)?.toInt() ?? 0,
        startContext: StaffLineContext.fromJson(j['start_context']),
        endContext: StaffLineContext.fromJson(j['end_context']),
        settings: j['settings'] == null ? null : StaffLineContext.fromJson(j['settings']),
      );

  /// Place on its scanned page (0 = top).
  final int position;
  final int systemIndex;
  /// Inserted in the digital score (editable structure); false: from the scan.
  final bool inserted;
  /// The inserted line's id ("E12"); null for a scanned line.
  final String? id;
  final List<int> staves;
  final List<({String id, int logicalIndex})> measures;
  /// Notes and rests on it.
  final int events;
  final StaffLineContext startContext, endContext;
  /// Inserted lines: their own clef, key and time (null entries: inherited).
  final StaffLineContext? settings;

  bool get isEmpty => events == 0;
  bool containsMeasure(String measureId) => measures.any((m) => m.id == measureId);
  String get label {
    final first = measures.isEmpty ? null : measures.first.logicalIndex;
    final last = measures.isEmpty ? null : measures.last.logicalIndex;
    final range = first == null ? '' : (first == last ? ' (measure $first)' : ' (measures $first–$last)');
    return '${inserted ? 'Inserted staff line' : 'Staff line ${position + 1}'}$range';
  }
}

List<StaffLineSystem> parseStaffLines(Map<String, dynamic>? doc) => [
      for (final s in (doc?['systems'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
        StaffLineSystem.fromJson(s),
    ];

/// The line holding [measureId], if any.
StaffLineSystem? staffLineOfMeasure(List<StaffLineSystem> lines, String measureId) {
  for (final l in lines) {
    if (l.containsMeasure(measureId)) return l;
  }
  return null;
}

/// Settings of the Insert Staff Line dialog.
@immutable
class StaffLineSettings {
  const StaffLineSettings({
    this.count = 1,
    this.measures = 4,
    this.staves = 1,
    this.clefs = const ['treble'],
    this.fifths = 0,
    this.time = const StaffLineTime(4, 4),
    this.inherited = const StaffLineContext(),
  });

  /// The musical context at the insertion place (what the new lines inherit)
  /// and dialog defaults from it; without one: treble, C major, 4/4.
  factory StaffLineSettings.at(
    List<StaffLineSystem> lines,
    StaffLinePosition position, {
    StaffLineSystem? anchor,
  }) {
    StaffLineSystem? prev, next;
    final i = anchor == null ? -1 : lines.indexWhere((l) => l.position == anchor.position);
    switch (position) {
      case StaffLinePosition.start:
        next = lines.isEmpty ? null : lines.first;
      case StaffLinePosition.end:
        prev = lines.isEmpty ? null : lines.last;
      case StaffLinePosition.above:
        next = anchor;
        prev = i > 0 ? lines[i - 1] : null;
      case StaffLinePosition.below:
        prev = anchor;
        next = i >= 0 && i + 1 < lines.length ? lines[i + 1] : null;
    }
    final model = anchor ?? prev ?? next;
    final staves = model == null || model.staves.isEmpty ? 1 : model.staves.length;
    // Inherited: the end of the preceding line, else the start of the next.
    StaffLineContext ctx = const StaffLineContext();
    if (prev != null && prev.staves.length == staves) {
      ctx = prev.endContext;
    }
    if (!ctx.complete && next != null && next.staves.length == staves) {
      final n = next.startContext;
      ctx = StaffLineContext(
        clefs: [for (var k = 0; k < staves; k++) ctx.clefOf(k) ?? n.clefOf(k)],
        fifths: ctx.fifths ?? n.fifths,
        time: ctx.time ?? n.time,
      );
    }
    return StaffLineSettings(
      measures: model == null || model.measures.isEmpty ? 4 : model.measures.length.clamp(1, kMaxStaffLineMeasures),
      staves: staves,
      clefs: [for (var k = 0; k < staves; k++) ctx.clefOf(k) ?? (k == 0 || staves == 1 ? 'treble' : 'bass')],
      fifths: ctx.fifths ?? 0,
      time: ctx.time ?? const StaffLineTime(4, 4),
      inherited: ctx,
    );
  }

  final int count, measures, staves;
  final List<String> clefs;
  final int fifths;
  final StaffLineTime time;
  /// What the new lines would inherit at the insertion place.
  final StaffLineContext inherited;

  StaffLineSettings copyWith({
    int? count,
    int? measures,
    int? staves,
    List<String>? clefs,
    int? fifths,
    StaffLineTime? time,
  }) {
    final n = staves ?? this.staves;
    var c = clefs ?? this.clefs;
    if (c.length != n) {
      c = [for (var k = 0; k < n; k++) k < c.length ? c[k] : (k == 0 ? 'treble' : 'bass')];
    }
    return StaffLineSettings(
      count: count ?? this.count,
      measures: measures ?? this.measures,
      staves: n,
      clefs: c,
      fifths: fifths ?? this.fifths,
      time: time ?? this.time,
      inherited: inherited,
    );
  }

  /// A problem with the values, or null.
  String? validate() {
    if (count < 1 || count > kMaxStaffLinesPerInsert) {
      return 'Insert 1 to $kMaxStaffLinesPerInsert staff lines at once.';
    }
    if (measures < 1 || measures > kMaxStaffLineMeasures) {
      return 'A staff line holds 1 to $kMaxStaffLineMeasures measures.';
    }
    if (staves < 1 || staves > kMaxStaffLineStaves) return 'A staff line holds 1 to $kMaxStaffLineStaves staves.';
    if (fifths < -7 || fifths > 7) return 'Choose a key signature.';
    return null;
  }

  /// The engine request. Values equal to the inherited context are left out
  /// (the new lines follow the music before them); others are explicit.
  Map<String, dynamic> request(StaffLinePosition position, {StaffLineSystem? anchor}) {
    final sameStaves = inherited.clefs.length == staves;
    final clefsInherited = sameStaves && [for (var k = 0; k < staves; k++) inherited.clefOf(k) == clefs[k]].every((b) => b);
    return {
      'op': 'insert_system',
      'position': position.engineName,
      if (position.needsAnchor && anchor != null) ...(anchor.inserted && anchor.id != null
          ? {'system': anchor.id}
          : {'system_index': anchor.systemIndex}),
      'count': count,
      'measures': measures,
      'staves': staves,
      if (!clefsInherited) 'clefs': clefs,
      if (inherited.fifths != fifths) 'fifths': fifths,
      if (inherited.time != time) 'time': time.toJson(),
    };
  }
}

const int kMaxStaffLinesPerInsert = 32;
const int kMaxStaffLineMeasures = 64;
const int kMaxStaffLineStaves = 8;

/// Builders of the other staff line requests (navasync_c.h).
abstract final class StaffLineRequests {
  static Map<String, dynamic> list() => {'op': 'list_systems'};

  static Map<String, dynamic> delete(String id, {bool confirm = false}) =>
      {'op': 'delete_system', 'system': id, if (confirm) 'confirm': true};

  static Map<String, dynamic> setMeasures(String id, int measures, {bool confirm = false}) =>
      {'op': 'set_system_measures', 'system': id, 'measures': measures, if (confirm) 'confirm': true};

  static Map<String, dynamic> insertMeasure(String id, {String? before, String? after}) =>
      {'op': 'insert_measure', 'system': id, 'before': ?before, 'after': ?after};

  static Map<String, dynamic> deleteMeasure(String id, String measureId, {bool confirm = false}) =>
      {'op': 'delete_measure', 'system': id, 'measure_id': measureId, if (confirm) 'confirm': true};

  /// [clefs], [fifths], [time]: a value sets it; [inherit] lists what goes
  /// back to the inherited value ('clefs', 'fifths', 'time').
  static Map<String, dynamic> setContext(
    String id, {
    List<String?>? clefs,
    int? fifths,
    StaffLineTime? time,
    Set<String> inherit = const {},
  }) =>
      {
        'op': 'set_system_context',
        'system': id,
        if (clefs != null) 'clefs': clefs else if (inherit.contains('clefs')) 'clefs': const <String?>[],
        if (fifths != null) 'fifths': fifths else if (inherit.contains('fifths')) 'fifths': null,
        if (time != null) 'time': time.toJson() else if (inherit.contains('time')) 'time': null,
      };
}
