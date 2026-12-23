// Application state: the open document, the engine session, per-page
// recognition results, view settings, selection, runs, logs and the project.
// Every recognition result shown by the GUI comes from the native engine,
// either live or as saved by the engine into a project file.

import 'dart:async';
import 'dart:collection';
import 'dart:convert';
import 'dart:io';
import 'dart:math' as math;
import 'dart:ui' as ui;

import 'package:flutter/material.dart';
import 'package:flutter/foundation.dart' show listEquals, mapEquals;
import 'package:path/path.dart' as p;

import '../models/annotations.dart';
import '../models/music_edit.dart';
import '../models/page_navigation.dart';
import '../models/parameters.dart';
import '../models/pipeline.dart';
import '../models/preview.dart';
import '../models/recognition.dart';
import '../models/score_pages.dart';
import '../models/signatures.dart';
import '../models/staff_lines.dart';
import '../geometry/geometry_guard.dart';
import '../metronome/metronome_controller.dart';
import '../metronome/score_follow_adapter.dart';
import '../pitch/microphone_access.dart';
import '../practice/native_practice.dart';
import '../practice/performance_controller.dart';
import '../practice/practice_models.dart';
import '../practice/practice_timeline.dart';
import 'annotations.dart';
import 'auto_recognition.dart';
import '../native/engine.dart';
import '../project/project_file.dart';
import 'correction.dart';
import 'recognition_toolbar_model.dart';
import 'log.dart';
import 'preview_controller.dart';
import 'recent_documents.dart';
import 'score_editor.dart';

export '../models/music_edit.dart';
export 'auto_recognition.dart';
export 'recognition_toolbar_model.dart';
export '../models/page_navigation.dart';
export '../models/staff_lines.dart';
export 'preview_controller.dart';
export 'score_editor.dart';

part 'correction_ops.dart';
part 'signature_ops.dart';
part 'signature_view.dart';
part 'preview_ops.dart';
part 'music_edit_ops.dart';
part 'recognition_ops.dart';
part 'auto_recognition_ops.dart';
part 'score_pages_ops.dart';

const String kAppVersion = '0.1.0';

/// GUI overlay layers drawn on top of the page images.
enum OverlayLayer {
  staffLines('Staff lines'),
  noteheads('Noteheads'),
  stems('Stems'),
  beams('Beams'),
  flags('Flags'),
  clefs('Clefs'),
  rests('Rests'),
  accidentals('Accidentals'),
  barlines('Barlines'),
  repeatDots('Repeat dots'),
  measures('Measures'),
  measureNumbers('Measure numbers'),
  uncertainBoundaries('Inferred or uncertain boundaries'),
  ledgerLines('Ledger lines'),
  ledgerGeometry('Extended staff geometry'),
  staffAmbiguity('Ambiguous staff assignment'),
  pitch('Pitch status (ambiguous / unresolved / manual)'),
  pitchLabels('Pitch names'),
  duration('Duration status (ambiguous / unresolved / manual)'),
  durationLabels('Duration labels'),
  augmentationDots('Augmentation dots'),
  keySignatures('Key signatures'),
  timeSignatures('Time signatures'),
  musicalContext('Musical context'),
  signatureWarnings('Signature warnings'),
  relationships('Relationships'),
  labels('Symbol identifiers'),
  confidence('Confidence scores');

  const OverlayLayer(this.label);
  final String label;

  static OverlayLayer? forKind(SymbolKind k) => switch (k) {
    SymbolKind.notehead => OverlayLayer.noteheads,
    SymbolKind.stem => OverlayLayer.stems,
    SymbolKind.beam => OverlayLayer.beams,
    SymbolKind.flag => OverlayLayer.flags,
    SymbolKind.clef => OverlayLayer.clefs,
    SymbolKind.rest => OverlayLayer.rests,
    SymbolKind.accidental => OverlayLayer.accidentals,
    SymbolKind.barline => OverlayLayer.barlines,
    SymbolKind.repeatDot => OverlayLayer.repeatDots,
    SymbolKind.ledgerLine => OverlayLayer.ledgerLines,
    SymbolKind.augmentationDot => OverlayLayer.augmentationDots,
    SymbolKind.other => null,
  };
}

enum ViewerTool { pan, select }

/// State of an image requested from the engine.
class ImageSlot {
  ImageSlot.loading() : image = null, error = null, loading = true;
  ImageSlot.ready(this.image) : error = null, loading = false;
  ImageSlot.failed(this.error) : image = null, loading = false;
  final ui.Image? image;
  final String? error;
  final bool loading;
}

class RunPlan {
  RunPlan(this.pages, this.stage, this.mode, this.description);
  final List<int> pages;
  final Stage stage;
  final RunMode mode;
  final String description;
}

typedef EngineFactory = NativeEngine Function();

Future<ui.Image> decodeRgba(RgbaImage img) {
  final c = Completer<ui.Image>();
  ui.decodeImageFromPixels(
    img.pixels,
    img.width,
    img.height,
    ui.PixelFormat.rgba8888,
    c.complete,
  );
  return c.future;
}

class AppState extends ChangeNotifier {
  AppState({EngineFactory? engineFactory, RecognitionSettings? recognitionSettings})
    : _engineFactory = engineFactory ?? NativeEngine.create,
      recognitionSettings = recognitionSettings ?? RecognitionSettings() {
    // Feature 20: stored recognition settings (defaults until read).
    unawaited(this.recognitionSettings.load());
    this.recognitionSettings.addListener(notifyListeners);
    metronome.followBlockedReason = () => recognitionIncompleteReason;
    metronome.timelineBuilder = (strict) =>
        buildFollowTimeline(this, strict: strict);
    metronome.scoreToken = () => preview.result;
    metronome.revealScore = () {
      if (preview.result != null && preview.mode != ScoreMode.digital) {
        preview.setMode(ScoreMode.digital);
      }
    };
    metronome.scoreStillCurrent = () =>
        preview.result != null &&
        preview.result!.sourceRevision == recognitionRevision;
    preview.addListener(notifyListeners);
    scoreEditor.addListener(notifyListeners);
    annotations.addListener(_annotationChanged);
    _initEngine();
  }

  /// Step 16.6: interaction state of the digital score editor.
  final ScoreEditController scoreEditor = ScoreEditController();
  final AnnotationController annotations = AnnotationController();
  final MetronomeController metronome = MetronomeController();

  /// Step 24: Performance Evaluation. Created on first use; the native
  /// session and the microphone are opened only when a session starts.
  PerformanceController get performance => _performance ??= PerformanceController(
    backend: NativePracticeBackend.new,
    clock: MetronomePracticeClock(metronome),
    timelineFor: _practiceTimeline,
    requestMicrophone: _requestMicrophone,
    scoreStillCurrent: () => metronome.scoreStillCurrent?.call() ?? true,
    blockedReason: () => recognitionIncompleteReason,
    incompleteNotice: () => incompleteScoreNotice,
    onLockChanged: (locked) {
      evaluationLocked = locked;
      if (locked && mode == InteractionMode.correction) setMode(InteractionMode.inspection);
      addLog(LogLevel.info, 'practice', locked ? 'Performance evaluation started: editing is paused' : 'Performance evaluation ended');
      notifyListeners();
    },
  );
  PerformanceController? _performance;

  /// True while a Performance Evaluation session is active: score editing
  /// and recognition corrections are refused (the expected notes must not
  /// change under the evaluation).
  bool evaluationLocked = false;

  PracticeTimeline _practiceTimeline(PracticeSettings s, {required int bpm, required bool compoundPulse}) {
    // The same timeline the metronome follows (its validation mode), so the
    // expected positions are exactly those of the follow plan.
    final follow = metronome.buildTimeline() ?? buildFollowTimeline(this, strict: metronome.strictTiming);
    final scope = switch (s.scope) {
      PracticeScopeKind.entireScore => PracticeScope(staff: s.staff, voice: s.voice),
      PracticeScopeKind.currentPage => PracticeScope(renderedPage: preview.page, staff: s.staff, voice: s.voice),
      PracticeScopeKind.measures => PracticeScope(
        fromMeasure: s.fromMeasure,
        toMeasure: s.toMeasure,
        staff: s.staff,
        voice: s.voice,
      ),
    };
    return buildPracticeTimeline(
      follow,
      bpm: bpm,
      scope: scope,
      transposition: s.transposition,
      strict: s.strict,
      compoundPulse: compoundPulse,
    );
  }

  static Future<bool> _requestMicrophone() async {
    const mic = MicrophoneAccess();
    if (!mic.asksPermission) return true;
    var p = await mic.status();
    if (p == MicrophonePermission.notDetermined || p == MicrophonePermission.denied) p = await mic.request();
    return p == MicrophonePermission.granted;
  }

  /// Recently opened scores and projects (home screen; stored locally).
  final RecentDocuments recents = RecentDocuments.platform();
  int _lastAnnotationRevision = 0;
  void _annotationChanged() {
    if (_lastAnnotationRevision != annotations.contentRevision) {
      _lastAnnotationRevision = annotations.contentRevision;
      dirty = true;
    }
    notifyListeners();
  }

  List<EditableEvent>? _musicEvents;
  String? _musicEventsKey;

  /// Step 16.9: staff lines per scanned page, by recognition revision.
  final Map<int, List<StaffLineSystem>> _staffLines = {};
  String? _staffLinesRevision;

  /// Step 16.5: the digital score preview (derived from the recognition).
  final PreviewController preview = PreviewController();
  Timer? _previewDebounce;
  int _documentSerial = 0;

