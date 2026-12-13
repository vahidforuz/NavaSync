// Typed views of native Step 13 JSON. Musical interpretation stays in C++.
import 'dart:ui';

Map<String, dynamic> _map(Object? value) =>
    value is Map<String, dynamic> ? value : const {};
List<dynamic> _list(Object? value) => value is List<dynamic> ? value : const [];
List<String> _strings(Object? value) =>
    _list(value).whereType<String>().toList();
Rect? _rect(Object? value) {
  if (value is! Map<String, dynamic>) return null;
  return Rect.fromLTWH(
    (value['x'] as num?)?.toDouble() ?? 0,
    (value['y'] as num?)?.toDouble() ?? 0,
    (value['width'] as num?)?.toDouble() ?? 0,
    (value['height'] as num?)?.toDouble() ?? 0,
  );
}

class KeySignature {
  KeySignature.fromJson(Map<String, dynamic> j)
    : id = j['id'] as String? ?? '',
      pageId = j['page_id'] as String? ?? '',
      staffId = j['staff_id'] as String? ?? '',
      systemId = j['system_id'] as String? ?? '',
      measureId = j['measure_id'] as String?,
      bounds = _rect(j['bounds']),
      originalBounds = _rect(j['original_bounds']),
      fifths = (j['fifths'] as num?)?.toInt(),
      alterations = {
        for (final e in _map(_map(j['key_signature'])['alterations']).entries)
          e.key: (e.value as num).toInt(),
      },
      status = j['status'] as String? ?? 'unknown',
      role = j['role'] as String? ?? 'initial',
      implicit = j['implicit'] as bool? ?? false,
      confirmedZero = j['confirmed_zero'] as bool? ?? false,
      cancelled = (j['cancelled'] as num?)?.toInt() ?? 0,
      clef = j['clef'] as String? ?? '',
      userConfirmed = j['user_confirmed'] as bool? ?? false,
      provenance = j['provenance'] as String? ?? 'automatic',
      members = _strings(j['members']),
      cancellations = _strings(j['cancellations']),
      alternatives = [
        for (final a in _list(j['alternatives']))
          if ((_map(a)['fifths'] as num?) != null)
            (fifths: (_map(a)['fifths'] as num).toInt(), score: (_map(a)['score'] as num?)?.toDouble() ?? 0),
      ],
      score = (j['score'] as num?)?.toDouble() ?? 0,
      anchor = j['anchor'] as String? ?? '',
      correctionId = j['correction_id'] as String?,
      replaces = _strings(j['replaces']),
      effectiveX = (j['effective_x'] as num?)?.toDouble(),
      warnings = _strings(j['warnings']);

  final String id, pageId, staffId, systemId;
  final String? measureId;
  final Rect? bounds, originalBounds;
  final int? fifths;
  final Map<String, int> alterations;
  final String status, role, clef;
  final bool implicit, confirmedZero, userConfirmed;
  final String provenance;
  final int cancelled;
  final List<String> members, cancellations, warnings;
  final List<({int fifths, double score})> alternatives;
  final double score;
  final String anchor;

  /// Correction symbol that produced this occurrence (null: automatic).
  final String? correctionId;

  /// Automatic occurrences the correction replaced.
  final List<String> replaces;

  /// Corrected effective position (processed x), if any.
  final double? effectiveX;
  bool get courtesy => role == 'courtesy';
  bool get repeated => role == 'repeated';
  bool get corrected => correctionId != null;
}

