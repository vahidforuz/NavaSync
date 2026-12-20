# Integrated metronome (Step 22.5)

## Status and platforms

The metronome control panel, sample-based scheduler, synthesized sounds, local preferences, practice controls, and score meter display are implemented. **Real audio output has not been verified on a physical device.** The existing NavaSync app currently has a Linux Flutter runner only. The audio backend uses the local PulseAudio compatible server on Linux. A visual-only mode works without an audio device. Windows, macOS, Android, and iOS audio backends and Flutter runners are remaining work; this step is not fully complete on those platforms.

## Architecture

- `MetronomeController` owns the single metronome instance, configuration, practice state shown to Dart, Tap Tempo, and local preference persistence. It is separate from project/document data and is not affected by score navigation or OMR runs. It never autostarts on launch.
- `MetronomePanel` is docked above the score workspace and can be minimized or closed while the native metronome keeps running. The main toolbar has a dedicated button and a stop control; Tools → Metronome also opens it. Ctrl+Shift+T taps tempo.
- The panel opens in **Simple** mode on first use. Its short header has a Simple/Advanced segmented control. Simple keeps start/stop, visual beats, BPM entry/stepper/slider, common meter, master volume, and Tap Tempo together; active advanced behavior is summarized in a small status line. Advanced retains the same controls and adds expandable Tempo and rhythm, Sound and accents, Score integration, and Practice settings sections. The chosen display mode is saved with the existing local metronome preferences. Minimizing preserves that choice and does not stop the clock.
- The C++20 metronome in `bindings/c_api/src/metronome.cpp` runs on one worker thread. It counts 48 kHz PCM sample frames, with a fractional next-event phase. Each click and subdivision is placed at a sample boundary. The phase is retained when BPM changes, so a new tempo does not create another stream or restart the beat sequence. Count-in, progressive tempo, and practice duration are evaluated on this clock. The Flutter 25 ms timer only reads native state for display.
- The Linux backend dynamically loads `libpulse-simple.so.0` and writes short PCM blocks to one stream. The sound server may add latency; `pa_simple_get_latency` is used to delay the visual event estimate until the queued frame is expected to play. This estimate does not measure DAC or Bluetooth output latency. Visual-only mode uses a monotonic worker clock with no audio stream.
- Four short clicks are synthesized locally: mechanical, electronic, woodblock, and digital. First, regular, and subdivision events have separate levels. The short voices use attack, decay and release envelopes, conservative gain, and bounded mixing. There are no remote assets or services.
- C ABI calls accept a plain configuration struct and report state. Dart FFI owns and destroys the native handle. No OMR session, score playback stream, or audio recognition pipeline is used.

BPM explicitly means the denominator note by default. In compound 6/8, 9/8, and 12/8, the user may select a dotted-quarter pulse; then each pulse spans three eighths. Irregular grouping such as 2+2+3 adds group accents while BPM still means the denominator note. A custom numerator (1–32) and denominator (2, 4, 8, 16) are accepted.

Score context reads the current page's recognized musical context and shows a reliable meter for the selected or first measure. The user can copy that meter to the metronome. The current score export and recognition data do not supply a reliable numerical tempo marking, so Use Score Tempo is unavailable and the current BPM is retained. Metronome changes never edit the score.

## Score Follow-Along (current implementation)

The **Independent / Follow Score** selector is separate from **Simple / Advanced**. Follow Score uses the same native metronome handle and audio worker as Independent mode. It requires a current all-pages digital score. The context command **Start Metronome Here** works on a note or rest in Read, Edit, and Annotate modes and on empty staff space in those modes. Advanced settings provide a starting position, smooth or note-by-note cursor, color, note highlighting, auto-scroll, compound eighth-meter pulse, metronome sound or silent visual mode, best-effort timing, and a selected measure repeat range. The existing practice count-in applies before starting and before each repetition. Progressive tempo advances when the native worker completes a score measure.

`score_follow_adapter.dart` obtains each source page's corrected Step 17 event listing, including exact rational onset and effective duration. It joins source IDs to the MusicXML export and SVG render map. `score_timeline.dart` validates meter capacity, unresolved/incomplete/overfilled measures, missing positions, chord agreement, and overlapping events within a voice and staff. Possible pickup measures use their recognized actual duration and are marked approximate; other incomplete measures retain the written capacity in best-effort mode. Parallel voices are placed on one measure clock rather than summed. Timing is derived from rational rhythm, never note spacing. The SVG map supplies event anchors and staff bounds. Smooth motion interpolates between consecutive timed anchors; note-by-note motion holds the last anchor. Active note, chord, and rest boxes are highlighted together.

