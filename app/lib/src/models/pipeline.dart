// Stages, stage states and views of the native pipeline (values mirror the
// NS_* constants of navasync_c.h).

enum Stage {
  import(1, 'Import', 'PDF and image import'),
  preprocessing(
    2,
    'Preprocessing',
    'Greyscale, contrast, noise reduction, binarisation',
  ),
  deskew(3, 'Deskew', 'Skew and orientation correction'),
  staffDetection(4, 'Staff detection', 'Staff lines and staff geometry'),
  staffRemoval(5, 'Staff removal', 'Selective staff line removal'),
  noteheads(6, 'Noteheads', 'Notehead detection and classification'),
  stems(7, 'Stems', 'Stem detection and notehead association'),
  beamsFlags(8, 'Beams & flags', 'Beam and flag detection with stem links'),
  clefs(9, 'Clefs', 'Clef recognition and staff association'),
  rests(10, 'Rests', 'Rest detection and classification'),
  accidentals(
    11,
    'Accidental recognition',
    'Accidental recognition and notehead association',
  ),
  barlines(
    12,
    'Barline and Measure Detection',
    'Barline detection, repeat dots and measure reconstruction',
  ),
  ledgerLines(
    13,
    'Ledger lines',
    'Ledger line detection, notehead association and extended staff geometry',
  ),
  pitch(
    14,
    'Pitch and octave',
    'Pitch, octave, alteration and MIDI number of every notehead',
  ),
  duration(
    15,
    'Duration',
    'Augmentation dots and the written duration of every note and rest',
  );

  const Stage(this.id, this.label, this.description);
  final int id;
  final String label;
  final String description;

  static Stage byId(int id) => Stage.values.firstWhere((s) => s.id == id);

  /// The last stage of the pipeline (a complete run).
  static Stage get last => Stage.values.last;
  static Stage? byName(String name) {
    for (final s in Stage.values) {
      if (s.engineName == name) return s;
    }
    return null;
  }

  /// Name used in the engine's JSON ("staff_detection", ...).
  String get engineName => switch (this) {
    Stage.import => 'import',
    Stage.preprocessing => 'preprocessing',
    Stage.deskew => 'deskew',
    Stage.staffDetection => 'staff_detection',
    Stage.staffRemoval => 'staff_removal',
    Stage.noteheads => 'noteheads',
    Stage.stems => 'stems',
    Stage.beamsFlags => 'beams_flags',
    Stage.clefs => 'clefs',
    Stage.rests => 'rests',
    Stage.accidentals => 'accidentals',
    Stage.barlines => 'barlines',
    Stage.ledgerLines => 'ledger_lines',
    Stage.pitch => 'pitch',
    Stage.duration => 'duration',
  };

  /// Symbol recognition stages (pitch is an interpretation of their results;
  /// the duration stage detects augmentation dots, so it reruns recognition).
  bool get isRecognition => id >= Stage.noteheads.id && this != Stage.pitch;

  /// Number of the processing step shown to the user. Step 13 (key and time
  /// signatures) has no engine stage of its own (it is computed with
  /// barlines), so ledger lines, engine stage 13, are Step 14 and pitch,
  /// engine stage 14, is Step 15 and duration, engine stage 15, is Step 16.
  int get step => id >= Stage.ledgerLines.id ? id + 1 : id;
}

/// One row of the pipeline panel: an engine stage, or Step 13 (key and time
/// signatures, musical context), which has no engine stage of its own.
class PipelineStep {
  const PipelineStep._(this.number, this.stage, this.label);
  final int number;

  /// Engine stage run by this row; for Step 13, null (it is run with
  /// [signaturesEngineStage]).
  final Stage? stage;
  final String label;
  bool get isSignatures => stage == null;

  /// Engine stage that computes Step 13.
  static const signaturesEngineStage = Stage.barlines;
}

/// The 16 processing steps in display order, numbered 1–16: the engine
/// stages 1–12, Step 13, then engine stages 13–15 as Steps 14–16.
final List<PipelineStep> pipelineSteps = List.unmodifiable([
  for (final s in Stage.values)
    if (s.step <= 12) PipelineStep._(s.step, s, s.label),
  const PipelineStep._(13, null, 'Key & time signatures, context'),
  for (final s in Stage.values)
    if (s.step > 12) PipelineStep._(s.step, s, s.label),
]);

enum StageState {
  notStarted(0, 'Not started'),
  running(1, 'Running'),
  completed(2, 'Completed'),
  failed(3, 'Failed'),
  cancelled(4, 'Cancelled'),
  unavailable(5, 'Unavailable'),
  stale(6, 'Outdated'),

  /// GUI-only: results restored from a project file, not in engine memory.
  restored(100, 'Restored');

  const StageState(this.code, this.label);
  final int code;
  final String label;

  static StageState fromCode(int code) => StageState.values.firstWhere(
    (s) => s.code == code,
    orElse: () => StageState.unavailable,
  );
  static StageState fromName(String name) => switch (name) {
    'not_started' => StageState.notStarted,
    'running' => StageState.running,
    'completed' => StageState.completed,
    'failed' => StageState.failed,
    'cancelled' => StageState.cancelled,
    'stale' => StageState.stale,
    'restored' => StageState.restored,
    _ => StageState.unavailable,
  };
}

enum RunMode {
  upTo(0),
  single(1),
  rerun(2);