  final EngineFactory _engineFactory;
  NativeEngine? _engine;
  String? engineLoadError;
  bool _disposed = false;

  NativeEngine? get engine => _engine;
  bool get engineAvailable => _engine != null;

  // --- document -------------------------------------------------------------
  String? documentPath;
  Map<String, dynamic>? documentInfo;
  int pageCount = 0;
  int currentPage = 0;
  bool opening = false;
  String? lastError; // shown in the workspace when opening fails

  bool get hasDocument => (documentPath != null || createdScore != null) && pageCount > 0;

  // --- blank score creation and pages (see score_pages_ops.dart) -------------
  /// The score created in the application with New Score (null for an
  /// imported document): its title, composer and first page settings.
  NewScoreSettings? createdScore;

  /// The engine's page list (order, page ids, blank pages, page history).
  ScorePages scorePages = ScorePages.empty;

  /// Annotations and layout directives of removed pages, by page id (they
  /// come back when the removal is undone).
  final Map<int, List<ScoreAnnotation>> _detachedAnnotations = {};
  final Map<int, DetachedLayout> _detachedLayout = {};
  int _pageSerial = 0;

  /// Rendered page to show after the next regeneration (page operations).
  int? _pendingDigitalPage;

  // --- results --------------------------------------------------------------
  final Map<int, PageRecognition> _pages = {};
  final Map<int, int> _pageRevision = {};
  // Bumped by corrections: only the engine-rendered recognition views of the
  // page are re-read, not its page images.
  final Map<int, int> _overlayRevision = {};
  final Map<int, CorrectionInfo> _correctionInfo = {};

  /// Symbol being added in correction mode (shown on the page until it is
  /// confirmed or cancelled).
  SymbolDraft? draft;
  bool correctionBusy = false;

  /// Add Stem: snap the drawn line to the nearest vertical ink.
  bool snapToInk = true;

  /// Bumped to bring the inspector tab to the front.
  int inspectorRequests = 0;

  /// Link/Unlink tools: the first symbol clicked.
  String? linkSource;

  /// Relationship suggestions of a symbol (inspector).
  LinkSuggestionsInfo? linkSuggestions;
  (String, String)? _pendingLink;

  /// Re-recognize region: the stages to run, and the candidates found.
  Set<String> regionStages = {...regionStageNames.keys};
  RegionCandidates? regionResult;

  /// Lets helpers outside this class (correction operations) notify.
  void changed() => notifyListeners();
  final Map<int, ui.Image> thumbnails = {};
  final Set<int> _thumbnailRequested = {};
  final LinkedHashMap<String, ImageSlot> _images = LinkedHashMap();
  static const int _imageCacheSize = 12;

  PageRecognition? page(int index) => _pages[index];
  PageRecognition? get current => _pages[currentPage];

  // --- view -----------------------------------------------------------------
  ScoreView primaryView = ScoreView.original;
  ScoreView secondaryView = ScoreView.deskewed;
  bool sideBySide = false;
  final Map<OverlayLayer, bool> overlays = {
    for (final l in OverlayLayer.values)
      l: l != OverlayLayer.confidence && l != OverlayLayer.musicalContext,
  };
  double overlayOpacity = 0.85;
  ViewerTool tool = ViewerTool.pan;
  final TransformationController transform = TransformationController();
  bool _invalidViewerGeometryReported = false;
  Size viewportSize = Size.zero;
  ThemeMode themeMode = ThemeMode.system;
  // The bottom (technical) panel is hidden by default: the score comes first.
  // It is shown automatically while recognition runs (see
  // ResponsivePolicy.showBottomPanel).
  bool leftVisible = true, rightVisible = true, bottomVisible = false;

  /// Full-screen reading: every panel and toolbar except a minimal bar is
  /// hidden, on every form factor. Not persisted.
  bool focusMode = false;
  double leftWidth = 260, rightWidth = 320, bottomHeight = 190;

  /// Selected tab of the left (Pages, Pipeline) and right (Inspector,
  /// Properties, Overlays) panels, kept while a panel is hidden so that it
  /// reopens where it was. Not a notification source.
  int leftPanelTab = 0, rightPanelTab = 0;
  Stage selectedStage = Stage.last;

  // --- selection & filters -----------------------------------------------------
  final Set<String> selection = {};

  /// Measure selected on the page (stage 12); exclusive with [selection].
  String? selectedMeasure;

  /// Key/time signature occurrence (or deleted signature) selected on the
  /// page (step 13); exclusive with [selection] and [selectedMeasure].
  String? selectedSignature;
  String? hovered;
  final Set<SymbolKind> visibleKinds = {...SymbolKind.values};

  // Manual correction (see correction.dart). Inspection is read-only.
  InteractionMode mode = InteractionMode.inspection;
  CorrectionTool correctionTool = CorrectionTool.select;
  OverlayColorMode colorMode = OverlayColorMode.symbolType;
  final Map<CorrectionStatus, bool> statusLayers = {
    for (final c in CorrectionStatus.values) c: true,
  };
  bool get correcting => mode == InteractionMode.correction;

  /// Feedback of the last correction operation (shown in the toolbar).
  String? correctionMessage;

  /// Correction history of the current page.
  CorrectionInfo get corrections =>
      _correctionInfo[currentPage] ?? CorrectionInfo.empty;

  /// True when panning the page with the primary button is active.
  bool get panActive => correcting
      ? correctionTool == CorrectionTool.pan
      : tool == ViewerTool.pan;
  double minConfidence = 0.0;
  double lowConfidenceThreshold = 0.6;

  // --- runs -------------------------------------------------------------------
  RunPlan? activeRun;
  bool cancelRequested = false;
  int runStagesPlanned = 0;
  int runStagesDone = 0;
  int? runPage;
  Stage? runStage;
  DateTime? runStarted;
  Timer? _poll;
  String? lastRunSummary;

  /// How the last finished run ended, and how many of its pages failed
  /// (feedback of the recognition toolbar).
  RunOutcome? lastRunOutcome;
  int lastRunFailures = 0;

  bool get running => activeRun != null;

  /// Engine error of each page of the last runs (cleared when the page is
  /// run again): the reason shown when automatic recognition fails.
  final Map<int, String> lastRunErrors = {};

  // --- automatic recognition (feature 20; see auto_recognition_ops.dart) ----
  final RecognitionSettings recognitionSettings;
  AutoRecognitionStatus autoRecognition = AutoRecognitionStatus.none;
  int _autoJobSerial = 0;
  Future<bool>? _autoJob;
  bool _autoCancel = false;
  bool _appBackgrounded = false;
  Completer<void>? _autoWake;
  ScoreMode? _autoModeAtStart;
  bool _autoRevealed = false;

  // --- parameters -------------------------------------------------------------
  List<ParameterInfo> parameters = [];

  // --- project ----------------------------------------------------------------
  String? projectPath;
  bool dirty = false;

  // --- log ----------------------------------------------------------------------
  final List<LogEntry> log = [];
  static const int _maxLog = 5000;

  void _initEngine() {
    try {
      _engine = _engineFactory();
      addLog(
        LogLevel.info,
        'app',
        'MaestroVision engine ${_engine!.engineVersion} loaded from ${_engine!.libraryPath} '
            '(PDF ${_engine!.pdfSupported ? 'supported' : 'not supported'})',
      );
      _loadParameters();
    } catch (e) {
      engineLoadError = '$e';
      addLog(LogLevel.error, 'app', 'Engine not available: $e');
    }
  }

  @override
  void notifyListeners() {
    if (_disposed) return;
    super.notifyListeners();
    _previewCheck();
  }

  void addLog(LogLevel level, String source, String message) {
    log.add(LogEntry(level, source, message));
    if (log.length > _maxLog) log.removeRange(0, log.length - _maxLog);
  }

  void _drainEngineLog() {
    final e = _engine;
    if (e == null || e.disposed) return;
    for (final entry in e.drainLogs()) {
      log.add(
        LogEntry(
          parseLogLevel(entry.level),
          entry.component,
          entry.message,
          entry.time,
        ),
      );
    }
    if (log.length > _maxLog) log.removeRange(0, log.length - _maxLog);
  }

  void clearLog() {
    log.clear();
    notifyListeners();
  }

  // ===========================================================================
  // Document
  // ===========================================================================

  /// Opens a document through the engine. Results of a previous document are
  /// discarded (callers confirm unsaved changes first).
  Future<bool> openDocument(
    String path, {
    bool keepProject = false,
    bool autoImport = true,
  }) async {
    final e = _engine;
    if (e == null) return false;
    // Feature 20: a recognition job (or run) of the previous document is
    // cancelled, and its results can no longer reach the new document.
    if (running || autoRecognition.active) await stopRecognition();
    if (running) {
      lastError = 'Stop the running recognition first.';
      notifyListeners();
      return false;
    }
    opening = true;
    lastError = null;
    notifyListeners();
    try {
      await e.open(path);
      _resetDocumentState();
      documentPath = path;
      documentInfo = e.json(0, JsonKind.document);
      pageCount = e.pageCount;
      currentPage = 0;
      _refreshPageList();
      _applyScoreRenderConfig();
      for (var i = 0; i < pageCount; i++) {
        _pages[i] = _readPage(i);
      }
      if (!keepProject) {
        projectPath = null;
        dirty = false;
      }
      addLog(
        LogLevel.info,
        'app',
        'Opened ${p.basename(path)} ($pageCount page${pageCount == 1 ? '' : 's'})',
      );
      _drainEngineLog();
      opening = false;
      notifyListeners();
      if (autoImport) unawaited(ensurePageImported(0));
      return true;
    } on EngineException catch (ex) {
      lastError =
          'Cannot open ${p.basename(path)}: ${ex.message} (${ex.codeName})';
      addLog(LogLevel.error, 'app', lastError!);
      _drainEngineLog();
      opening = false;
      notifyListeners();
      return false;
    }
  }

