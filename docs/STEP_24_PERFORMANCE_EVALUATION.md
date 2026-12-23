# Step 24: Real-Time Performance Evaluation

> **Changed by step 24.5** (`STEP_24_5_EVALUATION_CRITERIA.md`): Pitch, Timing
> and Duration can be selected independently and Duration is off by default.
> Intonation is reported but no longer counts in the overall score. Sections
> 5 (scoring) and 7 (colours) below are updated; the test and benchmark
> results are those of step 24, with every criterion on.

Status: implemented and automatically tested on desktop (Linux/WSL2). It has
**not** been manually verified with a real instrument or on an Android
device, and is **not** production-ready until the manual guide below has
been run on the target devices.

Branch: `feature/24-realtime-performance-evaluation` (branch handling,
commits and merges are the user's; no Git command was run in this step).

## 1. What it does

A monophonic performance, played into the microphone along with the
metronome, is evaluated against the Digital Score as it is played:

```
microphone ──► step 23 capture ──► step 23 PitchDetector (YIN/MPM) ──► NoteTracker
                                                    │ PitchTap (same thread, under the detector mutex)
metronome worker ──► clock ring (steady ns, heard quarters, state) ─┐
                                                    ▼               ▼
                                   ns_practice ─► PerformanceEvaluator (C++20)
                                                    │  provisional → final verdicts, revisions
                                                    ▼
                    Dart PerformanceController (25 ms poll) ──► score overlay, panel, report
```

- **One microphone, one detector.** The session attaches to the existing
  step 23 `ns_pitch_detector` through a tap. There is no second capture or
  detection system. A process-wide guard refuses a second microphone
  session (for example the Pitch Detection Lab while evaluating).
- **One time base.** Detector frames carry steady-clock times from the
  capture callback (step 23 `monotonicNs`). Metronome clock samples carry
  steady-clock times of what is heard (scheduled click times, not worker
  wake-ups). Session time is steady ms since `ns_practice_start`. Widget
  receive time is never used as the musical onset.
- **Latency.** Detected times are shifted by the user calibration plus the
  detector's measured onset bias (YIN 20 ms, MPM 8 ms, from the step 23
  benchmark).
- **Offline.** Everything runs locally. Nothing is uploaded and no audio is
  stored (see Privacy).

## 2. Code map

| Layer | Files |
|---|---|
| C++ evaluator | `core/include/navasync/practice/{practice_types,performance_evaluator}.hpp`, `core/src/practice/performance_evaluator.cpp` (library `navasync_practice`, no OpenCV) |
| Detector additions | `core/src/audio/pitch_detector.cpp`: `streamMsAt`, octave evidence, re-articulation after a silent gap |
| C ABI 14 | `bindings/c_api/include/navasync/navasync_c.h` (`ns_practice_*`), `bindings/c_api/src/practice.cpp`, `practice_link.hpp`, `metronome_clock.hpp`; tap and microphone guard in `pitch_detector.cpp`; clock ring in `metronome.cpp` |
| Dart | `app/lib/src/practice/` (`practice_models`, `practice_timeline`, `practice_engine`, `native_practice`, `performance_controller`) |
| UI | `app/lib/src/ui/practice/performance_overlay.dart`, `performance_panel.dart`; toolbar button `tb-performance`; Practice bar button `practice-evaluate`; panel in `workspace.dart` / `touch_workspace.dart` |
| Tests | `tests/unit/test_practice_evaluation.cpp`, `tests/unit/test_practice_audio.cpp`, `tests/capi/test_practice.cpp`, `tests/support/practice_sim.hpp`; `app/test/practice_{models,timeline,native_ffi}_test.dart`, `app/test/performance_controller_test.dart` |
| Benchmark | `tests/tools/practice_benchmark.cpp` → `docs/step24/practice_benchmark_results.{md,json}` |

`AppState.setMode` and `canEditMusic` refuse correction and music edits
while a session is active (`evaluationLocked`). Reading, annotating and
navigating remain available. The overlay is a separate paint layer. It never
changes the notation, OMR results, annotations or MusicXML.

