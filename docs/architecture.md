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

## Testing strategy

Fixtures are generated at test time by `tests/support` (a minimal PDF writer,
a bilevel TIFF writer, PNG/JPEG density injection), so the repository holds
no binary or third-party score files and tests are fully deterministic.

## Reference material

Audiveris (AGPL-3.0) is used only as an architectural and algorithmic
reference (e.g. its sheet → staff → symbol pipeline). No Audiveris source code
is copied or translated into NavaSync.
