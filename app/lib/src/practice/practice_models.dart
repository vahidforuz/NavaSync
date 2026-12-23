// Step 24: pure data of Performance Evaluation (no FFI, no Flutter): the
// verdicts (codes mirror navasync::practice in core/include/navasync/practice/
// practice_types.hpp and ns_practice_verdict_keys_json), settings and
// presets, per-note results, the summary, deterministic recommendations and
// the JSON / CSV export.

import 'dart:convert';

/// Guided: the metronome / Follow Score clock defines when each note is
/// expected. Free: note-by-note alignment without absolute rhythm
/// (experimental).
enum PracticeMode {
  guided('Guided'),
  free('Free (experimental)');

  const PracticeMode(this.label);
  final String label;
}

enum PitchVerdict {
  pending('pending'),
  correct('correct'),
  wrongNote('wrong'),
  octaveError('octave'),
  missed('missed'),
  uncertain('uncertain'),

  /// Excluded: the score information is unreliable.
  notEvaluated('not_evaluated'),

  /// Played, but the pitch is not graded (Pitch criterion off).
  played('played');

  const PitchVerdict(this.key);
  final String key;
  static PitchVerdict of(int code) => code >= 0 && code < values.length ? values[code] : pending;
}

enum TimingVerdict {
  pending('pending'),
  onTime('on_time'),
  early('early'),
  late('late'),
  veryEarly('very_early'),
  veryLate('very_late'),
  uncertain('uncertain'),
  notEvaluated('not_evaluated');

  const TimingVerdict(this.key);
  final String key;
  static TimingVerdict of(int code) => code >= 0 && code < values.length ? values[code] : pending;
  bool get measured => this == onTime || this == early || this == late || this == veryEarly || this == veryLate;
  bool get isEarly => this == early || this == veryEarly;
  bool get isLate => this == late || this == veryLate;
}

enum IntonationVerdict {
  pending('pending'),
  excellent('excellent'),
  good('good'),
  fair('needs_improvement'),
  poor('poor'),
  uncertain('uncertain'),
  notEvaluated('not_evaluated');

  const IntonationVerdict(this.key);
  final String key;
  static IntonationVerdict of(int code) => code >= 0 && code < values.length ? values[code] : pending;
}

enum DurationVerdict {
  pending('pending'),
  correct('correct'),
  tooShort('too_short'),
  tooLong('too_long'),
  uncertain('uncertain'),
  notEvaluated('not_evaluated');

  const DurationVerdict(this.key);
  final String key;
  static DurationVerdict of(int code) => code >= 0 && code < values.length ? values[code] : pending;
}

/// Tolerance presets: they change tolerances only, never the weights or the
/// detection.
enum PracticePreset {
  beginner('Beginner'),
  intermediate('Intermediate'),
  advanced('Advanced'),
  custom('Custom');

  const PracticePreset(this.label);
  final String label;
}

/// Sounding pitch of transposing instruments: sounding = written + semitones.
enum Transposition {
  concert('Concert pitch (C)', 0),
  bFlat('B♭ instrument (sounds a major 2nd lower)', -2),
  bFlatTenor('B♭ tenor sax / bass clarinet (sounds a major 9th lower)', -14),
  eFlatAlto('E♭ alto (sounds a major 6th lower)', -9),
  eFlatBaritone('E♭ baritone (sounds an octave + major 6th lower)', -21),
  f('F horn / English horn (sounds a 5th lower)', -7),
  a('A clarinet (sounds a minor 3rd lower)', -3),
  octaveDown('Octave lower (guitar, bass, tenor voice)', -12),
  octaveUp('Octave higher (piccolo, glockenspiel)', 12);

  const Transposition(this.label, this.semitones);
  final String label;
  final int semitones;
}

/// Which part of the score is evaluated.
enum PracticeScopeKind {
  entireScore('Entire score'),
  currentPage('Current page'),
  measures('Selected measures');

  const PracticeScopeKind(this.label);
  final String label;
}

/// One selectable evaluation criterion (step 24.5).
enum EvaluationCriterion {
  pitch('Pitch', 'Is it the right note?'),
  timing('Timing', 'Does the note start at the right time?'),
  duration('Duration', 'Is the note held for its full value?');

  const EvaluationCriterion(this.label, this.question);
  final String label, question;
}

