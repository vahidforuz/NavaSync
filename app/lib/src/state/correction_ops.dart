part of 'app_state.dart';

/// Manual correction operations. Every change goes to the C++ engine, which
/// owns the symbol model; the GUI then re-reads the page from the engine.
extension CorrectionOps on AppState {
  /// True when the current page's recognition results can be corrected: live
  /// engine results (not restored from a project) and no run in progress.
  bool get canCorrect {
    final e = _engine, pr = current;
    if (e == null || running || pr == null || pr.restored) return false;
    return Stage.values.any((st) => st.index >= Stage.noteheads.index && e.stageState(currentPage, st) == StageState.completed);
  }

  /// Why [canCorrect] is false, for the user.
  String? get cannotCorrectReason {
    if (!hasDocument) return 'Open a score first.';
    if (running) return 'Wait for the recognition run to finish.';
    if (current?.restored ?? false) {
      return 'Results restored from a project are read-only: run recognition on this page to edit them.';
    }
    if (!canCorrect) return 'Run recognition (at least noteheads) on this page first.';
    return null;
  }

  void _loadCorrectionInfo(int page) {
    final j = _engine?.tryJson(page, JsonKind.corrections);
    if (j == null) {
      _correctionInfo.remove(page);
    } else {
      _correctionInfo[page] = CorrectionInfo.fromJson(j);
    }
  }

  /// Re-reads a page after a correction: symbols, relationships and history.
  /// Page images stay cached; only engine-drawn recognition views reload.
  void _afterCorrection(int page) {
    _pages[page] = _readPage(page);
    _overlayRevision[page] = (_overlayRevision[page] ?? 0) + 1;
    _loadCorrectionInfo(page);
    selection.removeWhere((id) => _pages[page]?.symbol(id) == null);
    if (hovered != null && _pages[page]?.symbol(hovered!) == null) hovered = null;
  }

  void _feedback(String message, {bool error = false}) {
    correctionMessage = message;
    addLog(error ? LogLevel.warning : LogLevel.info, 'correction', message);
  }

