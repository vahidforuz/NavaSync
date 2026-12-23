part of 'app_state.dart';

/// Step 16.6: musical editing from the digital score. Every edit is a
/// request to the engine (one undoable correction transaction, persisted
/// with the project's corrections and kept across reruns); the digital score
/// is then regenerated from the corrected data. Nothing edits SVG, MusicXML
/// or image pixels.
extension MusicEditOps on AppState {
  /// Whether the current page can be edited musically (Step 16 completed).
  bool get canEditMusic =>
      _engine != null &&
      hasDocument &&
      !running &&
      !evaluationLocked &&
      current?.state(Stage.duration) == StageState.completed;

  /// Notes and rests of the current page as the engine lists them (cached
  /// per recognition revision).
  List<EditableEvent> get musicEvents {
    final e = _engine;
    if (e == null || !canEditMusic) return const [];
    final key = '$currentPage|$recognitionRevision';
    if (_musicEventsKey == key && _musicEvents != null) return _musicEvents!;
    try {
      final events =
          parseMusicEvents(e.musicEdit(currentPage, MusicEditRequests.list()))
            ..sort((a, b) {
              final m = a.measureIndex.compareTo(b.measureIndex);
              if (m != 0) return m;
              final s = a.staffIndex.compareTo(b.staffIndex);
              return s != 0 ? s : a.order.compareTo(b.order);
            });
      _musicEvents = events;
    } on EngineException catch (ex) {
      addLog(LogLevel.warning, 'music-edit', ex.message);
      _musicEvents = const [];
    }
    _musicEventsKey = key;
    return _musicEvents!;
  }

  EditableEvent? musicEvent(String id) {
    for (final e in musicEvents) {
      if (e.id == id) return e;
    }
    return null;
  }

  /// Selected notes and rests (the selection is shared with the page view).
  List<EditableEvent> get selectedMusicEvents => [
    for (final e in musicEvents)
      if (selection.contains(e.id)) e,
  ];

  /// Staff geometry of rendered page [renderedPage] with the native staff
  /// and measure each rendered staff shows.
  List<StaffSlot> staffSlots(int renderedPage) =>
      staffSlotsOf(preview.result, renderedPage);

  /// The rendered staff slot of a rendered event (for drag geometry).
  StaffSlot? slotOfEntry(RenderMapEntry e) {
    final b = e.box;
    if (b == null) return null;
    final cx = b.x + b.width / 2, cy = b.y + b.height / 2;
    for (final s in staffSlots(e.renderedPage)) {
      if (s.staffIndex == e.staffIndex &&
          s.measureId == e.measureId &&
          s.containsX(cx)) {
        return s;
      }
    }
    return slotAt(
      staffSlots(e.renderedPage),
      e.renderedPage,
      cx,
      cy,
      reach: 12,
    );
  }

  // --- selection from the digital score ----------------------------------------

  /// Click on a rendered event: plain, Ctrl (toggle) or Shift (range).
  void clickScoreEvent(String id, {bool toggle = false, bool range = false}) {
    final ordered = [for (final e in musicEvents) e.id];
    final next = ScoreSelection.click(
      selection,
      id,
      ordered,
      toggle: toggle,
      range: range,
      anchor: scoreEditor.anchor,
    );
    if (!range) scoreEditor.anchor = id;
    if (next.length == 1 && !toggle && !range) {
      select(id);
    } else {
      selectMany(next);
    }
  }

  void selectAllMusicEvents() =>
      selectMany([for (final e in musicEvents) e.id]);

  // --- edits ---------------------------------------------------------------------

  /// Checks a request without changing anything: null when it would be
  /// accepted, else the engine's reason.
  String? validateMusicEdit(Map<String, dynamic> request) {
    final e = _engine;
    if (e == null || !canEditMusic) {
      return 'Musical editing needs Step 16 (Duration) on this page.';
    }
    try {
      e.musicEdit(currentPage, MusicEditRequests.validateOnly(request));
      return null;
    } on EngineException catch (ex) {
      return ex.message;
    }
  }