/// What a session grades: three independent flags, at least one of them set.
/// The same configuration drives the native engine, the score colours, the
/// panel, the report and the export.
class EvaluationCriteria {
  const EvaluationCriteria({
    this.evaluatePitch = true,
    this.evaluateTiming = true,
    this.evaluateDuration = false,
  });

  /// Pitch and timing.
  static const defaults = EvaluationCriteria();

  final bool evaluatePitch, evaluateTiming, evaluateDuration;

  bool get any => evaluatePitch || evaluateTiming || evaluateDuration;

  bool has(EvaluationCriterion c) => switch (c) {
    EvaluationCriterion.pitch => evaluatePitch,
    EvaluationCriterion.timing => evaluateTiming,
    EvaluationCriterion.duration => evaluateDuration,
  };

  EvaluationCriteria withCriterion(EvaluationCriterion c, bool on) => EvaluationCriteria(
    evaluatePitch: c == EvaluationCriterion.pitch ? on : evaluatePitch,
    evaluateTiming: c == EvaluationCriterion.timing ? on : evaluateTiming,
    evaluateDuration: c == EvaluationCriterion.duration ? on : evaluateDuration,
  );

  /// "Pitch + Timing".
  String get label => any ? EvaluationCriterion.values.where(has).map((c) => c.label).join(' + ') : 'Nothing';

  Map<String, dynamic> toJson() => {
    'evaluatePitch': evaluatePitch,
    'evaluateTiming': evaluateTiming,
    'evaluateDuration': evaluateDuration,
  };

  /// Saved criteria; anything missing, or nothing selected, gives the defaults.
  static EvaluationCriteria fromJson(Object? j) {
    if (j is! Map) return defaults;
    bool flag(String k, bool fallback) => j[k] is bool ? j[k] as bool : fallback;
    final c = EvaluationCriteria(
      evaluatePitch: flag('evaluatePitch', defaults.evaluatePitch),
      evaluateTiming: flag('evaluateTiming', defaults.evaluateTiming),
      evaluateDuration: flag('evaluateDuration', defaults.evaluateDuration),
    );
    return c.any ? c : defaults;
  }

  @override
  bool operator ==(Object other) =>
      other is EvaluationCriteria &&
      other.evaluatePitch == evaluatePitch &&
      other.evaluateTiming == evaluateTiming &&
      other.evaluateDuration == evaluateDuration;
  @override
  int get hashCode => Object.hash(evaluatePitch, evaluateTiming, evaluateDuration);
}

class PracticeSettings {
  const PracticeSettings({
    this.criteria = EvaluationCriteria.defaults,
    this.mode = PracticeMode.guided,
    this.preset = PracticePreset.intermediate,
    this.timingToleranceBeats = 0.15,
    this.timingMinMs = 40,
    this.timingMaxMs = 140,
    this.intonationExcellentCents = 10,
    this.intonationGoodCents = 20,
    this.intonationFairCents = 35,
    this.durationTolerance = 0.20,
    this.scoreAware = true,
    this.strict = false,
    this.referenceA4 = 440,
    this.transposition = Transposition.concert,
    this.latencyMs = 0,
    this.algorithm = 0,
    this.scope = PracticeScopeKind.entireScore,
    this.fromMeasure = 1,
    this.toMeasure = 0,
    this.staff = -1,
    this.voice = -1,
    this.advanced = false,
  });

  /// The user's selection (see [effectiveCriteria]).
  final EvaluationCriteria criteria;
  final PracticeMode mode;
  final PracticePreset preset;
  final double timingToleranceBeats, timingMinMs, timingMaxMs;
  final double intonationExcellentCents, intonationGoodCents, intonationFairCents;
  final double durationTolerance;
  final bool scoreAware;

  /// Strict: only reliable passages (measures with recognised timing and
  /// reliable pitches) are evaluated. Flexible (default): unreliable events
  /// are excluded individually.
  final bool strict;
  final double referenceA4;
  final Transposition transposition;

  /// Calibrated input + output latency (ms), added to the detector's own
  /// onset bias when comparing times.
  final double latencyMs;

  /// 0 YIN, 1 MPM (as ns_pitch_config.algorithm).
  final int algorithm;
  final PracticeScopeKind scope;

  /// Measure numbers as shown in the score (1-based); toMeasure 0: to the end.
  final int fromMeasure, toMeasure;

