# Step 16.8 annotation crash investigation — 2026-12-16

User-confirmed branch: `feature/16.8-score-annotations-second`. Working directory: `/home/vahid/NavaSync`. No Git command, app launch, widget test, graphical test or driver change was performed.

## Findings and classification

| Finding | Classification | Evidence |
| --- | --- | --- |
| Missing annotation source | **Confirmed blocker** | Fresh `rg --files app/lib app/test` and class/import searches find no annotation controller, toolbar, surface, painter, model, anchor resolver, persistence or tests. `strings` on the old bundled `libapp.so` shows `AnnotationSurface`, `AnnotationController`, `Annotate` and imports of missing `annotation_ui.dart` and `annotations.dart`. The binary and source checkout do not match. |
| Invalid matrix in the old compiled annotation UI | **Cause unconfirmed** | The reported `TransformLayer` error proves Flutter received an invalid matrix. An earlier report found `StackFit.expand` under unbounded `InteractiveViewer` constraints in the missing annotation source; the old `libapp.so` predates that reported fix. Without that source or a graphical stack, this is a strong hypothesis, not proof for the current run. |
| Non-finite geometry in present source | **Code-level defects guarded** | `app_state.dart` viewer fit/zoom paths accepted unbounded sizes; `svg_scene.dart` accepted non-finite viewBox or transform values; `digital_score.dart` could mark a fit done while viewport geometry was unavailable. The current source now validates finite positive geometry, matrix entries and invertibility and defers fitting until valid. These changes are not in the old compiled `libapp.so`. |
| Segmentation fault | **Root cause unconfirmed** | No accessible core, ASan application report, crashing-thread backtrace or instruction pointer exists. EGL/Zink warnings and the cursor-theme warning do not locate the fault. A fault occurred both before and after the bundled native library was replaced. |
| Native C ABI | **No fault found in isolated tests** | Existing ASan C API binary passed the focused event-listing and rendered-preview tests, 2/2. This does not exercise Flutter annotation drawing or prove all native paths safe. |

## Current execution paths

In the **source present here**, the Regenerate button calls `AppState.generatePreview`, then `PreviewController.generate`, Dart FFI workers, C ABI session preview/render, native MusicXML and Verovio, SVG transfer, `buildSvgScene`, and `DigitalScorePane` painting inside an `InteractiveViewer`. The image viewer has a separate `AppState.transform`. NativeEngine tracks active worker isolates and waits for them before destroying its C session; C `Session::close` takes its state and render locks. The old native event-listing use-after-free is fixed in current source and in the bundled library copied from `build/default` earlier in this session.

The **compiled annotation path** is not reconstructible from the old `libapp.so` strings. Annotate activation, tool selection, pointer down/move/up, commit, anchoring, page switch, overlay disposal and annotation persistence cannot be verified against source in this checkout. The C ABI receives musical editing and preview operations, but there is no evidence that annotation-only pointer operations call it. Do not attribute the annotation crash to C++ without a stack trace.

## Graphics and libraries

The host is Ubuntu 24.04.4 on WSL2 with WSLg 1.0.79. No `/dev/dri` or `/dev/dxg` is accessible. The user's log confirms the default Impeller OpenGLESSDF backend and shows Mesa attempting Zink without a Vulkan physical device. It does not prove that the crash occurred in Impeller or Mesa. See `STEP_16_8_LINUX_RENDERING_DIAGNOSTICS.md` for driver inventory and the manual A–D backend comparison.

The release executable is x86-64 ELF with `$ORIGIN/lib` RUNPATH. `ldd` reports no missing direct dependencies. The bundled Flutter library matches the SDK's ephemeral library byte for byte. Both bundled and default NavaSync libraries report C ABI 10 and have matching SHA-256 after the earlier replacement. The bundled `libapp.so` is still dated 2026-12-14 12:06 and predates all current Dart fixes. The NavaSync native library has an absolute third-party PDFium/Verovio RUNPATH into this workspace; this is a portability concern, not evidence of this crash.

## Code changes in this investigation

- `app/linux/runner/my_application.cc`: opt-in `NAVASYNC_DIAGNOSTIC_DISABLE_IMPELLER=1` calls the installed `fl_dart_project_set_enable_impeller(project, FALSE)` before creating the Flutter view. Default backend remains unchanged. The current release runner does not contain this change; a rebuild is required.
- Prior geometry changes in `app/lib/src/geometry/geometry_guard.dart`, `app/lib/src/state/app_state.dart`, `app/lib/src/ui/digital_score.dart`, and `app/lib/src/preview/svg_scene.dart` remain in place. Their focused pure Dart tests are `app/test/geometry_guard_test.dart` and `app/test/svg_scene_test.dart`; they could not run under this read-only Flutter SDK cache.

No annotation code, musical editing code, C ABI signature, native renderer or project data was altered during this investigation.

## Verification actually run

| Command | Result |
| --- | --- |
| `uname -a`, `/etc/os-release`, `/sys/bus/pci/devices`, WSLg logs, package queries, library inspection | Read-only environment findings above and in Linux diagnostics. |
| `file`, `ldd`, `readelf -d` on the release executable and libraries | x86-64, expected dependencies and RUNPATH; no missing shared library reported. |
| `g++ -std=c++17 -fsyntax-only -DAPPLICATION_ID='"com.example.navasync"' -Iapp/linux -Iapp/linux/flutter/ephemeral -Iapp/linux/flutter $(pkg-config --cflags gtk+-3.0) app/linux/runner/my_application.cc` | Exit 0; diagnostic runner change passes syntax compilation. No executable was built. |
| `ASAN_OPTIONS=detect_leaks=0 build/asan/tests/navasync_capi_tests --gtest_filter=CApi.MusicEventListingAfterEditsAndRenderIsMemorySafe:CApi.RenderedPreviewSvgPagesMapAndExport --gtest_brief=1` | Existing ASan binary: 2/2 passed, exit 0. |
| `ANALYZER_STATE_LOCATION_OVERRIDE=/tmp/navasync-analyzer-168-linux /home/vahid/flutter/bin/cache/dart-sdk/bin/dart analyze lib test/geometry_guard_test.dart test/svg_scene_test.dart test/preview_controller_test.dart` from `app/` | No issues found. |

`cmake`, `ninja`, `lspci`, `glxinfo`, `eglinfo`, `vulkaninfo`, `coredumpctl` and `gdb` are unavailable in this environment. Flutter SDK cache lockfile is read only. No full C++ rebuild, release rebuild, pure Dart test run or graphical test was completed here.

## Needed evidence and readiness

Restore the matching Step 16.8 annotation Dart files into this checkout without changing branch, or provide their source. Run the manual backend matrix and `tools/diagnose_app_crash.sh` yourself, then send the report directory and which A–D cases crash. A backtrace identifying the faulting library is required to distinguish graphics, Flutter engine and NavaSync native memory faults. **Step 16.8 is not ready for manual acceptance or release.**
> **Source restoration update (2026-12-16):** The annotation Dart source was restored and integrated, and a new release bundle was built (`libapp.so` build ID `9e35ee61a300f9383638ab863fe37dbe`). The missing-source and stale-bundle entries below describe the earlier state. The segmentation fault's exact native cause remains unknown because no crash backtrace is available. The new bundle has not been launched or graphically tested by the assistant.

