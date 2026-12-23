// Blank score creation and page insertion: pure tests of the page model and
// remapping, then end to end through AppState with the real C++ engine and
// Verovio renderer (Dart FFI, no widgets): New Score, Add Blank Page,
// duplicate / move / delete with undo, notes on both piano staves,
// annotations and layout following their pages, save and reopen, MusicXML
// export, metronome and practice timelines on empty measures, no
// recognition for created scores, and blank pages in an imported score
// recognised automatically.
import 'dart:io';

import 'package:flutter/material.dart' show Colors;
import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/export/pdf_export.dart';
import 'package:navasync_app/src/export/pdf_export_options.dart';
import 'package:navasync_app/src/metronome/score_timeline.dart';
import 'package:navasync_app/src/models/annotations.dart';
import 'package:navasync_app/src/models/pipeline.dart';
import 'package:navasync_app/src/models/score_pages.dart';
import 'package:navasync_app/src/practice/practice_timeline.dart';
import 'package:navasync_app/src/state/annotations.dart';
import 'package:navasync_app/src/state/app_state.dart';
import 'package:path/path.dart' as p;
import 'package:shared_preferences/shared_preferences.dart';

import 'support/fixtures.dart';

Future<void> wait(int ms) => Future<void>.delayed(Duration(milliseconds: ms));

Future<AppState> engineState() async {
  final s = AppState();
  for (var i = 0; i < 200 && s.engine == null; i++) {
    await wait(10);
  }
  expect(s.engine, isNotNull);
  return s;
}

Future<AppState> created([NewScoreSettings settings = const NewScoreSettings()]) async {
  final s = await engineState();
  expect(await s.createBlankScore(settings), isTrue, reason: s.lastError);
  return s;
}

ScoreAnnotation ink(String id, {required AnchorKind anchor, String anchorId = '', String document = 'digital', required int page}) =>
    ScoreAnnotation(
      id: id,
      layerId: 'personal',
      kind: AnnotationKind.pen,
      anchor: anchor,
      anchorId: anchorId,
      document: document,
      page: page,
      points: const [InkPoint(0.1, 0.5), InkPoint(0.9, 0.5)],
      width: 0,
      height: 0,
      color: Colors.red,
      thickness: 4,
      opacity: 1,
    );

/// The systems of [page] (engine: list_systems).
List<Map<String, dynamic>> systems(AppState s, int page) =>
    (s.engine!.musicEdit(page, {'op': 'list_systems'})['systems'] as List<dynamic>).cast<Map<String, dynamic>>();

/// Inserts a quarter note in the first measure of staff [staffInSystem] of
/// the first system of the current page.
void note(AppState s, int staffInSystem, String step, int octave) {
  final sys = systems(s, s.currentPage).first;
  final staff = (sys['staves'] as List<dynamic>)[staffInSystem] as int;
  final mid = ((sys['measures'] as List<dynamic>).first as Map<String, dynamic>)['id'] as String;
  final r = s.musicEdit({
    'op': 'insert_note',
    'staff': staff,
    'measure_id': mid,
    'step': step,
    'octave': octave,
    'type': 'quarter',
  });
  expect(r, isNotNull, reason: s.correctionMessage);
}

int eventCount(AppState s, int page) =>
    ((s.engine!.musicEdit(page, {'op': 'list'})['events'] as List<dynamic>?) ?? const []).length;

Future<String> exportXml(AppState s, Directory tmp, String name) async {
  final dir = Directory(p.join(tmp.path, name))..createSync();
  expect(await s.exportMusicXmlOnly(dir.path), isNull);
  return File(p.join(dir.path, 'preview_score.musicxml')).readAsStringSync();
}