  /// Staff (0-based) and voice (1-based) to evaluate; -1: automatic (the
  /// staff and voice with the most notes in the range).
  final int staff, voice;

  /// Advanced panel (details and diagnostics) instead of Simple.
  final bool advanced;

  static const _tolerances = {
    PracticePreset.beginner: (beats: 0.25, min: 70.0, max: 220.0, excellent: 15.0, good: 30.0, fair: 50.0, duration: 0.35),
    PracticePreset.intermediate: (beats: 0.15, min: 40.0, max: 140.0, excellent: 10.0, good: 20.0, fair: 35.0, duration: 0.20),
    PracticePreset.advanced: (beats: 0.10, min: 25.0, max: 90.0, excellent: 5.0, good: 12.0, fair: 25.0, duration: 0.12),
  };

  /// Applies a preset's tolerances (and nothing else).
  PracticeSettings withPreset(PracticePreset p) {
    final t = _tolerances[p];
    if (t == null) return copyWith(preset: p);
    return copyWith(
      preset: p,
      timingToleranceBeats: t.beats,
      timingMinMs: t.min,
      timingMaxMs: t.max,
      intonationExcellentCents: t.excellent,
      intonationGoodCents: t.good,
      intonationFairCents: t.fair,
      durationTolerance: t.duration,
    );
  }

  /// Whether the tolerances still match the named preset.
  bool get matchesPreset {
    final t = _tolerances[preset];
    if (t == null) return preset == PracticePreset.custom;
    return timingToleranceBeats == t.beats &&
        timingMinMs == t.min &&
        timingMaxMs == t.max &&
        intonationExcellentCents == t.excellent &&
        intonationGoodCents == t.good &&
        intonationFairCents == t.fair &&
        durationTolerance == t.duration;
  }

  /// Whether [c] can be graded in the current mode: Free mode has no clock
  /// to compare onsets and durations with.
  bool supports(EvaluationCriterion c) => mode == PracticeMode.guided || c == EvaluationCriterion.pitch;

  /// The criteria a session grades: the selection, as far as the mode
  /// supports it.
  EvaluationCriteria get effectiveCriteria => EvaluationCriteria(
    evaluatePitch: criteria.evaluatePitch,
    evaluateTiming: criteria.evaluateTiming && supports(EvaluationCriterion.timing),
    evaluateDuration: criteria.evaluateDuration && supports(EvaluationCriterion.duration),
  );

  /// Why no session can start with the selected criteria, or null.
  String? criteriaProblem() {
    if (!criteria.any) return 'Select at least one criterion to evaluate: Pitch, Timing or Duration.';
    if (!effectiveCriteria.any) return 'Free mode evaluates pitch only. Turn on Pitch, or use Guided mode.';
    return null;
  }

  /// Validation message, or null when valid (criteria: [criteriaProblem]).
  String? validate() {
    if (timingToleranceBeats <= 0 || timingToleranceBeats > 1) return 'Timing tolerance must be between 0 and 1 beat.';
    if (timingMinMs < 0 || timingMaxMs < timingMinMs || timingMaxMs > 1000) {
      return 'Timing limits must satisfy 0 ≤ minimum ≤ maximum ≤ 1000 ms.';
    }
    if (!(intonationExcellentCents > 0 &&
        intonationExcellentCents <= intonationGoodCents &&
        intonationGoodCents <= intonationFairCents &&
        intonationFairCents <= 100)) {
      return 'Intonation classes must be increasing and at most 100 cents.';
    }
    if (durationTolerance <= 0 || durationTolerance > 1) return 'Duration tolerance must be between 0 and 100 %.';
    if (referenceA4 < 400 || referenceA4 > 480) return 'A4 must be between 400 and 480 Hz.';
    if (latencyMs.abs() > 500) return 'Latency compensation must be within ±500 ms.';
    if (scope == PracticeScopeKind.measures && (fromMeasure < 1 || (toMeasure != 0 && toMeasure < fromMeasure))) {
      return 'Invalid measure range.';
    }
    return null;
  }

