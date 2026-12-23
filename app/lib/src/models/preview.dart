// Step 16.5 MusicXML preview results (navasync.preview/1). Pure parsing of
// the engine's JSON: the MusicXML, its source map and its export report are
// generated natively; nothing is computed here.

import 'score_layout.dart';
export 'score_layout.dart';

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

/// Finds the exported measure of a rendered staff. Verovio draws one
/// `<g class="measure">` per measure number for all parts and gives it the
/// first part's id ("P1-m3"); the staff's place in that group ([ordinal], in
/// part order) selects the part. Each exported staff is its own part, so the
/// k-th staff of the group is the k-th part with that measure number.
class RenderedMeasureIndex {
  RenderedMeasureIndex(Iterable<PreviewMeasure> measures) {
    for (final m in measures) {
      if (m.padding || m.pageIndex == null || m.staffIndex == null || m.measureId == null) continue;
      _byId[m.musicXmlId] = m;
      _byPartNumber['${m.part}|${m.number}'] = m;
      if (!_partOrder.contains(m.part)) _partOrder.add(m.part);
    }
    int key(String part) => int.tryParse(RegExp(r'(\d+)$').firstMatch(part)?.group(1) ?? '') ?? 1 << 30;
    _partOrder.sort((a, b) => key(a).compareTo(key(b)));
  }
  final _byId = <String, PreviewMeasure>{};
  final _byPartNumber = <String, PreviewMeasure>{};
  final _partOrder = <String>[];

  /// The measure drawn as staff [ordinal] (0 = top) of the SVG measure
  /// [svgMeasureId]; null when the score has no such part or measure.
  PreviewMeasure? of(String svgMeasureId, int ordinal) {
    final first = _byId[svgMeasureId];
    if (first == null) return null;
    if (ordinal == 0) return first;
    final i = _partOrder.indexOf(first.part);
    if (i < 0 || i + ordinal >= _partOrder.length) return null;
    return _byPartNumber['${_partOrder[i + ordinal]}|${first.number}'];
  }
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

// --- Step 16.5.2: rendered preview (navasync.preview_render/1) ----------------------

/// Render options sent to the engine (Verovio units: tenths of a millimetre
/// for the page and margins, percent for the scale). Validated natively; the
/// checks here only reject obviously invalid values early.
class RenderConfig {
  const RenderConfig({
    this.policy = 'draft',
    this.title,
    this.pageWidth = 2100,
    this.pageHeight = 2970,
    this.scale = 40,
    this.margin = 50,
    this.spacingStaff,
    this.spacingSystem,
    this.adjustPageHeight = false,
    this.font = 'Leipzig',
    this.omissionMarks = false,
    this.colorProvisional = true,
    this.layout = ScoreLayoutConfig.automatic,
    this.colorVoices = false,
    this.composer,
    this.instrumentName,
  });

  final String policy; // draft | strict
  final String? title;

  /// Blank score creation: the score's composer credit and instrument name
  /// (a created score; null for imported documents).
  final String? composer;
  final String? instrumentName;
  final int pageWidth;
  final int pageHeight;
  final int scale;
  final int margin;
  final int? spacingStaff;
  final int? spacingSystem;
  final bool adjustPageHeight;
  final String font;

  /// Draft: write "N omitted" above staff-measures that lost events. Off in
  /// the application (the diagnostics list the omissions); the CLI and C ABI
  /// default to on.
  final bool omissionMarks;

  /// Draft: colour provisional events; off gives a clean black score.
  final bool colorProvisional;
  final ScoreLayoutConfig layout;

  /// Step 17: colour notes and rests by voice (editing aid; replaces the
  /// provisional colour while on).
  final bool colorVoices;

  RenderConfig copyWith(
          {String? policy, bool? omissionMarks, bool? colorProvisional, ScoreLayoutConfig? layout, bool? colorVoices}) =>
      RenderConfig(
        policy: policy ?? this.policy,
        title: title,
        pageWidth: pageWidth,
        pageHeight: pageHeight,
        scale: scale,
        margin: margin,
        spacingStaff: spacingStaff,
        spacingSystem: spacingSystem,
        adjustPageHeight: adjustPageHeight,
        font: font,
        omissionMarks: omissionMarks ?? this.omissionMarks,
        colorProvisional: colorProvisional ?? this.colorProvisional,
        layout: layout ?? this.layout,
        colorVoices: colorVoices ?? this.colorVoices,
        composer: composer,
        instrumentName: instrumentName,
      );

