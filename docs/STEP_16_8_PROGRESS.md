> **Linux rendering investigation (2026-12-16):** Read-only WSL2/Mesa/Flutter and shared-library diagnostics are in [STEP_16_8_LINUX_RENDERING_DIAGNOSTICS.md](STEP_16_8_LINUX_RENDERING_DIAGNOSTICS.md). [STEP_16_8_ANNOTATION_CRASH_REPORT.md](STEP_16_8_ANNOTATION_CRASH_REPORT.md) records the source mismatch, unconfirmed crash cause, opt-in Impeller diagnostic runner change, tests and blockers. The current release app predates this change; Step 16.8 is not ready for acceptance.

> **Critical fault inspection (2026-12-16):** The annotation Dart sources remain absent although the old compiled app contains them. A fresh scan found independent non-finite geometry paths in the current viewer and SVG parser; guarded source fixes and pure tests were added. Direct Dart analysis passed and the existing ASan C API suite passed 30/30. The compiled annotation matrix fault and segmentation fault remain unverified and blocked without matching source or a stack trace. See the current bug fix report.

> **14:59 crash update:** A second segmentation fault occurred after the native library replacement. The first occurred before it, so the replacement did not resolve the graphical crash. No stack trace is available; see the bug fix report for the user-run diagnostic command. Annotation remains blocked by the missing Dart source.

> **Annotation follow-up (2026-12-16):** The user can see the preview after the native library replacement, but Annotate is inactive and Flutter logs invalid transform matrices. The old `libapp.so` contains compiled annotation classes while their Dart source is absent from this checkout. A finite-transform guard was added to the current digital score viewer and passes static analysis, but the annotation click failure remains blocked until its source is restored and the app rebuilt. See the bug fix report.

> **Crash follow-up (2026-12-16):** The app bundle still contained a native library built before the known event-listing use-after-free fix. It has been backed up and replaced with the fixed ABI-compatible `build/default` library; isolated listing and the focused ASan regression check pass. The 14:46 graphical crash has no backtrace, so its exact cause remains unconfirmed. The bundled Dart application remains stale and requires a fresh build. See the current bug fix report.

> **Current checkout note (2026-12-16):** User-confirmed branch `feature/16.8-score-annotations-second`, working directory `/home/vahid/NavaSync`. The current `app/lib` and `app/test` have no annotation implementation or annotation tests, and the Dart score layout UI is absent. The historical implementation claims below describe a different source tree. See [the current bug fix report](STEP_16_8_BUG_FIX_REPORT.md) for inspection evidence, changes and verification. Step 16.8 is blocked for annotation manual testing in this checkout.

# Step 16.8 progress — 2026-12-14

## Regenerate segmentation fault (latest)

Fixed a native heap-use-after-free in the music event listing (`music_edit_session.cpp`), which crashed the app after Regenerate. It was confirmed with AddressSanitizer. A new C ABI regression test was added. After the fix, the C ABI suite passes 30/30 in both the normal and ASan builds, the ASan fuzz run is clean (120 edit and render iterations), and the unit suite passes 470/470. The app must be rebuilt with `tools/build_linux_release.sh`. If it still crashes, use `tools/diagnose_app_crash.sh`. See section 0 of `docs/STEP_16_8_BUG_FIX_REPORT.md`.

## Toolbar and regeneration stabilization — second pass

**Icon root cause (confirmed):** the release bundle's tree-shaken Material icon font was stale. In the installed Flutter SDK, the Linux asset target does not list `app.dill` among its inputs. Its stamp is dated 2026-12-13 20:46, while `app.dill` and `libapp.so` are dated 2026-12-14 12:06, so the font was not regenerated for the new toolbar icons. The toolbar source was already correct. Fix: `tools/build_linux_release.sh` builds with `--no-tree-shake-icons` and runs the icon checker. New guard: `app/test/annotation_toolbar_icons_test.dart`.

**Regeneration root causes (code-level; native path verified working):**

1. `AnnotationSurface` used an expanding `Stack` under the unbounded `InteractiveViewer(constrained: false)`. That forced an infinite size and showed a blank grey score in Annotate mode in release builds. The surface now sizes itself to its page.
2. The digital overlay existed only in Annotate mode, so annotations vanished after switching to Read or Edit. It is now drawn in all modes and takes pointer input only in Annotate.
3. A layout change made during a running render was dropped. Results now record their render request, and `settingsChanged` triggers the deferred render.

A measure-anchor resolver defect was also fixed (it required a render map). It was found by running the previously unexecuted annotation tests.

**Verification:**

- C++: 470/470 unit and 29/29 C ABI tests passed.
- Non-widget Dart tests: 116/116 passed, including the new real-engine `native_regeneration_test.dart` (draft with unresolved durations, measures per system, manual break, pitch, duration, insert and delete edits, native failure with retry, annotation preservation). That test also passes 5/5 against the release bundle library.
- Analyzer: 0 errors and 0 warnings.
- Not run: app launch, widget tests, graphical tests.

