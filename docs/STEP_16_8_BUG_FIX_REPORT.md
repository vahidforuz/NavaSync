> **Linux rendering investigation (2026-12-16):** Read-only WSL2/Mesa/Flutter and shared-library diagnostics are in [STEP_16_8_LINUX_RENDERING_DIAGNOSTICS.md](STEP_16_8_LINUX_RENDERING_DIAGNOSTICS.md). [STEP_16_8_ANNOTATION_CRASH_REPORT.md](STEP_16_8_ANNOTATION_CRASH_REPORT.md) records the source mismatch, unconfirmed crash cause, opt-in Impeller diagnostic runner change, tests and blockers. The current release app predates this change; Step 16.8 is not ready for acceptance.

## Current checkout inspection — 2026-12-16

**User-confirmed branch:** `feature/16.8-score-annotations-second`. **Working directory:** `/home/vahid/NavaSync`. No Git command was run. This section supersedes the historical 2026-12-14 claims below for the current checkout.

### 2026-12-16 follow-up: crash after Regenerate

The user reported `14:46:03.637: Unable to load  from the cursor theme` followed by `Segmentation fault (core dumped)`. The cursor warning alone does not identify the crashing code. No core dump or stack trace was found in the workspace or `/tmp`, and the application was not launched under the task restrictions.

A deployment error was confirmed: `app/build/linux/x64/release/bundle/lib/libnavasync_c.so` was dated **2026-12-14 12:06**, before the native event-listing use-after-free fix at **15:21** and the fixed `build/default` library at **15:22**. The two libraries had different SHA-256 hashes. Both reported ABI 10 and had the same runtime dependencies. The earlier analysis tested native render but did not validate the app's bundled library against the corrected source; passing rendering tests could not detect the event-listing fault. This is why the previously fixed defect could still be encountered by the user. The exact 14:46 crash is **consistent with**, but not proven to be, that fault without a backtrace.

The old bundled library was backed up to `/tmp/navasync-bundle-libnavasync_c-before-168.so`, then replaced with `build/default/bindings/c_api/libnavasync_c.so`. The resulting bundle library SHA-256 is `36efabb3149d2b6b6d86e3295b6a6bf066808f9c4be40298c2900385d281621b`, matching the fixed default build. This changes a generated bundle artifact only; no source or Git state was changed. A fresh app process is required to load the replacement. The bundled `libapp.so` is still dated 12:06 and **does not include the current Dart source fixes**.

Additional isolated verification, without launching Flutter:

- An isolated C API script opened the Bach score, completed Duration, moved and verified note `N1`, then rendered and listed 328 events three times. It completed against the old and replacement libraries. This short run did not reproduce the crash and does not rule out a memory bug in the old library.
- `ASAN_OPTIONS=detect_leaks=0 build/asan/tests/navasync_capi_tests --gtest_filter=CApi.MusicEventListingAfterEditsAndRenderIsMemorySafe --gtest_brief=1`: 1/1 passed, exit 0.
- The same ASan test without `detect_leaks=0` reported the test passed but exited 1 because LeakSanitizer could not initialize in this environment; that run is not counted as a successful command.
- `ldd` and `ns_abi_version()` were checked on both libraries; both reported ABI 10 and resolved their dependencies.

If the crash persists after closing and restarting the app, the cause cannot be inferred from the cursor warning. Run `tools/diagnose_app_crash.sh` manually and send its `asan.*`, `ubsan.*`, and `app.txt` files, or run its `--gdb` option for a native backtrace. Do not use the previous screenshot or warning line alone as a diagnosis.

### 2026-12-16 follow-up: preview visible, Annotate inactive, invalid Flutter transforms

After replacing the stale native library, the user reported that the score preview is visible but clicking Annotate does not work, with repeated `TransformLayer is constructed with an invalid matrix` errors. This is a distinct graphical failure from the native segmentation fault. A string scan of the **old compiled** `app/build/linux/x64/release/bundle/lib/libapp.so` confirms it contains `AnnotationSurface`, `AnnotationController`, `Annotate`, `Partial stroke eraser`, and imports of `src/ui/annotation_ui.dart` and `src/state/annotations.dart`. Those source files are absent from the current checkout; a filename search across the accessible home directory found no local copies. Thus the visible UI is from a compiled application whose source is no longer present here. The 2026-12-14 report's unbounded `AnnotationSurface` finding is consistent with non-finite Flutter transforms, but the current log alone does not prove which transform generated them.

