# MaestroVision

**MaestroVision — Intelligent Sheet Music Recognition, Editing and Interactive Musical Learning.**

MaestroVision is an offline optical music recognition (OMR) application that
converts scanned scores into structured musical data, an editable digital
score, and interactive practice with a metronome, score following and
real-time performance evaluation.

> **Name and technical identifiers.** The application was previously called
> NavaSync. Internal identifiers keep that name for compatibility: the C++
> namespace `navasync`, the native library `libnavasync_c`, the C API, the
> Dart package `navasync_app`, the Android application ID, the Linux
> application ID and executable, the `navasync-cli` tool, the JSON and
> project formats (`navasync.project`, `*.nvsproj`) and stored settings keys.
> Historical development documents under `docs/` keep the former name.

The recognition engine is written in C++20,
has no server/cloud dependency, and is designed to be embedded in a Flutter
application through a C ABI and Dart FFI.

> Phase 1 (steps 1–5) implements the image-level foundation of the engine.
> Phase 2 (steps 6–10) adds recognition of the core musical symbols.
> Step 11 adds accidentals (sharp, flat, natural, double sharp, double flat)
> with their notehead association, preliminary key-signature context and
> manual correction.
> Step 12 adds barlines (single, double, final, start/end/end-start repeat,
> with repeat dots) and reconstructs measures: shared across grand staves,
> numbered across systems and pages, with inferred boundaries and pickup or
> empty measures flagged. Barlines and measure assignments can be corrected
> in the GUI.
> Step 14 detects ledger lines above and below the staves and links them
> to their noteheads. It derives an extended staff geometry (positions
> beyond the staff, with detected, manual or inferred evidence) and staff
> assignments with alternatives. All of it can be corrected in the GUI.
> Step 15 interprets the written pitch of every notehead: step, octave,
> alteration, MIDI number. It uses the clef, key signature and measure
> accidental state, keeps alternatives for uncertain cases, and supports
> manual override and verification.
> Step 16 detects augmentation dots and computes the written duration of
> every note and rest as an exact fraction of a quarter note (base type,
> dots, written and effective duration, manual tuplets), with per-measure
> capacity diagnostics and a unified `musical_data.json` for MusicXML
> preparation (GUI: duration overlays, inspector and corrections, not yet
> verified at application level).
> Step 16.5.1 exports a basic MusicXML 4.0 preview (`--musicxml[=draft|strict]`,
> `ns_session_preview_musicxml`) with a source map back to the recognised
> notes and an export report. Step 16.5.2 renders it offline to SVG with
> Verovio 6.4.1 (LGPL-3.0, dynamically linked), with a map from SVG ids and
> boxes back to the recognised notes:
> `navasync-cli score.pdf -o out --render-preview` writes
> `out/preview_page_001.svg`. In the application (16.5.3–16.5.4), **Generate
> Digital Score** (main toolbar) shows that notation in a Digital score or
> Side by side view, with diagnostics, export and selection linked to the
> recognised symbols (not yet verified in the running application; see
> `docs/STEP_16_5_PROGRESS.md`).
> Step 16.6 makes the digital score an editor:
>
> - select, insert, delete and replace notes and rests;
> - change pitch, accidental and duration;
> - drag notes vertically to change their pitch.
>
> Every edit is one engine correction (undo/redo, saved with the project, kept
> across reruns), and the score is regenerated from the corrected data. Edits
> are tested natively and in pure Dart; the graphical interaction is not yet
> verified in the running application. See
> `docs/STEP_16_6_INTERACTIVE_NOTE_EDITING.md`.
>
> Step 16.7 adds:
>
> - a musical clipboard: copy, cut, paste (insert or replace), duplicate and
>   paste at pitch;
> - score layout control: measures per system, manual system breaks, moving
>   a measure to the next or previous system, and hiding measure numbers.
>
> The engine builds the clipboard natively and keeps pitch, accidentals,
> durations and chords. Layout is written as MusicXML layout directives and
> never changes the music. Both are tested natively and in pure Dart; the
> graphical interaction is not yet verified in the running application. See
> `docs/STEP_16_7_CLIPBOARD_SCORE_LAYOUT.md`.
>
> Step 16.8 is in progress: vector handwriting, highlighting and Unicode text
> annotations are overlaid on score views, with page, measure and note anchors,
> local layers, project persistence and digital SVG export. Graphical and device
> verification is still required. See `docs/STEP_16_8_PROGRESS.md`.
>
> Step 16.9 inserts empty staff lines (systems) in the digital score: at the
> beginning, at the end, or above or below any line, with their own clef, key
> and time, and with full note editing on them. The feature is tested
> natively and in pure Dart; the graphical interaction is not yet verified.
> See `docs/STEP_16_9_STAFF_LINE_INSERTION.md`.
>
> Step 17 recognises chords (shared stems, aligned stemless heads) and splits
> simultaneous music into voices with exact per-voice onsets. Each voice is
> checked against the meter on its own. Chord and voice editing (Add Note to
> Chord, Create Chord, Separate from Chord, Move to Voice, a voice selector
> and voice colours) is available, and MusicXML is written with `<chord/>`,
> `<voice>`, `<backup>` and `<forward>`. The feature is tested natively and in
> pure Dart; the graphical interaction is not yet verified. See
> `docs/STEP_17_CHORDS_POLYPHONY.md`.
>
> Ties, tuplet recognition and audio synchronisation are out of scope so far.

