# Step 23: Microphone pitch detection

The Pitch Detection Lab listens to the microphone and shows the detected note
live: name, Hz, MIDI, octave, cents, confidence and level, with a tuner. It
works without a score. Detection is monophonic and fully local. The pipeline
ends at **note events** (step 23.12); score following comes later.

Related documents:
- [`step23/pitch_benchmark_results.md`](step23/pitch_benchmark_results.md):
  generated benchmark report (+ `.json`);
- [`step23/basic_pitch_investigation.md`](step23/basic_pitch_investigation.md):
  Basic Pitch findings, kept experimental;
- [`step23/recorded_dataset.md`](step23/recorded_dataset.md): recorded-instrument
  dataset specification (not executed).

## Architecture

```
 microphone ─► CaptureBackend (worker thread) ─► bounded block queue ─► analysis thread
               AAudio (Android) / PulseAudio                             PitchDetector
               (Linux, WSLg)                                             ├─ DC removal, level, noise floor
                                                                         ├─ PitchAlgorithm (YIN | MPM)
                                                                         ├─ gating, octave fix, smoothing
                                                                         └─ NoteTracker ─► note events
 Dart (30 Hz poll) ◄── ns_pitch_* C ABI ◄── bounded result queues (frames 4096, events 1024)
 PitchLabController ─► Pitch Detection Lab UI (desktop / tablet / mobile)
```

| Layer | Location | Depends on |
|---|---|---|
| Audio core | `core/include/navasync/audio/`, `core/src/audio/` → static lib `navasync_audio` (`NavaSync::audio`) | C++20 standard library, Threads, `dlopen`. **No OpenCV, no OMR code.** |
| C ABI | `bindings/c_api/src/pitch_detector.cpp` (`ns_pitch_*` in `navasync_c.h`) | `navasync_audio` |
| Dart FFI | `app/lib/src/pitch/native_pitch.dart` | C ABI |
| Model / controller | `app/lib/src/pitch/` (`pitch_models`, `pitch_lab_controller`, `pitch_export`, `microphone_access`, `pitch_engine`) | the abstract `PitchEngine` interface (testable without native code) |
| UI | `app/lib/src/ui/pitch_lab/` | controller, existing design tokens (`NavaCard`, `StatusPill`, `FormFactor`, …) |
| Android permission | `MicrophoneAccess.kt`, MethodChannel `navasync/microphone` | Android SDK |

OMR recognition, rendering, the metronome and Follow Score are untouched.
The only shared code is `music_math`, which is consistent with the OMR's
`navasync::midiValue` (that equivalence is unit-tested).

### Capture (23.1)

- **Android:** AAudio, loaded with `dlopen("libaaudio.so")`, so API 24/25
  devices without AAudio report "capture unsupported" instead of failing to
  load. Settings:
  - input direction, mono, float with an I16 fallback;
  - `PERFORMANCE_MODE_LOW_LATENCY`;
  - input preset **UNPROCESSED** (no AGC/NS/AEC), falling back to
    VOICE_RECOGNITION, which is also unprocessed on most devices;
  - optional `setDeviceId` for microphone selection;
  - timestamps from `AAudioStream_getTimestamp(CLOCK_MONOTONIC)`;
  - `AAUDIO_ERROR_DISCONNECTED` is reported as *interrupted*.
- **Linux (and WSL2 through WSLg):** PulseAudio simple API (record, float32,
  mono) with `dlopen("libpulse-simple.so.0")`. Sources are enumerated with
  the async libpulse API, and `.monitor` sources are filtered out. PulseAudio
  applies no processing by default.
- **Windows, macOS and iOS:** no backend. The Lab reports capture as not
  supported on this platform. Submitted audio (tests, benchmark) works
  everywhere.
- **Format:** 44.1 or 48 kHz. Capture blocks are 5–40 ms (default 10 ms;
  480 samples at 48 kHz).
- **Threading:** a capture thread feeds a bounded queue holding at most 2 s
  of audio; when it is full, the oldest block is dropped and counted as an
  overrun, and capture never blocks. An analysis thread consumes the
  queue.
- **Clock:** monotonic timestamps anchor the frame times.
- **Lifecycle:**
  - Stop releases the device.
  - The app pausing or hiding (`AppLifecycleListener`) stops listening.
  - Leaving the Lab or disposing the controller stops it as well.
  - A disconnected stream reports *interrupted* together with its reason.

