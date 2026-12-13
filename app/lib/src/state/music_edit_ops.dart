part of 'app_state.dart';

/// Step 16.6: musical editing from the digital score. Every edit is a
/// request to the engine (one undoable correction transaction, persisted
/// with the project's corrections and kept across reruns); the digital score
/// is then regenerated from the corrected data. Nothing edits SVG, MusicXML
/// or image pixels.
extension MusicEditOps on AppState {
  /// Whether the current page can be edited musically (Step 16 completed).
  bool get canEditMusic =>
      _engine != null && hasDocument && !running && current?.state(Stage.duration) == StageState.completed;

  /// Notes and rests of the current page as the engine lists them (cached
  /// per recognition revision).
  List<EditableEvent> get musicEvents {
    final e = _engine;
    if (e == null || !canEditMusic) return const [];
    final key = '$currentPage|$recognitionRevision';
    if (_musicEventsKey == key && _musicEvents != null) return _musicEvents!;
    try {
      final events = parseMusicEvents(e.musicEdit(currentPage, MusicEditRequests.list()))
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
          if (selection.contains(e.id)) e
      ];

  /// Staff geometry of rendered page [renderedPage] with the native staff
  /// and measure each rendered staff shows.
  List<StaffSlot> staffSlots(int renderedPage) {
    final r = preview.result;
    final scene = r?.scene(renderedPage);
    final measures = r?.export?.measures ?? const <PreviewMeasure>[];
    if (scene == null || measures.isEmpty) return const [];
    final parts = <String>[];
    for (final m in measures) {
      if (!parts.contains(m.part)) parts.add(m.part);
    }
    final byKey = <String, PreviewMeasure>{
      for (final m in measures)
        if (!m.padding && m.pageIndex != null && m.staffIndex != null && m.measureId != null) '${m.part}#${m.number}': m
    };
    final number = RegExp(r'-m(\d+)$');
    return [
      for (final g in scene.staffRegions)
        if (number.firstMatch(g.measureId) case final mm?)
          if (g.ordinal < parts.length)
            if (byKey['${parts[g.ordinal]}#${mm.group(1)}'] case final m?)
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

  /// The rendered staff slot of a rendered event (for drag geometry).
  StaffSlot? slotOfEntry(RenderMapEntry e) {
    final b = e.box;
    if (b == null) return null;
    final cx = b.x + b.width / 2, cy = b.y + b.height / 2;
    for (final s in staffSlots(e.renderedPage)) {
      if (s.staffIndex == e.staffIndex && s.measureId == e.measureId && s.containsX(cx)) return s;
    }
    return slotAt(staffSlots(e.renderedPage), e.renderedPage, cx, cy, reach: 12);
  }

  // --- selection from the digital score ----------------------------------------

  /// Click on a rendered event: plain, Ctrl (toggle) or Shift (range).
  void clickScoreEvent(String id, {bool toggle = false, bool range = false}) {
    final ordered = [for (final e in musicEvents) e.id];
    final next = ScoreSelection.click(selection, id, ordered,
        toggle: toggle, range: range, anchor: scoreEditor.anchor);
    if (!range) scoreEditor.anchor = id;
    if (next.length == 1 && !toggle && !range) {
      select(id);
    } else {
      selectMany(next);
    }
  }

  void selectAllMusicEvents() => selectMany([for (final e in musicEvents) e.id]);

  // --- edits ---------------------------------------------------------------------

  /// Checks a request without changing anything: null when it would be
  /// accepted, else the engine's reason.
  String? validateMusicEdit(Map<String, dynamic> request) {
    final e = _engine;
    if (e == null || !canEditMusic) return 'Musical editing needs Step 16 (Duration) on this page.';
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
      _feedback('Musical editing needs Step 16 (Duration) on this page and no running recognition.', error: true);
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
      _feedback(result.warnings.isEmpty ? result.label : '${result.label} — ${result.warnings.join('; ')}');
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
    undoCorrection();
    _musicEventsKey = null;
    _scheduleScoreRegeneration();
  }

  void redoMusicEdit() {
    redoCorrection();
    _musicEventsKey = null;
    _scheduleScoreRegeneration();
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
      } else if (preview.outdated || preview.result?.sourceRevision != recognitionRevision) {
        unawaited(generatePreview());
      }
    });
  }

  List<String> get _selectedIds => [for (final e in selectedMusicEvents) e.id];
  List<String> get _selectedNoteIds => [for (final e in selectedMusicEvents) if (e.isNote) e.id];

