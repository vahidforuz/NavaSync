# Dependencies

All versions are pinned and verified by SHA-256 in `tools/bootstrap_deps.sh`.
The script installs into `third_party/` (git-ignored) without root access.

| Dependency | Version | Use | License |
|-----------|---------|-----|---------|
| OpenCV | 4.10.0 (core, imgproc, imgcodecs; static; bundled libpng/libjpeg-turbo/libtiff/zlib) | image I/O and processing | Apache-2.0 |
| PDFium | chromium/8206 prebuilt by [bblanchon/pdfium-binaries](https://github.com/bblanchon/pdfium-binaries) | PDF rasterisation | BSD-3-Clause / Apache-2.0 |
| GoogleTest | 1.15.2 | tests only | BSD-3-Clause |
| CMake / Ninja | 3.31.6 / 1.11.1.4 (pip, only if no CMake ≥ 3.24) | build | BSD-3-Clause / Apache-2.0 |

## Why PDFium

* Same renderer as Chrome and Android's `PdfRenderer`: high fidelity on
  scanned scores (JBIG2, CCITT, JPEG2000, DCT images) and vector engravings.
* Permissive license (unlike MuPDF/AGPL or Poppler/GPL), which matters for an
  app store distributed Flutter application.
* Prebuilt binaries exist for every target platform: Android (arm, arm64,
  x86, x64), iOS (device + simulator, XCFramework), macOS (x64, arm64),
  Windows (x86, x64, arm64) and Linux (x64, arm64, musl). The bootstrap script
  maps Linux and macOS hosts; for mobile cross-builds, download the matching
  archive and set `PDFium_DIR`.
* PDFium is not thread-safe; NavaSync serialises all PDFium calls behind one
  process-wide mutex (`core/src/document/pdf_source.cpp`).

The V8/XFA-less variant is used: no JavaScript execution, smaller binary.

## Why OpenCV (minimal static build)

Only `core`, `imgproc` and `imgcodecs` are built, with the third-party codecs
bundled and IPP/OpenCL/TBB disabled, which keeps the build reproducible and
offline after the first download. The same module list builds for Android
(NDK toolchain) and iOS (`platforms/apple/build_xcframework.py`).

## System packages (alternative)

On Debian/Ubuntu with root access the bootstrap can be replaced with:

```bash
sudo apt-get install cmake ninja-build libopencv-dev libgtest-dev
```

PDFium is not packaged by most distributions; use the prebuilt archive.