  /// Blank score creation: the score's title, composer, instrument and paper
  /// (page size in tenths of a millimetre); all null / A4 portrait for an
  /// imported document.
  RenderConfig withScore({String? title, String? composer, String? instrumentName, int pageWidth = 2100, int pageHeight = 2970}) =>
      RenderConfig(
        policy: policy,
        title: title,
        pageWidth: pageWidth,
        pageHeight: pageHeight,
        scale: scale,
        margin: margin,
        spacingStaff: spacingStaff,
        spacingSystem: spacingSystem,
        adjustPageHeight: adjustPageHeight,
        font: font,
        omissionMarks: omissionMarks,
        colorProvisional: colorProvisional,
        layout: layout,
        colorVoices: colorVoices,
        composer: composer,
        instrumentName: instrumentName,
      );

  /// Null when valid, otherwise the reason (same bounds as the engine).
  String? validate() {
    if (policy != 'draft' && policy != 'strict') return 'policy must be draft or strict';
    final layoutError = layout.validate();
    if (layoutError != null) return layoutError;
    if (pageWidth < 100 || pageWidth > 100000) return 'page width must be 100..100000';
    if (pageHeight < 100 || pageHeight > 60000) return 'page height must be 100..60000';
    if (scale < 1 || scale > 1000) return 'scale must be 1..1000';
    if (margin < 0 || margin > 500 || 2 * margin >= pageWidth || 2 * margin >= pageHeight) return 'invalid margin';
    for (final s in [spacingStaff, spacingSystem]) {
      if (s != null && (s < 0 || s > 48)) return 'spacing must be 0..48';
    }
    return null;
  }

  Map<String, dynamic> toRequest() => {
    'policy': policy,
    'title': ?title,
    'page_width': pageWidth,
    'page_height': pageHeight,
    'scale': scale,
    'margin_top': margin,
    'margin_bottom': margin,
    'margin_left': margin,
    'margin_right': margin,
    'spacing_staff': ?spacingStaff,
    'spacing_system': ?spacingSystem,
    'adjust_page_height': adjustPageHeight,
    'font': font,
    'omission_marks': omissionMarks,
    'color_provisional': colorProvisional,
    'layout': ?layout.toRequest(),
    if (colorVoices) 'color_voices': true,
    if (composer != null && composer!.isNotEmpty) 'composer': composer,
    if (instrumentName != null && instrumentName!.isNotEmpty) 'instrument_name': instrumentName,
  };
}

/// Axis-aligned box in a rendered page's SVG user units (its viewBox).
class RenderBox {
  const RenderBox(this.x, this.y, this.width, this.height);

  static RenderBox? fromJson(dynamic j) {
    if (j is! Map<String, dynamic>) return null;
    return RenderBox(
      (j['x'] as num?)?.toDouble() ?? 0,
      (j['y'] as num?)?.toDouble() ?? 0,
      (j['width'] as num?)?.toDouble() ?? 0,
      (j['height'] as num?)?.toDouble() ?? 0,
    );
  }

  final double x, y, width, height;

  bool contains(double px, double py) => px >= x && px <= x + width && py >= y && py <= y + height;
}

class RenderedPage {
  const RenderedPage({
    required this.id,
    required this.number,
    required this.file,
    required this.width,
    required this.height,
    required this.viewBox,
    this.svg,
  });

  factory RenderedPage.fromJson(Map<String, dynamic> j) => RenderedPage(
    id: j['id'] as String? ?? '',
    number: (j['number'] as num?)?.toInt() ?? 0,
    file: j['file'] as String? ?? '',
    width: (j['width'] as num?)?.toDouble() ?? 0,
    height: (j['height'] as num?)?.toDouble() ?? 0,
    viewBox: j['view_box'] as String? ?? '',
  );

  final String id; // "page-001": rendered page, not a scanned page
  final int number; // 1-based
  final String file;
  final double width;
  final double height;
  final String viewBox;

  /// SVG text, once fetched (Engine.renderedSvg).
  final String? svg;

  RenderedPage withSvg(String content) =>
      RenderedPage(id: id, number: number, file: file, width: width, height: height, viewBox: viewBox, svg: content);
}

/// One rendered note or rest and the native objects it comes from.
class RenderMapEntry {
  const RenderMapEntry({
    required this.musicXmlId,
    required this.svgId,
    required this.kind,
    required this.id,
    required this.sourceSymbolId,
    required this.sourcePageIndex,
    required this.staffIndex,
    required this.measureId,
    required this.renderedPage,
    required this.box,
    required this.mapping,
    required this.chord,
    required this.provisional,
    required this.label,
  });

