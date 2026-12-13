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
  Flutter also needs CMake and Ninja on `PATH`. The copies in
  `third_party/toolchain/bin` work, as do the `cmake` and `ninja-build`
  packages. `flutter doctor` lists anything still missing.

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

## Project format

A project (`*.nvsproj`) is a UTF-8 JSON file. Saves are atomic: the file is
written to a temporary file in the same folder, then renamed.

```text
{
  "format": "navasync.project",      // anything else is rejected
  "version": 2,                      // 1 is still read (no corrections); newer versions are rejected
  "saved_at", "engine_version", "app_version",
  "document": { "path", "relative_path" (to the project file), "content_hash",
                "page_count", "source_format" },
  "parameters": { name: value },     // only the non-default engine parameters
  "pages": [ { "index", "status" (navasync.page_status/1),
               "page" (geometry), "symbols", "relationships", "report",
               "corrections" (navasync.correction_set/1, version 2),
               "ledger" (optional, step 14: extended_staff_geometry,
                         staff_assignment, ledger_lines),
               "pitch" (optional, step 15: interpreted_notes,
                        pitch_candidates, pitch_report; step 16 adds
                        interpreted_rests, duration_candidates,
                        duration_report, measure_rhythm,
                        augmentation_dots) } ],
  "workspace": { theme, primary_view, secondary_view, side_by_side, overlays,
                 overlay_opacity, visible_kinds, min_confidence,
                 low_confidence_threshold, panel sizes and visibility,
                 current_page, selected_stage }
}
```

When a project is opened:

* the document is looked for at `path`, then at `relative_path`. If both are
  missing, the user is asked to locate it;
* the saved parameters are applied before anything runs;
* results are restored **only** if the document's content hash and page
  count still match. Otherwise the project opens with a warning and no
  results;
* restored results are marked *restored*. They can be viewed, inspected and
  exported, but intermediate images are not stored, so the processed views
  need a re-run. A re-run replaces restored results with live engine
  results. The page's manual corrections are reconciled with them (see
  `docs/correction.md`, *Persistence and reprocessing*);
* corrupted, foreign or newer files produce an error dialog, and the open
  session is left untouched.

The parsing, the atomic save and the error handling are tested in
`app/test/project_test.dart`.

## Durations (step 16)

The pipeline panel has a *Duration* tile (step 16, engine stage 15). Running
it reruns recognition with the augmentation dot detector, keeping the
corrections. When selected, the tile shows:

* resolved notes and resolved rests, separately;
* ambiguous, unresolved, unsupported and manual durations;
* the number of dots, and how many of them are ambiguous;
* measure diagnostics by status. Measures marked `not_sequential` (likely
  several voices) are never shown as overfilled;
* chips that jump to uncertain or manual events;
* a *Recalculate* button.

Overlay layers, each with its own toggle:

* *Duration status*: a frame around uncertain or manual durations. Dashed
  means ambiguous or unresolved; colour encodes the status (blue for manual).
* *Duration labels*: "C4 — Quarter", "F#4 — Dotted eighth", "Rest — Half".
  A trailing `*` means manual and `?` means uncertain.
* *Augmentation dots*: the dot boxes, with dashed links to their notes when
  a dot or a note is selected.

These layers can be shown together with the pitch layers.

The inspector:

* **Note or rest selected:** shows the duration, with exact fractions from
  the engine, the evidence ids, the measure, the time signature and the
  measure rhythm, the candidates and the warnings. In correction mode, it
  has the type, dots and tuplet selectors (full measure and multi-measure
  for rests), *Set*, *Verify* and *Restore*, *Add dot* and *Delete dot*.
* **Dot selected:** shows the notes or rests it belongs to, with *Keep …*
  when the association is ambiguous, and *Delete dot*.
* **Dot and note or rest selected together** (Shift+click): offers
  *Link dot … to …*.

All of these call `ns_session_duration_correction`. The Dart models in
`models/duration.dart` (`NoteDuration`, `InterpretedRest`, `MeasureRhythm`,
`DurationInterpretation`, `MusicalData`) only parse engine JSON, and
durations are never computed in Dart. Older projects without duration data
still load.

Not verified at application level: the overlays, the inspector, the
correction controls and the tile were checked only by `flutter analyze` and
by the pure model tests (`test/duration_model_test.dart`).

## Export

*File → Export recognition results…* writes one `page-NNN/` folder per page:

* `processed.png`, `staff_geometry.json` and `page_status.json`;
* `recognition/recognized_symbols.json`, `symbol_relationships.json` and
  `recognition_report.json`;
* optionally, the original page, the intermediate images and the engine's
  overlay images;
* a `document.json` alongside the page folders.

For restored pages it writes the saved JSON. Pages that have not reached
staff removal are skipped, and the dialog lists them.

*Export current view with overlays (PNG)…* renders the current view at full
resolution with the GUI overlays and filters as they are set.

## Tests

```bash
cd app
flutter analyze
flutter test            # 35 tests; needs the C++ default build (see above)
```

`test/real_scores_test.dart` drives the whole GUI workflow on real scores. It
skips itself unless `tools/fetch_test_scores.sh` has been run. That script
downloads public-domain and CC BY-SA scores from the Mutopia Project into
`test-scores/` (git-ignored, SHA-256 checked) and derives scanned, low-res
and rotated variants. The test writes the recognition statistics to
`test-scores/gui_e2e_report.json`. It records recognition quality but does
not assert it.