  /// Applies one musical edit (one undo step). Returns the result, or null
  /// when refused (the reason is shown; nothing changed).
  MusicEditResult? musicEdit(Map<String, dynamic> request) {
    final e = _engine;
    if (e == null || !canEditMusic || correctionBusy) {
      _feedback(
        'Musical editing needs Step 16 (Duration) on this page and no running recognition.',
        error: true,
      );
      notifyListeners();
      return null;
    }
    final page = currentPage;
    try {
      final result = MusicEditResult.fromJson(e.musicEdit(page, request));
      _afterCorrection(page);
      _musicEventsKey = null;
      if (result.created.isNotEmpty) {
        selection
          ..clear()
          ..addAll(result.created);
      } else {
        selection.removeWhere((id) => result.deleted.contains(id));
      }
      _feedback(
        result.warnings.isEmpty
            ? result.label
            : '${result.label} — ${result.warnings.join('; ')}',
      );
      if (result.clipboard != null) scoreEditor.setClipboard(result.clipboard!);
      scoreEditor.history.push(MusicHistoryEntry(result.label, page: page, pageUid: pageUidAt(page)));
      _scheduleScoreRegeneration();
      return result;
    } on EngineException catch (ex) {
      _feedback(ex.message, error: true);
      return null;
    } finally {
      notifyListeners();
    }
  }

  /// Undo / redo of the page's last correction, then regeneration.
  void undoMusicEdit() {
    if (scoreEditor.history.nextUndo is PageHistoryEntry && !canManagePages) {
      _feedback(pageOperationBlockedReason ?? 'Page changes cannot be undone now.', error: true);
      notifyListeners();
      return;
    }
    final entry = scoreEditor.history.undo();
    if (entry is LayoutHistoryEntry) {
      _applyLayout(entry.before);
      _feedback('Undone: ${entry.label}');
      notifyListeners();
      return;
    }
    if (entry is PageHistoryEntry) {
      _undoRedoPageOperation(entry, undo: true);
      return;
    }
    if (entry is MusicHistoryEntry) {
      final page = _historyPage(entry);
      if (page != currentPage) goToPage(page);
    }
    undoCorrection();
    _musicEventsKey = null;
    _scheduleScoreRegeneration();
  }

  /// Score Undo / Redo are possible: the page's edit history, or a page
  /// operation or layout change next in the score history.
  bool get canUndoScore {
    final next = scoreEditor.history.nextUndo;
    if (next is PageHistoryEntry) return canManagePages;
    return next is LayoutHistoryEntry || corrections.canUndo;
  }

  /// The next score Undo / Redo is a page operation (offered in every
  /// mode, also when the page in view cannot be edited).
  bool get pageUndoNext => scoreEditor.history.nextUndo is PageHistoryEntry && canManagePages;
  bool get pageRedoNext => scoreEditor.history.nextRedo is PageHistoryEntry && canManagePages;

  bool get canRedoScore {
    final next = scoreEditor.history.nextRedo;
    if (next is PageHistoryEntry) return canManagePages;
    return next is LayoutHistoryEntry || corrections.canRedo;
  }

  /// The page an edit was made on, wherever page operations moved it.
  int _historyPage(MusicHistoryEntry entry) {
    final uid = entry.pageUid;
    return (uid == null ? null : pageIndexOfUid(uid)) ?? entry.page;
  }

  void redoMusicEdit() {
    if (scoreEditor.history.nextRedo is PageHistoryEntry && !canManagePages) {
      _feedback(pageOperationBlockedReason ?? 'Page changes cannot be redone now.', error: true);
      notifyListeners();
      return;
    }
    final entry = scoreEditor.history.redo();
    if (entry is LayoutHistoryEntry) {
      _applyLayout(entry.after);
      _feedback('Redone: ${entry.label}');
      notifyListeners();
      return;
    }
    if (entry is PageHistoryEntry) {
      _undoRedoPageOperation(entry, undo: false);
      return;
    }
    if (entry is MusicHistoryEntry) {
      final page = _historyPage(entry);
      if (page != currentPage) goToPage(page);
    }
    redoCorrection();
    _musicEventsKey = null;
    _scheduleScoreRegeneration();
  }

