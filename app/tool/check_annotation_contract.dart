// Pure Dart contract check; runs without Flutter's graphical test harness.
import 'dart:convert';
import 'dart:io';

import 'package:navasync_app/src/models/score_layout.dart';
import 'package:navasync_app/src/project/project_file.dart';

void check(bool condition, String message) {
  if (!condition) throw StateError(message);
}

void main() {
  const key = 'p0:measure-3';
  final layout = ScoreLayoutConfig.automatic.withBreak(key)
      .copyWith(measuresPerSystem: 4);
  final restoredLayout = ScoreLayoutConfig.fromJson(layout.toRequest());
  check(restoredLayout == layout, 'Layout settings lost in request round trip');
  check(restoredLayout.hasBreakAt(key), 'Manual system break lost');

  final annotations = <String, dynamic>{
    'version': 1,
    'layers': <Object>[],
    'items': <Object>[],
    'active_layer': 'personal',
  };
  final project = ProjectFile(
    document: ProjectDocumentRef(path: '/tmp/score.png'),
    parameters: const {},
    pages: const [],
    workspace: {'preview': {'render': {'layout': layout.toRequest()}}},
    annotations: annotations,
  );
  final loaded = ProjectFile.parse(jsonEncode(project.toJson()));
  check(loaded.annotations?['version'] == 1, 'Annotation schema lost');
  check(jsonEncode(loaded.annotations) == jsonEncode(annotations),
      'Annotation payload changed');
  final savedLayout = (loaded.workspace['preview'] as Map<String, dynamic>)['render']
      as Map<String, dynamic>;
  check(ScoreLayoutConfig.fromJson(savedLayout['layout']) == layout,
      'Project layout changed');

  final invalid = Map<String, dynamic>.from(project.toJson())
    ..['annotations'] = {'version': 2};
  var rejected = false;
  try {
    ProjectFile.parse(jsonEncode(invalid));
  } on ProjectException {
    rejected = true;
  }
  check(rejected, 'Unsupported annotation schema was accepted');
  stdout.writeln('Annotation project and layout contracts passed.');
}
