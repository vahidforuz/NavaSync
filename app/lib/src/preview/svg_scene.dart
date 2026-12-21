// Step 16.5.3: drawing the engine's rendered score (Verovio SVG) in Flutter.
//
// The engine delivers SVG text (navasync.preview_render/1). This file turns
// the subset of SVG that Verovio writes into a display list of dart:ui paths
// and texts, drawn by [paintSvgScene]. It needs no package and no network,
// and works offline on every Flutter platform.
//
// Supported subset (what Verovio 6.4 writes, verified on real output):
// svg (nested, viewBox, preserveAspectRatio "xMidYMid meet"), g, defs, use
// (xlink:href / href, x, y), path (all path commands), polygon, polyline,
// rect, ellipse, circle, line, text / tspan; translate, scale, rotate and
// matrix transforms; fill, color/currentColor, stroke, stroke-width, the
// "stroke: currentColor" rule of Verovio's style sheet, and its hidden
// "placeholder" groups. Anything else is skipped and counted in
// [SvgScene.skipped], never guessed.

import 'dart:math' as math;
import 'dart:typed_data';
import 'dart:ui' as ui;

import 'package:flutter/painting.dart';

// --- minimal XML ----------------------------------------------------------------

class XmlNode {
  XmlNode(this.name, this.attributes);
  final String name;
  final Map<String, String> attributes;
  final List<XmlNode> children = [];

  /// Text directly inside this element (concatenated).
  final StringBuffer text = StringBuffer();
  String? operator [](String key) => attributes[key];
}

class SvgFormatException implements Exception {
  SvgFormatException(this.message);
  final String message;
  @override
  String toString() => 'SvgFormatException: $message';
}

String _decodeEntities(String s) {
  if (!s.contains('&')) return s;
  return s.replaceAllMapped(
    RegExp(r'&(#x[0-9a-fA-F]+|#[0-9]+|amp|lt|gt|quot|apos);'),
    (m) {
      final e = m.group(1)!;
      if (e.startsWith('#x')) {
        return String.fromCharCode(int.parse(e.substring(2), radix: 16));
      }
      if (e.startsWith('#')) {
        return String.fromCharCode(int.parse(e.substring(1)));
      }
      return const {
        'amp': '&',
        'lt': '<',
        'gt': '>',
        'quot': '"',
        'apos': "'",
      }[e]!;
    },
  );
}

/// Parses an XML document into its root element. Throws
/// [SvgFormatException] on malformed input.
XmlNode parseXml(String source) {
  final stack = <XmlNode>[];
  XmlNode? root;
  var i = 0;
  final n = source.length;
  final attr = RegExp(
    r'''([A-Za-z_:][-A-Za-z0-9_:.]*)\s*=\s*("([^"]*)"|'([^']*)')''',
  );
  while (i < n) {
    final lt = source.indexOf('<', i);
    if (lt < 0) {
      if (stack.isNotEmpty) {
        stack.last.text.write(_decodeEntities(source.substring(i)));
      }
      break;
    }
    if (lt > i && stack.isNotEmpty) {
      stack.last.text.write(_decodeEntities(source.substring(i, lt)));
    }
    if (source.startsWith('<!--', lt)) {
      final end = source.indexOf('-->', lt + 4);
      if (end < 0) throw SvgFormatException('unterminated comment');
      i = end + 3;
    } else if (source.startsWith('<![CDATA[', lt)) {
      final end = source.indexOf(']]>', lt + 9);
      if (end < 0) throw SvgFormatException('unterminated CDATA');
      if (stack.isNotEmpty) {
        stack.last.text.write(source.substring(lt + 9, end));
      }
      i = end + 3;
    } else if (source.startsWith('<?', lt) || source.startsWith('<!', lt)) {
      final end = source.indexOf('>', lt);
      if (end < 0) throw SvgFormatException('unterminated declaration');
      i = end + 1;
    } else if (source.startsWith('</', lt)) {
      final end = source.indexOf('>', lt);
      if (end < 0) throw SvgFormatException('unterminated end tag');
      final name = source.substring(lt + 2, end).trim();
      if (stack.isEmpty || stack.last.name != name) {
        throw SvgFormatException('unexpected </$name>');
      }
      stack.removeLast();
      i = end + 1;
    } else {
      // Start tag; '>' inside quoted attribute values is allowed.
      var j = lt + 1;
      String? quote;
      while (j < n) {
        final c = source[j];
        if (quote != null) {
          if (c == quote) quote = null;
        } else if (c == '"' || c == "'") {
          quote = c;
        } else if (c == '>') {
          break;
        }
        j++;
      }
      if (j >= n) throw SvgFormatException('unterminated start tag');
      var body = source.substring(lt + 1, j);
      final selfClosing = body.endsWith('/');
      if (selfClosing) body = body.substring(0, body.length - 1);
      final nameEnd = body.indexOf(RegExp(r'\s'));
      final name = nameEnd < 0 ? body : body.substring(0, nameEnd);
      if (name.isEmpty) throw SvgFormatException('empty tag name');
      final node = XmlNode(name, {
        if (nameEnd >= 0)
          for (final m in attr.allMatches(body.substring(nameEnd)))
            m.group(1)!: _decodeEntities(m.group(3) ?? m.group(4) ?? ''),
      });
      if (stack.isEmpty) {
        if (root != null) {
          throw SvgFormatException('more than one root element');
        }
        root = node;
      } else {
        stack.last.children.add(node);
      }
      if (!selfClosing) stack.add(node);
      i = j + 1;
    }
  }
  if (root == null) throw SvgFormatException('no root element');
  if (stack.isNotEmpty) {
    throw SvgFormatException('unclosed <${stack.last.name}>');
  }
  return root;
}