  // --- Step 16.7: clipboard ------------------------------------------------------

  /// Copies the selected notes and rests (structured data; no history entry).
  /// [append] adds them to the clipboard (e.g. from another scanned page).
  bool copySelection({bool append = false}) {
    final e = _engine;
    final ids = _selectedIds;
    if (e == null || !canEditMusic || ids.isEmpty) {
      _feedback('Select notes or rests to copy.', error: true);
      notifyListeners();
      return false;
    }
    try {
      final clip = MusicClipboard.fromJson(
        e.musicEdit(currentPage, ClipboardOps.copy(ids)),
      );
      if (clip == null) {
        throw EngineException(0, 'the engine returned no clipboard');
      }
      scoreEditor.setClipboard(clip, append: append);
      _feedback(
        '${append ? 'Added to the clipboard' : 'Copied'}: ${clip.summary}'
        '${append ? ' (clipboard: ${scoreEditor.clipboard!.summary})' : ''}.',
      );
      return true;
    } on EngineException catch (ex) {
      _feedback(ex.message, error: true);
      return false;
    } finally {
      notifyListeners();
    }
  }

  /// Cut: the clipboard is created first, then the events are deleted (one
  /// undo step).
  MusicEditResult? cutSelection() =>
      _selectedIds.isEmpty ? null : musicEdit(ClipboardOps.cut(_selectedIds));

  /// Duplicate: independent copies right after the selected passage.
  MusicEditResult? duplicateSelection() => _selectedIds.isEmpty
      ? null
      : musicEdit(ClipboardOps.duplicate(_selectedIds));

  /// The paste request for a destination click at x in [slot].
  Map<String, dynamic>? pasteRequestAt(
    StaffSlot slot,
    double x, {
    ({String step, int octave, int alter})? atPitch,
    bool validateOnly = false,
  }) {
    final clip = scoreEditor.clipboard;
    if (clip == null) return null;
    final r = preview.result;
    final xs = <(String, double)>[
      for (final e in r?.score.entries ?? const <RenderMapEntry>[])
        if (e.renderedPage == slot.renderedPage &&
            e.sourcePageIndex == slot.sourcePage &&
            e.staffIndex == slot.staffIndex &&
            e.measureId == slot.measureId &&
            e.box != null)
          (e.sourceSymbolId, e.box!.x + e.box!.width / 2),
    ];
    final a = insertionAnchor(xs, x);
    return clip.pasteRequest(
      mode: PasteMode.insert,
      staff: slot.staffIndex,
      measureId: slot.measureId,
      after: a.after,
      before: a.before,
      position: a.after == null && a.before == null ? 'start' : null,
      atPitch: atPitch,
      validateOnly: validateOnly,
    );
  }

  /// Checks a destination without changing anything (null: valid).
  String? validatePasteAt(StaffSlot slot, double x) {
    final e = _engine;
    if (e == null || slot.sourcePage != currentPage) return null;
    final req = pasteRequestAt(
      slot,
      x,
      atPitch: scoreEditor.pasteAtPitch,
      validateOnly: true,
    );
    if (req == null) return 'The clipboard is empty.';
    try {
      e.musicEdit(currentPage, req);
      return null;
    } on EngineException catch (ex) {
      return ex.message;
    }
  }

  /// Paste Insert at a destination (one undo step); selects the new events.
  MusicEditResult? pasteAt(
    StaffSlot slot,
    double x, {
    ({String step, int octave, int alter})? atPitch,
  }) {
    if (slot.sourcePage != currentPage) goToPage(slot.sourcePage);
    final req = pasteRequestAt(
      slot,
      x,
      atPitch: atPitch ?? scoreEditor.pasteAtPitch,
    );
    scoreEditor.cancelPaste();
    if (req == null) return null;
    return musicEdit(req);
  }

