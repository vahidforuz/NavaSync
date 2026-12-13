part of 'app_state.dart';

/// Key/time signature overlays (step 13): selection, hit testing and
/// navigation to the occurrence a musical context comes from.
extension SignatureView on AppState {
  SignatureRecognitionResult? get currentSignatures => current?.signatures;

  KeySignature? get selectedKey =>
      selectedSignature == null ? null : currentSignatures?.key(selectedSignature!);
  TimeSignature? get selectedTime =>
      selectedSignature == null ? null : currentSignatures?.time(selectedSignature!);
  DeletedSignature? get selectedDeleted => selectedSignature == null
      ? null
      : currentSignatures?.deleted.where((d) => d.correctionId == selectedSignature).firstOrNull;

  /// Selects a signature occurrence (or a deleted one) of the current page.
  void selectSignature(String? id) {
    selection.clear();
    selectedMeasure = null;
    selectedSignature = id;
    if (id != null) inspectorRequests++;
    notifyListeners();
  }

  void _dropStaleSignatureSelection() {
    final id = selectedSignature;
    if (id == null) return;
    final sig = currentSignatures;
    if (sig == null ||
        (sig.key(id) == null && sig.time(id) == null && !sig.deleted.any((d) => d.correctionId == id))) {
      selectedSignature = null;
    }
  }

  bool get _keysShown => overlays[OverlayLayer.keySignatures] ?? false;
  bool get _timesShown => overlays[OverlayLayer.timeSignatures] ?? false;

  /// The signature (shown layers only) whose box contains [point].
  String? signatureAt(Offset point, CoordinateSpace space, {double tolerance = 2}) {
    final sig = currentSignatures;
    if (sig == null) return null;
    String? best;
    double area = double.infinity;
    void consider(String id, Rect? r) {
      if (r == null) return;
      final b = r.inflate(tolerance);
      if (!b.contains(point)) return;
      final a = b.width * b.height;
      if (a < area) {
        area = a;
        best = id;
      }
    }

    Rect? pick(Rect? processed, Rect? original) => space == CoordinateSpace.original ? original : processed;
    if (_keysShown) {
      for (final k in sig.keys) {
        if (!k.implicit) consider(k.id, pick(k.bounds, k.originalBounds));
      }
    }
    if (_timesShown) {
      for (final t in sig.times) {
        consider(t.id, pick(t.bounds, t.originalBounds));
      }
    }
    for (final d in sig.deleted) {
      if (d.isKey ? _keysShown : _timesShown) consider(d.correctionId, pick(d.bounds, d.originalBounds));
    }
    return best;
  }

  /// Navigates to the occurrence a context refers to ("P2:K1"): switches
  /// page if needed, selects it and centres it.
  bool goToSource(String? qualified) {
    if (qualified == null || !qualified.startsWith('P')) return false;
    final colon = qualified.indexOf(':');
    final page = int.tryParse(qualified.substring(1, colon < 0 ? qualified.length : colon));
    if (page == null || colon < 0) return false;
    final id = qualified.substring(colon + 1);
    if (page - 1 != currentPage) {
      if (page - 1 < 0 || page - 1 >= pageCount) return false;
      goToPage(page - 1);
    }
    final sig = currentSignatures;
    final box = sig?.key(id)?.boundsIn(primaryView.space) ?? sig?.time(id)?.boundsIn(primaryView.space);
    if (box == null) {
      // A clef: an ordinary symbol.
      if (current?.symbol(id) case final RecognizedSymbol sym) {
        select(sym.id);
        centerOn(sym.boundsIn(primaryView.space));
        return true;
      }
      return false;
    }
    if (id.startsWith('K')) overlays[OverlayLayer.keySignatures] = true;
    if (id.startsWith('T')) overlays[OverlayLayer.timeSignatures] = true;
    selectSignature(id);
    centerOn(box);
    return true;
  }

}

extension on KeySignature {
  Rect? boundsIn(CoordinateSpace space) => space == CoordinateSpace.original ? originalBounds : bounds;
}

extension on TimeSignature {
  Rect? boundsIn(CoordinateSpace space) => space == CoordinateSpace.original ? originalBounds : bounds;
}
