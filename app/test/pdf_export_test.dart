// Step 21.5: PDF export options (pure) and the export pipeline through the
// real libnavasync_c (Dart FFI, worker isolates; no widgets, no mocks).

import 'dart:io';

import 'package:flutter/material.dart' show Colors, Size;
import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/export/annotation_svg.dart';
import 'package:navasync_app/src/export/pdf_export_options.dart';
import 'package:navasync_app/src/models/annotations.dart';
import 'package:navasync_app/src/models/preview.dart';
import 'package:navasync_app/src/state/annotations.dart';
import 'package:navasync_app/src/state/app_state.dart' show staffSlotsOf;
import 'package:navasync_app/src/state/preview_controller.dart';
import 'package:navasync_app/src/models/pipeline.dart';
import 'package:navasync_app/src/native/engine.dart';
import 'package:path/path.dart' as p;

import 'support/fixtures.dart';

Map<String, String> repositoryFonts() {
  // The bundled assets, read in place (the app copies them from its bundle).
  final dir = p.join(Directory.current.path, 'assets', 'fonts');
  return {
    'serif': p.join(dir, 'LiberationSerif-Regular.ttf'),
    'serif_bold': p.join(dir, 'LiberationSerif-Bold.ttf'),
    'serif_italic': p.join(dir, 'LiberationSerif-Italic.ttf'),
    'serif_bold_italic': p.join(dir, 'LiberationSerif-BoldItalic.ttf'),
    'sans': p.join(dir, 'LiberationSans-Regular.ttf'),
    'music': p.join(dir, 'Leipzig.ttf'),
  };
}

