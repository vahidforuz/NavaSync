# Step 23.3: Spotify Basic Pitch investigation

**Status: experimental, not integrated.** Nothing from Basic Pitch ships in
NavaSync; the app has no Python, TensorFlow or ONNX dependency. The numbers
below were measured on 2026-12-20 with `tools/basic_pitch_eval.py`. The full
JSON output is in `basic_pitch_results.json`.

## What NavaTune actually contains

`~/navaTune/detection/basic_pitch_detector.py` runs the `basic-pitch` command
line tool as a subprocess and parses the MIDI it writes with `pretty_midi`.
None of that runs on Android or iOS, so **no NavaTune code is reusable**. The
only reusable artefacts are the model files that the Python package installs
(`basic_pitch/saved_models/icassp_2022/`):

| File | Size | Runtime it needs |
|---|---:|---|
| `nmp.tflite` | 204 448 B (200 KiB) | TensorFlow Lite / LiteRT (Android, iOS, desktop) |
| `nmp.onnx` | 228 KiB | ONNX Runtime (Android, iOS, desktop) |
| `nmp.mlpackage` | 288 KiB | Core ML (iOS/macOS only) |
| `nmp/` SavedModel | 1.3 MiB | full TensorFlow (desktop only) |

- **Package:** basic-pitch 0.4.0.
- **Licence:** Apache-2.0 (Copyright 2022 Spotify AB), compatible with
  NavaSync. Redistribution requires shipping the LICENSE and NOTICE.
- **Model input:** mono audio at 22 050 Hz in windows of 43 844 samples
  (1.99 s). The CQT and harmonic stacking are part of the model graph.
- **Output:** onset, note and contour posteriorgrams. The note-event
  post-processing (`basic_pitch/note_creation.py`) is NumPy/Python code that
  would have to be ported to C++ or Dart.

## Measurements (desktop, i7-8565U, WSL2, Python 3.11, TensorFlow 2.15, CPU only)

| Metric | Value |
|---|---:|
| TFLite model load (interpreter creation) | 2 ms |
| One window, 1 thread, median / p90 | **106 ms / 113 ms** for 1.99 s of audio |
| Offline `predict()` over 219.7 s of synthetic audio (91 files) | 10.3 s (real-time factor 0.047) |
| Process RSS after `import tensorflow` / peak | 634 MB / 889 MB (Python + full TensorFlow; *not* representative of a TFLite-only mobile runtime, which was not measured) |

Note accuracy was measured on the same synthetic WAVs as the NavaSync
benchmark (`navasync-pitch-benchmark --write-wav`), with the same matching
rule: same MIDI note and onset within 50 ms. Basic Pitch ran with
`onset_threshold 0.5`, `frame_threshold 0.3` and `minimum_note_length 58 ms`.

| Dataset | Reference notes | Detected | Matched | Precision |
|---|---:|---:|---:|---:|
| harmonic (single sustained notes) | 61 | 133 | 61 | 45.9 % |
| melodies | 288 | 425 | 288 | 67.8 % |
| repeated | 24 | 54 | 24 | 44.4 % |
| **total** | 373 | 612 | 373 (recall 100 %) | **60.9 %** |

The median onset error was −3.9 ms (median absolute error 8.0 ms). That is
better than NavaSync's monophonic note tracker (8–20 ms), because Basic
Pitch sees the whole recording offline.

The extra detections were not classified. Basic Pitch is a *polyphonic*
transcriber, so on bright synthetic timbres it probably reports harmonics or
overlapping ghost notes; on a monophonic tuner those are false notes. For
comparison, the YIN and MPM note trackers detected exactly the 312 reference
notes on `melodies` and `repeated` (see `pitch_benchmark_results.md`).

## Conclusion

| Question | Answer |
|---|---|
| Reusable from NavaTune? | Only the model file; the integration is a CLI wrapper. |
| Offline? | Yes, the model runs locally. |
| Android / iOS without Python? | Possible through TFLite (Android, iOS) or Core ML (iOS). It needs a native inference runtime per ABI, a port of the note-creation post-processing, and a 22.05 kHz resampler. None of this is implemented. |
| Real-time tuner? | **No.** The fixed 2 s input window imposes at least about 2 s of algorithmic latency, against YIN's 43 ms window. Desktop inference already costs 106 ms per window. |
| Monophonic accuracy | Recall equals YIN/MPM on this data; precision is lower (60.9 % against 100 %) because polyphonic ghost notes would need filtering. |
| Recommendation | Keep it **experimental**. It is a candidate for a later *offline, polyphonic* transcription step (for example "transcribe a recording"), not for the live Pitch Detection Lab. Before integrating it, measure on-device: TFLite runtime size per ABI, RSS and per-window latency on the Samsung A21. |

The algorithm selector offers only YIN and MPM. `ns_pitch_algorithms_json`
lists exactly what is implemented, so Basic Pitch is not shown as an option.
