// Step 16.5.3 / 16.5.4: digital score preview state (pure Dart; engine calls
// are replaced by the recorded result of a real native render).

import 'dart:async';
import 'dart:convert';
import 'dart:io';

import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/preview.dart';
import 'package:navasync_app/src/state/preview_controller.dart';

void main() {
  final renderJson = jsonDecode(
    File('test/fixtures/preview_render_first_score.json').readAsStringSync(),
  ) as Map<String, dynamic>;
  final svg = File('test/fixtures/preview_page_first_score.svg')
      .readAsStringSync();
  Map<String, dynamic> exportJson({
    String status = 'partial',
    List<Map<String, dynamic>> omitted = const [],
  }) => jsonDecode(
    jsonEncode({
      'format': 'navasync.preview/1',
      'status': status,
      'musicxml': '<score-partwise/>',
      'source_map': {
        'events': [
          {
            'musicxml_id': 'p1_note_N1',
            'kind': 'note',
            'id': 'note_N1',
            'source_symbol_id': 'N1',
          },
        ],
      },
      'report': {
        'policy': 'draft',
        'counts': {'notes': 13, 'rests': 2},
        'omitted': omitted,
        'provisional_measures': ['P1-m2'],
        'warnings': ['measure ML2: incomplete'],
      },
    }),
  ) as Map<String, dynamic>;
  const counts = RecognitionCounts(
    notes: 14,
    rests: 2,
    unresolvedPitches: 1,
    unresolvedDurations: 0,
    pagesWithDurations: 1,
  );

  Future<bool> gen(
    PreviewController c, {
    String revision = 'r1',
    String doc = '1',
    Future<Map<String, dynamic>> Function(int, Map<String, dynamic>)? exportFn,
    Future<(Map<String, dynamic>, List<String>)> Function(
      int,
      Map<String, dynamic>,
    )?
    renderFn,
  }) => c.generate(
    documentKey: doc,
    revision: revision,
    scope: -1,
    counts: counts,
    exportMusicXml: exportFn ?? (s, q) async => exportJson(),
    render: renderFn ?? (s, q) async => (renderJson, [svg]),
  );

  test(
    'generation goes through MusicXML and rendering to ready with warnings',
    () async {
      final c = PreviewController();
      final seen = <PreviewStatus>[];
      c.addListener(() => seen.add(c.status));
      Map<String, dynamic>? request;
      expect(
        await gen(
          c,
          renderFn: (s, q) async {
            request = q;
            return (renderJson, [svg]);
          },
        ),
        isTrue,
      );
      expect(
        seen,
        containsAllInOrder([
          PreviewStatus.generatingMusicXml,
          PreviewStatus.rendering,
          PreviewStatus.readyWithWarnings,
        ]),
      );
      expect(request!['policy'], 'draft', reason: 'draft is the default');
      final d = c.result!.diagnostics;
      expect(d.recognizedNotes, 14);
      expect(d.exportedNotes, 13);
      expect(d.renderedNotes, 13);
      expect(d.renderedRests, 2);
      expect(d.unresolvedPitches, 1);
      expect(d.provisionalMeasures, 1);
      expect(d.draftIncomplete, isTrue);
      expect(d.emptyReason, isNull);
      expect(c.pageCount, 1);
      expect(c.result!.scene(1), isNotNull);
    },
  );

  test('omitted events are counted and reported, never hidden', () async {
    final c = PreviewController();
    await gen(
      c,
      exportFn: (s, q) async => exportJson(
        omitted: [
          {
            'id': 'note_N9',
            'kind': 'note',
            'page_index': 0,
            'staff_index': 0,
            'measure_id': 'ML1',
            'reason': 'no pitch',
          },
          {
            'id': 'rest_R2',
            'kind': 'rest',
            'page_index': 0,
            'staff_index': 0,
            'measure_id': 'ML1',
            'reason': 'no duration',
          },
        ],
      ),
    );
    final d = c.result!.diagnostics;
    expect(d.omittedNotes, 1);
    expect(d.omittedRests, 1);
    expect(d.lines, contains('Omitted: 1 notes, 1 rests'));
  });

  test('an empty strict export is explained, not shown as a score', () async {
    final c = PreviewController()
      ..setConfig(const RenderConfig(policy: 'strict'));
    await gen(
      c,
      exportFn: (s, q) async => jsonDecode(
        jsonEncode({
          'format': 'navasync.preview/1',
          'status': 'empty',
          'source_map': {'events': []},
          'report': {
            'policy': 'strict',
            'counts': {'notes': 0},
            'omitted': [],
          },
        }),
      ) as Map<String, dynamic>,
      renderFn: (s, q) async => (
        jsonDecode(
          jsonEncode({
            'format': 'navasync.preview_render/1',
            'status': 'empty',
            'manifest': {'pages': []},
            'map': {},
            'report': {},
          }),
        ) as Map<String, dynamic>,
        <String>[],
      ),
    );
    expect(c.status, PreviewStatus.noRenderableEvents, reason: '${c.error}');
    expect(c.result!.diagnostics.emptyReason, contains('strict'));
  });

  test('failures are reported with the engine message', () async {
    final c = PreviewController();
    expect(
      await gen(
        c,
        renderFn: (s, q) async =>
            throw const FormatException('renderer unavailable'),
      ),
      isFalse,
    );
    expect(c.status, PreviewStatus.failed);
    expect(c.error, contains('renderer unavailable'));
    // Invalid settings never reach the engine.
    c.setConfig(const RenderConfig(scale: 0));
    var called = false;
    await gen(
      c,
      exportFn: (s, q) async {
        called = true;
        return exportJson();
      },
    );
    expect(called, isFalse);
    expect(c.error, contains('scale'));
  });

  test(
    'invalid replacement keeps the last displayable score and permits retry',
    () async {
      final c = PreviewController();
      expect(await gen(c), isTrue);
      final previous = c.result;
      final broken = jsonDecode(jsonEncode(renderJson)) as Map<String, dynamic>;
      (broken['manifest'] as Map<String, dynamic>)['pages'] = [];
      expect(await gen(c, renderFn: (s, q) async => (broken, [svg])), isFalse);
      expect(c.result, same(previous));
      expect(c.status, PreviewStatus.failed);
      expect(c.busy, isFalse);
      expect(c.failureStage, 'render validation');
      expect(await gen(c), isTrue);
      expect(c.status, isNot(PreviewStatus.failed));
    },
  );

  test('settings changed during rendering are visible as pending', () async {
    final c = PreviewController();
    final pending = Completer<(Map<String, dynamic>, List<String>)>();
    final first = gen(c, renderFn: (s, q) => pending.future);
    await Future<void>.delayed(Duration.zero);
    c.setConfig(c.config.copyWith(omissionMarks: true));
    pending.complete((renderJson, [svg]));
    expect(await first, isTrue);
    expect(c.settingsChanged, isTrue);
    expect(await gen(c), isTrue);
    expect(c.settingsChanged, isFalse);
  });

  test(
    'a later recognition revision outdates the render; the same one does not',
    () async {
      final c = PreviewController();
      await gen(c, revision: 'r1');
      c.recognitionChanged('r1');
      expect(c.outdated, isFalse);
      c.recognitionChanged('r2');
      expect(c.status, PreviewStatus.outdated);
      expect(c.result, isNotNull, reason: 'the outdated score stays visible');
      await gen(c, revision: 'r2');
      expect(c.outdated, isFalse);
    },
  );

  test('a slower earlier render never replaces a newer one', () async {
    final c = PreviewController();
    final slow = Completer<(Map<String, dynamic>, List<String>)>();
    final first = gen(c, revision: 'old', renderFn: (s, q) => slow.future);
    await Future<void>.delayed(Duration.zero);
    await gen(c, revision: 'new');
    slow.complete((renderJson, [svg]));
    expect(await first, isFalse);
    expect(c.result!.sourceRevision, 'new');
  });

  test('a document change discards the preview and pending results', () async {
    final c = PreviewController();
    final slow = Completer<(Map<String, dynamic>, List<String>)>();
    final pending = gen(c, doc: '1', renderFn: (s, q) => slow.future);
    await Future<void>.delayed(Duration.zero);
    c.reset('2');
    slow.complete((renderJson, [svg]));
    expect(await pending, isFalse);
    expect(c.result, isNull);
    expect(c.status, PreviewStatus.notGenerated);
  });

  test('selection: by rendered position and by recognised symbol, kept across regeneration', () async {
    final c = PreviewController();
    await gen(c);
    final n2 = c.result!.score.entries.firstWhere(
      (e) => e.sourceSymbolId == 'N2',
    );
    final b = n2.box!;
    expect(c.selectAt(b.x + 1, b.y + 1)?.sourceSymbolId, 'N2');
    expect(c.selectedEntry?.musicXmlId, n2.musicXmlId);
    await gen(c, revision: 'r2');
    expect(
      c.selectedMusicXmlId,
      n2.musicXmlId,
      reason: 'same native id after regeneration',
    );
    expect(c.selectSource(0, 'N3')?.sourceSymbolId, 'N3');
    expect(
      c.selectSource(0, 'N999'),
      isNull,
      reason: 'omitted or unknown symbols are not guessed',
    );
    expect(c.selectedMusicXmlId, isNull);
    expect(c.selectAt(1, 1), isNull, reason: 'empty paper selects nothing');
  });

  test(
    'draft is requested by default, the same request for export and render',
    () async {
      final c = PreviewController();
      final requests = <Map<String, dynamic>>[];
      await gen(
        c,
        exportFn: (s, q) async {
          requests.add(q);
          return exportJson();
        },
        renderFn: (s, q) async {
          requests.add(q);
          return (renderJson, [svg]);
        },
      );
      expect(requests, hasLength(2));
      for (final q in requests) {
        expect(q['policy'], 'draft');
        expect(
          q['omission_marks'],
          isFalse,
          reason: 'omissions go to the diagnostics, not over the score',
        );
      }
      expect(
        c.result!.diagnostics.policy,
        'draft',
        reason: 'read back from the export report',
      );
      expect(c.result!.diagnostics.lines.first, 'Export policy: draft');
      c.setConfig(c.config.copyWith(policy: 'strict', omissionMarks: true));
      requests.clear();
      await gen(
        c,
        exportFn: (s, q) async {
          requests.add(q);
          return exportJson();
        },
      );
      expect(requests.single['policy'], 'strict');
      expect(requests.single['omission_marks'], isTrue);
      expect(c.config.scale, 40, reason: 'copyWith keeps the other settings');
    },
  );

  // Regression (preview fix): a page whose noteheads were all omitted (no
  // clef, so no pitch) rendered one rest and empty staves, and was reported
  // as "Ready with warnings".
  test(
    'recognised notes of which none rendered is not a successful preview',
    () async {
      final c = PreviewController();
      final omitted = [
        for (var i = 1; i <= 5; i++)
          {
            'id': 'note_N$i',
            'kind': 'note',
            'page_index': 0,
            'staff_index': 0,
            'measure_id': 'ML1',
            'reason': 'pitch unknown (unknown)',
          },
        {
          'id': 'note_N9',
          'kind': 'note',
          'page_index': 0,
          'staff_index': 1,
          'measure_id': 'ML2',
          'reason': 'duration unknown',
        },
        {
          'id': 'note_N10',
          'kind': 'note',
          'page_index': 0,
          'staff_index': -1,
          'measure_id': '',
          'reason': 'no staff or measure association',
        },
      ];
      final restOnly =
          jsonDecode(jsonEncode(renderJson)) as Map<String, dynamic>;
      final events =
          (restOnly['map'] as Map<String, dynamic>)['events'] as List;
      events.retainWhere((e) => (e as Map)['kind'] == 'rest');
      (restOnly['report'] as Map<String, dynamic>)['mapped_notes'] = 0;
      await c.generate(
        documentKey: '1',
        revision: 'r1',
        scope: -1,
        counts: const RecognitionCounts(
          notes: 328,
          rests: 1,
          unresolvedPitches: 328,
          pagesWithDurations: 1,
        ),
        exportMusicXml: (s, q) async => exportJson(omitted: omitted),
        render: (s, q) async => (restOnly, [svg]),
      );
      expect(c.status, PreviewStatus.noRenderableEvents);
      final d = c.result!.diagnostics;
      expect(d.noNotesRendered, isTrue);
      expect(
        d.emptyReason,
        startsWith(
          'No musical notes could be rendered. Check pitch interpretation, duration '
          'calculation and export diagnostics.',
        ),
      );
      expect(d.emptyReason, contains('5 × unknown pitch'));
      expect(d.omissions[OmissionCategory.pitch]!.map(omissionSourceSymbol), [
        'N1',
        'N2',
        'N3',
        'N4',
        'N5',
      ]);
      expect(d.omissions[OmissionCategory.duration]!.single.id, 'note_N9');
      expect(d.omissions[OmissionCategory.association]!.single.id, 'note_N10');
      expect(
        c.result!.scene(1),
        isNotNull,
        reason: 'the rendered page stays viewable',
      );
    },
  );

  test('a rest-only score is not reported as lost notes', () async {
    final c = PreviewController();
    final restOnly = jsonDecode(jsonEncode(renderJson)) as Map<String, dynamic>;
    ((restOnly['map'] as Map<String, dynamic>)['events'] as List).retainWhere(
      (e) => (e as Map)['kind'] == 'rest',
    );
    (restOnly['report'] as Map<String, dynamic>)['mapped_notes'] = 0;
    await c.generate(
      documentKey: '1',
      revision: 'r1',
      scope: -1,
      counts: const RecognitionCounts(
        notes: 0,
        rests: 2,
        pagesWithDurations: 1,
      ),
      exportMusicXml: (s, q) async => exportJson(),
      render: (s, q) async => (restOnly, [svg]),
    );
    expect(c.status, isNot(PreviewStatus.noRenderableEvents));
    expect(c.result!.diagnostics.emptyReason, isNull);
    expect(c.result!.diagnostics.restOnly, isTrue);
  });

  test('omission reasons are grouped', () {
    expect(
      OmissionCategory.of('pitch unknown (unknown)'),
      OmissionCategory.pitch,
    );
    expect(OmissionCategory.of('duration unknown'), OmissionCategory.duration);
    expect(
      OmissionCategory.of('duration unresolved'),
      OmissionCategory.duration,
    );
    expect(
      OmissionCategory.of('rest duration unknown'),
      OmissionCategory.duration,
    );
    expect(
      OmissionCategory.of('no staff or measure association'),
      OmissionCategory.association,
    );
    expect(
      OmissionCategory.of('uncertain pitch or duration (strict)'),
      OmissionCategory.strict,
    );
    expect(
      OmissionCategory.of('measure not exported (strict)'),
      OmissionCategory.strict,
    );
    expect(
      OmissionCategory.of('duration 7/12 not representable'),
      OmissionCategory.unsupported,
    );
    expect(
      OmissionCategory.of('duration differs from the other notes of its stem'),
      OmissionCategory.unsupported,
    );
    expect(
      omissionSourceSymbol(
        const PreviewOmission('rest_R3', 'rest', 0, 0, 'M1', ''),
      ),
      'R3',
    );
    expect(
      omissionSourceSymbol(
        const PreviewOmission('ML4', 'measure', 0, 0, 'ML4', ''),
      ),
      '',
    );
  });

  test('settings persist; derived artifacts do not', () async {
    final c = PreviewController()
      ..setMode(ScoreMode.sideBySide)
      ..setFit(PreviewFit.page)
      ..setAutoRegenerate(true)
      ..setAllPages(false)
      ..setConfig(
        const RenderConfig(policy: 'strict', scale: 55, omissionMarks: true),
      );
    await gen(c);
    final j = jsonDecode(jsonEncode(c.toJson())) as Map<String, dynamic>;
    expect(j.containsKey('svg'), isFalse);
    expect(jsonEncode(j).contains('<svg'), isFalse);
    final d = PreviewController()..applyJson(j);
    expect(d.mode, ScoreMode.sideBySide);
    expect(d.fit, PreviewFit.page);
    expect(d.autoRegenerate, isTrue);
    expect(d.allPages, isFalse);
    expect(d.config.policy, 'strict');
    expect(d.config.scale, 55);
    expect(d.config.omissionMarks, isTrue);
    expect(d.result, isNull);
    // Unknown or invalid values keep the defaults.
    final e = PreviewController()
      ..applyJson({
        'mode': 'bogus',
        'render': {'scale': -4},
      });
    expect(e.mode, ScoreMode.recognition);
    expect(e.config.scale, 40);
  });
}
