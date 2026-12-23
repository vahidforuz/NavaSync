// Regression tests: Insert Staff Line (and the dialogs and score updates
// sharing its infrastructure) through the real application widget tree over
// the real native engine.
//
// The bug: the Insert Staff Line dialog disposed its TextEditingControllers
// as soon as showDialog returned, while the dialog route was still building
// its TextFields during the exit transition. The "used after being
// disposed" exception thrown while building left inherited-widget
// dependents outside their ancestors, and the framework then failed its
// InheritedElement assertions (red error screen). Any framework exception
// fails a testWidgets test, so every test here also checks that the dialog
// closes, the score updates and Edit mode continues without one.

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/annotations.dart';
import 'package:navasync_app/src/models/score_pages.dart';
import 'package:navasync_app/src/state/annotations.dart';
import 'package:navasync_app/src/state/app_state.dart';
import 'package:navasync_app/src/ui/dialog_controllers.dart';

import 'support/fixtures.dart';
import 'support/harness.dart';

const _timeout = Timeout(Duration(minutes: 3));

void main() {
  late Fixtures fx;
  setUpAll(() async => fx = await Fixtures.create());

  // --- setup -------------------------------------------------------------------

  Future<void> editDigital(Harness h) async {
    final s = h.state;
    s.preview.setMode(ScoreMode.digital);
    s.setScoreInteractionMode(ScoreInteractionMode.edit);
    await h.waitFor(() => find.byKey(const ValueKey('edit-group-measures')).evaluate().isNotEmpty, what: 'edit toolbar');
  }

  /// An imported piano score (two systems, grand staff), recognised and
  /// rendered, in Edit mode on the digital score.
  Future<Harness> imported(WidgetTester tester) async {
    final h = await Harness.start(tester);
    final s = h.state;
    await h.run(() => s.openDocument(fx.followGrand, autoImport: false));
    await h.idle();
    expect(await h.run(() => s.startAutomaticRecognition()), isTrue);
    await h.idle();
    expect(await h.run(() => s.generatePreview()), isTrue, reason: s.preview.error);
    await editDigital(h);
    return h;
  }

  /// A score made with New Score (no recognition).
  Future<Harness> created(WidgetTester tester, {StaffType type = StaffType.grandStaff}) async {
    final h = await Harness.start(tester);
    final s = h.state;
    await h.waitFor(() => s.engine != null, what: 'engine');
    expect(
      await h.run(() => s.createBlankScore(
          NewScoreSettings(page: BlankPageSettings(staffType: type, systems: 2, measures: 2)))),
      isTrue,
      reason: s.lastError,
    );
    await h.waitFor(() => s.preview.result != null && !s.preview.busy, what: 'render');
    await editDigital(h);
    return h;
  }

  // --- helpers -----------------------------------------------------------------

  List<StaffLineSystem> lines(AppState s, [int page = 0]) => s.staffLinesOf(page);

  int events(AppState s, int page) =>
      ((s.engine!.musicEdit(page, {'op': 'list'})['events'] as List<dynamic>?) ?? const []).length;

  /// Waits until the digital score shows the current musical data.
  Future<void> rendered(Harness h) async {
    final s = h.state;
    bool done() =>
        !s.preview.busy && s.preview.result != null && s.preview.result!.sourceRevision == s.recognitionRevision;
    // Edits regenerate after a debounce timer: advance the test clock too.
    final end = DateTime.now().add(const Duration(seconds: 60));
    while (!done()) {
      if (DateTime.now().isAfter(end)) fail('the digital score was not regenerated');
      await h.tester.runAsync(() => Future<void>.delayed(const Duration(milliseconds: 30)));
      await h.tester.pump(const Duration(milliseconds: 100));
    }
    await h.settle();
  }

  /// Measure ids rendered in the digital score.
  Set<String> renderedMeasures(AppState s) => {
        for (final m in s.preview.result?.export?.measures ?? const []) ?m.measureId,
      };

  Finder dialog() => find.byKey(const ValueKey('insert-staff-line-dialog'));

  /// Opens the dialog the way the user does: Measures › Insert Staff Line….
  Future<void> openDialog(Harness h) async {
    await h.tap(find.byKey(const ValueKey('edit-group-measures')));
    await h.settle();
    await h.tap(find.byKey(const ValueKey('edit-staff-line-insert')));
    await h.settle();
    expect(dialog(), findsOneWidget);
  }

  Future<void> choose(Harness h, String key, String label) async {
    await h.tap(find.byKey(ValueKey(key)));
    await h.settle();
    await h.tap(find.text(label).last);
    await h.settle();
  }

  /// Types into a field of the dialog (the field keeps the focus, as when
  /// the user types and then clicks Insert).
  Future<void> type(Harness h, String key, String text) async {
    await h.tester.enterText(find.byKey(ValueKey(key)), text);
    await h.tester.pump();
  }

  /// Clicks Insert and lets the dialog close (exit transition included) and
  /// the score regenerate.
  Future<void> insert(Harness h) async {
    await h.tap(find.byKey(const ValueKey('staff-line-insert')));
    await h.settle();
    expect(dialog(), findsNothing);
    await rendered(h);
  }

  /// No framework exception, still in Edit mode with the editing tools.
  void healthy(Harness h) {
    expect(h.tester.takeException(), isNull);
    expect(h.state.annotations.mode, ScoreInteractionMode.edit);
    expect(find.byKey(const ValueKey('edit-group-measures')), findsOneWidget);
  }

  /// Inserts a quarter note in the first measure of staff [k] of [line].
  void noteIn(AppState s, StaffLineSystem line, {int k = 0, String step = 'C', int octave = 5}) {
    final r = s.musicEdit({
      'op': 'insert_note',
      'staff': line.staves[k],
      'measure_id': line.measures.first.id,
      'step': step,
      'octave': octave,
      'type': 'quarter',
    });
    expect(r, isNotNull, reason: s.correctionMessage);
  }

  ScoreAnnotation ink(String id, int page) => ScoreAnnotation(
        id: id,
        layerId: 'personal',
        kind: AnnotationKind.pen,
        anchor: AnchorKind.page,
        anchorId: '',
        document: 'original',
        page: page,
        points: const [InkPoint(0.1, 0.5), InkPoint(0.9, 0.5)],
        width: 0,
        height: 0,
        color: Colors.red,
        thickness: 4,
        opacity: 1,
      );

  // --- the reported case ------------------------------------------------------------

  testWidgets('imported score: one two-staff system at the end, as reported (treble / treble, 4 measures)',
      (tester) async {
    final h = await imported(tester);
    final s = h.state;
    final before = lines(s);
    final eventsBefore = events(s, 0);
    final measuresBefore = renderedMeasures(s);
    s.annotations.add(ink('kept', 0));
    final ann = s.annotations.items.map((a) => a.id).toList();

    await openDialog(h);
    await choose(h, 'staff-line-position', 'At the end');
    await type(h, 'staff-line-count', '1');
    await type(h, 'staff-line-measures', '4');
    await choose(h, 'staff-line-staves', '2 (e.g. piano)');
    await choose(h, 'staff-line-clef-0', 'Treble (as before)');
    await choose(h, 'staff-line-clef-1', 'Treble');
    await insert(h);

    healthy(h);
    final after = lines(s);
    expect(after.length, before.length + 1);
    final added = after.last;
    expect(added.inserted, isTrue);
    expect(added.staves, hasLength(2));
    expect(added.measures, hasLength(4));
    expect(added.isEmpty, isTrue);
    expect(added.settings?.clefOf(1) ?? added.startContext.clefOf(1), 'treble');
    // The existing music and its identifiers are unchanged.
    expect(events(s, 0), eventsBefore);
    for (var i = 0; i < before.length; i++) {
      expect(after[i].measures.map((m) => m.id), before[i].measures.map((m) => m.id));
    }
    expect(s.annotations.items.map((a) => a.id), ann);
    // The digital score shows the new measures.
    final shown = renderedMeasures(s);
    expect(shown.containsAll(measuresBefore), isTrue);
    expect(shown.containsAll(added.measures.map((m) => m.id)), isTrue);
    // The new system can be edited at once.
    noteIn(s, added, k: 1, step: 'E');
    await rendered(h);
    expect(lines(s).last.events, 1);
    healthy(h);
  }, timeout: _timeout);

  // --- variations -----------------------------------------------------------------------

  testWidgets('several systems at once, at the beginning; single-staff systems; repeated insertions',
      (tester) async {
    final h = await imported(tester);
    final s = h.state;
    final n0 = lines(s).length;
    final firstIds = lines(s).first.measures.map((m) => m.id).toList();

    // Three single-staff bass systems at the beginning.
    await openDialog(h);
    await choose(h, 'staff-line-position', 'At the beginning');
    await type(h, 'staff-line-count', '3');
    await type(h, 'staff-line-measures', '2');
    await choose(h, 'staff-line-staves', '1');
    await choose(h, 'staff-line-clef-0', 'Bass');
    await insert(h);
    healthy(h);
    var all = lines(s);
    expect(all.length, n0 + 3);
    for (final l in all.take(3)) {
      expect(l.inserted, isTrue);
      expect(l.staves, hasLength(1));
      expect(l.measures, hasLength(2));
    }
    expect(all[3].measures.map((m) => m.id), firstIds);

    // Repeated: the dialog again and again, each time one more line.
    for (var i = 0; i < 3; i++) {
      await openDialog(h);
      await choose(h, 'staff-line-position', 'At the end');
      await insert(h);
      healthy(h);
      expect(lines(s).length, n0 + 4 + i);
    }
    all = lines(s);
    final ids = [for (final l in all) ?l.id];
    expect(ids.toSet().length, ids.length, reason: 'unique staff line ids');
    final measureIds = [for (final l in all) ...l.measures.map((m) => m.id)];
    expect(measureIds.toSet().length, measureIds.length, reason: 'unique measure ids');
  }, timeout: _timeout);

  testWidgets('piano grand staff in the middle (below and above the selected line)', (tester) async {
    final h = await imported(tester);
    final s = h.state;
    final orig = lines(s);
    expect(orig.length, greaterThanOrEqualTo(2));
    // Select a measure of the first line (as a click in the score does).
    s.scoreEditor.setLayoutMeasure('p0:${orig.first.measures.first.id}');
    await tester.pump();

    await openDialog(h);
    // The dialog proposes below the selected line.
    await choose(h, 'staff-line-position', 'Below the selected staff line');
    await choose(h, 'staff-line-staves', '2 (e.g. piano)');
    await choose(h, 'staff-line-clef-0', 'Treble (as before)');
    await choose(h, 'staff-line-clef-1', 'Bass (as before)');
    await insert(h);
    healthy(h);
    var all = lines(s);
    expect(all.length, orig.length + 1);
    expect(all[0].measures.map((m) => m.id), orig[0].measures.map((m) => m.id));
    expect(all[1].inserted, isTrue);
    expect(all[1].staves, hasLength(2));
    expect(all[2].measures.map((m) => m.id), orig[1].measures.map((m) => m.id));

    s.scoreEditor.setLayoutMeasure('p0:${orig[1].measures.first.id}');
    await tester.pump();
    await openDialog(h);
    await choose(h, 'staff-line-position', 'Above the selected staff line');
    await insert(h);
    healthy(h);
    all = lines(s);
    expect(all.length, orig.length + 2);
    expect(all[2].inserted, isTrue);
    expect(all[3].measures.map((m) => m.id), orig[1].measures.map((m) => m.id));
  }, timeout: _timeout);

  testWidgets('created score (New Score): insertion, then undo and redo', (tester) async {
    final h = await created(tester);
    final s = h.state;
    expect(s.isCreatedScore, isTrue);
    final n0 = lines(s).length;
    noteIn(s, lines(s).first, step: 'G', octave: 4);
    await rendered(h);
    final eventsBefore = events(s, 0);

    await openDialog(h);
    await choose(h, 'staff-line-position', 'At the end');
    await type(h, 'staff-line-count', '2');
    await insert(h);
    healthy(h);
    expect(lines(s).length, n0 + 2);
    expect(lines(s).last.staves, hasLength(2), reason: 'inherits the grand staff');
    expect(events(s, 0), eventsBefore);

    // Undo and redo through the Edit toolbar.
    await h.tap(find.byKey(const ValueKey('edit-undo')));
    await rendered(h);
    healthy(h);
    expect(lines(s).length, n0);
    expect(events(s, 0), eventsBefore);
    await h.tap(find.byKey(const ValueKey('edit-redo')));
    await rendered(h);
    healthy(h);
    expect(lines(s).length, n0 + 2);
    expect(events(s, 0), eventsBefore);
  }, timeout: _timeout);

  testWidgets('single-staff created score: undo / redo of an insertion in an imported-style flow',
      (tester) async {
    final h = await created(tester, type: StaffType.treble);
    final s = h.state;
    final n0 = lines(s).length;
    await openDialog(h);
    await insert(h);
    healthy(h);
    expect(lines(s).length, n0 + 1);
    expect(lines(s).last.staves, hasLength(1));
    s.undoMusicEdit();
    await rendered(h);
    expect(lines(s).length, n0);
    s.redoMusicEdit();
    await rendered(h);
    expect(lines(s).length, n0 + 1);
    healthy(h);
  }, timeout: _timeout);

  // --- dialog lifecycle -------------------------------------------------------------

  testWidgets('cancelling (after typing, with the focus in a field) changes nothing', (tester) async {
    final h = await imported(tester);
    final s = h.state;
    final n0 = lines(s).length;
    final rev = s.recognitionRevision;
    await openDialog(h);
    await type(h, 'staff-line-count', '5');
    await h.tap(find.byKey(const ValueKey('staff-line-cancel')));
    await h.settle();
    expect(dialog(), findsNothing);
    healthy(h);
    expect(lines(s).length, n0);
    expect(s.recognitionRevision, rev);
    // Escape closes it the same way.
    await openDialog(h);
    await type(h, 'staff-line-measures', '3');
    await tester.sendKeyEvent(LogicalKeyboardKey.escape);
    await h.settle();
    expect(dialog(), findsNothing);
    healthy(h);
    expect(lines(s).length, n0);
  }, timeout: _timeout);

  testWidgets('a double click on Insert inserts once and keeps the workspace', (tester) async {
    final h = await imported(tester);
    final s = h.state;
    final n0 = lines(s).length;
    await openDialog(h);
    final button = find.byKey(const ValueKey('staff-line-insert'));
    // Two clicks before any frame: the second must not pop another route.
    await tester.tap(button);
    await tester.tap(button, warnIfMissed: false);
    await h.settle();
    expect(dialog(), findsNothing);
    await rendered(h);
    healthy(h);
    expect(lines(s).length, n0 + 1);
    expect(find.byKey(const ValueKey('desktop-mode-toolbar')), findsOneWidget);
  }, timeout: _timeout);

  testWidgets('invalid values keep the dialog open; the corrected value is inserted', (tester) async {
    final h = await imported(tester);
    final s = h.state;
    final n0 = lines(s).length;
    await openDialog(h);
    await type(h, 'staff-line-measures', '0');
    await h.tap(find.byKey(const ValueKey('staff-line-insert')));
    await h.settle();
    expect(dialog(), findsOneWidget);
    expect(lines(s).length, n0);
    await type(h, 'staff-line-measures', '3');
    await insert(h);
    healthy(h);
    expect(lines(s).last.measures, hasLength(3));
  }, timeout: _timeout);

  // --- shared infrastructure: other dialogs and score updates ----------------------

  testWidgets('New Score, Add Blank Page, Duplicate and Delete Page through the UI', (tester) async {
    final h = await Harness.start(tester);
    final s = h.state;
    await h.waitFor(() => s.engine != null, what: 'engine');
    await h.tap(find.byKey(const ValueKey('tb-new-score')));
    await h.settle();
    await h.tester.enterText(find.byKey(const ValueKey('new-score-title')), 'Lifecycle');
    await h.tester.pump();
    await h.run(() async {
      await h.tester.tap(find.byKey(const ValueKey('new-score-create')));
    });
    await h.waitFor(() => s.isCreatedScore && s.preview.result != null && !s.preview.busy, what: 'created score');
    await h.settle();
    expect(find.byKey(const ValueKey('new-score-dialog')), findsNothing);
    expect(s.annotations.mode, ScoreInteractionMode.edit);
    expect(s.pageCount, 1);

    // Add Blank Page (header button of the Pages panel).
    await h.tap(find.byKey(const ValueKey('pages-add-blank')));
    await h.settle();
    expect(find.byKey(const ValueKey('add-blank-page-dialog')), findsOneWidget);
    await h.run(() async => h.tester.tap(find.byKey(const ValueKey('blank-page-add'))));
    await h.waitFor(() => s.pageCount == 2, what: 'blank page');
    await rendered(h);
    expect(find.byKey(const ValueKey('add-blank-page-dialog')), findsNothing);

    // Duplicate and Delete (with its confirmation: the page holds a note).
    s.goToPage(0);
    noteIn(s, lines(s, 0).first);
    await rendered(h);
    await h.tap(find.byKey(const ValueKey('pages-actions')));
    await h.settle();
    await h.run(() async => h.tester.tap(find.byKey(const ValueKey('page-action-duplicate'))));
    await h.waitFor(() => s.pageCount == 3, what: 'duplicate');
    await rendered(h);
    // The page the actions apply to holds music: Delete asks first.
    final target = s.pageActionTarget;
    if (s.pageContent(target).events == 0) {
      s.goToPage(target);
      noteIn(s, lines(s, target).first);
      await rendered(h);
    }
    await h.tap(find.byKey(const ValueKey('pages-actions')));
    await h.settle();
    await h.tap(find.byKey(const ValueKey('page-action-delete')));
    await h.settle();
    expect(find.byKey(const ValueKey('delete-page-confirm')), findsOneWidget);
    await h.run(() async => h.tester.tap(find.byKey(const ValueKey('delete-page-confirm'))));
    await h.waitFor(() => s.pageCount == 2, what: 'delete');
    await rendered(h);
    // And Insert Staff Line on the result.
    await editDigital(h);
    await openDialog(h);
    await insert(h);
    healthy(h);
  }, timeout: _timeout);

  testWidgets('dialog text controllers outlive the exit transition and are disposed with the route',
      (tester) async {
    late TextEditingController seen;
    String? result;
    await tester.pumpWidget(MaterialApp(
      home: Builder(
        builder: (context) => TextButton(
          onPressed: () async {
            result = await showDialog<String>(
              context: context,
              builder: (_) => DialogTextControllers(
                initial: const ['a'],
                builder: (_, c, pop) {
                  seen = c.single;
                  return AlertDialog(
                    content: TextField(key: const ValueKey('f'), controller: c.single, autofocus: true),
                    actions: [
                      TextButton(key: const ValueKey('ok'), onPressed: () => pop(c.single.text), child: const Text('OK')),
                    ],
                  );
                },
              ),
            );
          },
          child: const Text('open'),
        ),
      ),
    ));
    await tester.tap(find.text('open'));
    await tester.pumpAndSettle();
    await tester.enterText(find.byKey(const ValueKey('f')), 'typed');
    await tester.tap(find.byKey(const ValueKey('ok')));
    await tester.tap(find.byKey(const ValueKey('ok')), warnIfMissed: false); // ignored
    await tester.pump();
    expect(result, 'typed'); // the Future completed …
    expect(find.byKey(const ValueKey('f')), findsOneWidget); // … the field is still built
    seen.text; // and its controller is alive (throws once disposed)
    await tester.pump(const Duration(milliseconds: 50));
    await tester.pumpAndSettle();
    expect(find.byKey(const ValueKey('f')), findsNothing);
    expect(() => seen.addListener(() {}), throwsFlutterError); // disposed with the route
    expect(tester.takeException(), isNull);
    expect(find.text('open'), findsOneWidget); // only the dialog was popped
  });

  testWidgets('one-field text dialogs (comments) close cleanly', (tester) async {
    String? result = 'unset';
    await tester.pumpWidget(MaterialApp(
      home: Builder(
        builder: (context) => TextButton(
          onPressed: () async => result = await showTextFieldDialog(context, title: 'Edit comment', initial: 'x', maxLines: 6),
          child: const Text('open'),
        ),
      ),
    ));
    await tester.tap(find.text('open'));
    await tester.pumpAndSettle();
    await tester.enterText(find.byType(TextField), 'hello');
    await tester.tap(find.text('Save'));
    await tester.pumpAndSettle();
    expect(result, 'hello');
    await tester.tap(find.text('open'));
    await tester.pumpAndSettle();
    await tester.tap(find.text('Cancel'));
    await tester.pumpAndSettle();
    expect(result, isNull);
    expect(tester.takeException(), isNull);
  });
}
