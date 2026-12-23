// Step 15 models: pure Dart unit tests of the pitch interpretation parsing,
// labels, enum numbering and persistence form (no widgets, no engine). The
// pitch itself is computed only by the native engine.

import 'dart:convert';

import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/pipeline.dart';
import 'package:navasync_app/src/models/recognition.dart';
import 'package:navasync_app/src/native/bindings.dart';
import 'package:navasync_app/src/project/project_file.dart';
import 'package:navasync_app/src/state/app_state.dart';
import 'package:navasync_app/src/state/correction.dart';

Map<String, dynamic> _note(
  String head, {
  Map<String, dynamic>? pitch,
  String name = 'F#4',
  int? midi = 66,
  String midiStatus = 'valid',
  String source = 'key_signature',
  String status = 'resolved',
  bool manual = false,
  bool verified = false,
  String? automatic,
  int? staff = 0,
  List<String> warnings = const [],
  int alternatives = 0,
}) => {
  'id': 'note_$head',
  'source_notehead_id': head,
  'page_index': 0,
  'system_index': staff == null ? null : 0,
  'staff_index': staff,
  'staff_assignment': staff == null ? 'unassigned' : 'automatic',
  'measure_id': 'MP1S1M1',
  'logical_measure_index': 1,
  'bounds': {'x': 100, 'y': 120, 'width': 26, 'height': 18},
  'center': [112.5, 129.0],
  'original_bounds': {'x': 100, 'y': 120, 'width': 26, 'height': 18},
  'original_center': [112.5, 129.0],
  'staff_position': staff == null
      ? null
      : {
          'continuous': 1.04,
          'quantized': 1,
          'residual': 0.04,
          'uncertainty': 0.08,
          'evidence': 'staff_lines',
          'ledger_lines': <String>[],
          'inferred_ledger_positions': <int>[],
        },
  'context_id': 'CTX_P1_MP1S1M1_S1_start',
  'clef': 'treble',
  'clef_source': 'P1:C1',
  'key_signature': {'fifths': 2, 'source': 'P1:K1'},
  'pitch': pitch,
  'display_name': name,
  'midi': midi,
  'midi_status': midiStatus,
  'duration': null,
  'pitch_source': source,
  'accidental': null,
  'accidental_carried_from': null,
  'status': status,
  'manual_override': manual,
  'manually_verified': verified,
  'automatic_display_name': automatic,
  'confidence': 0.85,
  'alternative_count': alternatives,
  'warnings': warnings,
};

Map<String, dynamic> _bundle() => {
  'interpreted_notes': {
    'format': 'navasync.interpreted_notes/1',
    'page_index': 0,
    'note_count': 4,
    'notes': [
      _note('N1', pitch: {'step': 'F', 'octave': 4, 'alter': 1}),
      _note(
        'N2',
        pitch: {'step': 'B', 'octave': 4},
        name: 'B?4',
        midi: null,
        midiStatus: 'unavailable',
        source: 'unknown',
        status: 'ambiguous',
        warnings: ['key signature unknown: alteration not determined'],
        alternatives: 2,
      ),
      _note('N3', name: 'unknown', midi: null, midiStatus: 'unavailable', source: 'unknown', status: 'unresolved', staff: null),
      _note(
        'N4',
        pitch: {'step': 'G', 'octave': 10, 'alter': 0},
        name: 'G10',
        midi: null,
        midiStatus: 'out_of_range',
        source: 'manual_override',
        manual: true,
        verified: true,
        automatic: 'F#4',
      ),
    ],
    'warnings': ['1 pitch(es) unresolved', '1 pitch(es) ambiguous'],
  },
  'pitch_candidates': {
    'format': 'navasync.pitch_candidates/1',
    'page_index': 0,
    'notes': [
      {
        'id': 'note_N2',
        'source_notehead_id': 'N2',
        'status': 'ambiguous',
        'display_name': 'B?4',
        'alternatives': [
          {
            'reason': 'key_signature',
            'staff_index': 0,
            'staff_position': 4,
            'clef': 'treble',
            'pitch': {'step': 'B', 'octave': 4, 'alter': -1},
            'display_name': 'Bb4',
            'midi': 70,
            'score': 0.3,
          },
          {
            'reason': 'key_signature',
            'staff_index': 0,
            'staff_position': 4,
            'clef': 'treble',
            'pitch': {'step': 'B', 'octave': 4, 'alter': 0},
            'display_name': 'B4',
            'midi': 71,
            'score': 0.3,
          },
        ],
        'warnings': <String>[],
      },
    ],
  },
  'pitch_report': {
    'format': 'navasync.pitch_report/1',
    'by_status': {'resolved': 2, 'ambiguous': 1, 'unresolved': 1},
  },
};

