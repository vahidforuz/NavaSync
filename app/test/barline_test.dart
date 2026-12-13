// Step 12 in the application: the barline stage, its overlay layers and
// views, measure loading and selection, the inspector, the "Add barline"
// tool (assisted detection with repeat dots) and measure corrections
// (splitting and merging through barlines, pinning a symbol to a measure),
// all through the real engine (no mocks).

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/pipeline.dart';
import 'package:navasync_app/src/models/recognition.dart';
import 'package:navasync_app/src/state/app_state.dart';
import 'package:navasync_app/src/state/correction.dart';

import 'support/fixtures.dart';
import 'support/harness.dart';

RecognizedSymbol _sym(String id, String type, String subtype, Rect r, {Map<String, double> attributes = const {}}) =>
    RecognizedSymbol.fromJson({
      'id': id,
      'type': type,
      'subtype': subtype,
      'staff_index': 0,
      'confidence': 0.9,
      'bounds': {'x': r.left, 'y': r.top, 'width': r.width, 'height': r.height},
      'center': [r.center.dx, r.center.dy],
      'attributes': attributes,
    });

SymbolRelationship _dot(String from, String to) =>
    SymbolRelationship.fromJson({'from': from, 'to': to, 'kind': 'repeat_dot_barline', 'confidence': 0.9});

Map<String, dynamic> _boundary(String key, double x, {String source = 'observed', List<String> ids = const []}) => {
      'key': key,
      'source': source,
      'barline_ids': ids,
      'type': source == 'inferred' ? 'none' : 'single',
      'staff_ids': ['staff_001', 'staff_002'],
      'complete': true,
      'x_left': x - 1,
      'x_right': x + 1,
      'verified': false,
      'uncertainty': source == 'inferred' ? 0.6 : 0.05,
      'warnings': source == 'inferred' ? ['no barline at the end of the system'] : <String>[],
    };

