part of 'app_state.dart';

/// Step 16.5.3 / 16.5.4: the digital score preview and its links to the
/// recognition (selection both ways, outdating after corrections). The
/// engine's corrected recognition stays authoritative; MusicXML and SVG are
/// regenerated from it, never edited.
extension PreviewOps on AppState {
  /// Identifies the recognition state: changes with every engine result
  /// (stage runs, restores) and every correction, undo and redo.
  String get recognitionRevision {
    String part(Map<int, int> m) => (m.keys.toList()..sort()).map((k) => '$k:${m[k]}').join(',');
    return 'd$_documentSerial|p${part(_pageRevision)}|o${part(_overlayRevision)}';
  }

  /// Scope of a render: every page whose Step 16 completed (-1), or the
  /// current page.
  int get previewScope => preview.allPages ? -1 : currentPage;

  /// Whether any page in scope has Step 16 results (the button is enabled
  /// then, also when some durations or contexts are unresolved).
  bool get canGeneratePreview {
    if (!hasDocument || _engine == null || running || preview.busy) return false;
    return _previewPages().any((i) => _pages[i]?.state(Stage.duration) == StageState.completed);
  }

  Iterable<int> _previewPages() => preview.allPages ? Iterable<int>.generate(pageCount) : [currentPage];

  RecognitionCounts _recognitionCounts() {
    var notes = 0, rests = 0, unresolvedPitch = 0, unresolvedDuration = 0, withDurations = 0;
    var resolvedPitch = 0, ambiguousPitch = 0, resolvedDuration = 0, exportable = 0;
    for (final i in _previewPages()) {
      final pr = _pages[i];
      if (pr == null) continue;
      if (pr.state(Stage.duration) == StageState.completed) withDurations++;
      for (final n in pr.pitch?.notes ?? const <InterpretedNote>[]) {
        notes++;
        if (n.status == PitchStatus.unresolved) unresolvedPitch++;
        if (n.status == PitchStatus.resolved) resolvedPitch++;
        if (n.status == PitchStatus.ambiguous) ambiguousPitch++;
        final d = n.duration;
        if (d != null && (d.status == DurationStatus.unresolved || d.status == DurationStatus.unsupported)) {
          unresolvedDuration++;
        }
        if (d?.status == DurationStatus.resolved) resolvedDuration++;
        // The exporter's draft rule: a pitch, and a duration that is resolved
        // or ambiguous (unresolved and unsupported ones are omitted).
        if (n.status != PitchStatus.unresolved &&
            (d?.status == DurationStatus.resolved || d?.status == DurationStatus.ambiguous)) {
          exportable++;
        }
      }
      for (final r in pr.duration?.rests ?? const <InterpretedRest>[]) {
        rests++;
        final d = r.duration;
        if (d != null && (d.status == DurationStatus.unresolved || d.status == DurationStatus.unsupported)) {
          unresolvedDuration++;
        }
      }
    }
    return RecognitionCounts(
      notes: notes,
      rests: rests,
      unresolvedPitches: unresolvedPitch,
      unresolvedDurations: unresolvedDuration,
      pagesWithDurations: withDurations,
      resolvedPitches: resolvedPitch,
      ambiguousPitches: ambiguousPitch,
      resolvedDurations: resolvedDuration,
      exportableNotes: exportable,
    );
  }

  /// Generate Digital Score / Regenerate: MusicXML (draft by default) from the
  /// latest corrected data, rendered offline on a worker isolate.
  Future<bool> generatePreview() async {
    final e = _engine;
    if (e == null || !hasDocument) return false;
    _previewDebounce?.cancel();
    final scope = previewScope;
    final ok = await preview.generate(
      documentKey: '$_documentSerial',
      revision: recognitionRevision,
      scope: scope,
      counts: _recognitionCounts(),
      exportMusicXml: e.previewMusicXmlAsync,
      render: e.renderPreviewAsync,
    );
    final d = preview.result?.diagnostics;
    if (ok && d != null) {
      addLog(d.hasWarnings ? LogLevel.warning : LogLevel.info, 'preview',
          'Digital score: ${d.renderedNotes} notes and ${d.renderedRests} rests on ${d.renderedPages} page(s); '
          '${d.omittedNotes + d.omittedRests} omitted, ${d.provisionalMeasures} provisional staff-measures');
    } else if (!ok && preview.status == PreviewStatus.failed) {
      addLog(LogLevel.error, 'preview', 'Digital score failed: ${preview.error}');
    }
    return ok;
  }

  /// Called on every state change: outdates the preview after corrections or
  /// reruns, and regenerates it (debounced) when automatic regeneration is on.
  void _previewCheck() {
    if (preview.result == null) return;
    preview.recognitionChanged(recognitionRevision);
    if (preview.autoRegenerate && preview.outdated && !running && !preview.busy) {
      _previewDebounce?.cancel();
      _previewDebounce = Timer(const Duration(milliseconds: 900), () {
        if (!_disposed && preview.outdated && !running) unawaited(generatePreview());
      });
    }
  }

  /// A rendered note or rest was clicked: select its recognised symbol on its
  /// scanned page (the inspector shows its pitch and duration and the
  /// correction tools apply to it).
  void selectRenderedEvent(RenderMapEntry? entry) {
    if (entry == null) {
      clearSelection();
      return;
    }
    _selectSourceSymbol(entry.sourcePageIndex, entry.sourceSymbolId);
  }

  /// Shows an omitted note or rest on its scanned page, for correction.
  void selectOmittedEvent(PreviewOmission o) => _selectSourceSymbol(o.pageIndex, omissionSourceSymbol(o));

  void _selectSourceSymbol(int page, String symbolId) {
    if (symbolId.isEmpty) return;
    if (page != currentPage) goToPage(page);
    final sym = _pages[currentPage]?.symbol(symbolId);
    if (sym == null) {
      correctionMessage = 'The recognised symbol $symbolId no longer exists; regenerate the digital score.';
      notifyListeners();
      return;
    }
    select(symbolId);
    inspectorRequests++;
    if (preview.mode == ScoreMode.sideBySide || preview.mode == ScoreMode.recognition) {
      centerOn(sym.boundsIn(primaryView.space));
    }
  }

  /// Rendered events of the selected recognised symbols (for highlighting).
  List<RenderMapEntry> get renderedSelection {
    final r = preview.result;
    if (r == null || selection.isEmpty) return const [];
    return [
      for (final id in selection)
        for (final e in r.score.bySourceSymbol(currentPage, id))
          if (e.isMapped) e,
    ];
  }

  /// Writes the MusicXML, SVG pages and render artifacts of the current
  /// scope into [directory] (derived files; recognition is not changed).
  Future<String?> exportDigitalScore(String directory) async {
    final e = _engine;
    if (e == null) return 'No engine';
    try {
      await e.exportRenderedPreviewAsync(previewScope, directory, preview.config.toRequest());
      addLog(LogLevel.info, 'preview', 'Digital score exported to $directory');
      return null;
    } on EngineException catch (ex) {
      addLog(LogLevel.error, 'preview', 'Digital score export failed: ${ex.message}');
      return ex.message;
    }
  }

  /// MusicXML only (preview_score.musicxml, source map and export report).
  Future<String?> exportMusicXmlOnly(String directory) async {
    final e = _engine;
    if (e == null) return 'No engine';
    try {
      e.exportPreview(previewScope, directory, policy: preview.config.policy);
      addLog(LogLevel.info, 'preview', 'MusicXML exported to $directory');
      return null;
    } on EngineException catch (ex) {
      return ex.message;
    }
  }
}
