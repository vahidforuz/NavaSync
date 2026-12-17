import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/preview.dart';

Map<String, dynamic> _event(String xid, String id, String src, {String kind = 'note', bool chord = false}) => {
  'musicxml_id': xid,
  'kind': kind,
  'id': id,
  'source_symbol_id': src,
  'page_index': 0,
  'system_index': 0,
  'staff_index': 1,
  'measure_id': 'ML1',
  'part': 'P2',
  'measure_number': 1,
  'measure_musicxml_id': 'P2-m1',
  'chord': chord,
  'provisional': false,
  'label': 'C4 — Quarter',
};

void main() {
  test('preview result maps rendered ids to native ids, not pitches', () {
    final p = ScorePreview.fromJson({
      'format': 'navasync.preview/1',
      'status': 'partial',
      'musicxml': '<?xml version="1.0"?><score-partwise/>',
      'source_map': {
        'format': 'navasync.preview_source_map/1',
        'divisions': 6,
        'measures': [
          {'musicxml_id': 'P2-m1', 'part': 'P2', 'number': 1, 'page_index': 0, 'staff_index': 1, 'measure_id': 'ML1', 'rhythm_status': 'incomplete', 'provisional': true},
          {'musicxml_id': 'P1-m2', 'part': 'P1', 'number': 2, 'padding': true},
        ],
        'events': [
          // Two notes of identical pitch and duration stay distinct.
          _event('p1_note_N1', 'note_N1', 'N1'),
          _event('p1_note_N2', 'note_N2', 'N2', chord: true),
          _event('p1_rest_R1', 'rest_R1', 'R1', kind: 'rest'),
        ],
      },
      'report': {
        'format': 'navasync.preview_export_report/1',
        'policy': 'draft',
        'status': 'partial',
        'counts': {'notes': 2, 'rests': 1, 'omitted': 1},
        'omitted': [
          {'id': 'note_N9', 'kind': 'note', 'page_index': 0, 'staff_index': 1, 'measure_id': 'ML1', 'reason': 'pitch unknown (unknown)'},
        ],
        'provisional_measures': ['0:1:ML1 (incomplete, 1 omitted)'],
        'missing_context': ['P1 from measure 1: key signature unknown (not assumed)'],
        'warnings': <String>[],
      },
    })!;
    expect(p.status, 'partial');
    expect(p.policy, 'draft');
    expect(p.divisions, 6);
    expect(p.events, hasLength(3));
    expect(p.byMusicXmlId('p1_note_N2')!.sourceSymbolId, 'N2');
    expect(p.byMusicXmlId('p1_note_N2')!.chord, isTrue);
    expect(p.bySourceSymbol(0, 'N1').single.musicXmlId, 'p1_note_N1');
    expect(p.bySourceSymbol(1, 'N1'), isEmpty);
    expect(p.byMusicXmlId('p1_rest_R1')!.isRest, isTrue);
    expect(p.measures.first.provisional, isTrue);
    expect(p.measures.last.padding, isTrue);
    expect(p.measures.last.measureId, isNull);
    expect(p.counts['notes'], 2);
    expect(p.omitted.single.reason, startsWith('pitch unknown'));
    expect(p.missingContext, hasLength(1));
  });

  test('other formats and missing optional fields', () {
    expect(ScorePreview.fromJson({'format': 'other'}), isNull);
    expect(ScorePreview.fromJson(null), isNull);
    final p = ScorePreview.fromJson({'format': 'navasync.preview/1'})!;
    expect(p.status, 'empty');
    expect(p.events, isEmpty);
    expect(p.musicXml, isEmpty);
    expect(p.byMusicXmlId('x'), isNull);
  });

  test('a rendered measure of several parts maps each staff to its own part', () {
    PreviewMeasure m(String part, int number, int staff, String id) => PreviewMeasure.fromJson({
          'musicxml_id': '$part-m$number',
          'part': part,
          'number': number,
          'page_index': 0,
          'staff_index': staff,
          'measure_id': id,
        });
    final index = RenderedMeasureIndex([
      m('P1', 1, 0, 'ML1'), m('P1', 2, 0, 'ML2'),
      m('P2', 1, 1, 'ML1'), m('P2', 2, 1, 'ML2'),
      m('P10', 1, 2, 'ML1'), // numeric part order, not text order
    ]);
    // Verovio gives the whole grand-staff measure the first part's id.
    expect(index.of('P1-m2', 0)?.staffIndex, 0);
    expect(index.of('P1-m2', 1)?.musicXmlId, 'P2-m2');
    expect(index.of('P1-m1', 2)?.musicXmlId, 'P10-m1');
    expect(index.of('P1-m2', 2), isNull); // P10 has no measure 2
    expect(index.of('P1-m1', 3), isNull);
    expect(index.of('P9-m1', 0), isNull);
  });
}