  void _resetDocumentState() {
    _documentSerial++;
    _autoJobSerial++;
    _autoCancel = false;
    autoRecognition = AutoRecognitionStatus.none;
    lastRunErrors.clear();
    _previewDebounce?.cancel();
    preview.reset('$_documentSerial');
    scoreEditor.history.clear();
    scoreEditor.setLayoutMeasure(null);
    scoreEditor.cancelPaste();
    annotations.load(null);
    _lastAnnotationRevision = annotations.contentRevision;
    scoreEditor.cancelDrag();
    _pages.clear();
    _pageRevision.clear();
    thumbnails.clear();
    _thumbnailRequested.clear();
    _images.clear();
    selection.clear();
    hovered = null;
    documentInfo = null;
    documentPath = null;
    createdScore = null;
    scorePages = ScorePages.empty;
    _detachedAnnotations.clear();
    _detachedLayout.clear();
    _pendingDigitalPage = null;
    pageCount = 0;
    currentPage = 0;
    lastRunSummary = null;
    lastRunOutcome = null;
    lastRunFailures = 0;
  }

  Future<void> closeDocument() async {
    final e = _engine;
    if (autoRecognition.active) cancelAutomaticRecognition();
    if (running) cancelRun();
    while (running) {
      await Future<void>.delayed(const Duration(milliseconds: 20));
    }
    if (e != null && hasDocument) await e.close();
    final name = hasDocument ? scoreDisplayName : null;
    _resetDocumentState();
    projectPath = null;
    dirty = false;
    lastError = null;
    if (name != null) addLog(LogLevel.info, 'app', 'Closed $name');
    notifyListeners();
  }

  void goToPage(int index) {
    if (!hasDocument) return;
    final i = index.clamp(0, pageCount - 1);
    if (i == currentPage) return;
    currentPage = i;
    selection.clear();
    selectedSignature = null;
    hovered = null;
    notifyListeners();
    unawaited(ensurePageImported(i));
  }

  /// Imports the page (the engine's import stage) so that it can be shown.
  Future<void> ensurePageImported(int index) async {
    final e = _engine;
    if (e == null || !hasDocument || running) return;
    if (e.stageState(index, Stage.import) == StageState.completed) return;
    await runStages(
      RunPlan([index], Stage.import, RunMode.upTo, 'Import page ${index + 1}'),
      markDirty: false,
    );
  }

  void requestThumbnail(int index) {
    final e = _engine;
    if (e == null || _thumbnailRequested.contains(index)) return;
    _thumbnailRequested.add(index);
    final path = documentPath;
    e
        .thumbnail(index, maxDimension: 200)
        .then(decodeRgba)
        .then((img) {
          if (documentPath != path) return;
          thumbnails[index] = img;
          notifyListeners();
        })
        .catchError((Object err) {
          addLog(
            LogLevel.warning,
            'app',
            'Thumbnail of page ${index + 1}: $err',
          );
        });
  }

  // ===========================================================================
  // Engine results
  // ===========================================================================

  PageRecognition _readPage(int index) {
    final e = _engine!;
    final status = e.json(index, JsonKind.status);
    return pageFromEngineJson(
      index: index,
      status: status,
      page: e.tryJson(index, JsonKind.page),
      symbols: e.tryJson(index, JsonKind.symbols),
      relationships: e.tryJson(index, JsonKind.relationships),
      report: e.tryJson(index, JsonKind.report),
      measures: e.stageState(index, Stage.barlines) == StageState.completed
          ? e.tryJson(index, JsonKind.measures)
          : null,
      signatures: e.stageState(index, Stage.barlines) == StageState.completed
          ? _readSignatures(index)
          : null,
      ledger: _readLedger(index),
      pitch: _readPitch(index),
    );
  }

  /// Step 15 results of a page (null until stage 14 has run). Derived by the
  /// engine from the corrected graph and the document context on every
  /// read, so they follow every correction (also on earlier pages).
  Map<String, dynamic>? _readPitch(int index) {
    final e = _engine!;
    if (e.stageState(index, Stage.pitch) != StageState.completed) return null;
    final kinds = {
      'interpreted_notes': JsonKind.interpretedNotes,
      'pitch_candidates': JsonKind.pitchCandidates,
      'pitch_report': JsonKind.pitchReport,
    };
    // Step 16: with the duration stage the notes carry their durations and
    // the bundle adds rests, candidates, reports and dots (same persistence).
    if (e.stageState(index, Stage.duration) == StageState.completed) {
      kinds.addAll({
        'interpreted_rests': JsonKind.interpretedRests,
        'duration_candidates': JsonKind.durationCandidates,
        'duration_report': JsonKind.durationReport,
        'measure_rhythm': JsonKind.measureRhythm,
        'augmentation_dots': JsonKind.augmentationDots,
      });
    }
    final out = <String, dynamic>{};
    for (final k in kinds.entries) {
      final j = e.tryJson(index, k.value);
      if (j != null) out[k.key] = j;
    }
    return out.isEmpty ? null : out;
  }

  /// Step 14 results of a page (null until stage 13 has run). Derived by the
  /// engine from the corrected graph, so they follow every correction.
  Map<String, dynamic>? _readLedger(int index) {
    final e = _engine!;
    if (e.stageState(index, Stage.ledgerLines) != StageState.completed) {
      return null;
    }
    final kinds = {
      'extended_staff_geometry': JsonKind.extendedStaffGeometry,
      'staff_assignment': JsonKind.staffAssignment,
      'ledger_lines': JsonKind.ledgerLines,
    };
    final out = <String, dynamic>{};
    for (final k in kinds.entries) {
      final j = e.tryJson(index, k.value);
      if (j != null) out[k.key] = j;
    }
    return out.isEmpty ? null : out;
  }

  /// Step 13 results of a page (computed by the engine with stage 12).
  Map<String, dynamic>? _readSignatures(int index) {
    final e = _engine!;
    final kinds = {
      'key_signatures': JsonKind.keySignatures,
      'time_signatures': JsonKind.timeSignatures,
      'musical_context': JsonKind.musicalContext,
      'signature_report': JsonKind.signatureReport,
    };
    final out = <String, dynamic>{};
    for (final k in kinds.entries) {
      final j = e.tryJson(index, k.value);
      if (j != null) out[k.key] = j;
    }
    return out.isEmpty ? null : out;
  }

  /// Re-reads a page from the engine. Restored project data is kept until a
  /// stage after import has produced live results for the page.
  void refreshPage(int index) {
    final e = _engine;
    if (e == null || !hasDocument) return;
    final live = _readPage(index);
    final old = _pages[index];
    final liveProcessed = live.stages.values.any(
      (s) => s.stage != Stage.import && s.state != StageState.notStarted,
    );
    if (old != null && old.restored && !liveProcessed) {
      final stages = Map<Stage, StageStatus>.of(old.stages);
      stages[Stage.import] = live.stages[Stage.import]!;
      _pages[index] = PageRecognition(
        pageIndex: index,
        stages: stages,
        originalSize: live.originalSize ?? old.originalSize,
        processedSize: old.processedSize,
        geometry: old.geometry,
        symbols: old.symbols,
        relationships: old.relationships,
        report: old.report,
        symbolsJson: old.symbolsJson,
        relationshipsJson: old.relationshipsJson,
        measuresJson: old.measuresJson,
        signaturesJson: old.signaturesJson,
        ledgerJson: old.ledgerJson,
        pitchJson: old.pitchJson,
        restored: true,
      );
    } else {
      if (old != null && old.restored) {
        addLog(
          LogLevel.info,
          'app',
          'Page ${index + 1}: restored results replaced by new engine results',
        );
      }
      _pages[index] = live;
    }
    _pageRevision[index] = (_pageRevision[index] ?? 0) + 1;
    _images.removeWhere((k, _) => k.startsWith('$index:'));
    _loadCorrectionInfo(index);
    selection.removeWhere((id) => _pages[index]?.symbol(id) == null);
    if (index == currentPage &&
        selectedMeasure != null &&
        _pages[index]?.measures?.byId(selectedMeasure!) == null) {
      selectedMeasure = null;
    }
    if (hovered != null && _pages[index]?.symbol(hovered!) == null) {
      hovered = null;
    }
    if (index == currentPage) _dropStaleSignatureSelection();
    // Measure numbers continue across pages: later pages are renumbered.
    for (var j = index + 1; j < pageCount; j++) {
      _reloadMeasures(j);
    }
  }

  /// Re-reads only the measures of page [index] (logical numbering depends
  /// on the measure counts of earlier pages).
  void _reloadMeasures(int index) {
    final e = _engine;
    final pr = _pages[index];
    if (e == null || pr == null || pr.restored || pr.measuresJson == null) {
      return;
    }
    if (e.stageState(index, Stage.barlines) != StageState.completed) return;
    final m = e.tryJson(index, JsonKind.measures);
    if (m == null) return;
    _pages[index] = PageRecognition(
      pageIndex: pr.pageIndex,
      stages: pr.stages,
      originalSize: pr.originalSize,
      processedSize: pr.processedSize,
      geometry: pr.geometry,
      symbols: pr.symbols,
      relationships: pr.relationships,
      report: pr.report,
      symbolsJson: pr.symbolsJson,
      relationshipsJson: pr.relationshipsJson,
      measuresJson: m,
      // Context continues across pages: re-read it with the measures.
      signaturesJson: _readSignatures(index) ?? pr.signaturesJson,
      ledgerJson: pr.ledgerJson,
      pitchJson: _readPitch(index) ?? pr.pitchJson,
    );
  }

