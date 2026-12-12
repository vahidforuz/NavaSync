# Phase-2 recognition evaluation

This page documents how phase-2 symbol recognition (noteheads, stems,
beams, flags, clefs, rests, accidentals and their associations) is measured, and the
numbers measured on 2026-12-10. **All numbers come from synthetic pages
drawn by the project's own generator. They show how the algorithms behave
in their design domain. They are not an estimate of accuracy on real
engraved or scanned scores, which has not been measured.**

## Dataset and protocol

* **Generator.** `tests/support/labeled_score.*` draws each page with exact
  ground truth: class, subtype, pixel box, staff, reference line and links
  (notehead ↔ stem, beam → stems with level, flag → stem with count). Pages
  are 5 staves of random music (`composeRandomPage`) with:
  * single notes, chords with seconds, and beamed groups with partial
    beams;
  * 1–3 flags and all six rest types;
  * clefs, key and time signatures, mid-staff clef changes, and
    distractors (accidentals, barlines, slurs, text).

  There are three glyph styles (proportions, tilt, stroke weights, flag and
  rest shapes). Every even seed adds C clefs and every third seed uses
  grand staffs.
* **Tuning and evaluation are separate.** Parameters were tuned on seeds
  1–4 and on the fixed pages of the unit tests. The evaluation uses seeds
  1001 and up, 2120 and up, and 3001 and up. These pages were never looked
  at during tuning, and no parameter was changed after the evaluation was
  run.
* **Processing.** Each rendered image goes through the complete pipeline:
  phase 1 (preprocessing, orientation and skew, staff detection, staff
  removal) followed by symbol recognition. Ground-truth geometry is
  therefore not given to the recognisers.
* **Matching.** Detections are matched to ground truth one-to-one, by
  increasing cost, under two limits: a maximum centre distance (0.4 d for
  noteheads, 0.6 d for stems and rests, 0.8 d for beams and flags, 1 d for
  clefs) and a minimum IoU (0.3–0.4). The code is in
  `tests/support/symbol_metrics.hpp`.
* **Metrics.**
  * TP, FP and FN; precision, recall and F1.
  * Type accuracy: the share of matched pairs with the correct label.
    Labels are notehead filled/half/whole, stem up/down, beam full/partial,
    flag count, clef treble/bass/alto/tenor/unknown, and rest type.
  * Mean bounding-box IoU of matched pairs.
  * Association accuracy, over ground-truth links whose two ends were both
    detected:
    * the expected graph relationship exists (notehead–stem, beam–stem,
      flag–stem);
    * the staff index is correct (noteheads, clefs, rests);
    * the clef's reference line is correct;
    * the line a whole/half rest touches is correct.
  * Time per page for phase 1 and for recognition (wall clock).
  * Peak resident memory of the process (`getrusage`).
* **Machine.** Intel Core i7-8565U (4 cores / 8 threads, 1.8 GHz) under WSL2
  with GCC 13.3 and `-O2`, single-threaded.

Reproduce (Release/RelWithDebInfo build, `cmake --preset default`):

```bash
build/default/tests/navasync-evaluate                       # clean, seeds 1001-1024
build/default/tests/navasync-evaluate --noise --first-seed 3001
build/default/tests/navasync-evaluate --spacings 26 --first-seed 2260
build/default/tests/navasync-evaluate --json eval.json      # machine-readable
```

The default grid has 24 pages: interline spacings 12, 16, 20 and 26 px,
times styles 0, 1 and 2, times 2 pages each.

## Results: clean pages (seeds 1001–1024, 24 pages)

| class | TP | FP | FN | precision | recall | F1 | type accuracy | mean IoU |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| notehead | 1980 | 24 | 118 | 0.988 | 0.944 | 0.965 | 1.000 | 0.948 |
| stem | 1657 | 0 | 67 | 1.000 | 0.961 | 0.980 | 1.000 | 0.984 |
| beam | 509 | 12 | 12 | 0.977 | 0.977 | 0.977 | 1.000 | 0.883 |
| flag | 237 | 5 | 21 | 0.979 | 0.919 | 0.948 | 0.992 | 0.756 |
| clef | 179 | 4 | 1 | 0.978 | 0.994 | 0.986 | 1.000 | 0.989 |
| rest | 277 | 0 | 2 | 1.000 | 0.993 | 0.996 | 1.000 | 0.923 |

