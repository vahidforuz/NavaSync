// Pipeline registration: the 16 processing steps, their order, and the
// mapping to the engine stages of navasync_c.h (pure Dart, no widgets).

import 'dart:io';

import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/pipeline.dart';
import 'package:navasync_app/src/models/signatures.dart';
import 'package:navasync_app/src/native/bindings.dart';
import 'package:navasync_app/src/native/library_loader.dart';
import 'package:path/path.dart' as p;

/// navasync_c.h, found by walking up from the working directory.
String _header() {
  var dir = Directory.current.absolute.path;
  for (var i = 0; i < 6; i++) {
    final f = File(p.join(dir, 'bindings', 'c_api', 'include', 'navasync', 'navasync_c.h'));
    if (f.existsSync()) return f.readAsStringSync();
    dir = p.dirname(dir);
  }
  fail('navasync_c.h not found');
}

void main() {
  test('all 16 steps are registered, in order, numbered 1-16', () {
    expect(pipelineSteps.map((s) => s.number), List.generate(16, (i) => i + 1));
    expect(pipelineSteps.where((s) => s.isSignatures).single.number, 13);
    expect(pipelineSteps[13].stage, Stage.ledgerLines);
    expect(pipelineSteps[14].stage, Stage.pitch);
    expect(pipelineSteps[15].stage, Stage.duration);
    // Every engine stage appears exactly once.
    expect(pipelineSteps.map((s) => s.stage).whereType<Stage>().toList(), Stage.values);
    expect(PipelineStep.signaturesEngineStage, Stage.barlines);
  });

  test('graphical steps 14-16 are engine stages 13-15; a full run reaches Step 16', () {
    expect([Stage.ledgerLines.id, Stage.pitch.id, Stage.duration.id], [13, 14, 15]);
    expect([Stage.ledgerLines.step, Stage.pitch.step, Stage.duration.step], [14, 15, 16]);
    expect(Stage.barlines.step, 12);
    expect(Stage.last, Stage.duration);
    for (final s in Stage.values) {
      expect(Stage.byId(s.id), s);
      expect(Stage.byName(s.engineName), s);
    }
  });

  test('Dart stage values and ABI version match navasync_c.h', () {
    final h = _header();
    int define(String name) => int.parse(RegExp('$name\\s*=?\\s*(\\d+)').firstMatch(h)!.group(1)!);
    expect(int.parse(RegExp(r'#define NS_ABI_VERSION (\d+)').firstMatch(h)!.group(1)!), kExpectedAbiVersion);
    expect(define('NS_STAGE_COUNT'), Stage.values.length);
    const names = {
      Stage.import: 'NS_STAGE_IMPORT',
      Stage.preprocessing: 'NS_STAGE_PREPROCESSING',
      Stage.deskew: 'NS_STAGE_DESKEW',
      Stage.staffDetection: 'NS_STAGE_STAFF_DETECTION',
      Stage.staffRemoval: 'NS_STAGE_STAFF_REMOVAL',
      Stage.noteheads: 'NS_STAGE_NOTEHEADS',
      Stage.stems: 'NS_STAGE_STEMS',
      Stage.beamsFlags: 'NS_STAGE_BEAMS_FLAGS',
      Stage.clefs: 'NS_STAGE_CLEFS',
      Stage.rests: 'NS_STAGE_RESTS',
      Stage.accidentals: 'NS_STAGE_ACCIDENTALS',
      Stage.barlines: 'NS_STAGE_BARLINES',
      Stage.ledgerLines: 'NS_STAGE_LEDGER_LINES',
      Stage.pitch: 'NS_STAGE_PITCH',
      Stage.duration: 'NS_STAGE_DURATION',
    };
    for (final e in names.entries) {
      expect(define(e.value), e.key.id, reason: e.value);
    }
  });

  test('an installed bundle prefers its own lib/ over build trees', () {
    final c = nativeLibraryCandidates(environment: const {}, executable: '/opt/app/navasync_app', workingDir: '/w');
    expect(c.first, p.join('/opt/app', 'lib', nativeLibraryFileName));
    expect(c, contains(p.join('/w', 'build', 'default', 'bindings', 'c_api', nativeLibraryFileName)));
    final explicit = nativeLibraryCandidates(
        environment: const {'NAVASYNC_LIBRARY': '/x/libnavasync_c.so'}, executable: '/opt/app/a', workingDir: '/w');
    expect(explicit.first, '/x/libnavasync_c.so');
  });

  test('long Step 13 detail lists are capped', () {
    final many = [for (var i = 0; i < 40; i++) 'w$i'];
    final shown = limitDetails(many, 12);
    expect(shown.length, 13);
    expect(shown.last, contains('28 more'));
    expect(limitDetails(['a', 'b'], 12), ['a', 'b']);
  });
}