The current `app/lib/src/ui/digital_score.dart` `_fit` and `_zoom` now reject non-finite or non-positive viewport, scene and scale values before assigning a transformation matrix. Direct Dart analysis of `lib` and the preview controller test reports no issues. This source guard is **not in the old bundled `libapp.so`** and cannot fix its compiled Annotate control until the matching source is restored and a new Flutter build is made. No app or widget test was run. The annotation click behavior remains **blocked**, and the complete graphical root cause requires the missing annotation source or a stack trace from the compiled app.

### 2026-12-16 14:59 crash report

The user reported another segmentation fault after the preview became visible and Annotate remained inactive. The only preceding line was `Unable to load  from the cursor theme`; that warning is insufficient to identify the crashing code. The first crash was reported before the bundled native library replacement and this one after it, so replacing the native library did **not** resolve the graphical crash. The bundle still has the old compiled `libapp.so` with annotation code, while its matching Dart source is absent. No usable core or crash report was found; WSL routes core dumps through `wsl-capture-crash`, `ulimit -c` is 0, and `coredumpctl` and `gdb` are unavailable. The native ASan diagnostic script remains the next permitted user-run step to obtain a backtrace. Exact crash cause remains unconfirmed.

### 2026-12-16 fresh critical fault inspection

The source was searched again after the user's critical fault report. `app/lib` and `app/test` still contain no annotation controller, toolbar, canvas, overlay, anchor resolver, persistence or annotation tests. The bundled `libapp.so` contains `AnnotationSurface` and `AnnotationController` strings and imports of the missing Dart files. This confirms that the binary and current source tree do not match. No new crash report was found in `/tmp`. The annotation activation, drawing, commit, page-change and disposal paths cannot be traced from source in this checkout. Their exact segmentation-fault root cause remains **blocked** pending the matching source or a native stack trace.

The paths available for inspection are: `DigitalScorePane` → `InteractiveViewer` → SVG `CustomPaint`; `AppState`'s image viewer `TransformationController`; and `GenerateScoreButton` → `AppState.generatePreview` → `PreviewController.generate` → Dart FFI → C ABI → native MusicXML and Verovio render → SVG scene. The current score viewer captures edit pointer events inside the InteractiveViewer child. The bundled annotation path may differ and cannot be inferred safely from its strings.

Independent numerical defects found in the present source: `AppState.fitPage`, `fitWidth`, `zoomBy` and `centerOn` previously accepted zero or unbounded geometry; `SvgScene` accepted non-finite root viewBox/dimensions and transform numbers; and `DigitalScorePane` marked a page fitted before its viewport became valid, preventing a later fit. `geometry_guard.dart` now provides positive finite size/scale, finite coordinate/matrix and invertible matrix checks. Viewer transforms defer and log once when geometry is unavailable, preserving the prior matrix. The digital score fit retries after geometry becomes valid. The SVG parser rejects non-finite geometry with a stage-specific format error so preview validation keeps the prior score. No identity-matrix substitution or annotation deletion was introduced.

Changed in this inspection: `app/lib/src/geometry/geometry_guard.dart`, `app/lib/src/state/app_state.dart`, `app/lib/src/ui/digital_score.dart`, `app/lib/src/preview/svg_scene.dart`, `app/test/geometry_guard_test.dart` and `app/test/svg_scene_test.dart`. The native engine and bundled `libapp.so` were not rebuilt or changed in this inspection.

Permitted verification executed: `ASAN_OPTIONS=detect_leaks=0 build/asan/tests/navasync_capi_tests --gtest_brief=1` passed **30/30** in the existing ASan binary; `ANALYZER_STATE_LOCATION_OVERRIDE=/tmp/navasync-analyzer-168-geometry /home/vahid/flutter/bin/cache/dart-sdk/bin/dart analyze lib test/geometry_guard_test.dart test/svg_scene_test.dart test/preview_controller_test.dart` reported **No issues found**. The real SVG fixture has two finite positive viewBoxes (`840×1188` and `21000×29700`). The new pure Dart tests were added but could not be run because the Flutter SDK cache is read only. No application, widget or graphical test was executed. Existing ASan binaries do not verify newly modified Dart code.

**Classification:** non-finite geometry defects in present source: fixed at code level, require fresh build and graphical verification. Annotation invalid matrix and segmentation fault in the compiled application: **blocked** by missing source and absent stack trace. The source guard is not present in the old `libapp.so`. Do not claim Step 16.8 is stable from these checks.

### Source inventory and bug status

