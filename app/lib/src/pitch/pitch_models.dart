// Step 23: data model of the Pitch Detection Lab (pure Dart, no FFI).
//
// Frame-level readings and aggregated note events are separate types:
// future score-aware detection, audio-to-score alignment and performance
// evaluation consume [NoteEventRecord]s with their ids, timestamps,
// confidence and durations; the tuner consumes [PitchReading]s.

/// Pitch detection algorithms of the native engine (codes are C ABI values).
enum PitchAlgorithm {
  yin(0, 'yin', 'YIN'),
  mpm(1, 'mpm', 'McLeod (MPM)');

  const PitchAlgorithm(this.code, this.key, this.label);
  final int code;
  final String key, label;

  static PitchAlgorithm fromCode(int code) =>
      values.firstWhere((a) => a.code == code, orElse: () => yin);
  static PitchAlgorithm fromKey(String? key) =>
      values.firstWhere((a) => a.key == key, orElse: () => yin);
}

/// Classification of one analysis frame (C ABI values).
enum FrameStatus {
  silence(0, 'silence'),
  noise(1, 'noise'),
  lowConfidence(2, 'low_confidence'),
  unstable(3, 'unstable'),
  stable(4, 'stable');

  const FrameStatus(this.code, this.key);
  final int code;
  final String key;

  static FrameStatus fromCode(int code) =>
      values.firstWhere((s) => s.code == code, orElse: () => silence);

  bool get voiced => this == unstable || this == stable;
}

/// State of the microphone stream (C ABI values).
enum CaptureStatus {
  idle(0),
  running(1),
  interrupted(2),
  error(3),
  unsupported(4);

  const CaptureStatus(this.code);
  final int code;
  static CaptureStatus fromCode(int code) =>
      values.firstWhere((s) => s.code == code, orElse: () => idle);
}

/// One frame estimate, as produced by the engine.
class PitchReading {
  const PitchReading({
    required this.index,
    required this.timestampMs,
    required this.status,
    required this.voiced,
    required this.frequencyHz,
    required this.rawFrequencyHz,
    required this.midi,
    required this.octave,
    required this.cents,
    required this.noteName,
    required this.confidence,
    required this.levelDb,
    required this.peak,
    required this.noiseFloorDb,
    required this.clipped,
    required this.octaveCorrected,
    required this.processingMs,
    required this.latencyMs,
    required this.algorithm,
  });

  final int index;

  /// Centre of the analysis window, ms since listening started.
  final double timestampMs;
  final FrameStatus status;
  final bool voiced;
  final double frequencyHz, rawFrequencyHz;

  /// -1 when unvoiced.
  final int midi;
  final int octave;
  final double cents;

  /// "A4", "C#5"; empty when unvoiced.
  final String noteName;
  final double confidence, levelDb, peak, noiseFloorDb;
  final bool clipped, octaveCorrected;
  final double processingMs;

  /// Estimated capture-to-result latency; negative when unknown.
  final double latencyMs;
  final PitchAlgorithm algorithm;

  /// Name without the octave ("C#").
  String get pitchClass => noteName.replaceAll(RegExp(r'-?\d+$'), '');

  Map<String, Object?> toJson() => {
    'index': index,
    'timestampMs': _r(timestampMs, 2),
    'status': status.key,
    'voiced': voiced,
    'frequencyHz': voiced ? _r(frequencyHz, 3) : null,
    'rawFrequencyHz': rawFrequencyHz > 0 ? _r(rawFrequencyHz, 3) : null,
    'midiNote': voiced ? midi : null,
    'noteName': voiced ? noteName : null,
    'octave': voiced ? octave : null,
    'cents': voiced ? _r(cents, 2) : null,
    'confidence': _r(confidence, 4),
    'levelDb': _r(levelDb, 2),
    'noiseFloorDb': _r(noiseFloorDb, 2),
    'clipped': clipped,
    'octaveCorrected': octaveCorrected,
    'processingLatencyMs': _r(processingMs, 4),
    'estimatedLatencyMs': latencyMs >= 0 ? _r(latencyMs, 2) : null,
    'algorithm': algorithm.key,
  };
}

