// Step 21.5: PDF export options (pure; tested in test/pdf_export_test.dart).
//
// The options become two requests: the export render of the engine (paper
// size in tenths of a millimetre, margins, score scale, title and composer)
// and the PDF writer (paper in points, page numbers, fonts). Nothing here
// touches the musical data.

import '../models/score_layout.dart';

enum PaperSize {
  a4('A4', 'a4', 210, 297),
  a3('A3', 'a3', 297, 420),
  letter('US Letter', 'letter', 215.9, 279.4);

  const PaperSize(this.label, this.engineName, this.widthMm, this.heightMm);
  final String label;
  final String engineName;
  final double widthMm, heightMm;
}

enum PdfOrientation {
  portrait('Portrait'),
  landscape('Landscape');

  const PdfOrientation(this.label);
  final String label;
}

/// Mode A (clean score from the musical data) or Mode B (the scanned page
/// with edits). Mode B is not available: see [unavailableReason].
enum PdfExportMode {
  clean('Clean musical score'),
  preserveOriginal('Preserve original appearance');

  const PdfExportMode(this.label);
  final String label;

  bool get available => this == clean;

  static const unavailableReason =
      'Not available yet: MaestroVision cannot reliably erase the original notes '
      'from the scanned page and draw the edited ones in their place, so the '
      'result could show both. Use the clean score.';
}

enum PdfPageSelection { all, range }

class PdfExportOptions {
  const PdfExportOptions({
    this.fileName = 'score',
    this.paper = PaperSize.a4,
    this.orientation = PdfOrientation.portrait,
    this.marginMm = 15,
    this.scalePercent = 100,
    this.includeAnnotations = true,
    this.includeTitle = true,
    this.title = '',
    this.composer = '',
    this.pageNumbers = true,
    this.pageSelection = PdfPageSelection.all,
    this.pageRange = '',
    this.mode = PdfExportMode.clean,
    this.markOmissions = false,
  });

  final String fileName;
  final PaperSize paper;
  final PdfOrientation orientation;
  final double marginMm;
  final int scalePercent;
  final bool includeAnnotations;
  final bool includeTitle;
  final String title;
  final String composer;
  final bool pageNumbers;
  final PdfPageSelection pageSelection;

  /// "1-3, 5" (1-based pages of the exported score).
  final String pageRange;
  final PdfExportMode mode;

  /// Draw "N omitted" where events could not be exported (off: the dialog
  /// reports them instead).
  final bool markOmissions;

  static const minMarginMm = 5.0, maxMarginMm = 40.0;
  static const minScale = 50, maxScale = 150;

  PdfExportOptions copyWith({
    String? fileName,
    PaperSize? paper,
    PdfOrientation? orientation,
    double? marginMm,
    int? scalePercent,
    bool? includeAnnotations,
    bool? includeTitle,
    String? title,
    String? composer,
    bool? pageNumbers,
    PdfPageSelection? pageSelection,
    String? pageRange,
    PdfExportMode? mode,
    bool? markOmissions,
  }) => PdfExportOptions(
    fileName: fileName ?? this.fileName,
    paper: paper ?? this.paper,
    orientation: orientation ?? this.orientation,
    marginMm: marginMm ?? this.marginMm,
    scalePercent: scalePercent ?? this.scalePercent,
    includeAnnotations: includeAnnotations ?? this.includeAnnotations,
    includeTitle: includeTitle ?? this.includeTitle,
    title: title ?? this.title,
    composer: composer ?? this.composer,
    pageNumbers: pageNumbers ?? this.pageNumbers,
    pageSelection: pageSelection ?? this.pageSelection,
    pageRange: pageRange ?? this.pageRange,
    mode: mode ?? this.mode,
    markOmissions: markOmissions ?? this.markOmissions,
  );

  double get widthMm =>
      orientation == PdfOrientation.portrait ? paper.widthMm : paper.heightMm;
  double get heightMm =>
      orientation == PdfOrientation.portrait ? paper.heightMm : paper.widthMm;

  /// Bottom margin: room for the page number when it is printed.
  double get bottomMarginMm =>
      pageNumbers ? (marginMm < 12 ? 12 : marginMm) : marginMm;

  /// "Bach – Invention 1.pdf": no path separators or reserved characters,
  /// always ending in ".pdf".
  String get sanitizedFileName => sanitizePdfFileName(fileName);

  /// Null when valid, otherwise the reason (English, for the dialog).
  String? validate() {
    if (!mode.available) return PdfExportMode.unavailableReason;
    if (sanitizePdfFileName(fileName) == '.pdf') return 'Enter a file name.';
    if (!(marginMm >= minMarginMm && marginMm <= maxMarginMm)) {
      return 'Margins must be between ${minMarginMm.round()} and ${maxMarginMm.round()} mm.';
    }
    if (scalePercent < minScale || scalePercent > maxScale) {
      return 'Score scale must be between $minScale% and $maxScale%.';
    }
    if (pageSelection == PdfPageSelection.range) {
      final (_, error) = parsePageRanges(pageRange, null);
      if (error != null) return error;
    }
    return null;
  }

