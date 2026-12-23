// Step 24: pure data of Performance Evaluation — presets, settings,
// verdict categories, summary parsing, recommendations and export.

import 'dart:convert';

import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/practice/practice_models.dart';

NoteFeedback fb(
  int index, {
  PitchVerdict pitch = PitchVerdict.correct,
  TimingVerdict timing = TimingVerdict.onTime,
  IntonationVerdict intonation = IntonationVerdict.excellent,
  DurationVerdict duration = DurationVerdict.correct,
}) => NoteFeedback(
  index: index,
  isFinal: true,
  pitch: pitch,
  timing: timing,
  intonation: intonation,
  duration: duration,
  detectedMidi: 60,
  cents: 3,
  timingErrorMs: 12,
);

PerformanceSummary summary({
  bool insufficient = false,
  double coverage = 1,
  double pitch = 100,
  double rhythm = 100,
  double intonation = 100,
  double duration = 100,
  int correct = 10,
  int wrong = 0,
  int octave = 0,
  int missed = 0,
  int early = 0,
  int late = 0,
  int extras = 0,
  double meanCents = 0,
  double overall = 100,
  List<Map<String, dynamic>> measures = const [],
}) => PerformanceSummary({
  'available': true,
  'expected_notes': 12,
  'evaluated_notes': 12,
  'correct': correct,
  'wrong': wrong,
  'octave_errors': octave,
  'missed': missed,
  'early': early,
  'late': late,
  'extra_notes': extras,
  'coverage': coverage,
  'insufficient_data': insufficient,
  'overall': overall,
  'mean_cents': meanCents,
  'metrics': {
    'pitch': {'available': true, 'percent': pitch, 'measured': 12, 'good': 10, 'weight': 40, 'effective_weight': 40},
    'rhythm': {'available': true, 'percent': rhythm, 'measured': 10, 'good': 8, 'weight': 30, 'effective_weight': 30},
    'intonation': {'available': true, 'percent': intonation, 'measured': 10, 'good': 9, 'weight': 20, 'effective_weight': 20},
    'duration': {'available': true, 'percent': duration, 'measured': 8, 'good': 7, 'weight': 10, 'effective_weight': 10},
  },
  'measures': measures,
});