void main() {
  test('stage, view, JSON kinds and ABI mirror navasync_c.h', () {
    expect(kExpectedAbiVersion, 16);
    expect(Stage.duration.id, 15);
    expect(Stage.duration.step, 16);
    expect(Stage.duration.isRecognition, isTrue);
    expect(ScoreView.duration.code, 22);
    expect(ScoreView.augmentationDots.code, 23);
    expect(JsonKind.augmentationDots, 30);
    expect(JsonKind.musicalData, 35);
    expect(SymbolKind.parse('augmentation_dot'), SymbolKind.augmentationDot);
    expect(Stage.pitch.id, 14);
    expect(Stage.pitch.step, 15);
    expect(Stage.ledgerLines.step, 14);
    expect(Stage.barlines.step, 12);
    expect(Stage.pitch.engineName, 'pitch');
    expect(Stage.byName('pitch'), Stage.pitch);
    expect(Stage.last, Stage.duration);
    expect(Stage.pitch.isRecognition, isFalse);
    expect(Stage.ledgerLines.isRecognition, isTrue);
    expect(ScoreView.pitch.code, 21);
    expect(ScoreView.pitch.requires, Stage.pitch);
    expect(ScoreView.pitch.isEngineOverlay, isTrue);
    expect(JsonKind.interpretedNotes, 26);
    expect(JsonKind.pitchCandidates, 27);
    expect(JsonKind.pitchReport, 28);
    expect(JsonKind.interpretationReport, 29);
    expect(OverlayLayer.values, containsAll([OverlayLayer.pitch, OverlayLayer.pitchLabels]));
  });

  test('parses notes, provenance, MIDI status and alternatives', () {
    final p = PitchInterpretation.fromBundle(_bundle());
    expect(p.notes.length, 4);
    final n1 = p.ofNotehead('N1')!;
    expect(n1.id, 'note_N1');
    expect(n1.pitch!.name, 'F#4');
    expect(n1.pitch!.stepIndex, 3);
    expect(n1.midi, 66);
    expect(n1.source, PitchSource.keySignature);
    expect(n1.status, PitchStatus.resolved);
    expect(n1.label, 'F#4');
    expect(n1.position, 1);
    expect(n1.positionEvidenceLabel, 'staff lines');
    expect(n1.fifths, 2);
    expect(n1.clef, 'treble');
    expect(n1.alternatives, isEmpty);
    expect(n1.centerX, 112.5);
    expect(n1.centerY, 129.0);

    final n2 = p.ofNotehead('N2')!;
    expect(n2.pitch!.alter, isNull);
    expect(n2.pitch!.name, 'B?4');
    expect(n2.midi, isNull);
    expect(n2.label, 'B?4?');
    expect([for (final a in n2.alternatives) a.displayName], ['Bb4', 'B4']);
    expect(n2.alternatives.first.reasonLabel, 'unknown key signature');
    expect(n2.alternatives.first.midi, 70);

    final n3 = p.ofNotehead('N3')!;
    expect(n3.status, PitchStatus.unresolved);
    expect(n3.pitch, isNull);
    expect(n3.staffIndex, isNull);
    expect(n3.position, isNull);
    expect(n3.label, '?');

    final n4 = p.ofNotehead('N4')!;
    expect(n4.isManual, isTrue);
    expect(n4.source, PitchSource.manualOverride);
    expect(n4.midi, isNull);
    expect(n4.midiStatus, 'out_of_range');
    expect(n4.automaticDisplayName, 'F#4');
    expect(n4.label, 'G10*');

    expect(p.count(PitchStatus.resolved), 2);
    expect(p.count(PitchStatus.ambiguous), 1);
    expect(p.count(PitchStatus.unresolved), 1);
    expect(p.manualCount, 1);
    expect(p.uncertain.map((n) => n.noteheadId), ['N2', 'N3']);
    expect(p.warnings.length, 2);
    expect(p.report!['by_status']['ambiguous'], 1);
  });

  test('unknown or malformed values degrade safely', () {
    expect(PitchStatus.parse('nonsense'), PitchStatus.unresolved);
    expect(PitchSource.parse(null), PitchSource.unknown);
    final empty = PitchInterpretation.fromBundle(const {});
    expect(empty.notes, isEmpty);
    expect(empty.ofNotehead('N1'), isNull);
    expect(WrittenPitch.fromJson(null), isNull);
  });

  test('alteration symbols and written names keep the spelling', () {
    expect(alterationSymbol(-2), 'bb');
    expect(alterationSymbol(-1), 'b');
    expect(alterationSymbol(0), '');
    expect(alterationSymbol(1), '#');
    expect(alterationSymbol(2), '##');
    expect(alterationSymbol(null), '?');
    expect(const WrittenPitch('C', 4, 1).name, 'C#4');
    expect(const WrittenPitch('D', 4, -1).name, 'Db4');
    expect(kStepLetters, ['C', 'D', 'E', 'F', 'G', 'A', 'B']);
  });

  test('manual pitch attributes stay with their notehead (not copied)', () {
    for (final k in ['pitch_step', 'pitch_octave', 'pitch_alter', 'pitch_override', 'pitch_verified']) {
      expect(derivedAttributes.contains(k), isTrue, reason: k);
    }
  });

  test('the project page keeps the Step 15 bundle; older projects load without it', () {
    final page = PageRecognition(pageIndex: 0, stages: const {}, pitchJson: _bundle());
    expect(page.pitch!.notes.length, 4);
    final saved = projectPageFromRecognition(page);
    final round = ProjectPage.fromJson(jsonDecode(jsonEncode(saved.toJson())) as Map<String, dynamic>);
    expect(round.pitch, isNotNull);
    final restored = pageFromEngineJson(
      index: 0,
      status: round.status,
      symbols: {'symbols': []},
      pitch: round.pitch,
      restored: true,
    );
    expect(restored.pitch!.ofNotehead('N4')!.displayName, 'G10');
    expect(restored.state(Stage.pitch), StageState.notStarted);
    final old = saved.toJson()..remove('pitch');
    expect(ProjectPage.fromJson(old).pitch, isNull);
    expect(pageFromEngineJson(index: 0, status: old['status'] as Map<String, dynamic>).pitch, isNull);
  });
}