  void refreshAllPages() {
    for (var i = 0; i < pageCount; i++) {
      refreshPage(i);
    }
  }

  /// Image of a page view, loaded on demand from the engine.
  ImageSlot? imageSlot(int pageIndex, ScoreView view) {
    final e = _engine;
    if (e == null || !hasDocument) return null;
    final state = e.stageState(pageIndex, view.requires);
    if (state != StageState.completed) return null;
    if (view == ScoreView.allSymbols &&
        (page(pageIndex)?.symbols.isEmpty ?? true) &&
        e.stageState(pageIndex, Stage.noteheads) != StageState.completed) {
      return null;
    }
    final overlayRev = view.requires.index >= Stage.noteheads.index
        ? '.${_overlayRevision[pageIndex] ?? 0}'
        : '';
    final key =
        '$pageIndex:${view.code}:${_pageRevision[pageIndex] ?? 0}$overlayRev';
    final existing = _images.remove(key);
    if (existing != null) {
      _images[key] = existing; // most recently used
      return existing;
    }
    final slot = ImageSlot.loading();
    _images[key] = slot;
    while (_images.length > _imageCacheSize) {
      _images.remove(_images.keys.first);
    }
    e
        .image(pageIndex, view)
        .then(decodeRgba)
        .then((img) {
          if (_images.containsKey(key)) _images[key] = ImageSlot.ready(img);
          notifyListeners();
        })
        .catchError((Object err) {
          if (_images.containsKey(key)) _images[key] = ImageSlot.failed('$err');
          notifyListeners();
        });
    return slot;
  }

  // ===========================================================================
  // Recognition runs
  // ===========================================================================

  int _plannedStages(int pageIndex, Stage stage, RunMode mode) {
    final e = _engine!;
    if (mode == RunMode.single) return 1;
    var n = 0;
    for (final s in Stage.values) {
      if (s.id > stage.id) break;
      if (mode == RunMode.rerun && s.id >= stage.id) {
        n++;
      } else if (e.stageState(pageIndex, s) != StageState.completed) {
        n++;
      }
    }
    return n;
  }

  int _completedOf(int pageIndex, Stage stage) {
    var n = 0;
    for (final s in Stage.values) {
      if (s.id > stage.id) break;
      if (_engine!.stageState(pageIndex, s) == StageState.completed) n++;
    }
    return n;
  }

  /// Runs [plan] page by page on a worker isolate. Returns false when the run
  /// failed or was cancelled.
  Future<bool> runStages(RunPlan plan, {bool markDirty = true}) async {
    final e = _engine;
    if (e == null || !hasDocument || running) return false;
    activeRun = plan;
    cancelRequested = false;
    runStarted = DateTime.now();
    runStagesPlanned = 0;
    for (final pg in plan.pages) {
      runStagesPlanned += _plannedStages(pg, plan.stage, plan.mode);
    }
    runStagesDone = 0;
    lastRunSummary = null;
    lastRunOutcome = null;
    lastRunFailures = 0;
    addLog(LogLevel.info, 'app', '${plan.description}: started');
    var completedBefore = 0;
    void poll() {
      if (e.disposed) return;
      final pr = e.progress();
      if (pr.running) {
        runPage = pr.page;
        runStage = pr.stage;
      }
      final pg = runPage;
      if (pg != null && pg >= 0) {
        final done = _completedOf(pg, plan.stage) - completedBefore;
        runStagesDone = (_doneOnFinishedPages + (done < 0 ? 0 : done)).clamp(
          0,
          runStagesPlanned,
        );
      }
      _drainEngineLog();
      notifyListeners();
    }

    _doneOnFinishedPages = 0;
    _poll = Timer.periodic(const Duration(milliseconds: 120), (_) => poll());
    notifyListeners();
    var ok = true;
    var failures = 0;
    try {
      for (final pg in plan.pages) {
        if (cancelRequested) {
          ok = false;
          break;
        }
        runPage = pg;
        final planned = _plannedStages(pg, plan.stage, plan.mode);
        // Progress counts stages that become completed during this page's
        // run (a re-run first discards the targeted stage and later ones).
        completedBefore = _keptBefore(pg, plan);
        try {
          await e.run(pg, plan.stage, plan.mode);
        } on EngineException catch (ex) {
          if (ex.cancelled) {
            addLog(
              LogLevel.warning,
              'app',
              'Page ${pg + 1}: recognition cancelled',
            );
            ok = false;
            refreshPage(pg);
            break;
          }
          failures++;
          ok = false;
          lastRunErrors[pg] = ex.message;
          addLog(LogLevel.error, 'app', 'Page ${pg + 1}: ${ex.message}');
        } finally {
          _doneOnFinishedPages += planned;
          if (!e.disposed) refreshPage(pg);
        }
        if (markDirty || plan.stage != Stage.import) dirty = true;
      }
    } finally {
      _poll?.cancel();
      _poll = null;
      final elapsed = DateTime.now().difference(runStarted!);
      if (!e.disposed) _drainEngineLog();
      final outcome = cancelRequested
          ? 'cancelled'
          : failures > 0
          ? 'finished with $failures failed page${failures == 1 ? '' : 's'}'
          : 'completed';
      lastRunOutcome = cancelRequested
          ? RunOutcome.cancelled
          : failures > 0 || !ok
          ? RunOutcome.failed
          : RunOutcome.completed;
      lastRunFailures = failures;
      lastRunSummary =
          '${plan.description}: $outcome in ${(elapsed.inMilliseconds / 1000).toStringAsFixed(2)} s';
      addLog(
        failures > 0 ? LogLevel.error : LogLevel.info,
        'app',
        lastRunSummary!,
      );
      activeRun = null;
      runPage = null;
      runStage = null;
      cancelRequested = false;
      notifyListeners();
    }
    return ok;
  }

  int _doneOnFinishedPages = 0;

  /// Completed stages (up to the target) that the run keeps, so that stages
  /// completed by the run = completed now - kept.
  int _keptBefore(int pg, RunPlan plan) {
    final e = _engine!;
    final targetDone = e.stageState(pg, plan.stage) == StageState.completed
        ? 1
        : 0;
    return switch (plan.mode) {
      RunMode.upTo => _completedOf(pg, plan.stage),
      RunMode.single => _completedOf(pg, plan.stage) - targetDone,
      RunMode.rerun =>
        plan.stage.id == 1
            ? 0
            : _completedOf(pg, Stage.byId(plan.stage.id - 1)),
    };
  }

  void cancelRun() {
    if (!running) return;
    cancelRequested = true;
    _engine?.cancel();
    addLog(
      LogLevel.warning,
      'app',
      'Cancellation requested: the run stops after the current stage (a stage cannot be interrupted).',
    );
    notifyListeners();
  }

  Future<bool> runCurrentPage(Stage stage, RunMode mode) {
    final what = switch (mode) {
      RunMode.upTo => 'Run up to ${stage.label}',
      RunMode.single => 'Run ${stage.label} only',
      RunMode.rerun => 'Re-run ${stage.label}',
    };
    return runStages(
      RunPlan([currentPage], stage, mode, '$what (page ${currentPage + 1})'),
    );
  }

  Future<bool> runAllPages([Stage? stage]) => _runAllPages(stage ?? Stage.last);
  Future<bool> _runAllPages(Stage stage) => runStages(
    RunPlan(
      [for (var i = 0; i < pageCount; i++) i],
      stage,
      RunMode.upTo,
      'Run up to ${stage.label} (all $pageCount pages)',
    ),
  );

  /// Discards results from [from] onwards (page -1 = all pages).
  void resetResults({int page = -1, Stage from = Stage.preprocessing}) {
    final e = _engine;
    if (e == null || !hasDocument || running) return;
    try {
      e.invalidate(page, from, reset: true);
    } on EngineException catch (ex) {
      addLog(LogLevel.error, 'app', 'Reset failed: ${ex.message}');
      return;
    }
    final pages = page == -1 ? [for (var i = 0; i < pageCount; i++) i] : [page];
    for (final pg in pages) {
      final old = _pages[pg];
      if (old != null && old.restored) {
        _pages.remove(pg); // drop restored results too
      }
      refreshPage(pg);
    }
    dirty = true;
    addLog(
      LogLevel.info,
      'app',
      'Results from ${from.label} discarded (${page == -1 ? 'all pages' : 'page ${page + 1}'})',
    );
    notifyListeners();
  }

  // ===========================================================================
  // Parameters
  // ===========================================================================

  void _loadParameters() {
    final e = _engine;
    if (e == null) return;
    parameters = parseParameters(e.json(0, JsonKind.parameters));
  }

