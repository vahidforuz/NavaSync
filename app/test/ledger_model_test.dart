// Step 14 models: pure Dart unit tests of the ledger line / extended staff
// geometry parsing, helpers and persistence form (no widgets, no engine).

import 'dart:convert';
import 'dart:ui';

import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/pipeline.dart';
import 'package:navasync_app/src/models/recognition.dart';
import 'package:navasync_app/src/project/project_file.dart';
import 'package:navasync_app/src/state/app_state.dart';
import 'package:navasync_app/src/state/correction.dart';

RecognizedSymbol _sym(String id, String type, String subtype, Rect r,
        {Map<String, double> attributes = const {}, String status = 'recognized', int staff = 0}) =>
    RecognizedSymbol.fromJson({
      'id': id,
      'type': type,
      'subtype': subtype,
      'status': status,
      'staff_index': staff,
      'confidence': 0.9,
      'bounds': {'x': r.left, 'y': r.top, 'width': r.width, 'height': r.height},
      'center': [r.center.dx, r.center.dy],
      'attributes': attributes,
    });

SymbolRelationship _link(String ledger, String head) => SymbolRelationship.fromJson(
    {'from': ledger, 'to': head, 'kind': 'ledger_line_notehead', 'confidence': 0.9, 'ambiguous': false, 'manual': false});

/// The engine's Step 14 bundle for: N1 at position 12 (ledger 10 inferred,
/// 12 detected as G1), N2 ambiguous between staves 0 and 1.
Map<String, dynamic> _bundle() => {
      'extended_staff_geometry': {
        'format': 'navasync.extended_staff_geometry/1',
        'staves': [
          {
            'staff_index': 0,
            'min_position': -4,
            'max_position': 12,
            'observed_ledger_positions': [12],
            'inferred_ledger_positions': [10],
            'ambiguous_noteheads': 1,
          },
        ],
        'noteheads': [
          {
            'notehead': 'N1',
            'staff_index': 0,
            'staff_assignment': 'automatic',
            'position_continuous': 12.08,
            'position': 12,
            'residual': 0.08,
            'uncertainty': 0.3,
            'reference': 'ledger_line',
            'required_ledgers': [
              {'position': 10, 'y': 40.0, 'evidence': 'inferred', 'ledger_line': null},
              {'position': 12, 'y': 30.0, 'evidence': 'detected', 'ledger_line': 'G1'},
            ],
            'ledger_lines': ['G1'],
            'warnings': ['ledger line at position 10 not found'],
          },
          {
            'notehead': 'N2',
            'staff_index': 0,
            'staff_assignment': 'ambiguous',
            'position_continuous': -4.1,
            'position': -4,
            'residual': -0.1,
            'uncertainty': 0.5,
            'reference': 'extrapolated',
            'required_ledgers': [
              {'position': -2, 'y': 120.0, 'evidence': 'inferred', 'ledger_line': null},
              {'position': -4, 'y': 130.0, 'evidence': 'inferred', 'ledger_line': null},
            ],
            'ledger_lines': [],
            'warnings': [],
          },
        ],
        'warnings': [],
      },
      'staff_assignment': {
        'format': 'navasync.staff_assignment/1',
        'noteheads': [
          {
            'notehead': 'N2',
            'staff_index': 0,
            'recognized_staff_index': 0,
            'status': 'ambiguous',
            'candidates': [
              {'staff_index': 0, 'score': 1.2, 'position': -4, 'ledgers_required': 2, 'ledgers_found': 0, 'stem_support': false},
              {'staff_index': 1, 'score': 1.1, 'position': 12, 'ledgers_required': 2, 'ledgers_found': 0, 'stem_support': false},
            ],
          },
        ],
      },
      'ledger_lines': {
        'format': 'navasync.ledger_lines/1',
        'ledger_lines': [
          {
            'id': 'G1',
            'staff_index': 0,
            'position': 12,
            'position_continuous': 12.02,
            'residual': 0.02,
            'evidence': 'detected',
            'noteheads': ['N1'],
            'warnings': [],
          },
        ],
      },
    };

