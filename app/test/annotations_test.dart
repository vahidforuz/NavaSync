import 'dart:convert';
import 'dart:ui';

import 'package:flutter/material.dart' show Colors;
import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/annotations.dart';
import 'package:navasync_app/src/models/score_layout.dart';
import 'package:navasync_app/src/project/project_file.dart';
import 'package:navasync_app/src/state/annotations.dart';

void main() {
  ScoreAnnotation stroke({AnchorKind anchor = AnchorKind.page, String anchorId = ''}) =>
      ScoreAnnotation(
        id: 'ink-1', layerId: 'personal', kind: AnnotationKind.pen,
        anchor: anchor, anchorId: anchorId, document: 'digital', page: 1,
        points: const [InkPoint(0.1, 0.2), InkPoint(0.3, 0.4)],
        width: 0, height: 0, color: Colors.red, thickness: 3, opacity: 1,
      );

  test('score input modes have exclusive capabilities', () {
    expect(ScoreInteractionMode.read.allowsMusicInput, false);
    expect(ScoreInteractionMode.read.allowsAnnotationInput, false);
    expect(ScoreInteractionMode.edit.allowsMusicInput, true);
    expect(ScoreInteractionMode.edit.allowsAnnotationInput, false);
    expect(ScoreInteractionMode.annotate.allowsMusicInput, false);
    expect(ScoreInteractionMode.annotate.allowsAnnotationInput, true);
  });

  test('page ink survives mode changes and project serialization', () {
    final controller = AnnotationController();
    controller.setMode(ScoreInteractionMode.annotate);
    controller.add(stroke());
    controller.setMode(ScoreInteractionMode.edit);
    controller.setMode(ScoreInteractionMode.read);
    expect(controller.items, hasLength(1));
    final project = ProjectFile(
      document: ProjectDocumentRef(path: '/tmp/score.png'),
      parameters: const {}, pages: const [], workspace: const {},
      annotations: controller.toJson(),
    );
    final restored = ProjectFile.parse(jsonEncode(project.toJson()));
    final copy = AnnotationController()..load(restored.annotations);
    expect(copy.items.single.id, 'ink-1');
    expect(copy.items.single.points, hasLength(2));
    controller.dispose();
    copy.dispose();
  });

  test('finite page geometry resolves; unavailable geometry preserves ink', () {
    final controller = AnnotationController()..add(stroke());
    final ink = controller.items.single;
    expect(controller.resolve(ink, document: 'digital', page: 1,
      size: const Size(840, 1188)), const Rect.fromLTWH(0, 0, 840, 1188));
    expect(controller.resolve(ink, document: 'digital', page: 1,
      size: const Size(0, 1188)), isNull);
    expect(controller.resolve(ink, document: 'digital', page: 1,
      size: const Size(double.infinity, 1188)), isNull);
    expect(controller.items, hasLength(1));
    controller.dispose();
  });

  test('unresolved note anchor remains stored after loading', () {
    final controller = AnnotationController()
      ..add(stroke(anchor: AnchorKind.note, anchorId: 'missing-note'));
    expect(controller.resolve(controller.items.single, document: 'digital',
      page: 1, size: const Size(840, 1188)), isNull);
    final copy = AnnotationController()..load(controller.toJson());
    expect(copy.items.single.anchorId, 'missing-note');
    controller.dispose();
    copy.dispose();
  });

  test('stable measure key survives layout configuration changes', () {
    const key = 'p0:measure-3';
    expect(measureLayoutKey(0, 'measure-3'), key);
    final layout = ScoreLayoutConfig.automatic.withBreak(key);
    expect(layout.hasBreakAt(key), true);
    expect(ScoreLayoutConfig.fromJson(layout.toRequest()).hasBreakAt(key), true);
  });
}
