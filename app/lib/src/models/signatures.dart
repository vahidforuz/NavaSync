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
  bool get courtesy => role == 'courtesy';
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
      warnings = _strings(j['warnings']);

  final String id, pageId, staffId, systemId;
  final String? measureId;
  final Rect? bounds, originalBounds;
  final int? numerator, denominator;
  final String displayType, status, role;
  final String provenance;
  final bool verified;
  final List<String> conflicts, warnings;
  bool get courtesy => role == 'courtesy';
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
      conflicts = _strings(j['conflicts']),
      warnings = _strings(j['warnings']);

  final String id, pageId, systemId, staffId, measureId;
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
    this.warnings,
  );
  final List<KeySignature> keys;
  final List<TimeSignature> times;
  final List<MusicalContext> contexts;
  final List<MusicalContextChange> changes;
  final List<String> warnings;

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
  );
}
