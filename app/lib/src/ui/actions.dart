// User commands shared by the menu bar, the toolbar and keyboard shortcuts.

import 'dart:io' show File, FileSystemException;

import 'package:flutter/material.dart';
import 'package:path/path.dart' as p;

import '../models/pipeline.dart';
import '../project/project_file.dart';
import '../state/app_state.dart';
import '../state/recent_documents.dart';
import 'app_scope.dart';
import 'export_dialog.dart';
import 'pdf_export_dialog.dart';

class AppCommands {
  AppCommands(this.context);
  final BuildContext context;

  AppState get s => AppScope.read(context);
  FileDialogs get dialogs => AppScope.dialogsOf(context);

  void _snack(String text, {bool error = false}) {
    final m = ScaffoldMessenger.maybeOf(context);
    m?.showSnackBar(
      SnackBar(
        content: Text(text),
        backgroundColor: error ? Theme.of(context).colorScheme.error : null,
        duration: Duration(seconds: error ? 6 : 3),
      ),
    );
  }

  /// Asks before discarding unsaved results; true = continue.
  Future<bool> confirmDiscard(String action) async {
    if (!s.dirty || !s.hasDocument) return true;
    final r = await showDialog<String>(
      context: context,
      builder: (c) => AlertDialog(
        title: const Text('Unsaved changes'),
        content: Text(
          'The recognition results and settings of '
          '“${p.basename(s.documentPath ?? '')}” have not been saved.\n$action anyway?',
        ),
        actions: [
          TextButton(
            onPressed: () => Navigator.pop(c, 'cancel'),
            child: const Text('Cancel'),
          ),
          if (canSave)
            TextButton(
              onPressed: () => Navigator.pop(c, 'save'),
              child: const Text('Save project…'),
            ),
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

  bool get canSave => s.hasDocument && !s.running;

  /// Saves the project (asks for a location the first time or with
  /// [saveAs]). Returns true when saved.
  Future<bool> saveProject({bool saveAs = false}) async {
    if (!s.hasDocument) return false;
    if (s.running) {
      _snack(
        'Wait for the running recognition to finish before saving.',
        error: true,
      );
      return false;
    }
    var path = saveAs ? null : s.projectPath;
    path ??= await dialogs.saveProject(
      '${p.basenameWithoutExtension(s.documentPath!)}.$kProjectExtension',
    );
    if (path == null) return false;
    try {
      await s.saveProject(path);
      _snack('Project saved: ${p.basename(s.projectPath!)}');
      return true;
    } on ProjectException catch (e) {
      _snack(e.message, error: true);
      return false;
    }
  }

  Future<void> openProject([String? path]) async {
    if (!s.canImport) {
      return _snack('Stop the running recognition first.', error: true);
    }
    if (!await confirmDiscard('Open another project')) return;
    path ??= await dialogs.openProject();
    if (path == null) return;
    try {
      final warnings = await s.openProject(
        path,
        locateDocument: _locateDocument,
      );
      if (warnings.isNotEmpty && context.mounted) {
        await showDialog<void>(
          context: context,
          builder: (c) => AlertDialog(
            title: const Text('Project opened with warnings'),
            content: SizedBox(
              width: 520,
              child: Column(
                mainAxisSize: MainAxisSize.min,
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  for (final w in warnings)
                    Padding(
                      padding: const EdgeInsets.only(bottom: 6),
                      child: Text('• $w'),
                    ),
                ],
              ),
            ),
            actions: [
              TextButton(
                onPressed: () => Navigator.pop(c),
                child: const Text('OK'),
              ),
            ],
          ),
        );
      }
    } on ProjectException catch (e) {
      if (!context.mounted) return;
      await showDialog<void>(
        context: context,
        builder: (c) => AlertDialog(
          title: const Text('Cannot open the project'),
          content: SelectableText(e.message),
          actions: [
            TextButton(
              onPressed: () => Navigator.pop(c),
              child: const Text('OK'),
            ),
          ],
        ),
      );
    }
  }

  Future<String?> _locateDocument(ProjectDocumentRef ref) async {
    if (!context.mounted) return null;
    final ok = await showDialog<bool>(
      context: context,
      builder: (c) => AlertDialog(
        title: const Text('Score document not found'),
        content: Text(
          'The project refers to\n${ref.path}\nwhich no longer exists. Locate the document?',
        ),
        actions: [
          TextButton(
            onPressed: () => Navigator.pop(c, false),
            child: const Text('Cancel'),
          ),
          FilledButton(
            onPressed: () => Navigator.pop(c, true),
            child: const Text('Locate…'),
          ),
        ],
      ),
    );
    return ok == true ? dialogs.openScore() : null;
  }

  /// Opens (imports) a score. Feature 20: an automatic recognition of the
  /// previous score is cancelled, and the new one is recognized and its
  /// digital score generated automatically (Settings › Recognition).
  Future<void> openDocument([String? path]) async {
    if (!s.canImport) {
      return _snack('Stop the running recognition first.', error: true);
    }
    if (!await confirmDiscard('Open another document')) return;
    path ??= await dialogs.openScore();
    if (path == null) return;
    final ok = await s.importScore(path);
    if (!ok) _snack(s.lastError ?? 'Cannot open the document', error: true);
  }

  /// Home screen: import a PDF or an image of a score (same import as
  /// [openDocument], with the file picker limited to that kind).
  Future<void> importPdf() => _import(dialogs.openPdf);
  Future<void> importImage() => _import(dialogs.openImage);

  Future<void> _import(Future<String?> Function() pick) async {
    if (!s.canImport) {
      return _snack('Stop the running recognition first.', error: true);
    }
    if (!await confirmDiscard('Open another document')) return;
    final path = await pick();
    if (path == null) return;
    final ok = await s.importScore(path);
    if (!ok) _snack(s.lastError ?? 'Cannot open the document', error: true);
  }

  /// Reopens a recent score or project. A file that no longer exists is
  /// reported (and can be removed from the list by the caller).
  Future<bool> openRecent(RecentDocument r) async {
    final path = r.projectPath ?? r.documentPath;
    if (!File(path).existsSync()) {
      _snack('${p.basename(path)} was moved or deleted.', error: true);
      return false;
    }
    if (r.isProject) {
      await openProject(path);
    } else {
      await openDocument(path);
    }
    return true;
  }

  Future<void> closeDocument() async {
    if (!s.hasDocument) return;
    if (!await confirmDiscard('Close the document')) return;
    await s.closeDocument();
  }

  /// Every stage on every page (Shift+F5, menus): the toolbar's Run All
  /// Pages, with the same checks, warning and feedback.
  Future<void> runAll() => recognize(RecognitionScope.allPages);

  /// Every stage on the current page (F5, menus): Run Current Page.
  Future<void> runPage() => recognize(RecognitionScope.currentPage);

  /// Stop / Cancel: an automatic recognition job (feature 20) or a run.
  void stop() => s.cancelAutomaticRecognition();

  /// The recognition toolbar's commands: the same runs as [runPage] and
  /// [runAll] (every stage up to the last one), with a warning before pages
  /// holding manual corrections are processed again, and feedback when the
  /// run ends. [onDetails] opens the messages (Details action of an error).
  Future<void> recognize(
    RecognitionScope scope, {
    VoidCallback? onDetails,
  }) async {
    // Captured now: the toolbar that started the run may be gone when the
    // run ends (e.g. full-screen reading hides it).
    final messenger = ScaffoldMessenger.maybeOf(context);
    final colors = Theme.of(context).colorScheme;
    void tell(String text, {bool error = false}) {
      messenger?.hideCurrentSnackBar();
      messenger?.showSnackBar(
        SnackBar(
          content: Text(text),
          backgroundColor: error ? colors.error : null,
          duration: Duration(seconds: error ? 8 : 3),
          action: error && onDetails != null
              ? SnackBarAction(
                  label: 'Details',
                  textColor: colors.onError,
                  onPressed: onDetails,
                )
              : null,
        ),
      );
    }

    final state = s;
    final model = state.recognitionToolbar;
    final blocked = model.blockedReason;
    if (blocked != null) return tell(blocked);
    if (scope == RecognitionScope.allPages && model.singlePage) {
      return tell('This document has a single page: use Run Current Page.');
    }
    final pages = model.pagesToRun(scope);
    if (pages.isEmpty) return tell(model.nothingToDo(scope));
    final corrected = [
      for (final p in pages)
        if (state.pageHasCorrections(p)) p,
    ];
    if (corrected.isNotEmpty) {
      if (!context.mounted) return;
      final go = await showDialog<bool>(
        context: context,
        builder: (c) => AlertDialog(
          key: const ValueKey('rerecognize-dialog'),
          icon: const Icon(Icons.warning_amber_rounded),
          title: const Text('Recognize corrected pages again?'),
          content: Text(reRecognitionWarning(corrected)),
          actions: [
            TextButton(
              onPressed: () => Navigator.pop(c, false),
              child: const Text('Cancel'),
            ),
            FilledButton(
              key: const ValueKey('rerecognize-confirm'),
              onPressed: () => Navigator.pop(c, true),
              child: const Text('Recognize'),
            ),
          ],
        ),
      );
      if (go != true) return;
      // The state may have changed while the dialog was open.
      if (state.recognitionToolbar.blockedReason != null) {
        return tell(state.recognitionToolbar.blockedReason!);
      }
    }
    final page = state.currentPage;
    final count = state.pageCount;
    if (scope == RecognitionScope.currentPage) {
      await state.runCurrentPage(Stage.last, RunMode.upTo);
    } else {
      await state.runAllPages();
    }
    final f = recognitionFeedback(
      scope: scope,
      page: page,
      pageCount: count,
      outcome: state.lastRunOutcome,
      failures: state.lastRunFailures,
    );
    tell(f.text, error: f.error);
  }

  Future<void> exportResults() async {
    if (!s.hasDocument) return;
    await showExportDialog(context);
  }

  /// Step 21.5: Export PDF of the digital score (enabled with [canExportPdf]).
  bool get canExportPdf =>
      s.hasDocument && s.preview.result != null && !s.running;
  Future<void> exportPdf() => showPdfExportDialog(context, s);

  Future<void> exportViewImage() async {
    if (!s.hasDocument) return;
    final view = s.primaryView;
    final name =
        '${p.basenameWithoutExtension(s.documentPath!)}-p${s.currentPage + 1}-${view.name}.png';
    final path = await dialogs.savePng(name);
    if (path == null) return;
    final file = path.endsWith('.png') ? path : '$path.png';
    var err = await exportViewPng(s, view, file);
    if (err == null) {
      try {
        await dialogs.finishSave(file);
      } on FileSystemException catch (e) {
        err = e.message;
      }
    }
    _snack(err ?? 'View exported to ${p.basename(path)}', error: err != null);
  }

  // Step 16.9: the digital score's own pages in Digital score mode.
  void previousPage() => s.goToNavigationPage(s.pageNavigation.index - 1);
  void nextPage() => s.goToNavigationPage(s.pageNavigation.index + 1);
}
