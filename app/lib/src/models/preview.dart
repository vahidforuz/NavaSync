// Step 16.5 MusicXML preview results (navasync.preview/1). Pure parsing of
// the engine's JSON: the MusicXML, its source map and its export report are
// generated natively; nothing is computed here.

/// One rendered note or rest and the native objects it comes from.
class PreviewEvent {
  const PreviewEvent({
    required this.musicXmlId,
    required this.kind,
    required this.id,
    required this.sourceSymbolId,
    required this.pageIndex,
    required this.systemIndex,
    required this.staffIndex,
    required this.measureId,
    required this.part,
    required this.measureNumber,
    required this.chord,
    required this.provisional,
    required this.label,
  });

  factory PreviewEvent.fromJson(Map<String, dynamic> j) => PreviewEvent(
    musicXmlId: j['musicxml_id'] as String? ?? '',
    kind: j['kind'] as String? ?? 'note',
    id: j['id'] as String? ?? '',
    sourceSymbolId: j['source_symbol_id'] as String? ?? '',
    pageIndex: (j['page_index'] as num?)?.toInt() ?? 0,
    systemIndex: (j['system_index'] as num?)?.toInt() ?? -1,
    staffIndex: (j['staff_index'] as num?)?.toInt() ?? -1,
    measureId: j['measure_id'] as String? ?? '',
    part: j['part'] as String? ?? '',
    measureNumber: (j['measure_number'] as num?)?.toInt() ?? 0,
    chord: j['chord'] as bool? ?? false,
    provisional: j['provisional'] as bool? ?? false,
    label: j['label'] as String? ?? '',
  );

  final String musicXmlId;
  final String kind; // note | rest
  final String id; // interpreted note / rest id
  final String sourceSymbolId; // notehead or rest symbol (selection key)
  final int pageIndex;
  final int systemIndex;
  final int staffIndex;
  final String measureId;
  final String part;
  final int measureNumber;
  final bool chord;
  final bool provisional;
  final String label;

  bool get isRest => kind == 'rest';
}

class PreviewMeasure {
  const PreviewMeasure({
    required this.musicXmlId,
    required this.part,
    required this.number,
    required this.pageIndex,
    required this.staffIndex,
    required this.measureId,
    required this.rhythmStatus,
    required this.provisional,
    required this.padding,
  });

  factory PreviewMeasure.fromJson(Map<String, dynamic> j) => PreviewMeasure(
    musicXmlId: j['musicxml_id'] as String? ?? '',
    part: j['part'] as String? ?? '',
    number: (j['number'] as num?)?.toInt() ?? 0,
    pageIndex: (j['page_index'] as num?)?.toInt(),
    staffIndex: (j['staff_index'] as num?)?.toInt(),
    measureId: j['measure_id'] as String?,
    rhythmStatus: j['rhythm_status'] as String?,
    provisional: j['provisional'] as bool? ?? false,
    padding: j['padding'] as bool? ?? false,
  );

  final String musicXmlId;
  final String part;
  final int number;
  final int? pageIndex;
  final int? staffIndex;
  final String? measureId;
  final String? rhythmStatus;
  final bool provisional;
  final bool padding;
}

/// What was omitted from the preview, and why.
class PreviewOmission {
  const PreviewOmission(this.id, this.kind, this.pageIndex, this.staffIndex, this.measureId, this.reason);

  factory PreviewOmission.fromJson(Map<String, dynamic> j) => PreviewOmission(
    j['id'] as String? ?? '',
    j['kind'] as String? ?? '',
    (j['page_index'] as num?)?.toInt() ?? 0,
    (j['staff_index'] as num?)?.toInt() ?? -1,
    j['measure_id'] as String? ?? '',
    j['reason'] as String? ?? '',
  );

  final String id;
  final String kind; // note | rest | measure
  final int pageIndex;
  final int staffIndex;
  final String measureId;
  final String reason;
}

List<String> _strings(dynamic v) => [for (final s in v as List<dynamic>? ?? const []) s as String];

/// navasync.preview/1 as returned by Engine.previewMusicXml.
class ScorePreview {
  const ScorePreview({
    required this.status,
    required this.policy,
    required this.musicXml,
    required this.divisions,
    required this.events,
    required this.measures,
    required this.counts,
    required this.omitted,
    required this.provisionalMeasures,
    required this.missingContext,
    required this.warnings,
  });

  static ScorePreview? fromJson(Map<String, dynamic>? j) {
    if (j == null || j['format'] != 'navasync.preview/1') return null;
    final map = j['source_map'] as Map<String, dynamic>? ?? const {};
    final report = j['report'] as Map<String, dynamic>? ?? const {};
    return ScorePreview(
      status: j['status'] as String? ?? 'empty',
      policy: report['policy'] as String? ?? map['policy'] as String? ?? 'draft',
      musicXml: j['musicxml'] as String? ?? '',
      divisions: (map['divisions'] as num?)?.toInt() ?? 1,
      events: [
        for (final e in (map['events'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
          PreviewEvent.fromJson(e),
      ],
      measures: [
        for (final m in (map['measures'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
          PreviewMeasure.fromJson(m),
      ],
      counts: {
        for (final e in (report['counts'] as Map<String, dynamic>? ?? const {}).entries)
          if (e.value is num) e.key: (e.value as num).toInt(),
      },
      omitted: [
        for (final o in (report['omitted'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
          PreviewOmission.fromJson(o),
      ],
      provisionalMeasures: _strings(report['provisional_measures']),
      missingContext: _strings(report['missing_context']),
      warnings: _strings(report['warnings']),
    );
  }

  final String status; // complete | partial | empty
  final String policy; // draft | strict
  final String musicXml;
  final int divisions;
  final List<PreviewEvent> events;
  final List<PreviewMeasure> measures;
  final Map<String, int> counts;
  final List<PreviewOmission> omitted;
  final List<String> provisionalMeasures;
  final List<String> missingContext;
  final List<String> warnings;

  /// Rendered element → native event (for selection in the rendered score).
  PreviewEvent? byMusicXmlId(String id) {
    for (final e in events) {
      if (e.musicXmlId == id) return e;
    }
    return null;
  }

  /// Native notehead / rest symbol on a page → rendered element(s); never by pitch.
  List<PreviewEvent> bySourceSymbol(int page, String symbolId) =>
      [for (final e in events) if (e.pageIndex == page && e.sourceSymbolId == symbolId) e];
}
