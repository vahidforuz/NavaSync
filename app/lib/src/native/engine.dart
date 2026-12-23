// High-level access to one native session. Expensive calls (open, run,
// images, export) execute on a background isolate so the UI never blocks;
// the C ABI allows reads, progress and cancellation during a run.

import 'dart:convert';
import 'dart:ffi';
import 'dart:isolate';
import 'dart:typed_data';

import 'package:ffi/ffi.dart';

import '../models/pipeline.dart';
import '../models/signatures.dart';
import 'bindings.dart';
import 'library_loader.dart';

/// A failure reported by the engine.
class EngineException implements Exception {
  EngineException(this.code, this.message);
  final int code;
  final String message;

  bool get cancelled => code == NsStatus.cancelled;

  String get codeName => switch (code) {
    NsStatus.invalidArgument => 'invalid argument',
    NsStatus.io => 'file error',
    NsStatus.unsupported => 'unsupported',
    NsStatus.processing => 'processing error',
    NsStatus.cancelled => 'cancelled',
    NsStatus.state => 'not available',
    _ => 'internal error',
  };

  @override
  String toString() => message.isEmpty ? codeName : message;
}

/// An RGBA image copied out of native memory.
class RgbaImage {
  RgbaImage(this.width, this.height, this.pixels);
  final int width;
  final int height;
  final Uint8List pixels; // width * height * 4, tightly packed
}

class EngineLogEntry {
  EngineLogEntry(this.level, this.component, this.message, this.time);
  final String level;
  final String component;
  final String message;
  final DateTime time;
}

class RunProgress {
  const RunProgress(this.running, this.page, this.stage);
  final bool running;
  final int page;
  final Stage? stage;
}

void _check(NavaSyncBindings b, int status) {
  if (status != NsStatus.ok) throw EngineException(status, b.takeLastError());
}

Pointer<NsSession> _session(int address) =>
    Pointer<NsSession>.fromAddress(address);

// --- functions executed on worker isolates (address = native session) --------

String _assistWorker(int address, int page, String request) {
  final b = loadNavaSync();
  final q = request.toNativeUtf8();
  try {
    final r = b.sessionAssist(_session(address), page, q);
    if (r == nullptr) {
      throw EngineException(NsStatus.invalidArgument, b.takeLastError());
    }
    return b.takeString(r)!;
  } finally {
    calloc.free(q);
  }
}

void _openWorker(int address, String path) {
  final b = loadNavaSync();
  final p = path.toNativeUtf8();
  try {
    _check(b, b.sessionOpen(_session(address), p));
  } finally {
    calloc.free(p);
  }
}

/// Step 16.5.3: native render (Verovio) of [page] (-1: all pages) and the
/// SVG of every rendered page, on a worker isolate.
(String, List<String>) _renderWorker(int address, int page, String request) {
  final b = loadNavaSync();
  final q = request.toNativeUtf8();
  final out = calloc<Pointer<Utf8>>();
  try {
    _check(b, b.sessionRenderPreview(_session(address), page, q, out));
    final json = b.takeString(out.value) ?? '{}';
    final pages = <String>[];
    final n = b.sessionRenderedPageCount(_session(address));
    for (var i = 1; i <= n; i++) {
      out.value = nullptr;
      _check(b, b.sessionRenderedSvg(_session(address), i, out));
      pages.add(b.takeString(out.value) ?? '');
    }
    return (json, pages);
  } finally {
    calloc.free(q);
    calloc.free(out);
  }
}

/// Step 21.5: the export render (not kept by the session) with its SVG pages.
String _renderExportWorker(int address, int page, String request) {
  final b = loadNavaSync();
  final q = request.toNativeUtf8();
  final out = calloc<Pointer<Utf8>>();
  try {
    _check(b, b.sessionRenderExport(_session(address), page, q, out));
    return b.takeString(out.value) ?? '{}';
  } finally {
    calloc.free(q);
    calloc.free(out);
  }
}