void main() {
  group('barline and measure model', () {
    test('types, kinds, stage, views and layers', () {
      expect(barlineTypes, ['single', 'double', 'final', 'start_repeat', 'end_repeat', 'end_start_repeat', 'unknown']);
      expect(subtypesOf(SymbolKind.barline), barlineTypes);
      expect(SymbolKind.parse('barline'), SymbolKind.barline);
      expect(SymbolKind.parse('repeat_dot'), SymbolKind.repeatDot);
      expect(SymbolKind.barline.stage, Stage.barlines);
      expect(SymbolKind.repeatDot.stage, Stage.barlines);
      expect(Stage.last, Stage.ledgerLines);
      expect(Stage.barlines.id, 12);
      expect(Stage.barlines.label, 'Barline and Measure Detection');
      expect(Stage.byName('barlines'), Stage.barlines);
      expect(ScoreView.barlines.code, 17);
      expect(ScoreView.measures.code, 18);
      expect(ScoreView.measures.requires, Stage.barlines);
      expect(OverlayLayer.forKind(SymbolKind.barline), OverlayLayer.barlines);
      expect(OverlayLayer.forKind(SymbolKind.repeatDot), OverlayLayer.repeatDots);
      expect(barlineDotSides('end_repeat'), (true, false));
      expect(barlineDotSides('start_repeat'), (false, true));
      expect(barlineDotSides('end_start_repeat'), (true, true));
      expect(barlineDotSides('final'), (false, false));
      expect(regionStageNames.keys, contains('barlines'));
    });

    test('barline attributes, dots and warnings follow corrections', () {
      final bar = _sym('L1', 'barline', 'end_repeat', const Rect.fromLTWH(200, 100, 10, 160), attributes: {
        'first_staff': 0,
        'last_staff': 1,
        'system_start': 0,
        'connected': 1,
        'lines': 2,
        'line0_x': 202,
        'line0_width': 2,
        'line0_top_y': 100,
        'line0_bottom_y': 259,
        'line0_heavy': 0,
        'line1_x': 207,
        'line1_width': 5,
        'line1_top_y': 100,
        'line1_bottom_y': 259,
        'line1_heavy': 1,
      });
      expect(bar.firstStaff, 0);
      expect(bar.lastStaff, 1);
      expect(bar.systemStart, isFalse);
      expect(bar.barlineLines.map((l) => l.heavy), [false, true]);
      final left = _sym('D1', 'repeat_dot', 'dot', const Rect.fromLTWH(190, 120, 4, 4));
      final right = _sym('D2', 'repeat_dot', 'dot', const Rect.fromLTWH(220, 120, 4, 4));
      PageRecognition page(List<SymbolRelationship> rels, List<RecognizedSymbol> extra) =>
          PageRecognition(pageIndex: 0, stages: const {}, symbols: [bar, ...extra], relationships: rels);
      expect(page([_dot('D1', 'L1')], [left]).barlineWarnings(bar), isEmpty);
      expect(page([_dot('D1', 'L1')], [left]).repeatDotsOf('L1'), ['D1']);
      expect(page([_dot('D1', 'L1')], [left]).dotBarline('D1'), 'L1');
      expect(page([], []).barlineWarnings(bar), contains('repeat dots expected on the left are missing'));
      expect(page([_dot('D1', 'L1'), _dot('D2', 'L1')], [left, right]).barlineWarnings(bar),
          contains('repeat dots on the right do not match the type'));
      final unknown = _sym('L2', 'barline', 'unknown', const Rect.fromLTWH(300, 100, 3, 60));
      expect(page([], [unknown]).barlineWarnings(unknown), contains('type not determined'));
    });

    test('measures: numbering, boundaries, flags, symbol lookup and project round trip', () {
      final json = {
        'format': 'navasync.measures/1',
        'first_logical_index': 5,
        'numbering_provisional': true,
        'systems': [
          {'system_id': 'system_001', 'grouping_uncertain': true},
        ],
        'measures': [
          {
            'id': 'ML1',
            'logical_index': 5,
            'displayed_number': null,
            'system_id': 'system_001',
            'staff_ids': ['staff_001', 'staff_002'],
            'left_boundary': _boundary('L1', 100, ids: ['L1']),
            'right_boundary': _boundary('L2', 400, ids: ['L2']),
            'regions': [
              {
                'staff_id': 'staff_001',
                'bounds': {'x': 101, 'y': 90, 'width': 298, 'height': 60},
                'original_bounds': {'x': 103, 'y': 92, 'width': 298, 'height': 60},
                'symbol_ids': ['N1', 'S1'],
              },
              {
                'staff_id': 'staff_002',
                'bounds': {'x': 101, 'y': 200, 'width': 298, 'height': 60},
                'original_bounds': {'x': 103, 'y': 202, 'width': 298, 'height': 60},
                'symbol_ids': <String>[],
              },
            ],
            'symbol_ids': ['N1', 'S1'],
            'boundary_status': 'resolved',
            'possible_pickup': true,
            'empty': false,
          },
          {
            'id': 'ML2',
            'logical_index': 6,
            'system_id': 'system_001',
            'staff_ids': ['staff_001', 'staff_002'],
            'left_boundary': _boundary('L2', 400, ids: ['L2']),
            'right_boundary': _boundary('system_001:end', 700, source: 'inferred'),
            'regions': <Map<String, dynamic>>[],
            'symbol_ids': <String>[],
            'boundary_status': 'inferred',
            'empty': true,
          },
        ],
        'unassigned_symbol_ids': ['C1'],
      };
      final ms = MeasureSet.fromJson(json);
      expect(ms.firstLogicalIndex, 5);
      expect(ms.provisional, isTrue);
      expect(ms.uncertainSystems, {'system_001'});
      expect(ms.unassigned, ['C1']);
      expect(ms.measures.map((m) => m.logicalIndex), [5, 6]);
      final m1 = ms.byId('ML1')!;
      expect(m1.possiblePickup, isTrue);
      expect(m1.uncertain, isFalse);
      expect(m1.boundsIn(CoordinateSpace.processed), const Rect.fromLTWH(101, 90, 298, 170));
      expect(m1.boundsIn(CoordinateSpace.original).topLeft, const Offset(103, 92));
      final m2 = ms.byId('ML2')!;
      expect(m2.right.inferred, isTrue, reason: 'an inferred boundary is never a detection');
      expect(m2.right.barlineIds, isEmpty);
      expect(m2.empty, isTrue);
      expect(m2.uncertain, isTrue);
      expect(ms.ofSymbol('S1')!.id, 'ML1');
      expect(ms.ofSymbol('C1'), isNull);
      expect(ms.ofBarline('L2').map((m) => m.id), ['ML1', 'ML2']);

      // Saved with the project and restored.
      final pr = pageFromEngineJson(index: 0, status: const {'stages': []}, measures: json);
      expect(pr.measures!.measures, hasLength(2));
      final saved = projectPageFromRecognition(pr);
      expect(saved.measures, same(json));
      final restored = pageFromEngineJson(
          index: 0, status: saved.status, measures: saved.toJson()['measures'] as Map<String, dynamic>, restored: true);
      expect(restored.measures!.byId('ML2')!.right.inferred, isTrue);
    });
  });

  group('barlines and measures in the application', () {
    late Fixtures fx;
    setUpAll(() async => fx = await Fixtures.create());

    Future<Harness> ready(WidgetTester tester) async {
      final h = await Harness.start(tester, size: const Size(1600, 1000));
      final s = h.state;
      await h.run(() => s.openDocument(fx.singlePage));
      await h.idle();
      await h.run(() => s.runCurrentPage(Stage.last, RunMode.upTo));
      await h.idle();
      await h.waitFor(() => find.byKey(const ValueKey('interaction-original')).evaluate().isNotEmpty, what: 'page');
      return h;
    }

    Offset screenOf(WidgetTester tester, Offset imagePoint) =>
        tester.renderObject<RenderBox>(find.byKey(const ValueKey('interaction-original'))).localToGlobal(imagePoint);

    /// An internal barline on staff 0 with measures on both sides.
    RecognizedSymbol internalBarline(PageRecognition pr) => pr.symbols.firstWhere((x) =>
        x.kind == SymbolKind.barline &&
        x.firstStaff == 0 &&
        !x.systemStart &&
        pr.measures!.ofBarline(x.id).length == 2);

    testWidgets('stage 12 runs; layers, views, measure selection and inspector', (tester) async {
      final h = await ready(tester);
      final s = h.state;
      final pr = s.current!;
      expect(pr.stages[Stage.barlines]!.state, StageState.completed);
      await h.tap(find.text('Pipeline'));
      await h.settle();
      await tester.scrollUntilVisible(find.byKey(const ValueKey('stage-barlines')), 40,
          scrollable: find.descendant(of: find.byKey(const ValueKey('pipeline-stages')), matching: find.byType(Scrollable)).first);
      expect(find.descendant(of: find.byKey(const ValueKey('stage-barlines')), matching: find.text('12. Barline and Measure Detection')),
          findsOneWidget);

      final bars = pr.symbols.where((x) => x.kind == SymbolKind.barline).toList();
      expect(bars, isNotEmpty);
      for (final b in bars) {
        expect(barlineTypes, contains(b.subtype), reason: b.id);
        expect(b.hasConfidence, isTrue);
        expect(b.lastStaff, greaterThanOrEqualTo(b.firstStaff));
        expect(b.barlineLines, isNotEmpty);
      }
      final ms = pr.measures!;
      expect(ms.measures, isNotEmpty);
      expect(ms.provisional, isFalse);
      expect(ms.firstLogicalIndex, 1);
      expect([for (final m in ms.measures) m.logicalIndex], [for (var i = 0; i < ms.measures.length; i++) i + 1],
          reason: 'logical numbering is sequential');
      // The grand staff shares measures.
      expect(ms.measures.first.staffIds, hasLength(2));

      for (final layer in [OverlayLayer.barlines, OverlayLayer.repeatDots, OverlayLayer.measures,
          OverlayLayer.measureNumbers, OverlayLayer.uncertainBoundaries]) {
        expect(s.overlays[layer], isTrue, reason: layer.label);
        s.setOverlay(layer, false);
        await tester.pump();
        expect(s.overlays[layer], isFalse);
        s.setOverlay(layer, true);
        await tester.pump();
      }

      for (final view in [ScoreView.barlines, ScoreView.measures]) {
        s.setPrimaryView(view);
        await tester.pump();
        await h.waitFor(() => s.imageSlot(0, view)?.image != null || s.imageSlot(0, view)?.error != null,
            what: view.label);
        expect(s.imageSlot(0, view)!.error, isNull);
      }
      s.setPrimaryView(ScoreView.original);
      await h.idle();
      await h.waitFor(() => find.byKey(const ValueKey('interaction-original')).evaluate().isNotEmpty, what: 'page');

      // A click inside a measure, away from symbols, selects the measure.
      final m = ms.measures.firstWhere((x) => x.regions.isNotEmpty && !x.empty);
      final region = m.regions.first.originalBounds;
      Offset? empty;
      for (var dx = 0.15; dx < 0.9 && empty == null; dx += 0.05) {
        final p = Offset(region.left + dx * region.width, region.top + 2);
        // Away from symbols and from key/time signatures (selected first).
        if (s.symbolAt(p, CoordinateSpace.original, tolerance: 4) == null &&
            s.signatureAt(p, CoordinateSpace.original, tolerance: 4) == null) {
          empty = p;
        }
      }
      expect(empty, isNotNull);
      s.centerOn(region);
      await tester.pump();
      s.setTool(ViewerTool.select);
      await tester.pump();
      await tester.tapAt(screenOf(tester, empty!));
      await tester.pump();
      expect(s.selectedMeasure, m.id);
      expect(s.selection, isEmpty);
      await h.tap(find.text('Inspector'));
      await h.settle();
      final details = find.byKey(ValueKey('measure-details-${m.id}'));
      expect(details, findsOneWidget);
      for (final label in ['Logical number', 'Staves', 'Left boundary', 'Right boundary', 'Boundary status',
          'Possible pickup', 'Empty', 'Measure warnings']) {
        expect(find.descendant(of: details, matching: find.text(label)), findsWidgets, reason: label);
      }

      // A barline's inspector shows its type, staves and measures.
      final b = internalBarline(pr);
      s.select(b.id);
      await tester.pump();
      expect(s.selectedMeasure, isNull);
      final bd = find.byKey(ValueKey('details-${b.id}'));
      expect(bd, findsOneWidget);
      for (final label in ['Barline type', 'Staves', 'System start', 'Lines', 'Repeat dots', 'Bounds measures']) {
        expect(find.descendant(of: bd, matching: find.text(label)), findsWidgets, reason: label);
      }
      // A notehead shows the measure it belongs to.
      final head = pr.symbols.firstWhere((x) => x.kind == SymbolKind.notehead && ms.ofSymbol(x.id) != null);
      s.select(head.id);
      await tester.pump();
      expect(find.byKey(ValueKey('symbol-measure-${ms.ofSymbol(head.id)!.id}')), findsOneWidget);
    });

    testWidgets('delete merges, assisted add splits, staves, pin, undo/redo', (tester) async {
      final h = await ready(tester);
      final s = h.state;
      s.setMode(InteractionMode.correction);
      await tester.pump();
      final pr0 = s.current!;
      final count = pr0.measures!.measures.length;
      final bar = internalBarline(pr0);
      final measuresOfBar = pr0.measures!.ofBarline(bar.id);
      // The sample draws barlines staff by staff: the system's barlines at
      // this position (one per staff of the grand staff).
      final il = bar.attributes['interline'] ?? 18;
      final group = [
        for (final x in pr0.symbols)
          if (x.kind == SymbolKind.barline && x.firstStaff <= 1 && (x.center.dx - bar.center.dx).abs() < il) x.id
      ];
      expect(group, isNotEmpty);

      // Deleting only one staff's barline leaves the staves disagreeing:
      // the grouping is flagged, not silently merged.
      if (group.length > 1) {
        expect(s.deleteSymbols([bar.id]), isTrue);
        expect(s.current!.measures!.uncertainSystems, isNotEmpty);
        s.undoCorrection();
        expect(s.current!.measures!.measures.length, count);
      }

      // Deleting the system's barline merges its two measures.
      expect(s.deleteSymbols(group), isTrue);
      expect(s.current!.measures!.measures.length, count - 1);
      s.undoCorrection();
      expect(s.current!.measures!.measures.length, count);
      s.redoCorrection();
      expect(s.current!.measures!.measures.length, count - 1);

      // Click with "Add barline": the detector finds it again (type, staves).
      await tester.sendKeyEvent(LogicalKeyboardKey.keyL);
      await tester.pump();
      expect(s.correctionTool, CorrectionTool.addBarline);
      s.centerOn(bar.originalBounds);
      await tester.pump();
      await tester.tapAt(screenOf(tester, bar.originalCenter));
      await h.waitFor(() => s.draft != null && !s.correctionBusy, what: 'proposal');
      final d = s.draft!;
      expect(d.kind, SymbolKind.barline, reason: d.message);
      expect(d.subtype, bar.subtype, reason: d.message);
      expect((d.bounds.center.dx - bar.center.dx).abs(), lessThan(6));
      expect(d.attributes['first_staff'], 0);
      expect(find.byKey(const ValueKey('draft-barline-first-staff')), findsOneWidget);
      expect(find.byKey(const ValueKey('draft-barline-last-staff')), findsOneWidget);
      // One barline through both staves of the grand staff.
      s.updateDraft((x) {
        x.attributes['first_staff'] = 0;
        x.attributes['last_staff'] = 1;
      });
      await tester.pump();
      await tester.sendKeyEvent(LogicalKeyboardKey.enter);
      await tester.pump();
      expect(s.draft, isNull);
      var pr = s.current!;
      final added = pr.symbols.firstWhere((x) => x.kind == SymbolKind.barline && x.isManual);
      expect(added.hasConfidence, isFalse, reason: 'manual barlines have no confidence');
      expect(pr.measures!.measures.length, count, reason: 'the measure is split again');
      expect(pr.symbol(added.id)!.lastStaff, 1);

      // Staves spanned can be corrected.
      expect(s.editSymbol(added.id, attributes: {'first_staff': 0, 'last_staff': 0}), isTrue);
      pr = s.current!;
      expect(pr.symbol(added.id)!.lastStaff, 0);
      s.undoCorrection();
      expect(s.current!.symbol(added.id)!.lastStaff, 1);

      // Type change; lines follow it.
      expect(s.editSymbol(added.id, subtype: 'double'), isTrue);
      expect(s.current!.symbol(added.id)!.barlineLines, hasLength(2));
      s.undoCorrection();

      // Pin a notehead of the left measure to the right one, then unpin.
      pr = s.current!;
      final left = pr.measures!.ofBarline(added.id).firstWhere((m) => m.right.barlineIds.contains(added.id));
      final right = pr.measures!.ofBarline(added.id).firstWhere((m) => m.left.barlineIds.contains(added.id));
      expect(measuresOfBar.map((m) => m.logicalIndex), [left.logicalIndex, right.logicalIndex]);
      final head = left.symbolIds.firstWhere((id) => pr.symbol(id)?.kind == SymbolKind.notehead);
      expect(s.editSymbol(head, attributes: {'measure_anchor': (right.left.xRight + right.right.xLeft) / 2}), isTrue);
      expect(s.current!.measures!.ofSymbol(head)!.id, right.id);
      expect(s.editSymbol(head, attributes: {'measure_anchor': null}), isTrue);
      expect(s.current!.measures!.ofSymbol(head)!.id, left.id);
      expect(s.current!.symbol(head)!.attributes.containsKey('measure_anchor'), isFalse);

      // Deleting the manual barline merges again; undo restores it.
      expect(s.deleteSymbols([added.id]), isTrue);
      expect(s.current!.measures!.measures.length, count - 1);
      s.undoCorrection();
      expect(s.current!.symbol(added.id), isNotNull);
      expect(s.current!.measures!.measures.length, count);
    });
  });
}