  /// Paste Replace: the selected events are replaced by the clipboard (one
  /// undo step). [validateOnly] checks first.
  MusicEditResult? pasteReplaceSelection({bool validateOnly = false}) {
    final clip = scoreEditor.clipboard;
    if (clip == null || _selectedIds.isEmpty) {
      _feedback(
        'Select the notes or rests to replace, then paste.',
        error: true,
      );
      notifyListeners();
      return null;
    }
    return musicEdit(
      clip.pasteRequest(
        mode: PasteMode.replace,
        replace: _selectedIds,
        validateOnly: validateOnly,
      ),
    );
  }

  /// Ctrl+V / Paste button: Insert mode starts choosing a destination;
  /// Replace mode replaces the selection.
  void pasteCommand() {
    if (!scoreEditor.canPaste) {
      _feedback(
        'The clipboard is empty: copy notes or rests first.',
        error: true,
      );
      notifyListeners();
      return;
    }
    if (scoreEditor.pasteMode == PasteMode.replace) {
      pasteReplaceSelection();
    } else {
      scoreEditor.startPastePlacement();
    }
  }

  ScoreLayoutConfig get scoreLayout => preview.config.layout;

  void _applyLayout(ScoreLayoutConfig config) {
    preview.setConfig(preview.config.copyWith(layout: config));
    dirty = true;
    if (preview.result != null && !preview.busy) unawaited(generatePreview());
    if (preview.busy) _scheduleScoreRegeneration();
  }

  /// Presentation settings only; no native musical event is changed.
  bool setScoreLayout(ScoreLayoutConfig config, String label) {
    final problem = config.validate();
    if (problem != null) {
      _feedback(problem, error: true);
      notifyListeners();
      return false;
    }
    final before = scoreLayout;
    if (before == config) return true;
    scoreEditor.history.push(LayoutHistoryEntry(before, config, label));
    _applyLayout(config);
    _feedback('$label (layout only; the music is unchanged).');
    notifyListeners();
    return true;
  }

  List<List<String>> get renderedSystemKeys {
    final result = preview.result;
    if (result == null) return const [];
    final byColumn = <int, String>{};
    final number = RegExp(r'-m(\d+)$');
    for (final measure in result.export?.measures ?? const <PreviewMeasure>[]) {
      final column = number.firstMatch(measure.musicXmlId);
      if (column == null ||
          measure.pageIndex == null ||
          measure.measureId == null) {
        continue;
      }
      byColumn.putIfAbsent(
        int.parse(column.group(1)!),
        () => measureLayoutKey(measure.pageIndex!, measure.measureId!),
      );
    }
    return [
      for (final system in result.score.layout.systems)
        [for (final column in system.measures) ?byColumn[column]],
    ];
  }

  void startSystemAtLayoutMeasure() {
    final key = scoreEditor.layoutMeasure;
    if (key != null) {
      setScoreLayout(
        scoreLayout.withBreak(key),
        'Start a new system at the selected measure',
      );
    }
  }

  void removeBreakAtLayoutMeasure() {
    final key = scoreEditor.layoutMeasure;
    if (key != null) {
      setScoreLayout(scoreLayout.withoutBreak(key), 'Remove the system break');
    }
  }

  void moveLayoutMeasureToNextSystem() {
    final key = scoreEditor.layoutMeasure;
    if (key != null) {
      setScoreLayout(
        scoreLayout.moveToNextSystem(key, renderedSystemKeys),
        'Move the measure to the next system',
      );
    }
  }

  void moveLayoutMeasureToPreviousSystem() {
    final key = scoreEditor.layoutMeasure;
    if (key != null) {
      setScoreLayout(
        scoreLayout.moveToPreviousSystem(key, renderedSystemKeys),
        'Move the measure to the previous system',
      );
    }
  }

  /// Debounced regeneration after an edit; a render that finishes after a
  /// newer edit is outdated and is replaced by the next one.
  void _scheduleScoreRegeneration() {
    if (preview.result == null) return;
    _previewDebounce?.cancel();
    _previewDebounce = Timer(const Duration(milliseconds: 300), () {
      if (_disposed) return;
      if (preview.busy || running) {
        _scheduleScoreRegeneration();
      } else if (preview.outdated ||
          preview.settingsChanged ||
          preview.result?.sourceRevision != recognitionRevision) {
        unawaited(generatePreview());
      }
    });
  }