void main() {
  test('verdict codes mirror the native order', () {
    expect(PitchVerdict.of(1), PitchVerdict.correct);
    expect(PitchVerdict.of(3), PitchVerdict.octaveError);
    expect(PitchVerdict.of(6), PitchVerdict.notEvaluated);
    expect(PitchVerdict.of(7), PitchVerdict.played);
    expect(PitchVerdict.of(99), PitchVerdict.pending);
    expect(TimingVerdict.of(5).key, 'very_late');
    expect(IntonationVerdict.of(3).key, 'needs_improvement');
    expect(DurationVerdict.of(2), DurationVerdict.tooShort);
  });

  test('presets change tolerances only', () {
    const base = PracticeSettings(mode: PracticeMode.free, latencyMs: 35, transposition: Transposition.eFlatAlto);
    final b = base.withPreset(PracticePreset.beginner);
    final a = base.withPreset(PracticePreset.advanced);
    expect(b.timingToleranceBeats, greaterThan(a.timingToleranceBeats));
    expect(b.intonationFairCents, greaterThan(a.intonationFairCents));
    expect(b.durationTolerance, greaterThan(a.durationTolerance));
    for (final s in [a, b]) {
      expect(s.mode, PracticeMode.free);
      expect(s.latencyMs, 35);
      expect(s.transposition, Transposition.eFlatAlto);
      expect(s.matchesPreset, isTrue);
      expect(s.validate(), isNull);
    }
    expect(a.copyWith(timingMinMs: 31).matchesPreset, isFalse);
    expect(const PracticeSettings().matchesPreset, isTrue, reason: 'the defaults are Intermediate');
  });

  test('settings round-trip; invalid stored settings fall back to defaults', () {
    final s = const PracticeSettings().withPreset(PracticePreset.advanced).copyWith(
      strict: true,
      referenceA4: 442,
      algorithm: 1,
      transposition: Transposition.bFlat,
      advanced: true,
    );
    final back = PracticeSettings.fromJson(jsonDecode(jsonEncode(s.toJson())) as Map<String, dynamic>);
    expect(back.toJson(), s.toJson());
    expect(PracticeSettings.fromJson({'timingMinMs': 500, 'timingMaxMs': 100}).timingMinMs, 40);
    expect(PracticeSettings.fromJson({'mode': 'nonsense'}).mode, PracticeMode.guided);
    expect(const PracticeSettings(referenceA4: 300).validate(), contains('A4'));
    expect(const PracticeSettings(scope: PracticeScopeKind.measures, fromMeasure: 5, toMeasure: 2).validate(),
        contains('range'));
  });

  test('criteria: defaults, all combinations, none, and Free mode', () {
    const d = PracticeSettings();
    expect(d.criteria.toJson(), {'evaluatePitch': true, 'evaluateTiming': true, 'evaluateDuration': false});
    for (var mask = 0; mask < 8; mask++) {
      final c = EvaluationCriteria(evaluatePitch: mask & 1 != 0, evaluateTiming: mask & 2 != 0, evaluateDuration: mask & 4 != 0);
      final s = d.copyWith(criteria: c);
      expect(s.criteriaProblem(), mask == 0 ? contains('at least one') : isNull, reason: c.label);
      expect(s.effectiveCriteria, c);
      final back = PracticeSettings.fromJson(jsonDecode(jsonEncode(s.toJson())) as Map<String, dynamic>);
      expect(back.criteria, mask == 0 ? EvaluationCriteria.defaults : c);
      // Free mode: pitch only, whatever is selected.
      final free = s.copyWith(mode: PracticeMode.free);
      expect(free.criteriaProblem(), mask & 1 != 0 ? isNull : isNotNull, reason: c.label);
      expect(free.effectiveCriteria.evaluateTiming || free.effectiveCriteria.evaluateDuration, isFalse);
      expect(free.criteria, c, reason: 'the selection is kept for Guided mode');
    }
    // Independent toggles.
    final all = d.criteria.withCriterion(EvaluationCriterion.duration, true);
    expect(EvaluationCriterion.values.every(all.has), isTrue);
    expect(all.withCriterion(EvaluationCriterion.pitch, false).label, 'Timing + Duration');
  });

  test('settings saved before the criteria existed get the default criteria and keep the rest', () {
    final old = PracticeSettings.fromJson({'evaluateDuration': true, 'preset': 'custom', 'latencyMs': 35});
    expect(old.criteria, EvaluationCriteria.defaults);
    expect(old.latencyMs, 35);
    expect(PracticeSettings.fromJson({'criteria': 'nonsense'}).criteria, EvaluationCriteria.defaults);
  });

  test('legend and labels follow the criteria', () {
    const pitchOnly = EvaluationCriteria(evaluateTiming: false);
    const timingOnly = EvaluationCriteria(evaluatePitch: false);
    expect(FeedbackKind.legend(pitchOnly), isNot(contains(FeedbackKind.timing)));
    expect(FeedbackKind.legend(timingOnly), isNot(contains(FeedbackKind.incorrect)));
    expect(FeedbackKind.legend(timingOnly), isNot(contains(FeedbackKind.intonation)));
    expect(FeedbackKind.timing.labelFor(EvaluationCriteria.defaults), 'Early or late');
    expect(FeedbackKind.correct.labelFor(EvaluationCriteria.defaults), 'Correct pitch + timing');
    // Pitch off: a played note is judged by the other criteria.
    expect(fb(0, pitch: PitchVerdict.played).kind, FeedbackKind.correct);
    expect(fb(0, pitch: PitchVerdict.played, timing: TimingVerdict.late).kind, FeedbackKind.timing);
  });

  test('a disabled metric is "not evaluated", not zero', () {
    final m = MetricSummary.fromJson({'enabled': false, 'available': false, 'percent': 0});
    expect(m.enabled, isFalse);
    expect(MetricSummary.fromJson({'available': true}).enabled, isTrue, reason: 'older summaries');
  });

  test('feedback categories: the main problem colours the note, all are kept', () {
    expect(fb(0).kind, FeedbackKind.correct);
    expect(fb(0, pitch: PitchVerdict.wrongNote).kind, FeedbackKind.incorrect);
    expect(fb(0, pitch: PitchVerdict.missed, timing: TimingVerdict.notEvaluated).kind, FeedbackKind.missed);
    expect(fb(0, timing: TimingVerdict.late).kind, FeedbackKind.timing);
    expect(fb(0, duration: DurationVerdict.tooShort).kind, FeedbackKind.timing);
    // Intonation is not a criterion: the note stays green, with a dot.
    expect(fb(0, intonation: IntonationVerdict.poor).kind, FeedbackKind.correct);
    expect(fb(0, intonation: IntonationVerdict.poor).problems, [FeedbackKind.intonation]);
    expect(fb(0, pitch: PitchVerdict.uncertain).kind, FeedbackKind.uncertain);
    expect(fb(0, pitch: PitchVerdict.notEvaluated).kind, FeedbackKind.notEvaluated);
    expect(fb(0, pitch: PitchVerdict.pending).kind, FeedbackKind.pending);
    final both = fb(0, timing: TimingVerdict.veryEarly, intonation: IntonationVerdict.fair);
    expect(both.problems, [FeedbackKind.timing, FeedbackKind.intonation]);
  });

  test('summary parsing and difficult measures', () {
    final s = summary(measures: [
      {'number': 1, 'correct': 4, 'evaluated': 4},
      {'number': 2, 'wrong': 1, 'late': 2, 'evaluated': 4},
      {'number': 3, 'missed': 2, 'evaluated': 4},
      {'number': 4, 'intonation_problems': 1, 'evaluated': 4},
    ]);
    expect(s.pitch.weight, 40);
    expect(s.difficultMeasures.map((m) => m.number), [2, 3, 4]);
    expect(s.measures[1].problemLabels, ['1 wrong', '2 late']);
    expect(PerformanceSummary.parse('not json').available, isFalse);
  });

  test('recommendations are deterministic rules', () {
    expect(recommendations(summary(), bpm: 100).single, contains('Excellent'));
    expect(recommendations(summary(insufficient: true, coverage: .3), bpm: 100).single, contains('30 %'));
    final wrong = recommendations(summary(pitch: 60, wrong: 5, correct: 5), bpm: 100);
    expect(wrong.first, contains('75 BPM'));
    final late = recommendations(summary(rhythm: 50, late: 6, early: 1), bpm: 100);
    expect(late.single, contains('late'));
    final rushing = recommendations(summary(rhythm: 50, late: 0, early: 5), bpm: 100);
    expect(rushing.single, contains('early'));
    final sharp = recommendations(summary(intonation: 40, meanCents: 18), bpm: 100);
    expect(sharp.single, contains('sharp'));
    final octave = recommendations(summary(pitch: 70, octave: 4, wrong: 1, correct: 6), bpm: 100);
    expect(octave.join(' '), contains('octave'));
    expect(recommendations(summary(), bpm: 100), recommendations(summary(), bpm: 100));
  });

  test('export: JSON and CSV with results, exclusions and extra notes', () {
    final e = PerformanceExport(
      title: 'Test',
      createdAt: DateTime.utc(2026, 1, 2, 3, 4),
      bpm: 96,
      settings: const PracticeSettings(),
      notes: [
        {'key': '0|a', 'measure': 1, 'name': 'C4', 'midi': 60, 'onset_quarters': 0.0, 'evaluable': true, 'rest': false},
        {'key': '0|b', 'measure': 1, 'name': 'D4', 'midi': 62, 'onset_quarters': 1.0, 'evaluable': false, 'rest': false, 'exclusion': 'chord, "polyphony"'},
        {'key': '0|r', 'measure': 1, 'name': 'Rest', 'midi': -1, 'onset_quarters': 2.0, 'evaluable': false, 'rest': true},
      ],
      results: {0: fb(0, timing: TimingVerdict.late)},
      extras: const [
        ExtraNoteRecord(detectedId: 9, midi: 70, measure: 1, duringRest: true, isFinal: true, onsetQuarters: 2.1, durationMs: 150, confidence: .9),
      ],
      summary: summary(),
    );
    final j = jsonDecode(e.toJson()) as Map<String, dynamic>;
    expect(j['format'], 'navasync.performance_evaluation/1');
    expect(j['bpm'], 96);
    expect((j['notes'] as List).first['result']['timing'], 'late');
    expect((j['extra_notes'] as List).single['during_rest'], isTrue);
    final csv = e.toCsv().trim().split('\n');
    expect(csv.first, startsWith('measure,note,expected'));
    expect(csv, hasLength(4), reason: 'header, two notes (rest omitted), one extra');
    expect(csv[1], contains(',late,12.00,'));
    expect(csv[2], contains('"chord, ""polyphony"""'));
    expect(csv[3], contains('extra'));
  });

  test('note names', () {
    expect(midiName(60), 'C4');
    expect(midiName(70), 'B♭4');
    expect(midiName(-1), '—');
  });
}