| association | correct / checked | accuracy |
|---|---:|---:|
| notehead–stem | 1868 / 1868 | 1.000 |
| beam–stem | 1325 / 1325 | 1.000 |
| flag–stem | 237 / 237 | 1.000 |
| notehead–staff | 1980 / 1980 | 1.000 |
| clef–staff | 179 / 179 | 1.000 |
| clef reference line | 179 / 179 | 1.000 |
| rest–staff | 277 / 277 | 1.000 |
| whole/half rest line | 91 / 91 | 1.000 |

| time per page (ms) | mean | median | p95 |
|---|---:|---:|---:|
| phase 1 | 210.8 | 201.2 | 429.9 |
| recognition | 130.5 | 110.2 | 254.3 |

Peak resident memory of the evaluation process: 114 MiB. This covers the
largest page (2080 × 1794 px) together with the generator and ground truth.

## Results: noisy scans (seeds 3001–3024, 24 pages)

Each page is degraded before processing: contrast reduced to the range
40–225, Gaussian noise with σ = 10, and 0.1 % salt-and-pepper noise.

| class | TP | FP | FN | precision | recall | F1 | type accuracy | mean IoU |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| notehead | 2031 | 29 | 75 | 0.986 | 0.964 | 0.975 | 1.000 | 0.945 |
| stem | 1712 | 3 | 38 | 0.998 | 0.978 | 0.988 | 1.000 | 0.983 |
| beam | 512 | 20 | 6 | 0.962 | 0.988 | 0.975 | 1.000 | 0.900 |
| flag | 260 | 6 | 27 | 0.977 | 0.906 | 0.940 | 0.996 | 0.755 |
| clef | 192 | 1 | 0 | 0.995 | 1.000 | 0.997 | 1.000 | 0.989 |
| rest | 242 | 0 | 0 | 1.000 | 1.000 | 1.000 | 1.000 | 0.904 |

All association accuracies are 1.000 (notehead–stem 1914/1914, beam–stem
1321/1321, flag–stem 260/260, clef reference line 192/192, rest line
93/93). Mean time per page: 192.6 ms for phase 1 and 122.1 ms for
recognition. Peak memory: 116 MiB.

## Results by resolution (clean, 6 pages each)

These runs used separate seed ranges: 2120–2125 at 12 px, 2160– at 16 px,
2200– at 20 px and 2260– at 26 px.

| interline | notehead P / R | stem P / R | beam P / R | flag P / R | clef P / R | rest P / R | recognition ms |
|---|---|---|---|---|---|---|---:|
| 12 px | 0.950 / 0.845 | 1.000 / 0.886 | 0.947 / 0.905 | 0.879 / 0.739 | 0.942 / 1.000 | 1.000 / 1.000 | 69 |
| 16 px | 1.000 / 1.000 | 1.000 / 1.000 | 0.986 / 1.000 | 1.000 / 0.971 | 1.000 / 1.000 | 1.000 / 1.000 | 89 |
| 20 px | 1.000 / 0.991 | 1.000 / 1.000 | 1.000 / 1.000 | 1.000 / 1.000 | 1.000 / 1.000 | 1.000 / 1.000 | 126 |
| 26 px | 0.833 / 0.833 | 0.833 / 0.833 | 0.888 / 0.888 | 1.000 / 0.789 | 0.913 / 0.824 | 0.863 / 0.840 | 217 |

The 26 px row is dominated by a single page (seed 2260). On that page the
phase-1 orientation check judged an upright page to be upside down
(confidence 0.63) and rotated it by 180°, so almost every symbol was
reported in the wrong place: 2 of 85 noteheads matched. The other five
pages at 26 px score P = R = 1.000 for noteheads. This is a phase-1
failure, not a recognition failure. It is reported here rather than
excluded.

## Step 11: accidentals (measured 2026-12-12)

The generator labels every accidental with its class, box, staff, notehead
and role (local or key-signature member). The evaluation adds:

* the `accidental` class;
* accidental–staff association;
* whether true key-signature members are labelled as such;
* whether local accidentals are not taken for a key signature;
* accidental–notehead links;
* the time of the accidental stage.

Accidentals match ground truth within 0.6 d of the centre, with IoU ≥ 0.4.

**Tuning disclosure.**

* The classifier and the association were tuned on:
  * the unit-test pages (`test_accidental_recognition.cpp`, random seeds
    501–503);
  * the Bach page below.
* The evaluation seeds were also run repeatedly during development to
  check for regressions.
* The synthetic numbers are therefore not from strictly unseen pages, and
  the Bach numbers are development numbers, not a held-out estimate.

