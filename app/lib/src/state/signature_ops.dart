part of 'app_state.dart';

/// Values of a key or time signature correction, as edited in the GUI. The
/// engine validates them and owns every interpretation (effective
/// occurrences, roles, musical context); the GUI only sends the user's
/// values as the attributes of a correction symbol (see navasync_c.h).
class SignatureEdit {
  SignatureEdit({
    required this.isKey,
    required this.staffIndex,
    required this.bounds,
    this.fifths,
    this.cancelled = 0,
    this.unknown = false,
    this.display = 'numeric',
    this.numerator,
    this.denominator,
    this.courtesy = false,
    this.repeated = false,
    this.effectiveX,
    this.verification = false,
    this.verified = false,
  });

  /// The values of an occurrence shown by the engine.
  factory SignatureEdit.ofKey(KeySignature k) => SignatureEdit(
        isKey: true,
        staffIndex: staffIndexOf(k.staffId),
        bounds: k.bounds ?? Rect.zero,
        fifths: k.fifths,
        cancelled: k.cancelled,
        unknown: k.fifths == null,
        courtesy: k.courtesy,
        repeated: k.repeated,
        effectiveX: k.effectiveX,
        verified: k.userConfirmed,
      );

  factory SignatureEdit.ofTime(TimeSignature t) => SignatureEdit(
        isKey: false,
        staffIndex: staffIndexOf(t.staffId),
        bounds: t.bounds ?? Rect.zero,
        display: t.displayType,
        numerator: t.numerator ?? t.enteredNumerator,
        denominator: t.denominator ?? t.enteredDenominator,
        unknown: (t.numerator ?? t.enteredNumerator) == null && t.displayType == 'numeric',
        courtesy: t.courtesy,
        repeated: t.repeated,
        effectiveX: t.effectiveX,
        verified: t.verified,
      );

  /// The proposal of a localized recognition (navasync.proposal/1).
  factory SignatureEdit.ofProposal(Map<String, dynamic> j) {
    final sym = j['symbol'] as Map<String, dynamic>? ?? const {};
    final a = sym['attributes'] as Map<String, dynamic>? ?? const {};
    final b = sym['bounds'] as Map<String, dynamic>? ?? const {};
    int? n(String k) => (a[k] as num?)?.toInt();
    return SignatureEdit(
      isKey: sym['type'] == 'key_signature',
      staffIndex: (sym['staff_index'] as num?)?.toInt() ?? -1,
      bounds: Rect.fromLTWH((b['x'] as num? ?? 0).toDouble(), (b['y'] as num? ?? 0).toDouble(),
          (b['width'] as num? ?? 0).toDouble(), (b['height'] as num? ?? 0).toDouble()),
      fifths: n('fifths'),
      cancelled: n('cancelled') ?? 0,
      unknown: (n('unknown') ?? 0) != 0,
      display: (sym['subtype'] as String?)?.isNotEmpty ?? false ? sym['subtype'] as String : 'numeric',
      numerator: n('numerator'),
      denominator: n('denominator'),
    );
  }

  final bool isKey;
  int staffIndex;
  Rect bounds; // processed (deskewed) page coordinates
  int? fifths;
  int cancelled;
  bool unknown;
  String display; // numeric | common | cut
  int? numerator, denominator;
  bool courtesy, repeated;
  double? effectiveX;

  /// The automatic value confirmed unchanged (provenance "verified").
  bool verification;
  bool verified;

  /// Problems the engine would refuse (shown before sending).
  String? get problem {
    if (staffIndex < 0) return 'Choose a staff.';
    if (unknown) return null;
    if (isKey) {
      if (fifths == null || fifths! < -7 || fifths! > 7) return 'Choose a key signature.';
      return null;
    }
    if (display != 'numeric' && numerator == null && denominator == null) return null;
    if (numerator == null || denominator == null) return 'Enter numerator and denominator.';
    if (numerator! < 1 || numerator! > 99 || denominator! < 1 || denominator! > 99) {
      return 'Numerator and denominator must be between 1 and 99.';
    }
    return null;
  }

  /// Attributes of the correction symbol (null removes an attribute).
  Map<String, dynamic> attributes() => {
        'unknown': unknown ? 1 : null,
        if (isKey) ...{
          'fifths': unknown ? null : fifths,
          'cancelled': cancelled > 0 ? cancelled : null,
        } else ...{
          'numerator': unknown ? null : numerator,
          'denominator': unknown ? null : denominator,
        },
        'courtesy': courtesy ? 1 : null,
        'repeated': repeated ? 1 : null,
        'effective_x': effectiveX,
        'verification': verification ? 1 : null,
        'deleted': null,
      };

  Map<String, dynamic> get boundsJson =>
      {'x': bounds.left.round(), 'y': bounds.top.round(), 'width': bounds.width.round(), 'height': bounds.height.round()};
}

/// Manual correction of key and time signatures (step 13.4.3).
extension SignatureOps on AppState {
  // --- corrections --------------------------------------------------------------

