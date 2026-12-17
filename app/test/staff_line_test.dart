// Step 16.9: pure tests of the staff line model, insertion defaults and the
// engine requests. No widgets are pumped.

import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/staff_lines.dart';

Map<String, dynamic> system({
  required int position,
  int systemIndex = 0,
  bool inserted = false,
  String? id,
  List<int> staves = const [0],
  List<String> measures = const ['M1'],
  int events = 0,
  Map<String, dynamic>? start,
  Map<String, dynamic>? end,
  Map<String, dynamic>? settings,
}) =>
    {
      'position': position,
      'system_index': systemIndex,
      'inserted': inserted,
      'id': id,
      'staves': staves,
      'measures': [
        for (var i = 0; i < measures.length; i++) {'id': measures[i], 'logical_index': position * 10 + i + 1},
      ],
      'events': events,
      'start_context': start,
      'end_context': end,
      'settings': settings,
    };

Map<String, dynamic> ctx(List<String?> clefs, int? fifths, int? beats, int? type, {String symbol = 'numeric'}) => {
      'clefs': clefs,
      'fifths': fifths,
      'time': beats == null ? null : {'beats': beats, 'beat_type': type, 'symbol': symbol},
    };

void main() {
  final doc = {
    'format': 'navasync.staff_lines/1',
    'systems': [
      system(
          position: 0,
          systemIndex: 0,
          staves: [0, 1],
          measures: ['M1', 'M2', 'M3'],
          events: 12,
          start: ctx(['treble', 'bass'], 2, 3, 4),
          end: ctx(['treble', 'bass'], 2, 3, 4)),
      system(
          position: 1,
          inserted: true,
          id: 'E100004',
          systemIndex: 2,
          staves: [4, 5],
          measures: ['ME100004m1', 'ME100004m2'],
          start: ctx(['treble', 'bass'], 2, 3, 4),
          end: ctx(['treble', 'bass'], 2, 3, 4),
          settings: ctx([null, 'tenor'], null, null, null)),
      system(
          position: 2,
          systemIndex: 1,
          staves: [2, 3],
          measures: ['M4'],
          events: 3,
          start: ctx(['alto', 'bass'], -1, 2, 2, symbol: 'cut'),
          end: ctx(['alto', 'bass'], -1, 2, 2, symbol: 'cut')),
    ],
  };

  test('parses the staff line list', () {
    final lines = parseStaffLines(doc);
    expect(lines, hasLength(3));
    final ins = lines[1];
    expect(ins.inserted, isTrue);
    expect(ins.id, 'E100004');
    expect(ins.staves, [4, 5]);
    expect(ins.measures.map((m) => m.id), ['ME100004m1', 'ME100004m2']);
    expect(ins.isEmpty, isTrue);
    expect(ins.settings!.clefs, [null, 'tenor']);
    expect(ins.settings!.fifths, isNull);
    expect(lines[2].startContext.time, const StaffLineTime(2, 2, symbol: 'cut'));
    expect(lines[0].startContext.complete, isTrue);
    expect(staffLineOfMeasure(lines, 'ME100004m2')?.id, 'E100004');
    expect(staffLineOfMeasure(lines, 'M4')?.position, 2);
    expect(staffLineOfMeasure(lines, 'nothing'), isNull);
    expect(parseStaffLines(null), isEmpty);
    expect(lines[0].label, contains('Staff line 1'));
    expect(ins.label, startsWith('Inserted staff line'));
  });

  test('defaults are inherited from the insertion place', () {
    final lines = parseStaffLines(doc);
    // Below the first line: piano staves, its end context, 3 measures.
    final below = StaffLineSettings.at(lines, StaffLinePosition.below, anchor: lines[0]);
    expect(below.staves, 2);
    expect(below.clefs, ['treble', 'bass']);
    expect(below.fifths, 2);
    expect(below.time, const StaffLineTime(3, 4));
    expect(below.measures, 3);
    expect(below.inherited.complete, isTrue);
    // Nothing changed: the request inherits everything.
    final req = below.request(StaffLinePosition.below, anchor: lines[0]);
    expect(req['op'], 'insert_system');
    expect(req['position'], 'below');
    expect(req['system_index'], 0);
    expect(req['count'], 1);
    expect(req['measures'], 3);
    expect(req['staves'], 2);
    expect(req.containsKey('clefs'), isFalse);
    expect(req.containsKey('fifths'), isFalse);
    expect(req.containsKey('time'), isFalse);

    // At the beginning: the next line's start (no preceding line).
    final start = StaffLineSettings.at(lines, StaffLinePosition.start);
    expect(start.clefs, ['treble', 'bass']);
    expect(start.fifths, 2);
    // Above the third line: the end of the inserted one before it.
    final above = StaffLineSettings.at(lines, StaffLinePosition.above, anchor: lines[2]);
    expect(above.fifths, 2);
    expect(above.time, const StaffLineTime(3, 4));
    // An inserted anchor is named by id.
    final onInserted = StaffLineSettings.at(lines, StaffLinePosition.below, anchor: lines[1])
        .request(StaffLinePosition.below, anchor: lines[1]);
    expect(onInserted['system'], 'E100004');
    expect(onInserted.containsKey('system_index'), isFalse);
    // At the end: the last line's context.
    final end = StaffLineSettings.at(lines, StaffLinePosition.end);
    expect(end.clefs, ['alto', 'bass']);
    expect(end.time, const StaffLineTime(2, 2, symbol: 'cut'));
    expect(end.request(StaffLinePosition.end).containsKey('system_index'), isFalse);
  });

  test('changed values are sent explicitly', () {
    final lines = parseStaffLines(doc);
    final s = StaffLineSettings.at(lines, StaffLinePosition.below, anchor: lines[0])
        .copyWith(count: 3, measures: 6, fifths: -3, time: const StaffLineTime(6, 8), clefs: ['alto', 'bass']);
    final req = s.request(StaffLinePosition.below, anchor: lines[0]);
    expect(req['count'], 3);
    expect(req['measures'], 6);
    expect(req['fifths'], -3);
    expect(req['time'], {'beats': 6, 'beat_type': 8, 'symbol': 'numeric'});
    expect(req['clefs'], ['alto', 'bass']);
    // A different staff count sends the clefs.
    final one = s.copyWith(staves: 1);
    expect(one.clefs, ['alto']);
    expect(one.request(StaffLinePosition.end)['clefs'], ['alto']);
    final three = s.copyWith(staves: 3);
    expect(three.clefs, ['alto', 'bass', 'bass']);
  });

  test('an empty score gets plain defaults and sends them', () {
    final s = StaffLineSettings.at(const [], StaffLinePosition.start);
    expect(s.staves, 1);
    expect(s.clefs, ['treble']);
    expect(s.fifths, 0);
    expect(s.time, const StaffLineTime(4, 4));
    expect(s.measures, 4);
    expect(s.inherited.complete, isFalse);
    final req = s.request(StaffLinePosition.start);
    expect(req['clefs'], ['treble']);
    expect(req['fifths'], 0);
    expect(req['time'], {'beats': 4, 'beat_type': 4, 'symbol': 'numeric'});
  });

  test('validation', () {
    const ok = StaffLineSettings();
    expect(ok.validate(), isNull);
    expect(ok.copyWith(count: 0).validate(), isNotNull);
    expect(ok.copyWith(count: kMaxStaffLinesPerInsert + 1).validate(), isNotNull);
    expect(ok.copyWith(measures: 0).validate(), isNotNull);
    expect(ok.copyWith(measures: kMaxStaffLineMeasures + 1).validate(), isNotNull);
    expect(ok.copyWith(staves: kMaxStaffLineStaves + 1).validate(), isNotNull);
  });

  test('other staff line requests', () {
    expect(StaffLineRequests.list(), {'op': 'list_systems'});
    expect(StaffLineRequests.delete('E1'), {'op': 'delete_system', 'system': 'E1'});
    expect(StaffLineRequests.delete('E1', confirm: true)['confirm'], isTrue);
    expect(StaffLineRequests.setMeasures('E1', 5), {'op': 'set_system_measures', 'system': 'E1', 'measures': 5});
    expect(StaffLineRequests.insertMeasure('E1', after: 'ME1m2'),
        {'op': 'insert_measure', 'system': 'E1', 'after': 'ME1m2'});
    expect(StaffLineRequests.deleteMeasure('E1', 'ME1m2', confirm: true),
        {'op': 'delete_measure', 'system': 'E1', 'measure_id': 'ME1m2', 'confirm': true});
    final set = StaffLineRequests.setContext('E1', fifths: 3, inherit: {'time'});
    expect(set['fifths'], 3);
    expect(set.containsKey('time'), isTrue);
    expect(set['time'], isNull);
    expect(set.containsKey('clefs'), isFalse);
    expect(StaffLineRequests.setContext('E1', inherit: {'clefs'})['clefs'], isEmpty);
  });

  test('labels are in English', () {
    expect(keyLabel(0), 'No sharps or flats (C major)');
    expect(keyLabel(2), '2 sharps (D major)');
    expect(keyLabel(-1), '1 flat (F major)');
    expect(clefLabel('bass'), 'Bass');
    expect(const StaffLineTime(4, 4, symbol: 'common').label, 'Common time (4/4)');
    expect(const StaffLineTime(6, 8).label, '6/8');
    for (final p in StaffLinePosition.values) {
      expect(p.label, matches(RegExp(r'^[A-Za-z ]+$')));
    }
  });
}
