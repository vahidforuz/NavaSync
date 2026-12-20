// Step 23: the operations of the pitch detection engine used by the
// Pitch Detection Lab. Implemented by NativePitchDetector (FFI); tests use
// a scripted fake, never simulated readings in the application.

import 'dart:typed_data';

import 'pitch_models.dart';

abstract interface class PitchEngine {
  bool get captureSupported;
  String get lastError;
  PitchSettings defaults();
  void configure(PitchSettings settings);
  void setInputDevice(String? id);
  List<InputDeviceInfo> inputDevices();
  List<AlgorithmInfo> algorithms();
  void start();
  void stop();
  void reset();
  void finish();
  void submit(Float32List samples, {int timestampNs = -1});
  List<PitchReading> readFrames();
  List<NoteEventRecord> readEvents();
  NoteEventRecord? currentNote();
  Float32List waveform(int count);
  PitchEngineState state();
  Map<String, dynamic> diagnostics();
  void dispose();
}