  /// Localized recognition in a drawn region: the engine's proposal (never a
  /// default value: "unknown" when nothing is read), or null.
  Future<(SignatureEdit, String)?> proposeSignature(bool isKey, Rect rect, CoordinateSpace space) async {
    final e = _engine;
    if (e == null || !canCorrect || correctionBusy) {
      _feedback(cannotCorrectReason ?? 'Corrections are not possible now.', error: true);
      notifyListeners();
      return null;
    }
    correctionBusy = true;
    _feedback(isKey ? 'Reading the key signature…' : 'Reading the time signature…');
    notifyListeners();
    try {
      final j = await e.assist(currentPage, {
        'action': isKey ? 'key_signature' : 'time_signature',
        'bounds': {'x': rect.left.round(), 'y': rect.top.round(), 'width': rect.width.round(), 'height': rect.height.round()},
        'space': CorrectionOps._space(space),
      });
      final message = '${j['method']}: ${j['message']}';
      _feedback(message);
      return (SignatureEdit.ofProposal(j), message);
    } on EngineException catch (ex) {
      _feedback(ex.message, error: true);
      return null;
    } finally {
      correctionBusy = false;
      notifyListeners();
    }
  }

  /// Adds a correction (no [correctionId]) or changes one. The engine
  /// replaces the automatic occurrences at its place and recomputes the
  /// musical context in the same transaction.
  bool saveSignature(SignatureEdit edit, {String? correctionId, String? label}) {
    final what = edit.isKey ? 'key signature' : 'time signature';
    final problem = edit.problem;
    if (problem != null) {
      _feedback('Cannot save the $what: $problem', error: true);
      notifyListeners();
      return false;
    }
    final op = correctionId == null
        ? <String, dynamic>{
            'op': 'add',
            'type': edit.isKey ? 'key_signature' : 'time_signature',
            'subtype': edit.isKey ? 'key' : edit.display,
            'bounds': edit.boundsJson,
            'staff_index': edit.staffIndex,
            'verified': edit.verified,
            'allow_duplicate': true,
            'attributes': edit.attributes(),
          }
        : <String, dynamic>{
            'op': 'update',
            'id': correctionId,
            if (!edit.isKey) 'subtype': edit.display,
            'staff_index': edit.staffIndex,
            'verified': edit.verified,
            'attributes': edit.attributes(),
          };
    final r = applyCorrection(label ?? (correctionId == null ? 'Correct $what' : 'Edit $what'), [op], selectAdded: false);
    if (r == null) return false;
    final added = [for (final id in (r['added'] as List<dynamic>? ?? const [])) id as String];
    selectSignature(added.isNotEmpty ? added.first : correctionId);
    dirty = true;
    return true;
  }

  /// Deletes an occurrence. An automatic one gets a tombstone (it stays
  /// suppressed after reprocessing); a correction that replaced automatic
  /// occurrences becomes one; a signature the user added is removed.
  bool deleteSignature(String id) {
    final k = currentSignatures?.key(id), t = currentSignatures?.time(id);
    if (k == null && t == null) return false;
    final isKey = k != null;
    final what = isKey ? 'key signature' : 'time signature';
    final correctionId = k?.correctionId ?? t?.correctionId;
    final replaces = k?.replaces ?? t?.replaces ?? const <String>[];
    final List<Map<String, dynamic>> ops;
    if (correctionId == null) {
      final b = (k?.bounds ?? t?.bounds)!;
      ops = [
        {
          'op': 'add',
          'type': isKey ? 'key_signature' : 'time_signature',
          'subtype': isKey ? 'key' : t!.displayType,
          'bounds': {'x': b.left.round(), 'y': b.top.round(), 'width': b.width.round(), 'height': b.height.round()},
          'staff_index': staffIndexOf((k?.staffId ?? t?.staffId)!),
          'allow_duplicate': true,
          'attributes': {'deleted': 1},
        }
      ];
    } else if (replaces.isNotEmpty) {
      ops = [
        {'op': 'update', 'id': correctionId, 'attributes': {'deleted': 1}}
      ];
    } else {
      ops = [
        {'op': 'delete', 'id': correctionId}
      ];
    }
    final r = applyCorrection('Delete $what $id', ops, selectAdded: false);
    if (r == null) return false;
    selectedSignature = null;
    dirty = true;
    notifyListeners();
    return true;
  }

  /// Brings back a deleted signature (removes the tombstone correction).
  bool restoreDeletedSignature(String correctionId) {
    final r = applyCorrection('Restore deleted signature', [
      {'op': 'delete', 'id': correctionId}
    ], selectAdded: false);
    if (r == null) return false;
    selectedSignature = null;
    dirty = true;
    notifyListeners();
    return true;
  }

  /// Confirms an occurrence. An automatic reading is recorded as verified
  /// with its value unchanged; a correction is marked verified.
  bool verifySignature(String id) {
    final k = currentSignatures?.key(id), t = currentSignatures?.time(id);
    if (k == null && t == null) return false;
    final correctionId = k?.correctionId ?? t?.correctionId;
    if (correctionId != null) {
      final r = applyCorrection('Verify signature $id', [
        {'op': 'update', 'id': correctionId, 'verified': true}
      ], selectAdded: false);
      if (r != null) dirty = true;
      return r != null;
    }
    final edit = k != null ? SignatureEdit.ofKey(k) : SignatureEdit.ofTime(t!);
    if (edit.unknown) {
      _feedback('An unknown value cannot be verified: edit it first.', error: true);
      notifyListeners();
      return false;
    }
    edit
      ..verification = true
      ..verified = true;
    return saveSignature(edit, label: 'Verify ${k != null ? 'key' : 'time'} signature $id');
  }

  /// Changes or adds the correction of an occurrence with [edit].
  bool editSignature(String id, SignatureEdit edit) {
    final correctionId = currentSignatures?.key(id)?.correctionId ?? currentSignatures?.time(id)?.correctionId;
    // A changed value is the user's, no longer a confirmation.
    edit.verification = false;
    return saveSignature(edit, correctionId: correctionId);
  }
}
