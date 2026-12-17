/// Exact, renderer-independent rhythmic timeline. Values are quarter notes.
/// The adapter supplies native Step 17 onsets/effective durations and SVG map
/// positions; this file never infers musical time from graphical spacing.
class BeatFraction implements Comparable<BeatFraction> {
  BeatFraction(int numerator, int denominator)
    : assert(denominator > 0),
      numerator = numerator ~/ _gcd(numerator.abs(), denominator),
      denominator = denominator ~/ _gcd(numerator.abs(), denominator);
  final int numerator, denominator;
  static int _gcd(int a, int b) {
    while (b != 0) {
      final t = a % b;
      a = b;
      b = t;
    }
    return a == 0 ? 1 : a;
  }

  static BeatFraction? parse(String? text) {
    if (text == null) return null;
    final parts = text.trim().split('/');
    if (parts.length > 2 || parts.isEmpty) return null;
    final n = int.tryParse(parts[0]);
    final d = parts.length == 2 ? int.tryParse(parts[1]) : 1;
    return n == null || d == null || d <= 0 ? null : BeatFraction(n, d);
  }

  static final zero = BeatFraction(0, 1);
  BeatFraction operator +(BeatFraction other) => BeatFraction(
    numerator * other.denominator + other.numerator * denominator,
    denominator * other.denominator,
  );
  BeatFraction operator -(BeatFraction other) => BeatFraction(
    numerator * other.denominator - other.numerator * denominator,
    denominator * other.denominator,
  );
  @override
  int compareTo(BeatFraction other) =>
      (numerator * other.denominator).compareTo(other.numerator * denominator);
  bool operator <(BeatFraction other) => compareTo(other) < 0;
  bool operator <=(BeatFraction other) => compareTo(other) <= 0;
  bool operator >(BeatFraction other) => compareTo(other) > 0;
  bool operator >=(BeatFraction other) => compareTo(other) >= 0;
  @override
  bool operator ==(Object other) => other is BeatFraction &&
      numerator == other.numerator && denominator == other.denominator;
  @override
  int get hashCode => Object.hash(numerator, denominator);
  double get value => numerator / denominator;
  @override
  String toString() =>
      denominator == 1 ? '$numerator' : '$numerator/$denominator';
}

class FollowEvent {
  const FollowEvent({
    required this.id,
    required this.part,
    required this.staff,
    required this.voice,
    required this.onset,
    required this.duration,
    required this.renderedPage,
    required this.x,
    required this.top,
    required this.bottom,
    required this.isRest,
    this.pitch,
    this.chordId,
    this.sourcePage = 0,
  });
  /// Scanned page of the event (symbol ids are unique per scanned page only).
  final int sourcePage;
  /// Unique key of the event in a multi-page score: "sourcePage|id".
  String get key => '$sourcePage|$id';
  final String id, part;
  final int staff, voice, renderedPage;
  final BeatFraction onset, duration;
  final double x, top, bottom;
  final bool isRest;
  final String? pitch, chordId;
  BeatFraction get end => onset + duration;
}

class FollowMeasureInput {
  const FollowMeasureInput({
    required this.number,
    required this.numerator,
    required this.denominator,
    required this.capacity,
    required this.actual,
    required this.pickup,
    required this.rhythmStatus,
    required this.renderedPage,
    required this.left,
    required this.right,
    required this.top,
    required this.bottom,
    required this.events,
    required this.sourceIds,
    this.warnings = const [],
    this.staffSpace = 0,
  });
  /// Distance between two staff lines in page units (0: unknown); the
  /// vertical bar reaches this far above and below the system.
  final double staffSpace;
  /// Problems found while collecting the measure (events without timing or
  /// without a rendered position, ...): the measure is followed best effort.
  final List<String> warnings;
  final int number, numerator, denominator, renderedPage;
  final BeatFraction capacity, actual;
  final bool pickup;
  final String rhythmStatus;
  final double left, right, top, bottom;
  final List<FollowEvent> events;
  final List<String> sourceIds;
}

