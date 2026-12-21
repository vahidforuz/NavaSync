# NavaSync architecture

## Goals

* Pure C++20 core, no runtime dependency on Java, Python or a server.
* Platform independent: Linux, macOS, Windows, Android, iOS.
* Embeddable: the core is a library; a C ABI (future) will expose it to Dart
  FFI. Therefore:
  * no exceptions cross the public API — every fallible call returns
    `navasync::Result<T>` (`core/include/navasync/common/result.hpp`), whose
    `ErrorCode` values are stable integers;
  * logging goes through a replaceable sink (`setLogSink`) so the host can
    forward messages (e.g. to Flutter's console);
  * all configuration lives in plain structs with defaults and `validate()`.
* Every stage is non-destructive: it reads its input by const reference and
  produces new images, so the original page and earlier stages stay available
  for debugging and for later recognition steps.

## Module overview

```text
core/include/navasync/
  common/     Result/Error, logging
  models/     plain data models shared across modules (Document, Page, ...)
  document/   import: format detection, image decoding, PDF rendering
  preprocessing/  grey conversion, contrast, denoising, binarisation
  deskewing/  skew + quarter-turn orientation detection and correction
  models/geometry.hpp  CoordinateTransform (forward/inverse affine maps)
  models/staff.hpp     StaffLine, Staff, StaffGeometry, StaffDetectionResult
  staff/      staff detection, overlay, staff line removal
  io/         JsonWriter (dependency-free JSON output)
  models/symbol.hpp    MusicalSymbol, SymbolId, SymbolRelationship, SymbolGraph
  recognition/  phase-2 symbol recognisers (notehead/, stem/, beam/, clef/,
              rest/), SymbolRecognizer,
              recognition JSON and overlays
  pipeline/   OmrPipeline (all stages), page JSON, debug artifacts
tools/navasync_cli/  navasync-cli command line front end
```

### Document import (step 1)

```text
DocumentImporter::open(path)
   ├─ validate options, stat file (missing / directory / too large)
   ├─ read bytes once (kept unmodified in memory, FNV-1a fingerprint)
   ├─ detectFormat(bytes)  — magic bytes, extension only for diagnostics
   ├─ PDF  → detail::PdfSource   (PDFium; metadata at open, pages rendered lazily)
   └─ PNG/JPEG/TIFF → detail::ImageSource (OpenCV; decoded at open,
                                           multi-page TIFF supported)
Document::loadPage(i) → Page { PageMetadata, cv::Mat (8-bit grey or BGR) }
```

* `Document` is move-only and owns its backend through
  `std::unique_ptr<detail::DocumentSource>`; PDFium handles are wrapped in
  PDFium's own RAII scopers (`ScopedFPDFDocument`, `ScopedFPDFPage`,
  `ScopedFPDFBitmap`).
* PDF pages are rendered on demand at `ImportOptions::pdf_dpi` (default 300,
  range 36–1200) into a white BGR raster. Page sizes reflect `/Rotate`.
* Raster normalisation: 16-bit → 8-bit, alpha composited onto white, so all
  downstream stages see 8-bit grey or BGR. The source bit depth and channel
  count are kept in `PageMetadata`.
* Resolution is read from PNG `pHYs`, JPEG JFIF density and TIFF
  `X/YResolution` (per IFD) by a bounds-checked header parser; when absent,
  `fallback_image_dpi` is assumed and `dpi_known` is false.
* Safety limits: `max_file_bytes` and `max_page_pixels` reject pathological
  inputs with `kResourceExhausted` instead of exhausting memory on mobile.

Error mapping: missing → `kFileNotFound`; directory/bad options →
`kInvalidArgument`; unknown magic → `kUnsupportedFormat` (or
`kCorruptedData` when the extension claims a supported format); decoder
failure, truncated or empty file → `kCorruptedData`; encrypted PDF without a
valid password → `kPasswordProtected`.

### Image preprocessing (step 2)

