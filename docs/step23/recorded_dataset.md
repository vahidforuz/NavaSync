# Step 23.8: recorded-instrument dataset (specification; **not executed**)

No recorded-instrument evaluation has been run, and no accuracy claim for
real instruments is made anywhere in step 23. This document defines how one
will be run. Nothing recorded is stored in the repository, and recordings of
unclear origin (for example the WAV files under `~/navaTune/test_audio`) must
not be added.

## Format (already supported by the benchmark)

The format is a directory of WAV files (PCM 16/24-bit or float32, any sample
rate, mono or multi-channel downmixed to mono) plus a `manifest.csv` with one
row per reference note:

```csv
wav,onset_ms,offset_ms,midi
violin/a4_sustained.wav,120.0,2310.5,69
flute/scale_c5.wav,95.0,402.0,72
flute/scale_c5.wav,410.0,720.0,74
```

Run it with:

```sh
build/default/tests/navasync-pitch-benchmark --dataset path/to/manifest.csv --out report.md --json report.json
```

The recordings appear as the `recordings` dataset, scored with the same frame,
note, onset and latency metrics as the synthetic data.

## Planned content

| Group | Content | Notes |
|---|---|---|
| Sustained notes | Piano, violin, cello, flute, clarinet, trumpet, voice (male and female), guitar; three notes per register across each instrument's range; p and f | annotate onset/offset by hand or from the source's metadata |
| Low register | Piano A0–C2, cello C2–G2, bass E1–G2, bassoon | configure `min_frequency_hz` 28 Hz (window 4096) |
| Scales / melodies | Legato and detached scales; one folk melody per instrument | note-level annotations |
| Repeated notes | Piano and guitar, 4–8 repetitions | tests re-attack detection |
| Expressive | Violin and voice vibrato, portamento, glissando | frame accuracy only; the note boundaries are ambiguous |
| Negative | Room tone, speech, page turning, metronome clicks, keyboard noise | expect no confident notes |
| Devices | The same takes captured live on a Samsung A21 and a laptop microphone | measures end-to-end latency and the device path |

## Legally usable sources (to verify per file before use)

- **University of Iowa Musical Instrument Samples (MIS):** single notes
  across the range of orchestral instruments. "Freely available" with no
  restrictions stated on the site; confirm the current terms. The
  `Piano.pp.B0.aiff` found in NavaTune appears to come from it.
- **NSynth (Google Magenta):** 4-second single notes with MIDI pitch labels,
  CC-BY 4.0; requires attribution.
- **Own recordings:** recorded with consent and annotated by the project.
  This is the only way to cover the A21 device path.
- Avoid commercial sample libraries and anything without an explicit licence.

## Acceptance targets (to be confirmed once measured)

These are targets for the future run, not current results:
- correct-note frames at least 95 % on sustained notes, mid-register;
- median absolute cents at most 5 on sustained notes;
- octave errors below 1 %;
- false positives below 1 % of negative frames;
- note recall and precision at least 90 % on scales;
- median onset error at most 50 ms.