The fresh search covered `app/lib`, `app/test`, `core`, `bindings`, `tests`, the project format, and the named documentation. The current application source has **no annotation model, controller, toolbar, overlay, drawing tools, layers, persistence, anchor resolver, undo/redo, or annotation unit tests**. The previously named `app/lib/src/models/annotations.dart`, `app/lib/src/state/annotations.dart`, `app/lib/src/ui/annotation_ui.dart`, `app/lib/src/export/annotation_svg.dart`, and `app/test/annotations_test.dart` do not exist. Searches for classes, controls, imports, Read/Edit/Annotate modes, and project `annotations` keys found no relocated implementation. `app/lib/src/project/project_file.dart` writes format version 2 without an annotation payload. The current `digital_score.dart` paints the SVG and music edit overlay only. Native Step 16.7 layout parsing, MusicXML directives, and tests exist; the Dart `RenderConfig` and score toolbar have no measures-per-system setting or manual system break panel.

| Reported issue | Current status | Evidence |
| --- | --- | --- |
| Corrupted annotation toolbar icons | **Blocked** | No annotation toolbar source in this checkout. The existing bundle font check covers 102 icons used by current `app/lib`; it cannot test missing annotation controls. `app/pubspec.yaml` enables Material icons. No Bravura font configuration was removed. The historical stale font cause cannot be confirmed for a toolbar absent here. |
| Digital score regeneration failure | **Partially fixed; graphical verification required** | The native bundle C ABI renders the Bach score in draft mode. The current Flutter controller published a new result before checking that its manifest and SVG were displayable, and its error was hidden unless diagnostics were opened. It also ignored settings changed during a render. Restored project pages were excluded by the Generate button although their native session must first be rebuilt. These are confirmed source defects; the exact graphical failure seen by the user cannot be reproduced without launching Flutter. |
| Annotation and manual layout preservation | **Blocked for the UI** | Annotation state and the Dart layout UI are absent. Native layout tests exercise the existing C++ implementation, but cannot establish graphical anchor behavior. |

The historical report below describes a different source tree. Its annotation file list, test results, and graphical readiness statement must **not** be used as current verification. The native event-listing use-after-free described there is already corrected in the current `bindings/c_api/src/music_edit_session.cpp` (a named effective recognition object lives throughout listing).

### Changes made in this checkout

- `app/lib/src/state/preview_controller.dart`: keep the prior preview until the replacement manifest, SVG count, page metadata, and selected SVG scene validate; retain failure stage, request ID and duration; track rendered settings and report explicit restore errors.
- `app/lib/src/state/preview_ops.dart`: rebuild restored duration pages into the native session before preview export; log request, document, scope, note counts, policy, duration, result, and failure stage; queue a rerender when settings or musical revision changed during rendering.
- `app/lib/src/state/music_edit_ops.dart`: include pending render settings in deferred regeneration.
- `app/lib/src/ui/digital_score.dart`: show an English failure banner with Retry while the previous score remains displayed.
- `app/test/preview_controller_test.dart`: pure controller cases for failed replacement, retry, and settings changed during rendering.

No annotation icon was changed because its toolbar is missing. No C++ code, musical events, project format, renderer, or MusicXML exporter was changed.

### Verification executed now

| Command | Actual result |
| --- | --- |
| `ANALYZER_STATE_LOCATION_OVERRIDE=/tmp/navasync-analyzer-168-current /home/vahid/flutter/bin/cache/dart-sdk/bin/dart analyze lib test/preview_controller_test.dart` (from `app`) | No issues found after changes. |
| `/home/vahid/flutter/bin/cache/dart-sdk/bin/dart format lib/src/state/preview_controller.dart lib/src/state/preview_ops.dart lib/src/state/music_edit_ops.dart lib/src/ui/digital_score.dart test/preview_controller_test.dart` (from `app`) | Formatted 5 files. |
| `python3 tools/check_material_icons.py --flutter-root /home/vahid/flutter` | 102 existing UI icons checked; all bundled glyphs present. Annotation icons are not present to check. |
| `python3 tools/check_preview_capi.py` | Bundle C ABI draft export: 304 notes, 23 omitted; 1 SVG page, 304 mapped notes. This tests the bundled library, not modified Dart. |
| `build/default/tests/navasync_capi_tests --gtest_brief=1` | 30/30 passed in an existing binary. |
| `build/default/tests/navasync_unit_tests --gtest_brief=1` | 470/470 passed in an existing binary. |
| `FLUTTER_ROOT=/home/vahid/flutter ANALYZER_STATE_LOCATION_OVERRIDE=/tmp/navasync-analyzer-168-current /home/vahid/flutter/bin/cache/dart-sdk/bin/dart /home/vahid/flutter/bin/cache/flutter_tools.snapshot test --no-pub test/preview_controller_test.dart` (from `app`) | Blocked before tests: SDK cache lockfile is read only. |