  List<String> get _selectedIds => [for (final e in selectedMusicEvents) e.id];
  List<String> get _selectedNoteIds => [
    for (final e in selectedMusicEvents)
      if (e.isNote) e.id,
  ];

  bool get hasMusicSelection => selectedMusicEvents.isNotEmpty;
  bool get hasNoteSelection => _selectedNoteIds.isNotEmpty;

  MusicEditResult? deleteSelectedEvents() => _selectedIds.isEmpty
      ? null
      : musicEdit(MusicEditRequests.delete(_selectedIds));

  MusicEditResult? moveSelectedDiatonic(int steps) => _selectedNoteIds.isEmpty
      ? null
      : musicEdit(
          MusicEditRequests.moveDiatonic(
            _selectedNoteIds,
            steps,
            keepAccidental: scoreEditor.keepAccidentalOnMove,
          ),
        );

  MusicEditResult? moveSelectedSemitones(int semitones) =>
      _selectedNoteIds.isEmpty
      ? null
      : musicEdit(MusicEditRequests.moveSemitones(_selectedNoteIds, semitones));

  MusicEditResult? moveSelectedOctaves(int octaves) => _selectedNoteIds.isEmpty
      ? null
      : musicEdit(MusicEditRequests.moveOctaves(_selectedNoteIds, octaves));

  MusicEditResult? setSelectedAccidental(AccidentalChoice a) =>
      _selectedNoteIds.isEmpty
      ? null
      : musicEdit(MusicEditRequests.setAccidental(_selectedNoteIds, a));

  MusicEditResult? setSelectedPitch(
    String step,
    int octave,
    AccidentalChoice a,
  ) => _selectedNoteIds.isEmpty
      ? null
      : musicEdit(
          MusicEditRequests.setPitch(_selectedNoteIds, step, octave, a),
        );

  MusicEditResult? setSelectedDuration({
    String? type,
    int? dots,
    int? tupletActual,
    int? tupletNormal,
    bool clearTuplet = false,
  }) => _selectedIds.isEmpty
      ? null
      : musicEdit(
          MusicEditRequests.setDuration(
            _selectedIds,
            type: type,
            dots: dots,
            tupletActual: tupletActual,
            tupletNormal: tupletNormal,
            clearTuplet: clearTuplet,
          ),
        );

  MusicEditResult? verifySelectedEvents() => _selectedIds.isEmpty
      ? null
      : musicEdit(MusicEditRequests.verify(_selectedIds));

  /// Restores the automatic reading of recognised events (inserted events
  /// have none and are skipped).
  MusicEditResult? restoreSelectedEvents() {
    final ids = [
      for (final e in selectedMusicEvents)
        if (e.provenance != EventProvenance.inserted) e.id,
    ];
    if (ids.isEmpty) {
      _feedback(
        'Inserted events have no automatic recognition to restore.',
        error: true,
      );
      notifyListeners();
      return null;
    }
    return musicEdit(MusicEditRequests.restore(ids));
  }

  /// Converts the single selected note to a rest, or rest to a note at the
  /// middle line (the pitch is then edited by dragging or the pitch editor).
  MusicEditResult? convertSelectedEvent() {
    final sel = selectedMusicEvents;
    if (sel.length != 1) {
      _feedback('Select one note or rest to convert it.', error: true);
      notifyListeners();
      return null;
    }
    final e = sel.single;
    return e.isNote
        ? musicEdit(MusicEditRequests.replaceWithRest(e.id))
        : musicEdit(MusicEditRequests.replaceWithNote(e.id, position: 4));
  }