  /// Sets a parameter; returns an error message or null.
  String? setParameter(String name, String value) {
    final e = _engine;
    if (e == null) return 'engine not available';
    if (running) return 'parameters cannot change during a run';
    final before = parameters.firstWhere(
      (x) => x.name == name,
      orElse: () => throw ArgumentError(name),
    );
    try {
      e.setParameter(name, value);
    } on EngineException catch (ex) {
      return ex.message;
    }
    _loadParameters();
    final after = parameters.firstWhere((x) => x.name == name);
    if (after.value != before.value) {
      addLog(
        LogLevel.info,
        'app',
        'Parameter $name = ${after.value} (results from ${after.stage.label} outdated)',
      );
      _markRestoredStale(after.stage);
      if (hasDocument) refreshAllPages();
      dirty = true;
    }
    notifyListeners();
    return null;
  }

  void resetParameters() {
    final e = _engine;
    if (e == null || running) return;
    final changed = parameters.where((x) => !x.isDefault).toList();
    if (changed.isEmpty) return;
    e.resetParameters();
    _loadParameters();
    var first = Stage.last;
    for (final c in changed) {
      if (c.stage.id < first.id) first = c.stage;
    }
    _markRestoredStale(first);
    if (hasDocument) refreshAllPages();
    dirty = true;
    addLog(LogLevel.info, 'app', 'Parameters reset to defaults');
    notifyListeners();
  }

  void _markRestoredStale(Stage from) {
    for (final entry in _pages.entries.toList()) {
      final pr = entry.value;
      if (!pr.restored) continue;
      final stages = {
        for (final s in pr.stages.entries)
          s.key: s.key.id >= from.id && s.value.state == StageState.restored
              ? s.value.withState(StageState.stale)
              : s.value,
      };
      _pages[entry.key] = PageRecognition(
        pageIndex: pr.pageIndex,
        stages: stages,
        originalSize: pr.originalSize,
        processedSize: pr.processedSize,
        geometry: pr.geometry,
        symbols: pr.symbols,
        relationships: pr.relationships,
        report: pr.report,
        symbolsJson: pr.symbolsJson,
        relationshipsJson: pr.relationshipsJson,
        measuresJson: pr.measuresJson,
        signaturesJson: pr.signaturesJson,
        ledgerJson: pr.ledgerJson,
        pitchJson: pr.pitchJson,
        restored: true,
      );
    }
  }

  Map<String, String> get nonDefaultParameters => {
    for (final x in parameters)
      if (!x.isDefault) x.name: x.value,
  };

  // ===========================================================================
  // View
  // ===========================================================================

  void setPrimaryView(ScoreView v) {
    primaryView = v;
    notifyListeners();
  }

  void setSecondaryView(ScoreView v) {
    secondaryView = v;
    notifyListeners();
  }

  void setSideBySide(bool v) {
    sideBySide = v;
    notifyListeners();
  }

  void setOverlay(OverlayLayer l, bool v) {
    overlays[l] = v;
    notifyListeners();
  }

  void setOverlayOpacity(double v) {
    overlayOpacity = v.clamp(0.05, 1.0);
    notifyListeners();
  }

  void setTool(ViewerTool t) {
    tool = t;
    notifyListeners();
  }

  /// Enters or leaves correction mode. Recognition results are untouched;
  /// leaving only resets the active tool.
  void setMode(InteractionMode m) {
    if (mode == m) return;
    if (m == InteractionMode.correction && evaluationLocked) {
      addLog(LogLevel.warning, 'app', 'Corrections are unavailable during a performance evaluation');
      notifyListeners();
      return;
    }
    mode = m;
    correctionTool = CorrectionTool.select;
    correctionMessage = null;
    draft = null;
    linkSource = null;
    regionResult = null;
    addLog(
      LogLevel.info,
      'app',
      m == InteractionMode.correction
          ? 'Correction mode on'
          : 'Correction mode off',
    );
    notifyListeners();
  }

  /// Escape in correction mode: abandons the operation in progress, then
  /// returns to the selection tool, then clears the selection.
  void cancelCorrectionOperation() {
    if (draft != null || linkSource != null || regionResult != null) {
      draft = null;
      linkSource = null;
      regionResult = null;
      correctionMessage = null;
    } else if (correctionMessage != null) {
      correctionMessage = null;
    } else if (correctionTool != CorrectionTool.select) {
      correctionTool = CorrectionTool.select;
    } else {
      selection.clear();
    }
    notifyListeners();
  }

  void setCorrectionTool(CorrectionTool t) {
    if (!correcting) mode = InteractionMode.correction;
    correctionTool = t;
    correctionMessage = null;
    draft = null;
    linkSource = null;
    regionResult = null;
    notifyListeners();
  }

  void setColorMode(OverlayColorMode m) {
    colorMode = m;
    notifyListeners();
  }

  void setStatusLayer(CorrectionStatus c, bool on) {
    statusLayers[c] = on;
    notifyListeners();
  }

  void setThemeMode(ThemeMode m) {
    themeMode = m;
    notifyListeners();
  }

  void togglePanel({
    bool left = false,
    bool right = false,
    bool bottom = false,
  }) {
    if (left) leftVisible = !leftVisible;
    if (right) rightVisible = !rightVisible;
    if (bottom) bottomVisible = !bottomVisible;
    notifyListeners();
  }

  void setFocusMode(bool v) {
    if (focusMode == v) return;
    focusMode = v;
    notifyListeners();
  }

  /// Read / Edit / Annotate for every view and layout. Pending editing
  /// gestures (drag, paste placement, ghost note) are cancelled, as the
  /// in-pane selectors always did.
  void setScoreInteractionMode(ScoreInteractionMode mode) {
    if (annotations.mode == mode) return;
    scoreEditor.cancelDrag();
    scoreEditor.cancelPaste();
    scoreEditor.moveGhost(null, 0, 0);
    correctionMessage = null;
    annotations.setMode(mode);
    notifyListeners();
  }

  void resizePanel({double? left, double? right, double? bottom}) {
    if (left != null) leftWidth = left.clamp(180, 520);
    if (right != null) rightWidth = right.clamp(220, 600);
    if (bottom != null) bottomHeight = bottom.clamp(90, 600);
    notifyListeners();
  }

  void selectStage(Stage s) {
    selectedStage = s;
    notifyListeners();
  }

  /// Size of the coordinate space of [view] on the current page, if known.
  Size? spaceSize(int pageIndex, CoordinateSpace space) {
    final pr = page(pageIndex);
    if (pr == null) return null;
    return space == CoordinateSpace.original
        ? (pr.originalSize ?? pr.geometry?.originalSize)
        : (pr.processedSize ?? pr.geometry?.processedSize);
  }

  Size get _contentSize =>
      spaceSize(currentPage, primaryView.space) ??
      spaceSize(currentPage, CoordinateSpace.original) ??
      Size.zero;

  double get zoom => transform.value.getMaxScaleOnAxis();

  void _viewerGeometryUnavailable(String operation) {
    if (_invalidViewerGeometryReported) return;
    _invalidViewerGeometryReported = true;
    addLog(
      LogLevel.warning,
      'geometry',
      '$operation deferred: page or viewport geometry is unavailable.',
    );
  }

  void _setTransform(double scale, Offset translation) {
    if (!hasPositiveFiniteScale(scale) || !hasFiniteOffset(translation)) {
      _viewerGeometryUnavailable('Viewer transform');
      return;
    }
    final matrix = Matrix4.identity()
      ..translateByDouble(translation.dx, translation.dy, 0, 1)
      ..scaleByDouble(scale, scale, 1, 1);
    if (!hasInvertibleFiniteMatrix(matrix.storage, matrix.determinant())) {
      _viewerGeometryUnavailable('Viewer transform');
      return;
    }
    _invalidViewerGeometryReported = false;
    transform.value = matrix;
    notifyListeners();
  }

  void fitPage() {
    final c = _contentSize;
    if (!hasPositiveFiniteSize(c) || !hasPositiveFiniteSize(viewportSize)) {
      _viewerGeometryUnavailable('Fit page');
      return;
    }
    final s = (viewportSize.width / c.width)
        .clamp(0.0, viewportSize.height / c.height)
        .toDouble();
    _setTransform(
      s,
      Offset(
        (viewportSize.width - c.width * s) / 2,
        (viewportSize.height - c.height * s) / 2,
      ),
    );
  }

  void fitWidth() {
    final c = _contentSize;
    if (!hasPositiveFiniteSize(c) || !hasPositiveFiniteSize(viewportSize)) {
      _viewerGeometryUnavailable('Fit width');
      return;
    }
    final s = viewportSize.width / c.width;
    _setTransform(s, Offset(0, 0));
  }

  void zoomBy(double factor) {
    final m = transform.value;
    final s = m.getMaxScaleOnAxis();
    if (!hasPositiveFiniteSize(viewportSize) ||
        !hasPositiveFiniteScale(s) ||
        !hasPositiveFiniteScale(factor) ||
        !hasInvertibleFiniteMatrix(m.storage, m.determinant())) {
      _viewerGeometryUnavailable('Zoom');
      return;
    }
    final ns = (s * factor).clamp(0.02, 16.0);
    final f = ns / s;
    final center = Offset(viewportSize.width / 2, viewportSize.height / 2);
    final t = Offset(m.getTranslation().x, m.getTranslation().y);
    _setTransform(ns, center - (center - t) * f);
  }

  /// Centres the viewport on a rectangle of the primary view's space.
  void centerOn(Rect r) {
    if (!hasPositiveFiniteSize(viewportSize) || !hasFiniteRect(r)) {
      _viewerGeometryUnavailable('Center on selection');
      return;
    }
    var s = zoom;
    if (!hasPositiveFiniteScale(s)) {
      _viewerGeometryUnavailable('Center on selection');
      return;
    }
    if (r.width * s > viewportSize.width * 0.8 ||
        r.height * s > viewportSize.height * 0.8 ||
        s < 0.3) {
      s = 1.0;
    }
    _setTransform(
      s,
      Offset(viewportSize.width / 2, viewportSize.height / 2) - r.center * s,
    );
  }