## 3. Expected timeline (24.1)

Built from the Follow Score timeline (`ScoreTimeline.build`, the same one
the metronome follows), so onsets, measure starts and tempo agree with the
cursor.

- **One line.** One staff and one voice are evaluated. Automatic: the staff
  and voice with the most pitched notes. Both can be chosen in the settings.
- **Never invented.** These notes are kept on the timeline (so time is
  never compressed) but are *not evaluated*, with a reason:

  | Case | Shown as |
  |---|---|
  | Pitch unknown, unresolved or uncertain and not verified by the user | "pitch not recognised", "pitch uncertain" |
  | Chord (several pitches at one onset) | "chord (polyphony is not evaluated)" |
  | Measure with only estimated timing (Strict) | Strict exclusion |
  | Estimated duration (Strict) | Strict exclusion |

- **Strict / Flexible.** Strict evaluates only measures with recognised
  timing. Flexible (the default) excludes unreliable events one by one. An
  OMR error is never penalised.
- **Transposing instruments.** Written pitch is kept. The sounding pitch is
  used for detection (semitones): B♭ −2, B♭ tenor/bass clarinet −14,
  E♭ alto −9, E♭ baritone −21, F −7, A −3, and octave instruments ±12.
- **Ties are not recognised by OMR.** Consecutive identical pitches are
  flagged as tie-or-repeat: one sustained sound satisfies the first and makes
  the second uncertain, never missed.
- **Pulse.** Simple meters use the denominator. Compound /8 meters with
  compound pulse use the dotted quarter, as the metronome does. ms per
  quarter = 60000 / (BPM × pulse in quarters).

## 4. Practice modes (24.3)

- **Guided** (default, mandatory). Uses the Follow Score metronome: BPM,
  count-in, audible or visual-only beats, and the cursor and expected-note
  highlight. The cursor advances whatever is played, and a missed or wrong
  note never stops it.
- **Free** (experimental). Same session flow, but alignment ignores timing:
  monotone, by pitch. Rhythm is not scored and duration has no weight.

## 5. Evaluation rules

### Alignment (24.5)
- Monotone dynamic programming over expected notes and detected notes.
  Costs come from pitch distance (a large extra cost beyond the significant
  limit) and timing error.
- One detection satisfies at most one expected note.
- A new attack is a new note: re-articulation after ≥ 2 silent frames, or
  a pitch change.
- Verdicts are *provisional* while the note can still change and become
  *final* once it is behind the cursor by its search window. A provisional
  verdict is drawn with a lighter outline. Every change carries a revision,
  so the UI never re-reads or flickers.

### Score-aware detection (24.4)
- Four representations are kept separate: raw, context-assisted, expected
  and final.
- The expected note can only resolve an octave/harmonic ambiguity, and only
  with acoustic evidence from the detector:
  - ≥ 3 frames;
  - the alternative's periodicity is close to the best;
  - residual thresholds (see `performance_evaluator.cpp`).
- It never changes a pitch class and never forces the expected pitch.
- The benchmark compares both modes on the same takes (section 10).

### Intonation (24.6)
- Cents relative to A4 (configurable 400–480 Hz).
- The mean deviation uses a 10 % trimmed mean, so vibrato averages out. The
  spread is reported, not penalised.
- Classes: excellent ≤ 10, good ≤ 20, needs improvement ≤ 35, poor
  otherwise (Intermediate preset).
- Intonation is judged only on correct pitches.

### Timing (24.7)
- tolerance = clamp(15 % of the local beat, 40 ms, 140 ms) (Intermediate).
- Significantly early or late: beyond 2.5 × tolerance.
- Classes: on time, early, late, significantly early, significantly late,
  missed, uncertain.
- Latency calibration is in the settings ("Latency compensation").
- Short detections at metronome click positions are ignored and counted,
  never extra notes. Headphones are still recommended.

### Duration (24.8)
- |detected − expected| ≤ max(20 % × expected, 70 ms) is correct; otherwise
  too short or too long.
