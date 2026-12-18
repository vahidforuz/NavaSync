// Recently opened scores and projects for the home screen. Stored locally
// (shared preferences on the device; no account, server or cloud). The
// list keeps the newest first, one entry per project (or per score when it
// was never saved as a project), with an optional small PNG thumbnail of
// the first page.

import 'dart:async';
import 'dart:convert';
import 'dart:io' show Platform;

import 'package:flutter/foundation.dart';
import 'package:path/path.dart' as p;
import 'package:shared_preferences/shared_preferences.dart';

@immutable
class RecentDocument {
  const RecentDocument({
    required this.documentPath,
    required this.openedAt,
    this.projectPath,
    this.pages = 0,
    this.thumbnail,
  });

  /// The imported score (PDF or image).
  final String documentPath;

  /// The saved project (*.nvsproj), when there is one.
  final String? projectPath;
  final int pages;
  final DateTime openedAt;

  /// Base64 PNG of the first page (small), or null.
  final String? thumbnail;

  /// One entry per project, or per score never saved as a project.
  String get key => projectPath ?? documentPath;
  bool get isProject => projectPath != null;
  String get name => p.basenameWithoutExtension(key);

  /// "PDF", "Image" or "Project".
  String get kindLabel {
    if (isProject) return 'Project';
    final ext = p.extension(documentPath).toLowerCase();
    return ext == '.pdf' ? 'PDF' : 'Image';
  }

  RecentDocument copyWith({
    String? projectPath,
    int? pages,
    DateTime? openedAt,
    String? thumbnail,
  }) => RecentDocument(
    documentPath: documentPath,
    projectPath: projectPath ?? this.projectPath,
    pages: pages ?? this.pages,
    openedAt: openedAt ?? this.openedAt,
    thumbnail: thumbnail ?? this.thumbnail,
  );

  Map<String, dynamic> toJson() => {
    'document': documentPath,
    if (projectPath != null) 'project': projectPath,
    'pages': pages,
    'opened': openedAt.toIso8601String(),
    if (thumbnail != null) 'thumbnail': thumbnail,
  };

  static RecentDocument? fromJson(Object? json) {
    if (json is! Map) return null;
    final doc = json['document'];
    final opened = DateTime.tryParse('${json['opened']}');
    if (doc is! String || doc.isEmpty || opened == null) return null;
    final project = json['project'];
    final pages = json['pages'];
    final thumb = json['thumbnail'];
    return RecentDocument(
      documentPath: doc,
      projectPath: project is String && project.isNotEmpty ? project : null,
      pages: pages is int && pages >= 0 ? pages : 0,
      openedAt: opened,
      thumbnail: thumb is String && thumb.isNotEmpty ? thumb : null,
    );
  }
}

/// Where the list is kept.
abstract class RecentStore {
  Future<String?> read();
  Future<void> write(String value);
}

/// In memory (tests; and when the platform storage is unavailable).
class MemoryRecentStore implements RecentStore {
  MemoryRecentStore([this.value]);
  String? value;
  @override
  Future<String?> read() async => value;
  @override
  Future<void> write(String v) async => value = v;
}

class PreferencesRecentStore implements RecentStore {
  static const key = 'navasync.recent_documents.v1';
  @override
  Future<String?> read() async =>
      (await SharedPreferences.getInstance()).getString(key);
  @override
  Future<void> write(String value) async =>
      (await SharedPreferences.getInstance()).setString(key, value);
}

class RecentDocuments extends ChangeNotifier {
  RecentDocuments({RecentStore? store, this.maxEntries = 12})
    : _store = store ?? MemoryRecentStore();

  /// Device storage, except under `flutter test` (which has no platform
  /// plugins): there the list stays in memory.
  factory RecentDocuments.platform() => RecentDocuments(
    store: Platform.environment.containsKey('FLUTTER_TEST')
        ? MemoryRecentStore()
        : PreferencesRecentStore(),
  );

  final RecentStore _store;
  final int maxEntries;
  List<RecentDocument> _items = const [];
  bool _loaded = false;
  Future<void>? _loading;

  List<RecentDocument> get items => _items;
  bool get loaded => _loaded;
  RecentDocument? get latest => _items.isEmpty ? null : _items.first;

  Future<void> load() => _loading ??= _load();

  Future<void> _load() async {
    try {
      final raw = await _store.read();
      if (raw != null) _items = decode(raw, maxEntries: maxEntries);
    } catch (e) {
      debugPrint('Recent documents not available: $e');
    }
    _loaded = true;
    notifyListeners();
  }

  /// Records that [documentPath] (and [projectPath]) is open now.
  Future<void> record({
    required String documentPath,
    String? projectPath,
    int pages = 0,
    DateTime? now,
  }) async {
    await load();
    _items = upsert(
      _items,
      RecentDocument(
        documentPath: documentPath,
        projectPath: projectPath,
        pages: pages,
        openedAt: now ?? DateTime.now(),
      ),
      maxEntries: maxEntries,
    );
    notifyListeners();
    await _save();
  }

  Future<void> setThumbnail(String key, String base64Png) async {
    final i = _items.indexWhere((e) => e.key == key);
    if (i < 0 || _items[i].thumbnail == base64Png) return;
    _items = [..._items]..[i] = _items[i].copyWith(thumbnail: base64Png);
    notifyListeners();
    await _save();
  }

  Future<void> remove(String key) async {
    _items = _items.where((e) => e.key != key).toList();
    notifyListeners();
    await _save();
  }

  Future<void> clear() async {
    _items = const [];
    notifyListeners();
    await _save();
  }

  Future<void> _save() async {
    try {
      await _store.write(encode(_items));
    } catch (e) {
      debugPrint('Recent documents not saved: $e');
    }
  }

  // --- pure helpers (tested) -------------------------------------------------

  static String encode(List<RecentDocument> items) =>
      jsonEncode([for (final e in items) e.toJson()]);

  static List<RecentDocument> decode(String raw, {int maxEntries = 12}) {
    final Object? json;
    try {
      json = jsonDecode(raw);
    } on FormatException {
      return const [];
    }
    if (json is! List) return const [];
    final out = <RecentDocument>[];
    for (final e in json) {
      final r = RecentDocument.fromJson(e);
      if (r != null && !out.any((o) => o.key == r.key)) out.add(r);
    }
    out.sort((a, b) => b.openedAt.compareTo(a.openedAt));
    return out.take(maxEntries).toList();
  }

  /// [entry] first; the same project (or score) is replaced, and a score
  /// that has just been saved as a project replaces its unsaved entry. A
  /// known thumbnail and page count are kept.
  static List<RecentDocument> upsert(
    List<RecentDocument> items,
    RecentDocument entry, {
    int maxEntries = 12,
  }) {
    RecentDocument? previous;
    final rest = <RecentDocument>[];
    for (final e in items) {
      final same =
          e.key == entry.key ||
          (entry.isProject &&
              !e.isProject &&
              e.documentPath == entry.documentPath);
      if (same) {
        previous ??= e;
      } else {
        rest.add(e);
      }
    }
    final merged = RecentDocument(
      documentPath: entry.documentPath,
      projectPath: entry.projectPath,
      pages: entry.pages > 0 ? entry.pages : (previous?.pages ?? 0),
      openedAt: entry.openedAt,
      thumbnail: entry.thumbnail ?? previous?.thumbnail,
    );
    return [merged, ...rest].take(maxEntries).toList();
  }
}