## Status

| Step | Module | Branch |
|------|--------|--------|
| 1 | PDF and image import | `feature/01-pdf-image-import` |
| 2 | Image preprocessing | `feature/02-image-preprocessing` |
| 3 | Deskewing and orientation correction | `feature/03-image-deskewing` |
| 4 | Staff line detection | `feature/04-staff-line-detection` |
| 5 | Staff line removal, end-to-end pipeline, CLI | `feature/05-staff-line-removal` |
| 6 | Notehead detection and classification | `feature/06-notehead-detection` |
| 7 | Stem detection and notehead association | `feature/07-stem-detection` |
| 8 | Beam and flag detection with stem associations | `feature/08-beam-flag-detection` |
| 9 | Clef recognition and staff association | `feature/09-clef-recognition` |
| 10 | Rest detection and classification, phase-2 evaluation | `feature/10-rest-recognition` |
| 11 | Accidental recognition and interactive notehead association | `feature/11-accidental-recognition` |
| 12 | Barline detection and musical measure reconstruction | `feature/12-barline-measure-detection` |
| 14 | Ledger line detection and extended staff geometry | `feature/14-ledger-line-detection` |
| 15 | Musical pitch and octave calculation | `feature/15-pitch-octave-calculation` |
| 16.6 | Interactive musical note editing in the digital score | `feature/16.6-interactive-note-editing` |
| 16.7 | Musical clipboard and score layout control | `feature/16.7-clipboard-score-layout` |
| 16.9 | Inserting empty staff lines | `feature/16.9-staff-line-insertion` |
| 17 | Chord recognition, multi-note editing and polyphony | `feature/17-chords-polyphony` |

See [docs/architecture.md](docs/architecture.md) for the design,
[docs/recognition.md](docs/recognition.md) for symbol recognition,
[docs/evaluation.md](docs/evaluation.md) for measured recognition metrics and
[docs/dependencies.md](docs/dependencies.md) for the dependency strategy.

## Building

Requirements: a C++20 compiler (GCC ≥ 11, Clang ≥ 14, MSVC 19.30+), Python 3
(only if CMake ≥ 3.24 is not installed) and network access for the first
bootstrap.

```bash
# 1. Fetch and build pinned dependencies into third_party/ (no root needed).
tools/bootstrap_deps.sh

# 2. If the script installed its own CMake/Ninja, put them on PATH.
export PATH="$PWD/third_party/toolchain/bin:$PATH"

# 3. Configure, build and test.
cmake --preset default
cmake --build --preset default
ctest --preset default
```

Presets: `default` (RelWithDebInfo, warnings as errors), `debug`, `asan`
(AddressSanitizer + UBSan).

Dependencies installed elsewhere (system packages, vcpkg, Conan) are used if
found through `CMAKE_PREFIX_PATH`, `OpenCV_DIR`, `PDFium_DIR` and `GTest_DIR`.
PDF support can be disabled with `-DNAVASYNC_WITH_PDFIUM=OFF`.

Android: `cd app && flutter build apk --release` cross-compiles the engine and
its dependencies with the NDK (`tools/build_android_native.sh`, run by Gradle)
and packages them in the APK; see [docs/android_build.md](docs/android_build.md).

## Repository layout

```text
core/include/navasync/   public headers (common, models, document, ...)
core/src/                implementation
tests/unit/              unit tests (GoogleTest)
tests/integration/       integration tests
tests/support/           synthetic fixture generators (PDF, TIFF, PNG, JPEG)
tests/tools/             navasync-make-sample (synthetic demo scores)
tools/                   bootstrap script and navasync-cli
docs/                    architecture, algorithms, limitations
third_party/             bootstrapped dependencies (git-ignored)
```

## Using the import module