/// An aggregated note (experimental onset and offset detection).
class NoteEventRecord {
  const NoteEventRecord({
    required this.id,
    required this.midi,
    required this.octave,
    required this.noteName,
    required this.onsetMs,
    required this.offsetMs,
    required this.durationMs,
    required this.averageFrequencyHz,
    required this.averageConfidence,
    required this.averageCents,
    required this.stabilityCents,
    required this.peakLevelDb,
    required this.frameCount,
    required this.reattack,
    required this.open,
  });

  /// Unique and increasing within one listening session.
  final int id;
  final int midi, octave;
  final String noteName;
  final double onsetMs, offsetMs, durationMs;
  final double averageFrequencyHz, averageConfidence, averageCents;

  /// Standard deviation of the frames' deviation in cents.
  final double stabilityCents;
  final double peakLevelDb;
  final int frameCount;
  final bool reattack, open;

  Map<String, Object?> toJson() => {
    'id': id,
    'noteName': noteName,
    'midiNote': midi,
    'octave': octave,
    'onsetMs': _r(onsetMs, 1),
    'offsetMs': _r(offsetMs, 1),
    'durationMs': _r(durationMs, 1),
    'averageFrequencyHz': _r(averageFrequencyHz, 3),
    'averageConfidence': _r(averageConfidence, 4),
    'averageCents': _r(averageCents, 2),
    'pitchStabilityCents': _r(stabilityCents, 2),
    'peakLevelDb': _r(peakLevelDb, 2),
    'frames': frameCount,
    'reattack': reattack,
  };
}

/// Statistics of the native detector.
class PitchEngineState {
  const PitchEngineState({
    required this.listening,
    required this.capture,
    required this.algorithm,
    required this.windowSize,
    required this.hopSize,
    required this.sampleRate,
    required this.frames,
    required this.voicedFrames,
    required this.stableFrames,
    required this.noteEvents,
    required this.octaveCorrections,
    required this.overruns,
    required this.droppedResults,
    required this.invalidSamples,
    required this.clippedFrames,
    required this.elapsedMs,
    required this.averageProcessingMs,
    required this.maxProcessingMs,
    required this.captureLatencyMs,
    required this.levelDb,
    required this.noiseFloorDb,
    required this.cpuLoad,
  });
  final bool listening;
  final CaptureStatus capture;
  final PitchAlgorithm algorithm;
  final int windowSize, hopSize, sampleRate;
  final int frames, voicedFrames, stableFrames, noteEvents, octaveCorrections;
  final int overruns, droppedResults, invalidSamples, clippedFrames;
  final double elapsedMs, averageProcessingMs, maxProcessingMs;
  final double captureLatencyMs, levelDb, noiseFloorDb, cpuLoad;

  /// Duration of one analysis window in ms.
  double get windowMs => sampleRate > 0 ? 1000 * windowSize / sampleRate : 0;
  double get hopMs => sampleRate > 0 ? 1000 * hopSize / sampleRate : 0;
}

class AlgorithmInfo {
  const AlgorithmInfo({
    required this.algorithm,
    required this.name,
    required this.description,
    required this.realtime,
    required this.polyphonic,
  });
  factory AlgorithmInfo.fromJson(Map<String, dynamic> j) => AlgorithmInfo(
    algorithm: PitchAlgorithm.fromKey(j['key'] as String?),
    name: j['name'] as String? ?? '',
    description: j['description'] as String? ?? '',
    realtime: j['realtime'] as bool? ?? true,
    polyphonic: j['polyphonic'] as bool? ?? false,
  );
  final PitchAlgorithm algorithm;
  final String name, description;
  final bool realtime, polyphonic;
}

class InputDeviceInfo {
  const InputDeviceInfo({required this.id, required this.name, this.isDefault = false});
  final String id, name;
  final bool isDefault;
}