- Uncertain when the offset is unreliable: a tie or repeat of the same
  pitch, a signal loss, or the end of the take.

### Presets (24.11)
Presets change tolerances only. Mode, range, tuning, latency, algorithm and
transposition stay as they are.

| Preset | timing (beat, min, max) | intonation classes (c) | duration |
|---|---|---|---|
| Beginner | 25 %, 70, 220 ms | 15 / 30 / 50 | ±35 % |
| Intermediate (default) | 15 %, 40, 140 ms | 10 / 20 / 35 | ±20 % |
| Advanced | 10 %, 25, 90 ms | 5 / 12 / 25 | ±12 % |

### Scoring (24.13)
- **Weights:** pitch 40, rhythm 30, duration 10, normalised over the enabled
  criteria. Intonation has weight 0 (it was 20 before step 24.5).
- **Metric availability:** a metric needs ≥ 3 measured notes. Unavailable
  metrics are not counted as zero: their weight is redistributed
  proportionally, and the effective weights are reported.
- **Extra-note penalty:** min(15, 50 × extras / max(1, played + extras))
  points.
- **Insufficient data** (overall not shown) when any of these holds:
  - the pitch metric is unavailable;
  - fewer than 4 notes were evaluated;
  - coverage (evaluated / expected) is below 50 %.
- Coverage is always reported.

## 6. Lifecycle (24.12)

Idle → Preparing → Count-in → Listening ⇄ Paused → Completed / Stopped → Report

| Situation | Behaviour |
|---|---|
| Permission denied | Error with guidance; no capture opened |
| Microphone unavailable or in use (Pitch Lab) | Error; resources released |
| Capture interruption (device lost) | Session stopped with a notice; results so far kept |
| App backgrounded or window hidden | Session stopped, microphone released (`AppLifecycleListener`) |
| Score regenerated or replaced | Session stopped ("score changed"); an outdated score cannot start |
| Duplicate start | Ignored: one session, one microphone |
| Edits during a session | Correction mode and music edits are refused |
| End of range | Completed: capture stopped, report opened |

The microphone indicator ("Microphone on", red) is shown whenever capture
runs. On Android the system privacy indicator also shows.

## 7. UI (24.9, 24.10, 24.15)

### Entry
- Desktop: toolbar button **Performance Evaluation** (insights icon), after
  the metronome controls.
- Touch: the same icon in the Practice bar.

### Panel, Simple (default)
- Start / Pause / Resume / Stop / Restart.
- Mode, BPM, settings, overlay toggle, Report.
- Live: expected note, heard note, measure, progress, microphone state.

### Panel, Advanced
Adds a collapsible details area:
- the selected or last note: Hz, cents, spread, timing error, duration,
  confidences, score-context correction, reason;
- the four accuracies, counts and coverage;
- feedback and evaluation latency, capture latency;
- frames, notes, ignored clicks, overruns, staff and voice.

On phones the details open in a bottom sheet, so the score stays first.

### Score colours, with an icon each, not colour alone

| Colour | Meaning |
|---|---|
| Blue | Current note |
| Green | Correct |
| Red | Wrong note or octave |
| Orange | Timing or duration |
| Purple dot | Intonation (additional information) |
| Gray | Missed |
| Neutral | Not evaluated |

- A note with several problems shows small dots for the others.
- Light and dark theme variants are used.

### Report
- Overall (or "Insufficient data"), the four metrics with effective
  weights, counts and coverage.
- Deterministic recommendations.
- Measures with problems. Tapping one shows it on the score.
- Actions: Retry entire, Retry passage, Practice difficult measures,
  Return to score, Export JSON, Export CSV (system save dialog; Android
  "Save to").

## 8. Privacy

- Audio is processed in memory. Raw audio is never written, uploaded or
  exported.
- No network access.
- Capture starts only on Start, after the permission request, and stops on
  Stop, completion, error, backgrounding or dispose.