void main() {
  group('Step 14 pipeline constants', () {
    test('stage, views and JSON kinds mirror navasync_c.h', () {
      expect(Stage.ledgerLines.id, 13);
      expect(Stage.ledgerLines.step, 14);
      expect(Stage.barlines.step, 12);
      expect(Stage.ledgerLines.engineName, 'ledger_lines');
      expect(Stage.byName('ledger_lines'), Stage.ledgerLines);
      expect(Stage.last, Stage.ledgerLines);
      expect(Stage.ledgerLines.isRecognition, isTrue);
      expect(ScoreView.ledgerLines.code, 19);
      expect(ScoreView.extendedStaff.code, 20);
      expect(ScoreView.ledgerLines.requires, Stage.ledgerLines);
      expect(ScoreView.extendedStaff.isEngineOverlay, isTrue);
      expect([
        JsonKind.ledgerLines,
        JsonKind.ledgerAssociations,
        JsonKind.extendedStaffGeometry,
        JsonKind.staffAssignment,
        JsonKind.ledgerReport,
      ], [21, 22, 23, 24, 25]);
      expect(SymbolKind.parse('ledger_line'), SymbolKind.ledgerLine);
      expect(SymbolKind.ledgerLine.stage, Stage.ledgerLines);
      expect(OverlayLayer.forKind(SymbolKind.ledgerLine), OverlayLayer.ledgerLines);
      expect(subtypesOf(SymbolKind.ledgerLine), ['above', 'below']);
      expect(regionStageNames.containsKey('ledger_lines'), isTrue);
      expect(CorrectionTool.addLedgerLine.logicalKey, isNotNull);
      // Engine-derived ledger attributes are not sent back as user values.
      for (final k in ['position', 'position_continuous', 'residual', 'interline']) {
        expect(derivedAttributes.contains(k), isTrue, reason: k);
      }
      expect(derivedAttributes.contains('left_x'), isFalse);
    });

    test('position convention', () {
      expect(isLedgerPosition(10), isTrue);
      expect(isLedgerPosition(-2), isTrue);
      expect(isLedgerPosition(8), isFalse);
      expect(isLedgerPosition(11), isFalse);
      expect(isLedgerPosition(-1), isFalse);
      expect(staffPositionLabel(0), 'line 1');
      expect(staffPositionLabel(8), 'line 5');
      expect(staffPositionLabel(1), 'space 1');
      expect(staffPositionLabel(10), 'ledger 1 above');
      expect(staffPositionLabel(12), 'ledger 2 above');
      expect(staffPositionLabel(-2), 'ledger 1 below');
      expect(staffPositionLabel(-6), 'ledger 3 below');
    });
  });

  group('ledger geometry model', () {
    final head1 = _sym('N1', 'notehead', 'filled', const Rect.fromLTWH(100, 24, 14, 12));
    final head2 = _sym('N2', 'notehead', 'filled', const Rect.fromLTWH(200, 124, 14, 12));
    final g1 = _sym('G1', 'ledger_line', 'above', const Rect.fromLTWH(94, 29, 26, 2),
        attributes: {'position': 12, 'position_continuous': 12.02, 'residual': 0.02, 'left_x': 94, 'left_y': 30, 'right_x': 119, 'right_y': 30});
    final stray = _sym('G2', 'ledger_line', 'above', const Rect.fromLTWH(300, 29, 26, 2),
        status: 'ambiguous', attributes: {'position': 12, 'alternative_staff': 1});
    final odd = _sym('G3', 'ledger_line', 'above', const Rect.fromLTWH(400, 35, 26, 2), attributes: {'position': 11});

    PageRecognition page() => PageRecognition(
          pageIndex: 0,
          stages: const {},
          symbols: [head1, head2, g1, stray, odd],
          relationships: [_link('G1', 'N1')],
          ledgerJson: _bundle(),
        );

    test('parses positions, evidence and staff candidates', () {
      final lg = page().ledgerGeometry!;
      final n1 = lg.notehead('N1')!;
      expect(n1.position, 12);
      expect(n1.continuousPosition, closeTo(12.08, 1e-9));
      expect(n1.residual, closeTo(0.08, 1e-9));
      expect(n1.assignment, StaffAssignment.automatic);
      expect(n1.reference, 'ledger_line');
      expect([for (final r in n1.requiredLedgers) r.evidence], [LedgerEvidence.inferred, LedgerEvidence.detected]);
      // An inferred position has no physical line.
      expect(n1.requiredLedgers.first.ledgerId, isNull);
      expect(n1.hasMissingEvidence, isTrue);
      expect(n1.warnings, isNotEmpty);
      final n2 = lg.notehead('N2')!;
      expect(n2.assignment, StaffAssignment.ambiguous);
      expect([for (final c in n2.candidates) c.staffIndex], [0, 1]);
      expect(n2.candidates[1].position, 12);
      expect(lg.ambiguous.map((n) => n.notehead), ['N2']);
      expect(lg.missingEvidence.map((n) => n.notehead).toSet(), {'N1', 'N2'});
      expect(lg.staves.single.inferred, [10]);
      expect(lg.staves.single.observed, [12]);
      expect(lg.ledgerLine('G1')!.evidence, LedgerEvidence.detected);
      expect(lg.ledgerLine('G1')!.noteheads, ['N1']);
    });

    test('association helpers and warnings follow the relationships', () {
      final pr = page();
      expect(pr.ledgerNoteheads('G1'), ['N1']);
      expect(pr.noteheadLedgers('N1'), ['G1']);
      expect(pr.ledgerNoteheads('G2'), isEmpty);
      expect(pr.ledgerWarnings(g1), isEmpty);
      final w = pr.ledgerWarnings(stray);
      expect(w, contains('no associated notehead'));
      expect(w, contains('uncertain detection'));
      expect(w, contains('could also belong to staff 2'));
      expect(pr.ledgerWarnings(odd).first, startsWith('not at a ledger position'));
    });

    test('missing or malformed data degrades to empty geometry', () {
      final empty = LedgerGeometry.fromBundle(const {});
      expect(empty.noteheads, isEmpty);
      expect(empty.ledgerLines, isEmpty);
      expect(LedgerEvidence.parse('bogus'), LedgerEvidence.inferred);
      expect(StaffAssignment.parse(null), StaffAssignment.unassigned);
      expect(PageRecognition(pageIndex: 0, stages: const {}).ledgerGeometry, isNull);
    });

    test('the project page keeps the Step 14 bundle; older projects load without it', () {
      final saved = projectPageFromRecognition(page());
      final round = ProjectPage.fromJson(jsonDecode(jsonEncode(saved.toJson())) as Map<String, dynamic>);
      expect(round.ledger, isNotNull);
      final restored = pageFromEngineJson(
          index: 0,
          status: round.status,
          symbols: {'symbols': []},
          ledger: round.ledger,
          restored: true);
      expect(restored.ledgerGeometry!.notehead('N1')!.position, 12);
      final old = saved.toJson()..remove('ledger');
      expect(ProjectPage.fromJson(old).ledger, isNull);
    });
  });
}
