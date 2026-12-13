# OMR pipeline audit: Steps 1–16

Scope: find why Steps 14–16 were not shown in the running application,
check the integration of every stage from source code and execution, and
fix what was confirmed. The application was **not** launched (task rule),
so nothing here claims verification in the running GUI.

## 1. Root cause: Steps 14–16 missing in the panel

**A stale desktop build.** It is not a missing integration.

- `app/build/linux/x64/release/bundle` was built on 2026-12-12 22:45.
- The Step 14–16 Dart sources date from 2026-12-13:
  - `models/pipeline.dart`;
  - `ui/pipeline_panel.dart`;
  - `models/duration.dart`;
  - `ui/duration_inspector.dart`.
- Evidence from the bundle:
  - Its `libapp.so` contains the Step 13 tile text ("13. Key & time").
  - It contains none of "Ledger lines", "Pitch and octave",
    `pitch-step-details` or `duration-step-details`.
  - Its `lib/libnavasync_c.so` exports neither `ns_session_recalculate_pitches`
    nor `ns_session_recalculate_durations`.
- The bundle's Dart code and engine are consistent with each other (an
  older ABI), so it loads without error and simply shows the old 13-step
  pipeline.

**Source is complete:**

- The current source registers all 16 steps.
- `NS_ABI_VERSION` and `kExpectedAbiVersion` are both 9.
- All 47 `ns_*` symbols bound in `bindings.dart` are exported by
  `build/default/bindings/c_api/libnavasync_c.so`.
- "Run page" runs `Stage.last` (= duration, engine stage 15).

**Ruled out:**

- Stage list stopping at 13; hard-coded maximum; off-by-one.
- Filtering or conditional rendering: the tiles are unconditional.
- ABI mismatch in the source tree.
- Layout: the Step 13 detail list is collapsed by default and the stage
  list is a scrolling `ListView`.

**Remedy:** rebuild the application bundle (§7). The app's Linux CMake
rebuilds `libnavasync_c` from this repository and installs it into the
bundle's `lib/`, which the loader tries before the build trees.

## 2. Stage mapping

| Step | Display name | Native (`session.cpp`) | C ABI | Dart `Stage` | Run | Results |
|---|---|---|---|---|---|---|
| 1 | Import | 1 | `NS_STAGE_IMPORT`=1 | `import`(1) | `ns_session_run` | page/status JSON |
| 2 | Preprocessing | 2 | `NS_STAGE_PREPROCESSING`=2 | `preprocessing`(2) | 〃 | views 1–3 |
| 3 | Deskew | 3 | `NS_STAGE_DESKEW`=3 | `deskew`(3) | 〃 | views 4–5 |
| 4 | Staff detection | 4 | `NS_STAGE_STAFF_DETECTION`=4 | `staffDetection`(4) | 〃 | page JSON, staff overlay |
| 5 | Staff removal | 5 | `NS_STAGE_STAFF_REMOVAL`=5 | `staffRemoval`(5) | 〃 | mask/removed views |
| 6 | Noteheads | 6 | `NS_STAGE_NOTEHEADS`=6 | `noteheads`(6) | 〃 | symbols JSON |
| 7 | Stems | 7 | `NS_STAGE_STEMS`=7 | `stems`(7) | 〃 | symbols, relationships |
| 8 | Beams & flags | 8 | `NS_STAGE_BEAMS_FLAGS`=8 | `beamsFlags`(8) | 〃 | 〃 |
| 9 | Clefs | 9 | `NS_STAGE_CLEFS`=9 | `clefs`(9) | 〃 | 〃 |
| 10 | Rests | 10 | `NS_STAGE_RESTS`=10 | `rests`(10) | 〃 | 〃 |
| 11 | Accidentals | 11 | `NS_STAGE_ACCIDENTALS`=11 | `accidentals`(11) | 〃 | JSON 9–10 |
| 12 | Barlines & measures | 12 | `NS_STAGE_BARLINES`=12 | `barlines`(12) | 〃 | measures JSON |
| 13 | Key/time signatures, context | computed with 12 | (none) | (none): `PipelineStep` 13 → runs `barlines` | `ns_session_run(…,12)`, `recalculateContext` | signature/context JSON |
| 14 | Ledger lines | 13 | `NS_STAGE_LEDGER_LINES`=13 | `ledgerLines`(13) | `ns_session_run`, `recalculateLedgerLines` | JSON 21–25 |
| 15 | Pitch and octave | 14 | `NS_STAGE_PITCH`=14 | `pitch`(14) | `ns_session_run`, `ns_session_recalculate_pitches` | JSON 26–29, view 21 |
| 16 | Duration | 15 | `NS_STAGE_DURATION`=15 | `duration`(15) | `ns_session_run`, `ns_session_recalculate_durations` | JSON 30–34, views 22–23 |