### Detector (23.2, 23.4)

| Stage | Behaviour |
|---|---|
| Framing | Window: `max(1024, nextPow2(2·(sr/min_freq + 3)))`, which is 2048 (42.7 ms) at 48 kHz with min 50 Hz, and 4096 for a 28 Hz minimum. Hop: window/4, at most 1024 (10.7 ms). Frame timestamp = window centre. |
| Conditioning | NaN and ±inf are replaced by 0 and counted. A one-pole DC blocker (10 Hz) is followed by window-mean removal. Clipping is flagged when at least 3 samples in the hop reach 0.985 or more. |
| Level and gating | RMS of the newest hop in dBFS. Below `silence_db` (−60) → **silence**. An adaptive noise floor is learned only from non-periodic frames (fast fall, slow rise). Below floor + `noise_margin_db` (8) → **noise**. |
| Algorithms (23.3) | **YIN**: FFT half-window difference, CMNDF, absolute threshold 0.15, parabolic interpolation; confidence = 1 − CMNDF. **MPM (McLeod)**: NSDF via FFT autocorrelation, key maxima, cutoff 0.90, parabolic interpolation; confidence = NSDF peak. Both use the `PitchAlgorithm` interface (`makePitchAlgorithm`) with an own radix-2 FFT. |
| Validation | Confidence < threshold (0.80) or frequency outside [min, max] → **low confidence**, unvoiced. No note is ever reported without a periodicity estimate above the threshold. |
| Octave/harmonic mitigation | A single-frame jump of ±12 or ±24 semitones (within 0.6 semitone) is folded back. If the jump persists for a second frame it is accepted as real. |
| Smoothing | Median over `smoothing_frames` (3) frames, in MIDI space. |
| Stability | **stable** when the last `stability_frames` (3) are within `stability_cents` (25) of each other; otherwise **unstable**. |
| Music math | `frequencyToMidi`, nearest note, cents, octave (floor division, so MIDI 0 = C−1), sharps or flats, A4 configurable 400–480 Hz. |

Every frame carries: frequency (smoothed and raw), MIDI, note name, octave,
cents, confidence, level, peak, noise floor, timestamp, voiced, status,
clipped, octave-corrected, processing ms, estimated latency ms and algorithm.

**Estimated latency** is measured on the device: the time from the capture
timestamp of the frame's window centre to the end of its analysis. It
includes capture buffering, queueing and processing. It does **not** include
UI polling (up to 33 ms) or display; the Lab labels it "Est. latency".

### Note events (23.7, 23.12)

The `NoteTracker` turns frames into events:

| Phase | Rule |
|---|---|
| Onset | A pitch held for `min_note_ms` (45 ms → 5 frames). |
| Hysteresis | ±0.70 semitone, so vibrato does not split notes. |
| Offset | After `release_ms` (70 ms) without a voiced frame. |
| Legato | A new pitch held for `min_note_ms` closes the previous note. |

Repeated notes (experimental) use the re-attack rule: a level rise of at
least `reattack_db` (9 dB) over the valley inside the sounding note, which
must also hold for `min_note_ms`. A level jump at a legato change to a louder
note is therefore not taken as a repetition.

Each event has an id, MIDI, name, octave, onset, offset, duration, average
frequency, confidence and cents, a pitch-stability standard deviation, peak
level, frame count, a re-attack flag, and an open flag (for the current
note). Frames and events are separate queues and separate exports.

## C ABI (23.10)

`NS_ABI_VERSION` 12 → **13** (additive; Dart checks it in
`kExpectedAbiVersion`).

The structs below are plain C, so Dart checks their layout at startup through
`NativePitchDetector.layoutOk`:

| Struct | Size |
|---|---:|
| `ns_pitch_config` | 120 bytes |
| `ns_pitch_frame` | 128 bytes |
| `ns_pitch_note_event` | 104 bytes |
| `ns_pitch_state` | 152 bytes |

The functions, by group:

| Group | Functions |
|---|---|
| Lifecycle | `ns_pitch_default_config`, `create`, `destroy` |
| Configuration | `configure`, `get_config`, `set_input_device` |
| Catalogues | `capture_supported`, `input_devices_json`, `algorithms_json` |
| Capture | `start`, `stop`, `reset` |
| Offline input (tests, benchmark) | `submit`, `finish` |
| Results | `read_frames`, `read_events`, `current_note`, `read_waveform` |
| Status | `get_state`, `diagnostics_json` |
| Music math | `describe_frequency` |

