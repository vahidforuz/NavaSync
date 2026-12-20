#!/usr/bin/env python3
# Developer tool (step 23.3 investigation), NOT part of the app or the build:
# scores Spotify Basic Pitch (basic-pitch 0.4.0, Apache-2.0, TFLite model) on
# the synthetic WAVs exported by the C++ benchmark, with the same note
# matching rule (same MIDI note, onset within 50 ms).
#
#   build/default/tests/navasync-pitch-benchmark --write-wav /tmp/bp_wavs
#   <venv with basic-pitch>/bin/python -I tools/basic_pitch_eval.py /tmp/bp_wavs
#
# Requires a separate Python environment with `basic-pitch` and TensorFlow;
# NavaSync itself has no Python dependency.
"""Measure Basic Pitch: model size, load time, per-window latency, RSS, note accuracy."""
import csv, json, os, resource, sys, time
from collections import defaultdict

wav_dir = sys.argv[1]
import numpy as np

rss0 = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss
t0 = time.perf_counter()
import tensorflow as tf  # noqa
from basic_pitch import ICASSP_2022_MODEL_PATH
from basic_pitch.inference import predict, Model
import_s = time.perf_counter() - t0
rss_import = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss

tfl = os.path.join(os.path.dirname(str(ICASSP_2022_MODEL_PATH)), "nmp.tflite")
t0 = time.perf_counter()
model = Model(tfl)
load_s = time.perf_counter() - t0
rss_model = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss

# Raw per-window latency: the model consumes 2 s windows (43844 samples @ 22050 Hz).
interp = tf.lite.Interpreter(model_path=tfl, num_threads=1)
interp.allocate_tensors()
inp = interp.get_input_details()[0]
x = np.random.default_rng(1).standard_normal(inp["shape"]).astype(np.float32) * 0.1
for _ in range(3):
    interp.set_tensor(inp["index"], x); interp.invoke()
times = []
for _ in range(30):
    t = time.perf_counter(); interp.set_tensor(inp["index"], x); interp.invoke(); times.append(time.perf_counter() - t)
times.sort()

refs = defaultdict(list)
with open(os.path.join(wav_dir, "annotations.csv")) as f:
    for r in csv.DictReader(f):
        refs[r["wav"]].append((int(r["midi"]), float(r["onset_ms"]), float(r["offset_ms"])))

ref_n = det_n = matched = 0
onset_err = []
audio_s = proc_s = 0.0
per_set = defaultdict(lambda: [0, 0, 0])
for wav, notes in sorted(refs.items()):
    path = os.path.join(wav_dir, wav)
    t = time.perf_counter()
    _, _, events = predict(path, model, minimum_note_length=58, onset_threshold=0.5, frame_threshold=0.3)
    proc_s += time.perf_counter() - t
    audio_s += max(n[2] for n in notes) / 1000 + 0.3
    det = [(int(e[2]), e[0] * 1000, e[1] * 1000) for e in events]
    used = [False] * len(det)
    m = 0
    for midi, on, off in notes:
        best, err = -1, 1e9
        for k, (dm, don, _) in enumerate(det):
            if not used[k] and dm == midi and abs(don - on) <= 50 and abs(don - on) < err:
                best, err = k, abs(don - on)
        if best >= 0:
            used[best] = True; m += 1; onset_err.append(det[best][1] - on)
    key = wav.split("-")[0]
    per_set[key][0] += len(notes); per_set[key][1] += len(det); per_set[key][2] += m
    ref_n += len(notes); det_n += len(det); matched += m

out = {
    "basic_pitch_version": __import__("importlib.metadata").metadata.version("basic-pitch"),
    "tensorflow": tf.__version__,
    "model": "nmp.tflite",
    "model_bytes": os.path.getsize(tfl),
    "import_s": round(import_s, 3),
    "model_load_s": round(load_s, 3),
    "window_samples": int(inp["shape"][1]),
    "window_ms_audio": round(1000 * inp["shape"][1] / 22050, 1),
    "invoke_ms_median_1thread": round(1000 * times[len(times) // 2], 2),
    "invoke_ms_p90_1thread": round(1000 * times[int(len(times) * 0.9)], 2),
    "rss_kb_start": rss0, "rss_kb_after_import": rss_import, "rss_kb_after_model": rss_model,
    "rss_kb_peak": resource.getrusage(resource.RUSAGE_SELF).ru_maxrss,
    "files": len(refs), "audio_s": round(audio_s, 1), "predict_s_total": round(proc_s, 2),
    "real_time_factor": round(proc_s / audio_s, 4),
    "reference_notes": ref_n, "detected_notes": det_n, "matched": matched,
    "recall": round(matched / ref_n, 4), "precision": round(matched / det_n, 4) if det_n else None,
    "median_onset_error_ms": round(float(np.median(onset_err)), 1) if onset_err else None,
    "median_abs_onset_error_ms": round(float(np.median(np.abs(onset_err))), 1) if onset_err else None,
    "per_dataset": {k: {"reference": v[0], "detected": v[1], "matched": v[2]} for k, v in per_set.items()},
}
print(json.dumps(out, indent=2))