/// Engine settings (mirrors ns_pitch_config).
class PitchSettings {
  const PitchSettings({
    this.algorithm = PitchAlgorithm.yin,
    this.sampleRate = 48000,
    this.windowSize = 0,
    this.hopSize = 0,
    this.captureBlock = 480,
    this.smoothingFrames = 3,
    this.stabilityFrames = 3,
    this.preferFlats = false,
    this.unprocessedInput = true,
    this.minFrequencyHz = 50,
    this.maxFrequencyHz = 2100,
    this.referenceA4 = 440,
    this.silenceThresholdDb = -60,
    this.noiseMarginDb = 8,
    this.confidenceThreshold = 0.8,
    this.stabilityCents = 25,
    this.minNoteMs = 45,
    this.releaseMs = 70,
    this.reattackDb = 9,
  });

  final PitchAlgorithm algorithm;
  final int sampleRate, windowSize, hopSize, captureBlock;
  final int smoothingFrames, stabilityFrames;
  final bool preferFlats, unprocessedInput;
  final double minFrequencyHz, maxFrequencyHz, referenceA4;
  final double silenceThresholdDb, noiseMarginDb, confidenceThreshold;
  final double stabilityCents, minNoteMs, releaseMs, reattackDb;

  static const sampleRates = [44100, 48000];

  /// Capture blocks offered in the settings, in ms (frames at the rate).
  static const captureBlockMs = [5, 10, 20, 40];

  /// Presets of the detection range.
  static const ranges = <String, (double, double)>{
    'Full range (G1–C7)': (50, 2100),
    'Bass (B0–G4)': (28, 400),
    'Voice (E2–C6)': (75, 1100),
    'Treble (C3–C8)': (120, 4200),
  };

  PitchSettings copyWith({
    PitchAlgorithm? algorithm,
    int? sampleRate,
    int? windowSize,
    int? hopSize,
    int? captureBlock,
    int? smoothingFrames,
    int? stabilityFrames,
    bool? preferFlats,
    bool? unprocessedInput,
    double? minFrequencyHz,
    double? maxFrequencyHz,
    double? referenceA4,
    double? silenceThresholdDb,
    double? noiseMarginDb,
    double? confidenceThreshold,
    double? stabilityCents,
    double? minNoteMs,
    double? releaseMs,
    double? reattackDb,
  }) => PitchSettings(
    algorithm: algorithm ?? this.algorithm,
    sampleRate: sampleRate ?? this.sampleRate,
    windowSize: windowSize ?? this.windowSize,
    hopSize: hopSize ?? this.hopSize,
    captureBlock: captureBlock ?? this.captureBlock,
    smoothingFrames: smoothingFrames ?? this.smoothingFrames,
    stabilityFrames: stabilityFrames ?? this.stabilityFrames,
    preferFlats: preferFlats ?? this.preferFlats,
    unprocessedInput: unprocessedInput ?? this.unprocessedInput,
    minFrequencyHz: minFrequencyHz ?? this.minFrequencyHz,
    maxFrequencyHz: maxFrequencyHz ?? this.maxFrequencyHz,
    referenceA4: referenceA4 ?? this.referenceA4,
    silenceThresholdDb: silenceThresholdDb ?? this.silenceThresholdDb,
    noiseMarginDb: noiseMarginDb ?? this.noiseMarginDb,
    confidenceThreshold: confidenceThreshold ?? this.confidenceThreshold,
    stabilityCents: stabilityCents ?? this.stabilityCents,
    minNoteMs: minNoteMs ?? this.minNoteMs,
    releaseMs: releaseMs ?? this.releaseMs,
    reattackDb: reattackDb ?? this.reattackDb,
  );

  Map<String, Object?> toJson() => {
    'algorithm': algorithm.key,
    'sampleRate': sampleRate,
    'windowSize': windowSize,
    'hopSize': hopSize,
    'captureBlock': captureBlock,
    'smoothingFrames': smoothingFrames,
    'stabilityFrames': stabilityFrames,
    'preferFlats': preferFlats,
    'unprocessedInput': unprocessedInput,
    'minFrequencyHz': minFrequencyHz,
    'maxFrequencyHz': maxFrequencyHz,
    'referenceA4': referenceA4,
    'silenceThresholdDb': silenceThresholdDb,
    'noiseMarginDb': noiseMarginDb,
    'confidenceThreshold': confidenceThreshold,
    'stabilityCents': stabilityCents,
    'minNoteMs': minNoteMs,
    'releaseMs': releaseMs,
    'reattackDb': reattackDb,
  };

