// User commands shared by the menu bar, the toolbar and keyboard shortcuts.

import 'package:flutter/material.dart';
import 'package:path/path.dart' as p;

import '../models/pipeline.dart';
import '../state/app_state.dart';
import 'app_scope.dart';

class AppCommands {
  AppCommands(this.context);
  final BuildContext context;

  AppState get s => AppScope.read(context);
  FileDialogs get dialogs => AppScope.dialogsOf(context);

  void _snack(String text, {bool error = false}) {
    final m = ScaffoldMessenger.maybeOf(context);
    m?.showSnackBar(SnackBar(
      content: Text(text),
      backgroundColor: error ? Theme.of(context).colorScheme.error : null,
      duration: Duration(seconds: error ? 6 : 3),
    ));
  }

  /// Asks before discarding unsaved results; true = continue.
  Future<bool> confirmDiscard(String action) async {
    if (!s.dirty || !s.hasDocument) return true;
    final r = await showDialog<String>(
      context: context,
      builder: (c) => AlertDialog(
        title: const Text('Unsaved changes'),
        content: Text('The recognition results and settings of '
            '“${p.basename(s.documentPath ?? '')}” have not been saved.\n$action anyway?'),
        actions: [
          TextButton(onPressed: () => Navigator.pop(c, 'cancel'), child: const Text('Cancel')),
          if (canSave) TextButton(onPressed: () => Navigator.pop(c, 'save'), child: const Text('Save project…')),
          FilledButton(
            key: const ValueKey('discard-button'),
            onPressed: () => Navigator.pop(c, 'discard'),
            child: const Text('Discard changes'),
          ),
        ],
      ),
    );
    if (r == 'save') return saveProject();
    return r == 'discard';
  }

  /// Overridden when project persistence is available.
  bool get canSave => false;
  Future<bool> saveProject({bool saveAs = false}) async => false;

  Future<void> openDocument([String? path]) async {
    if (s.running) return _snack('Stop the running recognition first.', error: true);
    if (!await confirmDiscard('Open another document')) return;
    path ??= await dialogs.openScore();
    if (path == null) return;
    final ok = await s.openDocument(path);
    if (!ok) _snack(s.lastError ?? 'Cannot open the document', error: true);
  }

  Future<void> closeDocument() async {
    if (!s.hasDocument) return;
    if (!await confirmDiscard('Close the document')) return;
    await s.closeDocument();
  }

  Future<void> runAll() async {
    if (!s.hasDocument || s.running) return;
    await s.runAllPages();
  }

  Future<void> runPage() async {
    if (!s.hasDocument || s.running) return;
    await s.runCurrentPage(Stage.rests, RunMode.upTo);
  }

  void stop() => s.cancelRun();

  void previousPage() => s.goToPage(s.currentPage - 1);
  void nextPage() => s.goToPage(s.currentPage + 1);
}