  // ===========================================================================
  // Selection
  // ===========================================================================

  bool symbolVisible(RecognizedSymbol s) {
    if (s.isSignatureCorrection) return false; // drawn by the signature layers
    if (!visibleKinds.contains(s.kind)) return false;
    // Manual symbols have no confidence: the threshold does not apply.
    if (s.hasConfidence && s.confidence < minConfidence) return false;
    if (!(statusLayers[CorrectionStatus.of(s, lowConfidenceThreshold)] ??
        true)) {
      return false;
    }
    final layer = OverlayLayer.forKind(s.kind);
    return layer == null || (overlays[layer] ?? true);
  }

  List<RecognizedSymbol> get visibleSymbols => [
    for (final s in current?.symbols ?? const <RecognizedSymbol>[])
      if (symbolVisible(s)) s,
  ];

  void setHovered(String? id) {
    if (hovered == id) return;
    hovered = id;
    notifyListeners();
  }

  void select(String id, {bool additive = false, bool toggle = false}) {
    selectedMeasure = null;
    selectedSignature = null;
    if (!additive && !toggle) selection.clear();
    if (toggle && selection.contains(id)) {
      selection.remove(id);
    } else {
      selection.add(id);
    }
    // Show the rendered counterpart in the digital score (16.5.4).
    if (preview.result != null && !additive && !toggle) {
      preview.selectSource(currentPage, id);
    }
    notifyListeners();
  }

  void selectMany(Iterable<String> ids, {bool additive = false}) {
    selectedMeasure = null;
    selectedSignature = null;
    if (!additive) selection.clear();
    selection.addAll(ids);
    notifyListeners();
  }

  void selectAll() => selectMany(visibleSymbols.map((s) => s.id));

  void clearSelection() {
    if (selection.isEmpty &&
        selectedMeasure == null &&
        selectedSignature == null) {
      return;
    }
    selection.clear();
    selectedMeasure = null;
    selectedSignature = null;
    notifyListeners();
  }

  /// Selects measure [id] of the current page (null clears it).
  void selectMeasure(String? id) {
    selection.clear();
    selectedSignature = null;
    selectedMeasure = id;
    if (id != null) inspectorRequests++;
    notifyListeners();
  }

  /// The selected measure of the current page.
  Measure? get currentMeasure => selectedMeasure == null
      ? null
      : current?.measures?.byId(selectedMeasure!);

  /// The measure whose staff region contains [point] (shown measures only).
  String? measureAt(Offset point, CoordinateSpace space) {
    if (!(overlays[OverlayLayer.measures] ?? false)) return null;
    for (final m in current?.measures?.measures ?? const <Measure>[]) {
      for (final r in m.regions) {
        if ((space == CoordinateSpace.original ? r.originalBounds : r.bounds)
            .contains(point)) {
          return m.id;
        }
      }
    }
    return null;
  }

  /// Symbols whose box in [space] intersects [r].
  List<String> symbolsIn(Rect r, CoordinateSpace space) => [
    for (final s in visibleSymbols)
      if (s.boundsIn(space).overlaps(r)) s.id,
  ];

  /// Topmost visible symbol at [point] (smallest box wins).
  String? symbolAt(
    Offset point,
    CoordinateSpace space, {
    double tolerance = 2,
  }) {
    RecognizedSymbol? best;
    for (final s in visibleSymbols) {
      final b = s.boundsIn(space).inflate(tolerance);
      if (!b.contains(point)) continue;
      if (best == null ||
          b.width * b.height <
              best.boundsIn(space).width * best.boundsIn(space).height) {
        best = s;
      }
    }
    return best?.id;
  }

  void toggleKind(SymbolKind k, bool visible) {
    if (visible) {
      visibleKinds.add(k);
    } else {
      visibleKinds.remove(k);
      selection.removeWhere((id) => current?.symbol(id)?.kind == k);
    }
    notifyListeners();
  }

  void setMinConfidence(double v) {
    minConfidence = v.clamp(0, 1);
    selection.removeWhere(
      (id) => (current?.symbol(id)?.confidence ?? 1) < minConfidence,
    );
    notifyListeners();
  }

  void setLowConfidenceThreshold(double v) {
    lowConfidenceThreshold = v.clamp(0, 1);
    notifyListeners();
  }

  List<RecognizedSymbol> get lowConfidenceSymbols {
    final list = [
      for (final s in visibleSymbols)
        if (!s.verified &&
            s.hasConfidence &&
            (s.confidence < lowConfidenceThreshold || s.status != 'recognized'))
          s,
    ];
    list.sort((a, b) {
      final sa = a.staffIndex.compareTo(b.staffIndex);
      return sa != 0 ? sa : a.center.dx.compareTo(b.center.dx);
    });
    return list;
  }

  /// Selects the next (or previous) low-confidence symbol and centres it.
  RecognizedSymbol? nextLowConfidence({bool backwards = false}) {
    final list = lowConfidenceSymbols;
    if (list.isEmpty) return null;
    final currentId = selection.length == 1 ? selection.first : null;
    var i = currentId == null ? -1 : list.indexWhere((s) => s.id == currentId);
    i = backwards ? (i <= 0 ? list.length - 1 : i - 1) : (i + 1) % list.length;
    final s = list[i];
    select(s.id);
    centerOn(s.boundsIn(primaryView.space));
    return s;
  }

  /// Symbols related to the selection (highlighted as associated).
  Set<String> get associatedWithSelection {
    final pr = current;
    if (pr == null) return const {};
    final out = <String>{};
    for (final id in selection) {
      out.addAll(pr.associated(id));
    }
    out.removeAll(selection);
    return out;
  }

  // ===========================================================================
  // Project persistence
  // ===========================================================================

  Map<String, dynamic> workspaceToJson() => {
    'current_page': currentPage,
    'color_mode': colorMode.name,
    'status_layers': {
      for (final e in statusLayers.entries) e.key.name: e.value,
    },
    'primary_view': primaryView.name,
    'secondary_view': secondaryView.name,
    'side_by_side': sideBySide,
    'overlays': {for (final e in overlays.entries) e.key.name: e.value},
    'overlay_opacity': overlayOpacity,
    'theme': themeMode.name,
    'left_visible': leftVisible,
    'right_visible': rightVisible,
    'bottom_visible': bottomVisible,
    'left_width': leftWidth,
    'right_width': rightWidth,
    'bottom_height': bottomHeight,
    'visible_kinds': [for (final k in visibleKinds) k.engineName],
    'min_confidence': minConfidence,
    'low_confidence_threshold': lowConfidenceThreshold,
    'selected_stage': selectedStage.engineName,
    'preview': preview.toJson(),
  };

  void applyWorkspace(Map<String, dynamic> w) {
    T? pick<T>(String k) => w[k] is T ? w[k] as T : null;
    for (final m in OverlayColorMode.values) {
      if (m.name == w['color_mode']) colorMode = m;
    }
    final sl = pick<Map<String, dynamic>>('status_layers');
    for (final c in CorrectionStatus.values) {
      if (sl?[c.name] is bool) statusLayers[c] = sl![c.name] as bool;
    }
    ScoreView? view(String? n) {
      for (final v in ScoreView.values) {
        if (v.name == n) return v;
      }
      return null;
    }

    primaryView = view(pick<String>('primary_view')) ?? primaryView;
    secondaryView = view(pick<String>('secondary_view')) ?? secondaryView;
    sideBySide = pick<bool>('side_by_side') ?? sideBySide;
    preview.applyJson(pick<Map<String, dynamic>>('preview'));
    final ov = pick<Map<String, dynamic>>('overlays');
    if (ov != null) {
      for (final l in OverlayLayer.values) {
        if (ov[l.name] is bool) overlays[l] = ov[l.name] as bool;
      }
    }
    overlayOpacity = (pick<num>('overlay_opacity') ?? overlayOpacity)
        .toDouble()
        .clamp(0.05, 1.0);
    for (final m in ThemeMode.values) {
      if (m.name == pick<String>('theme')) themeMode = m;
    }
    leftVisible = pick<bool>('left_visible') ?? leftVisible;
    rightVisible = pick<bool>('right_visible') ?? rightVisible;
    bottomVisible = pick<bool>('bottom_visible') ?? bottomVisible;
    leftWidth = (pick<num>('left_width') ?? leftWidth).toDouble().clamp(
      180,
      520,
    );
    rightWidth = (pick<num>('right_width') ?? rightWidth).toDouble().clamp(
      220,
      600,
    );
    bottomHeight = (pick<num>('bottom_height') ?? bottomHeight)
        .toDouble()
        .clamp(90, 600);
    final kinds = pick<List<dynamic>>('visible_kinds');
    if (kinds != null) {
      visibleKinds
        ..clear()
        ..addAll(kinds.whereType<String>().map(SymbolKind.parse));
    }
    minConfidence = (pick<num>('min_confidence') ?? minConfidence)
        .toDouble()
        .clamp(0, 1);
    lowConfidenceThreshold =
        (pick<num>('low_confidence_threshold') ?? lowConfidenceThreshold)
            .toDouble()
            .clamp(0, 1);
    selectedStage =
        Stage.byName(pick<String>('selected_stage') ?? '') ?? selectedStage;
  }