// --- geometry ------------------------------------------------------------------

/// 2-D affine transform: x' = a x + c y + e, y' = b x + d y + f.
class Affine {
  const Affine(this.a, this.b, this.c, this.d, this.e, this.f);
  static const identity = Affine(1, 0, 0, 1, 0, 0);
  final double a, b, c, d, e, f;

  bool get isFinite =>
      a.isFinite &&
      b.isFinite &&
      c.isFinite &&
      d.isFinite &&
      e.isFinite &&
      f.isFinite;

  Affine operator *(Affine o) => Affine(
    a * o.a + c * o.b,
    b * o.a + d * o.b,
    a * o.c + c * o.d,
    b * o.c + d * o.d,
    a * o.e + c * o.f + e,
    b * o.e + d * o.f + f,
  );

  static Affine translate(double x, double y) => Affine(1, 0, 0, 1, x, y);
  static Affine scale(double x, double y) => Affine(x, 0, 0, y, 0, 0);

  Offset apply(Offset p) =>
      Offset(a * p.dx + c * p.dy + e, b * p.dx + d * p.dy + f);

  /// Mean linear scale (for stroke widths).
  double get meanScale => math.sqrt((a * d - b * c).abs());

  Float64List get matrix4 =>
      Float64List.fromList([a, b, 0, 0, c, d, 0, 0, 0, 0, 1, 0, e, f, 0, 1]);
}

List<double> _numbers(String s) => [
  for (final m in RegExp(
    r'[-+]?(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?',
  ).allMatches(s))
    double.parse(m.group(0)!),
];

/// Parses an SVG transform list ("translate(1, 2) scale(0.5)").
Affine parseTransform(String? s) {
  if (s == null || s.trim().isEmpty) return Affine.identity;
  var t = Affine.identity;
  for (final m in RegExp(r'([a-zA-Z]+)\s*\(([^)]*)\)').allMatches(s)) {
    final v = _numbers(m.group(2)!);
    if (v.any((n) => !n.isFinite)) {
      throw SvgFormatException('non-finite SVG transform');
    }
    final Affine next = switch (m.group(1)) {
      'translate' => Affine.translate(
        v.isNotEmpty ? v[0] : 0,
        v.length > 1 ? v[1] : 0,
      ),
      'scale' => Affine.scale(
        v.isNotEmpty ? v[0] : 1,
        v.length > 1 ? v[1] : (v.isNotEmpty ? v[0] : 1),
      ),
      'matrix' when v.length == 6 => Affine(v[0], v[1], v[2], v[3], v[4], v[5]),
      'rotate' when v.isNotEmpty => () {
        final r = v[0] * math.pi / 180, cs = math.cos(r), sn = math.sin(r);
        final rot = Affine(cs, sn, -sn, cs, 0, 0);
        return v.length == 3
            ? Affine.translate(v[1], v[2]) *
                  rot *
                  Affine.translate(-v[1], -v[2])
            : rot;
      }(),
      _ => Affine.identity,
    };
    t = t * next;
    if (!t.isFinite) throw SvgFormatException('non-finite SVG transform');
  }
  return t;
}

