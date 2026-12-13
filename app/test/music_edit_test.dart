// Step 16.6: pure tests of musical editing (models, requests, staff
// geometry, selection rules, drag state machine, inspector rows, SVG staff
// regions). No widgets are pumped.

import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/music_edit.dart';
import 'package:navasync_app/src/models/preview.dart';
import 'package:navasync_app/src/preview/svg_scene.dart';
import 'package:navasync_app/src/state/score_editor.dart';
import 'package:navasync_app/src/ui/score_editor_ui.dart';

EditableEvent note(String id, {String clef = 'treble', int position = 4, String name = 'B4', int staff = 0}) =>
    EditableEvent(
      id: id,
      kind: 'note',
      provenance: EventProvenance.automatic,
      staffIndex: staff,
      measureId: 'M1',
      measureIndex: 1,
      order: 0,
      clef: clef,
      position: position,
      name: name,
      step: name[0],
      octave: int.parse(name.substring(name.length - 1)),
      type: 'quarter',
    );

StaffSlot slot({double top = 100, double space = 10, int page = 1, double left = 0, double right = 500}) => StaffSlot(
      lineYs: [for (var i = 0; i < 5; i++) top + i * space],
      left: left,
      right: right,
      renderedPage: page,
      sourcePage: 0,
      staffIndex: 0,
      measureId: 'M1',
      musicXmlMeasureId: 'P1-m1',
    );

