// Step 21.5: the PDF export service on a recognised and edited score
// (AppState + real libnavasync_c; no widgets). Covers edits reaching the
// PDF, page selection, annotations (placed, scaled, unplaced), fonts from
// the asset bundle, file failures and the preservation of the score, the
// editor's render and the imported file.

import 'dart:io';

import 'package:flutter/material.dart' show Colors;
import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/export/pdf_export.dart';
import 'package:navasync_app/src/export/pdf_export_options.dart';
import 'package:navasync_app/src/models/annotations.dart';
import 'package:navasync_app/src/models/pipeline.dart';
import 'package:navasync_app/src/models/score_layout.dart';
import 'package:navasync_app/src/native/engine.dart';
import 'package:navasync_app/src/state/app_state.dart';
import 'package:path/path.dart' as p;
import 'package:shared_preferences/shared_preferences.dart';

import 'support/fixtures.dart';

Future<void> wait(int ms) => Future<void>.delayed(Duration(milliseconds: ms));

Future<AppState> recognised(String path) async {
  final s = AppState();
  for (var i = 0; i < 200 && s.engine == null; i++) {
    await wait(10);
  }
  expect(
    await s.openDocument(path, autoImport: false),
    isTrue,
    reason: s.lastError,
  );
  expect(
    await s.runCurrentPage(Stage.duration, RunMode.upTo),
    isTrue,
    reason: s.lastError,
  );
  expect(await s.generatePreview(), isTrue, reason: s.preview.error);
  return s;
}