/// Parses SVG path data (every command of SVG 1.1) into a dart:ui [Path].
/// Throws [SvgFormatException] on malformed data.
Path parsePathData(String d) {
  final path = Path();
  final tokens = RegExp(
    r'[MmLlHhVvCcSsQqTtAaZz]|[-+]?(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?',
  ).allMatches(d).map((m) => m.group(0)!).toList();
  var i = 0;
  var cmd = '';
  var cur = Offset.zero, start = Offset.zero, ctrl = Offset.zero;
  var lastCmd = '';
  bool isCmd(String t) => RegExp(r'^[A-Za-z]$').hasMatch(t);
  double num() {
    if (i >= tokens.length || isCmd(tokens[i])) {
      throw SvgFormatException('path: number expected in "$d"');
    }
    return double.parse(tokens[i++]);
  }

  while (i < tokens.length) {
    if (isCmd(tokens[i])) {
      cmd = tokens[i++];
    } else if (cmd.isEmpty) {
      throw SvgFormatException('path: command expected');
    }
    final rel = cmd == cmd.toLowerCase();
    Offset pt(double x, double y) => rel ? cur + Offset(x, y) : Offset(x, y);
    switch (cmd.toUpperCase()) {
      case 'M':
        cur = pt(num(), num());
        start = cur;
        path.moveTo(cur.dx, cur.dy);
        cmd = rel ? 'l' : 'L'; // further pairs are line-tos
      case 'L':
        cur = pt(num(), num());
        path.lineTo(cur.dx, cur.dy);
      case 'H':
        final x = num();
        cur = Offset(rel ? cur.dx + x : x, cur.dy);
        path.lineTo(cur.dx, cur.dy);
      case 'V':
        final y = num();
        cur = Offset(cur.dx, rel ? cur.dy + y : y);
        path.lineTo(cur.dx, cur.dy);
      case 'C':
        final c1 = pt(num(), num()),
            c2 = pt(num(), num()),
            p = pt(num(), num());
        path.cubicTo(c1.dx, c1.dy, c2.dx, c2.dy, p.dx, p.dy);
        ctrl = c2;
        cur = p;
      case 'S':
        final c1 = 'CcSs'.contains(lastCmd) ? cur * 2 - ctrl : cur;
        final c2 = pt(num(), num()), p = pt(num(), num());
        path.cubicTo(c1.dx, c1.dy, c2.dx, c2.dy, p.dx, p.dy);
        ctrl = c2;
        cur = p;
      case 'Q':
        final c1 = pt(num(), num()), p = pt(num(), num());
        path.quadraticBezierTo(c1.dx, c1.dy, p.dx, p.dy);
        ctrl = c1;
        cur = p;
      case 'T':
        final c1 = 'QqTt'.contains(lastCmd) ? cur * 2 - ctrl : cur;
        final p = pt(num(), num());
        path.quadraticBezierTo(c1.dx, c1.dy, p.dx, p.dy);
        ctrl = c1;
        cur = p;
      case 'A':
        final rx = num(),
            ry = num(),
            rot = num(),
            large = num() != 0,
            sweep = num() != 0;
        final p = pt(num(), num());
        path.arcToPoint(
          p,
          radius: Radius.elliptical(rx, ry),
          rotation: rot,
          largeArc: large,
          clockwise: sweep,
        );
        cur = p;
      case 'Z':
        path.close();
        cur = start;
      default:
        throw SvgFormatException('path: unsupported command $cmd');
    }
    lastCmd = cmd;
  }
  return path;
}

// --- colours and styles ------------------------------------------------------------

