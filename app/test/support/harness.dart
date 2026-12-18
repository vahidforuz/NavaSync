// Widget-test harness: the real application widget tree over the real
// native engine. File dialogs are replaced by queued answers.

import 'dart:async';

import 'package:flutter/material.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/main.dart';
import 'package:navasync_app/src/state/app_state.dart';
import 'package:navasync_app/src/ui/app_scope.dart';

class ScriptedDialogs extends FileDialogs {
  ScriptedDialogs();
  final List<String?> scores = [];
  final List<String?> projects = [];
  final List<String?> saveLocations = [];
  final List<String?> directories = [];
  final List<String?> pngLocations = [];

  String? _take(List<String?> q) => q.isEmpty ? null : q.removeAt(0);

  @override
  Future<String?> openScore() async => _take(scores);
  @override
  Future<String?> openProject() async => _take(projects);
  @override
  Future<String?> saveProject(String suggestedName) async => _take(saveLocations);
  @override
  Future<String?> chooseDirectory() async => _take(directories);
  @override
  Future<String?> savePng(String suggestedName) async => _take(pngLocations);
}

class Harness {
  Harness(this.tester, this.state, this.dialogs);
  final WidgetTester tester;
  final AppState state;
  final ScriptedDialogs dialogs;

  static Future<Harness> start(WidgetTester tester, {Size size = const Size(1600, 1000)}) async {
    await tester.binding.setSurfaceSize(size);
    final state = AppState();
    final dialogs = ScriptedDialogs();
    await tester.pumpWidget(NavaSyncApp(state: state, dialogs: dialogs));
    await tester.pump();
    final h = Harness(tester, state, dialogs);
    addTearDown(() async {
      await tester.pumpWidget(const SizedBox());
      await tester.runAsync(() async {
        state.dispose();
        await Future<void>.delayed(const Duration(milliseconds: 50));
      });
      await tester.binding.setSurfaceSize(null);
    });
    return h;
  }

  /// Lets isolates, image decoding and timers progress until [condition].
  Future<void> waitFor(bool Function() condition, {Duration timeout = const Duration(seconds: 60), String? what}) async {
    final end = DateTime.now().add(timeout);
    while (!condition()) {
      if (DateTime.now().isAfter(end)) throw TimeoutException('waiting for ${what ?? 'condition'}');
      await tester.runAsync(() => Future<void>.delayed(const Duration(milliseconds: 30)));
      await tester.pump();
    }
    await tester.pump();
  }

  Future<void> idle() => waitFor(() => !state.running && !state.opening, what: 'idle');

  /// Runs an async state operation that uses isolates.
  Future<T?> run<T>(Future<T> Function() body) async {
    final f = tester.runAsync(body);
    final r = await f;
    await tester.pump();
    return r;
  }

  /// Finishes animations (pumpAndSettle cannot be used while progress
  /// indicators spin).
  Future<void> settle() async {
    for (var i = 0; i < 10; i++) {
      await tester.pump(const Duration(milliseconds: 60));
    }
  }

  Future<void> tap(Finder f) async {
    await tester.tap(f);
    await tester.pump();
  }

  /// Chooses [item] in the [menu] category of the toolbar's three-dot menu.
  Future<void> openMenu(String menu, String item) async {
    await tap(find.byKey(const ValueKey('tb-menu')));
    await settle();
    await tap(find.text(menu));
    await settle();
    await tap(find.text(item).last);
    await tester.pump();
  }
}