The C ABI follow plan supplies per-measure length and pulse unit to the existing 48 kHz worker. It publishes a quarter-note position aligned to the estimated played frame (PulseAudio queue latency on Linux). Flutter polls that clock and repaints only a temporary cursor layer over the rendered score; it does not schedule clicks. The page navigator uses the rendered digital page count and keeps the active cursor within the viewport when Auto-scroll is on. Zoom and manual scrolling transform the same overlay with the score. A source revision or render replacement pauses follow-along; after regeneration, Resume rebuilds the timeline and returns to the saved quarter-note position if valid. Musical edits never come from the metronome.

**Limits:** The present musical model does not export reliable numeric score tempo, tie relationships, or an executable repeat/navigation map. Use Score Tempo is disabled, tied-note articulation cannot be shown distinctly, and written repeat signs are traversed linearly. The manual repeat-range control does loop. No microphone or performance recognition is present. The render map supports cursor anchors and staff bounds, but actual graphical alignment and physical audio latency have not been verified. The native audio backend remains Linux-only; other platforms can run silent visual mode where a Flutter runner exists.

Settings are stored under `navasync.metronome.v1` using `shared_preferences`. The metronome stops when the app pauses or exits. Background playback is not enabled. A Linux audio write failure stops the metronome and is shown in the panel.

## Follow-along correction (cursor did not move)

**Root cause.** `ScoreTimeline.valid` required an empty issue list. Every problem found anywhere in the score blocked Follow Score completely: Start did not start the metronome and no cursor was drawn. The only feedback was one truncated status line. Real scans that are "Ready with warnings" almost always have some such problem: an incomplete or overfilled measure, a note whose pitch is unknown and is therefore left out of the digital score, an uncertain voice, or one missing staff region. This was reproduced headless on a recognised page: one deleted note in measure 4 of 6 made Start refuse. The clock, controller, renderer mapping and overlay worked once the timeline was accepted. Secondary defects:
- the cursor was hidden during the count-in and after Stop;
- the default motion jumped from note to note;
- a restored Follow Score mode showed no cursor until Start;
- highlight keys could collide across scanned pages;
- the beat number could read one low at a clock value just below a beat (for example "beat 2" on the third quarter).

**Correction.** The timeline now separates *errors* from *warnings*.
- **Errors** make following impossible:
  - no digital score, or an outdated one;
  - no measures;
  - a measure that is not in the digital score;
  - an unknown time signature at the very start.
- **Warnings** concern single measures:
  - incomplete, overfilled or unresolved rhythm;
  - events without a usable onset, duration or rendered position;
  - chords whose members disagree;
  - overlapping notes in one voice;
  - an unknown meter later in the score, which inherits the previous meter.

Measures with warnings are followed **best effort**. Their time always comes from the time signature (or the recognised length of a pickup). Notes are placed at their recognised onsets; no duration is invented and no measure is skipped. Such measures are labelled "best effort" in the status, a notice names them, and the panel tooltip lists every warning. The Advanced setting **Strict timing** restores the blocking behaviour, and then the exact first reason is shown ("Follow Score cannot start: Measure 4: …").

Other changes:
- The cursor shows as soon as Follow Score is selected. It waits at the start position during the count-in and returns there after Stop.
- Smooth motion is the default.
- Starting switches to the Digital score view, where the cursor is drawn.

**Timeline.** For each digital measure in score order (MusicXML measure number), the timeline takes:
- the meter and status from the Step 16/17 rhythm report;
- the events, with exact rational onsets and effective durations, from the corrected Step 17 listing;
- the event anchors and the staff region of every staff of the measure from the SVG source map.

Simultaneous events (chord members, other voices, other staves) form one anchor, and the cursor stands on it at its onset. Smooth motion interpolates between anchors, then to the barline. Voices are never summed. `ScoreTimeline.secondsAt` gives the same per-measure pulse conversion as the native clock.

**Synchronisation.** The native worker remains the only clock. It integrates frame-counted tempo segments, so tempo changes keep the position and do not drift. Dart polls it every 25 ms and repaints only the overlay.

**Diagnostics.** These are written in debug builds, or with `NAVASYNC_FOLLOW_DEBUG=1`, as `[follow]` lines (`debugPrint`):
- the mode, the start request, and the timeline summary (measures, events, quarter notes, errors and warnings, each listed);
- the position, measure, beat, event ids, digital page and cursor coordinates, logged only when the anchor changes, never per frame;
- the end of the score.