const _named = {
  'black': Color(0xFF000000),
  'white': Color(0xFFFFFFFF),
  'red': Color(0xFFFF0000),
  'green': Color(0xFF008000),
  'blue': Color(0xFF0000FF),
  'gray': Color(0xFF808080),
  'grey': Color(0xFF808080),
  'orange': Color(0xFFFFA500),
  'dodgerblue': Color(0xFF1E90FF),
  'limegreen': Color(0xFF32CD32),
};

/// Colour of an SVG paint value: null for "none", [current] for
/// "currentColor", [fallback] when unknown.
Color? parseColor(String value, {required Color current, Color? fallback}) {
  final v = value.trim().toLowerCase();
  if (v == 'none' || v == 'transparent') return null;
  if (v == 'currentcolor') return current;
  if (v.startsWith('#')) {
    var h = v.substring(1);
    if (h.length == 3) h = h.split('').map((c) => '$c$c').join();
    if (h.length == 6) return Color(0xFF000000 | int.parse(h, radix: 16));
    if (h.length == 8) {
      return Color(int.parse(h.substring(6) + h.substring(0, 6), radix: 16));
    }
  }
  final rgb = RegExp(r'^rgb\(\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*\)$')
      .firstMatch(v);
  if (rgb != null) {
    return Color.fromARGB(
      255,
      int.parse(rgb.group(1)!),
      int.parse(rgb.group(2)!),
      int.parse(rgb.group(3)!),
    );
  }
  return _named[v] ?? fallback;
}

class _Style {
  const _Style({
    required this.fill,
    required this.color,
    required this.strokeWidth,
    this.stroke,
    this.fontSize = 16,
  });
  final String fill; // raw paint value, resolved against color when drawn
  final Color color;
  final String? stroke; // explicit stroke attribute, if any
  final double strokeWidth;
  final double fontSize;

  _Style inherit(XmlNode n) {
    final c = n['color'];
    final color2 = c == null
        ? color
        : (parseColor(c, current: color, fallback: color) ?? color);
    final fs = n['font-size'];
    final fsv = fs == null ? null : _numbers(fs);
    return _Style(
      fill: n['fill'] ?? fill,
      color: color2,
      stroke: n['stroke'] ?? stroke,
      strokeWidth: double.tryParse(n['stroke-width'] ?? '') ?? strokeWidth,
      fontSize: fsv == null || fsv.isEmpty ? fontSize : fsv.first,
    );
  }
}

// --- display list ------------------------------------------------------------------

/// One drawable: a filled and/or stroked path, or a text run.
class SvgItem {
  SvgItem.shape(this.path, this.fill, this.stroke, this.strokeWidth)
    : text = null,
      transform = Affine.identity,
      origin = Offset.zero,
      fontSize = 0,
      anchor = 'start';
  SvgItem.text(
    this.text,
    this.transform,
    this.origin,
    this.fontSize,
    this.anchor,
    Color color,
  ) : path = null,
      fill = color,
      stroke = null,
      strokeWidth = 0;

  final Path? path; // in page (outer viewBox) units
  final Color? fill;
  final Color? stroke;
  final double strokeWidth;
  final String? text;
  final Affine transform; // text: user space → page
  final Offset origin; // text: anchor point in user space
  final double fontSize;
  final String anchor; // start | middle | end
}

/// One staff of one rendered measure (`<g class="measure" id=...>` /
/// `<g class="staff">`): its line ordinates and horizontal extent in page
/// units. [ordinal] is the staff's place in the measure (the part order).
class SvgStaffRegion {
  const SvgStaffRegion(
    this.measureId,
    this.ordinal,
    this.lineYs,
    this.left,
    this.right,
  );
  final String measureId;
  final int ordinal;
  final List<double> lineYs;
  final double left, right;
}

/// A rendered SVG page as a display list in its own units (the outer viewBox).
class SvgScene {
  SvgScene(
    this.width,
    this.height,
    this.items,
    this.skipped,
    this.viewBoxOrigin, [
    this.staffRegions = const [],
  ]);

  /// Staff geometry per rendered measure (editing: snapping and hit tests).
  final List<SvgStaffRegion> staffRegions;

