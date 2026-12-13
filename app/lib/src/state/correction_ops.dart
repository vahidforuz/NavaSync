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
      return 'Results restored from a project are read-only: reprocess this page to edit them '
          '(your corrections are kept).';
    }
    if (!canCorrect) return 'Run recognition (at least noteheads) on this page first.';
    return null;
  }

  /// Processes the current page again from [from] (all stages by default).
  /// Manual corrections are kept: the engine reconciles them with the new
  /// automatic result; what it could not place reliably is listed for review.
  Future<bool> reprocessKeepingCorrections({Stage from = Stage.import}) async {
    final e = _engine;
    if (e == null || running || !hasDocument) return false;
    final page = currentPage;
    regionResult = null;
    draft = null;
    try {
      e.invalidate(page, from);
    } on EngineException catch (ex) {
      correctionMessage = 'Cannot reprocess: ${ex.message}';
      notifyListeners();
      return false;
    }
    final ok = await runStages(RunPlan([page], Stage.last, RunMode.upTo,
        'Reprocess page ${page + 1} from ${from.label}, keeping corrections'));
    _overlayRevision[page] = (_overlayRevision[page] ?? 0) + 1;
    _loadCorrectionInfo(page);
    final info = _correctionInfo[page] ?? CorrectionInfo.empty;
    correctionMessage = !ok
        ? 'Reprocessing did not finish; corrections are kept and applied when recognition completes.'
        : info.review.isEmpty
            ? 'Page reprocessed; corrections kept.'
            : 'Page reprocessed; corrections kept. ${info.review.length} to review (see Validation).';
    addLog(LogLevel.info, 'correction', correctionMessage!);
    notifyListeners();
    return ok;
  }

  /// Drops every manual correction of the current page (not undoable; the
  /// GUI asks for confirmation first).
  bool discardCorrections() {
    final e = _engine;
    if (e == null || running || !hasDocument) return false;
    final page = currentPage;
    try {
      e.discardCorrections(page);
    } on EngineException catch (ex) {
      correctionMessage = 'Cannot discard corrections: ${ex.message}';
      notifyListeners();
      return false;
    }
    regionResult = null;
    draft = null;
    selection.clear();
    if (current?.restored ?? false) {
      // The saved symbols include the corrections: show nothing stale.
      _pages.remove(page);
      addLog(LogLevel.warning, 'correction',
          'Page ${page + 1}: corrections discarded; run recognition to see the automatic result');
    }
    dirty = true;
    _afterCorrection(page);
    correctionMessage = 'All corrections of page ${page + 1} discarded.';
    addLog(LogLevel.info, 'correction', correctionMessage!);
    notifyListeners();
    return true;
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
    // Musical context continues across pages (and measure numbers too).
    for (var j = page + 1; j < pageCount; j++) {
      _reloadMeasures(j);
    }
    _dropStaleSignatureSelection();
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

  // --- modifying, deleting and verifying ----------------------------------------

  /// Selected symbols of the current page.
  List<RecognizedSymbol> get selectedSymbols => [
        for (final id in selection)
          if (current?.symbol(id) case final RecognizedSymbol x) x
      ];

  String _describe(String verb, List<String> ids) =>
      ids.length == 1 ? '$verb ${ids.single}' : '$verb ${ids.length} symbols';

  /// Moves symbols by [delta] measured in [space] (each symbol's centre is
  /// moved in that space, then mapped to the processed page; sizes are kept).
  bool moveSymbols(Iterable<String> ids, Offset delta, CoordinateSpace space) {
    final pr = current;
    final g = pr?.geometry;
    if (pr == null || delta == Offset.zero) return false;
    final list = [for (final id in ids) if (pr.symbol(id) != null) id];
    if (list.isEmpty) return false;
    return applyCorrection(_describe('Move', list), [
          for (final id in list)
            () {
              final x = pr.symbol(id)!;
              final c = x.boundsIn(space).center + delta;
              final pc = g == null ? c : g.fromSpace(c, space);
              return {
                'op': 'update',
                'id': id,
                'bounds': _box(Rect.fromCenter(center: pc, width: x.bounds.width, height: x.bounds.height)),
                'space': 'processed',
              };
            }(),
        ], selectAdded: false) !=
        null;
  }

  /// Sets a symbol's box from a rectangle drawn in [space] (centre mapped,
  /// size kept, like every box drawn on the original page).
  bool setSymbolBounds(String id, Rect rect, CoordinateSpace space) {
    final g = current?.geometry;
    final c = g == null ? rect.center : g.fromSpace(rect.center, space);
    final r = Rect.fromCenter(center: c, width: rect.width.abs().clamp(1, 4000), height: rect.height.abs().clamp(1, 4000));
    return applyCorrection('Resize $id', [
          {'op': 'update', 'id': id, 'bounds': _box(r), 'space': 'processed'}
        ], selectAdded: false) !=
        null;
  }

  bool deleteSymbols(Iterable<String> ids) {
    final list = ids.toList();
    if (list.isEmpty) return false;
    final ok = applyCorrection(_describe('Delete', list), [
          for (final id in list) {'op': 'delete', 'id': id}
        ]) !=
        null;
    if (ok) selection.removeAll(list);
    notifyListeners();
    return ok;
  }

  bool setVerified(Iterable<String> ids, bool verified) {
    final list = ids.toList();
    if (list.isEmpty) return false;
    return applyCorrection(_describe(verified ? 'Verify' : 'Unverify', list), [
          for (final id in list) {'op': 'update', 'id': id, 'verified': verified}
        ], selectAdded: false) !=
        null;
  }

  bool changeClass(Iterable<String> ids, String subtype) {
    final list = ids.toList();
    if (list.isEmpty) return false;
    return applyCorrection(_describe('Reclassify', list), [
          for (final id in list) {'op': 'update', 'id': id, 'subtype': subtype}
        ], selectAdded: false) !=
        null;
  }

  /// Assigns symbols to staff [staff] (null: no staff).
  bool assignStaff(Iterable<String> ids, int? staff) {
    final list = ids.toList();
    if (list.isEmpty) return false;
    return applyCorrection(_describe('Assign staff to', list), [
          for (final id in list) {'op': 'update', 'id': id, 'staff_index': staff}
        ], selectAdded: false) !=
        null;
  }

  /// Automatic symbols that the user changed (they can be reset).
  bool canReset(RecognizedSymbol x) => !x.isManual && (x.userEdited || x.verified);

  bool resetToAutomatic(Iterable<String> ids) {
    final list = [for (final id in ids) if (current?.symbol(id) case final RecognizedSymbol x when canReset(x)) id];
    if (list.isEmpty) return false;
    return applyCorrection(_describe('Reset', list), [
          for (final id in list) {'op': 'reset', 'id': id}
        ], selectAdded: false) !=
        null;
  }

  /// Applies the inspector's edits of one symbol as one transaction.
  bool editSymbol(String id,
      {String? subtype, bool setStaff = false, int? staff, Rect? bounds, bool? verified, Map<String, double?>? attributes}) {
    return applyCorrection('Edit $id', [
          {
            'op': 'update',
            'id': id,
            'subtype': ?subtype,
            if (setStaff) 'staff_index': staff,
            if (bounds != null) 'bounds': _box(bounds),
            if (bounds != null) 'space': 'processed',
            'verified': ?verified,
            if (attributes != null && attributes.isNotEmpty) 'attributes': attributes,
          }
        ], selectAdded: false) !=
        null;
  }

  // --- relationships -----------------------------------------------------------

  /// Symbols with unresolved or ambiguous relationships (current page).
  Set<String> get unresolvedSymbols => corrections.unresolved;

  /// (from, to) of a relationship between [a] and [b]: noteheads, beams and
  /// flags point to stems; accidentals point to noteheads.
  (String, String) _relationOrder(String a, String b) {
    final ka = current?.symbol(a)?.kind, kb = current?.symbol(b)?.kind;
    if (ka == SymbolKind.stem) return (b, a);
    if (ka == SymbolKind.notehead && kb == SymbolKind.accidental) return (b, a);
    return (a, b);
  }

  /// Links two symbols (kind inferred by the engine). With [replace], a
  /// conflicting relationship (a flag's other stem, a notehead's other stem)
  /// is replaced.
  LinkOutcome linkSymbols(String a, String b, {bool replace = false}) {
    final (from, to) = _relationOrder(a, b);
    final r = applyCorrection('Link $from → $to', [
      {'op': 'relate', 'from': from, 'to': to, 'replace': replace}
    ], selectAdded: false);
    if (r != null) return LinkOutcome.done;
    return (correctionMessage ?? '').contains('conflict:') ? LinkOutcome.conflict : LinkOutcome.refused;
  }

  bool unlinkSymbols(String a, String b) =>
      applyCorrection('Unlink $a – $b', [
        {'op': 'unrelate', 'a': a, 'b': b}
      ], selectAdded: false) !=
      null;

  /// Keeps one ambiguous candidate of [from] (the others are removed).
  bool resolveRelationship(String from, String to, String kind) =>
      applyCorrection('Resolve $from → $to', [
        {'op': 'resolve', 'from': from, 'to': to, 'kind': kind}
      ], selectAdded: false) !=
      null;

  /// Link/Unlink tools: the first click picks the source, the second links
  /// (or unlinks) it with the clicked symbol.
  LinkOutcome? pickLinkEnd(String id, {required bool unlink}) {
    final source = linkSource;
    if (source == null || source == id) {
      linkSource = id;
      select(id);
      showCorrectionHint('${unlink ? 'Unlink' : 'Link'} $id with…: click the other symbol (Esc cancels).');
      return null;
    }
    linkSource = null;
    if (unlink) {
      return unlinkSymbols(source, id) ? LinkOutcome.done : LinkOutcome.refused;
    }
    _pendingLink = (source, id);
    return linkSymbols(source, id);
  }

  /// Confirms replacing after [pickLinkEnd] reported a conflict.
  bool replaceConflictingLink() {
    final p = _pendingLink;
    if (p == null) return false;
    return linkSymbols(p.$1, p.$2, replace: true) == LinkOutcome.done;
  }

  /// Fetches relationship suggestions for [id] from the engine.
  Future<void> suggestLinks(String id) async {
    final e = _engine;
    if (e == null || !canCorrect) return;
    try {
      linkSuggestions = LinkSuggestionsInfo.fromJson(await e.assist(currentPage, {'action': 'links', 'id': id}));
      _feedback(linkSuggestions!.links.isEmpty
          ? 'No relationship suggested for $id.'
          : '${linkSuggestions!.links.length} relationship(s) suggested for $id.');
    } on EngineException catch (ex) {
      linkSuggestions = null;
      _feedback(ex.message, error: true);
    }
    notifyListeners();
  }

  /// Creates a suggested relationship of [id].
  bool acceptSuggestion(String id, DraftLink l) {
    final ok = applyCorrection('Link ${l.newIsFrom ? id : l.other} → ${l.newIsFrom ? l.other : id}', [
          {'op': 'relate', 'from': l.newIsFrom ? id : l.other, 'to': l.newIsFrom ? l.other : id, 'kind': l.kind}
        ], selectAdded: false) !=
        null;
    if (ok) linkSuggestions?.links.remove(l);
    notifyListeners();
    return ok;
  }

  // --- region re-recognition ----------------------------------------------------

  void setRegionStage(String stage, bool on) {
    if (on) {
      regionStages.add(stage);
    } else {
      regionStages.remove(stage);
    }
    notifyListeners();
  }

  /// Runs the recognisers again on [rect] (drawn in [space]) with
  /// surrounding context; the detections become candidates to review.
  Future<void> recognizeRegion(Rect rect, CoordinateSpace space) async {
    final e = _engine;
    if (e == null || !canCorrect || correctionBusy) return;
    if (regionStages.isEmpty) {
      _feedback('Choose at least one kind of symbol to recognise.', error: true);
      notifyListeners();
      return;
    }
    correctionBusy = true;
    regionResult = null;
    draft = null;
    _feedback('Recognising the region…');
    notifyListeners();
    try {
      final j = await e.assist(currentPage, {
        'action': 'region',
        'bounds': _box(rect),
        'space': _space(space),
        'stages': regionStages.toList(),
      });
      final r = RegionCandidates.fromJson(j);
      regionResult = r;
      _feedback(r.candidates.isEmpty
          ? 'Nothing recognised in the region.'
          : '${r.candidates.length} candidate(s): ${r.newCount} new, ${r.candidates.length - r.newCount} matching existing symbols.');
    } on EngineException catch (ex) {
      _feedback('Re-recognition failed: ${ex.message}', error: true);
    } finally {
      correctionBusy = false;
      notifyListeners();
    }
  }

  void setCandidateAccepted(RegionCandidateInfo c, bool accepted) {
    if (c.isProtected && accepted) return;
    c.accepted = accepted;
    notifyListeners();
  }

  void acceptAllNewCandidates({bool accepted = true}) {
    for (final c in regionResult?.candidates ?? const <RegionCandidateInfo>[]) {
      c.accepted = accepted && c.duplicateOf == null; // explicit: also detections deleted before
    }
    notifyListeners();
  }

  /// Applies the accepted candidates as one transaction: new detections are
  /// added (automatic origin, recogniser confidence), accepted duplicates
  /// replace the existing symbol's geometry and class (same id), and the
  /// recognisers' relationships touching an added symbol are created.
  bool applyRegionCandidates() {
    final r = regionResult;
    if (r == null) return false;
    final ops = <Map<String, dynamic>>[];
    final placeholder = <String, String>{};
    for (final c in r.candidates) {
      if (!c.accepted || c.duplicateOf != null) continue;
      final x = c.symbol;
      placeholder[c.key] = '\$${ops.length}';
      ops.add({
        'op': 'add',
        'detected': true,
        'confidence': x.confidence,
        'type': x.kind.engineName,
        'subtype': x.subtype,
        'bounds': _box(x.bounds),
        'space': 'processed',
        'staff_index': x.staffIndex < 0 ? null : x.staffIndex,
        'allow_duplicate': true,
        'attributes': {
          for (final e in x.attributes.entries)
            if (!derivedAttributes.contains(e.key)) e.key: e.value,
        },
      });
    }
    var replaced = 0;
    for (final c in r.candidates) {
      if (!c.replaces || c.isProtected) continue;
      final x = c.symbol;
      ++replaced;
      ops.add({
        'op': 'update',
        'id': c.duplicateOf,
        'subtype': x.subtype,
        'bounds': _box(x.bounds),
        'space': 'processed',
        'staff_index': x.staffIndex < 0 ? null : x.staffIndex,
      });
    }
    String? end(String k) {
      if (placeholder[k] case final String p) return p;
      final c = r.byKey(k);
      if (c == null) return k; // an existing symbol
      return c.duplicateOf; // the existing symbol it duplicates (or dropped)
    }

    final added = placeholder.length;
    for (final (from, to, kind) in r.relationships) {
      final a = end(from), b = end(to);
      if (a == null || b == null || (!a.startsWith(r'$') && !b.startsWith(r'$'))) continue;
      ops.add({'op': 'relate', 'from': a, 'to': b, 'kind': kind});
    }
    if (added == 0 && replaced == 0) {
      _feedback('No candidate accepted: nothing changed.');
      regionResult = null;
      notifyListeners();
      return false;
    }
    final ok = applyCorrection(
            'Re-recognize region ($added added${replaced > 0 ? ', $replaced replaced' : ''})', ops) !=
        null;
    if (ok) regionResult = null;
    notifyListeners();
    return ok;
  }

  // --- history -------------------------------------------------------------------

  /// Undoes the [count] most recent transactions.
  void undoSteps(int count) {
    for (var i = 0; i < count && corrections.canUndo; i++) {
      undoCorrection();
    }
  }

  /// Asks the side panel to show the inspector (context menu "Edit").
  void showInspector() {
    inspectorRequests++;
    notifyListeners();
  }

  // --- adding symbols ----------------------------------------------------------

  /// Runs an assist request and makes its proposal the draft.
  Future<void> _propose(Map<String, dynamic> request, String busyMessage, {String? anchor}) async {
    final e = _engine;
    if (e == null || !canCorrect || correctionBusy) return;
    correctionBusy = true;
    draft = null;
    _feedback(busyMessage);
    notifyListeners();
    try {
      final j = await e.assist(currentPage, request);
      final d = SymbolDraft.fromProposal(j)..anchor = anchor;
      if (d.subtype.isEmpty && d.subtypes.isNotEmpty) d.subtype = d.subtypes.first;
      draft = d;
      _feedback(d.message);
    } on EngineException catch (ex) {
      _feedback(ex.message, error: true);
    } finally {
      correctionBusy = false;
      notifyListeners();
    }
  }

  static String _space(CoordinateSpace space) => space == CoordinateSpace.original ? 'original' : 'processed';
  static List<double> _pt(Offset p) => [p.dx, p.dy];

  /// Method A: single-click assisted notehead detection at [point] (in the
  /// coordinates of [space]). The proposal becomes the draft.
  Future<void> assistNotehead(Offset point, CoordinateSpace space) => _propose(
      {'action': 'notehead', 'point': _pt(point), 'space': _space(space)}, 'Looking for a notehead…');

  /// Single-click assisted accidental detection at [point]: the accidental
  /// recogniser runs on a window around it; the proposal (class, box, staff,
  /// suggested notehead) becomes the draft.
  Future<void> assistAccidental(Offset point, CoordinateSpace space) => _propose(
      {'action': 'accidental', 'point': _pt(point), 'space': _space(space)}, 'Looking for an accidental…');

  /// Assisted barline addition: a click at [a] (or a line [a]–[b] drawn
  /// along it). The barline recogniser runs on a window around it; the
  /// proposal (type, staves spanned, repeat dots) becomes the draft.
  Future<void> assistBarline(Offset a, Offset? b, CoordinateSpace space) => _propose({
        'action': 'barline',
        if (b == null) 'point': _pt(a) else ...{'from': _pt(a), 'to': _pt(b)},
        'space': _space(space),
      }, 'Looking for a barline…');

  /// Assisted ledger line addition: a click at [a] (or a line [a]–[b] drawn
  /// along it). The line snaps to the nearest ledger position of the staff
  /// and to the ink there; without ink it is a forced (manual) addition. The
  /// proposal (with the notehead that needs it) becomes the draft.
  Future<void> assistLedgerLine(Offset a, Offset? b, CoordinateSpace space) => _propose({
        'action': 'ledger_line',
        if (b == null) 'point': _pt(a) else ...{'from': _pt(a), 'to': _pt(b)},
        'space': _space(space),
      }, 'Looking for a ledger line…');

  /// Step 14 recalculation on the corrected symbols (one undoable step):
  /// with [redetect] the automatic ledger lines are detected again from the
  /// corrected noteheads (manual, edited or verified ones are kept, deleted
  /// ones stay deleted); otherwise only automatic associations are redone.
  Future<void> recalculateLedgerLines({bool redetect = true}) async {
    final e = _engine;
    if (e == null || !canCorrect || correctionBusy) return;
    correctionBusy = true;
    notifyListeners();
    final page = currentPage;
    try {
      final r = e.recalculateLedgerLines(page, redetect: redetect);
      final changed = r['edit'] != null;
      _afterCorrection(page);
      _feedback(changed
          ? 'Ledger lines recalculated: ${r['added'] ?? 0} detected, ${r['removed'] ?? 0} replaced, '
              '${r['related'] ?? 0} links added, ${r['unrelated'] ?? 0} removed'
              '${(r['suppressed'] ?? 0) > 0 ? ', ${r['suppressed']} deleted line(s) kept deleted' : ''}.'
          : 'Ledger lines are up to date.');
    } on EngineException catch (ex) {
      _feedback(ex.message, error: true);
    } finally {
      correctionBusy = false;
      notifyListeners();
    }
  }

  // --- step 15: pitch ---------------------------------------------------------

  /// Manual pitch correction of notehead [id] through the engine (one
  /// undoable transaction; the engine validates). [request] is "set" with
  /// step/octave/alter, "verify" or "clear".
  bool _pitchCorrection(String id, Map<String, dynamic> request, String done) {
    final e = _engine;
    if (e == null || !canCorrect || correctionBusy) return false;
    final page = currentPage;
    try {
      e.pitchCorrection(page, {'notehead': id, ...request});
      _afterCorrection(page);
      _feedback(done);
      return true;
    } on EngineException catch (ex) {
      _feedback(ex.message, error: true);
      return false;
    } finally {
      notifyListeners();
    }
  }

  /// Explicit pitch override (written pitch: [step] letter, [octave], [alter]
  /// −2..2). Kept through recalculation and reprocessing until cleared.
  bool setPitch(String id, String step, int octave, int alter) => _pitchCorrection(
      id,
      {'action': 'set', 'step': step, 'octave': octave, 'alter': alter},
      'Pitch of $id set to $step${alterationSymbol(alter)}$octave.');

  /// Confirms the current pitch of [id] as correct.
  bool verifyPitch(String id) => _pitchCorrection(id, {'action': 'verify'}, 'Pitch of $id verified.');

  /// Removes a manual override or verification: the automatic
  /// interpretation applies again.
  bool clearPitch(String id) =>
      _pitchCorrection(id, {'action': 'clear'}, 'Pitch of $id is automatic again.');

  /// Graphical correction (not an override): moves notehead [id] by [steps]
  /// staff positions (half interlines; positive is up). The pitch then
  /// follows from the new position.
  bool moveNoteheadPosition(String id, int steps) {
    final pr = current;
    final h = pr?.symbol(id);
    if (pr == null || h == null || steps == 0) return false;
    final staff = pr.pitch?.ofNotehead(id)?.staffIndex ?? h.staffIndex;
    final staves = pr.geometry?.staves ?? const [];
    final il = staff >= 0 && staff < staves.length && staves[staff].interline > 0
        ? staves[staff].interline
        : (pr.geometry?.globalInterline ?? h.bounds.height);
    final r = h.bounds.shift(Offset(0, -steps * il / 2));
    return applyCorrection('Move $id ${steps > 0 ? 'up' : 'down'} ${steps.abs()} position(s)', [
          {'op': 'update', 'id': id, 'bounds': _box(r), 'space': 'processed'}
        ], selectAdded: false) !=
        null;
  }

  /// Step 15 recalculation from the current corrected inputs (pitches are
  /// derived on every read; this refreshes the stage summary).
  void recalculatePitches() {
    final e = _engine;
    if (e == null || !hasDocument) return;
    final page = currentPage;
    try {
      final r = e.recalculatePitches(page);
      _afterCorrection(page);
      _feedback('Pitches recalculated: ${r['resolved'] ?? 0} resolved, ${r['ambiguous'] ?? 0} ambiguous, '
          '${r['unresolved'] ?? 0} unresolved, ${r['manual'] ?? 0} manual.');
    } on EngineException catch (ex) {
      _feedback(ex.message, error: true);
    } finally {
      notifyListeners();
    }
  }

  // --- step 16: duration ------------------------------------------------------

  /// Manual duration correction through the engine (one undoable
  /// transaction; the engine validates and computes the result).
  bool _durationCorrection(Map<String, dynamic> request, String done) {
    final e = _engine;
    if (e == null || !canCorrect || correctionBusy) return false;
    final page = currentPage;
    try {
      e.durationCorrection(page, request);
      _afterCorrection(page);
      _feedback(done);
      return true;
    } on EngineException catch (ex) {
      _feedback(ex.message, error: true);
      return false;
    } finally {
      notifyListeners();
    }
  }

  /// Explicit duration of notehead or rest [id]: engine note [type]
  /// ("quarter", "16th", ...), [dots] 0..3, optional tuplet
  /// [tupletActual]:[tupletNormal], [fullMeasure] / [multiMeasure] for rests.
  bool setDuration(String id, String type, int dots,
          {int? tupletActual, int? tupletNormal, bool fullMeasure = false, int multiMeasure = 0}) =>
      _durationCorrection({
        'symbol': id,
        'action': 'set',
        'type': type,
        'dots': dots,
        if (tupletActual != null && tupletNormal != null) 'tuplet': {'actual': tupletActual, 'normal': tupletNormal},
        if (fullMeasure) 'full_measure': true,
        if (multiMeasure >= 2) 'multi_measure': multiMeasure,
      }, 'Duration of $id set.');

  /// Confirms the current duration of [id].
  bool verifyDuration(String id) =>
      _durationCorrection({'symbol': id, 'action': 'verify'}, 'Duration of $id verified.');

  /// Removes a manual duration: the automatic interpretation applies again.
  bool clearDuration(String id) =>
      _durationCorrection({'symbol': id, 'action': 'clear'}, 'Duration of $id is automatic again.');

  /// Adds an augmentation dot after note or rest [id] (graphical correction).
  bool addAugmentationDot(String id) =>
      _durationCorrection({'symbol': id, 'action': 'add_dot'}, 'Augmentation dot added to $id.');

  /// Deletes augmentation dot [dot] (a "P.." id).
  bool deleteAugmentationDot(String dot) =>
      _durationCorrection({'dot': dot, 'action': 'delete_dot'}, 'Augmentation dot $dot deleted.');

  /// Links augmentation dot [dot] to note or rest [id] only.
  bool associateAugmentationDot(String dot, String id) => _durationCorrection(
      {'dot': dot, 'symbol': id, 'action': 'associate_dot'}, 'Augmentation dot $dot linked to $id.');

  /// Step 16 recalculation from the current corrected inputs.
  void recalculateDurations() {
    final e = _engine;
    if (e == null || !hasDocument) return;
    final page = currentPage;
    try {
      final r = e.recalculateDurations(page);
      _afterCorrection(page);
      final notes = r['notes'] as Map<String, dynamic>? ?? const {};
      _feedback('Durations recalculated: ${notes['resolved'] ?? 0} resolved, ${notes['ambiguous'] ?? 0} ambiguous, '
          '${(notes['unresolved'] ?? 0) + (notes['unsupported'] ?? 0)} unresolved, ${r['manual'] ?? 0} manual.');
    } on EngineException catch (ex) {
      _feedback(ex.message, error: true);
    } finally {
      notifyListeners();
    }
  }

  /// A stem along the line [a]–[b] (a click when they coincide), snapped to
  /// the ink when [snapToInk].
  Future<void> assistStem(Offset a, Offset b, CoordinateSpace space) => _propose(
      {'action': 'stem', 'from': _pt(a), 'to': _pt(b), 'snap': snapToInk, 'space': _space(space)},
      'Looking for the stem…');

  /// A beam along the line [a]–[b].
  Future<void> assistBeamLine(Offset a, Offset b, CoordinateSpace space) =>
      _propose({'action': 'beam', 'from': _pt(a), 'to': _pt(b), 'space': _space(space)}, 'Placing the beam…');

  /// Selected stems (in the current selection).
  List<String> get selectedStems => [
        for (final id in selection)
          if (current?.symbol(id)?.kind == SymbolKind.stem) id
      ];

  /// A beam joining the free ends of the selected stems.
  Future<void> assistBeamFromSelection() async {
    final stems = selectedStems;
    if (stems.isEmpty) {
      _feedback('Click the stems to beam first.', error: true);
      notifyListeners();
      return;
    }
    await _propose({'action': 'beam', 'stems': stems}, 'Placing the beam…');
  }

  /// A flag on the stem nearest to [point] (or on [stem]), with [count] flags.
  Future<void> assistFlag({Offset? point, CoordinateSpace? space, String? stem, int count = 1}) async {
    await _propose({
      'action': 'flag',
      if (point != null) 'point': _pt(point),
      if (space != null) 'space': _space(space),
      'stem': ?stem,
      'count': count,
    }, 'Placing the flag…');
    final d = draft;
    if (d != null && d.kind == SymbolKind.flag) {
      d.anchor = d.links.where((l) => l.kind == 'flag_stem').map((l) => l.other).firstOrNull;
    }
  }

  /// Changes the draft's class; a flag is re-placed for its new count.
  Future<void> setDraftSubtype(String subtype) async {
    final d = draft;
    if (d == null || subtype == d.subtype) return;
    if (d.kind == SymbolKind.flag && d.anchor != null) {
      final count = const ['single', 'double', 'triple', 'quadruple'].indexOf(subtype) + 1;
      await assistFlag(stem: d.anchor, count: count < 1 ? 1 : count);
      return;
    }
    updateDraft((x) => x.setSubtype(subtype));
  }

  /// Method B: a box drawn by the user. The engine associates the staff,
  /// looks for duplicates and suggests the class (noteheads: filled/hollow
  /// from the ink; clefs, rests: the recogniser on the box).
  Future<void> drawDraft(SymbolKind kind, Rect rect, CoordinateSpace space, {String subtype = ''}) async {
    final g = current?.geometry;
    final c = g == null ? rect.center : g.fromSpace(rect.center, space);
    final box = Rect.fromCenter(center: c, width: rect.width.abs(), height: rect.height.abs());
    await _propose({
      'action': 'describe',
      'type': kind.engineName,
      'subtype': subtype,
      'bounds': _box(box),
      'space': 'processed',
    }, 'Examining the box…');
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

  /// A short instruction for the current tool.
  void showCorrectionHint(String message) {
    correctionMessage = message;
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
    final links = d.links.where((l) => l.enabled).toList();
    final attributes = {
      for (final e in d.attributes.entries)
        if (!derivedAttributes.contains(e.key)) e.key: e.value,
      if (d.kind == SymbolKind.beam) 'stems': links.length.toDouble(),
      if (d.kind == SymbolKind.stem) 'noteheads': links.length.toDouble(),
    };
    final r = applyCorrection(label, [
      {
        'op': 'add',
        'type': d.kind.engineName,
        'subtype': d.subtype,
        'bounds': _box(d.bounds),
        'space': 'processed',
        'staff_index': d.staffIndex,
        'allow_duplicate': d.allowDuplicate,
        if (attributes.isNotEmpty) 'attributes': attributes,
      },
      for (final l in links) l.toOperation(),
      if (d.addExtras)
        for (var i = 0; i < d.extras.length; i++) ...[
          {
            'op': 'add',
            'type': d.extras[i].kind.engineName,
            'subtype': d.extras[i].subtype,
            'bounds': _box(d.extras[i].bounds),
            'space': 'processed',
            'staff_index': d.extras[i].staffIndex < 0 ? null : d.extras[i].staffIndex,
          },
          {'op': 'relate', 'from': '\$${i + 1}', 'to': r'$0', 'kind': d.extraKind},
        ],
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

enum LinkOutcome { done, conflict, refused }

Map<String, double> _box(Rect r) => {
      'x': r.left.roundToDouble(),
      'y': r.top.roundToDouble(),
      'width': r.width.roundToDouble(),
      'height': r.height.roundToDouble(),
    };