CMake is unavailable (`command -v cmake` returned no path), so no fresh C++ compilation occurred. Existing binaries may not represent current source. The new Dart regression tests were **not executed**. Flutter application, widget tests, and graphical tests were not launched. After formatting, `dart fix --apply --code=curly_braces_in_flow_control_structures` was run separately on the four modified library files to satisfy the repository lint; the final analyzer result above is from after that change.

### Manual verification and diagnostics

The exact existing bundle launch command is:

```bash
cd /home/vahid/NavaSync/app/build/linux/x64/release/bundle
./navasync_app /home/vahid/NavaSync/example/BachInvention5.jpg
```

**This bundle may be stale and cannot verify these Dart source changes until rebuilt.** The current source also lacks Annotate mode and the score layout panel, so the full requested 25-step annotation and layout checklist is blocked until the matching implementation is present. Do not treat a graphical run of this bundle as verification of this checkout.

After the matching annotation source is restored and freshly built, run this graphical checklist yourself:

1. Open an existing musical score, such as `example/BachInvention5.jpg`.
2. Select **Annotate** mode.
3. Inspect every annotation toolbar and layers icon for a correct Material glyph.
4. Hover over each control and read its English tooltip.
5. Activate each tool and confirm its function and selected state.
6. Draw a handwritten stroke.
7. Add a typed comment.
8. Click **Regenerate**.
9. Confirm the score preview reappears and loading stops.
10. Confirm the stroke and comment remain visible.
11. Switch to **Edit** mode.
12. Change a musical note's pitch or duration.
13. Regenerate.
14. Confirm the edited note remains correct.
15. Change measures per system in **Score Layout**.
16. Regenerate.
17. Confirm note and measure annotations follow their anchors.
18. Move a measure to another system.
19. Regenerate again.
20. Confirm the manual layout remains intact.
21. Repeat on a score with unresolved recognition warnings.
22. Confirm the legitimate warnings remain visible alongside the draft score.
23. Provoke a regeneration failure and confirm the old preview, music and annotations remain, loading stops, and **Retry** works.
24. Save and reopen the project.
25. Confirm music edits, annotations, layers, anchors and layout settings persist.

For any failure, send the visible banner plus **Bottom panel → Log** entries beginning `Regeneration #`, the score and project used, the action and mode, and whether the old score remained visible. Logs record identifiers and counts, not score contents.

Manual build commands once the matching sources and a writable Flutter SDK are available: `cmake --build build/default -j8`, `cd app && /home/vahid/flutter/bin/flutter test --no-pub test/preview_controller_test.dart` (pure controller tests only), then `tools/build_linux_release.sh` from the repository root. None was executed here.

**Readiness:** Step 16.8 is **not ready for manual annotation verification** in this checkout. Preview error recovery is ready for graphical checking after a fresh build. The complete annotation and layout UI must be recovered from the intended source; recreating the system was outside the user's authorization.

---

## Historical 2026-12-14 report (different source tree)

# Step 16.8 bug fix report — annotation toolbar icons and digital score regeneration (2026-12-14)

This report covers the second stabilization pass. It replaces the first-pass report of the same day; first-pass fixes that still apply are listed under "Retained from the first pass".

The `.dart_tool/flutter_build` timestamps show that the Linux release bundle (`libapp.so`, 12:06) predates every source change made in either pass. The app the user tested therefore contained none of these fixes. **Nothing below has been verified graphically.** All results are from code inspection, static analysis, non-widget unit tests and native/FFI tests.

## 0. Segmentation fault on Regenerate (reported after the second pass)

**Symptom:** clicking Regenerate printed a GTK cursor-theme warning, then `Segmentation fault (core dumped)`. The cursor warning is harmless GDK noise under WSLg; the crash is native.

**Root cause (confirmed with AddressSanitizer):** a heap-use-after-free in `Session::musicEdit`'s `list` operation (`bindings/c_api/src/music_edit_session.cpp`). For each listed note and rest, it ran `const MusicalSymbol* s = effectiveRecognition(d).graph.find(id);`. `effectiveRecognition()` returns a `SymbolRecognitionResult` **by value**, so the temporary, including its symbol vector, was destroyed at the end of that statement. The code then read `s->user_edited` and `s->verified` from freed memory. A large symbol vector is `mmap`-allocated and unmapped when freed, which turns the read into a hard SIGSEGV. The app calls `list` (`AppState.musicEvents`) whenever it reads `musicEvents`, for example while building the editor and inspector, so the crash surfaced in the GUI. Native preview, MusicXML and Verovio rendering were not involved.