String _pdfWriteWorker(String request, List<String> svgs, String path) {
  final b = loadNavaSync();
  final q = request.toNativeUtf8();
  final p = path.toNativeUtf8();
  final pages = calloc<Pointer<Utf8>>(svgs.isEmpty ? 1 : svgs.length);
  final out = calloc<Pointer<Utf8>>();
  try {
    for (var i = 0; i < svgs.length; i++) {
      pages[i] = svgs[i].toNativeUtf8();
    }
    _check(b, b.pdfWrite(q, pages, svgs.length, p, out));
    return b.takeString(out.value) ?? '{}';
  } finally {
    for (var i = 0; i < svgs.length; i++) {
      if (pages[i] != nullptr) calloc.free(pages[i]);
    }
    calloc.free(pages);
    calloc.free(q);
    calloc.free(p);
    calloc.free(out);
  }
}

int _pdfPageCountWorker(String path) {
  final b = loadNavaSync();
  final p = path.toNativeUtf8();
  try {
    final n = b.pdfFilePageCount(p);
    if (n < 0) throw EngineException(NsStatus.io, b.takeLastError());
    return n;
  } finally {
    calloc.free(p);
  }
}

(int, int, TransferableTypedData) _pdfPageImageWorker(
  String path,
  int page,
  int maxDim,
) {
  final b = loadNavaSync();
  final p = path.toNativeUtf8();
  final img = calloc<NsImage>();
  try {
    _check(b, b.pdfRenderFilePage(p, page, maxDim, img));
    final w = img.ref.width, h = img.ref.height, stride = img.ref.stride;
    final out = Uint8List(w * h * 4);
    final src = img.ref.pixels.asTypedList(stride * h);
    for (var y = 0; y < h; y++) {
      out.setRange(y * w * 4, (y + 1) * w * 4, src, y * stride);
    }
    return (w, h, TransferableTypedData.fromList([out]));
  } finally {
    b.imageFree(img);
    calloc.free(img);
    calloc.free(p);
  }
}

String _previewWorker(int address, int page, String request) {
  final b = loadNavaSync();
  final q = request.toNativeUtf8();
  final out = calloc<Pointer<Utf8>>();
  try {
    _check(b, b.sessionPreviewMusicXml(_session(address), page, q, out));
    return b.takeString(out.value) ?? '{}';
  } finally {
    calloc.free(q);
    calloc.free(out);
  }
}

void _exportRenderedWorker(int address, int page, String request, String dir) {
  final b = loadNavaSync();
  final q = request.toNativeUtf8();
  final d = dir.toNativeUtf8();
  try {
    _check(b, b.sessionExportRenderedPreview(_session(address), page, q, d));
  } finally {
    calloc.free(q);
    calloc.free(d);
  }
}

void _runWorker(int address, int page, int stage, int mode) {
  final b = loadNavaSync();
  _check(b, b.sessionRun(_session(address), page, stage, mode));
}

void _exportWorker(
  int address,
  int page,
  String dir,
  bool debug,
  bool overlays,
) {
  final b = loadNavaSync();
  final p = dir.toNativeUtf8();
  try {
    _check(
      b,
      b.sessionExport(
        _session(address),
        page,
        p,
        debug ? 1 : 0,
        overlays ? 1 : 0,
      ),
    );
  } finally {
    calloc.free(p);
  }
}

void _exportDocumentWorker(int address, String dir, bool debug, bool overlays) {
  final b = loadNavaSync();
  final p = dir.toNativeUtf8();
  try {
    _check(
      b,
      b.sessionExportDocument(
        _session(address),
        p,
        debug ? 1 : 0,
        overlays ? 1 : 0,
      ),
    );
  } finally {
    calloc.free(p);
  }
}

void _closeWorker(int address) {
  final b = loadNavaSync();
  _check(b, b.sessionClose(_session(address)));
}