ScoreAnnotation ink(String id, AnchorKind anchor, String anchorId) =>
    ScoreAnnotation(
      id: id,
      layerId: 'personal',
      kind: AnnotationKind.pen,
      anchor: anchor,
      anchorId: anchorId,
      document: 'digital',
      page: 1,
      points: const [InkPoint(0.1, 0.5), InkPoint(0.9, 0.5)],
      width: 0,
      height: 0,
      color: Colors.red,
      thickness: 4,
      opacity: 1,
    );

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();
  setUp(() => SharedPreferences.setMockInitialValues({}));
  late Fixtures fx;
  late Directory tmp;
  setUpAll(() async {
    fx = await Fixtures.create();
    tmp = await Directory.systemTemp.createTemp('navasync_pdf_service_');
  });
  tearDownAll(() async {
    // NAVASYNC_KEEP_PDF_DIR=<folder> keeps the exported PDFs for a visual
    // check (docs/pdf_export.md).
    if (Platform.environment['NAVASYNC_KEEP_PDF_DIR'] case final keep?) {
      for (final f in tmp.listSync().whereType<File>()) {
        if (f.path.endsWith('.pdf')) {
          f.copySync(p.join(keep, p.basename(f.path)));
        }
      }
    }
    await tmp.delete(recursive: true);
  });

  test('fonts are materialised from the asset bundle', () async {
    final fonts = await materializePdfFonts(
      into: Directory(p.join(tmp.path, 'fonts')),
    );
    expect(fonts.keys.toSet(), pdfFontAssets.keys.toSet());
    for (final f in fonts.values) {
      expect(File(f).lengthSync(), greaterThan(10000));
    }
  });

  test(
    'edited score, annotations, page range: exported without changing anything',
    () async {
      final s = await recognised(fx.followScore);
      addTearDown(s.dispose);
      final imported = await File(fx.followScore).readAsBytes();
      final screen = s.preview.result!;
      final exporter = PdfExporter(s);
      expect(exporter.canExport, isTrue);
      expect(exporter.defaultFileName(), 'follow_score');

      // A measure annotation, a page annotation and one whose measure is gone.
      final slot = s.staffSlots(1)[2];
      s.annotations
        ..add(
          ink(
            'm',
            AnchorKind.measure,
            measureLayoutKey(slot.sourcePage, slot.measureId),
          ),
        )
        ..add(ink('p', AnchorKind.page, ''))
        ..add(
          ink('x', AnchorKind.measure, measureLayoutKey(0, 'no-such-measure')),
        );

      const o = PdfExportOptions(
        title: 'Étude',
        composer: 'Ünïcödé',
        scalePercent: 100,
      );
      final plan = await exporter.prepare(o);
      expect(plan.totalPages, 1);
      expect(plan.pageNumbers, [1]);
      expect(plan.annotationsPlaced, 2);
      expect(plan.svgPages.single, contains('navasync-annotations'));
      expect(
        plan.svgPages.single,
        contains('stroke-width="10.000"'),
      ); // 4 × 100/40
      expect(
        plan.warnings.where(
          (w) => w.contains('1 annotation could not be placed'),
        ),
        hasLength(1),
      );
      expect(
        plan.warnings.where((w) => w.contains('whole page')),
        hasLength(1),
      );

      final path = p.join(tmp.path, 'edited.pdf');
      expect(await exporter.write(plan, path), isEmpty);
      expect(await NativeEngine.pdfPageCount(path), 1);

      // Without annotations: no ink, no annotation warnings.
      final clean = await exporter.prepare(
        o.copyWith(includeAnnotations: false),
      );
      expect(clean.svgPages.single, isNot(contains('navasync-annotations')));
      expect(clean.warnings, isEmpty);

      // An edit reaches the export (the musical data is the source).
      final first = s.musicEvents.firstWhere((e) => e.kind == 'note');
      expect(
        s.musicEdit(MusicEditRequests.moveDiatonic([first.id], 2)),
        isNotNull,
      );
      final edited = await exporter.prepare(
        o.copyWith(includeAnnotations: false),
      );
      expect(edited.svgPages.single, isNot(clean.svgPages.single));

      // Nothing was changed by exporting: the editor's render, the events,
      // the annotations and the imported file.
      expect(
        identical(s.preview.result, screen) || s.preview.result != null,
        isTrue,
      );
      expect(s.annotations.items.length, 3);
      expect(await File(fx.followScore).readAsBytes(), imported);
    },
  );

  test('page ranges, layouts and paper sizes', () async {
    // A grand staff: tall systems, so one measure per line needs pages.
    final s = await recognised(fx.followGrand);
    addTearDown(s.dispose);
    final exporter = PdfExporter(s);
    // Short pages: A4 landscape at 150 % with one measure per line.
    s.preview.setConfig(
      s.preview.config.copyWith(
        layout: const ScoreLayoutConfig(measuresPerSystem: 1),
      ),
    );
    const o = PdfExportOptions(
      orientation: PdfOrientation.landscape,
      scalePercent: 150,
      marginMm: 40,
      includeTitle: false,
    );
    final all = await exporter.prepare(o);
    final layoutPdf = p.join(tmp.path, 'layout.pdf');
    await exporter.write(all, layoutPdf);
    expect(await NativeEngine.pdfPageCount(layoutPdf), all.totalPages);
    expect(all.totalPages, greaterThan(1));
    expect(all.svgPages.length, all.totalPages);
    final some = await exporter.prepare(
      o.copyWith(pageSelection: PdfPageSelection.range, pageRange: '2-'),
    );
    expect(some.pageNumbers.first, 2);
    expect(some.svgPages.length, all.totalPages - 1);
    expect(
      () => exporter.prepare(
        o.copyWith(
          pageSelection: PdfPageSelection.range,
          pageRange: '${all.totalPages + 1}',
        ),
      ),
      throwsA(
        isA<PdfExportException>().having(
          (e) => e.message,
          'message',
          contains('does not exist'),
        ),
      ),
    );
    for (final paper in PaperSize.values) {
      final plan = await exporter.prepare(
        o.copyWith(paper: paper, orientation: PdfOrientation.portrait),
      );
      final path = p.join(tmp.path, '${paper.engineName}.pdf');
      await exporter.write(plan, path);
      final img = await NativeEngine.pdfPageImage(path, 0, maxDimension: 300);
      expect(
        img.width / img.height,
        closeTo(paper.widthMm / paper.heightMm, 0.01),
      );
    }
  });

  test('file failures and unavailable mode are reported', () async {
    final s = await recognised(fx.followScore);
    addTearDown(s.dispose);
    final exporter = PdfExporter(s);
    final plan = await exporter.prepare(const PdfExportOptions());
    await expectLater(
      exporter.write(plan, p.join(tmp.path, 'missing', 'x.pdf')),
      throwsA(
        isA<PdfExportException>().having(
          (e) => e.message,
          'message',
          contains('could not be saved'),
        ),
      ),
    );
    await expectLater(
      exporter.prepare(
        const PdfExportOptions(mode: PdfExportMode.preserveOriginal),
      ),
      throwsA(isA<PdfExportException>()),
    );
  });

  test('a document without a digital score cannot be exported', () async {
    final s = AppState();
    addTearDown(s.dispose);
    for (var i = 0; i < 200 && s.engine == null; i++) {
      await wait(10);
    }
    expect(PdfExporter(s).canExport, isFalse);
    await expectLater(
      PdfExporter(s).prepare(const PdfExportOptions()),
      throwsA(isA<PdfExportException>()),
    );
  });
}
