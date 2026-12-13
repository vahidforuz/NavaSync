import 'dart:convert';
import 'dart:io';

import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/preview.dart';

/// navasync.preview_render/1 of the real native (Verovio 6.4.1) render of the
/// step 16.5.2 fixture score (manifest, map and report as produced).
Map<String, dynamic> _real() =>
    jsonDecode(File('test/fixtures/preview_render_first_score.json').readAsStringSync()) as Map<String, dynamic>;

void main() {
  test('real render result: pages, manifest, map and report', () {
    final r = RenderedScore.fromJson(_real())!;
    expect(r.status, 'rendered');
    expect(r.hasNotation, isTrue);
    expect(r.renderer, 'verovio');
    expect(r.rendererVersion, startsWith('6.4.1'));
    expect(r.revision, hasLength(16));
    expect(r.pages, hasLength(1));
    expect(r.pages.single.id, 'page-001');
    expect(r.pages.single.file, 'preview_page_001.svg');
    expect(r.pages.single.viewBox, '0 0 840 1188');
    expect(r.pages.single.svg, isNull);
    expect(r.pages.single.withSvg('<svg/>').svg, '<svg/>');
    expect(r.mappedNotes + r.mappedRests, r.entries.length);
    expect(r.unmappedIds, isEmpty);
    expect(r.entries.every((e) => e.isMapped && e.box != null && e.renderedPage == 1), isTrue);
    // Identical G4 quarters: two entries, two places, two source noteheads.
    final g4 = r.entries.where((e) => e.label == 'G4 — Quarter').toList();
    expect(g4, hasLength(2));
    expect(g4[0].sourceSymbolId, isNot(g4[1].sourceSymbolId));
    expect(g4[0].box!.x, isNot(g4[1].box!.x));
    // Hit testing in SVG units finds the element under a point of its box.
    final first = r.entries.first;
    final hit = r.hit(1, first.box!.x + first.box!.width / 2, first.box!.y + first.box!.height / 2);
    expect(hit!.svgId, first.svgId);
    expect(r.hit(2, first.box!.x, first.box!.y), isNull);
    expect(r.bySvgId(first.svgId)!.id, first.id);
    expect(r.bySourceSymbol(first.sourcePageIndex, first.sourceSymbolId).single.svgId, first.svgId);
    expect(r.entries.where((e) => e.kind == 'rest'), hasLength(r.mappedRests));
  });

  test('empty render, unmapped entries and missing fields', () {
    final empty = RenderedScore.fromJson({
      'format': 'navasync.preview_render/1',
      'status': 'empty',
      'manifest': {'pages': <dynamic>[], 'warnings': ['no notes or rests were exported: nothing to render']},
      'map': {
        'events': [
          {'musicxml_id': 'p1_note_N1', 'svg_id': '', 'mapping': 'unmapped', 'rendered_page': 0, 'bbox': null},
        ],
      },
      'report': {'unmapped_ids': ['p1_note_N1'], 'errors': <dynamic>[]},
    })!;
    expect(empty.hasNotation, isFalse);
    expect(empty.pages, isEmpty);
    expect(empty.entries.single.isMapped, isFalse);
    expect(empty.entries.single.box, isNull);
    expect(empty.bySvgId(''), isNull);
    expect(empty.unmappedIds, ['p1_note_N1']);
    expect(empty.warnings.single, contains('nothing to render'));
    expect(RenderedScore.fromJson({'format': 'navasync.preview/1'}), isNull);
    expect(RenderedScore.fromJson(null), isNull);
    final bare = RenderedScore.fromJson({'format': 'navasync.preview_render/1'})!;
    expect(bare.status, 'empty');
    expect(bare.entries, isEmpty);
    expect(bare.renderer, isEmpty);
  });

  test('render configuration: request and validation', () {
    const c = RenderConfig(policy: 'strict', title: 'T', scale: 60, spacingStaff: 10);
    expect(c.validate(), isNull);
    final q = c.toRequest();
    expect(q['policy'], 'strict');
    expect(q['scale'], 60);
    expect(q['margin_left'], 50);
    expect(q['spacing_staff'], 10);
    expect(q.containsKey('spacing_system'), isFalse);
    expect(q['title'], 'T');
    expect(const RenderConfig().toRequest().containsKey('title'), isFalse);
    expect(const RenderConfig(scale: 0).validate(), isNotNull);
    expect(const RenderConfig(policy: 'loose').validate(), isNotNull);
    expect(const RenderConfig(pageWidth: 50).validate(), isNotNull);
    expect(const RenderConfig(margin: 400, pageWidth: 700).validate(), isNotNull);
    expect(const RenderConfig(spacingSystem: 49).validate(), isNotNull);
  });
}
