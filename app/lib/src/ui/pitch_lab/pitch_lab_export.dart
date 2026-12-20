// Step 23.7: saving a Pitch Detection Lab export. Desktop: the system save
// dialog. Android: a private staging file copied to the document chosen in
// the system "Save to" dialog (Storage Access Framework), as for PDFs.

import 'dart:io';

import 'package:file_selector/file_selector.dart';
import 'package:flutter/material.dart';

import '../../pitch/pitch_export.dart';
import '../../pitch/pitch_lab_controller.dart';
import '../../platform/android_storage.dart';

Future<void> savePitchExport(BuildContext context, PitchLabController c, PitchExportKind kind) async {
  final messenger = ScaffoldMessenger.of(context);
  final name = pitchExportFileName(kind, DateTime.now());
  try {
    final content = c.export(kind);
    String? path;
    if (Platform.isAndroid) {
      path = await AndroidStorage.instance.chooseSaveFile(name, kind.mimeType);
    } else {
      final location = await getSaveLocation(
        suggestedName: name,
        acceptedTypeGroups: [
          XTypeGroup(
            label: kind.extension.toUpperCase(),
            extensions: [kind.extension],
            mimeTypes: [kind.mimeType],
          ),
        ],
        confirmButtonText: 'Save',
      );
      path = location?.path;
      if (path != null && !path.toLowerCase().endsWith('.${kind.extension}')) {
        path = '$path.${kind.extension}';
      }
    }
    if (path == null) return;
    await File(path).writeAsString(content);
    if (Platform.isAndroid && AndroidStorage.instance.isStaged(path)) {
      await AndroidStorage.instance.commit(path);
    }
    messenger.showSnackBar(SnackBar(content: Text('Exported ${kind.label.toLowerCase()}.')));
  } catch (e) {
    messenger.showSnackBar(SnackBar(content: Text('Export failed: $e')));
  }
}