  /// The page's manual corrections (navasync.correction_set/1), or null
  /// when it has none.
  Map<String, dynamic>? correctionSetOf(int page) {
    final set = _engine?.tryJson(page, JsonKind.correctionSet);
    if (set == null ||
        set['empty'] == true &&
            (set['history'] as List<dynamic>? ?? const []).isEmpty) {
      return null;
    }
    return set;
  }

  ProjectFile buildProject(String path) {
    final e = _engine!;
    final info = documentInfo ?? const {};
    final pages = <ProjectPage>[];
    for (var i = 0; i < pageCount; i++) {
      final pr = _pages[i];
      final corrections = correctionSetOf(i);
      if (pr == null) {
        // Corrections waiting for recognition to run again are kept too.
        if (corrections != null) {
          pages.add(
            ProjectPage(
              index: i,
              status: e.json(i, JsonKind.status),
              corrections: corrections,
            ),
          );
        }
        continue;
      }
      if (pr.restored) {
        final pp = projectPageFromRecognition(pr);
        pages.add(
          ProjectPage(
            index: i,
            status: pp.status,
            page: pp.page,
            symbols: pp.symbols,
            relationships: pp.relationships,
            report: pp.report,
            measures: pp.measures,
            signatures: pp.signatures,
            ledger: pp.ledger,
            pitch: pp.pitch,
            corrections: corrections,
          ),
        );
      } else {
        pages.add(
          ProjectPage(
            index: i,
            status: e.json(i, JsonKind.status),
            page: e.tryJson(i, JsonKind.page),
            symbols: e.tryJson(i, JsonKind.symbols),
            relationships: e.tryJson(i, JsonKind.relationships),
            report: e.tryJson(i, JsonKind.report),
            measures: _pages[i]?.measuresJson,
            signatures: e.stageState(i, Stage.barlines) == StageState.completed
                ? _readSignatures(i)
                : null,
            ledger: _readLedger(i),
            pitch: _readPitch(i),
            corrections: corrections,
          ),
        );
      }
    }
    final created = createdScore;
    final docPages = (info['pages'] as List<dynamic>?)?.length ?? pageCount;
    return ProjectFile(
      document: created != null || documentPath == null
          ? ProjectDocumentRef(path: '')
          : documentRefFor(
              documentPath!,
              path,
              contentHash: info['content_hash'] as String? ?? '',
              pageCount: docPages,
              sourceFormat: info['source_format'] as String? ?? '',
            ),
      score: created?.toJson(),
      pageLayout: created != null || scorePages.reordered
          ? [for (final pg in scorePages.pages) pg.toLayoutJson()]
          : null,
      parameters: nonDefaultParameters,
      pages: pages,
      workspace: workspaceToJson(),
      annotations: annotations.toJson(),
      engineVersion: e.engineVersion,
      appVersion: kAppVersion,
    );
  }

  Future<void> saveProject(String path) async {
    if (!hasDocument) throw ProjectException('No document is open.');
    if (running) {
      throw ProjectException('Wait for the running recognition to finish.');
    }
    if (!path.endsWith('.$kProjectExtension')) {
      path = '$path.$kProjectExtension';
    }
    await buildProject(path).save(path);
    projectPath = path;
    dirty = false;
    addLog(LogLevel.info, 'app', 'Project saved to $path');
    notifyListeners();
  }

  /// A project of a score created in the application: no document; the
  /// blank pages are rebuilt and their corrections (staff lines, notes,
  /// rests) imported.
  Future<List<String>> _openCreatedProject(String path, ProjectFile project) async {
    final e = _engine;
    if (e == null) throw ProjectException('The engine is not available.');
    if (running || autoRecognition.active) await stopRecognition();
    if (running) throw ProjectException('Stop the running recognition first.');
    final warnings = <String>[];
    final settings = NewScoreSettings.fromJson(project.score);
    final layout = project.pageLayout ?? [{'blank': settings.page.toJson()}];
    try {
      if (hasDocument) await e.close();
      final r = e.pages({'op': 'restore', 'pages': layout});
      _resetDocumentState();
      createdScore = settings;
      _readPageList(r);
    } on EngineException catch (ex) {
      throw ProjectException('The score could not be rebuilt: ${ex.message}');
    }
    for (final pg in project.pages) {
      if (pg.index < 0 || pg.index >= pageCount || pg.corrections == null) continue;
      try {
        e.importCorrections(pg.index, pg.corrections!);
      } on EngineException catch (ex) {
        warnings.add('Page ${pg.index + 1} could not be read: ${ex.message}');
      }
    }
    for (var i = 0; i < pageCount; i++) {
      _pages[i] = _readPage(i);
      _loadCorrectionInfo(i);
    }
    applyWorkspace(project.workspace);
    annotations.load(project.annotations);
    _lastAnnotationRevision = annotations.contentRevision;
    warnings.addAll(annotations.loadWarnings);
    final cp = project.workspace['current_page'];
    currentPage = cp is int ? cp.clamp(0, pageCount - 1) : 0;
    projectPath = path;
    dirty = false;
    _applyScoreRenderConfig();
    preview.setMode(ScoreMode.digital);
    _autoRevealed = true;
    for (final w in warnings) {
      addLog(LogLevel.warning, 'app', w);
    }
    addLog(LogLevel.info, 'app', 'Project opened: $path');
    _drainEngineLog();
    notifyListeners();
    await generatePreview();
    return warnings;
  }

  /// Opens a project. [locateDocument] is asked for the document when it
  /// was moved; returning null aborts. Returns warnings to show the user.
  Future<List<String>> openProject(
    String path, {
    Future<String?> Function(ProjectDocumentRef ref)? locateDocument,
  }) async {
    final project = await ProjectFile.load(path); // throws ProjectException
    if (project.isCreatedScore) return _openCreatedProject(path, project);
    final warnings = <String>[];
    var docPath = project.document.resolve(path);
    if (docPath == null && locateDocument != null) {
      docPath = await locateDocument(project.document);
    }
    if (docPath == null) {
      throw ProjectException(
        'The score document of this project was not found:\n${project.document.path}',
      );
    }
    // No automatic import yet: parameters (including import options) are
    // applied first, and the engine refuses parameter changes during a run.
    if (!await openDocument(docPath, keepProject: true, autoImport: false)) {
      throw ProjectException(lastError ?? 'Cannot open the score document.');
    }
    final e = _engine!;
    // Parameters.
    e.resetParameters();
    for (final entry in project.parameters.entries) {
      try {
        e.setParameter(entry.key, entry.value);
      } on EngineException catch (ex) {
        warnings.add(
          'Parameter ${entry.key} = ${entry.value} was not applied: ${ex.message}',
        );
      }
    }
    _loadParameters();
    // Blank score creation: the saved page order (blank pages, moved,
    // duplicated or deleted pages) before results and corrections, which are
    // stored by position in that order.
    final layout = project.pageLayout;
    var layoutRestored = layout == null;
    if (layout != null) {
      try {
        _readPageList(e.pages({'op': 'restore', 'pages': layout}));
        _pages.clear();
        for (var i = 0; i < pageCount; i++) {
          _pages[i] = _readPage(i);
        }
        layoutRestored = true;
      } on EngineException catch (ex) {
        warnings.add('The saved page order could not be restored (${ex.message}); the document\'s pages are shown.');
      }
    }
    // Results: only when the document is the one they were computed from.
    final hash = documentInfo?['content_hash'] as String? ?? '';
    final sameDocument =
        project.document.contentHash.isEmpty ||
        project.document.contentHash == hash;
    if (!sameDocument) {
      warnings.add(
        'The score document changed since the project was saved; '
        'saved recognition results were not restored. Run recognition again.',
      );
    } else if (!layoutRestored) {
      warnings.add('Saved results were not restored because the page order could not be rebuilt.');
    } else if (layout == null && project.document.pageCount != pageCount &&
        project.document.pageCount != 0) {
      warnings.add(
        'Page count differs (${project.document.pageCount} saved, $pageCount now); results not restored.',
      );
    } else {
      var restored = 0, corrected = 0;
      for (final pg in project.pages) {
        if (pg.index < 0 || pg.index >= pageCount) continue;
        if (isBlankPage(pg.index)) {
          // A blank page: its staff lines and notes are its corrections.
          final corrections = pg.corrections;
          if (corrections != null) {
            try {
              e.importCorrections(pg.index, corrections);
              corrected++;
            } on EngineException catch (ex) {
              warnings.add('Page ${pg.index + 1} could not be read: ${ex.message}');
            }
          }
          _pages[pg.index] = _readPage(pg.index);
          continue;
        }
        // Corrections wait in the engine until recognition runs on the page
        // again; the saved symbols already show them.
        final corrections = pg.corrections;
        if (corrections != null) {
          try {
            e.importCorrections(pg.index, corrections);
            corrected++;
          } on EngineException catch (ex) {
            warnings.add(
              'Manual corrections of page ${pg.index + 1} could not be read: ${ex.message}',
            );
          }
        }
        try {
          final pr = pageFromEngineJson(
            index: pg.index,
            status: pg.status,
            page: pg.page,
            symbols: pg.symbols,
            relationships: pg.relationships,
            report: pg.report,
            measures: pg.measures,
            signatures: pg.signatures,
            ledger: pg.ledger,
            pitch: pg.pitch,
            restored: true,
          );
          if (pr.stages.values.any((s) => s.state == StageState.restored)) {
            final imported = e.stageState(pg.index, Stage.import);
            final stages = Map<Stage, StageStatus>.of(pr.stages);
            stages[Stage.import] = stages[Stage.import]!.withState(
              imported == StageState.completed
                  ? StageState.completed
                  : StageState.restored,
            );
            _pages[pg.index] = PageRecognition(
              pageIndex: pr.pageIndex,
              stages: stages,
              originalSize: pr.originalSize,
              processedSize: pr.processedSize,
              geometry: pr.geometry,
              symbols: pr.symbols,
              relationships: pr.relationships,
              report: pr.report,
              symbolsJson: pr.symbolsJson,
              relationshipsJson: pr.relationshipsJson,
              measuresJson: pr.measuresJson,
              signaturesJson: pr.signaturesJson,
              ledgerJson: pr.ledgerJson,
              pitchJson: pr.pitchJson,
              restored: true,
            );
            restored++;
          }
        } catch (err) {
          warnings.add(
            'Results of page ${pg.index + 1} could not be read and were skipped ($err).',
          );
        }
      }
      if (restored > 0) {
        addLog(
          LogLevel.info,
          'app',
          'Restored saved results of $restored page${restored == 1 ? '' : 's'}',
        );
      }
      if (corrected > 0) {
        addLog(
          LogLevel.info,
          'app',
          'Restored manual corrections of $corrected page${corrected == 1 ? '' : 's'}; they are kept when recognition runs again',
        );
      }
    }
    if (project.engineVersion.isNotEmpty &&
        project.engineVersion != e.engineVersion) {
      warnings.add(
        'The project was saved with engine ${project.engineVersion}; this is ${e.engineVersion}.',
      );
    }
    applyWorkspace(project.workspace);
    annotations.load(project.annotations);
    _lastAnnotationRevision = annotations.contentRevision;
    warnings.addAll(annotations.loadWarnings);
    if (!sameDocument && annotations.items.isNotEmpty) {
      annotations.setVisible(false);
      warnings.add(
        'Annotations were preserved but hidden because the score document changed.',
      );
    }
    final cp = project.workspace['current_page'];
    currentPage = cp is int ? cp.clamp(0, pageCount - 1) : 0;
    projectPath = path;
    dirty = !sameDocument;
    for (final w in warnings) {
      addLog(LogLevel.warning, 'app', w);
    }
    addLog(LogLevel.info, 'app', 'Project opened: $path');
    notifyListeners();
    unawaited(ensurePageImported(currentPage));
    return warnings;
  }

