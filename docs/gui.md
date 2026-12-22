# MaestroVision graphical application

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

**Rebuild the bundle after pulling engine or Dart changes.** An old
`build/linux/x64/release/bundle` carries its own matching older Dart code and
`lib/libnavasync_c.so`, so it starts without any error but shows the older
pipeline (for example only Steps 1–13). `flutter build linux --release`
refreshes both. See `docs/OMR_PIPELINE_AUDIT_REPORT.md`.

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

## Digital score (step 16.5)

- **Generate Digital Score** (main toolbar, right of the Correct chip and
  the mode selector) exports the corrected musical data as MusicXML (draft
  by default) and renders it offline with Verovio on a worker isolate.
  - It needs Step 16 on at least one page in scope.
  - Unresolved durations or contexts do not disable it.
- **Mode selector:**
  - *Original*: the page without overlays.
  - *Recognition*: the existing views and overlays.
  - *Digital score*: the rendered notation.
  - *Side by side*: the recognition view on the left, the digital score on
    the right, with independent zoom and pan.
- **Pane toolbar:**
  - status;
  - Regenerate;
  - rendered page ◀ n / N ▶;
  - zoom, Fit width, Fit page;
  - Export (MusicXML, or MusicXML + SVG pages and render reports);
  - settings: draft or strict, all pages or current page, automatic
    regeneration;
  - diagnostics: recognised, exported, rendered and omitted counts,
    unresolved pitches and durations, provisional staff-measures, warnings.
- **Banners:**
  - draft: "Draft score — recognition is incomplete…";
  - Outdated, with a Regenerate button.
- **Selection:**
  - clicking a rendered note or rest selects its recognised symbol on its
    scanned page, and the inspector shows pitch and duration;
  - selecting a symbol highlights its rendered counterpart.
- **Corrections** are made as usual and mark the score Outdated.
- **Statuses:**
  - Not generated, Generating MusicXML, Rendering, Ready, Ready with
    warnings;
  - *No renderable musical events*: recognised noteheads gave no rendered
    note. The explanation is shown and the page stays viewable;
  - Outdated, Failed.
- **Diagnostics (ⓘ):**
  - export policy;
  - noteheads; pitches resolved, with alternatives, unknown; resolved
    durations;
  - exportable, exported, rendered and omitted notes; provisional
    staff-measures;
  - omitted notes and rests grouped by reason. Clicking one selects its
    symbol on the scanned page.
- **Omission marks:** "N omitted" above measures is off by default (setting
  ⚙ *Show "N omitted" marks in the score*).
- **Icons:** toolbar icons are Material icons.
  - The release build tree-shakes the icon font.
  - If icons show stray (for example CJK) characters after an update, the
    build reused a stale font: `rm -rf app/build/flutter_assets` (or
    `flutter clean`) and rebuild.
  - `flutter test test/bundle_icons_test.dart` checks the built bundle.

## Editing the digital score (step 16.6)

When Step 16 has completed on the page, a second toolbar row appears in the
digital score pane:

- Tools: **Select**, **Pan**, **Insert note**, **Insert rest**.
- Edits: Replace, Convert to rest/note, Delete.
- Pitch: step, semitone and octave up and down.
- Settings: duration, accidental and dots.
- History and files: Undo, Redo, Save.
- View: clean black-and-white score or editing colours.

A musical property inspector on the right shows the selection, with "Mixed"
for values that differ.

**Selection**

- Click, Ctrl-click (toggle), Shift-click (range) or drag a rectangle on
  empty space.
- Ctrl+A selects all; Escape clears the selection.
- The selection is shared with the scanned page.

**Dragging**

- Press a selected note and drag it vertically: a ghost note, ledger lines and
  the proposed pitch follow the pointer, snapped to lines and spaces.
- Release commits one undoable edit; Escape cancels.
- Several selected notes move together by the same number of steps, each with
  its own clef. If any note would become invalid, nothing moves.

**Inserting**

- With an insert tool, a ghost follows the pointer on the staff.
- Click to insert after the event on the left (or before the first one, or in
  an empty measure).

**Keyboard** (only while the score has focus)

| Keys | Action |
|---|---|
| Delete or Backspace | Delete |
| Up / Down | One step |
| Shift+Up / Shift+Down | Semitone |
| Ctrl+Up / Ctrl+Down | Octave |
| Ctrl+Z | Undo |
| Ctrl+Shift+Z or Ctrl+Y | Redo |
| Ctrl+S | Save |

**Context menu** (right-click on a note or rest): Edit Pitch, Change
Duration, Change Accidental, Replace Note, Convert, Insert Before/After,
Delete, Verify, Restore Automatic Recognition.

The score is regenerated automatically 300 ms after each edit.

## Clipboard and score layout (step 16.7)

**Clipboard**

- Editing toolbar: Copy, Cut, Paste, a Paste mode selector (Insert or
  Replace) and Duplicate.
- Shortcuts: Ctrl/Cmd+C, X, V and D, active only while the score has focus.
- Note context menu: Copy, Cut, Paste Before, Paste After, Paste Replace,
  Paste at Pitch… and Duplicate.

**Pasting in Insert mode**

- A banner shows the clipboard content and the target. The measure under the
  pointer is tinted, and a marker shows the insertion point: blue when valid,
  red with the engine's reason when not.
- Click to paste, or press Escape to cancel.
- The pasted events become the selection.

**Score Layout** (toolbar button, or right-click empty staff space)

- Measures per system: Automatic, 1, 2, 3, 4, 5, 6, 8 or Custom.
- Show measure numbers.
- Apply and Reset.
- Commands for the selected measure: start a new system, remove a break, and
  move to the next or previous system.
- The rendered systems, compared with the request.

Layout changes are undoable with Ctrl+Z and never change the music.

See `docs/STEP_16_7_CLIPBOARD_SCORE_LAYOUT.md`.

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

## Annotation mode (step 16.8, partial)

The score pane offers Read, Edit and Annotate modes. Annotate shows Pen, Pencil, Highlighter, Eraser, Text and Select tools, an anchor chooser, color and opacity controls, layers, annotation undo/redo and delete. It paints vector ink and text over imported image pages, recognition views and digital score pages. Page anchors use normalized page coordinates; measure and note anchors in the digital score follow renderer mappings after layout changes. The digital toolbar lists unresolved anchors for reassignment. Annotation operations do not enter the musical correction history.

Projects store annotations in an optional versioned `annotations` object. The digital Export menu can write clean SVG or additional annotated SVG pages. Export current view PNG can include visible layers or the active layer. PDF export is unavailable. The interaction and output artifacts have not yet been graphically verified; see `docs/STEP_16_8_SCORE_ANNOTATIONS.md` for the manual checklist.