class FollowMeasure {
  const FollowMeasure(
    this.input,
    this.start,
    this.length, {
    this.numerator = 0,
    this.denominator = 0,
    this.approximate = false,
  });
  final FollowMeasureInput input;
  final BeatFraction start, length;
  /// Meter used for timing (the measure's own, or inherited when unknown).
  final int numerator, denominator;
  /// The rhythm of this measure is incomplete or uncertain: the cursor
  /// follows the time signature (best effort).
  final bool approximate;
  BeatFraction get end => start + length;
  int get number => input.number;
  int get renderedPage => input.renderedPage;
  List<FollowEvent> get events => input.events;
  double get beatUnit => 4 / denominator;
}

class FollowCursor {
  const FollowCursor({
    required this.measure,
    required this.page,
    required this.beat,
    required this.x,
    required this.top,
    required this.bottom,
    required this.activeIds,
    required this.onsetIds,
    required this.restIds,
    this.approximate = false,
    this.quarters = 0,
    this.staffSpace = 0,
  });
  /// Staff line distance of the current system (page units; 0: unknown).
  final double staffSpace;
  /// Event keys ("sourcePage|id", see [FollowEvent.key]).
  /// The measure is followed best effort.
  final bool approximate;
  /// Score position in quarter notes from the start.
  final double quarters;
  final int measure, page, beat;
  final double x, top, bottom;
  final List<String> activeIds, onsetIds, restIds;
}

enum CursorMotion { smooth, noteByNote }

/// How the follow-along position is drawn; both read the same cursor.
enum CursorStyle {
  /// One continuous bar across every staff of the current system.
  verticalBar('Vertical Bar'),

  /// A circle around every sounding note or rest, on every staff.
  noteCircle('Note Circle');

  const CursorStyle(this.label);
  final String label;

  static CursorStyle parse(Object? name) =>
      values.where((v) => v.name == name).firstOrNull ?? verticalBar;
}

class ScoreTimeline {
  ScoreTimeline._(this.measures, this.errors, this.warnings);
  final List<FollowMeasure> measures;

  /// Problems that make following impossible (no measures, a measure that
  /// cannot be located or timed at all, an outdated digital score).
  final List<String> errors;

  /// Problems limited to some measures: those measures are followed best
  /// effort from their time signature (labelled approximate).
  final List<String> warnings;

  /// Every problem, errors first (for display).
  List<String> get issues => [...errors, ...warnings];

  /// The score can be followed (possibly best effort).
  bool get valid => measures.isNotEmpty && errors.isEmpty;

  /// Some measures are followed best effort.
  bool get approximate => measures.any((m) => m.approximate);
  List<int> get approximateMeasures => [
    for (final m in measures)
      if (m.approximate) m.number,
  ];
  int get eventCount => measures.fold(0, (n, m) => n + m.events.length);
  BeatFraction get end =>
      measures.isEmpty ? BeatFraction.zero : measures.last.end;