Missing renderer mappings appear as warnings ("… is not shown in the digital score").

**Tests.**
- `app/test/score_timeline_test.dart` (pure): examples A, B and C; 2/4 through 12/8 and meter changes; the written meter versus a dotted-quarter pulse; pickups; dots, tuplets and rests; chords and voices; the grand-staff cursor; measure, system and page transitions; per-page keys; best effort, strict timing, inherited meters and exact reasons.
- `app/test/score_follow_integration_test.dart` (Dart FFI, no widgets): a scan recognised by the real engine (`follow_score.png` from `navasync-make-sample`), rendered by Verovio and followed on the real native clock. Covered:
  - exact onsets and rendered positions;
  - the cursor moving with the clock;
  - pause, resume, tempo change and stop;
  - all six measures across several systems and digital pages, then an automatic stop;
  - an incomplete measure followed best effort, and the strict refusal;
  - Start Metronome Here on a note, waiting there during the count-in;
  - Independent mode.
- `tests/capi/test_metronome.cpp` `MetronomeFollow.*`: the native clock rates of examples A and C; the 6/8 dotted-quarter pulse and a meter change; a start offset; a tempo change without a jump; pause and resume; and the stop at the end of the plan.

The movement on screen has still **not been verified manually**.

**Manual check.**
1. Open the score, run recognition up to Durations, and open the Digital score.
2. Open the metronome. In Simple mode, choose **Operation → Follow Score**. A vertical cursor appears on the first note, and the status reads "Follow Score ready" or "Measure 1 — Beat 1 of 4 (ready)". If it cannot follow, the red status gives the reason (hover for every reason). If measures are labelled best effort, hover the notice to see why.
3. Set 60 BPM and press Start. The cursor must glide to the right and stand on every note when it should be played. In a 4/4 measure with a half, a quarter and two eighths, that is 0, 2, 3 and 3.5 s, and the next measure at 4 s. The status counts "Measure n — Beat b of 4" in step with the clicks.
4. Let it run across a system end and a digital page end. The view scrolls and the page number and thumbnail change. At the end of the score it stops by itself ("Score complete").
5. Pause: the cursor and clicks stop. Resume: both continue from the same place. Change the BPM while running: the cursor continues without jumping. Stop: the cursor returns to the start.
6. Right-click a note and choose **Start Metronome Here**: playback starts on that note (after the count-in, during which the cursor waits on it).
7. Switch to Independent: the cursor disappears, and the metronome keeps its BPM and meter.

## Follow Score cursor styles

**Cursor Style** has two options: **Vertical Bar** (the default) and **Note Circle**. It appears next to Operation in Simple mode whenever Follow Score is selected, and in the Advanced Score Follow-Along section. It is hidden in Independent mode. Exactly one style is drawn. Both read the same `followCursor` from the one native clock, so neither has its own timer. Changing the style or appearance calls no native function: the clock, position, beat, measure, BPM, audio and digital page are untouched.

- **Vertical Bar:** one continuous bar at the cursor's x position. It runs from 1.5 staff spaces above the system's top staff to 1.5 below its bottom staff, through the space between the staves, with an optional translucent band. Smooth motion keeps it moving through sustained notes and rests.
- **Note Circle:** a circle around every note and rest that is sounding now, on every staff, each at its own rendered position. Chord members and independent voices are circled individually. Each circle stays until the note's duration ends, and a note gets its circle only at its onset. Rests show while a voice is silent. A note that has just started gets a stronger outline. The staves never need the same number of notes, because everything comes from onsets and durations.

Advanced settings: Cursor color, Bar thickness (1–8), Circle size (70–200 %) and Highlight opacity (0–60 %). These are saved with the other metronome preferences (`cursorStyle`, `barThickness`, `circleScale`, `highlightOpacity`, `cursorColorValue`) and restored without starting the metronome. The cursor is a temporary layer over the digital score. It follows zoom, scroll and resizing with the score, is never part of the score, annotations or exports, and the project has no PDF export.

**Associated staves.** A measure's staves are the parts that share its measure number in the exported MusicXML. This grouping comes from OMR system detection: staves joined by barlines form one system, so a grand staff gets one bar. When recognition is unsure, it splits the staves into separate systems (and warns), and each staff then gets its own bar. Nothing is grouped by vertical proximity.

