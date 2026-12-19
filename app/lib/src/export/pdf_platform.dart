// Step 21.5: Save, Share and Print of an exported PDF, per platform, offline.
//
// Desktop (Linux, macOS, Windows): Save uses the system save dialog; Print
// sends the file to the default printer (`lp` on Linux and macOS) or, where
// that is not available, opens it in the system PDF viewer to print from
// there; Share opens the file in the system viewer (from which it can be
// sent) and reveals its folder. Android and iOS have no system share or
// print sheet without platform plugins, which this offline build does not
// include: the actions say so instead of failing silently. On Android, Save
// writes to a staging file that [PdfPlatform.finishSave] copies to the
// document chosen in the system "Save to" dialog (Storage Access Framework).

import 'dart:io';

import 'package:file_selector/file_selector.dart';

import '../platform/android_storage.dart';

class PdfPlatformResult {
  const PdfPlatformResult(this.ok, this.message);
  final bool ok;
  final String message;
}

class PdfPlatform {
  const PdfPlatform();

  bool get isMobile => Platform.isAndroid || Platform.isIOS;

  bool get canPrint => !isMobile;
  bool get canShare => !isMobile;

  String get unavailableOnMobile =>
      'Not available on ${Platform.isIOS ? 'iOS' : 'Android'} in this build: '
      'the system share and print sheets need platform plugins. Save the PDF '
      'and open it from the Files app.';

  /// Asks where to save ("Save as" dialog). Null when cancelled. Call
  /// [finishSave] once the PDF is written.
  Future<String?> chooseSavePath(String fileName) async {
    if (Platform.isAndroid) {
      final name = fileName.toLowerCase().endsWith('.pdf') ? fileName : '$fileName.pdf';
      return AndroidStorage.instance.chooseSaveFile(name, 'application/pdf');
    }
    final location = await getSaveLocation(
      suggestedName: fileName,
      acceptedTypeGroups: const [
        XTypeGroup(
          label: 'PDF',
          extensions: ['pdf'],
          mimeTypes: ['application/pdf'],
          uniformTypeIdentifiers: ['com.adobe.pdf'],
        ),
      ],
      confirmButtonText: 'Save',
    );
    if (location == null) return null;
    final path = location.path;
    return path.toLowerCase().endsWith('.pdf') ? path : '$path.pdf';
  }

  /// Delivers a PDF written to a path from [chooseSavePath] (Android: copies
  /// it to the chosen document). No-op on the desktop.
  Future<void> finishSave(String path) async {
    if (Platform.isAndroid && AndroidStorage.instance.isStaged(path)) {
      await AndroidStorage.instance.commit(path);
    }
  }

  /// Sends [pdf] to the default printer, or opens it to print.
  Future<PdfPlatformResult> printPdf(String pdf) async {
    if (isMobile) return PdfPlatformResult(false, unavailableOnMobile);
    if (Platform.isLinux || Platform.isMacOS) {
      try {
        final r = await Process.run('lp', [pdf]);
        if (r.exitCode == 0) {
          final job = '${r.stdout}'.trim();
          return PdfPlatformResult(
            true,
            job.isEmpty
                ? 'Sent to the default printer.'
                : 'Sent to the default printer ($job).',
          );
        }
        final open = await _open(pdf);
        return PdfPlatformResult(
          open,
          open
              ? 'No default printer is available (${'${r.stderr}'.trim()}). The PDF was opened in the system viewer: print it from there.'
              : 'Printing failed: ${'${r.stderr}'.trim()}',
        );
      } on ProcessException {
        // No CUPS client: open the viewer instead.
      }
    }
    final open = await _open(pdf, print: Platform.isWindows);
    return PdfPlatformResult(
      open,
      open
          ? 'The PDF was opened in the system viewer: print it from there.'
          : 'No application to print PDF files was found.',
    );
  }

  /// Opens [pdf] in the system viewer, from which it can be sent.
  Future<PdfPlatformResult> sharePdf(String pdf) async {
    if (isMobile) return PdfPlatformResult(false, unavailableOnMobile);
    final open = await _open(pdf);
    return PdfPlatformResult(
      open,
      open
          ? 'Opened in the system viewer. The file is at $pdf'
          : 'No application to open PDF files was found. The file is at $pdf',
    );
  }

  Future<bool> _open(String path, {bool print = false}) async {
    try {
      final ProcessResult r;
      if (Platform.isLinux) {
        r = await Process.run('xdg-open', [path]);
      } else if (Platform.isMacOS) {
        r = await Process.run('open', [path]);
      } else if (Platform.isWindows) {
        r = await Process.run('powershell', [
          '-NoProfile',
          '-Command',
          print
              ? 'Start-Process -FilePath \$args[0] -Verb Print'
              : 'Start-Process -FilePath \$args[0]',
          path,
        ]);
      } else {
        return false;
      }
      return r.exitCode == 0;
    } on ProcessException {
      return false;
    }
  }
}