void main() {
  group('options', () {
    test('defaults: A4 portrait, clean mode, valid', () {
      const o = PdfExportOptions();
      expect(o.paper, PaperSize.a4);
      expect(o.orientation, PdfOrientation.portrait);
      expect(o.mode, PdfExportMode.clean);
      expect(o.validate(), isNull);
      expect(o.widthMm, 210);
      expect(o.heightMm, 297);
    });

    test('orientation swaps the paper sides', () {
      for (final paper in PaperSize.values) {
        final o = PdfExportOptions(
          paper: paper,
          orientation: PdfOrientation.landscape,
        );
        expect(o.widthMm, paper.heightMm);
        expect(o.heightMm, paper.widthMm);
      }
      expect(PaperSize.letter.widthMm, closeTo(215.9, 1e-9));
      expect(PaperSize.a3.heightMm, 420);
    });

    test(
      'Mode B (preserve original appearance) is unavailable and refused',
      () {
        expect(PdfExportMode.preserveOriginal.available, isFalse);
        const o = PdfExportOptions(mode: PdfExportMode.preserveOriginal);
        expect(o.validate(), PdfExportMode.unavailableReason);
      },
    );

    test('validation of name, margins, scale and pages', () {
      expect(
        const PdfExportOptions(fileName: '  ').validate(),
        'Enter a file name.',
      );
      expect(
        const PdfExportOptions(fileName: '.pdf').validate(),
        'Enter a file name.',
      );
      expect(
        const PdfExportOptions(marginMm: 2).validate(),
        contains('Margins'),
      );
      expect(
        const PdfExportOptions(marginMm: 41).validate(),
        contains('Margins'),
      );
      expect(
        const PdfExportOptions(scalePercent: 49).validate(),
        contains('scale'),
      );
      expect(
        const PdfExportOptions(scalePercent: 151).validate(),
        contains('scale'),
      );
      expect(
        const PdfExportOptions(pageSelection: PdfPageSelection.range)
            .validate(),
        contains('Enter the pages'),
      );
      expect(
        const PdfExportOptions(
          pageSelection: PdfPageSelection.range,
          pageRange: '2-',
        ).validate(),
        isNull,
      );
    });

    test('file names are sanitised and end in .pdf', () {
      expect(sanitizePdfFileName('score'), 'score.pdf');
      expect(sanitizePdfFileName('score.PDF'), 'score.pdf');
      expect(
        sanitizePdfFileName('a/b\\c:d*e?f"g<h>i|j'),
        'a_b_c_d_e_f_g_h_i_j.pdf',
      );
      expect(sanitizePdfFileName('..hidden'), 'hidden.pdf');
      expect(sanitizePdfFileName('Étude №1 – Flöte'), 'Étude №1 – Flöte.pdf');
      expect(sanitizePdfFileName('x' * 300).length, 124);
    });

    test('page ranges', () {
      expect(parsePageRanges('1-3, 5', 6).$1, [1, 2, 3, 5]);
      expect(parsePageRanges('5, 1-2, 2', 6).$1, [1, 2, 5]);
      expect(parsePageRanges('4-', 6).$1, [4, 5, 6]);
      expect(parsePageRanges(' 2 - 3 ', 6).$1, [2, 3]);
      expect(parsePageRanges('7', 6).$2, contains('does not exist'));
      expect(parsePageRanges('3-1', 6).$2, contains('Invalid'));
      expect(parsePageRanges('0', 6).$2, contains('Invalid'));
      expect(parsePageRanges('a', 6).$2, contains('Invalid'));
      expect(parsePageRanges('1,,2', 6).$2, contains('Invalid'));
      expect(parsePageRanges('', 6).$2, contains('Enter'));
      expect(parsePageRanges('1-3', null).$1, [1, 2, 3]);
    });

    test('render request: paper in tenths of mm, margins, scale, header', () {
      const o = PdfExportOptions(
        paper: PaperSize.letter,
        orientation: PdfOrientation.landscape,
        marginMm: 20,
        scalePercent: 80,
        title: ' Étude ',
        composer: 'Ünïcödé',
        pageNumbers: false,
      );
      final r = o.toRenderRequest(
        layout: const ScoreLayoutConfig(measuresPerSystem: 3),
      );
      expect(r['page_width'], 2794);
      expect(r['page_height'], 2159);
      expect(r['margin_left'], 200);
      expect(r['margin_bottom'], 200);
      expect(r['scale'], 80);
      expect(r['title'], 'Étude');
      expect(r['composer'], 'Ünïcödé');
      expect(r['header'], 'auto');
      expect(r['footer'], 'none');
      expect(r['color_provisional'], isFalse);
      expect(r['color_voices'], isFalse);
      expect(r['omission_marks'], isFalse);
      expect(r['part_names'], isFalse);
      expect((r['layout'] as Map)['measures_per_system'], 3);
    });

    test('render request without title, composer or layout', () {
      const o = PdfExportOptions(
        title: 'T',
        composer: 'C',
        includeTitle: false,
      );
      final r = o.toRenderRequest();
      expect(r['header'], 'none');
      expect(r['title'], '');
      expect(r.containsKey('composer'), isFalse);
      expect(r.containsKey('layout'), isFalse);
    });

    test('page numbers reserve a bottom margin', () {
      const o = PdfExportOptions(marginMm: 5);
      expect(o.bottomMarginMm, 12);
      expect(o.toRenderRequest()['margin_bottom'], 120);
      expect(o.copyWith(pageNumbers: false).bottomMarginMm, 5);
      final pdf = o.toPdfRequest(const {'serif': '/f.ttf'});
      expect(pdf['paper'], 'a4');
      expect(pdf['orientation'], 'portrait');
      expect(pdf['page_numbers'], isTrue);
      expect(pdf['page_number_offset_pt'], closeTo(6 * 72 / 25.4, 1e-9));
      expect((pdf['fonts'] as Map)['serif'], '/f.ttf');
    });

    test('equality: the file name does not change the content', () {
      const a = PdfExportOptions(fileName: 'a');
      expect(a.sameContent(a.copyWith(fileName: 'b')), isTrue);
      expect(a.sameContent(a.copyWith(scalePercent: 90)), isFalse);
      expect(a == a.copyWith(), isTrue);
      expect(a.hashCode, a.copyWith().hashCode);
    });
  });

  group('native export (libnavasync_c)', () {
    late Fixtures fx;
    late Directory tmp;
    setUpAll(() async {
      fx = await Fixtures.create();
      tmp = await Directory.systemTemp.createTemp('navasync_pdf_test_');
    });
    tearDownAll(() => tmp.delete(recursive: true));

    Future<NativeEngine> opened() async {
      final e = NativeEngine.create();
      await e.open(fx.followScore);
      await e.run(0, Stage.duration, RunMode.upTo);
      return e;
    }

    test('export render → vector PDF → preview, data unchanged', () async {
      final e = await opened();
      addTearDown(e.dispose);
      final before = e.musicEdit(0, {'op': 'list'});
      const o = PdfExportOptions(title: 'Étude', composer: 'Ünïcödé');
      final (json, svgs) = await e.renderExportAsync(0, o.toRenderRequest());
      expect(json['format'], 'navasync.export_render/1');
      expect(json['status'], 'rendered');
      expect(json.containsKey('svg'), isFalse);
      expect(svgs, hasLength(1));
      expect(svgs.first, contains('Ünïcödé'));
      // The editor's render is not replaced by an export.
      expect(e.renderedPageCount(), -1);

      final path = p.join(tmp.path, 'out.pdf');
      final report = await NativeEngine.writePdf(
        o.toPdfRequest(repositoryFonts()),
        svgs,
        path,
      );
      expect(report['pages'], 1);
      expect(report['warnings'], isEmpty);
      expect(report['skipped'], isEmpty);
      expect(await File(path).length(), report['bytes']);
      expect(
        String.fromCharCodes((await File(path).openRead(0, 5).first)),
        '%PDF-',
      );
      expect(await NativeEngine.pdfPageCount(path), 1);
      final img = await NativeEngine.pdfPageImage(path, 0, maxDimension: 400);
      expect(img.height, 400);
      expect(img.width / img.height, closeTo(210 / 297, 0.01));
      expect(e.musicEdit(0, {'op': 'list'}), before);
    });

    test(
      'landscape A3 with one measure per line: several systems, all notes',
      () async {
        final e = await opened();
        addTearDown(e.dispose);
        const o = PdfExportOptions(
          paper: PaperSize.a3,
          orientation: PdfOrientation.landscape,
        );
        final (json, svgs) = await e.renderExportAsync(
          0,
          o.toRenderRequest(
            layout: const ScoreLayoutConfig(measuresPerSystem: 1),
          ),
        );
        final report = json['report'] as Map<String, dynamic>;
        expect(report['unmapped'], 0);
        expect((report['systems'] as List).length, 6);
        final path = p.join(tmp.path, 'a3.pdf');
        await NativeEngine.writePdf(
          o.toPdfRequest(repositoryFonts()),
          svgs,
          path,
        );
        final img = await NativeEngine.pdfPageImage(path, 0, maxDimension: 420);
        expect(img.width / img.height, closeTo(420 / 297, 0.01));
      },
    );

    test(
      'measure annotations stay on their measure at another scale',
      () async {
        final e = await opened();
        addTearDown(e.dispose);
        Future<PreviewResult> render(
          Map<String, dynamic> request, {
          required bool export,
        }) async {
          final xml = ScorePreview.fromJson(
            await e.previewMusicXmlAsync(0, request),
          )!;
          final (json, svgs) = export
              ? await e.renderExportAsync(0, request)
              : await e.renderPreviewAsync(0, request);
          return PreviewResult(
            documentKey: 'k',
            sourceRevision: '',
            scope: 0,
            export: xml,
            score: RenderedScore.fromJson(json)!,
            svgPages: svgs,
            counts: const RecognitionCounts(),
            request: request,
          );
        }

        final screen = await render(const {
          'policy': 'draft',
          'scale': 40,
        }, export: false);
        final pdf = await render(
          const PdfExportOptions(marginMm: 25).toRenderRequest(),
          export: true,
        );
        final slot = staffSlotsOf(screen, 1)[1];
        final key = measureLayoutKey(slot.sourcePage, slot.measureId);
        final controller = AnnotationController()
          ..add(
            ScoreAnnotation(
              id: 'ink',
              layerId: 'personal',
              kind: AnnotationKind.pen,
              anchor: AnchorKind.measure,
              anchorId: key,
              document: 'digital',
              page: 1,
              points: const [InkPoint(0.2, 0.5), InkPoint(0.8, 0.5)],
              width: 0,
              height: 0,
              color: Colors.red,
              thickness: 4,
              opacity: 1,
            ),
          );
        for (final r in [screen, pdf]) {
          final scene = r.scene(1)!;
          final slots = staffSlotsOf(r, 1);
          final target = slots
              .where((s) => measureLayoutKey(s.sourcePage, s.measureId) == key)
              .toList();
          expect(target, isNotEmpty);
          final inkScale = 100 / 40;
          final stats = AnnotationExportStats();
          final svg = composeAnnotatedSvg(
            r.svgPages.first,
            controller,
            page: 1,
            size: Size(scene.width, scene.height),
            score: r.score,
            slots: slots,
            viewBoxOrigin: scene.viewBoxOrigin,
            inkScale: identical(r, pdf) ? inkScale : 1,
            stats: stats,
          );
          expect(stats.placed, 1);
          final m = RegExp(
            r'<path d="M ([\d.]+) ([\d.]+) L ([\d.]+) ([\d.]+)"[^>]*stroke-width="([\d.]+)"',
          ).firstMatch(svg)!;
          final x0 = double.parse(m[1]!),
              y0 = double.parse(m[2]!),
              x1 = double.parse(m[3]!);
          final left = target
              .map((s) => s.left)
              .reduce((a, b) => a < b ? a : b);
          final right = target
              .map((s) => s.right)
              .reduce((a, b) => a > b ? a : b);
          final top = target.map((s) => s.top).reduce((a, b) => a < b ? a : b);
          final bottom = target
              .map((s) => s.bottom)
              .reduce((a, b) => a > b ? a : b);
          // 20 % and 80 % across the measure, half-way down its staff.
          expect(x0, closeTo(left + 0.2 * (right - left), 0.01));
          expect(x1, closeTo(left + 0.8 * (right - left), 0.01));
          expect(y0, closeTo((top + bottom) / 2, 0.01));
          expect(
            double.parse(m[5]!),
            closeTo(identical(r, pdf) ? 4 * inkScale : 4, 1e-3),
          );
        }
      },
    );

    test('failures: no pages, bad folder, invalid SVG', () async {
      final fonts = repositoryFonts();
      const o = PdfExportOptions();
      await expectLater(
        NativeEngine.writePdf(
          o.toPdfRequest(fonts),
          const [],
          p.join(tmp.path, 'x.pdf'),
        ),
        throwsA(isA<EngineException>()),
      );
      await expectLater(
        NativeEngine.writePdf(o.toPdfRequest(fonts), const [
          '<svg',
        ], p.join(tmp.path, 'x.pdf')),
        throwsA(isA<EngineException>()),
      );
      await expectLater(
        NativeEngine.writePdf(o.toPdfRequest(fonts), const [
          '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 10 10"/>',
        ], p.join(tmp.path, 'missing', 'x.pdf')),
        throwsA(isA<EngineException>().having((e) => e.code, 'code', 2)),
      );
      expect(File(p.join(tmp.path, 'x.pdf')).existsSync(), isFalse);
      await expectLater(
        NativeEngine.pdfPageCount(p.join(tmp.path, 'none.pdf')),
        throwsA(isA<EngineException>()),
      );
    });

    test('an empty score cannot be exported', () async {
      final e = NativeEngine.create();
      addTearDown(e.dispose);
      await e.open(fx.followScore);
      // Not run up to durations: no musical data yet.
      await expectLater(
        e.renderExportAsync(0, const PdfExportOptions().toRenderRequest()),
        throwsA(isA<EngineException>()),
      );
    });
  });
}