class TimeSignature {
  TimeSignature.fromJson(Map<String, dynamic> j)
    : id = j['id'] as String? ?? '',
      pageId = j['page_id'] as String? ?? '',
      staffId = j['staff_id'] as String? ?? '',
      systemId = j['system_id'] as String? ?? '',
      measureId = j['measure_id'] as String?,
      bounds = _rect(j['bounds']),
      originalBounds = _rect(j['original_bounds']),
      numerator = (_map(j['time_signature'])['numerator'] as num?)?.toInt(),
      denominator = (_map(j['time_signature'])['denominator'] as num?)?.toInt(),
      displayType =
          _map(j['time_signature'])['display_type'] as String? ?? 'numeric',
      status = j['status'] as String? ?? 'unknown',
      role = j['role'] as String? ?? 'initial',
      provenance = j['provenance'] as String? ?? 'automatic',
      verified = j['verified'] as bool? ?? false,
      conflicts = _strings(j['conflicts']),
      score = (j['score'] as num?)?.toDouble() ?? 0,
      measureIndex = (j['measure_index'] as num?)?.toInt() ?? 0,
      alternatives = [
        for (final a in _list(j['alternatives']))
          (
            numerator: (_map(a)['numerator'] as num?)?.toInt() ?? 0,
            denominator: (_map(a)['denominator'] as num?)?.toInt() ?? 0,
            score: (_map(a)['score'] as num?)?.toDouble() ?? 0,
          ),
      ],
      correctionId = j['correction_id'] as String?,
      replaces = _strings(j['replaces']),
      effectiveX = (j['effective_x'] as num?)?.toDouble(),
      enteredNumerator = (_map(j['entered_value'])['numerator'] as num?)?.toInt(),
      enteredDenominator = (_map(j['entered_value'])['denominator'] as num?)?.toInt(),
      warnings = _strings(j['warnings']);

  final String id, pageId, staffId, systemId;
  final String? measureId;
  final Rect? bounds, originalBounds;
  final int? numerator, denominator;
  final String displayType, status, role;
  final String provenance;
  final bool verified;
  final List<String> conflicts, warnings;
  final double score;
  final int measureIndex;
  final List<({int numerator, int denominator, double score})> alternatives;
  final String? correctionId;
  final List<String> replaces;
  final double? effectiveX;

  /// A value entered by the user that is not a supported meter.
  final int? enteredNumerator, enteredDenominator;
  bool get courtesy => role == 'courtesy';
  bool get repeated => role == 'repeated';
  bool get corrected => correctionId != null;
}

/// A signature deleted by the user (tombstone correction).
class DeletedSignature {
  DeletedSignature.fromJson(Map<String, dynamic> j, {required this.isKey})
    : correctionId = j['correction_id'] as String? ?? '',
      staffId = j['staff_id'] as String? ?? '',
      bounds = _rect(j['bounds']),
      originalBounds = _rect(j['original_bounds']),
      replaces = _strings(j['replaces']);
  final bool isKey;
  final String correctionId, staffId;
  final Rect? bounds, originalBounds;
  final List<String> replaces;
}

class MusicalContext {
  MusicalContext.fromJson(Map<String, dynamic> j)
    : id = j['id'] as String? ?? '',
      pageId = j['page_id'] as String? ?? '',
      systemId = j['system_id'] as String? ?? '',
      staffId = j['staff_id'] as String? ?? '',
      measureId = j['measure_id'] as String? ?? '',
      x = (j['x'] as num?)?.toDouble() ?? 0,
      clef = j['clef'] as String?,
      fifths = (_map(j['key_signature'])['fifths'] as num?)?.toInt(),
      alterations = {
        for (final e in _map(_map(j['key_signature'])['alterations']).entries)
          e.key: (e.value as num).toInt(),
      },
      numerator = (_map(j['time_signature'])['numerator'] as num?)?.toInt(),
      denominator = (_map(j['time_signature'])['denominator'] as num?)?.toInt(),
      displayType = _map(j['time_signature'])['display_type'] as String?,
      status = j['context_status'] as String? ?? 'unknown',
      clefSource = j['clef_source'] as String?,
      keySource = j['key_source'] as String?,
      timeSource = j['time_source'] as String?,
      clefProvenance = j['clef_provenance'] as String?,
      keyProvenance = j['key_provenance'] as String?,
      timeProvenance = j['time_provenance'] as String?,
      clefStatus = _map(j['field_status'])['clef'] as String?,
      keyStatus = _map(j['field_status'])['key'] as String?,
      timeStatus = _map(j['field_status'])['time'] as String?,
      conflicts = _strings(j['conflicts']),
      warnings = _strings(j['warnings']);

