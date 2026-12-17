# Step 16.8 Linux rendering diagnostics — 2026-12-16

Branch `feature/16.8-score-annotations-second` (user confirmed); working directory `/home/vahid/NavaSync`. No application or graphical test was run for this report.

## Read-only environment findings

| Item | Observation |
| --- | --- |
| OS / kernel | Ubuntu 24.04.4 LTS on `6.18.58.1-microsoft-standard-WSL2`, x86-64. WSLg 1.0.79. |
| Graphics device | PCI `0a5d:00:00.0`, class `0x030200`, Microsoft vendor `0x1414`, device `0x008e`, `dxgkrnl` driver. No physical GPU model identified. `/dev/dri` and `/dev/dxg` are absent in this environment. |
| Display | `DISPLAY=:0`, `WAYLAND_DISPLAY=wayland-0`; `XDG_SESSION_TYPE` unset. WSLg's Xwayland reports failed glamor initialization and software fallback in `/mnt/wslg/stderr.log`. The exact GTK display path in the user's launch is unconfirmed. |
| Mesa | Ubuntu Mesa packages `25.2.8-0ubuntu0.24.04.5`; WSLg reports its own Mesa 23.1.0. `zink_dri.so`, `d3d12_dri.so` and `swrast_dri.so` are installed. |
| EGL / Vulkan | GLVND Mesa EGL vendor JSON points to `libEGL_mesa.so.0`. Multiple Vulkan ICD JSON files, including Lavapipe (`lvp_icd.json`), exist. Runtime device availability is unverified. |
| Graphics overrides | `LIBGL_ALWAYS_SOFTWARE`, `MESA_LOADER_DRIVER_OVERRIDE`, `GALLIUM_DRIVER`, `DRI_PRIME`, `EGL_PLATFORM`, `VK_ICD_FILENAMES`, `VK_DRIVER_FILES` and `LD_LIBRARY_PATH` are unset in this shell. The user's launch environment may differ. |
| Diagnostic tools | `lspci`, `glxinfo`, `eglinfo`, `vulkaninfo` and `coredumpctl` are unavailable. No packages were installed. |

The user's logs show Mesa attempted Zink, then could not choose a Vulkan physical device or create a DRI2 screen. No explicit Zink override was found in this shell or the app source. **Why Mesa chose Zink is unconfirmed.** These warnings establish graphics initialization trouble, not the segmentation fault's cause. `LIBGL_ALWAYS_SOFTWARE=1` requests Mesa software rendering; it does not itself prove which backend ultimately rendered a frame.

## Installed Flutter and the release runner

`bin/cache/flutter.version.json` identifies Flutter 3.47.6 stable, Dart 3.13.5, engine revision `692136cb6582dbfc5af3fb33c2515a069f2f66d0`. The bundled `libflutter_linux_gtk.so` has the same SHA-256 as `app/linux/flutter/ephemeral/libflutter_linux_gtk.so`. The Linux engine source defaults `FlDartProject.enable_impeller` to true and the user's log confirms Impeller OpenGLESSDF was used in that run. The runner creates `FlDartProject` and `FlView` directly; it did not previously choose a backend.

The installed engine supports `fl_dart_project_set_enable_impeller(project, FALSE)` and the bundled Flutter library exports it. A diagnostic-only, opt-in runner setting, `NAVASYNC_DIAGNOSTIC_DISABLE_IMPELLER=1`, now invokes that setter before `fl_view_new`. Default behavior is unchanged. C++ syntax compilation passed. **The current release executable was built before this source change, so it ignores this setting until rebuilt.**

The installed `flutter_tools` accepts `--no-enable-impeller`, but its help says non-mobile platforms ignore the option. Its Linux launcher passes an engine environment switch. `GetSwitchesFromEnvironment()` in the installed engine is compiled out under `FLUTTER_RELEASE`, so setting `FLUTTER_ENGINE_SWITCHES` on the existing release executable does not disable Impeller. Do not use `navasync_app --no-enable-impeller` as a release comparison.

