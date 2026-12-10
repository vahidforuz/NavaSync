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

## Reference material

Audiveris (AGPL-3.0) is used only as an architectural and algorithmic
reference (e.g. its sheet → staff → symbol pipeline). No Audiveris source code
is copied or translated into NavaSync.