```text
Preprocessor::run(page.image)            (ImagePipeline of named stages)
  grayscale   BGR/BGRA/grey, 8/16-bit → 8-bit grey
  [blank-page guard: 0.1–99.9 percentile range < 24 → empty binary + warning]
  contrast    percentile stretch (default 0.5 %→0, 99 %→255) | CLAHE | none
  denoise     none (default) | median | Gaussian | bilateral
  binary_raw  Otsu (default) | adaptive mean | adaptive Gaussian | Sauvola
  binary      remove ink specks ≤ 4 px, fill paper holes ≤ 4 px (8-connected)
```

* **Binary convention** for every later stage: `CV_8UC1`, ink = 255.
* Every stage output is kept in `PreprocessingResult::stages` (debugging) and
  the main intermediates have dedicated fields (`gray`, `normalized`,
  `denoised`, `binary`). The input image is never written to.
* Thin-line preservation: the default denoiser is *none*, because a 3×3
  median erases 1-pixel staff lines (verified by a test). Speckle removal is
  done after binarisation on connected components instead, which removes
  isolated noise while leaving long thin lines intact.
* `ImagePipeline` is a reusable, generic sequence of named stages that turns
  OpenCV exceptions into `Result` errors tagged with the failing stage name.

### Deskewing and orientation (step 3)

Conventions: a positive skew angle means the lines rise to the right as
displayed (content rotated counter-clockwise); `orientation_deg` is the
clockwise quarter turn of the content relative to upright. Correction applies
the opposite rotations.

```text
Deskewer::run(binary [, gray, color])
  1. evidence points = pixels of horizontal ink runs ≥ max(8, W/150) px
     (suppresses noteheads, text, specks), deterministically subsampled
  2. skew: projection profile search. For each angle θ the points are
     projected on y·cosθ + x·sinθ; score = Σ bin² (sharpest when staff lines
     are aligned). Coarse ±10° in 0.25° steps, then ±0.25° in 0.01° steps.
     confidence = prominence (1 − median/best) × strength (peakiness)
  3. 90/270: the same search on the transposed page; vertical evidence
     > 1.5 × horizontal ⇒ the page is turned by a quarter.
  4. 180: on the upright candidate (quarter turn + skew removed), long
     horizontal lines are extracted (morphological opening) to find the staff
     extent; symbol ink in the left 10 % vs right 10 % of that extent is
     compared. Clefs, key and time signatures make the left end denser:
     ratio ≥ 1.3 ⇒ upright, ≤ 1/1.3 ⇒ upside down, otherwise a warning.
  5. one composed affine transform (quarter turn ∘ rotation), canvas enlarged
     to contain every source pixel (no clipping); exact quarter turns are
     applied losslessly with cv::rotate.
```

* Corrections are skipped (but reported) when |skew| < 0.05° or the
  confidence is below 0.3; when there is no line structure at all a warning
  is returned and the page is left untouched (`reliable = false`).
* Binary warp: nearest ∪ bilinear-at-50 % followed by a guarded one-pixel
  gap bridge, so 1-pixel staff lines stay 8-connected after rotation without
  merging parallel strokes. Grey/colour images use bilinear interpolation with
  a white border.
* `CoordinateTransform` keeps forward and inverse matrices and composes with
  `then()`, so later stages can map detections back to the original scan.

### Staff line detection (step 4)