void main() {
  group('models', () {
    test('events parse from navasync.music_events/1', () {
      final events = parseMusicEvents({
        'format': 'navasync.music_events/1',
        'events': [
          {
            'id': 'N3', 'kind': 'note', 'provenance': 'corrected', 'staff_index': 1, 'measure_id': 'ML2',
            'measure_index': 2, 'order': 412.5, 'verified': true, 'clef': 'bass', 'fifths': -1, 'meter': '3/4',
            'step': 'B', 'octave': 2, 'alter': -1, 'name': 'Bb2', 'midi': 46, 'written_accidental': null,
            'position': 4, 'type': 'eighth', 'dots': 1, 'tuplet': {'actual': 3, 'normal': 2}, 'written': '3/4',
            'pitch_status': 'resolved', 'duration_status': 'resolved', 'warnings': ['w'],
          },
          {'id': 'E100001', 'kind': 'rest', 'provenance': 'inserted', 'type': 'whole', 'full_measure': true},
        ],
      });
      expect(events, hasLength(2));
      final n = events.first;
      expect(n.provenance, EventProvenance.corrected);
      expect(n.isNote, isTrue);
      expect(n.clef, 'bass');
      expect(n.alter, -1);
      expect(n.tuplet, '3:2');
      expect(n.durationLabel, 'Eighth (dotted), tuplet 3:2');
      expect(events.last.provenance, EventProvenance.inserted);
      expect(events.last.fullMeasure, isTrue);
      expect(parseMusicEvents(null), isEmpty);
    });

    test('requests follow the engine protocol', () {
      expect(MusicEditRequests.insertNote(staff: 1, measureId: 'ML2', position: -2, type: 'half', after: 'N4'), {
        'op': 'insert_note', 'staff': 1, 'measure_id': 'ML2', 'position': -2, 'type': 'half', 'dots': 0,
        'accidental': 'none', 'after': 'N4',
      });
      expect(MusicEditRequests.insertRest(staff: 0, measureId: 'M', type: 'eighth', dots: 1, fullMeasure: true),
          {'op': 'insert_rest', 'staff': 0, 'measure_id': 'M', 'type': 'whole', 'dots': 0, 'full_measure': true});
      expect(MusicEditRequests.moveDiatonic(['N1', 'N2'], -3),
          {'op': 'move', 'events': ['N1', 'N2'], 'diatonic': -3, 'accidental_policy': 'context'});
      expect(MusicEditRequests.moveDiatonic(['N1'], 1, keepAccidental: true)['accidental_policy'], 'keep');
      expect(MusicEditRequests.setAccidental(['N1'], AccidentalChoice.doubleFlat)['accidental'], 'double_flat');
      expect(MusicEditRequests.setAccidental(['N1'], AccidentalChoice.context)['accidental'], 'none');
      expect(MusicEditRequests.setDuration(['R1'], dots: 2), {'op': 'set_duration', 'events': ['R1'], 'dots': 2});
      expect(MusicEditRequests.setDuration(['N1'], clearTuplet: true)['tuplet'], isNull);
      expect(MusicEditRequests.setDuration(['N1'], clearTuplet: true).containsKey('tuplet'), isTrue);
      expect(MusicEditRequests.replaceWithRest('N1')['with'], {'kind': 'rest'});
      expect(MusicEditRequests.resetEdits(), {'op': 'reset_edits', 'confirm': true});
      expect(MusicEditRequests.validateOnly(MusicEditRequests.delete(['N1']))['validate_only'], isTrue);
      final r = MusicEditResult.fromJson({'label': 'Delete N1', 'deleted': ['N1']});
      expect(r.deleted, ['N1']);
      expect(r.created, isEmpty);
    });

    test('render config can ask for a clean black score', () {
      const c = RenderConfig();
      expect(c.toRequest()['color_provisional'], isTrue);
      expect(c.copyWith(colorProvisional: false).toRequest()['color_provisional'], isFalse);
    });
  });

  group('pitch arithmetic', () {
    test('staff positions and names under each clef, with ledger lines', () {
      expect(pitchNameAt('treble', 0), 'E4');
      expect(pitchNameAt('treble', 8), 'F5');
      expect(pitchNameAt('treble', -2), 'C4');
      expect(pitchNameAt('treble', 10), 'A5');
      expect(pitchNameAt('bass', 0), 'G2');
      expect(pitchNameAt('bass', 10), 'C4');
      expect(pitchNameAt('alto', 4), 'C4');
      expect(pitchNameAt('tenor', 6), 'C4');
      expect(pitchNameAt('treble', 4, alter: 1), 'B#4');
      expect(pitchNameAt(null, 4), isNull);
      expect(pitchNameAt('percussion', 4), isNull);
      for (final clef in ['treble', 'bass', 'alto', 'tenor']) {
        for (var p = kMinEditPosition; p <= kMaxEditPosition; p++) {
          final n = pitchNameAt(clef, p)!;
          expect(positionOfPitch(clef, n[0], int.parse(n.substring(1))), p, reason: '$clef $p');
        }
      }
      expect(ledgerPositions(4), isEmpty);
      expect(ledgerPositions(-3), [-2]);
      expect(ledgerPositions(-4), [-2, -4]);
      expect(ledgerPositions(12), [10, 12]);
      expect(clampPosition(99), kMaxEditPosition);
    });

    test('staff geometry snaps ordinates to lines and spaces', () {
      final s = slot();
      expect(s.halfSpace, 5);
      expect(s.positionAt(140), 0); // bottom line
      expect(s.positionAt(100), 8); // top line
      expect(s.positionAt(136), 1); // nearest space above the bottom line
      expect(s.positionAt(150), -2); // first ledger line below
      expect(s.yForPosition(4), 120);
      expect(dragSteps(-10, 5), 2);
      expect(dragSteps(7, 5), -1);
      expect(dragSteps(2, 5), 0);
      expect(dragSteps(10, 0), 0);
      final slots = [slot(), slot(top: 300), slot(page: 2)];
      expect(slotAt(slots, 1, 50, 125), same(slots[0]));
      expect(slotAt(slots, 1, 50, 290), same(slots[1]));
      expect(slotAt(slots, 1, 50, 220), isNull); // between the staves, too far from both
      expect(slotAt(slots, 1, 900, 125), isNull);
      expect(slotAt(slots, 2, 50, 125), same(slots[2]));
    });

    test('insertion anchors follow the rendered order', () {
      expect(insertionAnchor([], 10), (after: null, before: null));
      final xs = [('N2', 200.0), ('N1', 100.0)];
      expect(insertionAnchor(xs, 150), (after: 'N1', before: null));
      expect(insertionAnchor(xs, 250), (after: 'N2', before: null));
      expect(insertionAnchor(xs, 50), (after: null, before: 'N1'));
    });
  });

  group('selection', () {
    const ordered = ['N1', 'N2', 'R1', 'N3', 'E100001'];
    test('single, toggle, range, rectangle and retention', () {
      expect(ScoreSelection.click({'N1'}, 'N3', ordered), {'N3'});
      expect(ScoreSelection.click({'N1'}, 'N3', ordered, toggle: true), {'N1', 'N3'});
      expect(ScoreSelection.click({'N1', 'N3'}, 'N3', ordered, toggle: true), {'N1'});
      expect(ScoreSelection.click({'N2'}, 'N3', ordered, range: true, anchor: 'N2'), {'N2', 'R1', 'N3'});
      expect(ScoreSelection.click({}, 'N1', ordered, range: true, anchor: 'E100001'), ordered.toSet());
      expect(ScoreSelection.click({'X'}, 'N2', ordered, range: true, anchor: 'N1', toggle: true), {'X', 'N1', 'N2'});
      expect(ScoreSelection.click({}, 'N2', ordered, range: true), {'N2'}); // no anchor yet
      expect(ScoreSelection.rectangle({'N1'}, ['N2', 'R1']), {'N2', 'R1'});
      expect(ScoreSelection.rectangle({'N1'}, ['N2'], additive: true), {'N1', 'N2'});
      expect(ScoreSelection.retain({'N1', 'N9', 'E100001'}, ordered), {'N1', 'E100001'});
    });
  });

  group('drag state machine', () {
    test('threshold, snapping, valid commit with a shared displacement', () {
      final c = ScoreEditController();
      final events = [note('N1'), note('N2', clef: 'bass', position: 2, name: 'B2'), note('R1')..toString()];
      c.pressNote(events.take(2).toList(), 120, 10, 10, 5);
      expect(c.phase, DragPhase.dragInitiated);
      c.movePointer(118, 11, 12); // under the threshold
      expect(c.phase, DragPhase.dragInitiated);
      expect(c.proposal, isNull);
      c.movePointer(110, 10, 20); // 10 units up = 2 steps
      expect(c.phase, DragPhase.valid);
      expect(c.proposal!.steps, 2);
      expect(c.proposal!.positions, {'N1': 6, 'N2': 4});
      expect(c.proposal!.names, {'N1': 'D5', 'N2': 'D3'}); // each with its own clef
      final p = c.release();
      expect(p, isNotNull);
      expect(c.phase, DragPhase.committing);
      c.committed();
      expect(c.phase, DragPhase.selected);
      expect(c.proposal, isNull);
    });

    test('a click without movement commits nothing', () {
      final c = ScoreEditController()..pressNote([note('N1')], 120, 0, 0, 5);
      expect(c.release(), isNull);
      expect(c.phase, DragPhase.selected);
    });

    test('dragging back to the start commits nothing', () {
      final c = ScoreEditController()..pressNote([note('N1')], 120, 0, 0, 5);
      c.movePointer(100, 0, 30);
      c.movePointer(121, 0, 1);
      expect(c.proposal!.steps, 0);
      expect(c.release(), isNull);
      expect(c.phase, DragPhase.cancelled);
    });

    test('positions outside the editable range or unknown clefs are invalid (atomic)', () {
      final c = ScoreEditController()..pressNote([note('N1', position: 18), note('N2')], 120, 0, 0, 5);
      c.movePointer(100, 0, 50); // +4 steps: N1 → 22 (out of range)
      expect(c.phase, DragPhase.invalid);
      expect(c.proposal!.valid, isFalse);
      expect(c.proposal!.reason, contains('N1'));
      expect(c.release(), isNull); // nothing is committed, not even N2
      final u = ScoreEditController.propose([note('N5', clef: 'percussion')], 1);
      expect(u.valid, isFalse);
      expect(u.reason, contains('clef'));
      expect(ScoreEditController.propose([], 1).valid, isFalse);
    });

    test('Escape / pointer cancel leaves no proposal', () {
      final c = ScoreEditController()..pressNote([note('N1')], 120, 0, 0, 5);
      c.movePointer(100, 0, 30);
      expect(c.dragActive, isTrue);
      c.cancelDrag();
      expect(c.phase, DragPhase.cancelled);
      expect(c.proposal, isNull);
      expect(c.release(), isNull);
    });

    test('rests are not dragged; tools reset the ghost', () {
      final rest = EditableEvent(
          id: 'R1', kind: 'rest', provenance: EventProvenance.automatic, staffIndex: 0, measureId: 'M1',
          measureIndex: 1, order: 0);
      final c = ScoreEditController()..pressNote([rest], 120, 0, 0, 5);
      expect(c.phase, DragPhase.selected);
      expect(c.dragActive, isFalse);
      c.setTool(ScoreTool.insertNote);
      c.moveGhost(slot(), 30, 151);
      expect(c.ghostPosition, -2);
      c.setTool(ScoreTool.select);
      expect(c.ghostSlot, isNull);
      c.setDots(7);
      expect(c.dots, 3);
    });
  });

  group('inspector', () {
    test('mixed values for multiple selections', () {
      final rows = Map.fromEntries(MusicInspector.rows([note('N1'), note('N2', name: 'C5')])
          .map((r) => MapEntry(r.$1, r.$2)));
      expect(rows['Selected'], '2 events');
      expect(rows['Pitch'], 'Mixed');
      expect(rows['Duration'], 'Quarter');
      expect(rows['Clef'], 'treble');
      expect(rows['Accidental'], 'From context');
      expect(MusicInspector.rows([]), isEmpty);
    });
  });

  group('svg staff regions', () {
    test('staff lines per rendered measure, ledger lines ignored', () {
      const svg = '''
<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1000 400">
  <g class="system">
    <g id="P1-m1" class="measure">
      <g id="s1" class="staff">
        <path d="M10 100 L400 100" stroke-width="2"/><path d="M10 110 L400 110" stroke-width="2"/>
        <path d="M10 120 L400 120" stroke-width="2"/><path d="M10 130 L400 130" stroke-width="2"/>
        <path d="M10 140 L400 140" stroke-width="2"/>
        <g class="ledgerLines below"><path d="M50 150 L70 150" stroke-width="2"/></g>
      </g>
      <g id="s2" class="staff">
        <path d="M10 200 L400 200" stroke-width="2"/><path d="M10 210 L400 210" stroke-width="2"/>
        <path d="M10 220 L400 220" stroke-width="2"/><path d="M10 230 L400 230" stroke-width="2"/>
        <path d="M10 240 L400 240" stroke-width="2"/>
      </g>
    </g>
    <g id="P1-m2" class="measure">
      <g id="s3" class="staff">
        <path d="M400 100 L800 100" stroke-width="2"/><path d="M400 110 L800 110" stroke-width="2"/>
        <path d="M400 120 L800 120" stroke-width="2"/><path d="M400 130 L800 130" stroke-width="2"/>
        <path d="M400 140 L800 140" stroke-width="2"/>
      </g>
    </g>
  </g>
</svg>''';
      final scene = buildSvgScene(svg);
      final r = scene.staffRegions;
      expect(r, hasLength(3));
      expect(r[0].measureId, 'P1-m1');
      expect(r[0].ordinal, 0);
      expect(r[0].lineYs, [100, 110, 120, 130, 140]);
      expect(r[0].left, 10);
      expect(r[0].right, 400);
      expect(r[1].ordinal, 1);
      expect(r[1].lineYs.first, 200);
      expect(r[2].measureId, 'P1-m2');
      expect(r[2].ordinal, 0);
      expect(r[2].left, 400);
    });
  });
}