  PracticeSettings copyWith({
    EvaluationCriteria? criteria,
    PracticeMode? mode,
    PracticePreset? preset,
    double? timingToleranceBeats,
    double? timingMinMs,
    double? timingMaxMs,
    double? intonationExcellentCents,
    double? intonationGoodCents,
    double? intonationFairCents,
    double? durationTolerance,
    bool? scoreAware,
    bool? strict,
    double? referenceA4,
    Transposition? transposition,
    double? latencyMs,
    int? algorithm,
    PracticeScopeKind? scope,
    int? fromMeasure,
    int? toMeasure,
    int? staff,
    int? voice,
    bool? advanced,
  }) => PracticeSettings(
    criteria: criteria ?? this.criteria,
    mode: mode ?? this.mode,
    preset: preset ?? this.preset,
    timingToleranceBeats: timingToleranceBeats ?? this.timingToleranceBeats,
    timingMinMs: timingMinMs ?? this.timingMinMs,
    timingMaxMs: timingMaxMs ?? this.timingMaxMs,
    intonationExcellentCents: intonationExcellentCents ?? this.intonationExcellentCents,
    intonationGoodCents: intonationGoodCents ?? this.intonationGoodCents,
    intonationFairCents: intonationFairCents ?? this.intonationFairCents,
    durationTolerance: durationTolerance ?? this.durationTolerance,
    scoreAware: scoreAware ?? this.scoreAware,
    strict: strict ?? this.strict,
    referenceA4: referenceA4 ?? this.referenceA4,
    transposition: transposition ?? this.transposition,
    latencyMs: latencyMs ?? this.latencyMs,
    algorithm: algorithm ?? this.algorithm,
    scope: scope ?? this.scope,
    fromMeasure: fromMeasure ?? this.fromMeasure,
    toMeasure: toMeasure ?? this.toMeasure,
    staff: staff ?? this.staff,
    voice: voice ?? this.voice,
    advanced: advanced ?? this.advanced,
  );

  Map<String, dynamic> toJson() => {
    'mode': mode.name,
    'preset': preset.name,
    'timingToleranceBeats': timingToleranceBeats,
    'timingMinMs': timingMinMs,
    'timingMaxMs': timingMaxMs,
    'intonationExcellentCents': intonationExcellentCents,
    'intonationGoodCents': intonationGoodCents,
    'intonationFairCents': intonationFairCents,
    'durationTolerance': durationTolerance,
    'criteria': criteria.toJson(),
    'scoreAware': scoreAware,
    'strict': strict,
    'referenceA4': referenceA4,
    'transposition': transposition.name,
    'latencyMs': latencyMs,
    'algorithm': algorithm,
    'advanced': advanced,
  };

  /// Restores saved settings; anything missing or invalid keeps its default.
  /// The scope (measures, staff, voice) is per score and is not restored.
  /// Settings saved before step 24.5 have no 'criteria' (their top-level
  /// 'evaluateDuration' was always written, not chosen): they get the
  /// default criteria.
  static PracticeSettings fromJson(Map<String, dynamic> j) {
    const d = PracticeSettings();
    T pick<T extends Enum>(List<T> values, Object? name, T fallback) =>
        values.where((v) => v.name == name).firstOrNull ?? fallback;
    double num_(String k, double fallback) => (j[k] as num?)?.toDouble() ?? fallback;
    final s = PracticeSettings(
      mode: pick(PracticeMode.values, j['mode'], d.mode),
      preset: pick(PracticePreset.values, j['preset'], d.preset),
      timingToleranceBeats: num_('timingToleranceBeats', d.timingToleranceBeats),
      timingMinMs: num_('timingMinMs', d.timingMinMs),
      timingMaxMs: num_('timingMaxMs', d.timingMaxMs),
      intonationExcellentCents: num_('intonationExcellentCents', d.intonationExcellentCents),
      intonationGoodCents: num_('intonationGoodCents', d.intonationGoodCents),
      intonationFairCents: num_('intonationFairCents', d.intonationFairCents),
      durationTolerance: num_('durationTolerance', d.durationTolerance),
      criteria: EvaluationCriteria.fromJson(j['criteria']),
      scoreAware: j['scoreAware'] as bool? ?? d.scoreAware,
      strict: j['strict'] as bool? ?? d.strict,
      referenceA4: num_('referenceA4', d.referenceA4),
      transposition: pick(Transposition.values, j['transposition'], d.transposition),
      latencyMs: num_('latencyMs', d.latencyMs),
      algorithm: (j['algorithm'] as num?)?.toInt() == 1 ? 1 : 0,
      advanced: j['advanced'] as bool? ?? d.advanced,
    );
    return s.validate() == null ? s : d;
  }
}

