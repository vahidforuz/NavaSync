// Step 21.5: PDF export of the digital score (Mode A, clean score).
//
// The current musical data (every edit included) is rendered again by the
// engine at the chosen paper size, without replacing the render the editor
// shows; annotations are composed on the rendered pages as vector ink; the
// engine writes the pages as a vector PDF with embedded fonts. Nothing here
// changes the score, the annotations or the imported file, and nothing is
// sent anywhere: the export is offline.

import 'dart:io';

import 'package:flutter/painting.dart' show Size;
import 'package:flutter/services.dart' show rootBundle;
import 'package:path/path.dart' as p;

import '../models/preview.dart';
import '../native/bindings.dart' show NsStatus;
import '../native/engine.dart';
import '../state/annotations.dart';
import '../state/app_state.dart';
import 'annotation_svg.dart';
import 'pdf_export_options.dart';

/// Exported pages ready to write: the render of the options they came from.
class PdfExportPlan {
  PdfExportPlan({
    required this.options,
    required this.svgPages,
    required this.pageNumbers,
    required this.totalPages,
    required this.warnings,
    required this.annotationsPlaced,
  });

  final PdfExportOptions options;

  /// SVG of each page to write (annotations composed when included).
  final List<String> svgPages;

  /// 1-based numbers, in the exported score, of [svgPages].
  final List<int> pageNumbers;
  final int totalPages;

  /// Content that is not in the PDF or may not look as on screen (English).
  final List<String> warnings;
  final int annotationsPlaced;
}

class PdfExportException implements Exception {
  PdfExportException(this.message);
  final String message;
  @override
  String toString() => message;
}

/// Asset names of the fonts of [PdfExportOptions.toPdfRequest], by role.
const pdfFontAssets = {
  'serif': 'LiberationSerif-Regular.ttf',
  'serif_bold': 'LiberationSerif-Bold.ttf',
  'serif_italic': 'LiberationSerif-Italic.ttf',
  'serif_bold_italic': 'LiberationSerif-BoldItalic.ttf',
  'sans': 'LiberationSans-Regular.ttf',
  'music': 'Leipzig.ttf',
};

/// Copies the bundled PDF fonts to a cache folder once (the native writer
/// reads fonts from files) and returns their paths by role. A font that
/// cannot be loaded is left out: the writer then uses a standard PDF font
/// and reports it.
Future<Map<String, String>> materializePdfFonts({Directory? into}) async {
  final dir =
      into ??
      Directory(p.join(Directory.systemTemp.path, 'navasync_pdf_fonts'));
  await dir.create(recursive: true);
  final out = <String, String>{};
  for (final MapEntry(key: role, value: name) in pdfFontAssets.entries) {
    try {
      final data = await rootBundle.load('assets/fonts/$name');
      final file = File(p.join(dir.path, name));
      if (!await file.exists() || await file.length() != data.lengthInBytes) {
        final part = File('${file.path}.part');
        await part.writeAsBytes(
          data.buffer.asUint8List(data.offsetInBytes, data.lengthInBytes),
          flush: true,
        );
        await part.rename(file.path);
      }
      out[role] = file.path;
    } on Exception {
      // Reported by the writer ("standard PDF font used").
    }
  }
  return out;
}

/// Builds and writes PDF exports of [state]'s digital score.
class PdfExporter {
  PdfExporter(this.state);

  final AppState state;

  /// The render the editor shows (for the annotation ink scale and title).
  PreviewResult? get _screen => state.preview.result;

  bool get canExport =>
      state.engine != null && state.hasDocument && _screen != null;

  /// A file name from the document ("scan.pdf" → "scan").
  String defaultFileName() {
    final path = state.documentPath;
    return path == null ? 'score' : p.basenameWithoutExtension(path);
  }

  String defaultTitle() => (state.preview.config.title ?? '').trim();

