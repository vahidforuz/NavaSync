// End-to-end GUI workflow on real, freely licensed scores (fetched by
// tools/fetch_test_scores.sh into test-scores/; skipped when absent).
//
// For every valid score: import, display the original, run the complete
// pipeline on every page, render every intermediate view, display overlays,
// select and inspect a symbol, save the project, close and reopen it, and
// export the results. GUI failures fail the test; recognition quality is
// recorded (test-scores/gui_e2e_report.json), not asserted, because the
// engine was tuned on synthetic pages only (docs/evaluation.md).

import 'dart:convert';
import 'dart:io';

import 'package:flutter/material.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/pipeline.dart';
import 'package:navasync_app/src/models/recognition.dart';
import 'package:path/path.dart' as p;

import 'support/harness.dart';

String? _scoresDir() {
  var d = p.absolute(Directory.current.path);
  for (var i = 0; i < 4; i++) {
    final c = p.join(d, 'test-scores');
    if (Directory(c).existsSync()) return c;
    d = p.dirname(d);
  }
  return null;
}

const _scores = <(String, String)>[
  ('single_page_piano.png', 'single-page piano (grand staff), 300 dpi PNG'),
  ('wtk1-fugue1-a4.pdf', 'multi-page piano PDF (2 pages)'),
  ('bwv-1001_1-a4.pdf', 'treble clef violin PDF (3 pages)'),
  ('bwv1007-a4.pdf', 'bass clef cello PDF (6 pages)'),
  ('scanned_fugue.png', 'simulated scan (grey paper, blur, noise, JPEG, 0.8° skew)'),
  ('low_res_violin.png', 'low resolution (72 dpi)'),
  ('rotated_cello.png', 'slightly rotated (2.5°)'),
];