  factory RenderMapEntry.fromJson(Map<String, dynamic> j) => RenderMapEntry(
    musicXmlId: j['musicxml_id'] as String? ?? '',
    svgId: j['svg_id'] as String? ?? '',
    kind: j['kind'] as String? ?? 'note',
    id: j['id'] as String? ?? '',
    sourceSymbolId: j['source_symbol_id'] as String? ?? '',
    sourcePageIndex: (j['source_page_index'] as num?)?.toInt() ?? 0,
    staffIndex: (j['staff_index'] as num?)?.toInt() ?? -1,
    measureId: j['measure_id'] as String? ?? '',
    renderedPage: (j['rendered_page'] as num?)?.toInt() ?? 0,
    box: RenderBox.fromJson(j['bbox']),
    mapping: j['mapping'] as String? ?? 'unmapped',
    chord: j['chord'] as bool? ?? false,
    provisional: j['provisional'] as bool? ?? false,
    label: j['label'] as String? ?? '',
  );

  final String musicXmlId;
  final String svgId; // "" when unmapped
  final String kind;
  final String id;
  final String sourceSymbolId;
  final int sourcePageIndex; // scanned page
  final int staffIndex;
  final String measureId;
  final int renderedPage; // 1-based rendered page, 0 when unmapped
  final RenderBox? box;
  final String mapping; // mapped | mapped_without_geometry | unmapped
  final bool chord;
  final bool provisional;
  final String label;

  bool get isMapped => mapping != 'unmapped' && svgId.isNotEmpty;
}

/// navasync.preview_render/1: the last native render (manifest, map, report).
class RenderedScore {
  const RenderedScore({
    required this.status,
    required this.revision,
    required this.renderer,
    required this.rendererVersion,
    required this.policy,
    required this.pages,
    required this.entries,
    required this.mappedNotes,
    required this.mappedRests,
    required this.unmappedIds,
    required this.provisionalMeasures,
    required this.warnings,
    required this.importWarnings,
    required this.renderWarnings,
    required this.errors,
    required this.unsupported,
    this.layout = const RenderedLayout(),
  });

  static RenderedScore? fromJson(Map<String, dynamic>? j) {
    // Step 21.5: an export render (navasync.export_render/1) has the same
    // manifest, map and report.
    if (j == null ||
        (j['format'] != 'navasync.preview_render/1' &&
            j['format'] != 'navasync.export_render/1')) {
      return null;
    }
    final manifest = j['manifest'] as Map<String, dynamic>? ?? const {};
    final map = j['map'] as Map<String, dynamic>? ?? const {};
    final report = j['report'] as Map<String, dynamic>? ?? const {};
    return RenderedScore(
      status: j['status'] as String? ?? 'empty',
      revision: j['revision'] as String? ?? '',
      renderer: manifest['renderer'] as String? ?? '',
      rendererVersion: manifest['renderer_version'] as String? ?? '',
      policy: manifest['policy'] as String? ?? 'draft',
      pages: [
        for (final p in (manifest['pages'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
          RenderedPage.fromJson(p),
      ],
      entries: [
        for (final e in (map['events'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
          RenderMapEntry.fromJson(e),
      ],
      mappedNotes: (report['mapped_notes'] as num?)?.toInt() ?? 0,
      mappedRests: (report['mapped_rests'] as num?)?.toInt() ?? 0,
      unmappedIds: _strings(report['unmapped_ids']),
      provisionalMeasures: _strings(manifest['provisional_measures']),
      warnings: _strings(manifest['warnings']),
      importWarnings: _strings(report['import_warnings']),
      renderWarnings: _strings(report['render_warnings']),
      errors: _strings(report['errors']),
      unsupported: _strings(report['unsupported_content']),
      layout: RenderedLayout.fromReport(report),
    );
  }

  final String status; // rendered | empty
  final String revision; // changes whenever the exported music changes
  final String renderer;
  final String rendererVersion;
  final String policy;
  final List<RenderedPage> pages;
  final List<RenderMapEntry> entries;
  final int mappedNotes;
  final int mappedRests;
  final List<String> unmappedIds;
  final List<String> provisionalMeasures;
  final List<String> warnings;
  final List<String> importWarnings;
  final List<String> renderWarnings;
  final List<String> errors;
  final List<String> unsupported;
  final RenderedLayout layout;

  bool get hasNotation => status == 'rendered' && pages.isNotEmpty && (mappedNotes + mappedRests) > 0;

  RenderMapEntry? bySvgId(String id) {
    for (final e in entries) {
      if (e.isMapped && e.svgId == id) return e;
    }
    return null;
  }

  /// Rendered element(s) of a native notehead / rest symbol of a scanned page.
  List<RenderMapEntry> bySourceSymbol(int sourcePage, String symbolId) =>
      [for (final e in entries) if (e.sourcePageIndex == sourcePage && e.sourceSymbolId == symbolId) e];

  /// Topmost mapped element at (x, y) of rendered page [page] (SVG units).
  RenderMapEntry? hit(int page, double x, double y) {
    for (final e in entries.reversed) {
      if (e.renderedPage == page && (e.box?.contains(x, y) ?? false)) return e;
    }
    return null;
  }
}
