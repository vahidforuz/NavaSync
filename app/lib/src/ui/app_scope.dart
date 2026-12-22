import 'dart:io';

import 'package:file_selector/file_selector.dart';
import 'package:flutter/widgets.dart';

import '../platform/android_storage.dart';
import '../state/app_state.dart';

/// File dialogs, injectable so that widget tests can supply paths.
///
/// On Android (see [AndroidStorage]) picked documents and projects are kept in
/// the app's private storage, projects are saved there, and exports are
/// written to a staging file or folder that [finishSave] copies to the
/// location chosen in the system dialog.
class FileDialogs {
  const FileDialogs();

  static bool get _android => Platform.isAndroid;

  static const scoreTypes = XTypeGroup(
    label: 'Scores (PDF, PNG, JPEG, TIFF, BMP)',
    extensions: ['pdf', 'png', 'jpg', 'jpeg', 'tif', 'tiff', 'bmp'],
  );
  static const projectTypes = XTypeGroup(label: 'MaestroVision project', extensions: ['nvsproj']);

  Future<String?> openScore() async => _keep(await openFile(acceptedTypeGroups: const [scoreTypes]));

  static const pdfTypes = XTypeGroup(label: 'PDF scores', extensions: ['pdf']);
  static const imageTypes = XTypeGroup(
    label: 'Score images (PNG, JPEG, TIFF, BMP)',
    extensions: ['png', 'jpg', 'jpeg', 'tif', 'tiff', 'bmp'],
  );

  /// Home screen quick actions: a PDF, or a photo or scan of a score.
  Future<String?> openPdf() async => _keep(await openFile(acceptedTypeGroups: const [pdfTypes]));

  Future<String?> openImage() async => _keep(await openFile(acceptedTypeGroups: const [imageTypes]));

  Future<String?> openProject() async {
    final picked = (await openFile(acceptedTypeGroups: const [projectTypes]))?.path;
    if (picked == null || !_android) return picked;
    // The picker's copy lives in the cache: keep the project with the others.
    final kept = await AndroidStorage.instance.projectPath(picked);
    if (kept != picked) await File(picked).copy(kept);
    return kept;
  }

  Future<String?> saveProject(String suggestedName) async {
    if (_android) return AndroidStorage.instance.projectPath(suggestedName);
    return (await getSaveLocation(acceptedTypeGroups: const [projectTypes], suggestedName: suggestedName))?.path;
  }

  /// A folder to export into. Call [finishSave] with it once written.
  Future<String?> chooseDirectory() async {
    if (_android) return AndroidStorage.instance.chooseFolder();
    return getDirectoryPath(confirmButtonText: 'Export here');
  }

  /// A PNG file to write. Call [finishSave] with it once written.
  Future<String?> savePng(String suggestedName) async {
    if (_android) return AndroidStorage.instance.chooseSaveFile(suggestedName, 'image/png');
    return (await getSaveLocation(
      acceptedTypeGroups: const [XTypeGroup(label: 'PNG image', extensions: ['png'])],
      suggestedName: suggestedName,
    ))
        ?.path;
  }

  /// Delivers an output written to a path from [chooseDirectory] or
  /// [savePng] (Android: copies it to the chosen location). No-op elsewhere.
  Future<void> finishSave(String path) async {
    if (_android && AndroidStorage.instance.isStaged(path)) await AndroidStorage.instance.commit(path);
  }

  Future<String?> _keep(XFile? picked) async {
    final path = picked?.path;
    if (path == null || !_android) return path;
    return AndroidStorage.instance.keepImportedDocument(path);
  }
}

class AppScope extends InheritedNotifier<AppState> {
  const AppScope({super.key, required AppState state, required this.dialogs, required super.child})
      : super(notifier: state);

  final FileDialogs dialogs;

  static AppState of(BuildContext context) => context.dependOnInheritedWidgetOfExactType<AppScope>()!.notifier!;

  static AppState read(BuildContext context) => context.getInheritedWidgetOfExactType<AppScope>()!.notifier!;

  static FileDialogs dialogsOf(BuildContext context) => context.getInheritedWidgetOfExactType<AppScope>()!.dialogs;
}