(int, int, TransferableTypedData) _imageWorker(
  int address,
  int page,
  int view,
  int maxDim,
  bool thumbnail,
) {
  final b = loadNavaSync();
  final img = calloc<NsImage>();
  try {
    final status = thumbnail
        ? b.sessionThumbnail(_session(address), page, maxDim, img)
        : b.sessionImage(_session(address), page, view, maxDim, img);
    _check(b, status);
    final w = img.ref.width, h = img.ref.height, stride = img.ref.stride;
    final out = Uint8List(w * h * 4);
    final src = img.ref.pixels.asTypedList(stride * h);
    for (var y = 0; y < h; y++) {
      out.setRange(y * w * 4, (y + 1) * w * 4, src, y * stride);
    }
    return (w, h, TransferableTypedData.fromList([out]));
  } finally {
    b.imageFree(img);
    calloc.free(img);
  }
}

/// One native session (one open document). Not thread-safe on the Dart side:
/// use it from the UI isolate; it dispatches heavy work itself.
class NativeEngine {
  NativeEngine._(this._b, this._address);

  /// Loads the library and creates a session.
  factory NativeEngine.create() {
    final b = loadNavaSync();
    final s = b.sessionCreate();
    if (s == nullptr) {
      throw EngineException(NsStatus.internal, b.takeLastError());
    }
    return NativeEngine._(b, s.address);
  }

  final NavaSyncBindings _b;
  int _address;
  int _activeWorkers = 0;
  bool _disposed = false;

  String get engineVersion => _b.engineVersion().toDartString();
  bool get pdfSupported => _b.pdfSupported() == 1;
  String? get libraryPath => loadedLibraryPath;
  bool get disposed => _disposed;

  Pointer<NsSession> get _s {
    if (_disposed) throw StateError('engine disposed');
    return _session(_address);
  }

  Future<T> _worker<T>(T Function() body) async {
    _s; // throws when disposed
    _activeWorkers++;
    try {
      return await Isolate.run(body);
    } finally {
      _activeWorkers--;
    }
  }

  Future<void> open(String path) {
    final a = _address;
    return _worker(() => _openWorker(a, path));
  }

  Future<void> close() {
    final a = _address;
    return _worker(() => _closeWorker(a));
  }

  int get pageCount => _b.sessionPageCount(_s);

  Future<void> run(int page, Stage stage, RunMode mode) {
    final a = _address;
    final st = stage.id, m = mode.code;
    return _worker(() => _runWorker(a, page, st, m));
  }

  void cancel() {
    if (!_disposed) _b.sessionCancel(_s);
  }

  RunProgress progress() {
    final page = calloc<Int32>(), stage = calloc<Int32>();
    try {
      final running = _b.sessionProgress(_s, page, stage) == 1;
      return RunProgress(
        running,
        page.value,
        stage.value > 0 ? Stage.byId(stage.value) : null,
      );
    } finally {
      calloc.free(page);
      calloc.free(stage);
    }
  }

  StageState stageState(int page, Stage stage) =>
      StageState.fromCode(_b.sessionStageState(_s, page, stage.id));

  void invalidate(int page, Stage from, {bool reset = false}) =>
      _check(_b, _b.sessionInvalidate(_s, page, from.id, reset ? 1 : 0));

  void setParameter(String name, String value) {
    final n = name.toNativeUtf8(), v = value.toNativeUtf8();
    try {
      _check(_b, _b.sessionSetParameter(_s, n, v));
    } finally {
      calloc.free(n);
      calloc.free(v);
    }
  }

  void resetParameters() => _check(_b, _b.sessionResetParameters(_s));

  /// A JSON document as text; throws [EngineException] when unavailable.
  String jsonText(int page, int kind) {
    final r = _b.sessionJson(_s, page, kind);
    if (r == nullptr) throw EngineException(NsStatus.state, _b.takeLastError());
    return _b.takeString(r)!;
  }