/// The evaluation of one expected note (provisional until [isFinal]).
class NoteFeedback {
  const NoteFeedback({
    required this.index,
    required this.isFinal,
    required this.pitch,
    required this.timing,
    required this.intonation,
    required this.duration,
    this.rawMidi = -1,
    this.detectedMidi = -1,
    this.contextCorrected = false,
    this.intonationFrames = 0,
    this.detectedId = -1,
    this.expectedHz = 0,
    this.detectedHz = 0,
    this.cents = 0,
    this.centsSpread = 0,
    this.confidence = 0,
    this.timingErrorMs = 0,
    this.expectedDurationMs = 0,
    this.detectedDurationMs = 0,
    this.durationError = 0,
    this.alignmentConfidence = 0,
    this.revision = 0,
    this.reason = '',
  });

  final int index;
  final bool isFinal;
  final PitchVerdict pitch;
  final TimingVerdict timing;
  final IntonationVerdict intonation;
  final DurationVerdict duration;
  final int rawMidi, detectedMidi, intonationFrames, detectedId;
  final bool contextCorrected;
  final double expectedHz, detectedHz, cents, centsSpread, confidence;
  final double timingErrorMs, expectedDurationMs, detectedDurationMs, durationError, alignmentConfidence;
  final int revision;
  final String reason;

  /// Every problem of the note (a note can have several).
  List<FeedbackKind> get problems {
    final out = <FeedbackKind>[];
    switch (pitch) {
      case PitchVerdict.wrongNote:
      case PitchVerdict.octaveError:
        out.add(FeedbackKind.incorrect);
      case PitchVerdict.missed:
        out.add(FeedbackKind.missed);
      case PitchVerdict.uncertain:
        out.add(FeedbackKind.uncertain);
      default:
        break;
    }
    if (timing.isEarly || timing.isLate || duration == DurationVerdict.tooShort || duration == DurationVerdict.tooLong) {
      out.add(FeedbackKind.timing);
    }
    if (intonation == IntonationVerdict.fair || intonation == IntonationVerdict.poor) out.add(FeedbackKind.intonation);
    return out;
  }

  /// The colour category shown on the score: the most important problem of
  /// a graded criterion. Intonation is not a criterion, so it never replaces
  /// "correct"; the overlay adds it as a dot (see [problems]).
  FeedbackKind get kind {
    if (pitch == PitchVerdict.notEvaluated) return FeedbackKind.notEvaluated;
    if (pitch == PitchVerdict.pending) return FeedbackKind.pending;
    return problems.where((p) => p != FeedbackKind.intonation).firstOrNull ?? FeedbackKind.correct;
  }

  Map<String, dynamic> toJson() => {
    'index': index,
    'final': isFinal,
    'pitch': pitch.key,
    'timing': timing.key,
    'intonation': intonation.key,
    'duration': duration.key,
    'raw_midi': rawMidi,
    'detected_midi': detectedMidi,
    'context_corrected': contextCorrected,
    'expected_hz': expectedHz,
    'detected_hz': detectedHz,
    'cents': cents,
    'cents_spread': centsSpread,
    'confidence': confidence,
    'timing_error_ms': timingErrorMs,
    'expected_duration_ms': expectedDurationMs,
    if (duration != DurationVerdict.notEvaluated) 'detected_duration_ms': detectedDurationMs,
    'alignment_confidence': alignmentConfidence,
    if (reason.isNotEmpty) 'reason': reason,
  };
}

/// Score feedback categories (colour, icon, label). Colours follow the
/// specification; every category also has an icon and a label.
enum FeedbackKind {
  current('Current note'),
  correct('Correct'),
  incorrect('Incorrect pitch'),
  timing('Timing or duration'),
  intonation('Intonation'),
  missed('Missed'),
  uncertain('Uncertain detection'),
  notEvaluated('Not evaluated'),
  pending('Being evaluated');

  const FeedbackKind(this.label);
  final String label;