Behaviour of the API:
- Handles are validated against a registry, and every entry point catches
  exceptions.
- Errors come from `ns_last_error()`.
- `configure` while listening keeps the capture rate and rolls back on
  failure. It always starts a new analysis session: the queues are cleared
  and frame indices restart at 0.
- `submit` while listening returns `NS_ERR_STATE`.

## Pitch Detection Lab (23.5, 23.6)

Entry points (no score needed):
- Tools menu → **Pitch Detection Lab**;
- the toolbar `graphic_eq` button;
- the home Practice section card;
- the Practice tab header link.

| Area | Simple (default) | Advanced |
|---|---|---|
| Large note, Hz, cents | yes | yes |
| Tuner −50…+50 cents (green ≤ ±5, orange ≤ ±20, red beyond, gray without a reliable note) with *In Tune / Too Sharp / Too Flat / Listening / No Signal / Low Confidence* | yes | yes |
| MIDI, octave, confidence, level meter | compact | yes |
| Algorithm selector (YIN, MPM), microphone selector | in Settings | inline |
| Waveform, pitch history chart (cents-coloured), note event list | history only | yes |
| Processing time, estimated latency, capture buffering, overruns, window/hop, diagnostics table | — | yes |

Behaviour:
- A *microphone active* pill (red dot) is shown whenever capture runs.
- Start/Stop goes through the permission flow. *Denied* offers Retry;
  *permanently denied* offers Open Settings.
- Reset History, Export (JSON diagnostics, frames CSV, notes CSV) and
  Settings (dialog, or a bottom sheet on mobile) are available.
- The last note is held, grayed, for 350 ms after the sound stops, so it can
  be read.
- History holds at most 6000 frames and 2000 events.

Settings, persisted in `shared_preferences` (`navasync.pitchlab.v1`, never
audio):
- algorithm, sample rate, capture block, frequency range preset;
- reference A4, sharps or flats;
- confidence threshold, silence threshold, smoothing;
- tuner tolerances, unprocessed input, waveform on mobile.

Layouts are chosen with `FormFactor`:

| Form factor | Width | Layout |
|---|---|---|
| Mobile | < 600 | single column, bottom Start bar |
| Tablet | 600 to < 1200 | two columns |
| Desktop | ≥ 1200 | three columns |

Light and dark themes use the existing `NavaColors` tokens; all text is in
English. No value is ever simulated: until listening starts the Lab shows
"Press Start Listening" and dashes.

## Privacy

- Audio is processed only in memory, on the device. There are no network
  calls and no internet requirement.
- Capture starts only on **Start Listening**; the system permission is
  requested at that moment, not at app launch.
- The microphone-active indicator is visible during capture. Stop, leaving
  the Lab, or the app going to the background releases the device.
- Raw audio is never written: exports contain frames and events only, and
  persistence stores settings only. The waveform view reads the current
  analysis window (about 43 ms) from RAM.
- Automated tests never open the microphone. The live C API test runs only
  with `NAVASYNC_TEST_MICROPHONE=1`.

## Tests (23.8)

| Suite | Count | What |
|---|---:|---|
| `navasync_unit_tests` (Audio*, AlgorithmFrames*, DetectorSignals*) | 46 | music math (incl. OMR consistency), config validation, YIN/MPM × 44.1/48 kHz over C2–C7 within 5 cents, the step's note table, harmonics, weak fundamental, amplitudes −40…−3 dBFS, ±cents, silence, white noise, tone in noise, clipping, vibrato, glide, chunk-size invariance, sample rates 16–96 kHz, **low register** (B0 30.87 Hz, E1 41.2 Hz, A1 55 Hz with min 28 Hz), NaN/empty input, monotonic timestamps, octave-jump suppression, statuses, 5-minute continuous processing, note onsets/offsets, legato scale, repeated notes, re-attack, interruption, open-note flush |
| `navasync_capi_tests` (PitchCApi.*) | 11 (1 opt-in) | struct sizes/offsets vs ABI, defaults and validation, invalid handles, detection through the C API with both algorithms, current note, waveform, reset, diagnostics, bounded queues, concurrent polling with live reconfiguration, 200 create/destroy cycles, catalogue JSON, stop without start, restart after failure |
| `app/test/pitch_lab_models_test.dart` | 10 | tuner zones and messages, settings round trip and sanitising, enum codes vs ABI, JSON/CSV export (no audio), file names, summary |
| `app/test/pitch_lab_controller_test.dart` | 10 | permission granted, denied and permanently denied; unsupported/open failure; polling, hold and silence; bounded history and reset; interruption; background stop; settings validation and device choice; export; persistence |
| `app/test/pitch_native_ffi_test.dart` | 3 | struct layout, real engine through FFI (Bb3/C5 with flats, both algorithms, events, state, waveform, diagnostics, reset), invalid settings |