  Map<String, dynamic> json(int page, int kind) =>
      jsonDecode(jsonText(page, kind)) as Map<String, dynamic>;

  /// Runs the native accidental, time-signature and context prerequisites.
  Future<void> runStep13(int page) => run(page, Stage.barlines, RunMode.upTo);

  SignatureRecognitionResult signatures(int page) =>
      SignatureRecognitionResult.fromNative(
        json(page, JsonKind.keySignatures),
        json(page, JsonKind.timeSignatures),
        json(page, JsonKind.musicalContext),
        json(page, JsonKind.signatureReport),
      );

  List<KeySignature> keySignatures(int page) => [
    for (final item
        in json(page, JsonKind.keySignatures)['signatures'] as List<dynamic>)
      KeySignature.fromJson(item as Map<String, dynamic>),
  ];
  List<TimeSignature> timeSignatures(int page) => [
    for (final item
        in json(page, JsonKind.timeSignatures)['signatures'] as List<dynamic>)
      TimeSignature.fromJson(item as Map<String, dynamic>),
  ];
  List<MusicalContext> musicalContexts(int page) => [
    for (final item
        in json(page, JsonKind.musicalContext)['contexts'] as List<dynamic>)
      MusicalContext.fromJson(item as Map<String, dynamic>),
  ];
  List<MusicalContext> contextIssues(int page) =>
      (json(page, JsonKind.contextIssues)['contexts'] as List<dynamic>? ??
              const [])
          .map((e) => MusicalContext.fromJson(e as Map<String, dynamic>))
          .toList();

  MusicalContext contextAt(int page, int staff, String measureId, double x) {
    final id = measureId.toNativeUtf8();
    try {
      final text = _b.sessionContextAt(_s, page, staff, id, x);
      if (text == nullptr) {
        throw EngineException(NsStatus.invalidArgument, _b.takeLastError());
      }
      final parsed = jsonDecode(_b.takeString(text)!) as Map<String, dynamic>;
      return MusicalContext.fromJson(
        (parsed['contexts'] as List<dynamic>).single as Map<String, dynamic>,
      );
    } finally {
      calloc.free(id);
    }
  }

  void recalculateContext(int page) =>
      _check(_b, _b.sessionRecalculateContext(_s, page));

  /// Step 14 recalculation on the corrected graph as one undoable
  /// transaction: with [redetect], automatic ledger lines are detected again
  /// (user-made, edited or verified ones are kept; deleted ones stay
  /// deleted); otherwise only the automatic associations are recomputed.
  /// Returns {removed, added, related, unrelated, suppressed, edit}.
  Map<String, dynamic> recalculateLedgerLines(int page, {bool redetect = true}) {
    final out = calloc<Pointer<Utf8>>();
    try {
      _check(
        _b,
        _b.sessionRecalculateLedgerLines(_s, page, redetect ? 1 : 0, out),
      );
      return jsonDecode(_b.takeString(out.value) ?? '{}')
          as Map<String, dynamic>;
    } finally {
      calloc.free(out);
    }
  }

  /// Step 15: the interpreted note of one notehead ("N12") or note
  /// ("note_N12"): {interpreted: navasync.interpreted_notes/1, candidates:
  /// navasync.pitch_candidates/1}.
  Map<String, dynamic> notePitch(int page, String id) {
    final q = id.toNativeUtf8();
    try {
      final text = _b.sessionNotePitch(_s, page, q);
      if (text == nullptr) {
        throw EngineException(NsStatus.invalidArgument, _b.takeLastError());
      }
      return jsonDecode(_b.takeString(text)!) as Map<String, dynamic>;
    } finally {
      calloc.free(q);
    }
  }