- Exports contain only note-level results, and only on an explicit Export.
- Settings are saved locally (`navasync.performance.v1`).

## 9. Automatic tests (this step)

| Suite | Result |
|---|---|
| Native ctest (`build/default`, -Werror), all suites | 735 / 735 passed |
| Practice unit tests: timeline, alignment, verdicts, scoring, clock, score-aware rules | included above |
| Synthetic-PCM audio tests: exact, noise, vibrato, levels, deliberate errors, latency calibration, octave resolution, cost | included above |
| C API: ABI and sizes, submitted performance, silence and restart, destroy while attached, real metronome clock | included above |
| ASan: practice, pitch and metronome tests | clean: 64 unit + 19 C API passed, no sanitizer reports (live-microphone test skipped, opt-in) |
| Dart, pure: `practice_models`, `practice_timeline`, `performance_controller` (fake backend and clock) | all passed |
| Dart FFI: `practice_native_ffi_test` (real library, submitted audio) | passed |
| `flutter analyze` | no new issues; 1 pre-existing error in `test/widget_test.dart` (`MyApp`) |
| Android arm64 native build (NDK 28.2) | succeeds; 17 `ns_practice_*` exports, no `_Unwind_*` re-export, no hard `libaaudio` dependency |

Not run, as the step requires: widget tests, app tests, end-to-end tests, the
application itself, and anything on a device.

## 10. Performance (24.17)

Synthetic results, measured on 2026-12-20 on an i7-8565U under WSL2. The full
tables and the method are in `docs/step24/practice_benchmark_results.md`.

| Target | Result | Status |
|---|---|---|
| Synthetic accuracy ≥ 99 % | 2304 notes, 15 conditions: pitch 100 %, timing 100 %, duration 99.91 % | met (synthetic) |
| Evaluation p95 < 20 ms | 0.010 ms per update (max 0.49 ms) | met |
| Provisional feedback < 150 ms end to end | true onset to first verdict: p95 87.5 ms, max 106.7 ms (stream time) | met in stream time only, see below |
| 30 minutes without crashes | 3600 notes streamed: 100 % correct, RSS flat at 22.2 MB, update max 1.48 ms | met (simulated, not real time) |

Not included in the latency figure:
- capture buffering (step 23 measured about 20–40 ms on WSLg PulseAudio,
  unknown on Android);
- the 25 ms Dart poll;
- one frame of rendering.

On a device the end-to-end figure is therefore roughly 130–190 ms. It has
**not** been measured with a real microphone. At 20 dB SNR, duration accuracy
drops to 94.8 %. Deliberately sharp notes (40 c) are recognised 88 % of the
time.

## 11. Limitations and unsupported cases

### Unsupported
- Polyphony and chords.
- More than one staff or voice at a time.
- Ties, repeats, voltas, D.C./D.S. and tempo changes: OMR does not recognise
  them, so evaluation follows the written order at one tempo.
- Grace notes.
- Unpitched percussion.

### Experimental
- Free mode.

### Not verified
- Real instruments, real rooms, and the metronome click leaking into the
  microphone (only synthetic clicks were tested).
- Bluetooth latency.
- Android devices.

### Known limits
- Latency must be calibrated by hand: the value is entered, there is no
  automatic calibration.
- The first note after a long rest may be judged slightly late on noisy
  input.

## 12. Manual test guide (not yet executed)

Prerequisites:
- a short, recognised single-line score, ideally with a rest, a repeated
  note, one ambiguous pitch and two pages;
- a melodic instrument or voice;
- headphones for the metronome.

### Desktop (Linux or WSL2 with WSLg; Windows must allow microphone access)
1. Open the score and generate the Digital Score. The toolbar shows the
   Performance Evaluation button next to the metronome controls.
2. Click it. The panel opens in Simple view with Guided mode, the current
   BPM and phase "Idle". The microphone is **off**.
3. Press Start. Phase "Preparing", then "Count-in". The microphone
   indicator turns on and the cursor waits for the count-in.
4. Play the passage correctly. Each note turns green, first with a lighter
   outline (provisional), then solid (final). No colours flicker back and
   forth.
