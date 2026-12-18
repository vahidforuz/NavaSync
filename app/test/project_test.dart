import 'dart:convert';
import 'dart:io';

import 'package:flutter/material.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/pipeline.dart';
import 'package:navasync_app/src/project/project_file.dart';
import 'package:navasync_app/src/state/app_state.dart';
import 'package:navasync_app/src/ui/export_dialog.dart';
import 'package:path/path.dart' as p;

import 'support/fixtures.dart';
import 'support/harness.dart';

void main() {
  late Fixtures fx;
  late Directory tmp;
  setUpAll(() async {
    fx = await Fixtures.create();
    tmp = await Directory.systemTemp.createTemp('navasync_project_test');
  });
  tearDownAll(() => tmp.delete(recursive: true));

  group('project format', () {
    test('rejects corrupted, foreign and newer files', () {
      expect(() => ProjectFile.parse('{not json'), throwsA(isA<ProjectException>()));
      expect(() => ProjectFile.parse('[]'), throwsA(isA<ProjectException>()));
      expect(() => ProjectFile.parse('{"format":"other","version":1}'), throwsA(isA<ProjectException>()));
      expect(
          () => ProjectFile.parse('{"format":"navasync.project","version":99,"document":{}}'),
          throwsA(predicate<ProjectException>((e) => e.message.contains('newer'))));
      expect(() => ProjectFile.parse('{"format":"navasync.project","version":1}'), throwsA(isA<ProjectException>()));
      expect(() => ProjectFile.parse('{"format":"navasync.project","version":1,"document":{},"pages":[{"index":"x"}]}'),
          throwsA(isA<ProjectException>()));
    });

    test('document reference resolves relative paths when moved', () async {
      final dir = await Directory(p.join(tmp.path, 'moved')).create();
      final doc = File(p.join(dir.path, 'score.png'))..writeAsBytesSync([1]);
      final project = p.join(dir.path, 'a.nvsproj');
      final ref = documentRefFor(doc.path, project);
      expect(ref.relativePath, 'score.png');
      final moved = ProjectDocumentRef(path: '/gone/score.png', relativePath: 'score.png');
      expect(moved.resolve(project), doc.path);
      expect(ProjectDocumentRef(path: '/gone/x.png').resolve(project), isNull);
    });
  });

  testWidgets('save, close and reopen restores results, parameters and workspace', (tester) async {
    final h = await Harness.start(tester);
    final s = h.state;
    await h.run(() => s.openDocument(fx.singlePage));
    await h.idle();
    expect(s.setParameter('rest.min_confidence', '0.45'), isNull);
    await h.run(() => s.runCurrentPage(Stage.rests, RunMode.upTo));
    await h.idle();
    final symbols = s.current!.symbols.length;
    final rels = s.current!.relationships.length;
    final firstId = s.current!.symbols.first.id;
    s.setThemeMode(ThemeMode.dark);
    s.setPrimaryView(ScoreView.binary);
    s.setOverlay(OverlayLayer.confidence, true);
    s.setOverlayOpacity(0.5);
    expect(s.dirty, isTrue);

    // Save through the toolbar (asks for a location).
    final path = p.join(tmp.path, 'score');
    h.dialogs.saveLocations.add(path);
    await h.tap(find.byKey(const ValueKey('tb-save')));
    await h.waitFor(() => !s.dirty, what: 'saved');
    expect(s.projectPath, '$path.nvsproj');
    final json = jsonDecode(File('$path.nvsproj').readAsStringSync()) as Map<String, dynamic>;
    expect(json['format'], 'navasync.project');
    expect(json['version'], 2);
    expect((json['parameters'] as Map)['rest.min_confidence'], '0.45');
    expect(((json['pages'] as List).first as Map)['symbols'], isNotNull);
    expect(File('$path.nvsproj').parent.listSync().where((f) => f.path.contains('.tmp-')), isEmpty);

    // Close (saved: no prompt) and reset preferences.
    await h.run(() => s.closeDocument());
    s.setThemeMode(ThemeMode.light);
    s.setPrimaryView(ScoreView.original);
    await tester.pump();
    expect(s.hasDocument, isFalse);

    // Reopen.
    final warnings = await h.run(() => s.openProject('$path.nvsproj'));
    await h.idle();
    expect(warnings, isEmpty);
    final pr = s.current!;
    expect(pr.restored, isTrue);
    expect(pr.symbols.length, symbols);
    expect(pr.relationships.length, rels);
    expect(pr.symbol(firstId), isNotNull);
    expect(pr.state(Stage.rests), StageState.restored);
    expect(pr.geometry!.staves, isNotEmpty);
    expect(s.parameters.firstWhere((x) => x.name == 'rest.min_confidence').value, '0.45');
    expect(s.themeMode, ThemeMode.dark);
    expect(s.primaryView, ScoreView.binary);
    expect(s.overlays[OverlayLayer.confidence], isTrue);
    expect(s.overlayOpacity, 0.5);
    expect(s.dirty, isFalse);
    // The original image is imported by the engine; restored overlays are shown on it.
    s.setPrimaryView(ScoreView.original);
    await h.waitFor(() => find.byKey(const ValueKey('overlay-original')).evaluate().isNotEmpty, what: 'overlay');
    // Inspection works on restored results.
    s.select(firstId);
    await tester.pump();
    expect(find.byKey(ValueKey('details-$firstId')), findsOneWidget);
    expect(find.text('restored from project'), findsWidgets);
    // A processed view needs a re-run, and says so.
    s.setPrimaryView(ScoreView.staffRemoved);
    await tester.pump();
    expect(find.textContaining('Intermediate images are not stored'), findsOneWidget);
    // Export of restored results writes the saved JSON.
    final out = p.join(tmp.path, 'export-restored');
    final msgs = await h.run(() => s.exportResults(out, [0]));
    expect(msgs!.single, contains('restored'));
    expect(File(p.join(out, 'page-001', 'recognition', 'recognized_symbols.json')).existsSync(), isTrue);
    // Re-running replaces restored results with live engine results.
    await h.run(() => s.runCurrentPage(Stage.rests, RunMode.upTo));
    await h.idle();
    expect(s.current!.restored, isFalse);
    expect(s.current!.symbols.length, symbols); // deterministic engine
  });

  testWidgets('unsaved changes are protected; corrupted projects leave the session intact', (tester) async {
    final h = await Harness.start(tester);
    final s = h.state;
    await h.run(() => s.openDocument(fx.singlePage));
    await h.idle();
    await h.run(() => s.runCurrentPage(Stage.preprocessing, RunMode.upTo));
    await h.idle();
    expect(s.dirty, isTrue);
    // Close asks first; Cancel keeps everything.
    // Close document: the toolbar menu, File.
    await h.tap(find.byKey(const ValueKey('tb-menu')));
    await h.tap(find.byKey(const ValueKey('app-menu-file')));
    await h.tap(find.byKey(const ValueKey('menu-close-document')));
    await h.settle();
    expect(find.text('Unsaved changes'), findsWidgets);
    await tester.tap(find.text('Cancel'));
    await h.settle();
    expect(s.hasDocument, isTrue);
    // Corrupted project: error dialog, nothing lost.
    final bad = File(p.join(tmp.path, 'bad.nvsproj'))..writeAsStringSync('{"format":"navasync.project",');
    h.dialogs.projects.add(bad.path);
    await h.openMenu('File', 'Open project…');
    await h.settle();
    expect(find.text('Discard changes'), findsOneWidget);
    await tester.tap(find.byKey(const ValueKey('discard-button')));
    await h.waitFor(() => find.text('Cannot open the project').evaluate().isNotEmpty, what: 'error dialog');
    expect(find.textContaining('corrupted'), findsOneWidget);
    await tester.tap(find.text('OK'));
    await h.settle();
    expect(s.hasDocument, isTrue);
    expect(s.engine!.stageState(0, Stage.preprocessing), StageState.completed);
  });

  testWidgets('changed or missing documents are handled safely', (tester) async {
    final h = await Harness.start(tester);
    final s = h.state;
    // Project of a copy of the score.
    final dir = Directory(p.join(tmp.path, 'changed'))..createSync();
    final doc = p.join(dir.path, 'score.png');
    File(fx.singlePage).copySync(doc);
    await h.run(() => s.openDocument(doc));
    await h.idle();
    await h.run(() => s.runCurrentPage(Stage.noteheads, RunMode.upTo));
    await h.idle();
    final project = p.join(dir.path, 'changed.nvsproj');
    await h.run(() => s.saveProject(project));
    await h.run(() => s.closeDocument());
    // Replace the score with a re-encoded copy (same picture, different
    // bytes): the saved results must not be restored onto it.
    final reencoded = p.join(tmp.path, 'reencoded');
    await h.run(() => s.openDocument(doc));
    await h.idle();
    await h.run(() => s.runCurrentPage(Stage.staffRemoval, RunMode.upTo));
    await h.run(() => s.exportResults(reencoded, [0]));
    await h.run(() => s.closeDocument());
    File(p.join(reencoded, 'page-001', '01_original.png')).copySync(doc);
    final warnings = await h.run(() => s.openProject(project));
    await h.idle();
    expect(warnings!.join(), contains('changed since the project was saved'));
    expect(s.current!.restored, isFalse);
    expect(s.current!.symbols, isEmpty);
    expect(s.dirty, isTrue);
    // Missing document: the user is asked to locate it.
    await h.run(() => s.closeDocument());
    File(doc).deleteSync();
    final relocated = p.join(tmp.path, 'relocated.png');
    File(fx.singlePage).copySync(relocated);
    var asked = false;
    await h.run(() => s.openProject(project, locateDocument: (ref) async {
          asked = true;
          return relocated;
        }));
    await h.idle();
    expect(asked, isTrue);
    expect(s.documentPath, relocated);
    await h.run(() => s.closeDocument());
    Object? error;
    await h.run(() async {
      try {
        await s.openProject(project, locateDocument: (_) async => null);
      } catch (e) {
        error = e;
      }
    });
    expect(error, isA<ProjectException>());
    expect(s.hasDocument, isFalse);
  });

  testWidgets('engine export and view export with overlays', (tester) async {
    final h = await Harness.start(tester);
    final s = h.state;
    await h.run(() => s.openDocument(fx.singlePage));
    await h.idle();
    final out = p.join(tmp.path, 'export-live');
    var msgs = await h.run(() => s.exportResults(out, [0]));
    expect(msgs!.single, contains('skipped'));
    await h.run(() => s.runCurrentPage(Stage.rests, RunMode.upTo));
    await h.idle();
    msgs = await h.run(() => s.exportResults(out, [0]));
    expect(msgs!.single, contains('engine artifacts'));
    final page = p.join(out, 'page-001');
    for (final f in [
      'processed.png', 'staff_geometry.json', 'page_status.json', '01_original.png', '04_binary.png',
      '06_deskewed_binary.png', '08_staff_mask.png', 'recognition/recognized_symbols.json',
      'recognition/symbol_relationships.json', 'recognition/recognition_report.json', 'recognition/06_noteheads.png',
      'recognition/all_detected_symbols.png',
    ]) {
      expect(File(p.join(page, f)).existsSync(), isTrue, reason: f);
    }
    expect(File(p.join(out, 'document.json')).existsSync(), isTrue);
    // GUI view with overlays.
    s.setPrimaryView(ScoreView.deskewed);
    await h.waitFor(() => s.imageSlot(0, ScoreView.deskewed)?.image != null, what: 'image');
    final png = p.join(tmp.path, 'view.png');
    final err = await h.run(() => exportViewPng(s, ScoreView.deskewed, png));
    expect(err, isNull);
    final b = File(png).readAsBytesSync();
    expect(b.sublist(1, 4), 'PNG'.codeUnits);
  });
}