  /// Step 15 manual pitch correction as one undoable transaction:
  /// {"notehead": "N12", "action": "set", "step": "F", "octave": 4,
  /// "alter": 1} | {"action": "verify"} | {"action": "clear"}. Returns the
  /// navasync.edit_result/1 document; throws (nothing changed) when refused.
  Map<String, dynamic> pitchCorrection(int page, Map<String, dynamic> request) {
    final q = jsonEncode(request).toNativeUtf8();
    final out = calloc<Pointer<Utf8>>();
    try {
      _check(_b, _b.sessionPitchCorrection(_s, page, q, out));
      return jsonDecode(_b.takeString(out.value) ?? '{}')
          as Map<String, dynamic>;
    } finally {
      calloc.free(q);
      calloc.free(out);
    }
  }

  /// Step 15 recalculation from the current corrected inputs: returns
  /// {resolved, ambiguous, unresolved, manual}.
  Map<String, dynamic> recalculatePitches(int page) {
    final out = calloc<Pointer<Utf8>>();
    try {
      _check(_b, _b.sessionRecalculatePitches(_s, page, out));
      return jsonDecode(_b.takeString(out.value) ?? '{}')
          as Map<String, dynamic>;
    } finally {
      calloc.free(out);
    }
  }

  /// Step 16: the duration of one note ("N12") or rest ("R3"):
  /// navasync.event_duration/1.
  Map<String, dynamic> eventDuration(int page, String id) {
    final q = id.toNativeUtf8();
    try {
      final text = _b.sessionEventDuration(_s, page, q);
      if (text == nullptr) {
        throw EngineException(NsStatus.invalidArgument, _b.takeLastError());
      }
      return jsonDecode(_b.takeString(text)!) as Map<String, dynamic>;
    } finally {
      calloc.free(q);
    }
  }

  /// Step 16 manual duration correction as one undoable transaction:
  /// {"symbol": "N12", "action": "set", "type": "quarter", "dots": 1,
  /// "tuplet": {"actual": 3, "normal": 2}, "full_measure": false,
  /// "multi_measure": 0} | verify | clear | add_dot |
  /// {"dot": "P3", "action": "delete_dot"} |
  /// {"dot": "P3", "symbol": "N12", "action": "associate_dot"}.
  Map<String, dynamic> durationCorrection(
    int page,
    Map<String, dynamic> request,
  ) {
    final q = jsonEncode(request).toNativeUtf8();
    final out = calloc<Pointer<Utf8>>();
    try {
      _check(_b, _b.sessionDurationCorrection(_s, page, q, out));
      return jsonDecode(_b.takeString(out.value) ?? '{}')
          as Map<String, dynamic>;
    } finally {
      calloc.free(q);
      calloc.free(out);
    }
  }

  /// Step 16.6 musical editing of notes and rests ("op": list | insert_note
  /// | insert_rest | delete | set_pitch | move | set_accidental |
  /// set_duration | replace | verify | restore | reset_edits); one undoable
  /// transaction per request, all or nothing. Returns navasync.music_edit/1
  /// (or navasync.music_events/1 for "list").
  Map<String, dynamic> musicEdit(int page, Map<String, dynamic> request) {
    final q = jsonEncode(request).toNativeUtf8();
    final out = calloc<Pointer<Utf8>>();
    try {
      _check(_b, _b.sessionMusicEdit(_s, page, q, out));
      return jsonDecode(_b.takeString(out.value) ?? '{}') as Map<String, dynamic>;
    } finally {
      calloc.free(q);
      calloc.free(out);
    }
  }

  /// Blank score creation and page management (ns_session_pages):
  /// new_score | restore | list | insert_blank | duplicate | delete | move |
  /// undo | redo. Returns navasync.pages/1 (see models/score_pages.dart).
  /// Each operation takes a few milliseconds (no recognition runs).
  Map<String, dynamic> pages(Map<String, dynamic> request) {
    final q = jsonEncode(request).toNativeUtf8();
    final out = calloc<Pointer<Utf8>>();
    try {
      _check(_b, _b.sessionPages(_s, q, out));
      return jsonDecode(_b.takeString(out.value) ?? '{}') as Map<String, dynamic>;
    } finally {
      calloc.free(q);
      calloc.free(out);
    }
  }

