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
  BeatFraction operator *(BeatFraction other) => BeatFraction(
    numerator * other.numerator,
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
    this.durationEstimated = false,
    this.midi,
    this.pitchStatus = '',
    this.verified = false,
    this.chord = false,
  });
  /// Step 24: written MIDI pitch from the engine (null when unknown), the
  /// engine's pitch status (resolved / ambiguous / unresolved), whether the
  /// user verified or corrected the event, and whether it belongs to a chord.
  /// Used by Performance Evaluation; Follow Score ignores them.
  final int? midi;
  final String pitchStatus;
  final bool verified;
  final bool chord;
  /// The recognised duration is unavailable: [duration] is ignored and the
  /// timeline estimates it (Flexible validation) from the next onset in the
  /// same voice, or the end of the measure. Labelled; the score is unchanged.
  final bool durationEstimated;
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

/// How Follow Score treats recognition problems.
enum FollowValidation {
  /// Default: draft scores are followed. Recognised timing is used where
  /// available, estimated where possible (labelled), and measures or pages
  /// that cannot be timed are followed measure by measure or skipped, with a
  /// warning. The musical data is never modified.
  flexible('Flexible'),

  /// Valid musical timing is required: every incomplete or inconsistent
  /// measure, and every page missing from the digital score, is an error.
  strict('Strict');

  const FollowValidation(this.label);
  final String label;
}

/// Quarter-note length as text: "4 quarter notes", "3/2 quarter notes".
String quarterNotes(BeatFraction length) =>
    '$length quarter note${length == BeatFraction(1, 1) ? '' : 's'}';

/// One validation problem of Follow Score, with every detail that is known
/// (shown in the expandable details; [message] is the one-line form).
class FollowIssue {
  const FollowIssue(
    this.message, {
    this.reason,
    this.page,
    this.staff,
    this.measure,
    this.expected,
    this.recognised,
  });

  /// One line, e.g. "Measure 4: incomplete rhythm ...; timed from 4/4".
  final String message;

  /// The exact reason without the location prefix (defaults to [message]).
  final String? reason;

  /// Scanned page and staff (1-based), and score measure number.
  final int? page, staff, measure;

  /// Expected and recognised durations of the measure, as text.
  final String? expected, recognised;

  String get exactReason => reason ?? message;

  /// "Page 2 · Staff 1 · Measure 4" (only the known parts).
  String get location => [
    if (page != null) 'Page $page',
    if (staff != null) 'Staff $staff',
    if (measure != null) 'Measure $measure',
  ].join(' · ');

  /// Every known detail, one per line (plain text, e.g. for copying).
  String get detailText => [
    exactReason,
    if (page != null) 'Page: $page',
    if (staff != null) 'Staff: $staff',
    if (measure != null) 'Measure: $measure',
    if (expected != null) 'Expected duration: $expected',
    if (recognised != null) 'Recognised duration: $recognised',
  ].join('\n');

  @override
  String toString() => message;
}

/// Rhythm report of one staff of a measure (from the Step 16/17 durations).
class FollowStaffRhythm {
  const FollowStaffRhythm({
    required this.sourcePage,
    required this.staff,
    required this.status,
    this.capacity,
    this.total,
    this.timeSignature,
  });

  /// 0-based scanned page and staff index.
  final int sourcePage, staff;
  final String status;
  final BeatFraction? capacity, total;
  final String? timeSignature;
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
    this.issues = const [],
    this.staffRhythms = const [],
    this.staffSpace = 0,
  });
  /// Structured problems found while collecting the measure (in addition to
  /// the plain [warnings]).
  final List<FollowIssue> issues;
  /// Rhythm of each staff of the measure (details of rhythm warnings).
  final List<FollowStaffRhythm> staffRhythms;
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

/// Where the timing of a followed measure comes from.
enum FollowTiming {
  /// Recognised durations and the time signature agree.
  recognised,

  /// Rhythm incomplete or uncertain: timed from the time signature.
  bestEffort,

  /// Some timing was estimated (a duration, or the meter / length).
  estimated,

