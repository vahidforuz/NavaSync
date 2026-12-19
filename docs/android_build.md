# Android build: native engine integration

The Android APK packages the same C++20 engine as the Linux desktop build
(`libnavasync_c.so`, loaded by Dart FFI), cross-compiled with the Android NDK.
Nothing built for the desktop is reused.

## Building the APK

Prerequisites: Android SDK with NDK **28.2.13676358** (the version Flutter's
Gradle plugin selects), Flutter, and the host tools from
`tools/bootstrap_deps.sh` (CMake ≥ 3.24 and Ninja in `third_party/toolchain`).

```sh
cd app
flutter build apk --release                                # arm64-v8a, armeabi-v7a, x86_64
flutter build apk --release --target-platform android-arm64   # one ABI (faster)
flutter build apk --release --split-per-abi                # one APK per ABI
```

Gradle runs `tools/build_android_native.sh` before `preBuild`
(`app/android/app/build.gradle.kts`, task `buildNavaSyncNative`) for the ABIs
Flutter targets. The first build compiles OpenCV and Verovio for every ABI
(about 15–25 minutes per ABI); later builds are incremental. The native step
can be run alone:

```sh
tools/build_android_native.sh                       # all three ABIs
tools/build_android_native.sh --abi arm64-v8a --jobs 2
```

`-Pnavasync.abis=arm64-v8a,x86_64` overrides the ABI list. The default
parallelism is at most 4 jobs (`--jobs`, `NAVASYNC_ANDROID_JOBS`), which
fits a WSL2 VM with ~8 GB of RAM next to the reduced Gradle heap in
`app/android/gradle.properties`.

## What is packaged

| File (per ABI, `lib/<abi>/`) | Origin |
| --- | --- |
| `libnavasync_c.so` | NavaSync core + C API (OpenCV 4.10.0 core/imgproc/imgcodecs linked statically, symbols hidden; only `ns_*` exported) |
| `libverovio.so` | Verovio 6.4.1, built from source as a shared library (LGPL-3.0, linked dynamically as on the desktop) |
| `libpdfium.so` | PDFium chromium/8206, bblanchon/pdfium-binaries Android build, SHA-256 pinned |
| `libc++_shared.so` | NDK C++ runtime shared by the two C++ libraries above |

Assets: `verovio.zip` + `verovio.sha256` (Verovio's music fonts).
`MainActivity` unpacks them into the app's private storage on first start (and
again only when the hash changes) and sets `NAVASYNC_VEROVIO_DATA`, which the
engine reads in `makeScoreRenderer`. The desktop keeps the compiled-in path.

Supported ABIs: **arm64-v8a** (primary; e.g. Samsung Galaxy A21),
**armeabi-v7a** (32-bit ARM with NEON, older phones), **x86_64** (emulators).
x86 (32-bit) is not built, as Flutter no longer targets it. Minimum API level:
24 (Flutter's default). All libraries use 16 KB ELF segment alignment.

The build script fails if a staged library needs a library that is neither
packaged nor an Android system library, if `ns_abi_version` is not exported,
or if a staged library imports any `_Unwind_*` symbol from another library.

## Exception unwinding (C++ runtime)

Every C++ library unwinds with its **own private copy of the NDK libunwind**
(the NDK model for `c++_shared`); `libc++_shared.so` exports
`__cxa_*`/`__gxx_personality_v0` but no `_Unwind_*`. The prebuilt
`libpdfium.so`, however, exports a complete `_Unwind_*` API from Chromium's
libunwind. Because the NDK driver appends `-l:libunwind.a` after all user
libraries, `libnavasync_c.so` used to bind `_Unwind_Resume` to PDFium's copy.
Any C++ exception unwinding through the engine, even one caught inside
OpenCV, then crashed with `SIGBUS (BUS_ADRALN)` at `0xaaaa…`: PDFium's
unwinder passed its context to libc++'s personality routine, which expects
the NDK libunwind's layout. `bindings/c_api/CMakeLists.txt` therefore names
the NDK `libunwind.a` explicitly in the link options (`_Unwind_*` defined
locally, hidden by `--exclude-libs,ALL`). Check with:

```sh
$NDK/llvm-nm -D build/android/jniLibs/arm64-v8a/libnavasync_c.so | grep _Unwind_   # must print nothing
```

OpenCV is built with `PARALLEL_ENABLE_PLUGINS=OFF`: a static Android build
cannot load parallel-backend plugins, and probing for them threw (and caught)
a `cv::Exception` on the first parallel OpenCV call in every process.

Engine diagnostics are mirrored to logcat: `adb logcat -s NavaSync`.
Gradle fails if `libnavasync_c.so` is missing for a targeted ABI.

## Dart loading

`lib/src/native/library_loader.dart` opens the library on Android with
`DynamicLibrary.open('libnavasync_c.so')` only. The system linker resolves it,
and its dependencies, in the app's native library directory. The desktop
search (environment variable, bundle `lib/`, repository build trees) is not
used on Android. The ABI version check is unchanged.

## Platform services

* **Metronome audio**: AAudio (Android 8+, loaded at run time). On Android 7
  the visual metronome works and audio reports an error, as before.
* **Opening files**: the system picker (`file_selector`) copies the document
  into the cache; NavaSync keeps a copy in private storage
  (`files/documents/`) so that projects and Recents survive cache clean-up.
* **Projects** are saved in private storage (`files/projects/`) and listed in
  Recents; any `.nvsproj` can still be opened from the picker.
* **Exports** (PDF, PNG view, MusicXML/SVG and recognition exports) are
  written to a staging file or folder and copied, through the Storage Access
  Framework, to the document or folder chosen in the system dialog. No storage
  permission is requested.
* **Status bar**: on Android and iOS every route is laid out below the status
  bar and display cutouts (`MobileSystemInsets` in `lib/main.dart`).

## Verifying an APK

```sh
unzip -l app/build/app/outputs/flutter-apk/app-release.apk | grep 'lib/.*\.so'
NDK=$ANDROID_HOME/ndk/28.2.13676358/toolchains/llvm/prebuilt/linux-x86_64/bin
$NDK/llvm-readelf -d build/android/jniLibs/arm64-v8a/libnavasync_c.so | grep NEEDED
$NDK/llvm-nm -D --defined-only build/android/jniLibs/arm64-v8a/libnavasync_c.so | grep ' ns_'
```