5. Play one wrong note. It turns red, and the cursor keeps going.
6. Skip one note. It turns gray (missed) once the cursor has passed it, and
   the following notes are still matched correctly.
7. Play a note clearly late, then one clearly early. They turn orange, and
   the tooltip or details show "late" or "early" in ms.
8. Play a note about 40 cents sharp. It turns purple (intonation).
9. Play with wide vibrato around the correct pitch. It stays green.
10. Play an extra short note during a rest. The report lists an extra note,
    and the score is unchanged.
11. Pause, wait, then Resume. The cursor and the evaluation continue from the
    same place, and nothing is evaluated while paused.
12. Stop. The microphone indicator turns off at once, and the report opens.
13. Check the report:
    - the overall score (or "Insufficient data" for a very short take);
    - the four metrics with effective weights;
    - coverage, measures with problems and recommendations.
14. Use Export JSON and Export CSV. Each file contains note results and no
    audio.
15. Use Practice difficult measures and Retry passage. Only those measures
    are evaluated, and the cursor starts at the first of them.
16. Open Settings and choose Beginner, then Advanced. Only the tolerances
    change. Enter a latency compensation and confirm that late or early
    verdicts shift accordingly.
17. Set a B♭ instrument, then play written C (sounding B♭). It is judged
    correct.
18. Turn Strict on with a score that has an estimated-duration or uncertain
    measure. Those notes are "Not evaluated" (neutral), never red.
19. Open the Pitch Detection Lab during a session and press Listen. It is
    refused (microphone in use), and the session continues.
20. During a session, try correction mode or a music edit. Both are refused.
    Read and Annotate still work, and nothing in the notation or annotations
    changes.
21. Toggle the overlay. The colours disappear and reappear, and the score
    itself is untouched. Check both light and dark themes.
22. Turn on Advanced view. Check the selected note's Hz, cents, timing error
    and confidence, plus the latency and diagnostics rows.
23. Deny microphone access (system settings), or unplug the device during a
    session. A clear message appears, and the session stops cleanly.

### Android (Samsung A21 or similar)
24. Install the APK (below). Open a score and switch to Practice. The
    Practice bar shows the evaluation icon. Start, and grant the microphone
    permission. Confirm:
    - the Android privacy indicator appears only while listening;
    - steps 3–12 work with touch;
    - on a phone, the details open in a bottom sheet with the score visible.
25. During a session, press Home, or lock the screen. The session stops and
    the indicator disappears. Return to the app: the results so far are
    shown and Start works again. Rotate the device during a session: nothing
    crashes and the overlay stays aligned.

Record for each platform:
- the measured latency setting that gives "on time" for steady playing;
- false wrong or missed notes;
- whether metronome clicks were heard by the microphone.

## 13. Android build and install (not executed in this step)

```sh
cd /home/vahid/NavaSync
tools/build_android_native.sh --abi arm64-v8a          # engine only (this step ran this)
cd app
flutter build apk --release --target-platform android-arm64   # Gradle also runs the native build
adb install -r build/app/outputs/flutter-apk/app-release.apk
adb logcat | grep -iE "navasync|aaudio"                  # while testing
```

From WSL2, use `adb` from Windows, or `adb connect <phone-ip>:5555` over
Wi-Fi; USB needs `usbipd`. Before a Linux desktop release, rebuild with
`tools/build_linux_release.sh`. It uses `--no-tree-shake-icons`, so the new
icons of this step have glyphs (see `test/bundle_icons_test.dart`).

## 14. Bug fix: timeline, missing feedback, stuck cursor

### Root causes found