  final String id, pageId, systemId, staffId, measureId;
  /// Per-field status (resolved, inherited, partially_resolved, ambiguous,
  /// conflicting, unknown); null from engines before the Step 13 fix.
  final String? clefStatus, keyStatus, timeStatus;
  final double x;
  final String? clef;
  final int? fifths, numerator, denominator;
  final Map<String, int> alterations;
  final String? displayType, clefSource, keySource, timeSource;
  final String? clefProvenance, keyProvenance, timeProvenance;
  final String status;
  final List<String> conflicts, warnings;
  bool get unresolved =>
      status == 'unknown' ||
      status == 'ambiguous' ||
      status == 'conflicting' ||
      status == 'partially_resolved';
}

class MusicalContextChange {
  MusicalContextChange.fromJson(Map<String, dynamic> j)
    : contextId = j['context_id'] as String? ?? '',
      occurrenceId = j['occurrence_id'] as String? ?? '',
      kind = j['kind'] as String? ?? '',
      role = j['role'] as String? ?? '',
      graphicalX = (j['graphical_x'] as num?)?.toDouble() ?? 0,
      effectiveX = (j['effective_x'] as num?)?.toDouble() ?? 0,
      applied = j['applied'] as bool? ?? false,
      warnings = _strings(j['warnings']);
  final String contextId, occurrenceId, kind, role;
  final double graphicalX, effectiveX;
  final bool applied;
  final List<String> warnings;
}

class SignatureRecognitionResult {
  SignatureRecognitionResult(
    this.keys,
    this.times,
    this.contexts,
    this.changes,
    this.warnings, {
    this.deleted = const [],
  });
  final List<KeySignature> keys;
  final List<TimeSignature> times;
  final List<MusicalContext> contexts;
  final List<MusicalContextChange> changes;
  final List<String> warnings;
  final List<DeletedSignature> deleted;

  KeySignature? key(String id) => keys.where((k) => k.id == id).firstOrNull;
  TimeSignature? time(String id) => times.where((t) => t.id == id).firstOrNull;

  /// Contexts of [measureId], by staff.
  List<MusicalContext> contextsOf(String measureId) =>
      [for (final c in contexts) if (c.measureId == measureId) c];

  static SignatureRecognitionResult fromNative(
    Map<String, dynamic> keys,
    Map<String, dynamic> times,
    Map<String, dynamic> context,
    Map<String, dynamic> report,
  ) => SignatureRecognitionResult(
    [for (final e in _list(keys['signatures'])) KeySignature.fromJson(_map(e))],
    [
      for (final e in _list(times['signatures']))
        TimeSignature.fromJson(_map(e)),
    ],
    [
      for (final e in _list(context['contexts']))
        MusicalContext.fromJson(_map(e)),
    ],
    [
      for (final e in _list(context['changes']))
        MusicalContextChange.fromJson(_map(e)),
    ],
    [
      ..._strings(context['warnings']),
      ..._strings(report['resolution_warnings']),
      ..._strings(report['key_warnings']),
      ..._strings(report['time_warnings']),
    ],
    deleted: [
      for (final e in _list(keys['deleted'])) DeletedSignature.fromJson(_map(e), isKey: true),
      for (final e in _list(times['deleted'])) DeletedSignature.fromJson(_map(e), isKey: false),
    ],
  );
}

/// 0-based staff index of an engine staff id ("staff_003" -> 2; -1 if none).
int staffIndexOf(String staffId) => (int.tryParse(staffId.replaceFirst('staff_', '')) ?? 0) - 1;

/// Names of the 15 key signatures. Both relative keys are given: the mode
/// is never inferred from the key signature alone.
String keyName(int fifths) {
  const major = ['C♭', 'G♭', 'D♭', 'A♭', 'E♭', 'B♭', 'F', 'C', 'G', 'D', 'A', 'E', 'B', 'F♯', 'C♯'];
  const minor = ['A♭', 'E♭', 'B♭', 'F', 'C', 'G', 'D', 'A', 'E', 'B', 'F♯', 'C♯', 'G♯', 'D♯', 'A♯'];
  final i = fifths + 7;
  final count = fifths == 0 ? 'no sharps or flats' : fifths > 0 ? '$fifths ♯' : '${-fifths} ♭';
  return '$count — ${major[i]} major or ${minor[i]} minor';
}

/// Short description of a key signature occurrence's value.
String keyValueText(KeySignature k) =>
    k.fifths == null ? 'unknown' : '${keyText(k.fifths)} (${keyName(k.fifths!).split(' — ').last})';