  /// The engine's export render request (navasync_c.h,
  /// ns_session_render_export). Clean output: no provisional colours, no
  /// voice colours, no part labels, no renderer footer (page numbers are
  /// drawn by the PDF writer).
  Map<String, dynamic> toRenderRequest({
    ScoreLayoutConfig layout = ScoreLayoutConfig.automatic,
  }) {
    int tenths(double mm) => (mm * 10).round();
    final hasTitle = includeTitle && title.trim().isNotEmpty;
    final hasComposer = includeTitle && composer.trim().isNotEmpty;
    return {
      'policy': 'draft',
      'omission_marks': markOmissions,
      'color_provisional': false,
      'color_voices': false,
      'part_names': false,
      'page_width': tenths(widthMm),
      'page_height': tenths(heightMm),
      'scale': scalePercent,
      'margin_top': tenths(marginMm),
      'margin_bottom': tenths(bottomMarginMm),
      'margin_left': tenths(marginMm),
      'margin_right': tenths(marginMm),
      'adjust_page_height': false,
      'font': 'Leipzig',
      'header': hasTitle || hasComposer ? 'auto' : 'none',
      'footer': 'none',
      'title': hasTitle ? title.trim() : '',
      if (hasComposer) 'composer': composer.trim(),
      'layout': ?layout.toRequest(),
    };
  }

  /// The PDF writer request (navasync_c.h, ns_pdf_write).
  Map<String, dynamic> toPdfRequest(Map<String, String> fonts) => {
    'paper': paper.engineName,
    'orientation': orientation.name,
    'page_numbers': pageNumbers,
    'page_number_format': '{n} / {N}',
    // The middle of the bottom margin, in points.
    'page_number_offset_pt': bottomMarginMm / 2 * 72 / 25.4,
    'page_number_size_pt': 9,
    'fonts': fonts,
  };

  @override
  bool operator ==(Object other) =>
      other is PdfExportOptions &&
      other.fileName == fileName &&
      other.paper == paper &&
      other.orientation == orientation &&
      other.marginMm == marginMm &&
      other.scalePercent == scalePercent &&
      other.includeAnnotations == includeAnnotations &&
      other.includeTitle == includeTitle &&
      other.title == title &&
      other.composer == composer &&
      other.pageNumbers == pageNumbers &&
      other.pageSelection == pageSelection &&
      other.pageRange == pageRange &&
      other.mode == mode &&
      other.markOmissions == markOmissions;

  @override
  int get hashCode => Object.hash(
    fileName,
    paper,
    orientation,
    marginMm,
    scalePercent,
    includeAnnotations,
    includeTitle,
    title,
    composer,
    pageNumbers,
    pageSelection,
    pageRange,
    mode,
    markOmissions,
  );

  /// Same PDF content (the file name does not change the document).
  bool sameContent(PdfExportOptions o) => copyWith(fileName: o.fileName) == o;
}

String sanitizePdfFileName(String name) {
  var n = name.trim();
  if (n.toLowerCase().endsWith('.pdf')) n = n.substring(0, n.length - 4);
  n = n
      .replaceAll(RegExp(r'[\\/:*?"<>|\x00-\x1F]'), '_')
      .replaceAll(RegExp(r'^\.+'), '')
      .trim();
  if (n.length > 120) n = n.substring(0, 120).trim();
  return '$n.pdf';
}

/// Parses "1-3, 5, 7-" into sorted 1-based pages. With [pageCount], pages
/// must exist and an open range ("7-") ends at the last page; without it
/// only the syntax is checked. Returns (pages, null) or (null, error).
(List<int>?, String?) parsePageRanges(String text, int? pageCount) {
  final t = text.trim();
  if (t.isEmpty) return (null, 'Enter the pages to export, e.g. 1-3, 5.');
  final pages = <int>{};
  for (final raw in t.split(',')) {
    final part = raw.trim();
    final m = RegExp(r'^(\d+)\s*(?:-\s*(\d*))?$').firstMatch(part);
    if (m == null) {
      return (null, 'Invalid page range "$part": use e.g. 1-3, 5.');
    }
    final from = int.parse(m.group(1)!);
    final open = m.group(2) != null && m.group(2)!.isEmpty;
    final to = m.group(2) == null
        ? from
        : open
        ? (pageCount ?? from)
        : int.parse(m.group(2)!);
    if (from < 1 || to < from) return (null, 'Invalid page range "$part".');
    if (pageCount != null && to > pageCount) {
      return (
        null,
        'Page $to does not exist: the score has $pageCount page${pageCount == 1 ? '' : 's'}.',
      );
    }
    if (to - from > 10000) return (null, 'Page range "$part" is too long.');
    for (var p = from; p <= to; p++) {
      pages.add(p);
    }
  }
  return (pages.toList()..sort(), null);
}