void main() {
  final dir = _scoresDir();
  final report = <String, dynamic>{};

  tearDownAll(() {
    if (dir == null) return;
    File(p.join(dir, 'gui_e2e_report.json')).writeAsStringSync(const JsonEncoder.withIndent('  ').convert(report));
  });

  for (final (file, description) in _scores) {
    testWidgets('workflow: $description', (tester) async {
      if (dir == null || !File(p.join(dir, file)).existsSync()) {
        markTestSkipped('run tools/fetch_test_scores.sh first');
        return;
      }
      final h = await Harness.start(tester, size: const Size(1700, 1050));
      final s = h.state;
      final path = p.join(dir, file);
      final entry = <String, dynamic>{'description': description};
      final sw = Stopwatch()..start();

      // 1-2. Import and display the original score.
      expect(await h.run(() => s.openDocument(path)), isTrue, reason: s.lastError);
      await h.idle();
      await h.waitFor(() => s.imageSlot(0, ScoreView.original)?.image != null, what: 'original image');
      entry['pages'] = s.pageCount;

      // 3. Complete pipeline on every page.
      final ok = await h.run(() => s.runAllPages());
      await h.idle();
      entry['run_ok'] = ok;
      entry['run_seconds'] = sw.elapsedMilliseconds / 1000;
      final pages = <Map<String, dynamic>>[];
      for (var i = 0; i < s.pageCount; i++) {
        final pr = s.page(i)!;
        final counts = <String, int>{};
        for (final x in pr.symbols) {
          counts[x.kind.engineName] = (counts[x.kind.engineName] ?? 0) + 1;
        }
        pages.add({
          'page': i + 1,
          'stages_completed': Stage.values.where((st) => pr.state(st) == StageState.completed).length,
          'errors': pr.errors,
          'staves': pr.geometry?.staves.length ?? 0,
          'interline': pr.geometry?.globalInterline,
          'skew_deg': pr.geometry?.skewAngle,
          'symbols': counts,
          'relationships': pr.relationships.length,
          'warnings': pr.warnings.length,
          'mean_confidence': pr.symbols.isEmpty
              ? null
              : pr.symbols.fold<double>(0, (a, x) => a + x.confidence) / pr.symbols.length,
          'processing_ms': Stage.values.fold<double>(0, (a, st) => a + (pr.stages[st]?.elapsedMs ?? 0)),
        });
      }
      entry['page_results'] = pages;

      // 4. Intermediate results of page 1 (every view the engine provides).
      final failedViews = <String>[];
      for (final v in ScoreView.values) {
        s.setPrimaryView(v);
        await tester.pump();
        await h.waitFor(() {
          final slot = s.imageSlot(0, v);
          return slot == null || slot.image != null || slot.error != null;
        }, what: v.label);
        final slot = s.imageSlot(0, v);
        if (slot == null || slot.error != null) failedViews.add('${v.label}: ${slot?.error ?? 'stage not completed'}');
      }
      entry['unavailable_views'] = failedViews;

      // 5. Overlays on the original.
      s.setPrimaryView(ScoreView.original);
      await h.waitFor(() => find.byKey(const ValueKey('overlay-original')).evaluate().isNotEmpty, what: 'overlay');
      s.fitPage();
      await tester.pump();

      // 6-7. Select and inspect a symbol (when the engine found any).
      final pr = s.current!;
      if (pr.symbols.isNotEmpty) {
        final sym = pr.symbols.firstWhere((x) => x.kind == SymbolKind.notehead, orElse: () => pr.symbols.first);
        s.centerOn(sym.originalBounds);
        await tester.pump();
        final layer = tester.renderObject<RenderBox>(find.byKey(const ValueKey('interaction-original')));
        await tester.tapAt(layer.localToGlobal(sym.originalCenter));
        await tester.pump();
        expect(s.selection, isNotEmpty, reason: 'clicking a recognised symbol selects it');
        final id = s.selection.first;
        expect(find.byKey(ValueKey('details-$id')), findsOneWidget);
        entry['inspected'] = id;
      } else {
        entry['inspected'] = null;
      }

      // 8-9. Save, close, reopen.
      final project = p.join(Directory.systemTemp.path, 'navasync_e2e_${p.basenameWithoutExtension(file)}.nvsproj');
      await h.run(() => s.saveProject(project));
      expect(s.dirty, isFalse);
      final symbolsBefore = [for (var i = 0; i < s.pageCount; i++) s.page(i)!.symbols.length];
      await h.run(() => s.closeDocument());
      final warnings = await h.run(() => s.openProject(project));
      await h.idle();
      expect(warnings, isEmpty);
      expect([for (var i = 0; i < s.pageCount; i++) s.page(i)!.symbols.length], symbolsBefore);
      entry['project_bytes'] = File(project).lengthSync();

      // 10. Export (re-run page 1 so that images are exported too).
      await h.run(() => s.runCurrentPage(Stage.rests, RunMode.upTo));
      await h.idle();
      final out = Directory.systemTemp.createTempSync('navasync_e2e_export').path;
      final msgs = await h.run(() => s.exportResults(out, [for (var i = 0; i < s.pageCount; i++) i]));
      expect(File(p.join(out, 'page-001', 'recognition', 'recognized_symbols.json')).existsSync() ||
          (s.page(0)!.symbols.isEmpty && File(p.join(out, 'page-001', 'staff_geometry.json')).existsSync()), isTrue);
      entry['export'] = msgs;
      Directory(out).deleteSync(recursive: true);
      File(project).deleteSync();
      entry['total_seconds'] = sw.elapsedMilliseconds / 1000;
      report[file] = entry;
    }, timeout: const Timeout(Duration(minutes: 10)));
  }

  testWidgets('workflow: invalid or corrupted document', (tester) async {
    if (dir == null || !File(p.join(dir, 'corrupted.pdf')).existsSync()) {
      markTestSkipped('run tools/fetch_test_scores.sh first');
      return;
    }
    final h = await Harness.start(tester);
    final ok = await h.run(() => h.state.openDocument(p.join(dir, 'corrupted.pdf')));
    expect(ok, isFalse);
    expect(h.state.hasDocument, isFalse);
    expect(h.state.lastError, contains('Cannot open'));
    await tester.pump();
    expect(find.textContaining('Cannot open'), findsWidgets);
    report['corrupted.pdf'] = {'description': 'truncated PDF', 'error': h.state.lastError};
  });
}