| run | TP | FP | FN | precision | recall | F1 | type accuracy | mean IoU | stage ms (mean / median / p95) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---|
| clean, seeds 1001–1024 | 259 | 1 | 0 | 0.996 | 1.000 | 0.998 | 1.000 | 0.990 | 43.3 / 42.6 / 80.5 |
| noisy, seeds 3001–3024 | 262 | 1 | 1 | 0.996 | 0.996 | 0.996 | 1.000 | 0.991 | 49.6 / 48.3 / 90.0 |

| association | clean | noisy |
|---|---:|---:|
| accidental–notehead (correct head) | 121 / 121 | 145 / 146 |
| accidental–staff | 259 / 259 | 262 / 262 |
| key-signature members labelled key signature | 131 / 132 | 111 / 112 |
| local accidentals not taken for key signature | 127 / 127 | 148 / 150 |

Peak resident memory of the evaluation process: 130.9 MiB clean and
136.6 MiB noisy.

With the step-11 code, the other classes on the clean grid measure:

| class | TP | FP | FN |
|---|---:|---:|---:|
| notehead | 1987 | 23 | 104 |
| stem | 1666 | 0 | 55 |
| beam | 512 | 12 | 6 |
| flag | 234 | 4 | 18 |
| clef | 179 | 4 | 0 |
| rest | 278 | 0 | 0 |

Their associations all stay at 1.000. Mean time per page is 178.9 ms for
phase 1 and 145.2 ms for recognition, which now includes accidentals.

### Real page: Bach, Invention 5 (BWV 776)

`example/BachInvention5.jpg` is a photographed public-domain engraving
(1936 × 2592 px, interline 17 px). `example/BachInvention5.accidentals.json`
is a manual annotation made for this step:

* 24 local accidentals (17 naturals, 7 flats) with measure, staff, class
  and centre;
* the key signature: three flats on each of the 12 staves, 36 members.

Local accidentals match within one interline. Detections inside the
annotated key-signature zones are counted separately.

```bash
build/default/tests/navasync-evaluate --real example/BachInvention5.jpg \
    --truth example/BachInvention5.accidentals.json
build/default/tools/navasync-cli example/BachInvention5.jpg -o out --overlays
```

| local accidentals | value |
|---|---:|
| annotated | 24 |
| detected (TP) | 15 |
| false positives | 0 |
| missed | 9 |
| precision / recall / F1 | 1.000 / 0.625 / 0.769 |
| class correct (of TP) | 12 / 15 (natural → flat 2, natural → sharp 1) |
| not taken for key signature (of TP) | 15 / 15 |
| linked to a notehead (of TP) | 10 / 15 |

The annotation does not record which notehead each accidental alters. The
last row therefore counts accidentals that received *some* link, and the
correctness of that head was not measured on this page.

| key signature | value |
|---|---:|
| annotated members | 36 |
| detections in the key zones | 8 (all flats) |
| of which labelled key signature | 6 |

Timing on this page:

* whole-page pipeline: 1.6 s;
* accidental stage: 184–217 ms over the runs;
* peak resident memory: 209 MiB (evaluator), 247 MiB (CLI with overlays).

Most of the 9 missed accidentals touch beams or noteheads in the blurred
lower half of the photograph. Most key-signature flats after the first
system are degraded by staff removal and are not recovered. These numbers
show that real-photo recall, especially for key signatures, is the main
open weakness of step 11.

## Step 12: barlines and measures (measured 2026-12-12)

The evaluation adds:

* the `barline` class: every barline the generator drew, matched within
  0.8 d of the centre or IoU ≥ 0.3;
* the time of the barline stage.

The random pages draw plain single barlines on every staff (including the
grand-staff pages, where each staff has its own barline). The type accuracy
below therefore covers single barlines only. The other types are checked by
the unit tests instead:

* double, final, start, end and end-start repeats with their dots, and
  unknown (`BarlineTypes` at interlines 12, 16, 20 and 28);
* engraving styles;
* system barlines spanning staves;
* interrupted barlines;
* stems, accidentals, clefs and text that are not barlines;
* augmentation and staccato dots that are not repeat dots;
* tilted and noisy scans at −2.5°, −1.2°, 0.6° and 2.0°.

These are pass/fail tests, not a sampled metric.

**Tuning disclosure.**

* The recogniser was tuned on:
  * the unit-test pages;
  * the Bach page below;
  * the six false positives the first run on the clean evaluation seeds
    showed (stems whose notehead is joined at an end). The end-attachment
    test was added after looking at them.