  // ===========================================================================
  // Export
  // ===========================================================================

  /// Exports engine artifacts of [pages] into `<dir>/page-NNN/`. Restored
  /// pages that are not in engine memory export their saved JSON documents.
  Future<List<String>> exportResults(
    String dir,
    List<int> pages, {
    bool intermediates = true,
    bool overlays = true,
  }) async {
    final e = _engine!;
    final messages = <String>[];
    await Directory(dir).create(recursive: true);
    for (final pg in pages) {
      final out = p.join(dir, 'page-${(pg + 1).toString().padLeft(3, '0')}');
      final pr = _pages[pg];
      if (e.stageState(pg, Stage.staffRemoval) == StageState.completed) {
        try {
          await e.exportArtifacts(
            pg,
            out,
            debug: intermediates,
            overlays: overlays,
          );
          await File(p.join(out, 'page_status.json'))
              .writeAsString(e.jsonText(pg, JsonKind.status));
          messages.add('Page ${pg + 1}: engine artifacts written to $out');
        } on EngineException catch (ex) {
          messages.add('Page ${pg + 1}: export failed: ${ex.message}');
        }
      } else if (pr != null && pr.restored) {
        await Directory(p.join(out, 'recognition')).create(recursive: true);
        final pp = projectPageFromRecognition(pr);
        final enc = _jsonIndent;
        if (pp.page != null) {
          await File(p.join(out, 'staff_geometry.json'))
              .writeAsString(enc.convert(pp.page));
        }
        if (pp.symbols != null) {
          await File(p.join(out, 'recognition', 'recognized_symbols.json'))
              .writeAsString(enc.convert(pp.symbols));
        }
        if (pp.relationships != null) {
          await File(p.join(out, 'recognition', 'symbol_relationships.json'))
              .writeAsString(enc.convert(pp.relationships));
        }
        if (pp.report != null) {
          await File(p.join(out, 'recognition', 'recognition_report.json'))
              .writeAsString(enc.convert(pp.report));
        }
        if (pp.measures != null) {
          await File(p.join(out, 'recognition', 'recognized_measures.json'))
              .writeAsString(enc.convert(pp.measures));
        }
        final corrections = correctionSetOf(pg);
        if (corrections != null) {
          await File(p.join(out, 'recognition', 'manual_corrections.json'))
              .writeAsString(enc.convert(corrections));
        }
        messages.add(
          'Page ${pg + 1}: saved (restored) results written to $out; '
          're-run recognition to export images',
        );
      } else {
        messages.add(
          'Page ${pg + 1}: skipped (needs staff removal or restored results)',
        );
      }
    }
    if (documentInfo != null) {
      await File(p.join(dir, 'document.json'))
          .writeAsString(_jsonIndent.convert(documentInfo));
    }
    for (final m in messages) {
      addLog(m.contains('failed') ? LogLevel.error : LogLevel.info, 'app', m);
    }
    notifyListeners();
    return messages;
  }

  @override
  void dispose() {
    _disposed = true;
    _autoJobSerial++;
    _wakeAutoJob();
    recognitionSettings.removeListener(notifyListeners);
    _poll?.cancel();
    _previewDebounce?.cancel();
    preview.removeListener(notifyListeners);
    preview.dispose();
    scoreEditor.removeListener(notifyListeners);
    scoreEditor.dispose();
    annotations.removeListener(_annotationChanged);
    annotations.dispose();
    _performance?.dispose();
    metronome.dispose();
    recents.dispose();
    transform.dispose();
    final e = _engine;
    _engine = null;
    if (e != null) unawaited(e.dispose());
    super.dispose();
  }
}

const JsonEncoder _jsonIndent = JsonEncoder.withIndent('  ');

/// Builds the GUI model from the engine's JSON documents (live or saved).
PageRecognition pageFromEngineJson({
  required int index,
  required Map<String, dynamic> status,
  Map<String, dynamic>? page,
  Map<String, dynamic>? symbols,
  Map<String, dynamic>? relationships,
  Map<String, dynamic>? report,
  Map<String, dynamic>? measures,
  Map<String, dynamic>? signatures,
  Map<String, dynamic>? ledger,
  Map<String, dynamic>? pitch,
  bool restored = false,
}) {
  final stages = <Stage, StageStatus>{};
  for (final s
      in (status['stages'] as List<dynamic>? ?? const [])
          .cast<Map<String, dynamic>>()) {
    var st = StageStatus.fromJson(s);
    if (restored && st.state == StageState.completed) {
      st = st.withState(StageState.restored);
    }
    stages[st.stage] = st;
  }
  for (final s in Stage.values) {
    stages.putIfAbsent(
      s,
      () => StageStatus(s, StageState.notStarted, 0, 0, '', const []),
    );
  }
  Size? size(Object? m) => m is Map<String, dynamic>
      ? Size((m['width'] as num).toDouble(), (m['height'] as num).toDouble())
      : null;
  final geometry = page == null ? null : PageGeometry.fromJson(page);
  return PageRecognition(
    pageIndex: index,
    stages: stages,
    originalSize: size(status['original_size']) ?? geometry?.originalSize,
    processedSize: size(status['processed_size']) ?? geometry?.processedSize,
    geometry: geometry,
    symbols: [
      for (final s
          in (symbols?['symbols'] as List<dynamic>? ?? const [])
              .cast<Map<String, dynamic>>())
        RecognizedSymbol.fromJson(s),
    ],
    relationships: [
      for (final r
          in (relationships?['relationships'] as List<dynamic>? ?? const [])
              .cast<Map<String, dynamic>>())
        SymbolRelationship.fromJson(r),
    ],
    report: report,
    symbolsJson: symbols,
    relationshipsJson: relationships,
    measuresJson: measures,
    signaturesJson: signatures,
    ledgerJson: ledger,
    pitchJson: pitch,
    restored: restored,
  );
}

/// The saved form of a page model (inverse of [pageFromEngineJson]).
ProjectPage projectPageFromRecognition(PageRecognition pr) {
  final status = <String, dynamic>{
    'format': 'navasync.page_status/1',
    'page_index': pr.pageIndex,
    if (pr.originalSize != null)
      'original_size': {
        'width': pr.originalSize!.width,
        'height': pr.originalSize!.height,
      },
    if (pr.processedSize != null)
      'processed_size': {
        'width': pr.processedSize!.width,
        'height': pr.processedSize!.height,
      },
    'stages': [
      for (final s in Stage.values)
        (pr.stages[s] ??
                StageStatus(s, StageState.notStarted, 0, 0, '', const []))
            .withState(switch (pr.stages[s]?.state) {
              StageState.restored => StageState.completed,
              final x? => x,
              null => StageState.notStarted,
            })
            .toJson(),
    ],
  };
  return ProjectPage(
    index: pr.pageIndex,
    status: status,
    page: pr.geometry?.raw,
    symbols: pr.symbolsJson,
    relationships: pr.relationshipsJson,
    report: pr.report,
    measures: pr.measuresJson,
    signatures: pr.signaturesJson,
    ledger: pr.ledgerJson,
    pitch: pr.pitchJson,
  );
}
