// Step 16.5.3 / 16.5.4: state of the digital score preview.
//
// The native corrected musical data stays authoritative: the preview is a
// derived view (MusicXML and SVG produced by the engine from the current
// recognition). This controller only records which recognition revision a
// render came from, so that a later correction marks it outdated, and it
// discards results of renders started before a newer one.
//
// No widgets here: the engine calls are injected, so the logic is tested
// in pure Dart.

import 'package:flutter/foundation.dart';

import '../models/preview.dart';
import '../preview/svg_scene.dart';

/// Workspace viewing modes.
enum ScoreMode {
  original('Original', 'The scanned page without recognition overlays'),
  recognition('Recognition', 'The page with recognition overlays and views'),
  digital('Digital score', 'The score rendered from the recognised musical data'),
  sideBySide('Side by side', 'Original with overlays on the left, digital score on the right');

  const ScoreMode(this.label, this.description);
  final String label;
  final String description;
}

enum PreviewStatus {
  notGenerated('Not generated'),
  generatingMusicXml('Generating MusicXML…'),
  rendering('Rendering…'),
  ready('Ready'),
  readyWithWarnings('Ready with warnings'),
  outdated('Outdated'),
  failed('Failed');

  const PreviewStatus(this.label);
  final String label;
  bool get busy => this == generatingMusicXml || this == rendering;
}

/// Fit of the rendered page in the digital score pane.
enum PreviewFit { width, page }

/// Recognition-side counts at generation time (from the interpreted notes
/// and rests of the pages in scope).
class RecognitionCounts {
  const RecognitionCounts({
    this.notes = 0,
    this.rests = 0,
    this.unresolvedPitches = 0,
    this.unresolvedDurations = 0,
    this.pagesWithDurations = 0,
  });
  final int notes, rests, unresolvedPitches, unresolvedDurations, pagesWithDurations;
}

/// Statistics shown in the preview diagnostics.
class PreviewDiagnostics {
  PreviewDiagnostics({
    required this.recognizedNotes,
    required this.exportedNotes,
    required this.exportedRests,
    required this.renderedNotes,
    required this.renderedRests,
    required this.omittedNotes,
    required this.omittedRests,
    required this.unresolvedPitches,
    required this.unresolvedDurations,
    required this.provisionalMeasures,
    required this.unmapped,
    required this.renderedPages,
    required this.warnings,
    required this.draftIncomplete,
    required this.emptyReason,
  });

  factory PreviewDiagnostics.of(ScorePreview? export, RenderedScore? render, RecognitionCounts counts,
      {Map<String, int> skippedSvg = const {}}) {
    final omitted = export?.omitted ?? const <PreviewOmission>[];
    final warnings = <String>[
      ...?export?.warnings,
      for (final m in export?.missingContext ?? const <String>[]) 'missing context: $m',
      ...?render?.importWarnings,
      ...?render?.renderWarnings,
      ...?render?.unsupported.map((u) => 'not rendered: $u'),
      ...?render?.errors,
      for (final e in skippedSvg.entries) 'SVG element <${e.key}> not drawn (${e.value}×)',
    ];
    final provisional = export?.provisionalMeasures.length ?? render?.provisionalMeasures.length ?? 0;
    final omittedNotes = omitted.where((o) => o.kind == 'note').length;
    final omittedRests = omitted.where((o) => o.kind == 'rest').length;
    final rendered = render?.hasNotation ?? false;
    final String? empty = rendered
        ? null
        : counts.pagesWithDurations == 0
            ? 'No page has musical data yet: run the pipeline through Step 16 (Duration) first.'
            : (export?.events.isEmpty ?? true)
                ? 'No renderable musical events: no note or rest has both a pitch and a duration'
                    '${export?.policy == 'strict' ? ' in a complete measure (strict policy; try draft)' : ''}.'
                : 'The renderer produced no notation (see the warnings).';
    return PreviewDiagnostics(
      recognizedNotes: counts.notes,
      exportedNotes: export?.counts['notes'] ?? 0,
      exportedRests: export?.counts['rests'] ?? 0,
      renderedNotes: render?.mappedNotes ?? 0,
      renderedRests: render?.mappedRests ?? 0,
      omittedNotes: omittedNotes,
      omittedRests: omittedRests,
      unresolvedPitches: counts.unresolvedPitches,
      unresolvedDurations: counts.unresolvedDurations,
      provisionalMeasures: provisional,
      unmapped: render?.unmappedIds.length ?? 0,
      renderedPages: render?.pages.length ?? 0,
      warnings: warnings,
      draftIncomplete: (export?.policy ?? render?.policy ?? 'draft') == 'draft' &&
          (export?.status != 'complete' ||
              omitted.isNotEmpty ||
              provisional > 0 ||
              counts.unresolvedPitches > 0 ||
              counts.unresolvedDurations > 0),
      emptyReason: empty,
    );
  }