| Symptom | Cause |
|---|---|
| Cursor stuck around measure 6 ("Listening", expected D5, nothing detected) and no feedback after it | The native evaluation time advanced only when audio blocks were delivered (`onPitchResults`); metronome positions were read only in the detector callback; `ns_practice_update` re-evaluated at that stale time. When capture stalled or delivered late, evaluation froze while the metronome and Follow Score kept going. At the end, notes after the freeze were marked "not reached": results were silently lost. |
| Missing feedback in the first measures | Same mechanism. In addition, the first note could not be located in time when the count-in ended between two clock samples (no "time of q = 0"), and a note still sounding at the end was never judged. |
| Follow Score 60 BPM / measure 1 vs Performance 65 BPM / measure 6 | The tempo trainer (60 → +5 every 4 measures) stayed active during sessions, and every metronome control (Play/Stop/Restart, measure ±, start position, start at note, mode switch) could change or restart the shared metronome behind the session. The evaluation timeline kept its start tempo and the panel did not listen to the metronome. |
| Recognition indicators confused with verdicts | The recognition provisional colour (`#E65100`) and the uncertain-measure colour (`#C62828`) are the same values as the performance orange and red. |

### Changes

- **One live session clock (native).** With a metronome attached, `ns_practice_update` evaluates at the steady-clock session time minus a grace for capture latency (1.5 × the measured audio lag + 150 ms, 250–1500 ms), not at the time of the last audio. Audio not delivered by then is recorded as a microphone signal loss: those notes become *uncertain* ("microphone signal lost"), never missed. Late audio of a lost stretch is not reported as extra notes. Expected durations and timing tolerances follow the tempo measured from the metronome samples, so a BPM change during a session is followed.
- **Transport ownership (Dart).** A session claims the metronome (`MetronomeController.claim`). While it does, pause, resume and stop are routed to the session (stopping ends the evaluation consistently). Seek, restart, mode switch and start position are refused with a message. The tempo trainer, timed practice and repeat are suspended in the engine configuration only; the user's settings are unchanged and restored on release. BPM changes remain allowed and update metronome, Follow Score, evaluation and panel together. Follow Score shows "Performance Evaluation · Measure N".
- **Never wait indefinitely.** A watchdog reports missing audio (cursor continues, notes uncertain) and stops the session with a message if the score clock itself stops advancing.
- **Finalisation.** A note still sounding at the end is judged. The first note is located even when the count-in ends between clock samples. Every note gets a final status; none are discarded.
- **Mapping.** `ExpectedNote.key` = `FollowEvent.key` = `"page|id"`, the same key as the rendered note boxes and the follow cursor. The current note, measure and page use the same half-open intervals as the follow cursor. Practice measures carry their system number.
- **Overlays.** Recognition marks and performance feedback are separate layers with separate toggles. While feedback is shown, recognition colours are drawn neutral (notation and data untouched) unless the recognition toggle is on. Each verdict has a badge: green check, red cross, orange clock, purple tune, gray cross (missed), dashed with ? (uncertain) or block (not evaluated), blue current note.
- **Diagnostics.** Advanced → Diagnostics lists state, mode, clock source, BPM (range), elapsed and total time, note index, measure, staff and voice, system, page, expected onset and offset, last detected note, final and pending counts, skipped events with reasons, and the stall reason. Measure, system and page transitions are logged (`[evaluation]`).

### Found on the user's score (example/zizi.png, piano, 2 systems)

- **Wrong staff across systems (main cause of A and B).** The recognition numbers staves by their position on the page (0/1 in system 1, 2/3 in system 2). The automatic staff choice took (staff 2, voice 1), the treble line of the *second* system only. Measures 1–4 had no expected notes, and the current-note marker waited on D5 in the next system. Staves are now counted within each system (`systemStaffOf`). All 44 treble notes from measure 1 are evaluated.
- **Muted metronome on a silent device.** A muted (not Visual only) metronome was paced by an audio device playing silence. On WSLg its clock ran about 20 % slow for the first seconds and then stayed about 1 s behind, and the cursor and evaluation followed it. Muted now needs no device and keeps exact time, like Visual only, with no jump when muting or unmuting.
- Verified without the GUI: a full real-time session on the recognised zizi.png with the saved settings (muted, tempo trainer on, count-in 0). In silence all 44 notes are missed; played, all 44 are correct. The measures run 1 → 8 across both systems, Follow Score and evaluation agree on the measure throughout, and the BPM stays fixed while the trainer setting is preserved.

