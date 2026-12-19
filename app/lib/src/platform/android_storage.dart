// Android storage (Storage Access Framework) for NavaSync.
//
// Android has no file system "Save as" or "choose folder" dialog that yields a
// writable path: outputs are written to a private staging file or folder and
// then copied, through the system picker, to a document or folder the user
// chooses (Downloads, Documents, Google Drive, ...). No storage permission is
// needed. Imported documents and projects are kept in the app's private
// storage so that projects and the recent list keep working after Android
// clears the cache where the file picker places its copies.
//
// The native side is android/app/src/main/kotlin/.../AndroidStorage.kt.

import 'dart:io';

import 'package:flutter/services.dart';
import 'package:path/path.dart' as p;

class AndroidStorage {
  AndroidStorage._();

  /// The single instance (one channel per application).
  static final instance = AndroidStorage._();

  static const _channel = MethodChannel('navasync/storage');

  String? _files;
  String? _cache;
  // Staging path -> content URI of the document or folder chosen by the user.
  final _targets = <String, String>{};

  Future<void> _directories() async {
    if (_files != null) return;
    final dirs = await _channel.invokeMapMethod<String, String>('directories');
    _files = dirs!['files'];
    _cache = dirs['cache'];
  }

  /// Persistent, private application storage.
  Future<String> filesDir() async {
    await _directories();
    return _files!;
  }

  Future<String> _stagingDir() async {
    await _directories();
    final dir = Directory(p.join(_cache!, 'outgoing', '${DateTime.now().microsecondsSinceEpoch}'));
    await dir.create(recursive: true);
    return dir.path;
  }

  /// Copies a document picked by the user (a temporary copy in the cache)
  /// into private storage. Documents with the same name and size are reused.
  Future<String> keepImportedDocument(String pickedPath) async {
    final root = await filesDir();
    final source = File(pickedPath);
    if (p.isWithin(root, pickedPath)) return pickedPath;
    final dir = Directory(p.join(root, 'documents'));
    await dir.create(recursive: true);
    final name = p.basename(pickedPath);
    final length = await source.length();
    var target = File(p.join(dir.path, name));
    for (var i = 2; await target.exists(); i++) {
      if (await target.length() == length) return target.path; // already imported
      target = File(p.join(dir.path, '${p.basenameWithoutExtension(name)} ($i)${p.extension(name)}'));
    }
    await source.copy(target.path);
    return target.path;
  }

  /// Location of a project in private storage (Android keeps projects in the
  /// app, listed in Recents, and they can still be opened from any folder).
  Future<String> projectPath(String suggestedName) async {
    final dir = Directory(p.join(await filesDir(), 'projects'));
    await dir.create(recursive: true);
    return p.join(dir.path, p.basename(suggestedName));
  }

  /// Asks where to save [suggestedName] (system "Save to" dialog) and returns
  /// a staging path to write it to; [commit] then copies it there. Null when
  /// cancelled.
  Future<String?> chooseSaveFile(String suggestedName, String mimeType) async {
    final uri = await _channel.invokeMethod<String>('createDocument', {'name': suggestedName, 'mimeType': mimeType});
    if (uri == null) return null;
    final path = p.join(await _stagingDir(), p.basename(suggestedName));
    _targets[path] = uri;
    return path;
  }

  /// Asks for a destination folder and returns an empty staging folder to
  /// export into; [commit] then copies its contents. Null when cancelled.
  Future<String?> chooseFolder() async {
    final uri = await _channel.invokeMethod<String>('openDocumentTree');
    if (uri == null) return null;
    final path = await _stagingDir();
    _targets[path] = uri;
    return path;
  }

  /// Whether [path] was returned by [chooseSaveFile] or [chooseFolder] and
  /// has not been committed yet.
  bool isStaged(String path) => _targets.containsKey(path);

  /// Copies a staged file or folder to the location the user chose, then
  /// removes the staging copy. Returns the number of files written.
  Future<int> commit(String path) async {
    final uri = _targets.remove(path);
    if (uri == null) return 0;
    try {
      final isDir = await FileSystemEntity.isDirectory(path);
      return await _channel.invokeMethod<int>(
            isDir ? 'copyDirectoryToTree' : 'copyFileToDocument',
            {'source': path, 'uri': uri},
          ) ??
          0;
    } on PlatformException catch (e) {
      throw FileSystemException('Cannot write to the chosen location: ${e.message}', path);
    } finally {
      final staged = FileSystemEntity.isDirectorySync(path) ? Directory(path) : File(path).parent;
      if (await staged.exists()) await staged.delete(recursive: true);
    }
  }
}