```text
StaffDetector::detect(deskewed binary)
  1. run-length statistics: mode of vertical ink runs = line thickness t;
     mode of (ink run + following paper run) = interline d; secondary peaks
     (≥ 25 % of the main one, ≥ 25 % apart) = other staff sizes
  2. line evidence: horizontal opening, kernel 3·d_min (drops noteheads,
     stems, barlines, text and ~2·d ledger lines; keeps staff lines, beams)
  3. vertical slices of 3·d_min: rows filled ≥ 50 % form line candidates;
     candidates thicker than 2.5·t (and > d/2) are rejected (beams)
  4. groups of five equally spaced candidates (±20 %), spacing matching one
     of the interline peaks → fragments; one interior line may be missing
  5. fragments linked across ≤ 3 empty slices (same top line ±d/2, same
     spacing ±25 %); pieces merged across interruptions ≤ 20·d
  6. extents: walk outwards while ≥ 3 of 5 predicted line positions carry
     line evidence (gaps ≤ d tolerated)
  7. per-line sampling every d/2: nearest vertical run of line evidence;
     runs thicker than ~1.5·t are symbols merged with the line and are
     interpolated instead (`observed = 0`)
  8. confidence = 0.5·coverage(mean & weakest line) + 0.3·spacing
     regularity + 0.2·thickness consistency; conflicting (line-sharing)
     candidates resolved by confidence; staves < 0.35 dropped with a warning
  9. systems: consecutive staves joined by a continuous vertical ink line
     near their left end (system barline) share `system_index`
```

Model design for later stages:

* `StaffLine` stores centre samples plus an `observed` flag, so curved
  lines, gaps and positions hidden by symbols are explicit; `yAt(x)`
  interpolates.
* `Staff::yForStep(step, x)` / `stepAt(y, x)` address vertical positions in
  half-interline steps (0 = top line, 8 = bottom line, negative/above-8 =
  ledger positions): the basis of pitch calculation and ledger-line search.
* `StaffDetectionResult` keeps the page-level scale (interline, thickness,
  size candidates) needed to normalise symbol templates.
* `drawStaffOverlay()` renders lines per staff colour (interpolated parts
  grey), bounds and `S<i>/sys<j> c=<confidence>` labels.

### Staff line removal (step 5)

```text
StaffRemover::remove(deskewed binary, StaffDetectionResult)
  for every staff line, over [left − 0.25·d, right + 0.25·d]:
  1. per column: the ink pixel nearest the modelled line centre yAt(x) inside
     the band yc ± (t/2 + 1.5) is expanded into its full vertical run
  2. run ≤ max(round(t) + 1, round(1.25·t)) → pure line, removable;
     longer → a symbol crosses or touches the line: the run is kept and its
     line rows are recorded in protected_mask (noteheads, stems, barlines,
     beams, flags, rests, accidentals, clefs, ledger-line junctions)
  3. crossing reconstruction: a thin stroke (e.g. a slanted flag or slur)
     leaves the line upwards in one column and downwards within ≤ 2·t + 2
     columns along 8-connected paths that belong neither to the line's own
     runs nor to protected columns; the columns between are kept
  4. optional (trim_one_sided_contacts): where a solid symbol at least
     0.5·d wide and 0.3·d deep touches the line from one side only, only the
     line rows are removed, leaving no stub
  5. residues: connected components of what remains that lie entirely
     inside the line bands are removed as well
  staff_removed = binary − staff_mask  (binary == staff_removed ∪ staff_mask)
```

The input is never modified and the three outputs (`staff_removed`,
`staff_mask`, `protected_mask`) keep the exact pixel grid of the deskewed
page, so later symbol recognition can look up the removed line pixels under a
candidate symbol and re-add them when matching templates.

`drawRemovalComparison()` shows the kept ink in black, removed pixels in red
and protected intersections in green.

### End-to-end pipeline, artifacts and CLI (step 5)

`OmrPipeline` chains import → preprocessing → deskew (optional) → staff
detection → staff removal. `processPage()` returns a `PageResult` with every
intermediate image, the deskew `CoordinateTransform` (original ↔ deskewed
pixel coordinates), staff geometry in deskewed coordinates, removal masks,
stage-prefixed warnings and timing. Stage failures are returned as
`Result` errors whose message names the stage and page.

`pageResultToJson()` emits `navasync.page/1` JSON: page metadata,
preprocessing summary, deskew decision with forward/inverse 2×3 matrices,
every staff (bounds, interline, thickness, system, confidence, per-line
samples as `[x, y, observed]`) and removal statistics.
`documentSummaryToJson()` emits `navasync.document/1`. JSON is written by a
small locale-independent writer, so no JSON library is needed.