  /// The timeline of [input] in score order. Measure time always comes from
  /// the time signature (or the exact length of a pickup); events are placed
  /// at their recognised onsets and never stretched over the measure.
  ///
  /// [strict]: rhythm warnings block following instead of being followed
  /// best effort.
  static ScoreTimeline build(
    List<FollowMeasureInput> input, {
    bool strict = false,
    List<String> extraErrors = const [],
    List<String> extraWarnings = const [],
  }) {
    final errors = <String>[...extraErrors];
    final warnings = <String>[...extraWarnings];
    var position = BeatFraction.zero;
    final measures = <FollowMeasure>[];
    FollowMeasure? previous;
    for (final source in input) {
      final label = 'Measure ${source.number}';
      final local = <String>[...source.warnings];
      var numerator = source.numerator, denominator = source.denominator;
      if (numerator < 1 || !const [1, 2, 4, 8, 16, 32].contains(denominator)) {
        if (previous == null) {
          errors.add('$label: unknown time signature; Follow Score cannot time the score');
          continue;
        }
        numerator = previous.numerator;
        denominator = previous.denominator;
        local.add(
          '$label: unknown time signature; using $numerator/$denominator from measure ${previous.number}',
        );
      }
      final capacity = BeatFraction(numerator * 4, denominator);
      if (source.capacity.compareTo(capacity) != 0 &&
          source.numerator == numerator &&
          source.denominator == denominator) {
        local.add('$label: measure capacity disagrees with $numerator/$denominator');
      }
      final pickup =
          source.pickup &&
          source.actual > BeatFraction.zero &&
          source.actual < capacity;
      if (source.pickup && !pickup) {
        local.add('$label: pickup length unavailable; timed as a full measure');
      }
      final length = pickup ? source.actual : capacity;
      final status = source.rhythmStatus;
      final rhythmOk =
          status == 'complete' ||
          status == 'empty' ||
          status == 'provisional' ||
          (pickup && status == 'incomplete');
      final inherited =
          numerator != source.numerator || denominator != source.denominator;
      if (!rhythmOk && !(inherited && status == 'unknown_meter')) {
        final what = switch (status) {
          'incomplete' => 'incomplete rhythm (notes shorter than the measure)',
          'overfilled' => 'overfilled rhythm (notes longer than the measure)',
          'unresolved_events' => 'some durations are unresolved',
          'unknown_meter' => 'time signature unknown',
          _ => '$status rhythm',
        };
        local.add('$label: $what; timed from $numerator/$denominator');
      }
      if (source.renderedPage < 1 ||
          !source.left.isFinite ||
          !source.right.isFinite ||
          source.right <= source.left ||
          !source.top.isFinite ||
          !source.bottom.isFinite ||
          source.bottom <= source.top) {
        errors.add('$label: not found in the digital score (no rendered position)');
        continue;
      }
      final events = <FollowEvent>[];
      final chords = <String, FollowEvent>{};
      final voices = <String, List<FollowEvent>>{};
      for (final event in source.events) {
        if (event.voice < 1 ||
            event.onset < BeatFraction.zero ||
            event.duration <= BeatFraction.zero ||
            event.renderedPage < 1 ||
            !event.x.isFinite) {
          local.add('$label: ${event.id} has no usable onset, duration or position; not followed');
          continue;
        }
        if (event.onset >= length) {
          local.add('$label: ${event.id} starts after the end of the measure; not followed');
          continue;
        }
        if (event.end > length) {
          local.add('$label: ${event.id} lasts beyond the end of the measure');
        }
        if (event.chordId case final id? when id.isNotEmpty) {
          final anchor = chords[id];
          if (anchor != null &&
              (anchor.onset.compareTo(event.onset) != 0 ||
                  anchor.duration.compareTo(event.duration) != 0)) {
            local.add('$label: chord $id has conflicting rhythm');
          } else {
            chords[id] = event;
          }
        }
        voices
            .putIfAbsent('${event.part}|${event.staff}|${event.voice}', () => [])
            .add(event);
        events.add(event);
      }
      for (final voice in voices.entries) {
        final ordered = [...voice.value]
          ..sort((a, b) => a.onset.compareTo(b.onset));
        for (var i = 1; i < ordered.length; i++) {
          final prior = ordered[i - 1], current = ordered[i];
          if (current.onset < prior.end &&
              (prior.chordId == null || prior.chordId != current.chordId)) {
            local.add('$label: overlapping notes in one voice');
            break;
          }
        }
      }
      if (events.isEmpty && status == 'complete') {
        local.add('$label: no playable notes or rests were found');
      }
      // A pickup is timed by its recognised length; its detection is a
      // heuristic, so it is labelled best effort too.
      final approximate =
          local.isNotEmpty || status == 'provisional' || pickup;
      if (strict && local.isNotEmpty) {
        errors.addAll(local);
      } else {
        warnings.addAll(local);
      }
      final measure = FollowMeasure(
        FollowMeasureInput(
          number: source.number,
          numerator: numerator,
          denominator: denominator,
          capacity: capacity,
          actual: source.actual,
          pickup: pickup,
          rhythmStatus: status,
          renderedPage: source.renderedPage,
          left: source.left,
          right: source.right,
          top: source.top,
          bottom: source.bottom,
          events: events,
          sourceIds: source.sourceIds,
          warnings: local,
          staffSpace: source.staffSpace,
        ),
        position,
        length,
        numerator: numerator,
        denominator: denominator,
        approximate: approximate,
      );
      measures.add(measure);
      previous = measure;
      position += length;
    }
    if (input.isEmpty && errors.isEmpty) {
      errors.add('No measures with rhythm were found in the digital score');
    }
    return ScoreTimeline._(measures, errors, warnings);
  }