The engine also supports `FLUTTER_LINUX_RENDERER=software`, which selects Flutter's software compositor and warns that not all features are supported. This is a separate optional diagnostic from Mesa's `LIBGL_ALWAYS_SOFTWARE=1`, not a proposed permanent setting.

## Manual four-way comparison (user only)

First, after a writable Flutter SDK and CMake are available, rebuild the runner and app from the matching annotation sources with `tools/build_linux_release.sh`. The current binary does not contain the opt-in Impeller setting or recent Dart geometry guards. Record the SHA-256 and timestamp of `bundle/lib/libapp.so` before comparing. If the annotation sources are still absent, a fresh build cannot meaningfully test the compiled annotation UI.

Run each case from a fresh process, open the same score and project, select Annotate, draw the same stroke, zoom, change page and regenerate. Save the terminal log. From the bundle directory:

```bash
cd /home/vahid/NavaSync/app/build/linux/x64/release/bundle
set -o pipefail

# A: default
./navasync_app 2>&1 | tee /tmp/navasync-168-A.log

# B: request Mesa software rendering, retain default Impeller setting
LIBGL_ALWAYS_SOFTWARE=1 ./navasync_app 2>&1 | tee /tmp/navasync-168-B.log

# C: disable Impeller through the rebuilt runner's opt-in setter
NAVASYNC_DIAGNOSTIC_DISABLE_IMPELLER=1 ./navasync_app 2>&1 | tee /tmp/navasync-168-C.log

# D: combine B and C
LIBGL_ALWAYS_SOFTWARE=1 NAVASYNC_DIAGNOSTIC_DISABLE_IMPELLER=1 ./navasync_app 2>&1 | tee /tmp/navasync-168-D.log
```

For each run, note whether it exited normally or with signal 11; whether annotation activation, stroke drawing and preview work; the presence of the `Using the Impeller rendering backend` line; and any `TransformLayer` errors. For C and D, confirm `NavaSync diagnostic: Impeller disabled for this process` appears. If it does not, the binary is stale and those runs cannot compare Impeller. The absence of an Impeller line alone is insufficient proof of the alternative renderer. Capture `LIBGL_DEBUG=verbose MESA_LOG_LEVEL=debug` in a separate run if driver selection is unclear. Those logs may reveal the loaded driver; if they do not, the software or hardware renderer remains unconfirmed because `glxinfo` and `eglinfo` are unavailable.

If A–D are inconclusive, an optional **separate** one-process Flutter software-compositor check is `FLUTTER_LINUX_RENDERER=software ./navasync_app 2>&1 | tee /tmp/navasync-168-E.log`. The installed Linux engine logs `Using the software renderer` for this setting and warns that some features are unsupported. It is not equivalent to B and is not a production recommendation. A separate `GDK_BACKEND=x11` or `GDK_BACKEND=wayland` run may help distinguish WSLg display paths; keep every other condition the same.

Interpretation: a crash only in A/C points toward Mesa hardware versus software selection; a crash only in A/B points toward Impeller; a crash in all four points elsewhere or to a shared path. These are **hypotheses**, not diagnoses. A successful run must include the annotation operation that previously failed. Do not adopt software rendering permanently from this matrix alone.

For a stack trace, run `tools/diagnose_app_crash.sh` manually from the repository root and send its `asan.*`, `ubsan.*` and `app.txt` files. It substitutes the existing ASan native library, so note that its runtime differs from A–D. `coredumpctl` and `gdb` are unavailable here; the kernel's core pattern pipes to `/wsl-capture-crash`, `ulimit -c` is 0, and no accessible core was found. If the script gives no trace, provide the exact launch command and complete log for the crashing case.

## Current status

No graphics backend was changed permanently. The warning sequence, invalid matrix and segmentation fault have **no confirmed common cause**. See `STEP_16_8_ANNOTATION_CRASH_REPORT.md` for native libraries, source findings and test results.
