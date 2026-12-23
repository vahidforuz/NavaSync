part of 'app_state.dart';

/// Blank score creation and page management. A created score and every
/// blank page are engine pages without a source image (never recognised);
/// their staves are the engine's inserted staff lines, so editing, the
/// digital score, saving, exports, the metronome and Performance Evaluation
/// use the same infrastructure as recognised scores.
extension ScorePageOps on AppState {
  /// A score created in the application (no imported document).
  bool get isCreatedScore => createdScore != null;

  /// The score has an original scanned document (PDF or image) to show.
  bool get hasOriginal => documentPath != null;

  /// Page [index] was created in the application (no scanned source).
  bool isBlankPage(int index) => scorePages.at(index)?.blank ?? false;

  /// Name shown for the open score (title bar, files suggested on save).
  String get scoreDisplayName {
    if (projectPath != null) return p.basenameWithoutExtension(projectPath!);
    if (documentPath != null) return p.basename(documentPath!);
    return createdScore?.title.trim().isNotEmpty == true ? createdScore!.title.trim() : 'Untitled Score';
  }

  /// File name stem for exports and Save (no extension).
  String get scoreFileStem {
    if (projectPath != null) return p.basenameWithoutExtension(projectPath!);
    if (documentPath != null) return p.basenameWithoutExtension(documentPath!);
    final t = (createdScore?.title ?? '').trim().replaceAll(RegExp(r'[\\/:*?"<>|]+'), '-');
    return t.isEmpty ? 'Untitled Score' : t;
  }

  /// Page operations are possible (a score is open, nothing is running and
  /// no Performance Evaluation holds the score).
  bool get canManagePages => _engine != null && hasDocument && !running && !autoRecognition.active && !evaluationLocked;

  /// Why page operations are not possible now (null: they are).
  String? get pageOperationBlockedReason {
    if (_engine == null) return 'The engine is not available.';
    if (!hasDocument) return 'Open or create a score first.';
    if (running || autoRecognition.active) return 'Wait for the recognition to finish (or stop it).';
    if (evaluationLocked) return 'Stop the Performance Evaluation first.';
    return null;
  }

  /// The page Add Blank Page and the page actions refer to: in the digital
  /// score, the page whose music the shown rendered page begins with;
  /// otherwise the current scanned page.
  int get pageActionTarget {
    if (preview.mode == ScoreMode.digital && preview.result != null) {
      final source = sourcePageOfRendered(preview.page);
      if (source != null) return source;
    }
    return currentPage.clamp(0, math.max(0, pageCount - 1));
  }

  /// The score page whose music rendered page [renderedPage] (1-based)
  /// begins with, or null when unknown.
  int? sourcePageOfRendered(int renderedPage) {
    final r = preview.result;
    if (r == null) return null;
    int? best;
    for (final slot in staffSlotsOf(r, renderedPage)) {
      best = best == null ? slot.sourcePage : math.min(best, slot.sourcePage);
    }
    return best?.clamp(0, math.max(0, pageCount - 1));
  }

  /// Settings a new page gets by default: those of the page it follows (or
  /// of the nearest page created here), else the created score's.
  BlankPageSettings blankPageDefaults(int nearPage) {
    final fallback = createdScore?.page ?? BlankPageSettings.defaults;
    return scorePages.inheritedSettings(nearPage, fallback);
  }

  // --- new score -------------------------------------------------------------------