```cpp
#include "navasync/document/document.hpp"

navasync::ImportOptions options;
options.pdf_dpi = 300;                       // default
navasync::DocumentImporter importer(options);

auto doc = importer.open("score.pdf");       // PDF, PNG, JPEG or TIFF
if (!doc) { std::cerr << doc.error().describe() << '\n'; return 1; }
for (std::size_t i = 0; i < doc->pageCount(); ++i) {
  auto page = doc->loadPage(i);              // rendered lazily, page order kept
  // page->image: 8-bit grey or BGR cv::Mat; page->metadata: size, dpi, ...
}
```

All fallible APIs return `navasync::Result<T>`; no exceptions cross the API.

## Command line tool

`navasync-cli` runs the whole pipeline (import → preprocessing → deskew →
staff detection → staff removal → symbol recognition):

```bash
# Synthetic demo inputs (a skewed noisy PNG scan and a 2-page PDF).
build/default/tests/navasync-make-sample /tmp/navasync-demo

# Every intermediate image per page, PDF rendered at 200 dpi.
build/default/tools/navasync-cli /tmp/navasync-demo/sample_score.pdf \
    -o /tmp/navasync-demo/out --dpi 200 --debug

# Custom preprocessing, selected pages, no deskew.
build/default/tools/navasync-cli score.pdf -o out --pages 1,3-4 \
    --binarization sauvola --window 41 --contrast clahe --denoise median \
    --no-deskew

# Symbol recognition: selected stages, tuned parameters, overlays only.
build/default/tools/navasync-cli score.png -o out --stages noteheads,stems,beams_flags,clefs,rests,accidentals,barlines,ledger_lines \
    --overlays --min-confidence 0.5 --param notehead.opening_size=0.6 \
    --param stem.max_gap=0.4
build/default/tools/navasync-cli --list-params   # recognition parameters

build/default/tools/navasync-cli --help   # all options
```

Output layout:

```text
out/document.json                  document metadata + per-page summary
out/page-001/processed.png         staff-removed page (black ink on white)
out/page-001/staff_geometry.json   page metadata, deskew transform, staves, lines
out/page-001/01_original.png … 10_removal_comparison.png   (--debug only)
out/page-001/recognition/recognized_symbols.json     symbols (both coordinate systems)
out/page-001/recognition/symbol_relationships.json   symbol relationships
out/page-001/recognition/recognition_report.json     counts, confidences, timings
out/page-001/recognition/recognized_accidentals.json, accidental_associations.json,
                         accidental_recognition_report.json  (when step 11 ran)
out/page-001/recognition/recognized_barlines.json, recognized_measures.json,
                         symbol_measure_associations.json,
                         barline_recognition_report.json  (when step 12 ran)
out/page-001/recognition/recognized_ledger_lines.json, ledger_line_associations.json,
                         extended_staff_geometry.json, staff_assignment_report.json,
                         ledger_line_recognition_report.json  (when step 14 ran)
out/page-001/recognition/interpreted_notes.json, pitch_candidates.json,
                         pitch_recognition_report.json,
                         interpretation_report.json  (step 15, with barlines)
out/page-001/recognition/recognized_augmentation_dots.json, interpreted_rests.json,
                         duration_candidates.json, duration_recognition_report.json,
                         measure_rhythm_report.json, musical_data.json  (step 16;
                         interpreted_notes.json then carries each note's duration)
out/page-001/recognition/06_noteheads.png … 12_measures.png, 14_ledger_lines.png,
                         14_extended_staff_geometry.png, 15_pitch_interpretation.png,
                         16_duration_interpretation.png, 16_augmentation_dots.png,
                         all_detected_symbols.png  (--debug/--overlays)
```

Debug images: original, grayscale, normalized (contrast), binary, deskewed,
deskewed binary, staff overlay, staff line mask, staff-removed image and a
removal comparison (red = removed, green = protected intersections).

Exit codes: 0 success, 1 usage error (bad option or page), 2 input cannot be
opened, 3 processing or output error.

## Using the pipeline from C++

```cpp
#include "navasync/pipeline/omr_pipeline.hpp"

navasync::PipelineConfig config;
config.import.pdf_dpi = 300;
config.preprocessing.binarization = navasync::BinarizationMethod::kSauvola;
auto pages = navasync::OmrPipeline(config).processFile("score.pdf");
if (!pages) { std::cerr << pages.error().describe() << '\n'; return 1; }
for (const auto& page : *pages) {
  // page.staves.staves: geometry; page.removal.staff_removed: binary image
  std::cout << navasync::pageResultToJson(page) << '\n';
}
```
