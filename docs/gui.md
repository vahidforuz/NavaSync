# NavaSync graphical application

The desktop application (`app/`) is a Flutter front end over the C++ engine:

```text
Flutter/Dart UI ── Dart FFI ── C ABI (libnavasync_c) ── C++20 OMR engine
```

* `bindings/c_api/include/navasync/navasync_c.h` is the C ABI.
  `bindings/c_api/src/` implements it: `Session` holds one document and the
  results of every stage for each page, and `parameters.cpp` registers every
  engine parameter.
* `app/lib/src/native/` holds the Dart FFI bindings (`bindings.dart`), the
  library discovery code (`library_loader.dart`) and the asynchronous
  wrapper (`engine.dart`).

## Building and launching (Linux, the tested platform)

Prerequisites:

* the C++ dependencies from `tools/bootstrap_deps.sh` (`third_party/`);
* Flutter (tested with 3.47.6, Dart 3.13.5) with Linux desktop enabled (`flutter config --enable-linux-desktop`);
* Flutter's Linux toolchain: `clang`, `pkg-config` and the GTK 3 development
  files, e.g. on Ubuntu 24.04:
  `sudo apt-get install clang pkg-config libgtk-3-dev liblzma-dev libstdc++-12-dev`.

```bash
# From the repository root.
export PATH="$PWD/third_party/toolchain/bin:$PATH"   # CMake >= 3.24 and Ninja

# 1. Engine, C ABI and tests (also produces the test fixtures generator).
cmake --preset default
cmake --build --preset default
ctest --preset default

# 2. Desktop application. Its CMake build compiles libnavasync_c from this
#    repository and bundles it (with libpdfium.so) into build/linux/.../bundle/lib.
cd app
flutter pub get
flutter build linux --release
./build/linux/x64/release/bundle/navasync_app

# Development run (debug build; the engine is still compiled with -O2):
flutter run -d linux
```

### Finding the native library

`loadNavaSync()` uses the first of these that exists:

1. the `NAVASYNC_LIBRARY` environment variable (path of the library file);
2. `lib/libnavasync_c.so` next to the application executable (the bundle);
3. `build/{default,debug,asan}/bindings/c_api/libnavasync_c.so` in the
   working directory or one of its parents (development and `flutter test`);
4. `libnavasync_c.so` through the system loader (`LD_LIBRARY_PATH`).

No developer-specific path is compiled in. The library checks its ABI version
(`ns_abi_version()`) at load time.

## Threading, memory and errors

* Opening a document, running stages, rendering images and exporting all run
  on a background isolate (`Isolate.run`). The UI isolate only reads stage
  states, JSON, progress and logs, which the C ABI allows during a run.
* Only one run executes at a time. `ns_session_cancel()` is safe from any
  thread. The run stops **before its next stage**: a stage that has started
  always finishes, because the engine algorithms have no interruption points.
* Strings and images that the library returns are copied into Dart memory and
  released at once (`ns_string_free`, `ns_image_free`). The FFI tests and the
  C ABI tests (`tests/capi`, also run under ASan) check this ownership.
* Every C entry point catches all exceptions. Failures come back as an
  `ns_status` code plus the thread-local message from `ns_last_error()`, and
  Dart turns them into an `EngineException`.
* `NativeEngine.dispose()` cancels any run and waits for the worker isolates
  before it destroys the session.