## Benchmark (23.9)

`build/default/tests/navasync-pitch-benchmark` (source:
`tests/tools/pitch_benchmark.cpp`) is reproducible: datasets are generated
from fixed seeds and every number is measured by the run.

```sh
build/default/tests/navasync-pitch-benchmark --out docs/step23/pitch_benchmark_results.md \
    --json docs/step23/pitch_benchmark_results.json      # full run, ~4 min incl. 2 × 30 min offline soak
build/default/tests/navasync-pitch-benchmark --quick --soak-minutes 1   # ~10 s smoke run
build/default/tests/navasync-pitch-benchmark --dataset manifest.csv     # annotated recordings
build/default/tests/navasync-pitch-benchmark --write-wav DIR            # export audio for other systems
```

The methodology is written into the report. Results from 2026-12-20 on an
i7-8565U under WSL2 (desktop only):

| Metric | YIN | MPM |
|---|---:|---:|
| Correct-note frames, harmonic tones C2–C7 | 100 % | 100 % |
| Median / P95 abs cents, harmonic tones | 0.03 / 0.89 | 0.01 / 0.80 |
| Correct-note frames, SNR 10 dB | 99.73 % | 100 % |
| P95 abs cents, SNR 10 dB | **34.45** | 6.65 |
| Mean abs cents vs instantaneous pitch, ±30-cent vibrato | 12.10 | 6.88 |
| Octave errors, melodies | 0.05 % | 0.02 % |
| False positives (silence, noise up to −6 dBFS, rumble) | 0 of 2320 | 0 of 2320 |
| Note recall / precision, melodies (288 notes) | 100 % / 100 % | 100 % / 100 % |
| Median / P95 absolute onset error, melodies | 20.0 / 38.5 ms | 12.0 / 28.1 ms |
| Median / P95 detection latency (onset → first correct frame) | 41.6 / 60.2 ms | 29.9 / 49.9 ms |
| Real-time factor (1 thread) | 0.024 | 0.034 |
| Mean / P99 frame | 0.28 / 0.51 ms | 0.40 / 0.66 ms |
| 30 min continuous: memory growth | none | none |

Weak points, shown as measured:
- YIN's tail at 10 dB SNR (P95 34 cents);
- vibrato smearing: the median filter and the 43 ms window lag the pitch
  curve;
- 2–3 % of frames missed inside repeated notes (the dips);
- YIN onsets about 20 ms late.

MPM is better on every accuracy metric and costs about 45 % more CPU, which
is still about 3 % of one desktop core. **YIN stays the default** because the
step asks for it. Switching the default to MPM is a recommended follow-up,
once both have been measured on a device.

Not measured: the end-to-end latency (microphone → screen) and the cost on
the Samsung A21. Those need the device.

## Android (23.11)

- **Permissions:** `RECORD_AUDIO` is declared, with
  `uses-feature android.hardware.microphone required=false`, so devices
  without a microphone can still install. The runtime request is made on
  Start through `MicrophoneAccess.kt`. Permanent denial is detected with
  `shouldShowRequestPermissionRationale` plus an "asked before" flag.
- **Engine:** the arm64-v8a build succeeds (NDK 28.2). It exports the 21
  `ns_pitch_*` functions, has no hard dependency on `libaaudio.so` and does
  not re-export `_Unwind_*` symbols.
- **Microphone list:** `AudioManager.getDevices(GET_DEVICES_INPUTS)` feeds the
  device ids passed to AAudio's `setDeviceId`.
- **Not done:** no APK was built, installed or run. Nothing has been verified
  on the Samsung A21 (see the manual guide).

### Build and install (not executed in this step)

```sh
cd app
flutter build apk --release --target-platform android-arm64   # Gradle runs tools/build_android_native.sh
adb install -r build/app/outputs/flutter-apk/app-release.apk
adb logcat | grep -iE "navasync|aaudio"                      # while testing
```

### WSL2 limits