  /// Step 16.5 MusicXML preview of [page] (or of every page with durations
  /// when page is -1). [policy] is "draft" or "strict". Returns
  /// navasync.preview/1: {status, musicxml, source_map, report}.
  Map<String, dynamic> previewMusicXml(
    int page, {
    String policy = 'draft',
    String? title,
  }) {
    final q = jsonEncode({
      'policy': policy,
      'title': ?title,
    }).toNativeUtf8();
    final out = calloc<Pointer<Utf8>>();
    try {
      _check(_b, _b.sessionPreviewMusicXml(_s, page, q, out));
      return jsonDecode(_b.takeString(out.value) ?? '{}')
          as Map<String, dynamic>;
    } finally {
      calloc.free(q);
      calloc.free(out);
    }
  }

  /// Writes preview_score.musicxml, preview_source_map.json and
  /// preview_export_report.json into [directory].
  /// [options] adds request keys (title, composer, staff_group,
  /// merge_parts, instrument_name: see ns_session_export_preview).
  void exportPreview(int page, String directory, {String policy = 'draft', Map<String, dynamic> options = const {}}) {
    final q = jsonEncode({...options, 'policy': policy}).toNativeUtf8();
    final d = directory.toNativeUtf8();
    try {
      _check(_b, _b.sessionExportPreview(_s, page, q, d));
    } finally {
      calloc.free(q);
      calloc.free(d);
    }
  }

  /// Step 16.5.2: renders the preview of [page] (-1: every page with
  /// durations) to SVG natively (Verovio). [request] holds the policy, title
  /// and render options (see RenderConfig.toRequest). Returns
  /// navasync.preview_render/1; the SVG pages are fetched with [renderedSvg].
  /// Synchronous: call from a worker isolate for large documents.
  Map<String, dynamic> renderPreview(int page, Map<String, dynamic> request) {
    final q = jsonEncode(request).toNativeUtf8();
    final out = calloc<Pointer<Utf8>>();
    try {
      _check(_b, _b.sessionRenderPreview(_s, page, q, out));
      return jsonDecode(_b.takeString(out.value) ?? '{}')
          as Map<String, dynamic>;
    } finally {
      calloc.free(q);
      calloc.free(out);
    }
  }

  /// [renderPreview] plus every SVG page, on a worker isolate (does not
  /// block the interface). Returns navasync.preview_render/1 and the pages.
  Future<(Map<String, dynamic>, List<String>)> renderPreviewAsync(int page, Map<String, dynamic> request) async {
    final a = _address;
    final q = jsonEncode(request);
    final (json, pages) = await _worker(() => _renderWorker(a, page, q));
    return (jsonDecode(json) as Map<String, dynamic>, pages);
  }

  /// Step 21.5: renders the current edited score for export (paper size,
  /// clean colours) on a worker isolate. The session's own render (the
  /// digital score on screen) is not replaced. Returns the render JSON
  /// (navasync.export_render/1, without "svg") and the SVG pages.
  Future<(Map<String, dynamic>, List<String>)> renderExportAsync(
    int page,
    Map<String, dynamic> request,
  ) async {
    final a = _address;
    final q = jsonEncode(request);
    final text = await _worker(() => _renderExportWorker(a, page, q));
    final json = jsonDecode(text) as Map<String, dynamic>;
    final svgs = [
      for (final s in (json.remove('svg') as List? ?? const []))
        s as String,
    ];
    return (json, svgs);
  }

  /// Step 21.5: writes [svgs] as a vector PDF to [path] (worker isolate);
  /// returns the navasync.pdf_export/1 report. Needs no session.
  static Future<Map<String, dynamic>> writePdf(
    Map<String, dynamic> request,
    List<String> svgs,
    String path,
  ) async {
    final q = jsonEncode(request);
    final text = await Isolate.run(() => _pdfWriteWorker(q, svgs, path));
    return jsonDecode(text) as Map<String, dynamic>;
  }