**Evidence:** an isolated C ABI fuzz run (random edits, then preview, render and `list` on `example/BachInvention5.jpg`) against `build/asan` reported `heap-use-after-free … music_edit_session.cpp:123`. The memory was freed by `~SymbolRecognitionResult` at line 116. It happened on the first `list` call, both with and without the saved project's corrections. Earlier replays of open, corrections, run, MusicXML and render, plus 26 layout variants, did not crash, because they never called `list`. The existing `MusicEditingSequenceHistoryPersistenceAndRerun` test passed in normal builds because its small page's freed memory stays mapped. The ASan test binary was last built before this code existed.

**Fix:** the effective recognition is computed once per `list` request and kept alive for the whole listing. This also removes a full symbol-graph copy per listed event. `music_clipboard_session.cpp` now holds the same result in a named local instead of relying on reference lifetime extension.

**Regression test:** `CApi.MusicEventListingAfterEditsAndRenderIsMemorySafe` in `tests/capi/test_c_api.cpp` covers edit, verify, render and repeated `list`, then `copy`.

**Results after the fix:**

| Check | Result |
| --- | --- |
| `build/default` C ABI suite | 30/30 passed |
| `build/default` unit suite | 470/470 passed |
| `build/asan` C ABI suite | 30/30 passed, no sanitizer report |
| ASan fuzz, 4 seeds × 30 random edits (with and without saved corrections) | 120/120 renders, no sanitizer report |
| Dart `native_regeneration_test.dart` and `native_engine_test.dart` | passed |

The bundle in `app/build/linux/x64/release/bundle` still contains the old library. `tools/build_linux_release.sh` rebuilds `libnavasync_c.so` from source (`app/linux/CMakeLists.txt` adds the engine as a subdirectory).

If a crash still occurs after rebuilding, run `tools/diagnose_app_crash.sh`. It starts the bundle with the AddressSanitizer engine library and writes a symbolized report. `--x11` uses the X11 GTK backend, and `--gdb` runs under gdb. Send the report it prints.

## 1. Root cause: corrupted toolbar icons

**Cause:** a stale tree-shaken `MaterialIcons-Regular.otf` in the release bundle. It was not caused by the toolbar source, the pubspec, or Bravura/SMuFL fonts.

Evidence:

- `app/lib/src/ui/annotation_ui.dart` uses only compile-time `Icons.*` constants. A full scan of `app/lib` found no `IconData(` literal, no `fontFamily`/`fontPackage` icon overrides, no `String.fromCharCode` icons and no private-use glyphs. `pubspec.yaml` has `uses-material-design: true` and declares no custom icon font. The app's only music font is the Verovio SVG font `Leipzig`, which never reaches Flutter's icon font.
- In `app/.dart_tool/flutter_build/<hash>/`, `app.dill` and `app.so` are dated 2026-12-14 12:06. `release_bundle_linux-x64_assets.stamp` and `flutter_assets.d` are dated **2026-12-13 20:46**, so the asset target did not run on the last build.
- The stamp's 53 inputs list `pubspec.yaml` and the SDK `MaterialIcons-Regular.otf`, but not `app.dill`. In the installed SDK, `packages/flutter_tools/lib/src/build_system/targets/linux.dart` (`ReleaseBundleLinuxAssets`) depends on `KernelSnapshot` but declares only `linux.dart`, `pubspec.yaml`, the link-hooks result and `IconTreeShaker.inputs` as inputs. The icon tree-shaker reads `app.dill` to choose glyphs. A Dart-only change that adds `Icons.*` constants therefore reuses the old subset font. The new icons' private-use codepoints have no glyph, and the platform falls back to a CJK font.
- The first pass measured the stale bundle font: 115 glyphs, missing 12 of the 21 toolbar icons. The same defect was documented in Step 16.5 (`docs/STEP_16_5_PREVIEW_FIX_REPORT.md`, `app/test/bundle_icons_test.dart`).

**Fix:**

- `tools/build_linux_release.sh` (new) builds with `--no-tree-shake-icons`, then runs `tools/check_material_icons.py`. The full icon font is about 1.6 MB, and a stale subset cannot occur.
- The source mapping was already correct and is unchanged in this pass:

