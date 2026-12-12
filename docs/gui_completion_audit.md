# Graphical interface — completion audit

This document records the state of the NavaSync graphical interface on
branch `feature/omr-graphical-ui`: the initial audit, what was built to
complete it, and how each part was verified. It is updated at the end of the
GUI phase. The final state is in the section
[Final state](#final-state-after-stabilisation).

## 1. Initial audit (2026-12-11)

### 1.1 Method

The audit did not count a feature as present just because a file existed.
Each item was checked against the Git history, the working tree, the build
system and, where possible, a build or test run. Evidence was collected with
these commands:

```bash
git status; git branch --list; git log --oneline --graph --decorate --all
find . -name pubspec.yaml -not -path './third_party/*'     # → nothing
find bindings -type f                                       # → 4 files, untracked
grep -rn "ns_session\|navasync_c" --include=CMakeLists.txt . # → nothing outside bindings/
cmake --build build/default && ctest --test-dir build/default
which clang clang++; pkg-config --modversion gtk+-3.0       # → missing
```

### 1.2 Git state

* `feature/omr-graphical-ui` points to the same commit as `main` and
  `feature/10-rest-recognition` (`204dde0`). It has **no commit of its
  own**. It does contain all ten earlier OMR steps (`152b04b` … `204dde0`
  form a straight line).
* Uncommitted work in progress:
  * `core/…/symbol_recognition.{hpp,cpp}` (modified): adds
    `getRecognitionParameter()` and `recognitionParameterIsFlag()`, which
    the C ABI parameter registry needs. The engine builds with this change
    and all 227 C++ tests pass.
  * `bindings/` (untracked): four files of an unfinished C ABI (see below).

### 1.3 Classification

| Area | Classification | Evidence |
|------|----------------|----------|
| C++ OMR engine (steps 1–10) | **Complete and verified** | `cmake --build build/default` succeeds. `ctest`: 227/227 pass (173 unit, 54 integration). |
| CLI (`navasync-cli`) | **Complete and verified** | Built with the engine. Exercised by integration tests. |
| C ABI header `bindings/c_api/include/navasync/navasync_c.h` | **Partially implemented** | It declares 27 entry points (session, run modes, stage states, views, JSON kinds, export). **None are defined.** There is no `.cpp` implementing them. |
| C ABI parameter registry (`parameters.{hpp,cpp}`) | **Implemented but unverified** | The code is complete but is not compiled by any target and has no test. |
| C ABI session (`session.hpp`) | **Partially implemented** | Only the class declaration exists. `session.cpp` is missing. |
| CMake for the native shared library | **Missing** | `bindings/` is not referenced by any `CMakeLists.txt`. No shared library target exists. |
| Native library compilation and loading | **Missing** | No library to build or load. |
| Memory ownership and error propagation across FFI | **Missing** | Specified in comments in the header only. |
| Dart FFI bindings | **Missing** | No Dart code exists in the repository. |
| Flutter application structure | **Missing** | No `pubspec.yaml` and no `lib/`, `linux/` or `test/` directories. |
| Application state management | **Missing** | No application. |
| Main window (menus, toolbar, sidebars, bottom panel, themes) | **Missing** | No application. |
| Document viewer, page thumbnails, navigation and zoom | **Missing** | No application. |
| Recognition pipeline control from the GUI | **Missing** | No application. The run, cancel and invalidate semantics exist only as declarations. |
| Recognition overlays and side-by-side comparison | **Missing** | The engine renders overlays to PNG (CLI). Nothing renders them interactively. |
| Symbol inspector and selection | **Missing** | No application. The engine produces `navasync.symbols/1` and `navasync.relationships/1` JSON. |
| Project persistence | **Missing** | No project format exists. |
| Export | **Partially implemented** (engine only) | `writePageArtifacts()` writes PNG and JSON artifacts. It is used by the CLI only. |
| GUI automated tests | **Missing** | No Flutter tests. No C ABI tests. |
| Flutter Linux desktop build | **Blocked by environment** | Flutter 3.47.6 and Dart 3.13.5 are installed. `clang` and the GTK 3 development headers (`libgtk-3-dev`) are missing, and installing them needs root. The user agreed to install them. |
| Graphical launch | **Blocked by environment** (until the above is resolved) | WSLg display present (`DISPLAY=:0`, `WAYLAND_DISPLAY=wayland-0`). |

### 1.4 Conclusion of the audit

The graphical interface itself does not exist yet. All that exists is an
unfinished native interface (a header, a parameter registry and a session
declaration). Steps B–G therefore *implement* the missing parts rather
than merely stabilise them. They reuse the untracked C ABI design and do
not start it over. Nothing here was classified as **Broken**: no
GUI code exists that could fail.

Scope is unchanged. No new recognition algorithm is added. The GUI shows
only what the C++ engine computes.

## 2. Final state after stabilisation (2026-12-11)

### 2.1 Commits on `feature/omr-graphical-ui`

| Step | Commit | Content |
|------|--------|---------|
| A | `025fc86` | This audit |
| B | `594c63a` | C ABI implemented (`libnavasync_c.so`, 24 `ns_*` exports, hidden visibility), CMake target, 11 C ABI tests (also run under ASan) |
| C | `8994719` | Flutter app, FFI loader and isolates, workspace (menus, toolbar, resizable and collapsible panels, light/dark), navigation |
| D | `64978e7` | Ten-stage pipeline control (run all/single/up to/re-run/reset/cancel), parameters, real progress and logs |
| E | `52afd24` | Overlays, 16 views, side-by-side with synchronised zoom and pan, opacity, IDs, confidence, relationships |
| F | `4ca3ca5` | Hover, single, multi and rectangle selection, filters, low-confidence navigation, read-only inspector |
| G | `1567f04` | Versioned project format, save/open/close with unsaved-change protection, export |
| H | see `git log` | Real-score end-to-end tests, two layout fixes, documentation |

### 2.2 Classification after the work

| Area | Classification |
|------|----------------|
| C++ engine and CLI | **Complete and verified**: 238/238 ctest (173 unit, 54 integration, 11 C ABI). CLI run on a real PDF. |
| C ABI, library build and loading, memory ownership, errors | **Complete and verified**: C ABI tests, ASan/UBSan with leak detection (11/11, no leaks), Dart FFI tests |
| Flutter application, state, workspace, pipeline control, overlays, selection, inspector, persistence, export | **Complete and verified by widget tests** (35 tests, `flutter analyze` clean) running against the real native engine. No engine results are mocked. |
| Flutter Linux desktop build | **Complete and verified**: after `clang` and `libgtk-3-dev` were installed, `flutter build linux --release` built `build/linux/x64/release/bundle/navasync_app`. The bundle contains `libnavasync_c.so` and `libpdfium.so`. |
| Graphical launch | **Verified to start**: under WSLg the bundle ran with a PDF argument, using Impeller on OpenGL ES, until a 12 s timeout stopped it. There was no crash and no engine-loading error; only the usual WSL Mesa/EGL driver warnings appeared. |
| Manual GUI testing and screenshots | **Not performed by the assistant**: the WSLg display cannot be captured from the shell. The interactive behaviour is covered by the widget tests above. |

### 2.3 Bugs found and fixed during verification

* Opening a project started the automatic import of page 1 before the saved
  parameters were applied. The engine then rejected the parameters as
  "busy", and the project failed to open. The import now starts after the
  parameters are applied (`project_test.dart`).
* In a small window (1024×640) with side-by-side views, each pane header
  overflowed. Narrow panes now drop their labels.
* The Statistics tab overflowed in narrow windows. Its lines now wrap.
* Earlier steps: a pane-header overflow in side-by-side mode, and shortcuts
  (Ctrl+A …) stealing keys from text fields (Steps E and F).

### 2.4 Real-score verification

Scores come from the Mutopia Project (public domain and CC BY-SA 3.0,
fetched by `tools/fetch_test_scores.sh`, not committed). For each score the
GUI test runs the whole workflow:

1. import and display;
2. run all ten stages on every page;
3. render all 16 views;
4. show overlays;
5. click and inspect a symbol;
6. save, close and reopen, comparing symbol counts;
7. export.

| Input | Pages | GUI workflow | Staves found | Symbols (p.1) | Notes |
|-------|------:|:------------:|-------------:|--------------:|-------|
| Piano, WTK I Prelude 1, 300 dpi PNG (single page) | 1 | pass | 12 | 714 | — |
| Piano, WTK I Fugue 1, PDF (multi-page) | 2 | pass | 12 / 8 | 748 | orientation warning |
| Violin (treble), BWV 1001 Adagio, PDF | 3 | pass | 7 / 7 / 7 | 292 | — |
| Cello (bass), BWV 1007, PDF | 6 | pass | 10–12 per page | 614 | — |
| Simulated scan (grey paper, blur, noise, JPEG, 0.8° skew) | 1 | pass | 12 | 928 | skew measured −0.81° |
| Low resolution, 72 dpi | 1 | pass | 8 | 236 | see below |
| Rotated by 2.5° | 1 | pass | 10 | 803 | skew measured −2.49° |
| Truncated PDF (corrupted) | — | pass | — | — | clear "Cannot open … not a valid PDF" error; app state intact |

The multi-staff case is covered by the piano scores, which have up to six
grand-staff systems per page.

**GUI failures:** none on these inputs.

**Recognition failures and limitations (engine, outside this task's scope):**

* At 72 dpi (interline 5 px) beams merge into blocks, several stems are not
  attached to noteheads, and trills and slurs are misread as noteheads or
  rests. Mean confidence drops to 0.87, against 0.94–0.98 elsewhere.
* Recognition accuracy against ground truth was **not** measured, because no
  annotated real scores are available. The counts above are what the engine
  reports, not verified correct detections. Stem and notehead counts are
  almost identical on every page, which deserves a check against chords
  (one stem, several heads) in steps 11–15.
* The engine's up/down orientation check is inconclusive on some real pages
  and warns ("assumed upright").

### 2.5 Readiness for steps 11–15

The GUI shows all engine output through stable JSON kinds and coordinate
transforms. It persists results in a versioned format and has automated
tests over the real engine. New recognition outputs (accidentals, barlines,
signatures, pitch, durations) need three things:

* a new `SymbolKind`;
* an overlay colour;
* an inspector field.

Rendering, selection, persistence and export already handle unknown kinds
generically. The remaining open item is a manual check of the running
desktop application.
