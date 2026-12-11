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