| Control | Icon | Tooltip |
| --- | --- | --- |
| Select | `Icons.select_all` | Select or move annotation |
| Pen | `Icons.edit` | Pen |
| Pencil | `Icons.draw` | Pencil |
| Highlighter | `Icons.highlight` | Highlighter |
| Eraser | `Icons.auto_fix_normal` | Erase annotation |
| Typed comment | `Icons.text_fields` | Text comment |
| Partial / whole eraser | `Icons.content_cut` / `Icons.delete_sweep_outlined` | Partial stroke eraser / Whole stroke eraser |
| Finger navigation | `Icons.touch_app_outlined` | Finger pans; stylus or mouse draws / Finger draws |
| Anchor | `Icons.anchor` | Anchor type |
| Palette, custom color | `Icons.palette`, `Icons.colorize` | Ink color, Custom ink color (hex) |
| Thickness, opacity | `Icons.line_weight`, `Icons.opacity` | semantic labels "Stroke thickness", "Stroke opacity" |
| Layers (show/hide, lock/unlock in its menu) | `Icons.layers` | Annotation layers |
| Selected annotation options | `Icons.tune` | Selected annotation |
| Undo / Redo | `Icons.undo` / `Icons.redo` | Undo annotation / Redo annotation |
| Delete | `Icons.delete_outline` | Delete selected annotation |
| Show / hide | `Icons.visibility` / `Icons.visibility_off` | Show or hide annotations |

The active tool uses a primary-container background and primary icon color. Every `IconButton` icon carries its tooltip as `semanticLabel`. Lock and unlock live in the layers menu as English text items, so no separate `Icons.lock_*` buttons exist. No separate Move or Regenerate control exists in the annotation toolbar: Select moves annotations, and Regenerate (`Icons.refresh`) is in the digital score toolbar.

**Guard:** `app/test/annotation_toolbar_icons_test.dart` (new) checks:

- no custom glyph constructs in the toolbar
- the tool-to-icon-to-tooltip table
- that each recommended icon compiles against the installed SDK, with `fontFamily: MaterialIcons` and no `fontPackage`
- English tooltips, active-tool highlighting and semantic labels
- the pubspec Material setting

## 2. Root cause: digital score regeneration

The native path was not at fault. Regeneration through FFI, the C ABI, MusicXML and Verovio succeeds on the reported score, including after edits and layout changes (section 6). Three Flutter-side defects were found.

### 2a. Blank grey score in Annotate mode (primary)

`AnnotationSurface.build` returned `Stack(fit: StackFit.expand)`. In the digital pane it was the direct child of `InteractiveViewer(constrained: false)`. The installed SDK wraps that child in an `OverflowBox` with `maxWidth`/`maxHeight = double.infinity` (`widgets/interactive_viewer.dart`, lines 1130–1138). `StackFit.expand` then sets `BoxConstraints.tight(constraints.biggest)` (`rendering/stack.dart`, line 601), which is an infinite size.

- In debug builds this is a layout assertion.
- In release builds assertions are off, and the digital score in Annotate mode shows only the pane's grey background (`Color(0xFFE0E0E0)`).

The image viewer did not have the defect because it wraps the surface in a page-sized `SizedBox`. The documented test sequence ("Select Annotate mode … draw … click Regenerate") ends in exactly this state, so the regenerated score is not seen.

**Fix:** `AnnotationSurface` now wraps its stack in `SizedBox.fromSize(size: widget.size)`, so it is correct in every host.

### 2b. Annotations disappear from the digital score outside Annotate mode

The digital pane created the overlay only in Annotate mode. After switching to Read or Edit and regenerating, annotations were no longer drawn. They were not deleted: the data stayed in `AnnotationController` and was saved.

**Fix:** the overlay now wraps the score in all three modes. Its pointer `Listener` is still added only in Annotate mode, so the Read pan and the Edit tools receive input as before.

### 2c. A layout change during a running render was dropped

`_scheduleScoreRegeneration` re-rendered only when the preview was outdated or the musical revision differed. A layout change does not alter `recognitionRevision`. A measures-per-system change or system move made while a render was running therefore never reached the screen, and the old layout stayed shown.

**Fix:** `PreviewResult.request` records the request it was rendered with. `PreviewController.settingsChanged` compares that request with the current settings, and the scheduler also re-renders when the settings changed.

### Also fixed: measure anchor resolution without a render map

`AnnotationController.resolve` returned null for measure anchors whenever `score` was null, although measure anchors need only the staff slots. The null check now applies only to note anchors. This was found by running the previously unexecuted `annotations_test.dart`. Two of its fixtures also built nested `Map<dynamic, dynamic>` literals where engine JSON is `Map<String, dynamic>`; they now go through `jsonDecode(jsonEncode(...))`.