* The clean and noisy seed numbers are therefore development numbers.
* Seeds 2001–2018 (interlines 14, 18 and 24, not used during development)
  were run once after tuning.

| run | TP | FP | FN | precision | recall | F1 | type accuracy | stage ms (mean / median / p95) |
|---|---:|---:|---:|---:|---:|---:|---:|---|
| clean, seeds 1001–1024 | 265 | 3 | 0 | 0.989 | 1.000 | 0.994 | 1.000 (single only) | 23.4 / 22.9 / 43.3 |
| noisy, seeds 3001–3024 | 260 | 2 | 0 | 0.992 | 1.000 | 0.996 | 1.000 (single only) | 22.1 / 20.8 / 46.9 |
| clean, seeds 2001–2018, interlines 14/18/24 | 190 | 0 | 0 | 1.000 | 1.000 | 1.000 | 1.000 (single only) | 21.3 / 19.7 / 37.3 |

The remaining false positives are stems of half notes:

* the notehead stage missed the head, so no recognised stem or notehead
  contradicts the stroke;
* staff removal broke the open ring, so the head is not joined to the stroke;
* the stem stays inside the staff, so the stroke reaches both outer lines.

The other classes and associations on the clean grid are unchanged from
step 11:

* notehead 1987 / 23 / 104;
* stem 1666 / 0 / 55;
* accidental 259 / 1 / 0.

Peak resident memory is 132.9 MiB clean and 133.3 MiB noisy.

The synthetic generator does not yet label measures. Measure reconstruction
is checked by:

* the integration tests (`test_barline_measures.cpp`):
  * grand-staff sharing;
  * numbering across pages;
  * inferred boundaries;
  * pickup and empty flags;
  * uncertain grouping;
  * corrections, splits and merges;
* the real page below.

### Real page: Bach, Invention 5 (BWV 776)

`example/BachInvention5.barlines.json` is a manual annotation made for this
step by inspecting the photograph:

* 23 barlines, all single, each spanning the grand staff (including the
  barline at the start of each of the 6 systems);
* the measure count and first measure number of each system (17 measures).

```text
build/default/tests/navasync-evaluate --real example/BachInvention5.jpg \
    --barline-truth example/BachInvention5.barlines.json
```

| barlines | value |
|---|---:|
| annotated | 23 |
| detected (TP) | 22 |
| false positives | 0 |
| missed | 1 (start of system 6) |
| precision / recall / F1 | 1.000 / 0.957 / 0.978 |
| type accuracy (matched) | 1.000 |

| measures | value |
|---|---:|
| annotated / reconstructed | 17 / 17 |
| systems with the right measure count | 6 / 6 |
| systems whose first logical number matches | 6 / 6 |
| measures with an inferred or uncertain boundary | 1 |

The missed barline is at the start of the last system. There, staff
detection places the staff start on the brace at the bottom edge of the
photograph, and the barline beside it is taken for part of the brace. The
measure count is still right: the system start is inferred, and this is
shown as inferred, not as a detection.

The uncertain boundary is the last barline of the page (L22). It is
detected and correctly typed, but the recogniser marks it ambiguous
(warning "classification ambiguous", score 0.82). The right boundary of
measure 17 is therefore reported as ambiguous, for review.

The barline stage took 223 ms on this page. The whole page pipeline took
about 1.8 s. These are development numbers: the page was used for tuning.

## Reading the numbers

* **Weakest at ≈ 12 px per interline.** Recall drops for noteheads (0.85),
  stems (0.89) and flags (0.74), so flags are the least reliable output at
  this size. The causes have not been broken down further: missed
  noteheads also remove their stems and flags. From 16 px upwards the
  recognisers are near-perfect on this generator.
* **Associations are correct whenever both symbols were detected.** No
  wrong link was produced. Errors appear as missing symbols, not as
  wrong relationships.
* **Flag IoU is lower (≈ 0.75)** than for the other classes. The detected
  flag box and the ground-truth box disagree on how much of the thin
  curved tail and the stem side they include; this was not analysed
  further. Matching only requires IoU ≥ 0.3.
* **Limits of the dataset.** The generator draws only the glyph families
  it was designed with, without real engraving fonts, scan artefacts
  beyond simple noise, handwriting, or dense real layouts (cross-staff
  beams, cue notes, lyrics, tuplets). Real-score accuracy is unknown until
  a labelled real-score dataset with a compatible licence is available. No
  such dataset (and no Audiveris material) is included in the repository.