**Root cause of the mixed display** (circle on the upper staff, bar on the lower). Verovio draws a measure of several parts as one SVG group that carries only the first part's id ("P1-m1"). `staffSlots` mapped every staff of that group to part 1 and staff 0. On a grand staff, the bass staff's region took the treble staff's key, so the measure region, and the bar drawn from it, covered only the lower staff. Meanwhile the old note highlights used each note's own box, and both were always drawn. `RenderedMeasureIndex` now maps each staff by its place in the group to its own part. The same correction applies to editing on the lower staff of a multi-part system, which uses the same staff slots.

Tests:
- `test/preview_model_test.dart`: part mapping, including numeric part order.
- `test/score_timeline_test.dart`: quarters over halves for Note Circle; rests and chords; the default style.
- `test/score_follow_integration_test.dart`, on a recognised grand-staff scan (`follow_grand.png`) and a single-staff scan:
  - the bar's extent covers both staves, or only the one staff;
  - the circles follow each staff's own rhythm, and a chord is circled together;
  - switching style and appearance mid-run keeps the clock running, the clicks, the BPM and the page;
  - preferences are restored and clamped, and the metronome does not start.

The drawing on screen has **not been verified manually**.

## Follow Score validation: Flexible and Strict (draft scores)

**Root cause of "Follow Score cannot start: Page 2: the recognised notes are unavailable".**
- The all-pages digital score contains only the scanned pages whose Durations stage is complete (`Session::previewRequest`). This is what makes it a draft score.
- The adapter (`score_follow_adapter.dart`) nevertheless asked the engine for the event listing of *every* scanned page.
- For a page left out of the draft (not recognised up to Durations, or a recognition run still busy), the native call failed. The adapter turned that into a blocking error, in every mode, and dropped the engine's reason.
- Two other conditions also always blocked: a measure without a rendered position, and an unknown time signature in the first measure.
- Nothing here is specific to Android. It shows wherever a page of a multi-page score has not been recognised up to Durations, which is more likely on a phone, where recognition is slower and is often run page by page.

**Validation modes** (Follow Score only; Independent mode is unchanged). A **Validation** selector sits next to Cursor Style (Simple mode and touch layouts) and in the Advanced Score Follow-Along section. It is stored as `strictTiming`, so existing preferences carry over.

- **Flexible** (default):
  - Only the pages that are in the digital score are followed. A page that is missing is a warning ("Page 2 is not in the digital score …; skipped").
  - If an exported page's notes cannot be read, the engine's reason is shown and that page's measures are followed measure by measure.
  - Recognised durations are always used. An event with a known onset but an unresolved duration gets an estimated duration that lasts until the next onset in its voice (or the end of the measure).
  - An unknown time signature at the start is estimated from the next known meter or from the measure's recognised duration. Measures without usable notes are followed as a whole (measure level). A measure that cannot be located or timed is skipped with a warning.
  - Every such measure is labelled in the status ("— best effort", "— estimated timing", "— measure level") and in the notice. The recognised musical data is never modified.
- **Strict**: each of these conditions is an error, and Follow Score does not start.

**Error details.** Every problem is a `FollowIssue` with page, staff, measure, expected duration, recognised duration and the exact reason.
- The status line wraps errors to two lines and offers **Details (n)**: a bottom sheet on phones, a dialog on wider screens.
- Each entry expands to show its details. The Advanced section has the same list inline.

Tests:
- `test/score_timeline_test.dart`, group "Flexible and Strict validation": estimated meters and durations, skipped measures, measure-level following, issue details and page-level warnings.
- `test/score_follow_integration_test.dart`, "draft score with an unrecognised page": the reported case with the real engine, in both modes.

## Verification completed

- Strict C++ compile and `navasync_c` shared-library build passed.
- Isolated C API test passed three visual-only start/stop cycles, live configuration, and rejection of 301 BPM.
- Pure Dart FFI check matched the native struct sizes (160, 64, and 24 bytes for configuration, state, and follow measure) and passed follow plan, pause/resume, visual-only start, state read, stop, and cleanup against the built library.
- Pure Dart Tap Tempo check passed smoothing, a spurious double tap, and pause reset.
- Dart static analysis of the changed application files passed through the analyzer API. The standard `dart analyze` CLI could not shut down in this sandbox because it attempted to write `/home/vahid/.dartServer`.
- Offline PCM rendering for 600 seconds at each tempo measured the following software placement errors. These are generated frame indices, **not physical output timing**:

| BPM | Beats | Maximum interval error | Maximum cumulative drift |
| ---: | ---: | ---: | ---: |
| 40 | 400 | 0 frames | 0 frames |
| 60 | 600 | 0 frames | 0 frames |
| 120 | 1,200 | 0 frames | 0 frames |
| 180 | 1,800 | 0 frames | 0 frames |
| 240 | 2,400 | 0 frames | 0 frames |
| 137 (noninteger sample interval) | 1,370 | 0.898 frames (0.0187 ms) | 0.993 frames (0.0207 ms) |

The offline check also covered dotted-quarter 6/8 with triplets, a live tempo change, 7/8 grouping accents, count-in, progressive tempo, and unclipped PCM peaks for all four sounds at 300 BPM with four subdivisions. It does not measure sound server wakeups, device buffering, speaker output, headphone routing, or clock behavior under real CPU load.

The Follow Score native scheduler was rendered offline for 600 seconds at 137 BPM: 1,370 beat frames, maximum software beat-to-timeline drift **0.993 frames (0.0207 ms)**. Native tests also passed score meter changes, pause/resume, measure repetition with count-in, and progressive tempo based on completed score measures. Pure Dart tests passed mixed half/quarter/eighth timing, sixteenth and thirty-second onsets, rational triplets, chords, independent voices and staves, rests, pickups, meter changes, incomplete-measure validation, and best-effort capacity. These tests do not measure Flutter cursor frame latency or physical audio output.

## Manual graphical and audio verification

On a Linux build with PulseAudio or PipeWire's PulseAudio compatibility service:

1. Open NavaSync and the Metronome panel from the toolbar and Tools menu. Check the docked and minimized layouts at desktop and narrow window widths. Start and stop repeatedly; close and reopen the panel while it runs. Confirm the toolbar stop button works.
   On first use, confirm **Simple** is selected. Switch to Advanced during playback, change subdivisions and progressive tempo, then return to Simple; confirm the active-feature status and continuous beat/measure and practice time. Minimize and expand to confirm the previous display mode returns. Restart the app to confirm the display mode persists without autostart.
2. Listen to each of the four sounds at low and high volume, then check first/regular/subdivision levels, mute and visual-only. Check for clicks, clipping, overlapping tails, or an audio stream that remains after stop.
3. Use 20, 100, and 300 BPM; adjust the slider and numerical field while running, then Tap Tempo by mouse, touch, and Ctrl+Shift+T. Check for duplicate or dropped clicks.
4. Try simple 4/4, dotted-quarter 6/8, 7/8 with 2+2+3 and 3+2+2, and all four subdivision choices. Compare the displayed BPM beat unit with what is heard.
5. Try 1, 2, and 4 measure count-ins, a short practice duration, and a 60→120 BPM progressive practice run (+5 every four measures). Confirm the timer starts after the count-in and the metronome stops at the duration.
6. While running, navigate pages; read, edit, and annotate notes; switch score modes; zoom and scroll; open another document. Confirm the click stream remains singular and continuous.
7. Restart the app and check preferences restore with playback stopped. Disconnect and reconnect headphones or Bluetooth while running; check the error state and whether the sound server routes correctly. Minimize and close the app and check no audio remains.
8. For physical timing, record a loopback or microphone signal from the actual device for at least several minutes at 40, 60, 120, 180, and 240 BPM. Measure click onset intervals, distribution of jitter, and drift against an independent reference clock. Report device, buffer settings, sample rate, and routing. No such device measurement has been performed here.

For Follow Score, generate an **all-pages** digital score with corrected durations. Select Follow Score, then compare a 4/4 measure with half, quarter, and two eighth notes at 60 BPM: the cursor should reach those notes at 0, 2, 3, and 3.5 seconds, and the next measure at 4 seconds after count-in. Check rests, chords, two voices, 6/8 eighth and dotted-quarter pulses, a meter change, and a pickup. Test smooth and note-by-note motion, zoom, manual scroll, automatic system and digital-page navigation, and Auto-scroll off. Right-click a note or empty measure and choose **Start Metronome Here**. Pause/resume, change BPM, repeat a measure range with count-in and progressive tempo, edit a duration, regenerate, then resume. Compare highlighted notes and click onsets with a recorded screen-and-audio capture; no such graphical/audio comparison has been performed here.

## Remaining work

Implement and verify low-latency native output and audio-focus/interruption handling for Windows, macOS, Android, and iOS, with those Flutter runners. Verify actual Linux audio and Follow Score UI behavior on a machine with a sound device. If the score pipeline later exports unambiguous numerical tempo markings, add Use Score Tempo and tests for its provenance and beat unit. Ties, written repeat navigation, synchronization with actual score playback, and microphone performance recognition require additional structured score or audio capabilities.