  /// Size of the page in SVG units (the box the render map uses).
  final double width, height;
  final Offset viewBoxOrigin;
  final List<SvgItem> items;

  /// Element names that were not drawn, with counts (unsupported content).
  final Map<String, int> skipped;

  ui.Picture? _picture;

  /// The same drawing with every coloured mark in ink (step 24: recognition
  /// colours hidden while performance feedback is shown). Display only.
  ui.Picture? _neutralPicture;

  int get shapeCount => items.where((i) => i.path != null).length;
  int get textCount => items.where((i) => i.text != null).length;
}

List<double>? _viewBox(String? s) {
  if (s == null) return null;
  final v = _numbers(s);
  return v.length == 4 && v.every((n) => n.isFinite) && v[2] > 0 && v[3] > 0
      ? v
      : null;
}

/// Builds the display list of one SVG document. Throws
/// [SvgFormatException] when it is not an SVG document.
SvgScene buildSvgScene(String svgText) {
  final root = parseXml(svgText);
  if (root.name != 'svg') {
    throw SvgFormatException('root element is <${root.name}>, not <svg>');
  }
  final vb = _viewBox(root['viewBox']);
  final w = vb?[2] ?? double.tryParse(root['width'] ?? '') ?? 0;
  final h = vb?[3] ?? double.tryParse(root['height'] ?? '') ?? 0;
  if (!w.isFinite || !h.isFinite || w <= 0 || h <= 0) {
    throw SvgFormatException(
      'page size unknown or invalid (no finite positive viewBox, width or height)',
    );
  }
  final defs = <String, XmlNode>{};
  void collect(XmlNode n) {
    final id = n['id'];
    if (id != null) defs[id] = n;
    for (final c in n.children) {
      collect(c);
    }
  }

  collect(root);
  final items = <SvgItem>[];
  final skipped = <String, int>{};
  final regions = <SvgStaffRegion>[];
  String? measureId;
  var staffOrdinal = 0;
  final base = vb == null ? Affine.identity : Affine.translate(-vb[0], -vb[1]);
  const initial = _Style(
    fill: 'black',
    color: Color(0xFF000000),
    strokeWidth: 1,
  );
  var depth = 0;

  void shape(Path local, Affine t, _Style st, {bool fillable = true}) {
    final path = local.transform(t.matrix4);
    final fill = fillable
        ? parseColor(st.fill, current: st.color, fallback: st.color)
        : null;
    // Verovio's style sheet strokes every shape with currentColor.
    final stroke = st.stroke != null
        ? parseColor(st.stroke!, current: st.color)
        : st.color;
    final sw = st.strokeWidth * t.meanScale;
    items.add(SvgItem.shape(path, fill, sw > 0 ? stroke : null, sw));
  }

  void visit(XmlNode n, Affine parent, _Style inherited, double vw, double vh) {
    if (++depth > 64) throw SvgFormatException('nesting too deep');
    try {
      final cls = n['class'] ?? '';
      if (cls.split(' ').contains('placeholder') ||
          n['visibility'] == 'hidden' ||
          n['display'] == 'none') {
        return;
      }
      final st = inherited.inherit(n);
      var t = parent * parseTransform(n['transform']);
      double num(String k, [double dflt = 0]) =>
          double.tryParse(n[k] ?? '') ?? dflt;
      switch (n.name) {
        case 'svg':
          // Nested viewport: x, y, width, height (default: the parent's), viewBox meet.
          final x = num('x'), y = num('y');
          final cw = double.tryParse(n['width'] ?? '') ?? vw,
              ch = double.tryParse(n['height'] ?? '') ?? vh;
          if (!cw.isFinite ||
              !ch.isFinite ||
              cw <= 0 ||
              ch <= 0 ||
              !x.isFinite ||
              !y.isFinite) {
            throw SvgFormatException(
              'nested SVG has invalid viewport geometry',
            );
          }
          final v = _viewBox(n['viewBox']);
          if (v != null) {
            final s = math.min(cw / v[2], ch / v[3]);
            if (!s.isFinite || s <= 0) {
              throw SvgFormatException('nested SVG has invalid scale');
            }
            final ox = x + (cw - v[2] * s) / 2, oy = y + (ch - v[3] * s) / 2;
            t =
                t *
                Affine.translate(ox, oy) *
                Affine.scale(s, s) *
                Affine.translate(-v[0], -v[1]);
          } else {
            t = t * Affine.translate(x, y);
          }
          for (final c in n.children) {
            visit(c, t, st, v?[2] ?? cw, v?[3] ?? ch);
          }
        case 'g' || 'a':
          final classes = cls.split(' ');
          final isMeasure = n.name == 'g' && classes.contains('measure');
          final isStaff =
              n.name == 'g' && classes.contains('staff') && measureId != null;
          final outerMeasure = measureId;
          if (isMeasure) {
            measureId = n['id'] ?? '';
            staffOrdinal = 0;
          }
          final first = items.length;
          for (final c in n.children) {
            visit(c, t, st, vw, vh);
          }
          if (isStaff) {
            // Staff lines: the longest horizontal strokes drawn directly by
            // the staff (ledger lines are short and inside notes).
            final lines = <Rect>[];
            for (var k = first; k < items.length; k++) {
              final b = items[k].path?.getBounds();
              if (b != null &&
                  b.height < 1e-6 &&
                  b.width > 0 &&
                  items[k].stroke != null) {
                lines.add(b);
              }
            }
            final widest = lines.fold<double>(
              0,
              (m, b) => math.max(m, b.width),
            );
            final ys = <double>{
              for (final b in lines)
                if (b.width >= 0.9 * widest) b.top,
            }.toList()..sort();
            if (ys.isNotEmpty) {
              final kept = lines.where((b) => b.width >= 0.9 * widest);
              regions.add(
                SvgStaffRegion(
                  measureId!,
                  staffOrdinal,
                  ys,
                  kept.map((b) => b.left).reduce(math.min),
                  kept.map((b) => b.right).reduce(math.max),
                ),
              );
            }
            staffOrdinal++;
          }
          if (isMeasure) measureId = outerMeasure;
        case 'defs' ||
            'desc' ||
            'title' ||
            'style' ||
            'metadata' ||
            'symbol' ||
            'clipPath' ||
            'mask':
          return; // drawn only through <use>, or not drawn
        case 'use':
          final ref = (n['xlink:href'] ?? n['href'] ?? '').replaceFirst(
            '#',
            '',
          );
          final target = defs[ref];
          if (target == null) {
            skipped['use#missing'] = (skipped['use#missing'] ?? 0) + 1;
            return;
          }
          final ut = t * Affine.translate(num('x'), num('y'));
          if (target.name == 'symbol' || target.name == 'g') {
            final ts = st.inherit(target);
            final tt = ut * parseTransform(target['transform']);
            for (final c in target.children) {
              visit(c, tt, ts, vw, vh);
            }
          } else {
            visit(target, ut, st, vw, vh);
          }
        case 'path':
          final d = n['d'];
          if (d != null && d.trim().isNotEmpty) shape(parsePathData(d), t, st);
        case 'polygon' || 'polyline':
          final v = _numbers(n['points'] ?? '');
          if (v.length >= 4) {
            final p = Path()..moveTo(v[0], v[1]);
            for (var k = 2; k + 1 < v.length; k += 2) {
              p.lineTo(v[k], v[k + 1]);
            }
            if (n.name == 'polygon') p.close();
            shape(p, t, st);
          }
        case 'rect':
          final r = Rect.fromLTWH(
            num('x'),
            num('y'),
            num('width'),
            num('height'),
          );
          if (!r.isEmpty) shape(Path()..addRect(r), t, st);
        case 'ellipse' || 'circle':
          final rx = n.name == 'circle' ? num('r') : num('rx'),
              ry = n.name == 'circle' ? num('r') : num('ry');
          if (rx > 0 && ry > 0) {
            shape(
              Path()..addOval(
                Rect.fromCenter(
                  center: Offset(num('cx'), num('cy')),
                  width: 2 * rx,
                  height: 2 * ry,
                ),
              ),
              t,
              st,
            );
          }
        case 'line':
          shape(
            Path()
              ..moveTo(num('x1'), num('y1'))
              ..lineTo(num('x2'), num('y2')),
            t,
            st,
            fillable: false,
          );
        case 'text':
          // Text runs: the innermost font size and the text's anchor point.
          final anchor = n['text-anchor'] ?? 'start';
          void runs(XmlNode e, _Style es, Offset at) {
            final s2 = identical(e, n) ? es : es.inherit(e);
            final here = Offset(
              double.tryParse(e['x'] ?? '') ?? at.dx,
              double.tryParse(e['y'] ?? '') ?? at.dy,
            );
            final txt = e.text.toString().trim();
            if (txt.isNotEmpty && s2.fontSize > 0) {
              final color =
                  parseColor(s2.fill, current: s2.color, fallback: s2.color) ??
                  s2.color;
              items.add(SvgItem.text(txt, t, here, s2.fontSize, anchor, color));
            }
            for (final c in e.children) {
              runs(c, s2, here);
            }
          }
          runs(n, st, Offset(num('x'), num('y')));
        default:
          skipped[n.name] = (skipped[n.name] ?? 0) + 1;
      }
    } finally {
      depth--;
    }
  }

  for (final c in root.children) {
    visit(c, base, initial, w, h);
  }
  return SvgScene(
    w,
    h,
    items,
    skipped,
    vb == null ? Offset.zero : Offset(vb[0], vb[1]),
    regions,
  );
}