`writePageArtifacts()` writes `processed.png` and `staff_geometry.json`, and
in debug mode `01_original` … `10_removal_comparison.png`.

`navasync-cli` exposes the pipeline for development and support; it is a thin
front end over the same public API the future C ABI will wrap.

### Symbol recognition (phase 2)

`SymbolRecognizer` runs after staff removal on a `RecognitionInput`
(deskewed binary, staff-removed image, staff mask, staves, deskew
transform). Each stage is an independent detector with its own config and
typed result; the results are merged into a `SymbolGraph` of
`MusicalSymbol`s and `SymbolRelationship`s with deskewed and original-page
coordinates. See [recognition.md](recognition.md).

### Barlines and measures (step 12)

`BarlineRecognizer` is the last recognition stage (`RecognitionStage::kBarlines`).
It uses the earlier stages as context (stems, noteheads, clefs, accidentals)
and adds `kBarline` and `kRepeatDot` symbols to the graph. Measures are
not stored in the graph. `buildMeasures()` derives a `MeasureStructure` from
the graph, the staves and the deskew transform whenever they are needed:
artifact export, the C ABI JSON and views, the GUI. Detected and manual
barlines are therefore treated the same, and every correction (add, move,
retype, delete a barline; pin a symbol with `measure_anchor`) changes the
measures at once without a separate measure editor. Logical numbering
continues across pages: the C ABI counts the measures of earlier pages that
completed stage 12, and the CLI those of the previous pages of the run.

C ABI version 4 adds:

* stage 12 (`NS_STAGE_BARLINES`);
* views 17–18 (`NS_VIEW_BARLINES`, `NS_VIEW_MEASURES`);
* JSON kinds 12–15 (barlines, measures, symbol–measure associations,
  barline report);
* the assist action `"barline"`.

The Dart bindings check `kExpectedAbiVersion`.

### Ledger lines (step 14)

`LedgerLineDetector` runs as recognition stage 7 (C ABI stage 13) and adds
`kLedgerLine` symbols and `kLedgerLineNotehead` relationships to the graph.
The extended staff geometry (positions, evidence, staff candidates) is
derived from the corrected graph on demand, like measures. Corrections and
persistence therefore use the generic correction set, and step 15 gets one
consistent source. C ABI version 5 adds:

* stage 13 (`NS_STAGE_LEDGER_LINES`);
* views 19–20 (`NS_VIEW_LEDGER_LINES`, `NS_VIEW_EXTENDED_STAFF`);
* JSON kinds 21–25 (ledger lines, associations, extended staff geometry,
  staff assignment, report);
* the assist action `"ledger_line"`;
* `ns_session_recalculate_ledger_lines()`.

The Dart bindings check `kExpectedAbiVersion = 5`.

### Augmentation dots and durations (step 16)

Dots are recognition (`RecognitionStage::kAugmentationDots`, run last by
`SymbolRecognizer`, symbol type `augmentation_dot`, relationships
`augmentation_dot_notehead` / `augmentation_dot_rest`). Durations are derived
like pitch: `interpretDurations()` (`recognition/duration/`) fills
`InterpretedNote::duration` (no second note representation) and returns the
rests and measure rhythm (`DurationInterpretation`, `PageResult::duration`,
`interpretPageDurations()`). Exact arithmetic uses `Rational` (normalised,
overflow reported as `nullopt`). Manual durations are notehead / rest
attributes `duration_*` in the generic correction set. C ABI version 7 adds
stage 15 (`NS_STAGE_DURATION`, a recognition stage: it reruns the recognizer
with the dots and carries corrections; durations are recomputed on every
read), views 22–23, JSON kinds 30–35, `ns_session_event_duration()`,
`ns_session_duration_correction()` (set / verify / clear / add_dot /
delete_dot / associate_dot, one undoable edit each),
`ns_session_recalculate_durations()` and parameters `duration.*`, `dot.*`.
Interpreted notes carry durations once stage 15 has run. Dart only parses
(`models/duration.dart`, including `MusicalData` for `musical_data.json`);
the duration data travels in the existing page
`pitch` bundle, so projects stay backward compatible.

