import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/pipeline.dart';
import 'package:navasync_app/src/ui/bottom_panel.dart';
import 'package:navasync_app/src/ui/left_sidebar.dart';
import 'package:navasync_app/src/ui/right_sidebar.dart';

import 'support/fixtures.dart';
import 'support/harness.dart';

void main() {
  late Fixtures fx;
  setUpAll(() async => fx = await Fixtures.create());

  testWidgets('empty state, menus and panels are present', (tester) async {
    final h = await Harness.start(tester);
    expect(find.text('No document open'), findsOneWidget);
    // One application toolbar: identity and the three-dot menu, whose
    // categories hold the former menu bar's commands.
    expect(find.byKey(const ValueKey('tb-app-name')), findsOneWidget);
    await h.tap(find.byKey(const ValueKey('tb-menu')));
    for (final m in ['File', 'Edit', 'View', 'Recognition', 'Tools', 'Settings', 'Help & About']) {
      expect(find.text(m), findsOneWidget, reason: m);
    }
    await tester.sendKeyEvent(LogicalKeyboardKey.escape);
    await tester.pump();
    expect(find.byType(LeftSidebar), findsOneWidget);
    expect(find.byType(RightSidebar), findsOneWidget);
    // The technical bottom panel is hidden by default (responsive redesign).
    expect(find.byType(BottomPanel), findsNothing);
    h.state.togglePanel(bottom: true);
    await tester.pump();
    expect(find.byType(BottomPanel), findsOneWidget);
    // Document actions are disabled without a document.
    final run = tester.widget<ButtonStyleButton>(find.byKey(const ValueKey('tb-run')));
    expect(run.onPressed, isNull);
    // Collapsible panels.
    h.state.togglePanel(left: true, right: true, bottom: true);
    await tester.pump();
    expect(find.byType(LeftSidebar), findsNothing);
    expect(find.byType(RightSidebar), findsNothing);
    expect(find.byType(BottomPanel), findsNothing);
  });

  testWidgets('opens a score through the toolbar and displays the original page', (tester) async {
    final h = await Harness.start(tester);
    h.dialogs.scores.add(fx.singlePage);
    await h.tap(find.byKey(const ValueKey('tb-open')));
    await h.waitFor(() => h.state.hasDocument, what: 'document');
    await h.idle();
    expect(h.state.engine!.stageState(0, Stage.import), StageState.completed);
    await h.waitFor(() => find.byType(RawImage).evaluate().length >= 2, what: 'page image and thumbnail');
    expect(find.text('Page 1'), findsWidgets);
    // Fit and zoom change the shared transform.
    await h.tap(find.byKey(const ValueKey('tb-fit-page')));
    final fit = h.state.zoom;
    expect(fit, greaterThan(0));
    h.state.zoomBy(2);
    expect(h.state.zoom, closeTo(fit * 2, 1e-6));
    await h.tap(find.byKey(const ValueKey('tb-fit-width')));
    // Properties come from the engine.
    await h.tap(find.text('Properties'));
    await h.settle();
    expect(find.text('Document'), findsOneWidget);
    expect(find.text('sample_scan.png'), findsOneWidget);
  });

  testWidgets('invalid documents show an error state', (tester) async {
    final h = await Harness.start(tester);
    h.dialogs.scores.add(fx.corrupt);
    await h.tap(find.byKey(const ValueKey('tb-open')));
    await h.waitFor(() => !h.state.opening && h.state.lastError != null, what: 'error');
    await tester.pump();
    expect(find.textContaining('Cannot open'), findsWidgets);
    expect(h.state.hasDocument, isFalse);
  });

  testWidgets('multi-page navigation, side-by-side and theme', (tester) async {
    final h = await Harness.start(tester);
    if (!h.state.engine!.pdfSupported) return;
    await h.run(() => h.state.openDocument(fx.multiPagePdf));
    await h.idle();
    expect(h.state.pageCount, 2);
    await h.tap(find.byKey(const ValueKey('tb-next')));
    expect(h.state.currentPage, 1);
    await h.idle();
    expect(h.state.engine!.stageState(1, Stage.import), StageState.completed);
    await h.tap(find.byKey(const ValueKey('tb-prev')));
    expect(h.state.currentPage, 0);
    await tester.enterText(find.byKey(const ValueKey('tb-page-field')), '2');
    await tester.testTextInput.receiveAction(TextInputAction.done);
    await tester.pump();
    expect(h.state.currentPage, 1);
    // Thumbnails: tapping page 1.
    await h.waitFor(() => h.state.thumbnails.length == 2, what: 'thumbnails');
    await h.tap(find.byKey(const ValueKey('page-thumb-0')));
    expect(h.state.currentPage, 0);
    // Side-by-side shows two panes sharing one transform.
    await h.tap(find.byKey(const ValueKey('tb-compare')));
    expect(find.byKey(const ValueKey('view-selector-secondary')), findsOneWidget);
    expect(find.text('Deskew is not available'), findsNothing);
    expect(find.textContaining('Run the “Deskew” stage'), findsOneWidget);
    h.state.setThemeMode(ThemeMode.dark);
    await tester.pump();
    await tester.pump(const Duration(milliseconds: 400)); // theme animation
    expect(Theme.of(tester.element(find.byType(LeftSidebar))).brightness, Brightness.dark);
  });

  testWidgets('small window: every panel and side-by-side lay out without overflow', (tester) async {
    // The smallest desktop layout (narrower windows use the tablet layout).
    final h = await Harness.start(tester, size: const Size(1200, 640));
    h.state.togglePanel(bottom: true);
    await h.run(() => h.state.openDocument(fx.singlePage));
    await h.idle();
    await h.run(() => h.state.runCurrentPage(Stage.rests, RunMode.upTo));
    await h.idle();
    h.state.setSideBySide(true);
    await h.settle();
    for (final tab in ['Properties', 'Overlays', 'Inspector']) {
      await h.tap(find.text(tab).first);
      await h.settle();
    }
    for (final tab in ['Log', 'Warnings (', 'Errors (', 'Statistics', 'Progress']) {
      await tester.ensureVisible(find.textContaining(tab).first);
      await h.settle();
      await h.tap(find.textContaining(tab).first);
      await h.settle();
    }
    h.state.select(h.state.current!.symbols.first.id);
    await h.settle();
    // Layout overflows are reported as exceptions by the test framework.
    expect(tester.takeException(), isNull);
  });
}