`Stage.step` maps engine stages 13–15 to Steps 14–16. The graphical
order is now a single non-widget list, `pipelineSteps` in
`models/pipeline.dart`, which the panel iterates. A test checks it against
`navasync_c.h`.

## 3. Audit matrix (Steps 1–16)

Legend: C = complete, P = partial, — = not applicable, U = unverified in
the GUI (static and pure tests only).

| Step | Native impl. / exec. | C ABI | Dart FFI / models | Flutter state | Panel tile & controls | Overlays | Corrections | Persistence | Tests | Overall |
|---|---|---|---|---|---|---|---|---|---|---|
| 1 Import | C | C | C | C | C (U) | view 0 | — | status | C | Complete (GUI U) |
| 2 Preprocessing | C | C | C | C | C (U) | views 1–3 | — | 〃 | C | Complete (GUI U) |
| 3 Deskew | C | C | C | C | C (U) | views 4–5 | — | 〃 | C | Complete (GUI U) |
| 4 Staff detection | C | C | C | C | C (U) | staff overlay | — | page JSON | C | Complete (GUI U) |
| 5 Staff removal | C | C | C | C | C (U) | mask/removed/comparison | — | 〃 | C | Complete (GUI U) |
| 6 Noteheads | C | C | C | C | C (U) | view + GUI overlay | symbol edit | symbols + corrections | C | Complete (GUI U) |
| 7 Stems | C | C | C | C | C (U) | view 11 | symbol edit | 〃 | C | Complete (GUI U) |
| 8 Beams/flags | C | C | C | C | C (U) | view | symbol edit | 〃 | C | Complete (GUI U) |
| 9 Clefs | C | C | C | C | C (U) | view 13 | symbol edit | 〃 | C | Complete (GUI U); recall limited on photos (see `STEP_13_CONTEXT_FIX_REPORT.md`) |
| 10 Rests | C | C | C | C | C (U) | view 14 | symbol edit | 〃 | C | Complete (GUI U) |
| 11 Accidentals | C | C | C | C | C (U) | view | symbol edit | 〃 | C | Complete (GUI U) |
| 12 Barlines/measures | C | C | C | C | C (U) | views 17–18 | symbol edit | measures JSON | C | Complete (GUI U) |
| 13 Signatures/context | C | C | C | C | C (U), runs stage 12 | signature overlay, inspector | signature dialog | `signatures` | C | Complete (GUI U) |
| 14 Ledger lines | C | C | C (`ledger_model_test`) | C | C (U) + `_LedgerStepDetails` | views 19–20 | ledger symbols, recalculation | `ledger` | C | Complete in source; GUI U |
| 15 Pitch | C | C | C (`pitch_model_test`) | C | C (U) + `_PitchStepDetails` | view 21, labels | pitch overrides (notehead attributes) | `pitch` | C | Complete in source; GUI U |
| 16 Duration | C | C | C (`duration_model_test`) | C | C (U) + `_DurationStepDetails` | views 22–23 | dots, duration overrides | inside the `pitch` bundle (rests, candidates, report, rhythm, dots) | C | Complete in source; GUI U |

Initial and final matrices are the same apart from the panel row order,
which is now a tested list. The only defect found was the stale build,
which is outside the source tree.

Inspectors are wired in `ui/inspector.dart`, which imports
`pitch_inspector.dart`, `duration_inspector.dart` and
`signature_inspector.dart`; it is used by `right_sidebar.dart`. They are not
orphan files.

## 4. Dependencies and invalidation

- **Native** (`Session::invalidateLocked`, `session.cpp:364`): a change or
  rerun at stage *k* marks every later stage of that page `stale`.
- **Recognition stages** (6–12, and 15 for augmentation dots) are computed
  together.
- **Step 13** is recomputed with stage 12, or by `recalculateContext`.
- **Steps 14–16** are rerun from corrected symbols by
  `recalculateLedgerLines`, `ns_session_recalculate_pitches` and
  `ns_session_recalculate_durations`.
- **Assessment:**
  - The linear invalidation is correct but conservative: for example, a
    rest correction also stales ledger lines.
  - Narrowing it would change established native behaviour, so it was
    left as is and documented here.

## 5. Changes made

- `app/lib/src/models/pipeline.dart`: `PipelineStep` and `pipelineSteps`,
  the 16 steps in display order, with Step 13 as a non-engine row.