  final int recognizedNotes, exportedNotes, exportedRests, renderedNotes, renderedRests;
  final int omittedNotes, omittedRests, unresolvedPitches, unresolvedDurations, provisionalMeasures;
  final int unmapped, renderedPages;
  final List<String> warnings;

  /// Show the draft banner.
  final bool draftIncomplete;

  /// Explanation when nothing could be rendered (null otherwise).
  final String? emptyReason;

  static const draftBanner =
      'Draft score — recognition is incomplete. Some musical events may be missing or incorrect.';

  bool get hasWarnings =>
      warnings.isNotEmpty || draftIncomplete || omittedNotes + omittedRests > 0 || unmapped > 0 || emptyReason != null;

  List<String> get lines => [
        'Recognised notes: $recognizedNotes',
        'Exported: $exportedNotes notes, $exportedRests rests',
        'Rendered: $renderedNotes notes, $renderedRests rests on $renderedPages page(s)',
        'Omitted: $omittedNotes notes, $omittedRests rests',
        'Unresolved: $unresolvedPitches pitches, $unresolvedDurations durations',
        'Provisional staff-measures: $provisionalMeasures',
        if (unmapped > 0) 'Rendered without a selectable box: $unmapped',
      ];
}

/// One completed render.
class PreviewResult {
  PreviewResult({
    required this.documentKey,
    required this.sourceRevision,
    required this.scope,
    required this.export,
    required this.score,
    required this.svgPages,
    required this.counts,
  });

  final String documentKey;
  final String sourceRevision;
  final int scope; // -1: all pages with durations, else that page
  final ScorePreview? export;
  final RenderedScore score;
  final List<String> svgPages;
  final RecognitionCounts counts;
  final Map<int, SvgScene> _scenes = {};
  final Map<int, String> _sceneErrors = {};

  /// Display list of rendered page [number] (1-based), built on first use;
  /// null when the SVG cannot be drawn ([sceneError] tells why).
  SvgScene? scene(int number) {
    if (number < 1 || number > svgPages.length || _sceneErrors.containsKey(number)) return null;
    final cached = _scenes[number];
    if (cached != null) return cached;
    try {
      return _scenes[number] = buildSvgScene(svgPages[number - 1]);
    } on SvgFormatException catch (e) {
      _sceneErrors[number] = e.message;
      return null;
    }
  }

  String? sceneError(int number) => _sceneErrors[number];

  PreviewDiagnostics get diagnostics => PreviewDiagnostics.of(export, score, counts,
      skippedSvg: {for (final s in _scenes.values) ...s.skipped});
}

typedef PreviewExportFn = Future<Map<String, dynamic>> Function(int scope, Map<String, dynamic> request);
typedef PreviewRenderFn = Future<(Map<String, dynamic>, List<String>)> Function(int scope, Map<String, dynamic> request);

class PreviewController extends ChangeNotifier {
  PreviewStatus status = PreviewStatus.notGenerated;
  String? error;
  PreviewResult? result;
  ScoreMode mode = ScoreMode.recognition;
  RenderConfig config = const RenderConfig();
  PreviewFit fit = PreviewFit.width;
  bool autoRegenerate = false;

  /// Whole document (-1) or the current page only.
  bool allPages = true;

  /// Rendered page shown (1-based).
  int page = 1;

  /// Selected rendered event (MusicXML id), kept across regeneration.
  String? selectedMusicXmlId;

  int _token = 0;
  String _documentKey = '';

  bool get busy => status.busy;
  bool get outdated => status == PreviewStatus.outdated;
  int get pageCount => result?.svgPages.length ?? 0;

  /// A new document (or none): forget the preview.
  void reset(String documentKey) {
    _token++;
    _documentKey = documentKey;
    status = PreviewStatus.notGenerated;
    error = null;
    result = null;
    page = 1;
    selectedMusicXmlId = null;
    notifyListeners();
  }

  /// Called whenever the recognition changes: a render of another revision
  /// becomes outdated (it stays visible until regenerated).
  void recognitionChanged(String revision) {
    final r = result;
    if (r == null || busy) return;
    final stale = r.sourceRevision != revision;
    if (stale && status != PreviewStatus.outdated && status != PreviewStatus.failed) {
      status = PreviewStatus.outdated;
      notifyListeners();
    }
  }

