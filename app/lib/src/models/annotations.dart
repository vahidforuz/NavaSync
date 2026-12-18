// Project-owned annotations. Music remains authoritative in the native engine.
import 'dart:math' as math;

import 'package:flutter/material.dart';

enum AnnotationKind { pen, pencil, highlighter, text }

enum AnchorKind { page, measure, note }

@immutable
class InkPoint {
  const InkPoint(this.x, this.y, [this.pressure = 1]);
  final double x, y, pressure;
  Map<String, dynamic> toJson() => {'x': x, 'y': y, 'p': pressure};
  static InkPoint fromJson(Object? raw) {
    if (raw is! Map) throw const FormatException('Invalid stroke point');
    final x = raw['x'], y = raw['y'], p = raw['p'] ?? 1;
    if (x is! num ||
        y is! num ||
        p is! num ||
        !x.isFinite ||
        !y.isFinite ||
        !p.isFinite ||
        p < 0 ||
        p > 2) {
      throw const FormatException('Invalid stroke point');
    }
    return InkPoint(x.toDouble(), y.toDouble(), p.toDouble());
  }
}

@immutable
class AnnotationLayer {
  const AnnotationLayer(
    this.id,
    this.name, {
    this.visible = true,
    this.locked = false,
  });
  final String id, name;
  final bool visible, locked;
  AnnotationLayer copyWith({String? name, bool? visible, bool? locked}) =>
      AnnotationLayer(
        id,
        name ?? this.name,
        visible: visible ?? this.visible,
        locked: locked ?? this.locked,
      );
  Map<String, dynamic> toJson() => {
    'id': id,
    'name': name,
    'visible': visible,
    'locked': locked,
  };
  static AnnotationLayer fromJson(Object? raw) {
    if (raw is! Map ||
        raw['id'] is! String ||
        (raw['id'] as String).isEmpty ||
        raw['name'] is! String) {
      throw const FormatException('Invalid annotation layer');
    }
    return AnnotationLayer(
      raw['id'] as String,
      raw['name'] as String,
      visible: raw['visible'] is bool ? raw['visible'] as bool : true,
      locked: raw['locked'] is bool ? raw['locked'] as bool : false,
    );
  }
}

@immutable
class ScoreAnnotation {
  ScoreAnnotation({
    required this.id,
    required this.layerId,
    required this.kind,
    required this.anchor,
    required this.document,
    required this.page,
    required this.points,
    required this.width,
    required this.height,
    required this.color,
    required this.thickness,
    required this.opacity,
    this.anchorId = '',
    this.text = '',
    this.fontSize = 20,
    this.align = TextAlign.left,
    this.background,
    this.border = false,
    this.author,
    DateTime? createdAt,
    DateTime? modifiedAt,
  }) : createdAt = createdAt ?? DateTime.now().toUtc(),
       modifiedAt = modifiedAt ?? DateTime.now().toUtc();
  final String id, layerId, document, anchorId, text;
  final AnnotationKind kind;
  final AnchorKind anchor;

  /// Scanned page index, or 1-based rendered page for a digital page anchor.
  final int page;

  /// Coordinates relative to the anchor rectangle. The first point is also
  /// the text box origin. Values outside [0,1] allow notes in margins.
  final List<InkPoint> points;
  final double width, height, thickness, opacity, fontSize;
  final Color color;
  final TextAlign align;
  final Color? background;
  final bool border;