Future<void> regenerate(AppState s) async {
  expect(await s.generatePreview(), isTrue, reason: s.preview.error);
}

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();
  setUp(() => SharedPreferences.setMockInitialValues({}));

  group('model', () {
    test('defaults: piano grand staff, C major, 4/4, 4 × 4, A4 portrait', () {
      const d = BlankPageSettings.defaults;
      expect(d.instrument, 'Piano');
      expect(d.staffType, StaffType.grandStaff);
      expect(d.staffType.clefs, ['treble', 'bass']);
      expect(d.fifths, 0);
      expect((d.beats, d.beatType), (4, 4));
      expect((d.systems, d.measures), (4, 4));
      expect((d.paper, d.orientation), (ScorePaperSize.a4, PageOrientation.portrait));
      expect(d.validate(), isNull);
      expect(const NewScoreSettings().title, 'Untitled Score');
      expect(BlankPageSettings.fromJson(d.toJson()), d);
    });

    test('limits follow the staff type, paper and orientation', () {
      const piano = BlankPageSettings();
      expect(piano.maxSystems, 6);
      expect(piano.copyWith(orientation: PageOrientation.landscape).maxSystems, 4);
      expect(piano.copyWith(staffType: StaffType.treble).maxSystems, 12);
      expect(piano.copyWith(staffType: StaffType.bass, orientation: PageOrientation.landscape).maxSystems, 8);
      expect(piano.copyWith(paper: ScorePaperSize.a5).maxSystems, lessThan(6));
      expect(piano.copyWith(systems: 7).validate(), contains('1 to 6'));
      expect(piano.copyWith(systems: 7).fitted().systems, 6);
      expect(piano.copyWith(measures: 17).validate(), isNotNull);
      expect(piano.copyWith(beatType: 3).validate(), isNotNull);
      expect(piano.copyWith(instrument: ' ').validate(), isNotNull);
      expect(piano.copyWith(timeSymbol: TimeSymbol.cut).toJson()['time'], {'beats': 2, 'beat_type': 2, 'symbol': 'cut'});
      expect(piano.copyWith(orientation: PageOrientation.landscape).widthMm, 297);
      expect(const NewScoreSettings(title: '').validate(), isNotNull);
    });

    test('positions and index remapping by page id', () {
      expect(BlankPagePosition.before.indexFor(2, 5), 2);
      expect(BlankPagePosition.after.indexFor(2, 5), 3);
      expect(BlankPagePosition.end.indexFor(2, 5), 5);
      // Insert before page 1, delete the old page 2.
      final r = PageRemap([10, 11, 12], [10, 99, 11]);
      expect([r[0], r[1], r[2]], [0, 2, null]);
      expect(r.removed, {12: 2});
      expect(r.added, {99: 1});
      expect(PageRemap([1, 2], [1, 2]).identity, isTrue);
      expect(PageRemap([1, 2], [2, 1]).identity, isFalse);
    });

    test('annotations and layout keys follow their page', () {
      int? map(int old) => const {0: 1, 1: 2}[old]; // a page inserted first
      final measure = ink('m', anchor: AnchorKind.measure, anchorId: 'p1:M3', page: 1);
      final moved = remapAnnotationPage(measure, map, digitalPagesFollow: false)!;
      expect((moved.page, moved.anchorId), (2, 'p2:M3'));
      final noteA = ink('n', anchor: AnchorKind.note, anchorId: 'N4', page: 0);
      expect(remapAnnotationPage(noteA, map, digitalPagesFollow: false)!.page, 1);
      final digital = ink('d', anchor: AnchorKind.page, page: 1);
      expect(remapAnnotationPage(digital, map, digitalPagesFollow: false)!.page, 1); // rendered page kept
      expect(remapAnnotationPage(digital, map, digitalPagesFollow: true)!.page, 2);
      expect(remapAnnotationPage(noteA, (_) => null, digitalPagesFollow: false), isNull);
      final l = remapLayoutKeys(const ScoreLayoutConfigData(['p0:M1', 'p1:M2', 'x'], {'p1:M2': 3}), (o) => o == 0 ? null : o + 1);
      expect(l.config.breaks, ['p2:M2', 'x']);
      expect(l.config.overrides, {'p2:M2': 3});
      expect(l.detached[0]!.breaks, ['p0:M1']);
    });
  });

  group('engine', () {
    late Fixtures fx;
    late Directory tmp;
    setUpAll(() async {
      fx = await Fixtures.create();
      tmp = await Directory.systemTemp.createTemp('navasync_pages_');
    });
    tearDownAll(() => tmp.delete(recursive: true));

    test('New Score: a piano grand staff, digital score, Edit mode, no recognition', () async {
      final s = await created();
      addTearDown(s.dispose);
      expect(s.hasDocument, isTrue);
      expect(s.isCreatedScore, isTrue);
      expect(s.hasOriginal, isFalse);
      expect(s.documentPath, isNull);
      expect(s.pageCount, 1);
      expect(s.isBlankPage(0), isTrue);
      expect(s.preview.mode, ScoreMode.digital);
      expect(s.annotations.mode, ScoreInteractionMode.edit);
      expect(ScoreMode.shown(advanced: true, created: true), [ScoreMode.digital]);
      // No recognition: no run, no job, no status bar, recognition commands off.
      expect(s.lastRunSummary, isNull);
      expect(s.autoRecognition.active, isFalse);
      expect(s.scoreStatus.visible, isFalse);
      expect(s.recognitionToolbar.canRunCurrent, isFalse);
      expect(s.pageRecognized(0), isTrue);
      expect(s.canEditMusic, isTrue);
      // Four systems of a treble and a bass staff, four measures each.
      final sys = systems(s, 0);
      expect(sys.length, 4);
      for (final x in sys) {
        expect((x['staves'] as List<dynamic>).length, 2);
        expect((x['measures'] as List<dynamic>).length, 4);
      }
      // The digital score: one A4 page, title, every measure rendered.
      final r = s.preview.result!;
      expect(s.preview.pageCount, 1);
      expect(s.preview.config.title, 'Untitled Score');
      expect((s.preview.config.pageWidth, s.preview.config.pageHeight), (2100, 2970));
      expect({for (final m in r.export!.measures) m.number}.length, 16);
      expect(s.staffSlots(1).length, 4 * 2 * 4);
      expect(s.incompleteScoreNotice, isNull);
      final xml = await exportXml(s, tmp, 'piano');
      expect('<score-part '.allMatches(xml).length, 1); // one part with two staves
      expect(xml, contains('<staves>2</staves>'));
      expect(xml, contains('<part-symbol>brace</part-symbol>'));
      expect(xml, contains('<sign>G</sign>'));
      expect(xml, contains('<sign>F</sign>'));
      expect(xml, contains('<rest measure="yes"/>'));
    }, timeout: const Timeout(Duration(minutes: 2)));

    test('treble and bass scores, custom key, time, title and paper', () async {
      final s = await created(const NewScoreSettings(
        title: 'Étude',
        composer: 'Me',
        page: BlankPageSettings(
          instrument: 'Violin',
          staffType: StaffType.treble,
          fifths: -3,
          beats: 3,
          beatType: 4,
          systems: 8,
          measures: 5,
          paper: ScorePaperSize.letter,
          orientation: PageOrientation.landscape,
        ),
      ));
      addTearDown(s.dispose);
      final sys = systems(s, 0);
      expect(sys.length, 8);
      expect((sys.first['staves'] as List<dynamic>).length, 1);
      expect((sys.first['measures'] as List<dynamic>).length, 5);
      expect((s.preview.config.pageWidth, s.preview.config.pageHeight), (2794, 2159));
      expect(s.preview.config.composer, 'Me');
      final xml = await exportXml(s, tmp, 'violin');
      expect(xml, contains('<fifths>-3</fifths>'));
      expect(xml, contains('<beats>3</beats>'));
      expect(xml, contains('<sign>G</sign>'));
      expect(xml, isNot(contains('<sign>F</sign>')));
      expect(xml, contains('Étude'));
      expect(xml, contains('Violin'));

      expect(await s.createBlankScore(const NewScoreSettings(
        page: BlankPageSettings(instrument: 'Cello', staffType: StaffType.bass, timeSymbol: TimeSymbol.cut, systems: 2),
      )), isTrue);
      final bass = await exportXml(s, tmp, 'cello');
      expect(bass, contains('<sign>F</sign>'));
      expect(bass, isNot(contains('<sign>G</sign>')));
      expect(bass, contains('symbol="cut"'));
      expect(s.pageCount, 1);
    }, timeout: const Timeout(Duration(minutes: 2)));

    test('notes on both piano staves; numbering; insert, duplicate, move, delete with undo', () async {
      final s = await created(const NewScoreSettings(page: BlankPageSettings(systems: 2, measures: 3)));
      addTearDown(s.dispose);
      note(s, 0, 'E', 5);
      note(s, 1, 'C', 3);
      expect(eventCount(s, 0), 2);
      await regenerate(s);
      final xml = await exportXml(s, tmp, 'both');
      expect(xml, contains('<staff>2</staff>'));
      expect(xml, contains('<octave>3</octave>'));
      expect(xml, contains('<octave>5</octave>'));

      // Annotations on page 1 and a layout directive.
      s.annotations
        ..add(ink('digital', anchor: AnchorKind.page, page: 1))
        ..add(ink('measure', anchor: AnchorKind.measure, anchorId: 'p0:${(systems(s, 0).first['measures'] as List<dynamic>).first['id']}', page: 0));
      final uid0 = s.pageUidAt(0)!;

      // Add a blank page before page 1: the first page becomes page 2.
      expect(await s.addBlankPage(BlankPagePosition.before, current: 0), isTrue, reason: s.correctionMessage);
      expect(s.pageCount, 2);
      expect(s.currentPage, 0);
      expect(s.pageIndexOfUid(uid0), 1);
      expect(s.isBlankPage(0), isTrue);
      expect(eventCount(s, 1), 2); // the notes are untouched
      expect(eventCount(s, 0), 0);
      expect(s.annotations.items.firstWhere((a) => a.id == 'digital').page, 2);
      expect(s.annotations.items.firstWhere((a) => a.id == 'measure').anchorId, startsWith('p1:'));
      await regenerate(s);
      expect(s.preview.pageCount, 2);
      final numbers = {for (final m in s.preview.result!.export!.measures) m.number}.toList()..sort();
      expect(numbers, List.generate(12, (i) => i + 1)); // measures renumbered across pages
      // The new page inherited the configuration.
      expect(systems(s, 0).length, 2);
      expect((systems(s, 0).first['staves'] as List<dynamic>).length, 2);

      // Append at the end, after, duplicate.
      expect(await s.addBlankPage(BlankPagePosition.end), isTrue);
      expect(s.pageCount, 3);
      expect(s.currentPage, 2);
      expect(await s.duplicatePage(1), isTrue);
      expect(s.pageCount, 4);
      expect(eventCount(s, 2), 2); // the copy holds the notes too
      expect(eventCount(s, 1), 2);
      // Move the duplicate to the end, then delete it (it has notes).
      expect(s.pageContent(2).events, 2);
      expect(await s.movePage(1, 2), isTrue);
      expect(eventCount(s, 3), 2);
      expect(await s.deletePage(3), isTrue);
      expect(s.pageCount, 3);

      // Undo everything back to the first page alone; then redo.
      final steps = <String>[];
      while (s.scoreEditor.history.nextUndo is PageHistoryEntry) {
        steps.add((s.scoreEditor.history.nextUndo as PageHistoryEntry).label);
        s.undoMusicEdit();
      }
      expect(steps, ['Delete Page', 'Move Page Down', 'Duplicate Page', 'Add Blank Page', 'Add Blank Page']);
      expect(s.pageCount, 1);
      expect(s.pageIndexOfUid(uid0), 0);
      expect(eventCount(s, 0), 2);
      expect(s.annotations.items.firstWhere((a) => a.id == 'digital').page, 1);
      expect(s.annotations.items.firstWhere((a) => a.id == 'measure').anchorId, startsWith('p0:'));
      s.redoMusicEdit();
      expect(s.pageCount, 2);
      expect(s.pageIndexOfUid(uid0), 1);

      // Deleting a page with annotations keeps them for Undo.
      expect(await s.deletePage(1), isTrue);
      expect(s.annotations.items.where((a) => a.id == 'measure'), isEmpty);
      s.undoMusicEdit();
      expect(s.annotations.items.where((a) => a.id == 'measure'), hasLength(1));
      expect(eventCount(s, 1), 2);
      // The last page cannot be deleted.
      expect(await s.deletePage(0), isTrue);
      expect(s.pageCount, 1);
      expect(await s.deletePage(0), isFalse);
      expect(s.pageCount, 1);
      // Under the page operations, the note edits undo on their page.
      while (s.scoreEditor.history.nextUndo is PageHistoryEntry) {
        s.undoMusicEdit();
      }
      expect(s.pageCount, 1);
      expect(s.scoreEditor.history.nextUndo, isA<MusicHistoryEntry>());
      s.undoMusicEdit(); // the bass note
      expect(s.currentPage, 0);
      expect(eventCount(s, 0), 1);
    }, timeout: const Timeout(Duration(minutes: 3)));

    test('save and reopen a created score; export PDF', () async {
      final s = await created(const NewScoreSettings(title: 'Saved', page: BlankPageSettings(systems: 2, measures: 2)));
      addTearDown(s.dispose);
      note(s, 0, 'G', 4);
      expect(await s.addBlankPage(BlankPagePosition.end,
          settings: const BlankPageSettings(staffType: StaffType.treble, instrument: 'Flute', systems: 3), inherit: false), isTrue);
      note(s, 0, 'A', 5);
      s.annotations.add(ink('a', anchor: AnchorKind.page, page: 2));
      await regenerate(s);
      final xml = await exportXml(s, tmp, 'before-save');
      final path = p.join(tmp.path, 'created.nvsproj');
      await s.saveProject(path);
      expect(s.dirty, isFalse);

      final o = await engineState();
      addTearDown(o.dispose);
      final warnings = await o.openProject(path);
      expect(warnings, isEmpty);
      expect(o.isCreatedScore, isTrue);
      expect(o.createdScore!.title, 'Saved');
      expect(o.pageCount, 2);
      expect(o.isBlankPage(1), isTrue);
      expect(systems(o, 1).length, 3);
      expect(eventCount(o, 0), 1);
      expect(eventCount(o, 1), 1);
      expect(o.annotations.items.single.page, 2);
      expect(o.preview.mode, ScoreMode.digital);
      expect(o.preview.result, isNotNull);
      expect(await exportXml(o, tmp, 'after-open'), xml);

      final exporter = PdfExporter(o);
      expect(exporter.canExport, isTrue);
      expect(exporter.defaultFileName(), 'created');
      final plan = await exporter.prepare(const PdfExportOptions(title: 'Saved', scalePercent: 100));
      expect(plan.totalPages, 2);
      final pdf = p.join(tmp.path, 'created.pdf');
      await exporter.write(plan, pdf);
      expect(File(pdf).readAsBytesSync().take(5), '%PDF-'.codeUnits);
    }, timeout: const Timeout(Duration(minutes: 3)));

    test('metronome and practice timelines on empty measures', () async {
      final s = await created(const NewScoreSettings(page: BlankPageSettings(systems: 1, measures: 4, beats: 3)));
      addTearDown(s.dispose);
      final t = s.metronome.buildTimeline()!;
      expect(t.errors, isEmpty);
      expect(t.measures.length, 4);
      expect(t.end.value, 12); // four empty measures of 3/4
      expect(t.cursorAt(5, CursorMotion.smooth), isNotNull);
      // Performance Evaluation: nothing to play is reported, not a crash.
      final empty = buildPracticeTimeline(t, bpm: 120);
      expect(empty.notes, isEmpty);
      expect(empty.errors.single, contains('no notes'));
      note(s, 0, 'C', 5);
      await regenerate(s);
      final t2 = s.metronome.buildTimeline()!;
      final practice = buildPracticeTimeline(t2, bpm: 120);
      expect(practice.errors, isEmpty);
      expect(practice.notes.length, 1);
      expect(practice.endQuarters, greaterThan(practice.startQuarters));
    }, timeout: const Timeout(Duration(minutes: 2)));

    test('blank pages in an imported score: before, after, recognised automatically, saved', () async {
      final s = await engineState();
      addTearDown(s.dispose);
      expect(await s.openDocument(fx.followScore, autoImport: false), isTrue, reason: s.lastError);
      expect(s.isCreatedScore, isFalse);
      expect(s.scorePages.pages.single.source, 0);
      // A blank page before the (not yet recognised) scan, one at the end.
      expect(await s.addBlankPage(BlankPagePosition.before, current: 0,
          settings: const BlankPageSettings(staffType: StaffType.treble, systems: 1, measures: 2), inherit: false), isTrue,
          reason: s.correctionMessage);
      expect(await s.addBlankPage(BlankPagePosition.end, settings: const BlankPageSettings(systems: 1, measures: 1), inherit: false), isTrue,
          reason: s.correctionMessage);
      expect(s.pageCount, 3);
      expect([for (final pg in s.scorePages.pages) pg.source], [-1, 0, -1]);
      expect(s.scoreStatus.visible, isTrue); // the scan still needs recognition
      // Automatic recognition recognises the scan only; the blank pages are
      // never processed.
      expect(await s.startAutomaticRecognition(), isTrue);
      expect(s.pageRecognized(1), isTrue);
      expect(s.engine!.stageState(0, Stage.staffDetection), StageState.completed);
      await regenerate(s);
      final measures = s.preview.result!.export!.measures;
      expect({for (final m in measures) ?m.pageIndex}, {0, 1, 2}); // null: padding of other parts
      final firstOfScan = measures.firstWhere((m) => m.pageIndex == 1).number;
      expect(firstOfScan, 3); // two blank measures come first
      expect(s.preview.pageCount, greaterThanOrEqualTo(1));
      // A scanned page and its annotations follow a move.
      s.annotations.add(ink('scan', anchor: AnchorKind.page, document: 'original', page: 1));
      expect(await s.movePage(-1, 1), isTrue);
      expect([for (final pg in s.scorePages.pages) pg.source], [0, -1, -1]);
      expect(s.annotations.items.single.page, 0);
      expect(s.pageRecognized(0), isTrue);
      // Saved and reopened in that order.
      final path = p.join(tmp.path, 'imported.nvsproj');
      await s.saveProject(path);
      final o = await engineState();
      addTearDown(o.dispose);
      final warnings = await o.openProject(path);
      expect(warnings, isEmpty);
      expect([for (final pg in o.scorePages.pages) pg.source], [0, -1, -1]);
      expect(o.page(0)?.restored, isTrue);
      expect(o.annotations.items.single.page, 0);
      expect(o.documentPath, fx.followScore);
      final xmlA = await exportXml(s, tmp, 'imported-a');
      // As for any project, the scanned page's saved results are shown and
      // recognition runs again for the digital score; the blank pages need
      // none.
      expect(await o.startAutomaticRecognition(), isTrue);
      expect(o.engine!.stageState(1, Stage.staffDetection), StageState.completed);
      await o.generatePreview();
      final xmlB = await exportXml(o, tmp, 'imported-b');
      expect(xmlB, xmlA);
    }, timeout: const Timeout(Duration(minutes: 4)));
  });
}
