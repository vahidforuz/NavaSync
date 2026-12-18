import 'package:file_selector/file_selector.dart';
import 'package:flutter/widgets.dart';

import '../state/app_state.dart';

/// File dialogs, injectable so that widget tests can supply paths.
class FileDialogs {
  const FileDialogs();

  static const scoreTypes = XTypeGroup(
    label: 'Scores (PDF, PNG, JPEG, TIFF, BMP)',
    extensions: ['pdf', 'png', 'jpg', 'jpeg', 'tif', 'tiff', 'bmp'],
  );
  static const projectTypes = XTypeGroup(label: 'NavaSync project', extensions: ['nvsproj']);

  Future<String?> openScore() async => (await openFile(acceptedTypeGroups: const [scoreTypes]))?.path;

  static const pdfTypes = XTypeGroup(label: 'PDF scores', extensions: ['pdf']);
  static const imageTypes = XTypeGroup(
    label: 'Score images (PNG, JPEG, TIFF, BMP)',
    extensions: ['png', 'jpg', 'jpeg', 'tif', 'tiff', 'bmp'],
  );

  /// Home screen quick actions: a PDF, or a photo or scan of a score.
  Future<String?> openPdf() async => (await openFile(acceptedTypeGroups: const [pdfTypes]))?.path;

  Future<String?> openImage() async => (await openFile(acceptedTypeGroups: const [imageTypes]))?.path;

  Future<String?> openProject() async => (await openFile(acceptedTypeGroups: const [projectTypes]))?.path;

  Future<String?> saveProject(String suggestedName) async =>
      (await getSaveLocation(acceptedTypeGroups: const [projectTypes], suggestedName: suggestedName))?.path;

  Future<String?> chooseDirectory() => getDirectoryPath(confirmButtonText: 'Export here');

  Future<String?> savePng(String suggestedName) async => (await getSaveLocation(
        acceptedTypeGroups: const [XTypeGroup(label: 'PNG image', extensions: ['png'])],
        suggestedName: suggestedName,
      ))
          ?.path;
}

class AppScope extends InheritedNotifier<AppState> {
  const AppScope({super.key, required AppState state, required this.dialogs, required super.child})
      : super(notifier: state);

  final FileDialogs dialogs;

  static AppState of(BuildContext context) => context.dependOnInheritedWidgetOfExactType<AppScope>()!.notifier!;

  static AppState read(BuildContext context) => context.getInheritedWidgetOfExactType<AppScope>()!.notifier!;

  static FileDialogs dialogsOf(BuildContext context) => context.getInheritedWidgetOfExactType<AppScope>()!.dialogs;
}
