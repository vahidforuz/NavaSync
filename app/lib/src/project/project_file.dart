// NavaSync project files (*.nvsproj): a versioned JSON document holding the
// document reference, the non-default engine parameters, the recognition
// results produced by the engine for each page and workspace preferences.
// See docs/gui.md ("Project format").

import 'dart:convert';
import 'dart:io';

import 'package:path/path.dart' as p;

const String kProjectFormat = 'navasync.project';
/// 1: engine results per page. 2: adds each page's manual corrections
/// (navasync.correction_set/1); version 1 files load with none. 3: blank
/// score creation: the page order ("page_layout": pages of the document and
/// blank pages) and, for a score created in the application, "score" (title,
/// composer, settings) instead of a document. Version 3 is written only when
/// needed (a created score, or a document whose pages were added, moved or
/// deleted), so other projects stay readable by earlier versions.
const int kProjectFormatVersion = 3;
const int kProjectFormatVersionWithoutPages = 2;
const String kProjectExtension = 'nvsproj';

class ProjectException implements Exception {
  ProjectException(this.message);
  final String message;
  @override
  String toString() => message;
}

class ProjectDocumentRef {
  ProjectDocumentRef({
    required this.path,
    this.relativePath,
    this.contentHash = '',
    this.pageCount = 0,
    this.sourceFormat = '',
  });

  factory ProjectDocumentRef.fromJson(Map<String, dynamic> j) => ProjectDocumentRef(
        path: j['path'] as String? ?? '',
        relativePath: j['relative_path'] as String?,
        contentHash: j['content_hash'] as String? ?? '',
        pageCount: (j['page_count'] as num?)?.toInt() ?? 0,
        sourceFormat: j['source_format'] as String? ?? '',
      );

  final String path; // absolute when saved
  final String? relativePath; // relative to the project file
  final String contentHash; // engine's FNV-1a hash of the file bytes
  final int pageCount;
  final String sourceFormat;

  Map<String, dynamic> toJson() => {
        'path': path,
        if (relativePath != null) 'relative_path': relativePath,
        'content_hash': contentHash,
        'page_count': pageCount,
        'source_format': sourceFormat,
      };

  /// Existing document file: the absolute path, else the path relative to
  /// the project (project and document moved together), else null.
  String? resolve(String projectPath) {
    if (path.isNotEmpty && File(path).existsSync()) return path;
    final rel = relativePath;
    if (rel != null && rel.isNotEmpty) {
      final candidate = p.normalize(p.join(p.dirname(projectPath), rel));
      if (File(candidate).existsSync()) return candidate;
    }
    return null;
  }
}

/// Engine results of one page, stored verbatim as the engine produced them.
class ProjectPage {
  ProjectPage(
      {required this.index,
      required this.status,
      this.page,
      this.symbols,
      this.relationships,
      this.report,
      this.measures,
      this.signatures,
      this.ledger,
      this.pitch,
      this.corrections});

  factory ProjectPage.fromJson(Map<String, dynamic> j) => ProjectPage(
        index: (j['index'] as num).toInt(),
        status: (j['status'] as Map<String, dynamic>?) ?? const {},
        page: j['page'] as Map<String, dynamic>?,
        symbols: j['symbols'] as Map<String, dynamic>?,
        relationships: j['relationships'] as Map<String, dynamic>?,
        report: j['report'] as Map<String, dynamic>?,
        measures: j['measures'] as Map<String, dynamic>?,
        signatures: j['signatures'] as Map<String, dynamic>?,
        ledger: j['ledger'] as Map<String, dynamic>?,
        pitch: j['pitch'] as Map<String, dynamic>?,
        corrections: j['corrections'] as Map<String, dynamic>?,
      );

  final int index;
  final Map<String, dynamic> status; // navasync.page_status/1
  final Map<String, dynamic>? page; // navasync.page/1
  final Map<String, dynamic>? symbols; // navasync.symbols/1
  final Map<String, dynamic>? relationships; // navasync.relationships/1
  final Map<String, dynamic>? report; // navasync.recognition_report/1
  final Map<String, dynamic>? measures; // navasync.measures/1 (stage 12)
  /// Step 13 results (key/time signatures, musical context, report), as
  /// shown when the project was saved; optional (older projects lack it).
  /// Signature corrections themselves are part of [corrections].
  final Map<String, dynamic>? signatures;

  /// Step 14 results (extended staff geometry, staff assignment, ledger
  /// lines), as in PageRecognition.ledgerJson. Absent in older projects.
  final Map<String, dynamic>? ledger;

  /// Step 15 results (interpreted notes, pitch candidates, report), as in
  /// PageRecognition.pitchJson. Absent in older projects. Manual pitch
  /// overrides themselves are notehead attributes in [corrections].
  final Map<String, dynamic>? pitch;
  /// Manual corrections relative to the automatic result (version 2;
  /// navasync.correction_set/1). [symbols] and [relationships] already
  /// include them.
  final Map<String, dynamic>? corrections;

  Map<String, dynamic> toJson() => {
        'index': index,
        'status': status,
        if (page != null) 'page': page,
        if (symbols != null) 'symbols': symbols,
        if (relationships != null) 'relationships': relationships,
        if (report != null) 'report': report,
        if (measures != null) 'measures': measures,
        if (signatures != null) 'signatures': signatures,
        if (ledger != null) 'ledger': ledger,
        if (pitch != null) 'pitch': pitch,
        if (corrections != null) 'corrections': corrections,
      };
}