  /// Replaces the single selected event with the current tool settings
  /// (note at [position], or a rest when [rest]).
  MusicEditResult? replaceSelectedEvent({
    required bool rest,
    int position = 4,
  }) {
    final sel = selectedMusicEvents;
    if (sel.length != 1) {
      _feedback('Select one note or rest to replace it.', error: true);
      notifyListeners();
      return null;
    }
    final ed = scoreEditor;
    final e = sel.single;
    return rest
        ? musicEdit(
            MusicEditRequests.replaceWithRest(
              e.id,
              type: ed.durationType,
              dots: ed.dots,
            ),
          )
        : musicEdit(
            MusicEditRequests.replaceWithNote(
              e.id,
              position: e.isNote ? (e.position ?? position) : position,
              type: ed.durationType,
              dots: ed.dots,
              accidental: ed.accidental,
            ),
          );
  }

  MusicEditResult? resetMusicEdits() =>
      musicEdit(MusicEditRequests.resetEdits());

  /// Insert tools: a note (or rest) at rendered x in [slot], at staff
  /// [position], ordered after the event left of x.
  MusicEditResult? insertAt(
    StaffSlot slot,
    double x,
    int position, {
    required bool rest,
  }) {
    if (slot.sourcePage != currentPage) goToPage(slot.sourcePage);
    final r = preview.result;
    final xs = <(String, double)>[
      for (final e in r?.score.entries ?? const <RenderMapEntry>[])
        if (e.renderedPage == slot.renderedPage &&
            e.sourcePageIndex == slot.sourcePage &&
            e.staffIndex == slot.staffIndex &&
            e.measureId == slot.measureId &&
            e.box != null)
          (e.sourceSymbolId, e.box!.x + e.box!.width / 2),
    ];
    final a = insertionAnchor(xs, x);
    final ed = scoreEditor;
    return musicEdit(
      rest
          ? MusicEditRequests.insertRest(
              staff: slot.staffIndex,
              measureId: slot.measureId,
              type: ed.durationType,
              dots: ed.dots,
              fullMeasure: ed.fullMeasureRest,
              after: a.after,
              before: a.before,
              voice: ed.voice,
            )
          : MusicEditRequests.insertNote(
              staff: slot.staffIndex,
              measureId: slot.measureId,
              position: position,
              type: ed.durationType,
              dots: ed.dots,
              accidental: ed.accidental,
              after: a.after,
              before: a.before,
              voice: ed.voice,
            ),
    );
  }

  // --- Step 17: chords and voices ------------------------------------------------

  /// The note the Add Note to Chord tool builds on: the single selected note,
  /// or any member when one whole chord is selected.
  EditableEvent? get chordAnchor {
    final sel = selectedMusicEvents.where((e) => e.isNote).toList();
    if (sel.isEmpty) return null;
    if (sel.length == 1) return sel.single;
    final chord = sel.first.chordId;
    return chord != null && sel.every((e) => e.chordId == chord)
        ? sel.first
        : null;
  }

  /// Adds a note at [position] on [slot] to the chord of [chordAnchor].
  MusicEditResult? addNoteToChordAt(StaffSlot slot, int position) {
    final a = chordAnchor;
    if (a == null) {
      _feedback(
        'Select one note (or one chord) first, then click the pitch to add.',
        error: true,
      );
      notifyListeners();
      return null;
    }
    if (slot.sourcePage != currentPage ||
        slot.staffIndex != a.staffIndex ||
        slot.measureId != a.measureId) {
      _feedback(
        'Click on the staff and measure of the selected note to add to its chord.',
        error: true,
      );
      notifyListeners();
      return null;
    }
    return musicEdit(
      MusicEditRequests.addToChord(
        a.id,
        position,
        accidental: scoreEditor.accidental,
      ),
    );
  }

  /// Extends the selection to whole chords.
  void selectChordOfSelection() {
    final ids = expandToChords(selection, musicEvents);
    if (ids.isEmpty) return;
    selectMany(ids);
  }

  /// Selects every note and rest of [voice] (the toolbar's voice when null)
  /// on this page, or in the measure of the selection when [measureOnly].
  void selectVoice(int voice, {bool measureOnly = false}) {
    final first = selectedMusicEvents.firstOrNull;
    final ids = eventsOfVoice(
      musicEvents,
      voice,
      staff: measureOnly ? first?.staffIndex : null,
      measureId: measureOnly ? first?.measureId : null,
    );
    if (ids.isEmpty) {
      _feedback(
        'No notes or rests in voice $voice${measureOnly ? ' in this measure' : ' on this page'}.',
      );
      notifyListeners();
      return;
    }
    selectMany(ids);
  }