  /// Exports MusicXML (draft by default) and renders it. Results of a render
  /// overtaken by a newer one, or by a document change, are discarded.
  Future<bool> generate({
    required String documentKey,
    required String revision,
    required int scope,
    required RecognitionCounts counts,
    required PreviewExportFn exportMusicXml,
    required PreviewRenderFn render,
  }) async {
    final problem = config.validate();
    if (problem != null) {
      status = PreviewStatus.failed;
      error = 'Invalid render settings: $problem';
      notifyListeners();
      return false;
    }
    final token = ++_token;
    _documentKey = documentKey;
    bool current() => token == _token && documentKey == _documentKey;
    error = null;
    status = PreviewStatus.generatingMusicXml;
    notifyListeners();
    try {
      final request = config.toRequest();
      final export = ScorePreview.fromJson(await exportMusicXml(scope, {'policy': config.policy, 'title': ?config.title}));
      if (!current()) return false;
      status = PreviewStatus.rendering;
      notifyListeners();
      final (json, svgs) = await render(scope, request);
      if (!current()) return false;
      final score = RenderedScore.fromJson(json);
      if (score == null) throw const FormatException('the engine returned no navasync.preview_render/1 result');
      result = PreviewResult(
        documentKey: documentKey,
        sourceRevision: revision,
        scope: scope,
        export: export,
        score: score,
        svgPages: svgs,
        counts: counts,
      );
      page = page.clamp(1, svgs.isEmpty ? 1 : svgs.length);
      // Keep the selection when the event still exists.
      if (selectedMusicXmlId != null && entry(selectedMusicXmlId!) == null) selectedMusicXmlId = null;
      result!.scene(page); // validate the first page now
      final d = result!.diagnostics;
      status = d.hasWarnings ? PreviewStatus.readyWithWarnings : PreviewStatus.ready;
      return true;
    } catch (e) {
      if (!current()) return false;
      status = PreviewStatus.failed;
      error = e is Exception ? e.toString().replaceFirst(RegExp(r'^\w+Exception: '), '') : '$e';
      return false;
    } finally {
      if (current()) notifyListeners();
    }
  }

  void setMode(ScoreMode m) {
    if (mode == m) return;
    mode = m;
    notifyListeners();
  }

  void setPage(int p) {
    final n = pageCount;
    final v = n == 0 ? 1 : p.clamp(1, n);
    if (v == page) return;
    page = v;
    notifyListeners();
  }

  void setConfig(RenderConfig c) {
    config = c;
    notifyListeners();
  }

  void setFit(PreviewFit f) {
    fit = f;
    notifyListeners();
  }

  void setAutoRegenerate(bool v) {
    autoRegenerate = v;
    notifyListeners();
  }

  void setAllPages(bool v) {
    allPages = v;
    notifyListeners();
  }

  // --- selection (16.5.4) ---------------------------------------------------------

  RenderMapEntry? entry(String musicXmlId) {
    for (final e in result?.score.entries ?? const <RenderMapEntry>[]) {
      if (e.musicXmlId == musicXmlId) return e;
    }
    return null;
  }

  RenderMapEntry? get selectedEntry => selectedMusicXmlId == null ? null : entry(selectedMusicXmlId!);

  /// Rendered element at (x, y) of the shown page (SVG units); selects it.
  RenderMapEntry? selectAt(double x, double y) {
    final e = result?.score.hit(page, x, y);
    selectedMusicXmlId = e?.musicXmlId;
    notifyListeners();
    return e;
  }

  /// The rendered counterpart of a recognised symbol (notehead or rest) of
  /// scanned page [sourcePage]: selects it and shows its page. Returns null
  /// (and clears the selection) when it was omitted or has no mapping.
  RenderMapEntry? selectSource(int sourcePage, String symbolId) {
    final candidates = result?.score.bySourceSymbol(sourcePage, symbolId) ?? const <RenderMapEntry>[];
    final e = candidates.where((c) => c.isMapped).firstOrNull;
    final changed = selectedMusicXmlId != e?.musicXmlId || (e != null && e.renderedPage > 0 && e.renderedPage != page);
    selectedMusicXmlId = e?.musicXmlId;
    if (e != null && e.renderedPage > 0) page = e.renderedPage;
    if (changed) notifyListeners();
    return e;
  }

  // --- persistence (derived artifacts are not saved) -----------------------------------

  Map<String, dynamic> toJson() => {
        'mode': mode.name,
        'fit': fit.name,
        'auto_regenerate': autoRegenerate,
        'all_pages': allPages,
        'render': config.toRequest()..remove('title'),
      };

  void applyJson(Map<String, dynamic>? j) {
    if (j == null) return;
    for (final m in ScoreMode.values) {
      if (m.name == j['mode']) mode = m;
    }
    for (final f in PreviewFit.values) {
      if (f.name == j['fit']) fit = f;
    }
    if (j['auto_regenerate'] is bool) autoRegenerate = j['auto_regenerate'] as bool;
    if (j['all_pages'] is bool) allPages = j['all_pages'] as bool;
    final r = j['render'];
    if (r is Map<String, dynamic>) {
      int? i(String k) => (r[k] as num?)?.toInt();
      final c = RenderConfig(
        policy: r['policy'] == 'strict' ? 'strict' : 'draft',
        pageWidth: i('page_width') ?? config.pageWidth,
        pageHeight: i('page_height') ?? config.pageHeight,
        scale: i('scale') ?? config.scale,
        margin: i('margin_top') ?? config.margin,
        spacingStaff: i('spacing_staff'),
        spacingSystem: i('spacing_system'),
        adjustPageHeight: r['adjust_page_height'] as bool? ?? config.adjustPageHeight,
        font: r['font'] as String? ?? config.font,
      );
      if (c.validate() == null) config = c;
    }
    notifyListeners();
  }
}
