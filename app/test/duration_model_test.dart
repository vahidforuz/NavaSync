// Step 16 models: pure Dart unit tests of the duration parsing (engine JSON
// form), labels, rests, measure rhythm, dot links and enum numbering. No
// widgets, no engine: durations are computed only by the native engine.

import 'dart:convert';

import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/pipeline.dart';
import 'package:navasync_app/src/models/recognition.dart';
import 'package:navasync_app/src/project/project_file.dart';
import 'package:navasync_app/src/state/app_state.dart';

Map<String, dynamic> _duration({
  String? type = 'quarter',
  int dots = 1,
  Map<String, dynamic>? written = const {'numerator': 3, 'denominator': 2},
  String status = 'resolved',
  String source = 'automatic',
  bool full = false,
  Map<String, dynamic>? tuplet,
}) => {
  'type': type,
  'label': type == null ? 'Unknown' : (dots == 1 ? 'Dotted quarter' : 'Quarter'),
  'base': {'numerator': 1, 'denominator': 1},
  'dots': dots,
  'written': written,
  'effective': written,
  'unit': 'quarter_note',
  'tuplet': tuplet,
  'full_measure': full,
  'multi_measure_count': null,
  'tie': null,
  'status': status,
  'source': source,
  'manual_override': source == 'manual_override',
  'manually_verified': source != 'automatic',
  'automatic_label': null,
  'source_stem_id': 'S4',
  'source_beam_ids': <String>[],
  'source_flag_ids': ['F2'],
  'augmentation_dot_ids': ['P1'],
  'beam_levels': 0,
  'flag_levels': 1,
  'candidates': [
    {'type': 'half', 'dots': 0, 'label': 'Half', 'written': {'numerator': 2, 'denominator': 1}, 'reason': 'test'},
  ],
  'warnings': ['w'],
};

Map<String, dynamic> _bundle() => {
  'interpreted_notes': {
    'notes': [
      {
        'id': 'note_N1',
        'source_notehead_id': 'N1',
        'center': [10.0, 20.0],
        'display_name': 'F#4',
        'status': 'resolved',
        'pitch': {'step': 'F', 'octave': 4, 'alter': 1},
        'duration': _duration(),
      },
      {
        'id': 'note_N2',
        'source_notehead_id': 'N2',
        'center': [30.0, 20.0],
        'display_name': 'C4',
        'status': 'resolved',
        'duration': _duration(type: null, dots: 0, written: null, status: 'unresolved'),
      },
    ],
  },
  'interpreted_rests': {
    'rests': [
      {
        'id': 'rest_R1',
        'source_rest_id': 'R1',
        'staff_index': 0,
        'measure_id': 'M1',
        'rest_class': 'whole',
        'bounds': {'x': 1, 'y': 2, 'width': 3, 'height': 4},
        'time_signature': {'numerator': 3, 'denominator': 4},
        'duration': _duration(type: 'whole', dots: 0, written: {'numerator': 3, 'denominator': 1}, full: true),
      },
    ],
  },
  'measure_rhythm': {
    'measures': [
      {
        'measure_id': 'M1',
        'logical_index': 1,
        'staff_index': 0,
        'time_signature': {'numerator': 3, 'denominator': 4},
        'capacity': {'numerator': 3, 'denominator': 1},
        'total': {'numerator': 5, 'denominator': 2},
        'status': 'incomplete',
        'possible_pickup': true,
        'warnings': ['potentially incomplete'],
      },
      {'measure_id': 'M2', 'logical_index': 2, 'staff_index': 0, 'status': 'complete'},
    ],
  },
  'augmentation_dots': {
    'dots': [
      {
        'id': 'P1',
        'targets': [
          {'id': 'N1'},
          {'id': 'N3'},
        ],
      },
    ],
  },
};