  /// Makes one chord of the selected notes.
  MusicEditResult? createChordFromSelection() {
    final problem = chordProblem(selectedMusicEvents);
    if (problem != null) {
      _feedback(problem, error: true);
      notifyListeners();
      return null;
    }
    return musicEdit(MusicEditRequests.makeChord(selection));
  }

  /// Takes the selected chord notes out of their chord (into [voice] if given).
  MusicEditResult? separateSelectedFromChord({int? voice}) {
    final ids = [
      for (final e in selectedMusicEvents)
        if (e.isChord) e.id,
    ];
    if (ids.isEmpty) {
      _feedback('Select notes that belong to a chord.', error: true);
      notifyListeners();
      return null;
    }
    return musicEdit(MusicEditRequests.separateFromChord(ids, voice: voice));
  }

  /// Moves the selection (whole chords) to [voice]; null: automatic voice.
  MusicEditResult? moveSelectedToVoice(int? voice) {
    if (selection.isEmpty) return null;
    final keep = [...selection];
    final r = musicEdit(MusicEditRequests.setVoice(selection, voice));
    if (r != null) selectMany(keep);
    return r;
  }

  /// Voice colours in the digital score (an editing aid; exports stay black).
  void setShowVoiceColors(bool v) {
    scoreEditor.setShowVoiceColors(v);
    preview.setConfig(preview.config.copyWith(colorVoices: v));
    _scheduleScoreRegeneration();
  }

  // --- Step 16.9: inserted staff lines -------------------------------------------

  /// Scanned pages whose musical data can be edited (Step 16 completed).
  List<int> get musicPages => [
    for (var i = 0; i < pageCount; i++)
      if (page(i)?.state(Stage.duration) == StageState.completed) i,
  ];

  /// The staff lines of scanned page [page] in score order (cached per
  /// recognition revision).
  List<StaffLineSystem> staffLinesOf(int page) {
    final e = _engine;
    if (e == null || !hasDocument || running) return const [];
    if (this.page(page)?.state(Stage.duration) != StageState.completed) {
      return const [];
    }
    if (_staffLinesRevision != recognitionRevision) {
      _staffLines.clear();
      _staffLinesRevision = recognitionRevision;
    }
    return _staffLines.putIfAbsent(page, () {
      try {
        return parseStaffLines(e.musicEdit(page, StaffLineRequests.list()));
      } on EngineException catch (ex) {
        addLog(LogLevel.warning, 'staff-lines', ex.message);
        return const [];
      }
    });
  }

  /// The staff line of the selected measure (the measure last clicked or
  /// right-clicked in the digital score), with its scanned page.
  ({int page, StaffLineSystem line})? get selectedStaffLine {
    final key = scoreEditor.layoutMeasure;
    if (key == null) return null;
    final m = RegExp(r'^p(\d+):(.+)$').firstMatch(key);
    if (m == null) return null;
    final page = int.parse(m.group(1)!);
    final line = staffLineOfMeasure(staffLinesOf(page), m.group(2)!);
    return line == null ? null : (page: page, line: line);
  }

  /// The scanned page receiving lines inserted at [position]: the first or
  /// last page with musical data, or the selected line's page.
  int? staffLinePage(StaffLinePosition position) {
    if (position.needsAnchor) return selectedStaffLine?.page;
    final pages = musicPages;
    if (pages.isEmpty) return null;
    return position == StaffLinePosition.start ? pages.first : pages.last;
  }

  /// Applies a staff line request on scanned page [page] (one undo step).
  MusicEditResult? staffLineEdit(int page, Map<String, dynamic> request) {
    if (page != currentPage) goToPage(page);
    if (page != currentPage) return null;
    final result = musicEdit(request);
    if (result != null) {
      _staffLines.remove(page);
      // The created ids are staff lines, not notes or rests.
      selection.removeWhere(
        (id) => result.created.contains(id) || result.changed.contains(id),
      );
    }
    return result;
  }

