// Step 16.5.3: the Verovio SVG subset drawn by the digital score pane
// (pure Dart; the fixture is a real native render, revision 4cdecd247b5b0814).

import 'dart:convert';
import 'dart:io';
import 'dart:ui' as ui;

import 'package:flutter/painting.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/preview.dart';
import 'package:navasync_app/src/preview/svg_scene.dart';

void main() {
  final svg = File('test/fixtures/preview_page_first_score.svg')
      .readAsStringSync();
  final render = RenderedScore.fromJson(
    jsonDecode(
      File('test/fixtures/preview_render_first_score.json').readAsStringSync(),
    ) as Map<String, dynamic>,
  )!;

  test('a real Verovio page becomes a display list in its viewBox units', () {
    final scene = buildSvgScene(svg);
    expect(scene.width, render.pages.single.width);
    expect(scene.height, render.pages.single.height);
    expect(
      scene.skipped,
      isEmpty,
      reason: 'every element Verovio wrote is supported',
    );
    expect(
      scene.shapeCount,
      greaterThan(50),
    ); // staff lines, glyphs via <use>, stems, beams
    expect(scene.textCount, greaterThan(0)); // tuplet number, labels
  });

  test('non-finite SVG geometry cannot reach a Flutter transform', () {
    expect(
      () => buildSvgScene('<svg viewBox="0 0 1e999 100"/>'),
      throwsA(isA<SvgFormatException>()),
    );
    expect(
      () => buildSvgScene('<svg width="Infinity" height="100"/>'),
      throwsA(isA<SvgFormatException>()),
    );
    expect(
      () => buildSvgScene(
        '<svg viewBox="0 0 100 100"><g transform="scale(1e999)"/></svg>',
      ),
      throwsA(isA<SvgFormatException>()),
    );
  });

  test('drawn notation lies inside the render map boxes of its notes', () {
    final scene = buildSvgScene(svg);
    final shapes = [
      for (final i in scene.items)
        if (i.path != null) i.path!.getBounds(),
    ];
    for (final e in render.entries.where((e) => e.isMapped && e.box != null)) {
      final b = e.box!;
      final box = Rect.fromLTWH(b.x, b.y, b.width, b.height).inflate(1);
      // The notehead (or rest glyph) is drawn where the map says it is.
      expect(
        shapes.any((s) => box.contains(s.center) && s.width <= box.width + 1),
        isTrue,
        reason: e.musicXmlId,
      );
    }
  });

  test('repeated identical notes stay distinct rendered elements', () {
    final g4 = render.entries
        .where((e) => e.label.startsWith('G4 — Quarter'))
        .toList();
    expect(g4.length, greaterThanOrEqualTo(2));
    expect(g4.map((e) => e.svgId).toSet().length, g4.length);
    expect(g4.map((e) => e.sourceSymbolId).toSet().length, g4.length);
    for (final e in g4) {
      final b = e.box!;
      expect(
        render.hit(1, b.x + b.width / 2, b.y + b.height / 2)?.musicXmlId,
        e.musicXmlId,
      );
    }
  });

  test('nested viewBox, use, transforms, colours and hidden groups', () {
    const doc = '''<?xml version="1.0"?>
<!-- test -->
<svg viewBox="0 0 100 200" xmlns:xlink="http://www.w3.org/1999/xlink">
  <defs><g id="glyph"><path transform="scale(1,-1)" d="M0 0h10v10H0z"/></g></defs>
  <style>path {stroke:currentColor}</style>
  <svg class="definition-scale" color="black" viewBox="0 0 1000 2000">
    <g fill="#E65100" color="#E65100"><use xlink:href="#glyph" transform="translate(100, 200) scale(2, 2)"/></g>
    <polygon points="0,0 10,0 10,10"/>
    <ellipse cx="500" cy="500" rx="50" ry="25"/>
    <g class="placeholder"><rect x="0" y="0" width="999" height="999"/></g>
    <text x="10" y="20" font-size="0px"><tspan font-size="300px">3 &amp; 4</tspan></text>
    <path d="M10 10 c 5 0 5 5 0 5 s -5 5 0 5 q 5 0 5 5 t 5 5 a 5 5 0 0 1 10 0 l 1 1 Z" stroke-width="20"/>
    <foo/>
  </svg>
</svg>''';
    final scene = buildSvgScene(doc);
    expect(scene.width, 100);
    expect(scene.height, 200);
    expect(scene.skipped, {'foo': 1});
    final glyph = scene.items.first;
    // translate(100,200) scale(2) of a 10×10 square flipped upwards, then ×0.1.
    final b = glyph.path!.getBounds();
    expect(b.left, closeTo(10, 1e-6));
    expect(b.right, closeTo(12, 1e-6));
    expect(b.top, closeTo(18, 1e-6));
    expect(b.bottom, closeTo(20, 1e-6));
    expect(glyph.fill, const Color(0xFFE65100));
    expect(glyph.stroke, const Color(0xFFE65100)); // currentColor
    expect(
      scene.items.where((i) => i.path?.getBounds().width == 99.9),
      isEmpty,
      reason: 'placeholder hidden',
    );
    final text = scene.items.singleWhere((i) => i.text != null);
    expect(text.text, '3 & 4');
    expect(text.fontSize, 300);
    expect(text.transform.a, closeTo(0.1, 1e-9));
    final stroked = scene.items.last;
    expect(stroked.strokeWidth, closeTo(2, 1e-9)); // 20 user units × 0.1
  });

  test('malformed or non-SVG input is reported, not drawn', () {
    expect(
      () => buildSvgScene('<svg viewBox="0 0 10 10"><g></svg>'),
      throwsA(isA<SvgFormatException>()),
    );
    expect(() => buildSvgScene('<html/>'), throwsA(isA<SvgFormatException>()));
    expect(() => buildSvgScene('not xml'), throwsA(isA<SvgFormatException>()));
    expect(() => buildSvgScene('<svg/>'), throwsA(isA<SvgFormatException>()));
    expect(() => parsePathData('M 1'), throwsA(isA<SvgFormatException>()));
    expect(
      () => buildSvgScene('<svg viewBox="0 0 10 10"><path d="M0 0 L"/></svg>'),
      throwsA(isA<SvgFormatException>()),
    );
  });

  test('the scene paints into a picture', () async {
    final scene = buildSvgScene(svg);
    final rec = ui.PictureRecorder();
    paintSvgScene(Canvas(rec), scene);
    final img = await rec.endRecording().toImage(
      scene.width.round(),
      scene.height.round(),
    );
    final bytes = (await img.toByteData())!;
    // Some pixels are dark (notation), most are white (paper).
    var dark = 0;
    for (var i = 0; i < bytes.lengthInBytes; i += 4) {
      if (bytes.getUint8(i) < 100) dark++;
    }
    expect(dark, greaterThan(500));
    expect(dark, lessThan(bytes.lengthInBytes ~/ 4 ~/ 4));
  });
}