### Pitch interpretation (step 15)

Pitch is a derived interpretation, not recognition. `interpretPitches()`
reads the corrected graph, staves, measures, document context and extended
staff geometry, and returns `PitchInterpretation`. It is recomputed on every
read, so it follows every correction of noteheads, staves, ledger lines,
clefs, keys, accidentals and measures (also on earlier pages), with no stale
or duplicate notes. `PageResult::pitch` is filled by `interpretPagePitches()`
after `recalculateMusicalContext(s)`. Manual pitches are notehead attributes
handled by the generic correction set. C ABI version 6 adds:

* stage 14 (`NS_STAGE_PITCH`; it stores no recognition result and carries
  no corrections);
* view 21 (`NS_VIEW_PITCH`);
* JSON kinds 26–29 (interpreted notes, pitch candidates, pitch report,
  interpretation report);
* `ns_session_note_pitch()`;
* `ns_session_pitch_correction()` (set / verify / clear as one undoable
  edit);
* `ns_session_recalculate_pitches()`;
* parameters `pitch.*`.

The Dart side only parses the results (`models/pitch.dart`); it does not
compute pitches. The bindings check `kExpectedAbiVersion = 6`.

## Testing strategy

Fixtures are generated at test time by `tests/support` (a minimal PDF writer,
a bilevel TIFF writer, PNG/JPEG density injection), so the repository holds
no binary or third-party score files and tests are fully deterministic.

`tests/support/synthetic_score.*` renders complete synthetic score pages
(staves with clefs, key and time signatures, filled/hollow noteheads, stems,
beams, flags, rests, accidentals, ledger lines, barlines, optional grand-staff
braces, interrupted or wavy staff lines, several staff sizes) together with
**ground-truth masks** separating staff-line pixels from symbol pixels, plus
deterministic degradations (salt-and-pepper, Gaussian noise, low contrast,
uneven illumination, rotation). Tests measure precision/recall/F1 against the
ground truth (`tests/support/metrics.hpp`) instead of eyeballing outputs.

Phase 2 uses `tests/support/labeled_score.*`, which labels every drawn symbol
(class, exact box, staff, relationships), and `symbol_metrics.hpp` for
one-to-one matching (TP/FP/FN, precision, recall, F1, accuracy, IoU).

## Reference material

Audiveris (AGPL-3.0) is used only as an architectural and algorithmic
reference (e.g. its sheet → staff → symbol pipeline). No Audiveris source code
is copied or translated into NavaSync.

## MusicXML preview (step 16.5.1)

`core/src/notation/musicxml.cpp` turns the corrected native data of one or
more pages (staves, measures, effective context, notes with durations,
rests, the graph for shared-stem chords) into MusicXML 4.0, a source map and
an export report, without a JSON round trip. Callers:

* the CLI, with `--musicxml`;
* the C ABI, with `ns_session_preview_musicxml` and
  `ns_session_export_preview` (ABI 8), and document export;
* Dart, with `Engine.previewMusicXml` and `models/preview.dart`.

Progress and limitations: `docs/STEP_16_5_PROGRESS.md`.

## Notation rendering (step 16.5.2)

The MusicXML preview is rendered to SVG in process by Verovio 6.4.1
(`core/src/notation/verovio_renderer.cpp`, behind the `ScoreRenderer`
interface in `score_renderer.hpp`; CMake option `NAVASYNC_WITH_VEROVIO`):

```
corrected native data → exportMusicXml → MusicXML (+ source map)
                     → Verovio → SVG pages (+ bounding boxes) → render map
```

Rendering reads only the MusicXML. The SVG ids are the MusicXML ids, and
the render map links them to the native note, rest and notehead ids with
the rendered page and box. Callers:

* the CLI, with `--render-preview`;
* the C ABI, with `ns_session_render_preview` and related functions
  (ABI 9);
* Dart, with `Engine.renderPreview` and the `RenderedScore` model.

Dependency and license: `docs/dependencies.md`.

## Digital score workspace (steps 16.5.3–16.5.4)

```text
AppState ── PreviewController (state/preview_controller.dart; pure logic)
   │           status, mode, render config, result + source revision
   │  generatePreview (state/preview_ops.dart)
   │     Engine.previewMusicXmlAsync ─┐ worker isolates (FFI, no UI blocking)
   │     Engine.renderPreviewAsync  ──┘ → navasync.preview_render/1 + SVG pages
   └─ DigitalScorePane (ui/digital_score.dart)
         SvgScene (preview/svg_scene.dart): Verovio SVG subset → dart:ui paths
         tap → RenderedScore.hit → source symbol → AppState.select
```

* The native corrected recognition stays authoritative. MusicXML and SVG are
  derived and regenerated; they are never edited and never saved in projects
  (only the preview settings are).
* SVG display needs no Flutter package. `svg_scene.dart` draws the subset
  Verovio writes: nested viewBox, `use`, paths, polygons, ellipses and text.
  Anything else is counted as "not drawn" in the diagnostics.
* A render records `recognitionRevision`, which is built from the page and
  correction revisions that every stage run, correction, undo and redo
  bumps. A later revision marks it Outdated. A render overtaken by a newer
  one, or by a document change, is discarded.
* The MusicXML export and the render receive the same request (policy,
  `omission_marks`). The policy actually used is read back from the export
  report.

## Musical editing (step 16.6)

The digital score edits the engine's data, never its derived files.
`Session::musicEdit` (`bindings/c_api/src/music_edit_session.cpp`, C ABI
`ns_session_music_edit`, ABI 10) turns each request into one
`CorrectionEditor` transaction.

- **Recognised notes and rests** get pitch, duration and `written_accidental`
  override attributes.
- **Inserted events** are `kMusicalEvent` symbols (`E` ids, empty box, no
  confidence). The pitch stage appends them through `appendInsertedNotes`
  (`core/src/correction/music_edit.cpp`); the duration stage reads inserted
  rests like recognised rests.

Undo/redo, project persistence (correction set) and rerun reconciliation are
the existing correction mechanisms. Restoration keeps inserted ids
(`CorrectionDraft::add(..., preferred)`).

On the Dart side:

- `MusicEditOps` (state) sends the requests;
- `ScoreEditController` (pure) holds tools, selection rules and the drag
  state machine;
- `SvgScene.staffRegions` provides the rendered staff geometry for snapping,
  mapped to native staves and measures through the preview source map.

Details: `docs/STEP_16_6_INTERACTIVE_NOTE_EDITING.md`.

## Musical clipboard and score layout (step 16.7)

**Clipboard.** `copy`, `cut`, `paste`, `duplicate` and `validate_clipboard`
are additional `ns_session_music_edit` ops. They are dispatched to
`Session::musicClipboard` in `bindings/c_api/src/music_clipboard_session.cpp`.
The ABI stays 10; the JSON is additive.

- Copy produces `navasync.music_clipboard/1`: absolute pitches, written
  accidentals, durations, relative measures and staves, and chord groups. It
  holds no ids or image data.
- Paste creates `kMusicalEvent` symbols in one `CorrectionDraft`
  transaction.
- Chord groups become `event_chord` attributes. `eventChordKey`
  (`core/src/correction/music_edit.cpp`) makes the duration stage and the
  MusicXML exporter treat each group as one chord.

**Layout.** `ScoreLayout` (`core/include/navasync/notation/musicxml.hpp`) is
an export option.

- `layoutSystemStarts` applies the precedence (manual break, then
  per-system override, then measures per system, then automatic) to stable
  `p<page>:<measure id>` keys.