### Regression tests

- `app/test/practice_guided_regression_test.dart`: A–G plus transport ownership and a microphone delivering nothing. These are pure Dart tests on the real native metronome, detector and evaluator, in real time, fed synthetic audio (the microphone is never opened).
- `app/test/performance_controller_test.dart`: H (overlay independence).
- `tests/unit/test_practice_evaluation.cpp`: tempo measurement, tempo changes, stalls and late audio, a note held past the end.
- `tests/capi/test_practice.cpp`: the live clock advances without any audio.
- `app/test/practice_timeline_test.dart`: staves counted within each system.
- `tests/capi/test_metronome.cpp`: muted keeps exact time without a device.

### Manual verification (required; not done by the tests)

1. Open a score with at least two systems. Start Guided evaluation and play nothing: the blue cursor crosses into the second system, gray missed badges appear behind it, and the session completes.
2. Start at 60 BPM and change to 65 in the panel: the metronome clicks faster, Follow Score and the panel show 65 and the same measure, and the cursor stays on the click.
3. Try measure ±, a click on another measure, or Restart during a session: they are refused with a message. The metronome Stop ends the evaluation.
4. Turn on the tempo trainer in the metronome settings, then run a session: the tempo stays fixed, and the trainer setting is still on afterwards.
5. Toggle the two panel buttons (performance results, and recognition marks with the document icon) independently: neither hides the other's information.
6. Open Advanced → Diagnostics and check that measure, system and page advance while playing.

## 15. Bug fix: evaluation across musical systems

Investigated on the recognised `example/zizi.png` (2 systems × 2 staves; rendered as measures 1–5 and 6–8) at the saved 20 BPM, in real time, with synthetic audio:

| Hypothesis | Finding |
|---|---|
| Note index resets at a new system | No: one global index 0 → 44, traced at every measure. |
| Only system 1 evaluated | Was true for the second system's line before the staff fix (§14). Now all 44 notes of the treble line are final, across both systems. |
| Duplicate or non-unique identifiers | No: keys are `sourcePage\|symbolId`, unique, and the same as the rendered note boxes. |
| Overlay searches only system 1 | No: all 44 notes have a rendered box (system 2 at y ≈ 240). |
| Pause and resume break finalisation | No: a 4 s pause in measure 6 at 20 BPM still gives 44/44 final, unchanged results. |
| Bursty or late audio, imprecise playing | Verdicts keep coming through system 2 (300 ms lag, 100 ms bursts, noise, ±250 ms timing). |
| Gap found | A note the cursor had passed but whose verdict was not final yet (audio allowance plus timing window, about 1–2 s) was drawn as nothing, and the diagnostics could not tell "not evaluated yet" from "evaluated but not drawn". |

Changes:
- **Never blank.** A passed note without a final verdict is drawn as *Being evaluated* (hourglass, half-transparent). Notes ahead of the cursor stay blank. The legend lists it. The rule lives in `PerformanceController.overlayKind`.
- **Diagnostics.** For each system: notes, final, and passed-but-being-evaluated counts. For each page: overlay mapping (all mapped, or which notes have no rendered box, also logged). The staff is shown as "staff N of each system". After the session the measure and position show the final state, not measure 1.
- **Tests.** `app/test/practice_multisystem_test.dart` (3 systems × 2 staves, 2 pages, recognition-style staff numbering): A silence, B correct (one scan per page), C wrong notes in systems 2 and 3, D pause and resume in system 2, E page boundary, F staff 2 selected, G incomplete recognition. Every run also checks that no passed note is ever blank. Shared runner: `app/test/support/guided_session.dart`.

Manual check: during a session open Advanced → Diagnostics.
- If **System 2** shows final counts rising but nothing is drawn, the overlay is at fault: see **Overlay mapping**.
- If its notes stay "being evaluated", the evaluation is at fault: see **Score position** and **Stall / pause**.
