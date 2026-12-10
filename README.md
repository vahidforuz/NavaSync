# NavaSync

NavaSync is an offline optical music recognition (OMR) engine that converts
scanned scores into structured musical data. The engine is written in C++20,
has no server/cloud dependency, and is designed to be embedded in a Flutter
application through a C ABI and Dart FFI.

> Phase 1 (this branch series) implements the image-level foundation of the
> engine. Symbol recognition, MusicXML export, editing and audio
> synchronisation are out of scope for this phase.

## Status

| Step | Module | Branch |
|------|--------|--------|
| 1 | PDF and image import | `feature/01-pdf-image-import` |
| 2 | Image preprocessing | `feature/02-image-preprocessing` |
| 3 | Deskewing and orientation correction | `feature/03-image-deskewing` |
| 4 | Staff line detection | `feature/04-staff-line-detection` |
| 5 | Staff line removal, end-to-end pipeline, CLI | `feature/05-staff-line-removal` |

See [docs/architecture.md](docs/architecture.md) for the design and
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

`navasync-cli` runs the whole phase-1 pipeline (import → preprocessing →
deskew → staff detection → staff removal):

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

build/default/tools/navasync-cli --help   # all options
```

Output layout:

```text
out/document.json                  document metadata + per-page summary
out/page-001/processed.png         staff-removed page (black ink on white)
out/page-001/staff_geometry.json   page metadata, deskew transform, staves, lines
out/page-001/01_original.png … 10_removal_comparison.png   (--debug only)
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