### Recognition warnings (29 warnings, 23 unresolved durations)

These warnings do not block regeneration. In draft mode the Bach score exports 304 notes and 1 rest. Twenty-three notes are listed as omitted with their reasons; none is invented. One SVG page is rendered with 304 mapped notes. Strict validation is unchanged.

## 3. Retained from the first pass

These earlier fixes still apply:

- Validate-before-publish in `PreviewController.generate`: the previous preview survives a failure, the busy state clears, and an English banner offers Retry.
- Stage-labelled failure messages and request diagnostics.
- Rebuilding restored native pages after reopening a project.
- `canGeneratePreview` accepts restored pages.
- `tools/check_material_icons.py` and `tools/check_preview_capi.py`.
- The bundle font repaired from the SDK font.

## 4. Files modified in this pass

| File | Change |
| --- | --- |
| `app/lib/src/ui/annotation_ui.dart` | `AnnotationSurface` sizes itself to its page. |
| `app/lib/src/ui/digital_score.dart` | Annotation overlay in every mode; pointer capture only in Annotate. |
| `app/lib/src/state/preview_controller.dart` | `PreviewResult.request`, `PreviewController.settingsChanged`. |
| `app/lib/src/state/music_edit_ops.dart` | Deferred regeneration also runs for pending settings. |
| `app/lib/src/state/annotations.dart` | Measure anchors resolve without a render map. |
| `app/test/annotation_toolbar_icons_test.dart` | New toolbar icon guard. |
| `app/test/native_regeneration_test.dart` | New real-engine regeneration, layout, edit, failure and annotation tests. |
| `app/test/preview_controller_test.dart` | Pending-settings test. |
| `app/test/annotations_test.dart` | Fixture JSON types. |
| `tools/build_linux_release.sh` | New build script without icon tree-shaking, plus the icon checker. |
| `docs/STEP_16_8_BUG_FIX_REPORT.md`, `docs/STEP_16_8_PROGRESS.md`, `docs/STEP_16_8_SCORE_ANNOTATIONS.md` | Documentation. |

The segmentation-fault fix (section 0) changed `bindings/c_api/src/music_edit_session.cpp`, `bindings/c_api/src/music_clipboard_session.cpp` and `tests/capi/test_c_api.cpp`, and added `tools/diagnose_app_crash.sh`. No MusicXML exporter, renderer, manual-break model or project format was changed.

## 5. Tests executed and actual results

Commands were run from the repository root unless prefixed with `app/`.

| Command | Result |
| --- | --- |
| `cmake --build build/default -j8` | `ninja: no work to do` (the build already matched the sources). |
| `build/default/tests/navasync_unit_tests` | 470/470 passed. |
| `build/default/tests/navasync_capi_tests` | 29/29 passed. |
| `python3 tools/check_preview_capi.py` (release bundle C ABI) | Draft: 304 notes, 23 omitted; 1 SVG page, 304 mapped notes. |
| `python3 tools/check_material_icons.py --flutter-root /home/vahid/flutter` | All 121 used icons have bundled glyphs (repaired font in the current bundle). |
| `app/: dart analyze lib test` (SDK Dart, analyzer state in scratch directory) | 0 errors, 0 warnings, 78 info-level style messages. |
| `app/: dart format` on changed Dart files | Done. |
| `app/: flutter test --no-pub` on the 16 test files without `testWidgets`/`pumpWidget` | 116/116 passed. Files: `annotation_toolbar_icons`, `annotations`, `bundle_icons`, `clipboard_layout`, `duration_model`, `interface_text`, `ledger_model`, `music_edit`, `native_engine`, `native_regeneration`, `pitch_model`, `preview_controller`, `preview_model`, `preview_render_model`, `signatures`, `svg_scene`. |
| `app/: NAVASYNC_LIBRARY=build/linux/x64/release/bundle/lib/libnavasync_c.so flutter test --no-pub test/native_regeneration_test.dart` | 5/5 passed against the library the app loads. |

The pure-logic Dart tests run in Flutter's headless test runner (`flutter_tester`). No window or app is started and no widget is pumped. Widget tests, graphical acceptance tests and the application itself were **not** run. The first `annotations_test.dart` run failed 3 of 8 tests: one resolver defect and two fixture defects, all fixed above. No Git command was run.

## 6. Annotation and layout preservation (code-level evidence)

`app/test/native_regeneration_test.dart` uses the real engine on `example/BachInvention5.jpg`. It checks:

