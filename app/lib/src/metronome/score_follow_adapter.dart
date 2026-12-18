import '../models/preview.dart';
import '../state/app_state.dart';
import 'score_timeline.dart';

/// Bridges the corrected native event listing (Step 17 onsets, effective
/// durations, voices and chords) and the rendered SVG source map. No timing
/// is inferred from pixel distances.
///
/// Problems of single events or measures are warnings of their measure (the
/// measure is then followed best effort from its time signature); problems
/// that prevent following at all are errors. [strict] turns every warning
/// into an error.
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
  final issues = <String>[]; // errors
  final warnings = <String>[]; // not tied to one measure
  final measureWarnings = <int, List<String>>{};
  void warn(int ordinal, String message) =>
      measureWarnings.putIfAbsent(ordinal, () => []).add(message);
  if (preview.sourceRevision != state.recognitionRevision) {
    issues.add(
      'The digital score is outdated: regenerate it before following.',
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
      warnings.add('Measure ${measure.number}: missing stable score order; not followed');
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
  final sourcePages = preview.scope == -1
      ? [for (var page = 0; page < state.pageCount; page++) page]
      : [preview.scope];
  for (final sourcePage in sourcePages) {
    List<EditableEvent> events;
    try {
      final engine = state.engine;
      if (engine == null) throw StateError('native engine unavailable');
      events = parseMusicEvents(
        engine.musicEdit(sourcePage, MusicEditRequests.list()),
      );
    } catch (_) {
      issues.add(
        'Page ${sourcePage + 1}: the recognised notes are unavailable (run recognition up to Durations)',
      );
      continue;
    }
    for (final e in events) {
      final ordinal =
          measureOrdinal[measureKey(sourcePage, e.staffIndex, e.measureId)];
      if (ordinal == null) {
        warnings.add('Event ${e.id} (page ${sourcePage + 1}) is outside the exported measures; not followed');
        continue;
      }
      final onset = BeatFraction.parse(e.onset);
      final duration = BeatFraction.parse(e.effective);
      if (onset == null || duration == null || e.voice == null) {
        warn(ordinal, 'Measure $ordinal: ${e.id} has no reliable onset or duration; not followed');
        continue;
      }
      if (e.durationStatus == 'unresolved' ||
          e.durationStatus == 'unsupported') {
        warn(ordinal, 'Measure $ordinal: ${e.id} has an unresolved duration; not followed');
        continue;
      }
      if (e.voiceAmbiguous) approximateOrdinals.add(ordinal);
      final map = rendered['$sourcePage|${e.id}'];
      final source = previewEvents['$sourcePage|${e.id}'];
      if (map == null || source == null) {
        warn(ordinal, 'Measure $ordinal: ${e.id} is not shown in the digital score${e.isNote && e.name.isEmpty ? ' (pitch unknown)' : ''}; not followed');
        continue;
      }
      final scene = preview.scene(map.renderedPage);
      if (scene == null) {
        warn(ordinal, 'Measure $ordinal: rendered page of ${e.id} is unavailable; not followed');
        continue;
      }
      final box = map.box!;
      final localX = box.x - scene.viewBoxOrigin.dx + box.width / 2;
      if (!localX.isFinite || localX < 0 || localX > scene.width) {
        warn(ordinal, 'Measure $ordinal: ${e.id} is outside its rendered page; not followed');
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
              renderedPage: map.renderedPage,
              x: localX,
              top: box.y - scene.viewBoxOrigin.dy,
              bottom: box.y - scene.viewBoxOrigin.dy + box.height,
              isRest: e.isRest,
              pitch: e.name.isEmpty ? null : e.name,
              chordId: e.chordId,
              sourcePage: sourcePage,
            ),
          );
    }
  }
  final measures = <FollowMeasureInput>[];
  for (final ordinal in byOrdinal.keys.toList()..sort()) {
    final parts = byOrdinal[ordinal]!;
    final sourceIds = <String>[];
    final region = <StaffSlot>[];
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
        warn(ordinal, 'Measure $ordinal: a staff of the measure is not shown in the digital score');
        continue;
      }
      region.add(slot);
      final rhythm = state
          .page(page)
          ?.duration
          ?.measures
          .where((r) => r.staffIndex == staff && r.measureId == id)
          .firstOrNull;
      if (rhythm == null ||
          rhythm.capacity == null ||
          rhythm.timeSignature == null) {
        // Timed from the previous measure's meter by the timeline (labelled).
        rhythmStatus = 'unknown_meter';
        continue;
      }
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
        warn(ordinal, 'Measure $ordinal: the staves have different time signatures');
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
      issues.add('Measure $ordinal: not found in the digital score (no rendered position)');
      continue;
    }
    final page = region.first.renderedPage;
    if (region.any((s) => s.renderedPage != page)) {
      warn(ordinal, 'Measure $ordinal: its staves are split across rendered pages');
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
        warnings: measureWarnings[ordinal] ?? const [],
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