  /// Meaning of the category when only [c] is graded.
  String labelFor(EvaluationCriteria c) => switch (this) {
    correct => 'Correct ${[
      if (c.evaluatePitch) 'pitch',
      if (c.evaluateTiming) 'timing',
      if (c.evaluateDuration) 'duration',
    ].join(' + ')}',
    timing => c.evaluateTiming && c.evaluateDuration
        ? label
        : c.evaluateDuration
        ? 'Too short or too long'
        : 'Early or late',
    intonation => 'Intonation (dot, not scored)',
    _ => label,
  };

  /// The categories that can appear when only [c] is graded, in legend order.
  static List<FeedbackKind> legend(EvaluationCriteria c) => [
    for (final k in values)
      if (switch (k) {
        incorrect || intonation => c.evaluatePitch,
        timing => c.evaluateTiming || c.evaluateDuration,
        _ => true,
      })
        k,
  ];
}

class ExtraNoteRecord {
  const ExtraNoteRecord({
    required this.detectedId,
    required this.midi,
    required this.measure,
    required this.duringRest,
    required this.isFinal,
    required this.onsetQuarters,
    required this.durationMs,
    required this.confidence,
  });
  final int detectedId, midi, measure;
  final bool duringRest, isFinal;
  final double onsetQuarters, durationMs, confidence;
}

class MetricSummary {
  const MetricSummary({
    this.enabled = true,
    this.available = false,
    this.percent = 0,
    this.measured = 0,
    this.good = 0,
    this.weight = 0,
    this.effectiveWeight = 0,
  });

  /// False: the criterion was not selected ("Not evaluated").
  final bool enabled;
  final bool available;
  final double percent;
  final int measured, good;
  final double weight, effectiveWeight;

  factory MetricSummary.fromJson(Map<String, dynamic>? j) => j == null
      ? const MetricSummary()
      : MetricSummary(
          enabled: j['enabled'] as bool? ?? true,
          available: j['available'] as bool? ?? false,
          percent: (j['percent'] as num?)?.toDouble() ?? 0,
          measured: (j['measured'] as num?)?.toInt() ?? 0,
          good: (j['good'] as num?)?.toInt() ?? 0,
          weight: (j['weight'] as num?)?.toDouble() ?? 0,
          effectiveWeight: (j['effective_weight'] as num?)?.toDouble() ?? 0,
        );
}

class MeasureReport {
  const MeasureReport(this.j);
  final Map<String, dynamic> j;
  int _i(String k) => (j[k] as num?)?.toInt() ?? 0;
  int get number => _i('number');
  int get expected => _i('expected');
  int get evaluated => _i('evaluated');
  int get correct => _i('correct');

  /// Played notes whose pitch was not graded.
  int get played => _i('played');
  int get wrong => _i('wrong');
  int get octave => _i('octave');
  int get missed => _i('missed');
  int get uncertain => _i('uncertain');
  int get excluded => _i('excluded');
  int get early => _i('early');
  int get late => _i('late');
  int get intonationProblems => _i('intonation_problems');
  int get shortNotes => _i('short_notes');
  int get longNotes => _i('long_notes');
  int get extras => _i('extras');

  /// Problems weighted for ranking difficult measures (pitch errors first).
  double get difficulty =>
      2.0 * (wrong + octave + missed) + 1.0 * (early + late) + 0.75 * intonationProblems +
      0.5 * (shortNotes + longNotes + extras);
  bool get hasProblems => difficulty > 0;
  List<String> get problemLabels => [
    if (wrong > 0) '$wrong wrong',
    if (octave > 0) '$octave octave',
    if (missed > 0) '$missed missed',
    if (early > 0) '$early early',
    if (late > 0) '$late late',
    if (intonationProblems > 0) '$intonationProblems out of tune',
    if (shortNotes > 0) '$shortNotes short',
    if (longNotes > 0) '$longNotes long',
    if (extras > 0) '$extras extra',
    if (uncertain > 0) '$uncertain uncertain',
  ];
}

class PerformanceSummary {
  const PerformanceSummary(this.j);
  static const empty = PerformanceSummary({});
  final Map<String, dynamic> j;

  factory PerformanceSummary.parse(String text) {
    try {
      final v = jsonDecode(text);
      return v is Map<String, dynamic> ? PerformanceSummary(v) : empty;
    } catch (_) {
      return empty;
    }
  }

  int _i(String k) => (j[k] as num?)?.toInt() ?? 0;
  double _d(String k) => (j[k] as num?)?.toDouble() ?? 0;
  bool get available => j['available'] as bool? ?? false;
  int get expectedNotes => _i('expected_notes');
  int get evaluatedNotes => _i('evaluated_notes');
  int get pending => _i('pending');
  int get correct => _i('correct');

