// Step 24: what the Performance Evaluation controller needs from the native
// side. Implemented by NativePracticeBackend (the step 23 pitch detector +
// the ns_practice session, FFI); controller tests use a scripted fake.

import '../pitch/pitch_models.dart';
import 'practice_models.dart';
import 'practice_timeline.dart';

/// Native session state (ns_practice_state + the detector's capture state).
class PracticeLiveState {
  const PracticeLiveState({
    this.active = false,
    this.attached = false,
    this.clockState = 0,
    this.currentIndex = -1,
    this.revision = 0,
    this.positionQuarters,
    this.frames = 0,
    this.notes = 0,
    this.ignoredDetections = 0,
    this.updateMsP95 = 0,
    this.updateMsMax = 0,
    this.feedbackLatencyMsP50 = 0,
    this.feedbackLatencyMsP95 = 0,
    this.capture = CaptureStatus.idle,
    this.captureLatencyMs = -1,
    this.levelDb = -120,
    this.overruns = 0,
  });
  final bool active, attached;

  /// 0 stopped, 1 count-in, 2 running, 3 paused.
  final int clockState;
  final int currentIndex, revision;
  final double? positionQuarters;
  final int frames, notes, ignoredDetections, overruns;
  final double updateMsP95, updateMsMax, feedbackLatencyMsP50, feedbackLatencyMsP95;
  final CaptureStatus capture;
  final double captureLatencyMs, levelDb;
}

/// The note being played now (from the pitch detector).
class LiveNote {
  const LiveNote({required this.midi, required this.frequencyHz, required this.cents, required this.confidence});
  final int midi;
  final double frequencyHz, cents, confidence;
}

abstract interface class PracticeBackend {
  bool get captureSupported;
  String get lastError;

  /// Loads the expected notes and the configuration, and attaches the
  /// session to the pitch detector and to [metronome] (the native metronome
  /// handle of the Follow Score clock; null in tests).
  void prepare(PracticeTimeline timeline, PracticeSettings settings, Object? metronome);

  /// Starts evaluating, then listening (one microphone session).
  void start();

  /// Stops listening and finalises every result.
  void stop();
  PracticeLiveState state();

  /// Results changed after [afterRevision].
  List<NoteFeedback> readResults(int afterRevision);
  List<ExtraNoteRecord> readExtras();
  PerformanceSummary summary();
  LiveNote? liveNote();

  /// Detaches and releases the microphone (safe to call repeatedly).
  void release();
  void dispose();
}