  const RunMode(this.code);
  final int code;
}

/// Coordinate space a view is displayed in.
enum CoordinateSpace { original, processed }

/// Page images provided by the engine (NS_VIEW_*).
enum ScoreView {
  original(0, 'Original score', Stage.import, CoordinateSpace.original),
  grayscale(1, 'Greyscale', Stage.preprocessing, CoordinateSpace.original),
  normalized(
    2,
    'Contrast normalised',
    Stage.preprocessing,
    CoordinateSpace.original,
  ),
  binary(3, 'Binarised', Stage.preprocessing, CoordinateSpace.original),
  deskewed(4, 'Deskewed', Stage.deskew, CoordinateSpace.processed),
  deskewedBinary(5, 'Deskewed binary', Stage.deskew, CoordinateSpace.processed),
  staffOverlay(
    6,
    'Staff detection',
    Stage.staffDetection,
    CoordinateSpace.processed,
  ),
  staffMask(
    7,
    'Staff line mask',
    Stage.staffRemoval,
    CoordinateSpace.processed,
  ),
  staffRemoved(
    8,
    'Staff removed',
    Stage.staffRemoval,
    CoordinateSpace.processed,
  ),
  removalComparison(
    9,
    'Removal comparison',
    Stage.staffRemoval,
    CoordinateSpace.processed,
  ),
  noteheads(
    10,
    'Notehead recognition',
    Stage.noteheads,
    CoordinateSpace.processed,
  ),
  stems(11, 'Stem recognition', Stage.stems, CoordinateSpace.processed),
  beamsFlags(
    12,
    'Beam & flag recognition',
    Stage.beamsFlags,
    CoordinateSpace.processed,
  ),
  clefs(13, 'Clef recognition', Stage.clefs, CoordinateSpace.processed),
  rests(14, 'Rest recognition', Stage.rests, CoordinateSpace.processed),
  allSymbols(
    15,
    'Combined recognition (engine render)',
    Stage.noteheads,
    CoordinateSpace.processed,
  ),
  accidentals(
    16,
    'Accidental recognition',
    Stage.accidentals,
    CoordinateSpace.processed,
  ),
  barlines(17, 'Barline detection', Stage.barlines, CoordinateSpace.processed),
  measures(
    18,
    'Measure reconstruction',
    Stage.barlines,
    CoordinateSpace.processed,
  ),
  ledgerLines(
    19,
    'Ledger line detection',
    Stage.ledgerLines,
    CoordinateSpace.processed,
  ),
  extendedStaff(
    20,
    'Extended staff geometry',
    Stage.ledgerLines,
    CoordinateSpace.processed,
  ),
  pitch(21, 'Pitch interpretation', Stage.pitch, CoordinateSpace.processed),
  duration(
    22,
    'Duration interpretation',
    Stage.duration,
    CoordinateSpace.processed,
  ),
  augmentationDots(
    23,
    'Augmentation dots',
    Stage.duration,
    CoordinateSpace.processed,
  );

  const ScoreView(this.code, this.label, this.requires, this.space);
  final int code;
  final String label;
  final Stage requires;
  final CoordinateSpace space;

  /// Engine-rendered recognition overlays (as opposed to plain images on
  /// which the GUI draws its own interactive overlays).
  bool get isEngineOverlay =>
      code >= ScoreView.staffOverlay.code &&
      code != staffMask.code &&
      code != staffRemoved.code;
}

/// JSON documents (NS_JSON_*).
abstract final class JsonKind {
  static const document = 0;
  static const parameters = 1;
  static const status = 2;
  static const page = 3;
  static const symbols = 4;
  static const relationships = 5;
  static const report = 6;
  static const corrections = 7;
  static const correctionSet = 8; // navasync.correction_set/1
  static const accidentals = 9; // navasync.accidentals/1
  static const accidentalAssociations =
      10; // navasync.accidental_associations/1
  static const accidentalReport = 11; // navasync.accidental_report/1
  static const barlines = 12; // navasync.barlines/1
  static const measures = 13; // navasync.measures/1
  static const symbolMeasures = 14; // navasync.symbol_measures/1
  static const barlineReport = 15; // navasync.barline_report/1
  static const keySignatures = 16;
  static const timeSignatures = 17;
  static const musicalContext = 18;
  static const signatureReport = 19;
  static const contextIssues = 20;
  static const ledgerLines = 21; // navasync.ledger_lines/1
  static const ledgerAssociations = 22; // navasync.ledger_line_associations/1
  static const extendedStaffGeometry = 23; // navasync.extended_staff_geometry/1
  static const staffAssignment = 24; // navasync.staff_assignment/1
  static const ledgerReport = 25; // navasync.ledger_line_report/1
  static const interpretedNotes = 26; // navasync.interpreted_notes/1
  static const pitchCandidates = 27; // navasync.pitch_candidates/1
  static const pitchReport = 28; // navasync.pitch_report/1
  static const interpretationReport = 29; // navasync.interpretation_report/1
  static const augmentationDots = 30; // navasync.augmentation_dots/1
  static const interpretedRests = 31; // navasync.interpreted_rests/1
  static const durationCandidates = 32; // navasync.duration_candidates/1
  static const durationReport = 33; // navasync.duration_report/1
  static const measureRhythm = 34; // navasync.measure_rhythm_report/1
  static const musicalData = 35; // navasync.musical_data/1
}