  /// Quarter notes per metronome pulse of a [numerator]/[denominator] measure,
  /// as the native clock counts them (ns_metronome follow_pulse): the written
  /// beat unit, or a dotted quarter for compound meters with [compound].
  static double pulseQuarters(int numerator, int denominator, {bool compound = false}) =>
      4 / denominator * (compound && denominator == 8 && numerator % 3 == 0 ? 3 : 1);

  /// Seconds from the score start to [quarters] at [bpm] pulses per minute,
  /// measure by measure (each measure has its own pulse). The native clock
  /// advances at exactly this rate; this is used for checks and display.
  double secondsAt(double quarters, int bpm, {bool compoundPulse = false}) {
    var seconds = 0.0;
    for (final m in measures) {
      final from = m.start.value;
      if (quarters <= from) break;
      final span = (quarters < m.end.value ? quarters : m.end.value) - from;
      final perSecond = bpm * pulseQuarters(m.numerator, m.denominator, compound: compoundPulse) / 60;
      seconds += span / perSecond;
    }
    return seconds;
  }

  int measureIndexAt(double quarters) {
    if (measures.isEmpty) return -1;
    for (var i = 0; i < measures.length; i++) {
      if (quarters < measures[i].end.value) return i;
    }
    return measures.length;
  }

  FollowCursor? cursorAt(
    double quarters,
    CursorMotion motion, {
    bool compoundPulse = false,
  }) {
    final index = measureIndexAt(quarters);
    if (index < 0 || index >= measures.length) return null;
    final measure = measures[index];
    final source = measure.input;
    final local = (quarters - measure.start.value).clamp(
      0.0,
      measure.length.value,
    );
    final events = source.events;
    final byOnset = <BeatFraction, List<FollowEvent>>{};
    for (final event in events) {
      byOnset.putIfAbsent(event.onset, () => []).add(event);
    }
    final anchors = byOnset.keys.toList()..sort();
    BeatFraction? previous, following;
    for (final anchor in anchors) {
      if (anchor.value <= local + 1e-9) {
        previous = anchor;
      } else {
        following = anchor;
        break;
      }
    }
    double anchorX(BeatFraction at) {
      final simultaneous = byOnset[at]!;
      return simultaneous.fold<double>(0, (sum, e) => sum + e.x) /
          simultaneous.length;
    }
    final before = previous == null ? source.left : anchorX(previous);
    final after = following == null ? source.right : anchorX(following);
    final t0 = previous?.value ?? 0.0;
    final t1 = following?.value ?? measure.length.value;
    final f = motion == CursorMotion.smooth && t1 > t0
        ? ((local - t0) / (t1 - t0)).clamp(0.0, 1.0)
        : 0.0;
    final x = before + (after - before) * f;
    const eps = 1e-7;
    final onset = previous == null ? <FollowEvent>[] : byOnset[previous]!;
    final active = events
        .where((e) => e.onset.value <= local + eps && e.end.value > local + eps)
        .toList();
    return FollowCursor(
      measure: source.number,
      page: source.renderedPage,
      beat:
          (local /
                  (compoundPulse &&
                          measure.denominator == 8 &&
                          measure.numerator % 3 == 0
                      ? 1.5
                      : measure.beatUnit) +
                  1e-9)
              .floor() +
          1,
      x: x,
      top: source.top,
      bottom: source.bottom,
      activeIds: [for (final e in active) e.key],
      onsetIds: [for (final e in onset) e.key],
      restIds: [
        for (final e in active)
          if (e.isRest) e.key,
      ],
      approximate: measure.approximate,
      quarters: quarters,
      staffSpace: source.staffSpace,
    );
  }
}