  /// Renders the current score with [o] (worker isolate) and prepares the
  /// selected pages.
  Future<PdfExportPlan> prepare(PdfExportOptions o) async {
    final invalid = o.validate();
    if (invalid != null) throw PdfExportException(invalid);
    final engine = state.engine;
    final screen = _screen;
    if (engine == null || screen == null || !state.hasDocument) {
      throw PdfExportException(
        'There is no digital score to export: open a document and show the digital score first.',
      );
    }
    final scope = screen.scope;
    final config = state.preview.config;
    final request = o.toRenderRequest(layout: config.layout)
      ..['policy'] = config.policy;
    final ScorePreview? export;
    final RenderedScore? score;
    final List<String> svgs;
    try {
      export = ScorePreview.fromJson(
        await engine.previewMusicXmlAsync(scope, request),
      );
      final (json, pages) = await engine.renderExportAsync(scope, request);
      score = RenderedScore.fromJson(json);
      svgs = pages;
    } on EngineException catch (e) {
      throw PdfExportException('The score could not be rendered: ${e.message}');
    }
    if (score == null || export == null) {
      throw PdfExportException('The engine returned no rendered score.');
    }
    if (svgs.isEmpty) {
      throw PdfExportException(
        'The score is empty: there are no notes or rests with a known pitch and duration to export.',
      );
    }
    final total = svgs.length;
    final List<int> selected;
    if (o.pageSelection == PdfPageSelection.range) {
      final (pages, error) = parsePageRanges(o.pageRange, total);
      if (error != null) throw PdfExportException(error);
      selected = pages!;
    } else {
      selected = [for (var i = 1; i <= total; i++) i];
    }

    final warnings = <String>[];
    final omitted = export.omitted.length;
    if (omitted > 0) {
      warnings.add(
        '$omitted event${omitted == 1 ? ' is' : 's are'} not in the PDF: '
        'their pitch or duration is unknown, or the notation is not supported '
        '(see Diagnostics).',
      );
    }
    final unmapped = score.unmappedIds.length;
    if (unmapped > 0) {
      warnings.add(
        '$unmapped event${unmapped == 1 ? '' : 's'} could not be placed by the renderer.',
      );
    }

    // The same render as a PreviewResult: staff slots and scenes for the
    // annotation anchors.
    final rendered = PreviewResult(
      documentKey: state.documentPath ?? '',
      sourceRevision: '',
      scope: scope,
      export: export,
      score: score,
      svgPages: svgs,
      counts: const RecognitionCounts(),
      request: request,
    );
    final out = <String>[];
    var placed = 0;
    if (o.includeAnnotations) {
      final annotations = state.annotations;
      final stats = AnnotationExportStats();
      // Ink keeps its size relative to the music: units per staff space
      // grow with the render scale.
      final screenScale = (screen.request['scale'] as num?)?.toDouble() ?? 40;
      final inkScale = o.scalePercent / screenScale;
      final slotsByPage = {
        for (var i = 1; i <= total; i++) i: staffSlotsOf(rendered, i),
      };
      for (final n in selected) {
        final scene = rendered.scene(n);
        if (scene == null) {
          throw PdfExportException(
            'Page $n cannot be read: ${rendered.sceneError(n) ?? 'invalid SVG'}',
          );
        }
        out.add(
          composeAnnotatedSvg(
            svgs[n - 1],
            annotations,
            page: n,
            size: Size(scene.width, scene.height),
            score: score,
            slots: slotsByPage[n]!,
            viewBoxOrigin: scene.viewBoxOrigin,
            inkScale: inkScale,
            stats: stats,
          ),
        );
      }
      placed = stats.placed;
      final missing = unplacedAnnotations(annotations, rendered, slotsByPage);
      if (missing > 0) {
        warnings.add(
          '$missing annotation${missing == 1 ? '' : 's'} could not be placed: '
          'the measure or note ${missing == 1 ? 'it is' : 'they are'} attached to is not in the exported score.',
        );
      }
      if (stats.pageAnchored > 0 && !_sameLayout(screen, rendered)) {
        warnings.add(
          'Annotations attached to a whole page keep their place on the page; '
          'the exported pages are laid out differently from the screen, so '
          'check them in the preview.',
        );
      }
    } else {
      out.addAll([for (final n in selected) svgs[n - 1]]);
    }
    return PdfExportPlan(
      options: o,
      svgPages: out,
      pageNumbers: selected,
      totalPages: total,
      warnings: warnings,
      annotationsPlaced: placed,
    );
  }

  /// Writes [plan] to [path] (replaced only when the export succeeds).
  /// Returns the warnings of the writer (fonts, unsupported content).
  Future<List<String>> write(PdfExportPlan plan, String path) async {
    final fonts = await materializePdfFonts();
    try {
      final report = await NativeEngine.writePdf(
        plan.options.toPdfRequest(fonts),
        plan.svgPages,
        path,
      );
      return [for (final w in (report['warnings'] as List? ?? const [])) '$w'];
    } on EngineException catch (e) {
      throw PdfExportException(
        e.code == NsStatus.io
            ? 'The PDF could not be saved: ${e.message}'
            : 'The PDF could not be created: ${e.message}',
      );
    }
  }

  /// Writes [plan] to a temporary file (preview, share, print).
  Future<(String, List<String>)> writeTemporary(PdfExportPlan plan) async {
    final dir = await Directory.systemTemp.createTemp('navasync_pdf_');
    final path = p.join(dir.path, plan.options.sanitizedFileName);
    return (path, await write(plan, path));
  }

  /// Same pages: paper, scale, margins and page count. Otherwise
  /// page-anchored annotations keep their place on the paper while the
  /// music under them moves.
  bool _sameLayout(PreviewResult a, PreviewResult b) {
    if (a.svgPages.length != b.svgPages.length) return false;
    const keys = [
      'page_width', 'page_height', 'scale', //
      'margin_top', 'margin_bottom', 'margin_left', 'margin_right',
    ];
    return keys.every((k) => a.request[k] == b.request[k]);
  }
}

/// Visible digital-score annotations whose anchor is on no exported page.
int unplacedAnnotations(
  AnnotationController annotations,
  PreviewResult rendered,
  Map<int, List<StaffSlot>> slotsByPage,
) {
  var missing = 0;
  for (final a in annotations.items) {
    if (a.document != 'digital' || !annotations.canSee(a.layerId)) continue;
    var found = false;
    for (var n = 1; n <= rendered.svgPages.length && !found; n++) {
      final scene = rendered.scene(n);
      if (scene == null) continue;
      found =
          annotations.resolve(
            a,
            document: 'digital',
            page: n,
            size: Size(scene.width, scene.height),
            score: rendered.score,
            slots: slotsByPage[n]!,
          ) !=
          null;
    }
    if (!found) missing++;
  }
  return missing;
}