- The only input is WSLg's PulseAudio **"RDP Source"**
  (`PULSE_SERVER=unix:/mnt/wslg/PulseServer`). Windows must allow microphone
  access for the WSL host.
- It is a single, resampled, remoted device, so microphone selection is
  limited to it and latency is noticeably higher than native Linux; the Lab
  shows a note about this.
- Android devices are not reachable from WSL2 USB without `usbipd`. Use
  `adb` from Windows or `adb connect` over Wi-Fi.

## Manual test guide

Desktop (Linux or WSL2):
1. Open the Tools menu, then **Pitch Detection Lab**. The Lab opens without
   a score and shows "Press Start Listening"; no microphone pill is visible.
2. Press **Start Listening**. The red *Microphone active* pill appears.
   - Silence shows *No Signal*.
   - Speaking or room noise shows *Listening* or *Low Confidence*, never a
     colored note.
3. Play or sing A4 (440 Hz; a phone tuner app can serve as the source).
   - The note shows A4, about 440 Hz, MIDI 69, octave 4.
   - The tuner turns green and reads *In Tune*.
   - Bending sharp gives *Too Sharp* (orange, then red); flat gives
     *Too Flat*.
4. Switch between **YIN** and **MPM** while listening. Readings continue
   without errors.
5. In Settings:
   - set A4 to 442: 440 Hz now reads about −8 cents;
   - enable flats: A#4 becomes Bb4;
   - change the sample rate: the Lab asks you to restart listening.
6. Advanced mode: the waveform, history, note events (play a short scale)
   and diagnostics are filled; overruns stay at 0.
7. Export the JSON, frames CSV and notes CSV and open the files. They contain
   no audio samples.
8. Press **Stop**. The pill disappears and the microphone is released
   (`pactl list source-outputs` shows nothing).
9. Unplug a USB microphone while listening: the Lab shows the interruption
   with its reason.
10. Check that Read, Edit, Annotate, Metronome and Follow Score work as
    before.

Android (Samsung A21):
1. Install the APK and open the Lab.
2. Start Listening and deny: an explanation appears, with Retry.
3. Deny with "Don't ask again": the Lab offers **Open Settings**. Grant the
   permission there, return, and Start works.
4. The Android microphone indicator appears only while listening.
5. Go home while listening: listening stops. Lock the screen: listening stops.
6. Phone call or alarm: the Lab shows interrupted or stopped, and it can be
   restarted.
7. Rotate the device, and check light and dark themes. The mobile layout
   keeps Start reachable.
8. With a wired or Bluetooth headset, pick it in the microphone selector.
9. Compare **Est. latency** and the CPU readout with the desktop. Play a
   piano or guitar A2–A5 and note the cents stability.

## Limitations

- Monophonic only: chords produce the strongest periodicity or *Low
  Confidence*.
- No backend for Windows, macOS or iOS (the core is portable; the backends
  are missing).
- The 50 Hz default minimum means notes below G1 need the *Bass (B0–G4)*
  range preset (28 Hz; window 4096, more latency).
- Repeated-note detection without silence relies on a level heuristic and is
  experimental.
- Latency is estimated from capture timestamps; display latency is not
  included.
- The UI polls at 30 Hz.
- No recorded-instrument evaluation yet.
- Basic Pitch is not integrated.

## Risks

| Risk | Mitigation |
|---|---|
| UNPROCESSED preset unsupported or ignored by the A21's HAL (AGC/NS active) | fallback preset; record the input path in diagnostics; verify on the device |
| AAudio latency or power on low-end devices | low-latency mode with a 10 ms block; bounded queues count overruns; measure on the A21 |
| Strong overtones (low piano, reeds) cause octave errors | octave-jump suppression; MPM is available; covered by the recorded dataset |
| WSLg audio quality skews desktop impressions | documented; use native Linux or a device for evaluation |
| ABI drift between Dart and C | ABI version 13 check plus struct size checks at startup |

## Next steps

1. Run the manual Android guide on the Samsung A21, and record latency and
   CPU in this document.
2. Build the recorded dataset (`step23/recorded_dataset.md`) and evaluate.
   Then decide whether MPM should become the default.
3. Add capture backends for Windows (WASAPI) and macOS/iOS (AVAudioEngine).
4. Step 24 can consume note events (id, onset, offset, MIDI, confidence)
   for score following. Basic Pitch is a candidate for an offline polyphonic
   transcription feature.
