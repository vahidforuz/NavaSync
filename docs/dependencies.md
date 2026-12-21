# Dependencies

All versions are pinned and verified by SHA-256 in `tools/bootstrap_deps.sh`.
The script installs into `third_party/` (git-ignored) without root access.

| Dependency | Version | Use | License |
|-----------|---------|-----|---------|
| OpenCV | 4.10.0 (core, imgproc, imgcodecs; static; bundled libpng/libjpeg-turbo/libtiff/zlib) | image I/O and processing | Apache-2.0 |
| PDFium | chromium/8206 prebuilt by [bblanchon/pdfium-binaries](https://github.com/bblanchon/pdfium-binaries) | PDF rasterisation | BSD-3-Clause / Apache-2.0 |
| GoogleTest | 1.15.2 | tests only | BSD-3-Clause |
| Verovio | 6.4.1 (shared library, MusicXML input only; fonts in `share/verovio`) | notation rendering of the MusicXML preview (step 16.5.2) | LGPL-3.0-or-later |
| CMake / Ninja | 3.31.6 / 1.11.1.4 (pip, only if no CMake ≥ 3.24) | build | BSD-3-Clause / Apache-2.0 |

Step 23 (microphone pitch detection) adds **no new dependency**. YIN, MPM and
the FFT are implemented in `core/src/audio/`. Audio capture loads system
libraries at runtime with `dlopen`: AAudio (`libaaudio.so`, Android NDK
system library) and PulseAudio (`libpulse-simple.so.0` / `libpulse.so.0`,
LGPL-2.1+, system library, not distributed). The Android microphone
permission uses only the platform SDK. Spotify Basic Pitch (Apache-2.0) was
evaluated with a separate developer-only Python environment
(`tools/basic_pitch_eval.py`) and is **not** a dependency; see
`docs/step23/basic_pitch_investigation.md`.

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

## Verovio (notation rendering)

* **What it does:** renders the step 16.5 MusicXML preview to SVG in
  process; there is no server or network access.
* **Integration:**
  * built from the pinned release tarball
    (`version-6.4.1`, SHA-256 checked) by `tools/bootstrap_deps.sh` with
    `BUILD_AS_LIBRARY=ON` (shared `libverovio.so`);
  * Humdrum, PAE, ABC, GABC and DARMS input are disabled, which saves build
    time and size; MusicXML stays on;
  * build time is about 4 min on 8 cores;
  * on Linux x86-64, `libverovio.so` is 12.5 MB (unstripped) and
    `share/verovio` (SMuFL fonts: Leipzig, Bravura, Leland, ...) 12 MB.
* **CMake:** the option `NAVASYNC_WITH_VEROVIO` (default ON) finds it under
  `third_party/install/verovio` (`NAVASYNC_VEROVIO_PREFIX`). With the
  option OFF the engine builds without rendering, and the render calls
  return "unsupported". Skip it in the bootstrap with
  `NAVASYNC_SKIP_VEROVIO=1`.
* **Runtime resources:** the data directory (fonts) is required. It is
  looked up in this order: the `resource_path` request field, the
  `NAVASYNC_VEROVIO_DATA` environment variable, then the build-time path. A
  distributed app must ship `share/verovio` (at least the chosen font and
  `Bravura` files) and pass its location.
* **License:** LGPL-3.0. NavaSync links it dynamically, so it can be
  replaced. A distribution must:
  * ship its license and notices;
  * offer its source (the unmodified release tarball);
  * allow relinking.

  This is straightforward on Linux, Windows, macOS and Android (separate
  `.so`). On iOS, dynamic frameworks are needed: static linking into an
  App Store binary does not meet LGPL relinking without extra steps.
  Review this before a mobile release.
* **Mobile:** Verovio supports Android (`BUILD_AS_ANDROID_LIBRARY`) and iOS
  (Xcode project, Swift package) builds. These have not been built or
  tested for NavaSync.
* **Thread safety:** Verovio keeps logging state globally. NavaSync
  serialises all Verovio calls behind one process-wide mutex
  (`core/src/notation/verovio_renderer.cpp`).


## Step 24 (performance evaluation)

No new dependency. The evaluator is plain C++20 on top of the step 23 audio module. The Dart side reuses `ffi`, `file_selector` and `shared_preferences`, which were already used.