  /// Step 21.5: page count of a PDF file (for previews).
  static Future<int> pdfPageCount(String path) =>
      Isolate.run(() => _pdfPageCountWorker(path));

  /// Step 21.5: one page (0-based) of a PDF file as RGBA, the larger side
  /// [maxDimension] pixels.
  static Future<RgbaImage> pdfPageImage(
    String path,
    int page, {
    int maxDimension = 1200,
  }) async {
    final (w, h, data) = await Isolate.run(
      () => _pdfPageImageWorker(path, page, maxDimension),
    );
    return RgbaImage(w, h, data.materialize().asUint8List());
  }

  /// [previewMusicXml] on a worker isolate.
  Future<Map<String, dynamic>> previewMusicXmlAsync(int page, Map<String, dynamic> request) async {
    final a = _address;
    final q = jsonEncode(request);
    return jsonDecode(await _worker(() => _previewWorker(a, page, q))) as Map<String, dynamic>;
  }

  /// [exportRenderedPreview] on a worker isolate: MusicXML, SVG pages and the
  /// render artifacts written into [directory].
  Future<void> exportRenderedPreviewAsync(int page, String directory, Map<String, dynamic> request) {
    final a = _address;
    final q = jsonEncode(request);
    return _worker(() => _exportRenderedWorker(a, page, q, directory));
  }

  /// Pages of the last render, -1 when nothing was rendered.
  int renderedPageCount() => _b.sessionRenderedPageCount(_s);

  /// SVG of rendered page [pageNumber] (1-based) of the last render.
  String renderedSvg(int pageNumber) {
    final out = calloc<Pointer<Utf8>>();
    try {
      _check(_b, _b.sessionRenderedSvg(_s, pageNumber, out));
      return _b.takeString(out.value) ?? '';
    } finally {
      calloc.free(out);
    }
  }

  /// Manifest (0), map (1) or report (2) of the last render.
  Map<String, dynamic> renderedJson(int kind) {
    final out = calloc<Pointer<Utf8>>();
    try {
      _check(_b, _b.sessionRenderedJson(_s, kind, out));
      return jsonDecode(_b.takeString(out.value) ?? '{}')
          as Map<String, dynamic>;
    } finally {
      calloc.free(out);
    }
  }

  /// Renders and writes the MusicXML, SVG pages and render artifacts into [directory].
  void exportRenderedPreview(
    int page,
    String directory,
    Map<String, dynamic> request,
  ) {
    final q = jsonEncode(request).toNativeUtf8();
    final d = directory.toNativeUtf8();
    try {
      _check(_b, _b.sessionExportRenderedPreview(_s, page, q, d));
    } finally {
      calloc.free(q);
      calloc.free(d);
    }
  }

  /// Step 16 recalculation: {notes: {status: n}, rests: {...}, manual,
  /// measures: {status: n}}.
  Map<String, dynamic> recalculateDurations(int page) {
    final out = calloc<Pointer<Utf8>>();
    try {
      _check(_b, _b.sessionRecalculateDurations(_s, page, out));
      return jsonDecode(_b.takeString(out.value) ?? '{}')
          as Map<String, dynamic>;
    } finally {
      calloc.free(out);
    }
  }

  /// A JSON document, or null when the engine has none (e.g. stage not run).
  // --- manual correction -------------------------------------------------------

  /// Applies an edit request (navasync.edit/1) as one undoable transaction and
  /// returns the navasync.edit_result/1 document. Throws [EngineException]
  /// (nothing changed) when the request is refused.
  Map<String, dynamic> edit(int page, Map<String, dynamic> request) {
    final q = jsonEncode(request).toNativeUtf8();
    final out = calloc<Pointer<Utf8>>();
    try {
      _check(_b, _b.sessionEdit(_s, page, q, out));
      return jsonDecode(_b.takeString(out.value) ?? '{}')
          as Map<String, dynamic>;
    } finally {
      calloc.free(q);
      calloc.free(out);
    }
  }