  /// Restores stored settings; unknown or out-of-range values fall back to
  /// the defaults (stored preferences never make the engine reject them).
  factory PitchSettings.fromJson(Map<String, dynamic> j) {
    const d = PitchSettings();
    double readNum(String k, double fallback, double lo, double hi) {
      final v = (j[k] as num?)?.toDouble();
      return v == null || v.isNaN || v < lo || v > hi ? fallback : v;
    }

    int integer(String k, int fallback, int lo, int hi) {
      final v = (j[k] as num?)?.toInt();
      return v == null || v < lo || v > hi ? fallback : v;
    }

    final rate = integer('sampleRate', d.sampleRate, 8000, 192000);
    final min = readNum('minFrequencyHz', d.minFrequencyHz, 20, 2000);
    final max = readNum('maxFrequencyHz', d.maxFrequencyHz, 40, 8000);
    final validRange = max > 2 * min && max < rate / 4;
    return PitchSettings(
      algorithm: PitchAlgorithm.fromKey(j['algorithm'] as String?),
      sampleRate: sampleRates.contains(rate) ? rate : d.sampleRate,
      windowSize: integer('windowSize', 0, 0, 32768),
      hopSize: integer('hopSize', 0, 0, 32768),
      captureBlock: integer('captureBlock', d.captureBlock, 64, 8192),
      smoothingFrames: integer('smoothingFrames', d.smoothingFrames, 1, 9),
      stabilityFrames: integer('stabilityFrames', d.stabilityFrames, 1, 16),
      preferFlats: j['preferFlats'] as bool? ?? d.preferFlats,
      unprocessedInput: j['unprocessedInput'] as bool? ?? d.unprocessedInput,
      minFrequencyHz: validRange ? min : d.minFrequencyHz,
      maxFrequencyHz: validRange ? max : d.maxFrequencyHz,
      referenceA4: readNum('referenceA4', d.referenceA4, 400, 480),
      silenceThresholdDb: readNum('silenceThresholdDb', d.silenceThresholdDb, -120, 0),
      noiseMarginDb: readNum('noiseMarginDb', d.noiseMarginDb, 0, 40),
      confidenceThreshold: readNum('confidenceThreshold', d.confidenceThreshold, 0, 1),
      stabilityCents: readNum('stabilityCents', d.stabilityCents, 1, 100),
      minNoteMs: readNum('minNoteMs', d.minNoteMs, 0, 2000),
      releaseMs: readNum('releaseMs', d.releaseMs, 0, 2000),
      reattackDb: readNum('reattackDb', d.reattackDb, 1, 60),
    );
  }
}

// --- visual tuner -------------------------------------------------------------

/// Colour zone of the tuner needle.
enum TunerZone { inTune, slightlyOff, outOfTune, inactive }

/// What the tuner shows for the latest reading.
enum TunerMessage {
  idle('Press Start Listening'),
  listening('Listening'),
  noSignal('No Signal'),
  lowConfidence('Low Confidence'),
  inTune('In Tune'),
  tooSharp('Too Sharp'),
  tooFlat('Too Flat');

  const TunerMessage(this.text);
  final String text;
}

class TunerReadout {
  const TunerReadout({required this.zone, required this.message, this.cents});