void main() {
  test('fractions keep exact values and print as quarter notes', () {
    final f = Fraction.fromJson({'numerator': 3, 'denominator': 2})!;
    expect(f.toString(), '3/2');
    expect(f.quarters, '3/2 quarters');
    expect(const Fraction(4, 1).toString(), '4');
    expect(const Fraction(1, 1).quarters, '1 quarter');
    expect(const Fraction(2, 4), const Fraction(1, 2));
    expect(Fraction.fromJson(null), isNull);
    expect(Fraction.fromJson({'numerator': 1, 'denominator': 0}), isNull);
  });

  test('note durations are parsed with evidence, candidates and status', () {
    final p = PitchInterpretation.fromBundle(_bundle());
    final n = p.ofNotehead('N1')!;
    final d = n.duration!;
    expect(d.type, 'quarter');
    expect(d.dots, 1);
    expect(d.written, const Fraction(3, 2));
    expect(d.base, const Fraction(1, 1));
    expect(d.stemId, 'S4');
    expect(d.flagIds, ['F2']);
    expect(d.dotIds, ['P1']);
    expect(d.candidates.single.label, 'Half');
    expect(d.status, DurationStatus.resolved);
    expect(n.pitchDurationLabel, 'F#4 — Dotted quarter');
    // Pitch resolved, duration unresolved: independent.
    final u = p.ofNotehead('N2')!;
    expect(u.duration!.status, DurationStatus.unresolved);
    expect(u.duration!.written, isNull);
    expect(u.pitchDurationLabel, 'C4 — ?');
  });

  test('labels mark manual, uncertain and tuplet durations', () {
    final manual = NoteDuration.fromJson(_duration(source: 'manual_override'))!;
    expect(manual.isManual, isTrue);
    expect(manual.shortLabel, 'Dotted quarter*');
    final ambiguous = NoteDuration.fromJson(_duration(status: 'ambiguous'))!;
    expect(ambiguous.shortLabel, 'Dotted quarter?');
    final triplet = NoteDuration.fromJson(_duration(tuplet: {'actual_notes': 3, 'normal_notes': 2}))!;
    expect(triplet.hasTuplet, isTrue);
    expect(triplet.shortLabel, 'Dotted quarter (3:2)');
    expect(NoteDuration.fromJson(null), isNull);
    expect(noteTypeLabel('16th'), 'Sixteenth');
    expect(noteTypeLabel(null), 'Unknown');
  });

  test('rests, measure rhythm and dot links come from the bundle', () {
    final d = DurationInterpretation.fromBundle(_bundle())!;
    final r = d.ofRest('R1')!;
    expect(r.duration!.fullMeasure, isTrue);
    expect(r.duration!.written, const Fraction(3, 1));
    expect(r.label, 'Rest — Full measure');
    expect(r.timeSignature, '3/4');
    expect(d.measures, hasLength(2));
    expect(d.issues.single.measureId, 'M1');
    expect(d.issues.single.possiblePickup, isTrue);
    expect(d.issues.single.total, const Fraction(5, 2));
    expect(d.dotTargets['P1'], ['N1', 'N3']);
    // Without the duration stage the bundle has no step 16 part.
    expect(DurationInterpretation.fromBundle({'interpreted_notes': {'notes': []}}), isNull);
  });

  test('stage, views, JSON kinds and symbol kind mirror navasync_c.h', () {
    expect(Stage.duration.id, 15);
    expect(Stage.duration.step, 16);
    expect(Stage.last, Stage.duration);
    expect(Stage.byName('duration'), Stage.duration);
    expect(ScoreView.duration.requires, Stage.duration);
    expect(ScoreView.augmentationDots.code, 23);
    expect(JsonKind.interpretedRests, 31);
    expect(JsonKind.durationCandidates, 32);
    expect(JsonKind.durationReport, 33);
    expect(JsonKind.measureRhythm, 34);
    expect(SymbolKind.augmentationDot.stage, Stage.duration);
    expect(OverlayLayer.forKind(SymbolKind.augmentationDot), OverlayLayer.augmentationDots);
    expect(OverlayLayer.values, containsAll([OverlayLayer.duration, OverlayLayer.durationLabels]));
    expect(kNoteTypes.first.$1, 'breve');
    expect(kNoteTypes.last.$3, const Fraction(1, 32));
  });

  test('unsupported, multi-measure and minimal duration objects', () {
    final unsupported = NoteDuration.fromJson({'type': null, 'dots': 4, 'status': 'unsupported', 'warnings': ['4 dots']})!;
    expect(unsupported.status, DurationStatus.unsupported);
    expect(unsupported.written, isNull);
    expect(unsupported.shortLabel, '?');
    // Missing optional fields default safely.
    final minimal = NoteDuration.fromJson(<String, dynamic>{})!;
    expect(minimal.type, isNull);
    expect(minimal.dots, 0);
    expect(minimal.candidates, isEmpty);
    expect(minimal.source, DurationSource.automatic);
    expect(minimal.status, DurationStatus.unresolved);
    final multi = NoteDuration.fromJson({
      ..._duration(type: 'whole', dots: 0, written: {'numerator': 24, 'denominator': 1}, full: true),
      'multi_measure_count': 8,
      'source': 'manual_override',
      'manual_override': true,
    })!;
    expect(multi.multiMeasureCount, 8);
    expect(multi.written, const Fraction(24, 1));
    expect(multi.shortLabel, '8 measures*');
    final verified = NoteDuration.fromJson(_duration(source: 'verified'))!;
    expect(verified.source, DurationSource.verified);
    expect(verified.manuallyVerified, isTrue);
    expect(verified.manualOverride, isFalse);
  });

  test('Step 15 JSON without durations still parses; pitch is kept', () {
    final p = PitchInterpretation.fromBundle({
      'interpreted_notes': {
        'notes': [
          {
            'id': 'note_N7',
            'source_notehead_id': 'N7',
            'center': [1.0, 2.0],
            'display_name': 'G5',
            'status': 'resolved',
            'pitch': {'step': 'G', 'octave': 5, 'alter': 0},
            'duration': null,
          },
        ],
      },
    });
    final n = p.ofNotehead('N7')!;
    expect(n.duration, isNull);
    expect(n.displayName, 'G5');
    expect(n.pitch!.octave, 5);
    expect(n.pitchDurationLabel, 'G5 — duration not interpreted');
    expect(DurationInterpretation.fromBundle({'interpreted_notes': {'notes': []}}), isNull);
  });

  test('the saved page keeps the Step 16 bundle (manual and verified durations)', () {
    final bundle = _bundle();
    (bundle['interpreted_notes']['notes'] as List)[0]['duration'] = _duration(source: 'manual_override');
    final page = PageRecognition(pageIndex: 0, stages: const {}, pitchJson: bundle);
    final saved = projectPageFromRecognition(page);
    final round = ProjectPage.fromJson(jsonDecode(jsonEncode(saved.toJson())) as Map<String, dynamic>);
    final restored = pageFromEngineJson(
      index: 0,
      status: round.status,
      symbols: {'symbols': []},
      pitch: round.pitch,
      restored: true,
    );
    expect(restored.pitch!.ofNotehead('N1')!.duration!.manualOverride, isTrue);
    expect(restored.duration!.ofRest('R1')!.duration!.fullMeasure, isTrue);
    expect(restored.duration!.dotTargets['P1'], ['N1', 'N3']);
  });

  test('musical data keeps contexts, graphical order and unresolved values', () {
    final data = MusicalData.fromJson({
      'format': 'navasync.musical_data/1',
      'page_index': 0,
      'systems': [
        {
          'system_index': 0,
          'staves': [
            {
              'staff_index': 0,
              'measures': [
                {
                  'measure_id': 'M1',
                  'logical_index': 1,
                  'clef': 'treble',
                  'key_fifths': 1,
                  'time_signature': {
                    'numerator': 6,
                    'denominator': 8,
                    'capacity': {'numerator': 3, 'denominator': 1},
                  },
                  'events': [
                    {
                      'graphical_order': 0,
                      'x': 10.0,
                      'kind': 'note',
                      'id': 'note_N1',
                      'source_id': 'N1',
                      'pitch_status': 'resolved',
                      'pitch': {'step': 'F', 'octave': 4, 'alter': 1},
                      'midi': 66,
                      'stem_id': 'S1',
                      'duration': _duration(),
                      'voice': null,
                      'onset': null,
                    },
                    {
                      'graphical_order': 1,
                      'x': 40.0,
                      'kind': 'rest',
                      'id': 'rest_R1',
                      'source_id': 'R1',
                      'duration': _duration(type: null, dots: 0, written: null, status: 'unresolved'),
                    },
                  ],
                },
              ],
            },
          ],
        },
      ],
      'unmeasured_events': ['note_N9'],
      'warnings': <String>[],
    })!;
    final m = data.staves.single.$3.single;
    expect(m.clef, 'treble');
    expect(m.keyFifths, 1);
    expect(m.timeSignature, '6/8');
    expect(m.capacity, const Fraction(3, 1));
    expect(m.events.map((e) => e.graphicalOrder), [0, 1]);
    expect(m.events.first.step, 'F');
    expect(m.events.first.duration!.written, const Fraction(3, 2));
    expect(m.events.last.isRest, isTrue);
    expect(m.events.last.step, isNull);
    expect(m.events.last.duration!.status, DurationStatus.unresolved);
    expect(data.unmeasured, ['note_N9']);
    expect(MusicalData.fromJson({'format': 'other'}), isNull);
  });
}