  bool get hasMusicSelection => selectedMusicEvents.isNotEmpty;
  bool get hasNoteSelection => _selectedNoteIds.isNotEmpty;

  MusicEditResult? deleteSelectedEvents() =>
      _selectedIds.isEmpty ? null : musicEdit(MusicEditRequests.delete(_selectedIds));

  MusicEditResult? moveSelectedDiatonic(int steps) => _selectedNoteIds.isEmpty
      ? null
      : musicEdit(MusicEditRequests.moveDiatonic(_selectedNoteIds, steps,
          keepAccidental: scoreEditor.keepAccidentalOnMove));

  MusicEditResult? moveSelectedSemitones(int semitones) =>
      _selectedNoteIds.isEmpty ? null : musicEdit(MusicEditRequests.moveSemitones(_selectedNoteIds, semitones));

  MusicEditResult? moveSelectedOctaves(int octaves) =>
      _selectedNoteIds.isEmpty ? null : musicEdit(MusicEditRequests.moveOctaves(_selectedNoteIds, octaves));

  MusicEditResult? setSelectedAccidental(AccidentalChoice a) =>
      _selectedNoteIds.isEmpty ? null : musicEdit(MusicEditRequests.setAccidental(_selectedNoteIds, a));

  MusicEditResult? setSelectedPitch(String step, int octave, AccidentalChoice a) =>
      _selectedNoteIds.isEmpty ? null : musicEdit(MusicEditRequests.setPitch(_selectedNoteIds, step, octave, a));

  MusicEditResult? setSelectedDuration({String? type, int? dots, int? tupletActual, int? tupletNormal, bool clearTuplet = false}) =>
      _selectedIds.isEmpty
          ? null
          : musicEdit(MusicEditRequests.setDuration(_selectedIds,
              type: type, dots: dots, tupletActual: tupletActual, tupletNormal: tupletNormal, clearTuplet: clearTuplet));

  MusicEditResult? verifySelectedEvents() =>
      _selectedIds.isEmpty ? null : musicEdit(MusicEditRequests.verify(_selectedIds));

  /// Restores the automatic reading of recognised events (inserted events
  /// have none and are skipped).
  MusicEditResult? restoreSelectedEvents() {
    final ids = [for (final e in selectedMusicEvents) if (e.provenance != EventProvenance.inserted) e.id];
    if (ids.isEmpty) {
      _feedback('Inserted events have no automatic recognition to restore.', error: true);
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
  MusicEditResult? replaceSelectedEvent({required bool rest, int position = 4}) {
    final sel = selectedMusicEvents;
    if (sel.length != 1) {
      _feedback('Select one note or rest to replace it.', error: true);
      notifyListeners();
      return null;
    }
    final ed = scoreEditor;
    final e = sel.single;
    return rest
        ? musicEdit(MusicEditRequests.replaceWithRest(e.id, type: ed.durationType, dots: ed.dots))
        : musicEdit(MusicEditRequests.replaceWithNote(e.id,
            position: e.isNote ? (e.position ?? position) : position,
            type: ed.durationType,
            dots: ed.dots,
            accidental: ed.accidental));
  }

  MusicEditResult? resetMusicEdits() => musicEdit(MusicEditRequests.resetEdits());

  /// Insert tools: a note (or rest) at rendered x in [slot], at staff
  /// [position], ordered after the event left of x.
  MusicEditResult? insertAt(StaffSlot slot, double x, int position, {required bool rest}) {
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
    return musicEdit(rest
        ? MusicEditRequests.insertRest(
            staff: slot.staffIndex,
            measureId: slot.measureId,
            type: ed.durationType,
            dots: ed.dots,
            fullMeasure: ed.fullMeasureRest,
            after: a.after,
            before: a.before)
        : MusicEditRequests.insertNote(
            staff: slot.staffIndex,
            measureId: slot.measureId,
            position: position,
            type: ed.durationType,
            dots: ed.dots,
            accidental: ed.accidental,
            after: a.after,
            before: a.before));
  }

  /// Commits a drag: one transaction for every dragged note.
  MusicEditResult? commitDrag(DragProposal p) {
    final result = musicEdit(MusicEditRequests.moveDiatonic(p.ids, p.steps,
        keepAccidental: scoreEditor.keepAccidentalOnMove));
    scoreEditor.committed();
    return result;
  }
}