  /// Optional local authorship label for a future collaboration format.
  final String? author;
  final DateTime createdAt, modifiedAt;
  ScoreAnnotation copyWith({
    String? id,
    String? layerId,
    AnchorKind? anchor,
    String? anchorId,
    int? page,
    List<InkPoint>? points,
    double? width,
    double? height,
    Color? color,
    double? thickness,
    double? opacity,
    String? text,
    double? fontSize,
    TextAlign? align,
    Color? background,
    bool? border,
    String? author,
  }) => ScoreAnnotation(
    id: id ?? this.id,
    layerId: layerId ?? this.layerId,
    kind: kind,
    anchor: anchor ?? this.anchor,
    anchorId: anchorId ?? this.anchorId,
    document: document,
    page: page ?? this.page,
    points: points ?? this.points,
    width: width ?? this.width,
    height: height ?? this.height,
    color: color ?? this.color,
    thickness: thickness ?? this.thickness,
    opacity: opacity ?? this.opacity,
    text: text ?? this.text,
    fontSize: fontSize ?? this.fontSize,
    align: align ?? this.align,
    background: background ?? this.background,
    border: border ?? this.border,
    author: author ?? this.author,
    createdAt: createdAt,
    modifiedAt: DateTime.now().toUtc(),
  );
  Map<String, dynamic> toJson() => {
    'id': id,
    'layer': layerId,
    'kind': kind.name,
    'anchor': anchor.name,
    'anchor_id': anchorId,
    'document': document,
    'page': page,
    'points': points.map((p) => p.toJson()).toList(),
    'width': width,
    'height': height,
    'color': color.toARGB32(),
    'thickness': thickness,
    'opacity': opacity,
    'text': text,
    'font_size': fontSize,
    'align': align.name,
    if (background != null) 'background': background!.toARGB32(),
    'border': border,
    if (author != null) 'author': author,
    'created_at': createdAt.toIso8601String(),
    'modified_at': modifiedAt.toIso8601String(),
  };
  static ScoreAnnotation fromJson(Object? raw) {
    if (raw is! Map) throw const FormatException('Invalid annotation');
    T field<T>(String key) {
      final v = raw[key];
      if (v is! T) throw FormatException('Invalid annotation $key');
      return v;
    }

    double number(String key, {double min = 0, double max = double.infinity}) {
      final v = raw[key];
      if (v is! num || !v.isFinite || v < min || v > max) {
        throw FormatException('Invalid annotation $key');
      }
      return v.toDouble();
    }

    final kind = AnnotationKind.values
        .where((v) => v.name == raw['kind'])
        .firstOrNull;
    final anchor = AnchorKind.values
        .where((v) => v.name == raw['anchor'])
        .firstOrNull;
    final align =
        TextAlign.values.where((v) => v.name == raw['align']).firstOrNull ??
        TextAlign.left;
    if (kind == null || anchor == null) {
      throw const FormatException('Unsupported annotation kind or anchor');
    }
    final points = field<List>('points').map(InkPoint.fromJson).toList();
    if (points.isEmpty ||
        points.length > 100000 ||
        (anchor != AnchorKind.page &&
            (raw['anchor_id'] is! String ||
                (raw['anchor_id'] as String).isEmpty))) {
      throw const FormatException('Invalid annotation geometry or anchor');
    }
    final id = field<String>('id');
    if (id.isEmpty) throw const FormatException('Empty annotation id');
    return ScoreAnnotation(
      id: id,
      layerId: field<String>('layer'),
      kind: kind,
      anchor: anchor,
      anchorId: raw['anchor_id'] as String? ?? '',
      document: field<String>('document'),
      page: field<int>('page'),
      points: points,
      width: number('width'),
      height: number('height'),
      color: Color(field<int>('color')),
      thickness: number('thickness', min: 0.1, max: 500),
      opacity: number('opacity', max: 1),
      text: raw['text'] as String? ?? '',
      fontSize: number('font_size', min: 1, max: 500),
      align: align,
      background: raw['background'] is int
          ? Color(raw['background'] as int)
          : null,
      border: raw['border'] == true,
      author: raw['author'] is String ? raw['author'] as String : null,
      createdAt: DateTime.tryParse(raw['created_at'] as String? ?? ''),
      modifiedAt: DateTime.tryParse(raw['modified_at'] as String? ?? ''),
    );
  }
}

/// Rectangle conversion is independent of viewport zoom and translation.
class AnnotationCoordinates {
  static Offset toLocal(Offset point, Rect anchor) => Offset(
    (point.dx - anchor.left) / anchor.width,
    (point.dy - anchor.top) / anchor.height,
  );
  static Offset fromLocal(Offset point, Rect anchor) => Offset(
    anchor.left + point.dx * anchor.width,
    anchor.top + point.dy * anchor.height,
  );
  static Offset fromScreen(Offset screen, Matrix4 transform) =>
      MatrixUtils.transformPoint(Matrix4.inverted(transform), screen);
  static Offset toScreen(Offset document, Matrix4 transform) =>
      MatrixUtils.transformPoint(transform, document);
  static double distanceToSegment(Offset p, Offset a, Offset b) {
    final d = b - a;
    final len = d.distanceSquared;
    if (len == 0) return (p - a).distance;
    final t = (((p - a).dx * d.dx + (p - a).dy * d.dy) / len).clamp(0.0, 1.0);
    return (p - (a + d * t)).distance;
  }

  static bool shouldSample(Offset previous, Offset next, double thickness) =>
      (next - previous).distance >= math.max(0.7, thickness * 0.25);
}

/// Removes sampled ink near [at] and returns the remaining editable pieces.
/// The first piece keeps the stable ID; extra pieces receive new IDs.
List<ScoreAnnotation> splitStrokeAt(
  ScoreAnnotation stroke,
  Rect anchor,
  Offset at,
  double radius,
  String Function() nextId,
) {
  if (stroke.kind == AnnotationKind.text) return [stroke];
  final absolute = [
    for (final p in stroke.points)
      AnnotationCoordinates.fromLocal(Offset(p.x, p.y), anchor),
  ];
  final erased = [for (final p in absolute) (p - at).distance <= radius];
  if (!erased.contains(true)) {
    var nearest = 0;
    for (var i = 1; i < absolute.length; i++) {
      if ((absolute[i] - at).distance < (absolute[nearest] - at).distance) {
        nearest = i;
      }
    }
    erased[nearest] = true;
  }
  final runs = <List<InkPoint>>[];
  var run = <InkPoint>[];
  for (var i = 0; i < stroke.points.length; i++) {
    if (erased[i]) {
      if (run.isNotEmpty) runs.add(run);
      run = [];
    } else {
      run.add(stroke.points[i]);
    }
  }
  if (run.isNotEmpty) runs.add(run);
  return [
    for (var i = 0; i < runs.length; i++)
      stroke.copyWith(id: i == 0 ? stroke.id : nextId(), points: runs[i]),
  ];
}