- **Draft regeneration with unresolved durations:** valid MusicXML, valid manifest pages with positive sizes, every SVG page parsed by the app's `buildSvgScene`, mapped notes equal to exported notes, omissions reported with reasons.
- **Two measures per system:** at most two measures per rendered system, and pitch, duration and order identical to the automatic layout.
- **Manual break at measure 3:** a system starts at measure 3, and the musical content is unchanged.
- **Edits:** a diatonic pitch move changes exactly one exported note; a duration change appears as `<type>quarter</type>` on that note; inserting and deleting notes changes the exported count by +1 and then −1.
- **Real native failure (nonexistent page):** status Failed at `MusicXML export`, the busy state clears, the previous result is the same object, and the retry succeeds.
- **Annotations:** the serialized data is unchanged after a layout regeneration; a note anchor resolves to the note's new box; a missing anchor stays stored and unresolved.

## 7. Remaining limitations

- The fixes are not graphically verified. Grey score in Annotate mode, overlay visibility and the icons must be confirmed in a rebuilt app.
- Without a rebuilt bundle, the user still runs the 12:06 `libapp.so`, which contains none of these fixes.
- Measure-anchor repositioning on the digital score uses `AppState.staffSlots`, which is derived from the SVG staff geometry. It is covered by unit tests with synthetic slots, not with a real render.
- Save/reopen, touch and stylus input, and annotated SVG export alignment still need manual verification.
- `--no-tree-shake-icons` is a workaround for the SDK caching defect. A normal `flutter build linux --release` can reproduce stale glyphs after a Dart-only icon change; run the icon checker after any build.

## 8. Manual verification (user only)

1. From the repository root, run `tools/build_linux_release.sh`. It must end with `All icons have bundled glyphs`.
2. Start `app/build/linux/x64/release/bundle/navasync_app` and open `example/BachInvention5.jpg` (or an existing project). Run the recognition through Step 16 (Duration) if needed.
3. Click **Generate Digital Score** and switch to **Digital score** or **Side by side**.
4. Select **Annotate**. **The rendered score must remain visible**; before the fix this pane turned blank grey.
5. Check every annotation toolbar icon, including the eraser mode button (Eraser active) and the selected-annotation button (an annotation selected). No CJK-looking glyphs may appear.
6. Hover over each icon and confirm the English tooltip listed in section 1.
7. Activate Select, Pen, Pencil, Highlighter, Eraser and Text in turn. Each must behave as labelled, and the active one must be highlighted.
8. With Anchor set to note, draw a Pen stroke on a note. Add a typed comment with **Text** (page or measure anchor).
9. Click **Regenerate**. The loading indicator must stop, the score must reappear, and both annotations must remain.
10. Switch to **Read**, then **Edit**. Both annotations must still be drawn, and the Edit tools must still select notes.
11. In **Edit**, change a note's pitch, then its duration. Regenerate, and check the note and annotations.
12. In **Score Layout**, set 2 measures per system. Regenerate if automatic regeneration is off. The note-anchored stroke must follow its note, and the measure-anchored comment its measure.
13. While a render is running, change the measures per system again. The final score must show the last chosen layout.
14. Move a measure to the next system, then back. Regenerate each time and check the breaks and annotations.
15. On the Bach score, confirm that the draft banner and the 23 unresolved durations remain listed in the diagnostics while notation is shown.
16. Force a failure if possible (for example strict policy on an incomplete score). The previous score must stay visible with an English failure banner and a Retry button, and the loading state must end.
17. Confirm that annotations, layers and colors are unchanged after any failed attempt.
18. Save the project, close it, and reopen it. Regenerate and confirm that edits, annotations, layers and layout are restored.
19. If any step fails, copy the pane banner and the `Regeneration #N …` log line.

**Readiness:** Step 16.8 is ready for manual verification of these fixes. It is not graphically verified. Do not start Step 17.
> **Update (2026-12-16):** The user restored the five recovered annotation files. They are now connected to the current app without replacing the newer geometry and preview code. The digital score uses an explicit-size `AnnotationSurface` in all modes, and annotation pointers are routed only in Annotate mode. Project save/load preserves schema 1 annotations; layout settings, clipboard controls, and annotated SVG export are reconnected. Release build ID: `9e35ee61a300f9383638ab863fe37dbe`; 117/117 Material icons were found. The pure Dart project/layout check passed. The freshly bundled C ABI generated 304 mapped notes on one SVG page with 23 draft omissions. Static analysis has no errors or warnings, 42 style infos. Flutter unit tests were blocked by denied localhost sockets. This update supersedes the earlier source-missing and stale-bundle findings below. The graphical input result and segmentation fault are not yet verified.