class ProjectFile {
  ProjectFile({
    required this.document,
    required this.parameters,
    required this.pages,
    required this.workspace,
    this.annotations,
    this.engineVersion = '',
    this.appVersion = '',
    this.score,
    this.pageLayout,
    DateTime? savedAt,
  }) : savedAt = savedAt ?? DateTime.now().toUtc();

  /// A score created in the application (navasync NewScoreSettings JSON);
  /// null for an imported document.
  final Map<String, dynamic>? score;

  /// Page order: {"source": k} (page k of the document) or {"blank":
  /// settings}; null = the document's pages in order.
  final List<Map<String, dynamic>>? pageLayout;

  bool get isCreatedScore => score != null;

  final ProjectDocumentRef document;
  final Map<String, String> parameters; // non-default values by name
  final List<ProjectPage> pages;
  final Map<String, dynamic> workspace;
  /// Vector annotations are project data, independent of musical corrections.
  final Map<String, dynamic>? annotations;
  final String engineVersion;
  final String appVersion;
  final DateTime savedAt;

  Map<String, dynamic> toJson() => {
        'format': kProjectFormat,
        'version': score != null || pageLayout != null ? kProjectFormatVersion : kProjectFormatVersionWithoutPages,
        'saved_at': savedAt.toIso8601String(),
        'engine_version': engineVersion,
        'app_version': appVersion,
        'document': document.toJson(),
        'parameters': parameters,
        'pages': [for (final page in pages) page.toJson()],
        'workspace': workspace,
        if (annotations != null) 'annotations': annotations,
        if (score != null) 'score': score,
        if (pageLayout != null) 'page_layout': pageLayout,
      };

  /// Parses a project; throws [ProjectException] for anything that is not a
  /// readable project of a supported version.
  static ProjectFile parse(String text) {
    final Object? root;
    try {
      root = jsonDecode(text);
    } on FormatException catch (e) {
      throw ProjectException('The project file is corrupted (invalid JSON: ${e.message}).');
    }
    if (root is! Map<String, dynamic>) throw ProjectException('The project file is corrupted (not a JSON object).');
    if (root['format'] != kProjectFormat) {
      throw ProjectException('This is not a MaestroVision project (format "${root['format']}").');
    }
    final version = root['version'];
    if (version is! int) throw ProjectException('The project file has no valid version.');
    if (version > kProjectFormatVersion) {
      throw ProjectException('The project was saved by a newer version of MaestroVision (format version $version; '
          'this version reads up to $kProjectFormatVersion).');
    }
    if (version < 1) throw ProjectException('Unsupported project format version $version.');
    final annotationData = root['annotations'];
    if (annotationData != null &&
        (annotationData is! Map<String, dynamic> || annotationData['version'] != 1)) {
      throw ProjectException('The project contains an unsupported annotation schema. Open it with a compatible version of MaestroVision.');
    }
    try {
      final doc = root['document'];
      if (doc is! Map<String, dynamic>) throw ProjectException('The project has no document reference.');
      return ProjectFile(
        document: ProjectDocumentRef.fromJson(doc),
        parameters: {
          for (final e in (root['parameters'] as Map<String, dynamic>? ?? const {}).entries) e.key: '${e.value}',
        },
        pages: [
          for (final pg in (root['pages'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
            ProjectPage.fromJson(pg),
        ],
        workspace: root['workspace'] as Map<String, dynamic>? ?? const {},
        annotations: annotationData as Map<String, dynamic>?,
        engineVersion: root['engine_version'] as String? ?? '',
        appVersion: root['app_version'] as String? ?? '',
        score: root['score'] as Map<String, dynamic>?,
        pageLayout: root['page_layout'] is List
            ? (root['page_layout'] as List<dynamic>).cast<Map<String, dynamic>>()
            : null,
        savedAt: DateTime.tryParse(root['saved_at'] as String? ?? ''),
      );
    } on ProjectException {
      rethrow;
    } catch (e) {
      throw ProjectException('The project file is corrupted ($e).');
    }
  }

  static Future<ProjectFile> load(String path) async {
    final f = File(path);
    if (!await f.exists()) throw ProjectException('Project file not found: $path');
    final String text;
    try {
      text = await f.readAsString();
    } on FileSystemException catch (e) {
      throw ProjectException('Cannot read the project file: ${e.message}');
    } on FormatException {
      throw ProjectException('The project file is corrupted (not UTF-8 text).');
    }
    return parse(text);
  }

  /// Writes atomically: a temporary file next to the target is renamed over
  /// it, so an interrupted save never destroys the previous project.
  Future<void> save(String path) async {
    final text = const JsonEncoder.withIndent(' ').convert(toJson());
    final tmp = File('$path.tmp-${DateTime.now().microsecondsSinceEpoch}');
    try {
      await tmp.writeAsString(text, flush: true);
      await tmp.rename(path);
    } on FileSystemException catch (e) {
      if (await tmp.exists()) await tmp.delete();
      throw ProjectException('Cannot write the project file: ${e.message} (${e.path ?? path})');
    }
  }
}

/// Document reference with a path relative to the project file.
ProjectDocumentRef documentRefFor(String documentPath, String projectPath,
    {String contentHash = '', int pageCount = 0, String sourceFormat = ''}) {
  final abs = p.normalize(p.absolute(documentPath));
  String? rel;
  try {
    rel = p.relative(abs, from: p.dirname(p.absolute(projectPath)));
  } catch (_) {
    rel = null;
  }
  return ProjectDocumentRef(
      path: abs, relativePath: rel, contentHash: contentHash, pageCount: pageCount, sourceFormat: sourceFormat);
}