  String _history(int page, bool redo) {
    final out = calloc<Pointer<Utf8>>();
    try {
      _check(
        _b,
        redo ? _b.sessionRedo(_s, page, out) : _b.sessionUndo(_s, page, out),
      );
      return _b.takeString(out.value) ?? '';
    } finally {
      calloc.free(out);
    }
  }

  /// Undoes the page's last correction; returns its label.
  String undo(int page) => _history(page, false);

  /// Redoes the page's last undone correction; returns its label.
  String redo(int page) => _history(page, true);

  /// Replaces the page's corrections with a navasync.correction_set/1
  /// document; they are applied to the page's recognition result now, or
  /// when recognition next completes.
  void importCorrections(int page, Map<String, dynamic> set) {
    final q = jsonEncode(set).toNativeUtf8();
    try {
      _check(_b, _b.sessionImportCorrections(_s, page, q));
    } finally {
      calloc.free(q);
    }
  }

  /// Drops the page's corrections (the automatic result is shown again).
  void discardCorrections(int page) =>
      _check(_b, _b.sessionDiscardCorrections(_s, page));

  /// Proposals from the page images (runs local recognition on a worker
  /// isolate); changes nothing.
  Future<Map<String, dynamic>> assist(
    int page,
    Map<String, dynamic> request,
  ) async {
    final a = _address, q = jsonEncode(request);
    final text = await _worker(() => _assistWorker(a, page, q));
    return jsonDecode(text) as Map<String, dynamic>;
  }

  Map<String, dynamic>? tryJson(int page, int kind) {
    try {
      return json(page, kind);
    } on EngineException {
      return null;
    }
  }

  Future<RgbaImage> image(
    int page,
    ScoreView view, {
    int maxDimension = 0,
  }) async {
    final a = _address, v = view.code;
    final (w, h, data) = await _worker(
      () => _imageWorker(a, page, v, maxDimension, false),
    );
    return RgbaImage(w, h, data.materialize().asUint8List());
  }

  Future<RgbaImage> thumbnail(int page, {int maxDimension = 160}) async {
    final a = _address;
    final (w, h, data) = await _worker(
      () => _imageWorker(a, page, 0, maxDimension, true),
    );
    return RgbaImage(w, h, data.materialize().asUint8List());
  }

  Future<void> exportArtifacts(
    int page,
    String directory, {
    bool debug = false,
    bool overlays = false,
  }) {
    final a = _address;
    return _worker(() => _exportWorker(a, page, directory, debug, overlays));
  }

  Future<void> exportDocument(
    String directory, {
    bool debug = false,
    bool overlays = false,
  }) {
    final a = _address;
    return _worker(() => _exportDocumentWorker(a, directory, debug, overlays));
  }

  List<EngineLogEntry> drainLogs() {
    final text = _b.takeString(_b.logDrain()) ?? '[]';
    final now = DateTime.now();
    final list = jsonDecode(text) as List<dynamic>;
    return [
      for (final e in list.cast<Map<String, dynamic>>())
        EngineLogEntry(
          e['level'] as String? ?? 'info',
          e['component'] as String? ?? '',
          e['message'] as String? ?? '',
          now,
        ),
    ];
  }

  /// Cancels any run, waits for worker isolates and frees the session.
  Future<void> dispose() async {
    if (_disposed) return;
    _b.sessionCancel(_session(_address));
    while (_activeWorkers > 0) {
      await Future<void>.delayed(const Duration(milliseconds: 10));
    }
    _disposed = true;
    _b.sessionDestroy(_session(_address));
    _address = 0;
  }
}