  /// Inserts new staff lines at [position] (the selected line for above /
  /// below) with [settings].
  MusicEditResult? insertStaffLines(
    StaffLinePosition position,
    StaffLineSettings settings,
  ) {
    final problem = settings.validate();
    final page = staffLinePage(position);
    if (problem != null || page == null) {
      _feedback(
        problem ??
            (position.needsAnchor
                ? 'Select a staff line first: click a measure of the digital score.'
                : 'Inserting staff lines needs Step 16 (Duration) on a page.'),
        error: true,
      );
      notifyListeners();
      return null;
    }
    final anchor = position.needsAnchor ? selectedStaffLine?.line : null;
    return staffLineEdit(page, settings.request(position, anchor: anchor));
  }

  /// Deletes an inserted staff line; [confirm] when it holds notes or rests.
  MusicEditResult? deleteStaffLine(
    int page,
    StaffLineSystem line, {
    bool confirm = false,
  }) {
    if (!line.inserted || line.id == null) {
      _feedback(
        'Staff lines of the scanned page come from the image and cannot be deleted.',
        error: true,
      );
      notifyListeners();
      return null;
    }
    return staffLineEdit(
      page,
      StaffLineRequests.delete(line.id!, confirm: confirm),
    );
  }

  /// Sets the number of measures of an inserted line ([confirm]: removing
  /// measures that hold notes or rests).
  MusicEditResult? setStaffLineMeasures(
    int page,
    StaffLineSystem line,
    int measures, {
    bool confirm = false,
  }) => line.id == null
      ? null
      : staffLineEdit(
          page,
          StaffLineRequests.setMeasures(line.id!, measures, confirm: confirm),
        );

  /// Changes clef, key or time of an inserted line.
  MusicEditResult? setStaffLineContext(
    int page,
    StaffLineSystem line, {
    List<String?>? clefs,
    int? fifths,
    StaffLineTime? time,
    Set<String> inherit = const {},
  }) => line.id == null
      ? null
      : staffLineEdit(
          page,
          StaffLineRequests.setContext(
            line.id!,
            clefs: clefs,
            fifths: fifths,
            time: time,
            inherit: inherit,
          ),
        );

  /// Why [request] on scanned page [page] would be refused (null: it
  /// would be accepted), without changing anything; used to ask for a
  /// confirmation before removing content.
  String? checkStaffLineEdit(int page, Map<String, dynamic> request) {
    final e = _engine;
    if (e == null) return 'No document is open.';
    try {
      e.musicEdit(page, {...request, 'validate_only': true});
      return null;
    } on EngineException catch (ex) {
      return ex.message;
    }
  }

  /// Commits a drag: one transaction for every dragged note.
  MusicEditResult? commitDrag(DragProposal p) {
    final result = musicEdit(
      MusicEditRequests.moveDiatonic(
        p.ids,
        p.steps,
        keepAccidental: scoreEditor.keepAccidentalOnMove,
      ),
    );
    scoreEditor.committed();
    return result;
  }
}

/// Staff slots of [renderedPage] of a render [r] (the digital score on
/// screen, or a Step 21.5 export render): where each scanned staff-measure
/// was drawn.
List<StaffSlot> staffSlotsOf(PreviewResult? r, int renderedPage) {
  final scene = r?.scene(renderedPage);
  final measures = r?.export?.measures ?? const <PreviewMeasure>[];
  if (scene == null || measures.isEmpty) return const [];
  // A measure of several parts is one SVG group with the first part's id:
  // the staff's place in it selects the part (grand staff, ensembles).
  final index = RenderedMeasureIndex(measures);
  return [
    for (final g in scene.staffRegions)
      if (index.of(g.measureId, g.ordinal) case final m?)
        StaffSlot(
          lineYs: g.lineYs,
          left: g.left,
          right: g.right,
          renderedPage: renderedPage,
          sourcePage: m.pageIndex!,
          staffIndex: m.staffIndex!,
          measureId: m.measureId!,
          musicXmlMeasureId: m.musicXmlId,
        ),
  ];
}