/// Draws [scene] in its own units (scale the canvas to fit). The drawing is
/// recorded once into a picture and replayed.
void paintSvgScene(
  Canvas canvas,
  SvgScene scene, {
  Color background = const Color(0xFFFFFFFF),
  bool neutralColors = false,
}) {
  canvas.drawRect(
    Rect.fromLTWH(0, 0, scene.width, scene.height),
    Paint()..color = background,
  );
  if (neutralColors) {
    scene._neutralPicture ??= _record(scene, neutral: true);
    canvas.drawPicture(scene._neutralPicture!);
    return;
  }
  scene._picture ??= _record(scene);
  canvas.drawPicture(scene._picture!);
}

/// Ink for a coloured (chromatic) mark; grays, black and white unchanged.
Color neutralInk(Color c) {
  final r = (c.r * 255).round(), g = (c.g * 255).round(), b = (c.b * 255).round();
  final spread = [r, g, b].reduce((x, y) => x > y ? x : y) - [r, g, b].reduce((x, y) => x < y ? x : y);
  if (spread < 32) return c;
  return Color.from(alpha: c.a, red: 0, green: 0, blue: 0);
}

ui.Picture _record(SvgScene scene, {bool neutral = false}) {
  Color? ink(Color? c) => c == null || !neutral ? c : neutralInk(c);
  final recorder = ui.PictureRecorder();
  final c = Canvas(recorder);
  final fillPaint = Paint()..style = PaintingStyle.fill;
  final strokePaint = Paint()
    ..style = PaintingStyle.stroke
    ..strokeJoin = StrokeJoin.miter;
  for (final it in scene.items) {
    if (it.path != null) {
      if (it.fill != null) c.drawPath(it.path!, fillPaint..color = ink(it.fill)!);
      if (it.stroke != null && it.strokeWidth > 0) {
        c.drawPath(
          it.path!,
          strokePaint
            ..color = ink(it.stroke)!
            ..strokeWidth = it.strokeWidth,
        );
      }
    } else if (it.text != null) {
      final tp = TextPainter(
        text: TextSpan(
          text: it.text,
          style: TextStyle(
            fontSize: it.fontSize,
            color: ink(it.fill),
            fontFamily: 'serif',
            height: 1,
          ),
        ),
        textDirection: TextDirection.ltr,
      )..layout();
      final dx = switch (it.anchor) {
        'middle' => -tp.width / 2,
        'end' => -tp.width,
        _ => 0.0,
      };
      final baseline = tp.computeDistanceToActualBaseline(
        TextBaseline.alphabetic,
      );
      c.save();
      c.transform(it.transform.matrix4);
      tp.paint(c, it.origin + Offset(dx, -baseline));
      c.restore();
      tp.dispose();
    }
  }
  return recorder.endRecording();
}
