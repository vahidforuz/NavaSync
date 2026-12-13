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