- `app/lib/src/ui/pipeline_panel.dart`:
  - the stage list is built from `pipelineSteps` instead of an ad-hoc
    filtered loop;
  - the expanded Step 13 details are capped at 12 lines.
- `app/lib/src/models/signatures.dart`: `limitDetails()`.
- `app/test/pipeline_steps_test.dart` (new, pure Dart):
  - 16 steps in order, numbered 1–16;
  - Steps 14–16 ↔ engine stages 13–15;
  - stage values and ABI version parsed from `navasync_c.h`;
  - loader candidate order;
  - detail capping.
- No native, C ABI or project-format change.

## 6. Verification

| Check | Result |
|---|---|
| C++ build (`cmake --build --preset default`) | up to date, no errors |
| C++ tests (`ctest --preset default`) | 564 / 564 pass |
| C ABI tests (`navasync_capi_tests`, label) | 26 / 26 pass; include running to `NS_STAGE_DURATION` and the pitch/duration recalculation |
| Pure Dart tests (9 files without widgets, including `native_engine_test.dart`, which loads the real library and runs to `Stage.last`) | 45 / 45 pass |
| `flutter analyze` | no issues |
| Native CLI | see below |

Native CLI command:

```
build/default/tools/navasync-cli test-scores/single_page_piano.png -o <out> --musicxml
```

- 12 staves, 6 systems, 18 measures.
- 103 ledger lines; 260 pitches, all resolved; 260 durations resolved.
- 10 rests; 36 augmentation dots (18 rejected candidates).
- Measure rhythm: 21 incomplete, 10 not sequential, 5 with unresolved
  events.
- `musical_data.json` (`navasync.musical_data/1`) is written.
- `preview_score.musicxml`: 260 notes and 10 rests, 0 omitted.
- Every Step 14–16 artifact is present in `page-001/recognition/`:
  - `recognized_ledger_lines.json`, `ledger_line_associations.json`,
    `extended_staff_geometry.json`, `staff_assignment_report.json`;
  - `interpreted_notes.json`, `pitch_candidates.json`;
  - `interpreted_rests.json`, `duration_candidates.json`,
    `recognized_augmentation_dots.json`, `measure_rhythm_report.json`,
    `musical_data.json`.
- No accuracy is claimed: there is no ground truth for this page.

Not run, per task rules: widget, application and end-to-end tests, app
launch and desktop builds.

## 7. Manual verification

```bash
cd /home/vahid/NavaSync
export PATH="$PWD/third_party/toolchain/bin:$PATH"
cmake --build --preset default          # engine + C ABI (build/default/bindings/c_api/libnavasync_c.so)
cd app
/home/vahid/flutter/bin/flutter pub get
/home/vahid/flutter/bin/flutter build linux --release   # rebuilds libnavasync_c into the bundle
./build/linux/x64/release/bundle/navasync_app
# or, for a development run instead of the release bundle:
# /home/vahid/flutter/bin/flutter run -d linux
```

To confirm which library the bundle uses, run:

```bash
nm -D --defined-only build/linux/x64/release/bundle/lib/libnavasync_c.so | grep -c ns_session_recalculate_durations
```

It must print 1.

Open `test-scores/single_page_piano.png` with the app's open-document action. Then
click **Run page** (or **All pages**).

Acceptance checklist (not yet executed):

- [ ] The panel lists 16 steps, numbered 1–16, with 14 Ledger lines,
  15 Pitch and octave and 16 Duration last.
- [ ] Steps 14, 15 and 16 can each be run individually from their tile menu
  (Run only / Re-run / Run up to).
- [ ] Run page / All pages finishes with Step 16 completed.
- [ ] The ledger line, pitch label, duration label and augmentation dot
  overlays display and toggle independently.
- [ ] Selecting a notehead or rest shows the pitch and duration inspectors
  with native values.
- [ ] A manual correction (for example a clef, key or notehead) marks later
  stages stale, and recalculation updates pitches and durations.
- [ ] Save project, reopen: Steps 13–16 show restored results; corrections
  are kept.
- [ ] MusicXML export after a pitch or duration correction contains the
  corrected value.

## 8. Remaining limitations

- GUI visibility, overlays, inspectors and persistence round trips are
  unverified in the running app.
- Native invalidation is linear (conservative).
- Recognition accuracy limits are documented in `limitations.md` and
  `STEP_13_CONTEXT_FIX_REPORT.md`; there is no pitch or duration ground
  truth for the test pages.

## 9. Readiness

**READY FOR MANUAL APPLICATION VERIFICATION**, after the application bundle
is rebuilt (§7).
