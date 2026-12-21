import '../models/duration.dart' show Fraction;
import '../models/preview.dart';
import '../native/engine.dart';
import '../state/app_state.dart';
import 'score_timeline.dart';

/// Bridges the corrected native event listing (Step 17 onsets, effective
/// durations, voices and chords) and the rendered SVG source map. No timing
/// is inferred from pixel distances.
///
/// Problems of single events, measures or pages are warnings (Flexible
/// validation, the default): the measure is followed best effort from its
/// time signature, with estimated timing (labelled), measure by measure, or
/// skipped. Problems that prevent following at all are errors. [strict]
/// (Strict validation) turns every warning into an error.
///
/// Only the scanned pages that are part of the digital score are followed:
/// a draft score leaves out pages without the Durations stage.
ScoreTimeline buildFollowTimeline(AppState state, {bool strict = false}) {
  final preview = state.preview.result;
  final export = preview?.export;
  if (preview == null || export == null) {
    return ScoreTimeline.build(
      const [],
      extraErrors: const [
        'Generate the digital score (Digital score view) before using Follow Score.',
      ],
    );
  }
  final issues = <FollowIssue>[]; // errors
  final warnings = <FollowIssue>[]; // not tied to one measure
  final measureWarnings = <int, List<FollowIssue>>{};
  void warn(
    int ordinal,
    String message, {
    String? reason,
    int? page,
    int? staff,
    String? expected,
    String? recognised,
  }) => measureWarnings
      .putIfAbsent(ordinal, () => [])
      .add(
        FollowIssue(
          message,
          reason: reason,
          page: page,
          staff: staff,
          measure: ordinal,
          expected: expected,
          recognised: recognised,
        ),
      );
  // A page-level problem: a warning (Flexible) or an error (Strict).
  void pageProblem(FollowIssue issue) => (strict ? issues : warnings).add(issue);
  if (preview.sourceRevision != state.recognitionRevision) {
    issues.add(
      const FollowIssue(
        'The digital score is outdated: regenerate it before following.',
      ),
    );
  }
  final byOrdinal = <int, List<PreviewMeasure>>{};
  final measureOrdinal = <String, int>{};
  final suffix = RegExp(r'-m(\d+)$');
  String measureKey(int page, int staff, String id) => '$page|$staff|$id';
  for (final measure in export.measures) {
    if (measure.padding ||
        measure.pageIndex == null ||
        measure.staffIndex == null ||
        measure.measureId == null) {
      continue;
    }
    final ordinal = int.tryParse(
      suffix.firstMatch(measure.musicXmlId)?.group(1) ?? '',
    );
    if (ordinal == null) {
      warnings.add(
        FollowIssue(
          'Measure ${measure.number}: missing stable score order; not followed',
          page: measure.pageIndex! + 1,
          staff: measure.staffIndex! + 1,
          measure: measure.number,
        ),
      );
      continue;
    }
    byOrdinal.putIfAbsent(ordinal, () => []).add(measure);
    measureOrdinal[measureKey(
          measure.pageIndex!,
          measure.staffIndex!,
          measure.measureId!,
        )] =
        ordinal;
  }
  final rendered = <String, RenderMapEntry>{};
  for (final entry in preview.score.entries) {
    if (entry.box != null && entry.renderedPage > 0 && entry.isMapped) {
      rendered['${entry.sourcePageIndex}|${entry.sourceSymbolId}'] = entry;
    }
  }
  final previewEvents = <String, PreviewEvent>{
    for (final e in export.events) '${e.pageIndex}|${e.sourceSymbolId}': e,
  };
  final slots = <String, StaffSlot>{};
  for (var page = 1; page <= state.preview.pageCount; page++) {
    for (final slot in state.staffSlots(page)) {
      slots[measureKey(slot.sourcePage, slot.staffIndex, slot.measureId)] =
          slot;
    }
  }
  final eventsByOrdinal = <int, List<FollowEvent>>{};
  final approximateOrdinals = <int>{};
  // The scanned pages that are part of the digital score. A draft score of
  // all pages contains only the pages whose Durations stage is complete;
  // asking the engine for the notes of another page fails, and must not
  // stop the pages that are present from being followed.
  final exportedPages = <int>{
    for (final m in export.measures)
      if (!m.padding && m.pageIndex != null) m.pageIndex!,
  };
  final sourcePages = preview.scope == -1
      ? (exportedPages.toList()..sort())
      : [preview.scope];
  if (preview.scope == -1) {
    for (var page = 0; page < state.pageCount; page++) {
      if (exportedPages.contains(page)) continue;
      pageProblem(
        FollowIssue(
          'Page ${page + 1} is not in the digital score (recognition up to Durations is incomplete)'
          '${strict ? '' : '; skipped'}',
          reason:
              'Page ${page + 1} has no recognised rhythm: run recognition up to Durations on it, '
              'then regenerate the digital score',
          page: page + 1,
        ),
      );
    }
  }
  for (final sourcePage in sourcePages) {
    List<EditableEvent> events;
    try {
      final engine = state.engine;
      if (engine == null) throw StateError('native engine unavailable');
      events = parseMusicEvents(
        engine.musicEdit(sourcePage, MusicEditRequests.list()),
      );
    } catch (e) {
      final why = e is EngineException ? e.message : '$e';
      pageProblem(
        FollowIssue(
          'Page ${sourcePage + 1}: the recognised notes are unavailable ($why)'
          '${strict ? '' : '; its measures are followed measure by measure'}',
          reason: 'The recognised notes of page ${sourcePage + 1} could not be read: $why',
          page: sourcePage + 1,
        ),
      );
      continue;
    }
    for (final e in events) {
      final ordinal =
          measureOrdinal[measureKey(sourcePage, e.staffIndex, e.measureId)];
      if (ordinal == null) {
        warnings.add(
          FollowIssue(
            'Event ${e.id} (page ${sourcePage + 1}) is outside the exported measures; not followed',
            page: sourcePage + 1,
            staff: e.staffIndex + 1,
          ),
        );
        continue;
      }
      final onset = BeatFraction.parse(e.onset);
      var duration = BeatFraction.parse(e.effective);
      final unresolved =
          e.durationStatus == 'unresolved' ||
          e.durationStatus == 'unsupported';
      if (onset == null || e.voice == null) {
        warn(
          ordinal,
          'Measure $ordinal: ${e.id} has no reliable onset or duration; not followed',
          page: sourcePage + 1,
          staff: e.staffIndex + 1,
        );
        continue;
      }
      // Flexible: a known onset with an unresolved duration is kept; the
      // timeline estimates its duration (labelled).
      final estimate = duration == null || unresolved;
      if (estimate && strict) {
        warn(
          ordinal,
          'Measure $ordinal: ${e.id} has ${duration == null ? 'no reliable duration' : 'an unresolved duration'}; not followed',
          reason: 'The duration of ${e.id} is unresolved',
          page: sourcePage + 1,
          staff: e.staffIndex + 1,
        );
        continue;
      }
      if (estimate) duration = BeatFraction.zero;
      if (e.voiceAmbiguous) approximateOrdinals.add(ordinal);
      final map = rendered['$sourcePage|${e.id}'];
      final source = previewEvents['$sourcePage|${e.id}'];
      if (map == null || source == null) {
        warn(
          ordinal,
          'Measure $ordinal: ${e.id} is not shown in the digital score${e.isNote && e.name.isEmpty ? ' (pitch unknown)' : ''}; not followed',
          page: sourcePage + 1,
          staff: e.staffIndex + 1,
        );
        continue;
      }
      final scene = preview.scene(map.renderedPage);
      if (scene == null) {
        warn(ordinal, 'Measure $ordinal: rendered page of ${e.id} is unavailable; not followed',
            page: sourcePage + 1, staff: e.staffIndex + 1);
        continue;
      }
      final box = map.box!;
      final localX = box.x - scene.viewBoxOrigin.dx + box.width / 2;
      if (!localX.isFinite || localX < 0 || localX > scene.width) {
        warn(ordinal, 'Measure $ordinal: ${e.id} is outside its rendered page; not followed',
            page: sourcePage + 1, staff: e.staffIndex + 1);
        continue;
      }
      eventsByOrdinal
          .putIfAbsent(ordinal, () => [])
          .add(
            FollowEvent(
              id: e.id,
              part: source.part,
              staff: e.staffIndex,
              voice: e.voice!,
              onset: onset,
              duration: duration,
              durationEstimated: estimate,
              renderedPage: map.renderedPage,
              x: localX,
              top: box.y - scene.viewBoxOrigin.dy,
              bottom: box.y - scene.viewBoxOrigin.dy + box.height,
              isRest: e.isRest,
              pitch: e.name.isEmpty ? null : e.name,
              chordId: e.chordId,
              sourcePage: sourcePage,
              midi: e.midi,
              pitchStatus: e.pitchStatus,
              verified: e.verified || e.provenance != EventProvenance.automatic,
              chord: e.isChord,
            ),
          );
    }
  }
  final measures = <FollowMeasureInput>[];
  for (final ordinal in byOrdinal.keys.toList()..sort()) {
    final parts = byOrdinal[ordinal]!;
    final sourceIds = <String>[];
    final region = <StaffSlot>[];
    final staffRhythms = <FollowStaffRhythm>[];
    BeatFraction? capacity, actual;
    int? numerator, denominator;
    var pickup = false;
    var rhythmStatus = 'complete';
    for (final part in parts) {
      final page = part.pageIndex!,
          staff = part.staffIndex!,
          id = part.measureId!;
      final key = measureKey(page, staff, id);
      sourceIds.add(key);
      final slot = slots[key];
      if (slot == null) {
        warn(ordinal, 'Measure $ordinal: a staff of the measure is not shown in the digital score',
            page: page + 1, staff: staff + 1);
        continue;
      }
      region.add(slot);
      final rhythm = state
          .page(page)
          ?.duration
          ?.measures
          .where((r) => r.staffIndex == staff && r.measureId == id)
          .firstOrNull;
      BeatFraction? fraction(Fraction? f) =>
          f == null ? null : BeatFraction(f.numerator, f.denominator);
      if (rhythm == null ||
          rhythm.capacity == null ||
          rhythm.timeSignature == null) {
        // Timed from another measure's meter by the timeline (labelled).
        rhythmStatus = 'unknown_meter';
        staffRhythms.add(
          FollowStaffRhythm(
            sourcePage: page,
            staff: staff,
            status: 'unknown_meter',
            total: fraction(rhythm?.total),
          ),
        );
        actual ??= fraction(rhythm?.total);
        continue;
      }
      staffRhythms.add(
        FollowStaffRhythm(
          sourcePage: page,
          staff: staff,
          status: rhythm.status,
          capacity: fraction(rhythm.capacity),
          total: fraction(rhythm.total),
          timeSignature: rhythm.timeSignature,
        ),
      );
      final meter = rhythm.timeSignature!.split('/');
      final n = int.tryParse(meter.first),
          d = int.tryParse(meter.length > 1 ? meter[1] : '');
      if (n == null || d == null) {
        rhythmStatus = 'unknown_meter';
        continue;
      }
      final cap = BeatFraction(
        rhythm.capacity!.numerator,
        rhythm.capacity!.denominator,
      );
      final total = rhythm.total == null
          ? cap
          : BeatFraction(rhythm.total!.numerator, rhythm.total!.denominator);
      if (capacity != null &&
          (capacity.compareTo(cap) != 0 ||
              numerator != n ||
              denominator != d)) {
        warn(ordinal, 'Measure $ordinal: the staves have different time signatures',
            page: page + 1, staff: staff + 1,
            expected: '${quarterNotes(capacity)} ($numerator/$denominator)',
            recognised: '${quarterNotes(cap)} ($n/$d)');
      }
      capacity ??= cap;
      actual ??= total;
      numerator ??= n;
      denominator ??= d;
      pickup |= rhythm.possiblePickup && rhythm.status == 'incomplete';
      if (rhythm.status != 'complete' && rhythm.status != 'empty') {
        rhythmStatus = rhythm.status;
      }
      if (part.provisional &&
          (rhythmStatus == 'complete' || rhythmStatus == 'empty')) {
        rhythmStatus = 'provisional';
      }
    }
    if (approximateOrdinals.contains(ordinal) &&
        (rhythmStatus == 'complete' || rhythmStatus == 'empty')) {
      rhythmStatus = 'provisional';
    }
    if (region.isEmpty) {
      final issue = FollowIssue(
        'Measure $ordinal: not found in the digital score (no rendered position)${strict ? '' : '; skipped'}',
        reason: 'The measure has no position in the digital score',
        page: parts.first.pageIndex! + 1,
        measure: ordinal,
      );
      if (strict) {
        issues.add(issue);
      } else {
        warnings.addAll([...?measureWarnings[ordinal], issue]);
      }
      continue;
    }
    final page = region.first.renderedPage;
    if (region.any((s) => s.renderedPage != page)) {
      warn(ordinal, 'Measure $ordinal: its staves are split across rendered pages',
          page: parts.first.pageIndex! + 1);
      region.removeWhere((s) => s.renderedPage != page);
    }
    measures.add(
      FollowMeasureInput(
        number: parts.first.number,
        numerator: numerator ?? 0,
        denominator: denominator ?? 0,
        capacity: capacity ?? BeatFraction.zero,
        actual: actual ?? capacity ?? BeatFraction.zero,
        pickup: pickup,
        rhythmStatus: rhythmStatus,
        renderedPage: page,
        left: region.map((s) => s.left).reduce((a, b) => a < b ? a : b),
        right: region.map((s) => s.right).reduce((a, b) => a > b ? a : b),
        top: region.map((s) => s.top).reduce((a, b) => a < b ? a : b),
        bottom: region.map((s) => s.bottom).reduce((a, b) => a > b ? a : b),
        events: eventsByOrdinal[ordinal] ?? const [],
        sourceIds: sourceIds,
        issues: measureWarnings[ordinal] ?? const [],
        staffRhythms: staffRhythms,
        staffSpace: region.first.lineYs.length > 1
            ? (region.first.lineYs.last - region.first.lineYs.first) / (region.first.lineYs.length - 1)
            : 0,
      ),
    );
  }
  // Omitted notes and rests are reported per event above ("not shown in the
  // digital score"); the timeline still follows their measures.
  return ScoreTimeline.build(
    measures,
    strict: strict,
    extraErrors: issues,
    extraWarnings: warnings,
  );
}