- The exporter writes `<print new-system>` and `<measure-numbering>`
  elements.
- The renderer (`score_renderer.cpp`) runs Verovio with
  `breaks: "smart"` and `breaksSmartSb: 0`, and reports rendered systems
  read from the SVG. When a fixed count is not achieved, the session widens
  the layout page.

On the Dart side, `ScoreLayoutConfig` is part of `RenderConfig`, so it is
persisted with the preview settings. `ScoreHistory` (pure) joins music and
layout undo in the score pane.

Details: `docs/STEP_16_7_CLIPBOARD_SCORE_LAYOUT.md`.

## Score annotations (step 16.8, partial)

The C++ engine remains authoritative for all musical events and MusicXML. Annotations are a separate Dart project model in `app/lib/src/models/annotations.dart`, saved as an optional `annotations` object in the existing version 2 project JSON. The object has its own schema version. The application rejects an unknown annotation schema to avoid overwriting it and warns when individual malformed records are skipped.

The Flutter canvas overlays imported image pages and Verovio SVG pages without modifying the underlying documents. Page anchors use normalized page coordinates. Measure anchors use existing `p<source page>:<measure ID>` keys and the rendered `StaffSlot` geometry. Note anchors use existing stable source symbol IDs and `RenderedScore.entries` boxes. Original, processed recognition and digital coordinate spaces remain separate. Unresolved anchors stay in the project. Annotation undo/redo is a separate in-memory journal from native correction and score layout history. No FFI call occurs per pointer event.

Digital SVG annotations are added to separate exported SVG files after the native export. The native MusicXML and clean SVG remain untouched. Imported image and PDF pages can be exported as PNG with annotations through the existing view PNG export. See `docs/STEP_16_8_SCORE_ANNOTATIONS.md` for status and limitations.

## Microphone pitch detection (step 23)

Audio is a separate module: the static library `navasync_audio` (`core/include/navasync/audio/`, `core/src/audio/`). It has no OpenCV dependency and shares no state with OMR, rendering or the metronome.

The pipeline runs a capture backend (AAudio on Android, PulseAudio on Linux and WSLg, both loaded at runtime) on a worker thread, then a bounded queue, then an analysis thread. There, `PitchDetector` applies conditioning, gating, YIN or MPM through the `PitchAlgorithm` interface, octave correction, smoothing and stability classification. A `NoteTracker` then builds note events. The `ns_pitch_*` C ABI (ABI 13) exposes bounded frame and event queues, which Dart polls at 30 Hz for the Pitch Detection Lab (`app/lib/src/pitch/`, `app/lib/src/ui/pitch_lab/`). Raw audio is never persisted. The pipeline ends at note events, which a later score-following step can consume. See `docs/STEP_23_PITCH_DETECTION.md`.

## Real-time performance evaluation (step 24)

The evaluator is the static library `navasync_practice` (`core/include/navasync/practice/`, `core/src/practice/`). It depends on `navasync_audio` types only: no OpenCV, no OMR and no rendering. `PerformanceEvaluator` aligns detected notes from the step 23 `NoteTracker` with expected notes. Expected notes are built in Dart from the Follow Score timeline (`app/lib/src/practice/practice_timeline.dart`). The evaluator issues provisional, then final, verdicts with revisions, and computes the summary.

The `ns_practice_*` C ABI (ABI 14) attaches a session to the existing `ns_pitch_detector` through a tap, called in the detector's publish path, and to an `ns_metronome`, whose workers record heard-time clock samples. There is no second capture or detection path. A process-wide guard allows only one microphone session. The lock order is detector, then practice, then the metronome registry, then the metronome.

In Dart, `PerformanceController` (owned by `AppState`) runs the lifecycle and polls at 25 ms. It locks music edits during a session. A separate overlay painter draws the feedback, so the notation, OMR results, annotations and MusicXML are never changed. See `docs/STEP_24_PERFORMANCE_EVALUATION.md`.