  /// No usable notes: the cursor moves through the measure as a whole.
  measureLevel,
}

class FollowMeasure {
  const FollowMeasure(
    this.input,
    this.start,
    this.length, {
    this.numerator = 0,
    this.denominator = 0,
    this.approximate = false,
    this.timing = FollowTiming.recognised,
  });
  final FollowTiming timing;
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
    this.timing = FollowTiming.recognised,
    this.quarters = 0,
    this.staffSpace = 0,
  });
  /// Timing source of the current measure.
  final FollowTiming timing;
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
  ScoreTimeline._(
    this.measures,
    this.errorIssues,
    this.warningIssues, {
    this.validation = FollowValidation.flexible,
    this.skippedMeasures = const [],
  });
  final List<FollowMeasure> measures;
  final FollowValidation validation;

  /// Measures left out (Flexible: they could not be located or timed).
  final List<int> skippedMeasures;

  /// Problems that make following impossible, with their details.
  final List<FollowIssue> errorIssues;

  /// Problems limited to some measures or pages, which are followed best
  /// effort, estimated, measure by measure or skipped (labelled).
  final List<FollowIssue> warningIssues;

  /// One-line forms of [errorIssues].
  List<String> get errors => [for (final i in errorIssues) i.message];

  /// One-line forms of [warningIssues].
  List<String> get warnings => [for (final i in warningIssues) i.message];

  /// Every problem, errors first (for display).
  List<String> get issues => [...errors, ...warnings];

  /// Every problem with its details, errors first.
  List<FollowIssue> get allIssues => [...errorIssues, ...warningIssues];

  /// Measures whose timing was partly estimated.
  List<int> get estimatedMeasures => [
    for (final m in measures)
      if (m.timing == FollowTiming.estimated) m.number,
  ];

  /// Measures followed as a whole (no usable notes).
  List<int> get measureLevelMeasures => [
    for (final m in measures)
      if (m.timing == FollowTiming.measureLevel) m.number,
  ];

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

  /// The timeline of [input] in score order. Measure time comes from the
  /// time signature (or the exact length of a pickup); events are placed at
  /// their recognised onsets and never stretched over the measure.
  ///
  /// Flexible validation (default): problems of single measures or pages are
  /// warnings. Their measures are followed best effort, with estimated timing
  /// (a missing meter or duration, labelled), measure by measure (no usable
  /// notes), or skipped when they cannot be located or timed at all.
  ///
  /// [strict]: every such problem is an error and blocks following.
  ///
  /// [extraErrors] / [extraWarnings]: problems found by the caller, as
  /// [FollowIssue]s or plain strings.
  static ScoreTimeline build(
    List<FollowMeasureInput> input, {
    bool strict = false,
    List<Object> extraErrors = const [],
    List<Object> extraWarnings = const [],
  }) {
    FollowIssue issueOf(Object o) => o is FollowIssue ? o : FollowIssue('$o');
    final validation = strict ? FollowValidation.strict : FollowValidation.flexible;
    final errors = <FollowIssue>[for (final e in extraErrors) issueOf(e)];
    final warnings = <FollowIssue>[for (final w in extraWarnings) issueOf(w)];
    final skipIssues = <FollowIssue>[];
    final skipped = <int>[];
    void skip(FollowIssue issue, int number) {
      if (strict) {
        errors.add(issue);
      } else {
        warnings.add(issue);
        skipIssues.add(issue);
        skipped.add(number);
      }
    }

    bool validMeter(int n, int d) => n >= 1 && const [1, 2, 4, 8, 16, 32].contains(d);
    var position = BeatFraction.zero;
    final measures = <FollowMeasure>[];
    FollowMeasure? previous;
    for (var index = 0; index < input.length; index++) {
      final source = input[index];
      final label = 'Measure ${source.number}';
      final local = <FollowIssue>[
        for (final w in source.warnings) FollowIssue(w, measure: source.number),
        ...source.issues,
      ];
      var estimated = false;
      var numerator = source.numerator, denominator = source.denominator;
      if (!validMeter(numerator, denominator)) {
        final recognised = source.actual > BeatFraction.zero ? quarterNotes(source.actual) : null;
        if (previous != null) {
          numerator = previous.numerator;
          denominator = previous.denominator;
          local.add(FollowIssue(
            '$label: unknown time signature; using $numerator/$denominator from measure ${previous.number}',
            reason: 'Unknown time signature; the meter of measure ${previous.number} is used',
            measure: source.number,
            expected: '$numerator/$denominator (inherited)',
            recognised: recognised,
          ));
        } else if (strict) {
          errors.add(FollowIssue(
            '$label: unknown time signature; Follow Score cannot time the score',
            reason: 'The time signature at the start of the score is unknown, so the score cannot be timed',
            measure: source.number,
            recognised: recognised,
          ));
          continue;
        } else {
          final later = input
              .skip(index + 1)
              .where((m) => validMeter(m.numerator, m.denominator))
              .firstOrNull;
          final fromLength = source.actual > BeatFraction.zero ? _meterOf(source.actual) : null;
          if (later != null) {
            numerator = later.numerator;
            denominator = later.denominator;
            estimated = true;
            local.add(FollowIssue(
              '$label: unknown time signature; timing estimated from $numerator/$denominator of measure ${later.number}',
              reason: 'Unknown time signature; estimated from the next known meter',
              measure: source.number,
              expected: '$numerator/$denominator (estimated)',
              recognised: recognised,
            ));
          } else if (fromLength != null) {
            (numerator, denominator) = fromLength;
            estimated = true;
            local.add(FollowIssue(
              '$label: unknown time signature; timing estimated from the recognised duration ($numerator/$denominator)',
              reason: 'Unknown time signature; estimated from the recognised notes',
              measure: source.number,
              expected: '$numerator/$denominator (estimated)',
              recognised: recognised,
            ));
          } else {
            skip(
              FollowIssue(
                '$label: unknown time signature; Follow Score cannot time the score here; skipped',
                reason: 'Neither the time signature nor the recognised duration is known, so the measure cannot be timed',
                measure: source.number,
              ),
              source.number,
            );
            continue;
          }
        }
      }
      final capacity = BeatFraction(numerator * 4, denominator);
      final expected = '${quarterNotes(capacity)} ($numerator/$denominator)';
      if (source.capacity.compareTo(capacity) != 0 &&
          source.numerator == numerator &&
          source.denominator == denominator) {
        local.add(FollowIssue(
          '$label: measure capacity disagrees with $numerator/$denominator',
          reason: 'The recognised measure capacity disagrees with the time signature',
          measure: source.number,
          expected: expected,
          recognised: quarterNotes(source.capacity),
        ));
      }
      final pickup =
          source.pickup &&
          source.actual > BeatFraction.zero &&
          source.actual < capacity;
      if (source.pickup && !pickup) {
        local.add(FollowIssue(
          '$label: pickup length unavailable; timed as a full measure',
          measure: source.number,
          expected: expected,
          recognised: quarterNotes(source.actual),
        ));
      }
      final length = pickup ? source.actual : capacity;
      final status = source.rhythmStatus;
      bool statusOk(String s) =>
          s == 'complete' || s == 'empty' || s == 'provisional' || (pickup && s == 'incomplete');
      final rhythmOk = statusOk(status);
      final inherited =
          numerator != source.numerator || denominator != source.denominator;
      if (!rhythmOk && !(inherited && status == 'unknown_meter')) {
        final bad = [
          for (final r in source.staffRhythms)
            if (!statusOk(r.status)) r,
        ];
        if (bad.isEmpty) {
          local.add(FollowIssue(
            '$label: ${_rhythmText(status)}; timed from $numerator/$denominator',
            reason: _rhythmReason(status),
            measure: source.number,
            expected: expected,
            recognised: quarterNotes(source.actual),
          ));
        } else {
          for (final r in bad) {
            final where = ' (page ${r.sourcePage + 1}, staff ${r.staff + 1})';
            local.add(FollowIssue(
              '$label$where: ${_rhythmText(r.status)}; timed from $numerator/$denominator',
              reason: _rhythmReason(r.status),
              page: r.sourcePage + 1,
              staff: r.staff + 1,
              measure: source.number,
              expected: r.capacity == null
                  ? expected
                  : '${quarterNotes(r.capacity!)}${r.timeSignature == null ? '' : ' (${r.timeSignature})'}',
              recognised: r.total == null ? 'unknown' : quarterNotes(r.total!),
            ));
          }
        }
      }
      if (source.renderedPage < 1 ||
          !source.left.isFinite ||
          !source.right.isFinite ||
          source.right <= source.left ||
          !source.top.isFinite ||
          !source.bottom.isFinite ||
          source.bottom <= source.top) {
        skip(
          FollowIssue(
            '$label: not found in the digital score (no rendered position)${strict ? '' : '; skipped'}',
            reason: 'The measure has no position in the digital score',
            measure: source.number,
          ),
          source.number,
        );
        continue;
      }
      final events = <FollowEvent>[];
      final pending = <FollowEvent>[]; // durations to estimate
      final chords = <String, FollowEvent>{};
      final voices = <String, List<FollowEvent>>{};
      String voiceKey(FollowEvent e) => '${e.part}|${e.staff}|${e.voice}';
      for (final event in source.events) {
        if (event.voice < 1 ||
            event.onset < BeatFraction.zero ||
            (!event.durationEstimated && event.duration <= BeatFraction.zero) ||
            event.renderedPage < 1 ||
            !event.x.isFinite) {
          local.add(FollowIssue(
            '$label: ${event.id} has no usable onset, duration or position; not followed',
            measure: source.number,
            staff: event.staff + 1,
            page: event.sourcePage + 1,
          ));
          continue;
        }
        if (event.onset >= length) {
          local.add(FollowIssue(
            '$label: ${event.id} starts after the end of the measure; not followed',
            measure: source.number,
            staff: event.staff + 1,
            page: event.sourcePage + 1,
            expected: expected,
          ));
          continue;
        }
        if (event.durationEstimated) {
          if (strict) {
            local.add(FollowIssue(
              '$label: ${event.id} has an unresolved duration; not followed',
              reason: 'The duration of ${event.id} is unresolved',
              measure: source.number,
              staff: event.staff + 1,
              page: event.sourcePage + 1,
            ));
          } else {
            pending.add(event);
          }
          continue;
        }
        if (event.end > length) {
          local.add(FollowIssue(
            '$label: ${event.id} lasts beyond the end of the measure',
            measure: source.number,
            staff: event.staff + 1,
            page: event.sourcePage + 1,
            expected: expected,
            recognised: 'ends at ${quarterNotes(event.end)}',
          ));
        }
        if (event.chordId case final id? when id.isNotEmpty) {
          final anchor = chords[id];
          if (anchor != null &&
              (anchor.onset.compareTo(event.onset) != 0 ||
                  anchor.duration.compareTo(event.duration) != 0)) {
            local.add(FollowIssue(
              '$label: chord $id has conflicting rhythm',
              measure: source.number,
              staff: event.staff + 1,
              page: event.sourcePage + 1,
            ));
          } else {
            chords[id] = event;
          }
        }
        voices.putIfAbsent(voiceKey(event), () => []).add(event);
        events.add(event);
      }
      // Flexible: an unresolved duration with a known onset lasts until the
      // next onset of its voice (or the end of the measure). Estimated, and
      // labelled; the recognised data is not changed.
      for (final event in pending) {
        var end = length;
        for (final other in [...?voices[voiceKey(event)], ...pending]) {
          if (voiceKey(other) == voiceKey(event) && other.onset > event.onset && other.onset < end) {
            end = other.onset;
          }
        }
        final duration = end - event.onset;
        if (duration <= BeatFraction.zero) continue;
        estimated = true;
        local.add(FollowIssue(
          '$label: ${event.id} has an unresolved duration; estimated as ${quarterNotes(duration)}',
          reason: 'Unresolved duration; estimated from the next onset in its voice',
          measure: source.number,
          staff: event.staff + 1,
          page: event.sourcePage + 1,
          recognised: 'unresolved',
        ));
        final timed = FollowEvent(
          id: event.id,
          part: event.part,
          staff: event.staff,
          voice: event.voice,
          onset: event.onset,
          duration: duration,
          renderedPage: event.renderedPage,
          x: event.x,
          top: event.top,
          bottom: event.bottom,
          isRest: event.isRest,
          pitch: event.pitch,
          chordId: event.chordId,
          sourcePage: event.sourcePage,
          durationEstimated: true,
          midi: event.midi,
          pitchStatus: event.pitchStatus,
          verified: event.verified,
          chord: event.chord,
        );
        voices.putIfAbsent(voiceKey(timed), () => []).add(timed);
        events.add(timed);
      }
      for (final voice in voices.entries) {
        final ordered = [...voice.value]
          ..sort((a, b) => a.onset.compareTo(b.onset));
        for (var i = 1; i < ordered.length; i++) {
          final prior = ordered[i - 1], current = ordered[i];
          if (current.onset < prior.end &&
              (prior.chordId == null || prior.chordId != current.chordId)) {
            local.add(FollowIssue(
              '$label: overlapping notes in one voice',
              measure: source.number,
              staff: current.staff + 1,
              page: current.sourcePage + 1,
            ));
            break;
          }
        }
      }
      if (events.isEmpty && status == 'complete') {
        local.add(FollowIssue(
          '$label: no playable notes or rests were found',
          measure: source.number,
          expected: expected,
        ));
      }
      // A pickup is timed by its recognised length; its detection is a
      // heuristic, so it is labelled best effort too.
      final timing = events.isEmpty && status != 'empty'
          ? FollowTiming.measureLevel
          : estimated
          ? FollowTiming.estimated
          : (local.isNotEmpty || status == 'provisional' || pickup)
          ? FollowTiming.bestEffort
          : FollowTiming.recognised;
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
          warnings: [for (final i in local) i.message],
          issues: local,
          staffRhythms: source.staffRhythms,
          staffSpace: source.staffSpace,
        ),
        position,
        length,
        numerator: numerator,
        denominator: denominator,
        approximate: timing != FollowTiming.recognised,
        timing: timing,
      );
      measures.add(measure);
      previous = measure;
      position += length;
    }
    if (measures.isEmpty && errors.isEmpty) {
      if (skipIssues.isEmpty) {
        errors.add(const FollowIssue('No measures with rhythm were found in the digital score'));
      } else {
        // Nothing could be followed: the reasons for skipping are the errors.
        warnings.removeWhere(skipIssues.contains);
        errors.addAll(skipIssues);
      }
    }
    return ScoreTimeline._(
      measures,
      errors,
      warnings,
      validation: validation,
      skippedMeasures: measures.isEmpty ? const [] : skipped,
    );
  }

  /// A meter of exactly [length] quarter notes (n/4, n/8, n/16 or n/32).
  static (int, int)? _meterOf(BeatFraction length) {
    for (final d in const [4, 8, 16, 32]) {
      final n = length * BeatFraction(d, 4);
      if (n.denominator == 1 && n.numerator >= 1) return (n.numerator, d);
    }
    return null;
  }

  static String _rhythmText(String status) => switch (status) {
    'incomplete' => 'incomplete rhythm (notes shorter than the measure)',
    'overfilled' => 'overfilled rhythm (notes longer than the measure)',
    'unresolved_events' => 'some durations are unresolved',
    'unknown_meter' => 'time signature unknown',
    _ => '$status rhythm',
  };

  static String _rhythmReason(String status) => switch (status) {
    'incomplete' => 'The recognised notes and rests are shorter than the time signature requires',
    'overfilled' => 'The recognised notes and rests are longer than the time signature allows',
    'unresolved_events' => 'Some durations in the measure are unresolved',
    'unknown_meter' => 'The time signature of the measure is unknown',
    _ => 'The rhythm of the measure is $status',
  };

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
      timing: measure.timing,
      quarters: quarters,
      staffSpace: source.staffSpace,
    );
  }
}