  /// Applies one transaction. Returns the engine's edit result, or null when
  /// the engine refused it (the reason is shown and nothing changed).
  Map<String, dynamic>? applyCorrection(String label, List<Map<String, dynamic>> operations, {bool selectAdded = true}) {
    final e = _engine;
    if (e == null || !canCorrect) {
      _feedback(cannotCorrectReason ?? 'Corrections are not possible now.', error: true);
      notifyListeners();
      return null;
    }
    try {
      final r = e.edit(currentPage, {'label': label, 'operations': operations});
      _afterCorrection(currentPage);
      final added = [for (final id in (r['added'] as List<dynamic>? ?? const [])) id as String];
      if (selectAdded && added.isNotEmpty) {
        selection
          ..clear()
          ..addAll(added);
      }
      final warnings = (r['warnings'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>();
      _feedback(warnings.isEmpty ? '$label: done.' : '$label: done. ${warnings.first['message']}');
      notifyListeners();
      return r;
    } on EngineException catch (ex) {
      _feedback('$label refused: ${ex.message}', error: true);
      notifyListeners();
      return null;
    }
  }

  void undoCorrection() => _history(redo: false);
  void redoCorrection() => _history(redo: true);

  void _history({required bool redo}) {
    final e = _engine;
    if (e == null || running) return;
    try {
      final label = redo ? e.redo(currentPage) : e.undo(currentPage);
      _afterCorrection(currentPage);
      _feedback(redo ? 'Redone: $label' : 'Undone: $label');
    } on EngineException catch (ex) {
      _feedback(ex.message, error: true);
    }
    notifyListeners();
  }

  // --- adding symbols ----------------------------------------------------------

  /// Method A: single-click assisted notehead detection at [point] (in the
  /// coordinates of [space]). The proposal becomes the draft.
  Future<void> assistNotehead(Offset point, CoordinateSpace space) async {
    final e = _engine;
    if (e == null || !canCorrect || correctionBusy) return;
    correctionBusy = true;
    draft = null;
    _feedback('Looking for a notehead…');
    notifyListeners();
    try {
      final j = await e.assist(currentPage, {
        'action': 'notehead',
        'point': [point.dx, point.dy],
        'space': space == CoordinateSpace.original ? 'original' : 'processed',
      });
      draft = SymbolDraft.fromProposal(j);
      _feedback(draft!.message);
    } on EngineException catch (ex) {
      _feedback('Detection failed: ${ex.message}', error: true);
    } finally {
      correctionBusy = false;
      notifyListeners();
    }
  }

  /// Method B: a box drawn by the user. The engine associates the staff,
  /// looks for duplicates and (noteheads) estimates filled/hollow.
  Future<void> drawDraft(SymbolKind kind, Rect rect, CoordinateSpace space, {String subtype = ''}) async {
    if (!canCorrect || correctionBusy) return;
    final d = SymbolDraft(kind: kind, subtype: subtype, bounds: rect, method: 'manual');
    d.setBoundsFrom(rect, space, current?.geometry);
    draft = d;
    await refreshDraft(estimateSubtype: subtype.isEmpty);
  }

  /// Updates the draft's staff association and duplicates after it moved.
  Future<void> refreshDraft({bool estimateSubtype = false}) async {
    final e = _engine, d = draft;
    if (e == null || d == null) return;
    correctionBusy = true;
    notifyListeners();
    try {
      final j = await e.assist(currentPage, {
        'action': 'describe',
        'type': d.kind.engineName,
        'subtype': estimateSubtype ? '' : d.subtype,
        'bounds': _box(d.bounds),
        'space': 'processed',
      });
      if (!identical(draft, d)) return; // replaced meanwhile
      final p = SymbolDraft.fromProposal(j);
      d
        ..staffIndex = p.staffIndex
        ..staffAlternatives = p.staffAlternatives
        ..duplicates = p.duplicates
        ..error = null;
      if (estimateSubtype && p.subtype.isNotEmpty) d.subtype = p.subtype;
      if (d.subtype.isEmpty && d.subtypes.isNotEmpty) d.subtype = d.subtypes.first;
      if (d.method == 'manual') d.message = p.message;
    } on EngineException catch (ex) {
      d.error = ex.message;
    } finally {
      correctionBusy = false;
      notifyListeners();
    }
  }

  void updateDraft(void Function(SymbolDraft d) change) {
    final d = draft;
    if (d == null) return;
    change(d);
    d.error = null;
    notifyListeners();
  }

  void cancelDraft() {
    if (draft == null) return;
    draft = null;
    correctionMessage = null;
    notifyListeners();
  }

  /// Adds the draft to the engine's model (Method C: no detection is
  /// required). Returns the new symbol's id.
  String? confirmDraft() {
    final d = draft;
    if (d == null) return null;
    final label = 'Add ${d.kind.label.toLowerCase()}';
    final r = applyCorrection(label, [
      {
        'op': 'add',
        'type': d.kind.engineName,
        'subtype': d.subtype,
        'bounds': _box(d.bounds),
        'space': 'processed',
        'staff_index': d.staffIndex,
        'allow_duplicate': d.allowDuplicate,
        if (d.attributes.isNotEmpty) 'attributes': d.attributes,
      }
    ]);
    if (r == null) {
      d.error = correctionMessage;
      notifyListeners();
      return null;
    }
    draft = null;
    final id = (r['added'] as List<dynamic>).first as String;
    _feedback('Added $id.');
    notifyListeners();
    return id;
  }

  /// Gives up the draft and selects the existing symbol it duplicates.
  void useExistingInstead(String id) {
    draft = null;
    select(id);
    _feedback('Selected the existing $id instead.');
    notifyListeners();
  }
}

Map<String, double> _box(Rect r) => {
      'x': r.left.roundToDouble(),
      'y': r.top.roundToDouble(),
      'width': r.width.roundToDouble(),
      'height': r.height.roundToDouble(),
    };