**Graphical status:** unverified. The installed bundle predates both passes and must be rebuilt. See `docs/STEP_16_8_BUG_FIX_REPORT.md` for evidence, commands and the manual checklist.

**Exact next action:** run `tools/build_linux_release.sh`, then the manual checklist in the bug fix report. Do not start Step 17.

## Status by substep

| Substep | Status | Evidence or remaining work |
| --- | --- | --- |
| 16.8.1 Manual system breaks integration | Requires manual verification | Existing 16.7 implementation was preserved. Seven native layout unit tests and one C API layout content test pass. Measure and note annotations resolve through its reflow mappings. Save/reopen and GUI movement have not been exercised here. |
| 16.8.2 Freehand annotations | Requires manual verification | Mouse, touch and stylus pointer events create vector strokes on imported, recognition and digital views. Pressure samples affect displayed and exported width. A toggle lets touch pan while a stylus draws. No device or graphical verification yet. |
| 16.8.3 Tools | Requires manual verification | Pen, Pencil, Highlighter, whole and sampled partial Eraser, multi-selection, move, resize, colors including hex, thickness, opacity, visibility and undo/redo exist. Multi-selection resize is limited to one annotation. |
| 16.8.4 Typed comments | Requires manual verification | Unicode multiline text, editing, move, resize, size, color, alignment, background and border are implemented. Graphical behavior is unverified. |
| 16.8.5 Anchoring | Partially complete | Page, stable measure ID and stable note ID anchors resolve after digital renders. Missing note/page anchors are listed for reassignment. Original/processed/digital coordinates are separate. Measure resolution and reflow need graphical verification; no automatic cross-view transfer. |
| 16.8.6 Layers | Requires manual verification | Personal, Teacher, Student and custom local layers, rename, visibility, lock, delete with confirmation and move annotation between layers are implemented. |
| 16.8.7 Persistence and history | Partially complete | Optional versioned annotation payload in existing project JSON; old projects load defaults; unknown schema rejected; malformed entries warned and skipped. Annotation undo/redo is independent from music history. Pure Dart tests were added but could not be run in this sandbox. Save/reopen needs manual verification. |
| 16.8.8 Export | Partially complete | Clean and annotated digital SVG with visible or user-selected layers plus MusicXML, and view PNG with or without annotations are implemented. No existing PDF export path. Output artifacts have not been produced or inspected in this session. |

**Overall:** Step 16.8 is partially implemented and ready for manual verification of the implemented path. It is not implementation-complete, graphically verified, or production-ready. Do not proceed to Step 17 yet.

Completed at the implementation level: the annotation data model, local layer storage, project serialization, digital SVG overlay generation and view PNG inclusion. No full Step 16.8 substep meets all acceptance and verification conditions yet. Remaining work is the unexecuted pure Dart tests, graphical and hardware checks, export artifact inspection, and fixes from those checks. PDF export remains blocked by the absence of a PDF export pipeline in this project.

## Existing implementation inspected

- The C++20 engine owns notes, corrections, stable event IDs, MusicXML and Verovio SVG generation.
- The Dart FFI layer already exposes score preview, render map and correction transactions.
- `ScoreLayoutConfig` and the existing score layout panel provide measures per system, manual breaks, move next/previous, reset and project persistence through preview settings.
- `RenderedScore.entries` maps source symbol IDs to SVG boxes. `StaffSlot` maps stable source measure IDs to rendered geometry.
- Project format version 2 already stores engine results and corrections; workspace JSON stores preview layout.
- Existing image viewer and digital `InteractiveViewer` already hold document-space child canvases for zoom and scrolling.
- Existing export supports digital MusicXML/SVG and view PNG. No PDF writer was found.

## Files changed

| File | Purpose |
| --- | --- |
| `app/lib/src/models/annotations.dart` | Annotation, layer and normalized coordinate models and validation. |
| `app/lib/src/state/annotations.dart` | Annotation state, shallow snapshot undo/redo, layers and anchor resolution. |
| `app/lib/src/ui/annotation_ui.dart` | Toolbar, pointer interaction and vector canvas painter. |
| `app/lib/src/export/annotation_svg.dart` | Adds vector annotations to digital SVG output. |
| `app/lib/src/project/project_file.dart` | Optional annotation payload and schema guard. |
| `app/lib/src/state/app_state.dart` | Controller lifecycle, dirty state, project save/load and warnings. |
| `app/lib/src/ui/digital_score.dart` | Digital annotation surface, modes, unresolved anchor menu and SVG export choices. |
| `app/lib/src/ui/viewer.dart` | Imported and recognition image overlay integration. |
| `app/lib/src/ui/workspace.dart` | Annotation keyboard shortcuts without music correction conflicts. |
| `app/lib/src/ui/export_dialog.dart`, `app/lib/src/ui/actions.dart` | View PNG annotation export choices. |
| `app/test/annotations_test.dart` | Pure model, coordinate, anchor, project and SVG export unit tests, added but not executed. |
| `docs/STEP_16_8_SCORE_ANNOTATIONS.md` | Architecture, export behavior and manual checklist. |
| `docs/STEP_16_8_PROGRESS.md` | This progress record. |
| `docs/architecture.md`, `docs/gui.md`, `docs/limitations.md`, `README.md` | Feature and limitation summaries. |