  /// New Score: a score of blank pages built directly in the engine (no image
  /// and no recognition), shown as the digital score in Edit mode.
  Future<bool> createBlankScore(NewScoreSettings settings) async {
    final e = _engine;
    if (e == null) return false;
    final problem = settings.validate();
    if (problem != null) {
      lastError = problem;
      notifyListeners();
      return false;
    }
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
      final r = e.pages({'op': 'new_score', 'page': settings.page.toJson(), 'pages': 1});
      _resetDocumentState();
      createdScore = settings;
      _readPageList(r);
      currentPage = 0;
      for (var i = 0; i < pageCount; i++) {
        _pages[i] = _readPage(i);
      }
      projectPath = null;
      dirty = false;
      _applyScoreRenderConfig();
      addLog(
        LogLevel.info,
        'app',
        'New score "${settings.title.trim()}" (${settings.page.staffType.label}, '
            '${settings.page.systems} systems × ${settings.page.measures} measures)',
      );
      _drainEngineLog();
      opening = false;
      // The digital score in Edit mode, directly: no recognition.
      preview.setMode(ScoreMode.digital);
      _autoRevealed = true;
      setScoreInteractionMode(ScoreInteractionMode.edit);
      notifyListeners();
      await generatePreview();
      return true;
    } on EngineException catch (ex) {
      lastError = 'Cannot create the score: ${ex.message}';
      addLog(LogLevel.error, 'app', lastError!);
      opening = false;
      notifyListeners();
      return false;
    }
  }

  /// Request keys of the exported MusicXML file. A created piano score is
  /// one part with two staves (treble and bass, a brace) as notation
  /// programs expect; the digital score renders the same music.
  Map<String, dynamic> get musicXmlExportOptions {
    final c = createdScore;
    if (c == null) return const {};
    final piano = scorePages.pages.isNotEmpty &&
        scorePages.pages.every((pg) => pg.blank && pg.settings?.staffType == StaffType.grandStaff);
    return {
      if (c.title.trim().isNotEmpty) 'title': c.title.trim(),
      if (c.composer.trim().isNotEmpty) 'composer': c.composer.trim(),
      if (piano) ...{'staff_group': 'brace', 'merge_parts': true},
      'instrument_name': scorePages.inheritedSettings(0, c.page).instrument,
    };
  }

  /// Title, composer, instrument and paper of a created score in the render
  /// request (an imported document gets the defaults back).
  void _applyScoreRenderConfig() {
    final c = createdScore;
    if (c == null) {
      if (preview.config.composer != null || preview.config.instrumentName != null || preview.config.pageWidth != 2100) {
        preview.setConfig(preview.config.withScore());
      }
      return;
    }
    final page = scorePages.inheritedSettings(0, c.page);
    preview.setConfig(
      preview.config.withScore(
        title: c.title.trim(),
        composer: c.composer.trim().isEmpty ? null : c.composer.trim(),
        instrumentName: page.instrument,
        pageWidth: (page.widthMm * 10).round(),
        pageHeight: (page.heightMm * 10).round(),
      ),
    );
  }

  /// Title and composer of a created score (File › Score Properties).
  void setScoreProperties({required String title, required String composer}) {
    final c = createdScore;
    if (c == null) return;
    createdScore = c.copyWith(title: title.trim().isEmpty ? c.title : title.trim(), composer: composer.trim());
    dirty = true;
    _applyScoreRenderConfig();
    _scheduleScoreRegeneration();
    notifyListeners();
  }

  void _readPageList(Map<String, dynamic> json) {
    final e = _engine!;
    scorePages = ScorePages.fromJson(json);
    documentInfo = e.json(0, JsonKind.document);
    pageCount = e.pageCount;
  }

  /// Reads the page list after open (imported document).
  void _refreshPageList() {
    final e = _engine;
    if (e == null) return;
    try {
      scorePages = ScorePages.fromJson(e.pages({'op': 'list'}));
    } on EngineException {
      scorePages = ScorePages.empty;
    }
  }

  // --- page operations -------------------------------------------------------------

  /// Add Blank Page at [position] relative to [current] (default: the page
  /// in view). [settings] default to the neighbouring page's.
  Future<bool> addBlankPage(BlankPagePosition position, {BlankPageSettings? settings, int? current, bool inherit = true}) async {
    final at = current ?? pageActionTarget;
    final index = position.indexFor(at, pageCount);
    final page = settings ?? blankPageDefaults(position == BlankPagePosition.before ? at : (index - 1).clamp(0, pageCount - 1));
    final problem = page.validate();
    if (problem != null) {
      _feedback(problem, error: true);
      notifyListeners();
      return false;
    }
    return _pageOperation({
      'op': 'insert_blank',
      'index': index,
      'page': {...page.toJson(), 'inherit': inherit},
    });
  }

  Future<bool> duplicatePage([int? index]) => _pageOperation({'op': 'duplicate', 'index': index ?? pageActionTarget});

  /// Delete Page: the caller confirms first when [pageHasContent].
  Future<bool> deletePage([int? index]) =>
      _pageOperation({'op': 'delete', 'index': index ?? pageActionTarget, 'confirm': true});

  /// Move Page Up (delta -1) / Down (+1).
  Future<bool> movePage(int delta, [int? index]) {
    final from = index ?? pageActionTarget;
    return _pageOperation({'op': 'move', 'from': from, 'to': (from + delta).clamp(0, pageCount - 1)});
  }

  bool canMovePage(int delta, [int? index]) {
    final from = index ?? pageActionTarget;
    final to = from + delta;
    return canManagePages && to >= 0 && to < pageCount;
  }

  bool get canDeletePage => canManagePages && pageCount > 1;

  /// Notes, rests or annotations on page [index]: deleting it needs a
  /// confirmation.
  ({int events, int annotations}) pageContent(int index) {
    // The engine's current count (notes may have been edited since the
    // last page operation).
    _refreshPageList();
    final events = scorePages.at(index)?.events ?? 0;
    final digital = isCreatedScore;
    final count = annotations.items.where((a) {
      if (a.anchor == AnchorKind.page && a.document == 'digital') return digital && a.page - 1 == index;
      final keyPage = a.anchor == AnchorKind.measure ? layoutKeyPage(a.anchorId) : null;
      return (keyPage ?? a.page) == index;
    }).length;
    return (events: events, annotations: count);
  }

  bool pageHasContent(int index) {
    final c = pageContent(index);
    return c.events > 0 || c.annotations > 0;
  }

  Future<bool> _pageOperation(Map<String, dynamic> request) async {
    final e = _engine;
    final blocked = pageOperationBlockedReason;
    if (e == null || blocked != null) {
      _feedback(blocked ?? 'The engine is not available.', error: true);
      notifyListeners();
      return false;
    }
    final before = scorePages.uids;
    try {
      final r = e.pages(request);
      _applyPageResult(r, before);
      final label = r['label'] as String? ?? '';
      if (label.isNotEmpty) {
        scoreEditor.history.push(PageHistoryEntry(label));
        _feedback(label == 'Add Blank Page' ? 'Blank page added as page ${currentPage + 1}.' : '$label: page ${currentPage + 1}.');
      }
      notifyListeners();
      return true;
    } on EngineException catch (ex) {
      _feedback(ex.message, error: true);
      notifyListeners();
      return false;
    }
  }

  /// Undo / redo of a page operation (from the score history).
  void _undoRedoPageOperation(PageHistoryEntry entry, {required bool undo}) {
    final e = _engine;
    if (e == null) return;
    final before = scorePages.uids;
    try {
      final r = e.pages({'op': undo ? 'undo' : 'redo'});
      _applyPageResult(r, before);
      _feedback('${undo ? 'Undone' : 'Redone'}: ${entry.label}');
    } on EngineException catch (ex) {
      _feedback(ex.message, error: true);
    }
    notifyListeners();
  }

  /// Brings the application's per-page state in line with the engine's new
  /// page order: results, caches, annotations, layout directives, history.
  void _applyPageResult(Map<String, dynamic> json, List<int> beforeUids) {
    final e = _engine!;
    final next = ScorePages.fromJson(json);
    final remap = PageRemap(beforeUids, next.uids);
    final oldPages = Map<int, PageRecognition>.of(_pages);
    final oldErrors = Map<int, String>.of(lastRunErrors);
    _readPageList(json);
    // Results: saved (restored) results move with their page; the others
    // are read again from the engine.
    _pages.clear();
    lastRunErrors.clear();
    final inverse = <int, int>{};
    for (var i = 0; i < beforeUids.length; i++) {
      final to = remap[i];
      if (to != null) inverse[to] = i;
    }
    for (var j = 0; j < pageCount; j++) {
      final from = inverse[j];
      final old = from == null ? null : oldPages[from];
      if (old != null && old.restored && e.stageState(j, Stage.duration) != StageState.completed) {
        _pages[j] = old;
      } else {
        _pages[j] = _readPage(j);
      }
      if (from != null && oldErrors[from] != null) lastRunErrors[j] = oldErrors[from]!;
    }
    // Index-keyed caches start again.
    // Above every earlier revision, so no later state repeats an earlier key.
    _pageSerial = math.max(_pageSerial, _pageRevision.values.fold(0, math.max)) + 1;
    _pageRevision
      ..clear()
      ..addAll({for (var j = 0; j < pageCount; j++) j: _pageSerial});
    _overlayRevision.clear();
    _correctionInfo.clear();
    for (var j = 0; j < pageCount; j++) {
      _loadCorrectionInfo(j);
    }
    thumbnails.clear();
    _thumbnailRequested.clear();
    _images.clear();
    _staffLines.clear();
    _staffLinesRevision = null;
    _musicEventsKey = null;
    selection.clear();
    selectedMeasure = null;
    selectedSignature = null;
    hovered = null;
    scoreEditor.cancelDrag();
    scoreEditor.cancelPaste();
    scoreEditor.setLayoutMeasure(null);

    // Annotations and layout keys follow their pages; those of removed pages
    // are kept aside (by page id) and come back if the removal is undone.
    int? map(int old) => remap[old];
    final digital = isCreatedScore;
    final removedAnnotations = annotations.remapPages(
      (a) => remapAnnotationPage(a, map, digitalPagesFollow: digital),
    );
    for (final a in removedAnnotations) {
      final oldPage = a.anchor == AnchorKind.page && a.document == 'digital'
          ? a.page - 1
          : (a.anchor == AnchorKind.measure ? layoutKeyPage(a.anchorId) : null) ?? a.page;
      if (oldPage >= 0 && oldPage < beforeUids.length) {
        (_detachedAnnotations[beforeUids[oldPage]] ??= []).add(a);
      }
    }
    final layout = scoreLayout;
    final moved = remapLayoutKeys(ScoreLayoutConfigData(layout.breaks, layout.systemOverrides), map);
    for (final entry in moved.detached.entries) {
      if (entry.key < beforeUids.length) _detachedLayout[beforeUids[entry.key]] = entry.value;
    }
    var breaks = [...moved.config.breaks];
    var overrides = {...moved.config.overrides};
    for (final added in remap.added.entries) {
      final uid = added.key, index = added.value;
      final back = _detachedAnnotations.remove(uid);
      if (back != null) {
        annotations.restoreRemoved([
          for (final a in back)
            a.anchor == AnchorKind.page && a.document == 'digital'
                ? a.copyWith(page: index + 1)
                : remapAnnotationPage(a, (_) => index, digitalPagesFollow: false)!,
        ]);
      }
      final l = _detachedLayout.remove(uid);
      if (l != null) {
        breaks.addAll(l.breaks.map((k) => layoutKeyOnPage(k, index)));
        overrides.addAll({for (final o in l.overrides.entries) layoutKeyOnPage(o.key, index): o.value});
      }
    }
    final newLayout = layout.copyWith(breaks: breaks, systemOverrides: overrides);
    if (newLayout.breaks.length != layout.breaks.length ||
        !listEquals(newLayout.breaks, layout.breaks) ||
        !mapEquals(newLayout.systemOverrides, layout.systemOverrides)) {
      preview.setConfig(preview.config.copyWith(layout: newLayout));
    }
    scoreEditor.history.mapEntries((entry) {
      if (entry is! LayoutHistoryEntry) return entry;
      ScoreLayoutConfig re(ScoreLayoutConfig c) {
        final m = remapLayoutKeys(ScoreLayoutConfigData(c.breaks, c.systemOverrides), map);
        return c.copyWith(breaks: m.config.breaks, systemOverrides: m.config.overrides);
      }
      return LayoutHistoryEntry(re(entry.before), re(entry.after), entry.label);
    });

    currentPage = next.focus >= 0 ? next.focus.clamp(0, pageCount - 1) : currentPage.clamp(0, pageCount - 1);
    if (isCreatedScore) _applyScoreRenderConfig();
    dirty = true;
    _drainEngineLog();
    // The digital score follows: the page brought into view is shown once
    // the regeneration ends (a created score has one rendered page per page).
    _pendingDigitalPage = isCreatedScore ? currentPage + 1 : null;
    if (preview.result != null) {
      _scheduleScoreRegeneration();
    } else if (isCreatedScore) {
      unawaited(generatePreview());
    }
  }

  /// Engine page index of a page id (null: the page no longer exists).
  int? pageIndexOfUid(int uid) {
    final i = scorePages.uids.indexOf(uid);
    return i < 0 ? null : i;
  }

  int? pageUidAt(int index) => scorePages.at(index)?.uid;
}