  /// Played notes whose pitch was not graded (Pitch criterion off).
  int get played => _i('played');
  int get wrong => _i('wrong');
  int get octaveErrors => _i('octave_errors');
  int get missed => _i('missed');
  int get uncertain => _i('uncertain');
  int get excluded => _i('excluded');
  int get extraNotes => _i('extra_notes');
  int get ignoredClicks => _i('ignored_clicks');
  int get onTime => _i('on_time');
  int get early => _i('early') + _i('very_early');
  int get late => _i('late') + _i('very_late');
  int get contextCorrections => _i('context_corrections');
  double get coverage => _d('coverage');
  bool get insufficientData => j['insufficient_data'] as bool? ?? true;
  double get overall => _d('overall');
  double get extraPenalty => _d('extra_penalty');
  double get meanTimingErrorMs => _d('mean_timing_error_ms');
  double get meanCents => _d('mean_cents');
  String get weightNote => j['weight_note'] as String? ?? '';
  Map<String, dynamic> get _metrics => (j['metrics'] as Map<String, dynamic>?) ?? const {};
  MetricSummary get pitch => MetricSummary.fromJson(_metrics['pitch'] as Map<String, dynamic>?);
  MetricSummary get rhythm => MetricSummary.fromJson(_metrics['rhythm'] as Map<String, dynamic>?);
  MetricSummary get intonation => MetricSummary.fromJson(_metrics['intonation'] as Map<String, dynamic>?);
  MetricSummary get duration => MetricSummary.fromJson(_metrics['duration'] as Map<String, dynamic>?);
  List<MeasureReport> get measures => [
    for (final m in (j['measures'] as List?) ?? const []) MeasureReport(m as Map<String, dynamic>),
  ];

  /// Measures with problems, most difficult first.
  List<MeasureReport> get difficultMeasures =>
      measures.where((m) => m.hasProblems).toList()..sort((a, b) {
        final c = b.difficulty.compareTo(a.difficulty);
        return c != 0 ? c : a.number.compareTo(b.number);
      });
}

/// Deterministic practice recommendations from the summary (rules, no AI).
List<String> recommendations(PerformanceSummary s, {required double bpm}) {
  if (!s.available || s.expectedNotes == 0) return const [];
  final out = <String>[];
  if (s.insufficientData) {
    out.add(
      s.coverage < 0.5
          ? 'Too little of the passage could be evaluated (${(s.coverage * 100).round()} %). '
                'Check the microphone level and play closer to it, or choose a passage with reliable notation.'
          : 'Not enough notes were evaluated for a score. Play a longer passage.',
    );
    return out;
  }
  final played = s.correct + s.wrong + s.octaveErrors;
  final pitch = s.pitch, rhythm = s.rhythm, intonation = s.intonation, duration = s.duration;
  final hard = s.difficultMeasures.take(3).map((m) => m.number).toList();
  if (pitch.available && pitch.percent < 80) {
    out.add(
      'Practise the notes slowly first: ${s.wrong + s.octaveErrors} of ${played + s.missed} notes had a wrong pitch'
      '${hard.isEmpty ? '' : ' (measures ${hard.join(', ')})'}. Try ${(bpm * 0.75).round()} BPM.',
    );
  }
  if (s.octaveErrors >= 2 && s.octaveErrors * 2 >= s.wrong) {
    out.add('Several notes were played in the wrong octave: check the register (and the transposition setting).');
  }
  if (s.missed >= 2) {
    out.add('${s.missed} notes were not heard. Keep playing through mistakes, and make sure every note sounds clearly.');
  }
  if (rhythm.available && rhythm.percent < 80) {
    if (s.late > s.early * 2) {
      out.add('Attacks tend to be late. Anticipate the beat with the count-in and the visual pulse.');
    } else if (s.early > s.late * 2) {
      out.add('Attacks tend to be early (rushing). Listen to the metronome and wait for the beat.');
    } else {
      out.add('Timing is uneven. Practise with subdivisions on the metronome.');
    }
  }
  if (intonation.available && intonation.percent < 75) {
    out.add(
      s.meanCents > 8
          ? 'Notes are sharp on average (${s.meanCents.toStringAsFixed(0)} cents). Check your tuning and relax the pitch.'
          : s.meanCents < -8
          ? 'Notes are flat on average (${s.meanCents.toStringAsFixed(0)} cents). Check your tuning and support the pitch.'
          : 'Intonation varies from note to note. Practise long tones with a tuner.',
    );
  }
  if (duration.available && duration.percent < 75) {
    out.add('Hold notes for their full value and release them on time.');
  }
  if (s.extraNotes >= 3) out.add('${s.extraNotes} extra notes were heard. Play the passage slowly and cleanly.');
  if (out.isEmpty) {
    out.add(
      s.overall >= 90
          ? 'Excellent. Try a faster tempo (${(bpm * 1.1).round()} BPM) or the Advanced preset.'
          : 'Good work. Repeat the difficult measures, then the whole passage.',
    );
  }
  return out;
}