## Verification executed

| Command | Actual result |
| --- | --- |
| `build/default/tests/navasync_unit_tests --gtest_filter='ScoreLayout.*'` | 7/7 passed. |
| `build/default/tests/navasync_capi_tests --gtest_filter='CApi.ScoreLayoutChangesPresentationOnly'` | 1/1 passed. |
| `ANALYZER_STATE_LOCATION_OVERRIDE=/tmp/navasync-analyzer /home/vahid/flutter/bin/cache/dart-sdk/bin/dart analyze lib/src/models/annotations.dart lib/src/state/annotations.dart lib/src/ui/annotation_ui.dart lib/src/ui/digital_score.dart lib/src/ui/viewer.dart lib/src/ui/workspace.dart lib/src/ui/actions.dart lib/src/ui/export_dialog.dart lib/src/export/annotation_svg.dart lib/src/project/project_file.dart lib/src/state/app_state.dart test/annotations_test.dart` | Exit 0; no errors or warnings; 65 style info diagnostics. |
| `/home/vahid/flutter/bin/cache/dart-sdk/bin/dart format <modified Dart files>` | Completed. |
| `flutter analyze --no-pub` | Blocked before analysis: Flutter SDK cache is read only. |
| `/home/vahid/flutter/bin/cache/dart-sdk/bin/dart test test/annotations_test.dart` | Test runner unavailable because this Flutter package has no standalone `package:test` dependency. No test executed. |
| `FLUTTER_ROOT=/tmp/navasync-flutter-sdk ANALYZER_STATE_LOCATION_OVERRIDE=/tmp/navasync-analyzer /home/vahid/flutter/bin/cache/dart-sdk/bin/dart /home/vahid/flutter/bin/cache/flutter_tools.snapshot test --no-pub test/annotations_test.dart` | Failed before running tests because the temporary SDK shim lacked DevTools metadata. |
| `ctest --test-dir build/default -N` | `ctest` is not installed; direct native test binaries were used instead. |

The direct Flutter tool attempt internally tried Git version queries in the temporary SDK shim and failed because that shim is not a repository. No repository Git state was changed. No Flutter application, widget test, graphical test or end-to-end test was run.

## Architectural decisions and risks

The existing project JSON is the single authority for annotations. Native musical state is untouched. Coordinates are normalized within the correct page, measure or note rectangle. Rendering happens in a separate Flutter overlay, and SVG export creates additional files from the current preview. MusicXML remains native. Undo snapshots share immutable annotation records to avoid copying long point arrays on every operation.

The main risks are unverified canvas hit testing and gestures, renderer mapping changes, text layout differences between Flutter and SVG, and export alignment. Large-score responsiveness has not been benchmarked. Unsupported annotation schema blocks project opening rather than dropping data. Bad individual records are skipped with warnings; users should keep the original file when recovering such a project.

## Exact next action

Run the 33-step checklist in `docs/STEP_16_8_SCORE_ANNOTATIONS.md` on desktop, then run `app/test/annotations_test.dart` in a writable Flutter SDK environment as a pure unit test. Fix any gesture, anchor, persistence or SVG alignment defects found. Verify partial stroke erasing and multi-selection on desktop, then verify on touchscreen/stylus hardware. Step 17 must wait until these gaps and export verification are closed.
> **Current integration (2026-12-16):** User-confirmed branch `feature/16.8-score-annotations-second`, `/home/vahid/NavaSync`. Recovered annotation source is integrated into the current digital viewer, app state, project format, layout settings, and annotated SVG export. The old unbounded annotation stack and unguarded finger-pan matrix are corrected. `tools/build_linux_release.sh --no-pub` succeeded using the project toolchain and a writable temporary Flutter SDK copy; `libapp.so` build ID is `9e35ee61a300f9383638ab863fe37dbe`. A pure Dart project/layout contract check passed. Flutter static analysis reports no errors or warnings, with 42 style infos. Headless Flutter tests could not start because this sandbox denies localhost server sockets. Manual graphical verification and a crash backtrace are still required. Older notes below describe the checkout before source restoration.