/// Text of a key signature for display, e.g. "2♯", "3♭", "0", "?".
String keyText(int? fifths) => fifths == null ? '?' : fifths == 0 ? '0' : fifths > 0 ? '$fifths♯' : '${-fifths}♭';

/// Text of a time signature for display, e.g. "3/4", "C", "¢", "?".
String timeText(String display, int? numerator, int? denominator) {
  if (numerator == null || denominator == null) return display == 'common' ? 'C?' : display == 'cut' ? '¢?' : '?';
  if (display == 'common') return 'C';
  if (display == 'cut') return '¢';
  return '$numerator/$denominator';
}

/// Display state of Step 13 (key/time signatures and musical context) in
/// the pipeline. The engine computes Step 13 with stage 12 (barlines); this
/// only summarises what it reports.
enum SignatureStepState {
  notExecuted('Not executed'),
  processing('Processing'),
  completed('Completed'),
  completedWithWarnings('Completed with warnings'),
  failed('Failed');

  const SignatureStepState(this.label);
  final String label;
}

class SignatureStepStatus {
  const SignatureStepStatus(this.state, this.details);
  final SignatureStepState state;
  final List<String> details;
}

/// At most [max] lines of [details]; the rest summarised in a last line, so
/// that a long warning list cannot push the later steps out of view.
List<String> limitDetails(List<String> details, int max) => details.length <= max
    ? details
    : [...details.take(max), '… ${details.length - max} more (see the signature report)'];

/// Context counts per status, in a fixed order, zero counts omitted:
/// "12 resolved, 20 inherited, 4 conflicting". Inherited contexts carry a
/// resolved context forward and are not problems.
String contextStatusSummary(List<MusicalContext> contexts) {
  const order = ['resolved', 'inherited', 'partially_resolved', 'ambiguous', 'conflicting', 'unknown'];
  const label = {'partially_resolved': 'partial'};
  final counts = <String, int>{};
  for (final c in contexts) {
    final s = order.contains(c.status) ? c.status : 'unknown';
    counts[s] = (counts[s] ?? 0) + 1;
  }
  final parts = [
    for (final s in order)
      if ((counts[s] ?? 0) > 0) '${counts[s]} ${label[s] ?? s}',
  ];
  return parts.isEmpty ? 'none' : parts.join(', ');
}

/// Step 13 status from the barline stage's [barlines] state and code
/// ("completed", "restored", "running", "failed", ...), whether that stage
/// is running now, and the engine's Step 13 results (null if unavailable).
SignatureStepStatus signatureStepStatus({
  required String barlines,
  required bool running,
  required SignatureRecognitionResult? result,
  String error = '',
}) {
  if (running) return const SignatureStepStatus(SignatureStepState.processing, []);
  if (barlines == 'failed') {
    return SignatureStepStatus(SignatureStepState.failed, [if (error.isNotEmpty) error]);
  }
  if (barlines != 'completed' && barlines != 'restored') {
    return const SignatureStepStatus(SignatureStepState.notExecuted, ['Runs with stage 12 (barlines).']);
  }
  if (result == null) {
    return const SignatureStepStatus(SignatureStepState.failed, ['The engine reported no signature results.']);
  }
  final unresolved = result.contexts.where((c) => c.unresolved).length;
  final details = <String>[
    '${result.keys.where((k) => !k.implicit).length} key and ${result.times.length} time signature(s)',
    '${result.contexts.length} context(s): ${contextStatusSummary(result.contexts)}',
    if (result.keys.any((k) => k.corrected) || result.times.any((t) => t.corrected) || result.deleted.isNotEmpty)
      '${result.keys.where((k) => k.corrected).length + result.times.where((t) => t.corrected).length} corrected, '
          '${result.deleted.length} deleted',
  ];
  final warnings = [
    ...result.warnings,
    for (final k in result.keys) ...k.warnings.map((w) => '${k.id}: $w'),
    for (final t in result.times) ...t.warnings.map((w) => '${t.id}: $w'),
  ];
  return SignatureStepStatus(
    warnings.isEmpty && unresolved == 0 ? SignatureStepState.completed : SignatureStepState.completedWithWarnings,
    [...details, ...warnings],
  );
}