/// Export of a finished evaluation (explicit user action only).
class PerformanceExport {
  PerformanceExport({
    required this.title,
    required this.createdAt,
    required this.bpm,
    required this.settings,
    required this.notes,
    required this.results,
    required this.extras,
    required this.summary,
  });

  final String title;
  final DateTime createdAt;
  final int bpm;
  final PracticeSettings settings;

  /// Expected notes: key, measure, pitch name, MIDI, onset and duration in
  /// quarters, evaluable, exclusion.
  final List<Map<String, dynamic>> notes;
  final Map<int, NoteFeedback> results;
  final List<ExtraNoteRecord> extras;
  final PerformanceSummary summary;

  String toJson() => const JsonEncoder.withIndent('  ').convert({
    'format': 'navasync.performance_evaluation/1',
    'title': title,
    'created': createdAt.toIso8601String(),
    'bpm': bpm,
    'settings': settings.toJson(),
    'summary': summary.j,
    'notes': [
      for (var i = 0; i < notes.length; i++) {...notes[i], if (results[i] != null) 'result': results[i]!.toJson()},
    ],
    'extra_notes': [
      for (final x in extras)
        {
          'midi': x.midi,
          'measure': x.measure,
          'onset_quarters': x.onsetQuarters,
          'duration_ms': x.durationMs,
          'during_rest': x.duringRest,
        },
    ],
  });

  String toCsv() {
    String cell(Object? v) {
      final t = v == null ? '' : (v is double ? v.toStringAsFixed(2) : '$v');
      return t.contains(RegExp(r'[",\n]')) ? '"${t.replaceAll('"', '""')}"' : t;
    }
    final rows = <List<Object?>>[
      [
        'measure', 'note', 'expected', 'expected_midi', 'onset_quarters', 'evaluated', 'pitch', 'detected_midi',
        'timing', 'timing_error_ms', 'intonation', 'cents', 'duration', 'expected_duration_ms',
        'detected_duration_ms', 'confidence', 'reason',
      ],
      for (var i = 0; i < notes.length; i++)
        if (notes[i]['rest'] != true)
          () {
            final n = notes[i], r = results[i];
            return <Object?>[
              n['measure'], n['key'], n['name'], n['midi'], n['onset_quarters'], n['evaluable'],
              r?.pitch.key, r == null || r.detectedMidi < 0 ? null : r.detectedMidi, r?.timing.key,
              r != null && r.timing.measured ? r.timingErrorMs : null, r?.intonation.key,
              r != null && r.pitch == PitchVerdict.correct ? r.cents : null, r?.duration.key,
              r?.expectedDurationMs, settings.effectiveCriteria.evaluateDuration ? r?.detectedDurationMs : null, r?.confidence,
              (r?.reason.isNotEmpty ?? false) ? r!.reason : n['exclusion'],
            ];
          }(),
      for (final x in extras)
        ['${x.measure}', 'extra', null, x.midi, x.onsetQuarters, false, 'extra', x.midi, null, null, null, null, null, null, x.durationMs, x.confidence, x.duringRest ? 'during a rest' : null],
    ];
    return '${rows.map((r) => r.map(cell).join(',')).join('\n')}\n';
  }
}

const _names = ['C', 'C♯', 'D', 'E♭', 'E', 'F', 'F♯', 'G', 'A♭', 'A', 'B♭', 'B'];

/// "G4" style name of a MIDI note (sharps and flats as commonly read).
String midiName(int midi) => midi < 0 ? '—' : '${_names[midi % 12]}${midi ~/ 12 - 1}';