  /// Classifies a reading. [tolerance]: |cents| within it is in tune;
  /// up to [warning] is slightly off (orange); beyond, out of tune (red).
  /// Silence, noise, low confidence and missing readings are inactive (gray)
  /// and never show a needle position.
  factory TunerReadout.of(
    PitchReading? r, {
    required bool listening,
    double tolerance = 5,
    double warning = 20,
  }) {
    if (!listening && r == null) {
      return const TunerReadout(zone: TunerZone.inactive, message: TunerMessage.idle);
    }
    if (r == null) {
      return const TunerReadout(zone: TunerZone.inactive, message: TunerMessage.listening);
    }
    switch (r.status) {
      case FrameStatus.silence:
        return const TunerReadout(zone: TunerZone.inactive, message: TunerMessage.noSignal);
      case FrameStatus.noise:
        return const TunerReadout(zone: TunerZone.inactive, message: TunerMessage.listening);
      case FrameStatus.lowConfidence:
        return const TunerReadout(zone: TunerZone.inactive, message: TunerMessage.lowConfidence);
      case FrameStatus.unstable:
      case FrameStatus.stable:
        final c = r.cents;
        final a = c.abs();
        final zone = a <= tolerance
            ? TunerZone.inTune
            : a <= warning
            ? TunerZone.slightlyOff
            : TunerZone.outOfTune;
        final message = a <= tolerance
            ? TunerMessage.inTune
            : c > 0
            ? TunerMessage.tooSharp
            : TunerMessage.tooFlat;
        return TunerReadout(zone: zone, message: message, cents: c.clamp(-50.0, 50.0));
    }
  }

  final TunerZone zone;
  final TunerMessage message;

  /// Needle position (-50..50); null when no reliable note.
  final double? cents;
}

// --- session statistics ---------------------------------------------------------

/// Summary of the readings of a session (diagnostics, export).
class PitchSummary {
  const PitchSummary({
    required this.frames,
    required this.voiced,
    required this.stable,
    required this.lowConfidence,
    required this.silence,
    required this.noise,
    required this.meanAbsCents,
    required this.meanConfidence,
    required this.meanProcessingMs,
    required this.maxProcessingMs,
    required this.meanLatencyMs,
  });

  factory PitchSummary.of(Iterable<PitchReading> readings) {
    var n = 0, voiced = 0, stable = 0, low = 0, silence = 0, noise = 0;
    var cents = 0.0, conf = 0.0, proc = 0.0, maxProc = 0.0, lat = 0.0;
    var latN = 0;
    for (final r in readings) {
      n++;
      proc += r.processingMs;
      if (r.processingMs > maxProc) maxProc = r.processingMs;
      if (r.latencyMs >= 0) {
        lat += r.latencyMs;
        latN++;
      }
      switch (r.status) {
        case FrameStatus.silence:
          silence++;
        case FrameStatus.noise:
          noise++;
        case FrameStatus.lowConfidence:
          low++;
        case FrameStatus.stable:
          stable++;
          voiced++;
          cents += r.cents.abs();
          conf += r.confidence;
        case FrameStatus.unstable:
          voiced++;
          cents += r.cents.abs();
          conf += r.confidence;
      }
    }
    return PitchSummary(
      frames: n,
      voiced: voiced,
      stable: stable,
      lowConfidence: low,
      silence: silence,
      noise: noise,
      meanAbsCents: voiced > 0 ? cents / voiced : null,
      meanConfidence: voiced > 0 ? conf / voiced : null,
      meanProcessingMs: n > 0 ? proc / n : null,
      maxProcessingMs: n > 0 ? maxProc : null,
      meanLatencyMs: latN > 0 ? lat / latN : null,
    );
  }

  final int frames, voiced, stable, lowConfidence, silence, noise;
  final double? meanAbsCents, meanConfidence, meanProcessingMs, maxProcessingMs, meanLatencyMs;

  Map<String, Object?> toJson() => {
    'frames': frames,
    'voiced': voiced,
    'stable': stable,
    'lowConfidence': lowConfidence,
    'silence': silence,
    'noise': noise,
    'meanAbsCents': meanAbsCents == null ? null : _r(meanAbsCents!, 2),
    'meanConfidence': meanConfidence == null ? null : _r(meanConfidence!, 4),
    'meanProcessingMs': meanProcessingMs == null ? null : _r(meanProcessingMs!, 4),
    'maxProcessingMs': maxProcessingMs == null ? null : _r(maxProcessingMs!, 4),
    'meanEstimatedLatencyMs': meanLatencyMs == null ? null : _r(meanLatencyMs!, 2),
  };
}

double _r(double v, int digits) {
  if (v.isNaN || v.isInfinite) return 0;
  final s = v.toStringAsFixed(digits);
  return double.parse(s);
}
