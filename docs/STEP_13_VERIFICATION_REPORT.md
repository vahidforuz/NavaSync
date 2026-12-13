# Step 13 verification report — final (2026-12-12)

Branch: `feature/13-key-time-signature`. This report replaces the audit of the same day. That audit concluded NOT READY: it found 13.4.1 uncommitted, and 13.4.2 and 13.4.3 missing. Its findings are resolved below, requirement by requirement.

**Decision: Step 13 is functionally complete. Two GUI gaps are PARTIAL, and the recognition limitations listed below remain.**

- PARTIAL: moving or resizing a signature's region from the GUI.
- PARTIAL: flagging a correction for review when its geometry changes on reprocessing.
- No requirement is FAILED or BLOCKED.
- Real-score key recognition on the Bach scan remains weak. The cause is upstream (Step 11 accidental detection), and manual correction covers it.

## Status meanings

| Status | Meaning |
|---|---|
| `COMPLETE` | Implemented, integrated and verified by tests or by inspection of the running application. |
| `PARTIAL` | A required path is missing or only partly implemented. |
| `UNVERIFIED` | Implemented, but the required verification was not performed. |
| `FAILED` | Implemented, but verification failed. |
| `MISSING` | No implementation was found. |
| `BLOCKED` | The environment prevented the work. |

## Commits

| Commit | Content |
|---|---|
| `19a5996` | 13.1 key signatures |
| `8e45ebf` | 13.2 time signatures |
| `9371ac9` | 13.3 musical context |
| `d918a3b` | 13.4.1 C ABI, Dart FFI and exports |
| `5b13325` | Audit documentation |
| `8d74947` | Recognition robustness and the evaluation harness (Phase B) |
| `599b006` | 13.4.2 GUI overlays and inspectors |
| `9cf7200` | 13.4.3 signature correction and persistence |
| Final commit | 13.4.4: this report, the conflict rule, the inspector additions and the evidence screenshots |

## Requirements and evidence

### 13.1 Key signatures

**15 values, clefs, roles, cancellations, explicit uncertainty — COMPLETE (accuracy limited).**

- Sources: `core/src/recognition/key/key_signature.cpp` (`recognizeKeySignatures`).
- Tests: `tests/unit/test_key_signature.cpp`, passing.
- Evaluation: P 0.978, R 0.845, F1 0.906, classification 84/87 (see Evaluation).
- The mode is never inferred. The inspector shows "not determined".

**Bach Invention 5 (scan) key recognition — PARTIAL (recognition quality).**

- 3 of 12 staff-start keys are found, 2 of them read as −1.
- The cause is Step 11: the accidental detector finds few of the 36 flats, and no clef is recognized.
- A manual correction fixes the context (see Manual correction preservation).

### 13.2 Time signatures

**Numeric, multi-digit, common, cut, changes, distractors — COMPLETE (accuracy limited).**

- Sources: `core/src/recognition/time/time_signature.cpp`.
- Tests: `TimeSignature.*`.
- Evaluation: P 1.000, R 0.833, F1 0.909, classification 15/15.
- Common time is missed on the simulated-scan and rotated pages.

### 13.3 Musical context

**Inheritance across measures, systems and pages; grand staves; courtesy and repeated signatures; unknown and conflict — COMPLETE.**

- Sources: `core/src/recognition/context/musical_context.cpp` (`resolveMusicalContext`).
- Tests: `MusicalContext.*` (unit), including `AcrossSystemsAndPages`.

**Correction-driven recalculation (an audit gap) — COMPLETE.**

- `applySignatureCorrections` runs inside `Session::effectiveRecognition`, before context resolution. Every edit therefore resolves context again in the same transaction.
- Tests:
  - `CApi.SignatureCorrectionsDriveContextAndPersist`: a 3/4 correction on page 1 changes page 2 to 3/4 with source `P1:T100001`;
  - `SignatureCorrections.OverrideDeleteAddAndContext`.

**No 4/4 default — COMPLETE.**

- A failed reading stays unknown. `Meter{4,4}` appears only as the meaning of a recognized or chosen "C" glyph (`time_signature.cpp:652`, `signature_corrections.cpp:222`).
- Tests: the blank-region proposal returns `none` with unknown=1 (C ABI test). `SignatureCorrections.VerificationUnknownUnsupportedAndEffectivePosition` covers the same rule for corrections.

### 13.4.1 Native API, FFI and exports

**C ABI, Dart bindings and models, page and document exports — COMPLETE.**

- Commit `d918a3b`.
- C ABI tests 21/21 pass. `native_engine_test.dart` and `signatures_test.dart` pass (part of Flutter 78/78). The audit had seen these as blocked.

**Cross-page export with inherited values and sources (an audit gap) — COMPLETE.**

- `CApi.MultiPageSignatureExportUsesDocumentContext` was strengthened in `8d74947`.
- The C ABI corrections test also checks page-002 context and the root `recognized_key_signatures.json`.

**Native errors and invalid input — COMPLETE.**

- `CApi.SignatureContextJsonLookupAndErrors`.
- Invalid corrections are refused atomically (C ABI test).
- The GUI shows the refusal (`signature_ui_test.dart`).

**Memory ownership — UNVERIFIED.**

- The `ns_string_free` convention was reviewed, and the existing Dart service frees every returned string.
- No sanitizer (ASan/valgrind) run was made.

### 13.4.2 Graphical interface

**Step 13 in the pipeline: not executed, processing, completed, completed with warnings, failed; run it; native messages — COMPLETE.**

- `app/lib/src/ui/pipeline_panel.dart` (`_SignatureStepTile`) and `models/signatures.dart` (`signatureStepStatus`).
- `signature_ui_test.dart` (status unit test and pipeline row).
- Real app: screenshot `01_pipeline_step13.png`.

**Key and time overlays: grouped box, value, role, provenance marks, uncertain, deleted, warnings — COMPLETE.**

- `overlay_painter.dart` (`_paintSignatures`).
- Real app: `03_overlays_context_after_time_fix.png`, `08_after_delete.png`.
- Key members appear on the Accidentals layer: indigo for key signature, magenta for local.

**Independent layer toggles; existing layers kept — COMPLETE.**

- `OverlayLayer.{keySignatures,timeSignatures,musicalContext,signatureWarnings}`.
- Test: the layers test. Real app: `10_overlay_layers.png`.

**Alignment on the original and processed views, zoom, pan and page navigation — COMPLETE (no dedicated zoom test).**

- Overlays use the existing view transform and coordinate spaces (`signatureAt` takes a `CoordinateSpace`).
- In the real app, overlays were aligned at two zoom/pan states (`03_…` and `06_after_undo.png`).
- The processed coordinate space is exercised by the localized-proposal test.

**Selection and signature inspector (identifier, value, alterations, members, bounds in both spaces, staff, measure, effective position, provenance, verification, role, warnings) — COMPLETE.**

- `signature_inspector.dart` (`SignatureDetails`). The effective position comes from the engine's context changes.
- Test: inspector properties. Real app: `07_key_inspector_delete_confirm.png`.

**Musical context inspector per measure and staff, inherited marking, changes, sources, navigation — COMPLETE.**

- `MeasureContextDetails` and `goToSource`.
- Tests: measure context and goToSource.
- Real app: `04_measure_context_inspector.png` and `05_go_to_source.png`. Clicking the meter source selected `T100001`.

**Legend that does not rely on color alone — COMPLETE.**

- `SignatureLegend` has a text sample for each entry.
- Real app: `09_legend.png`.

**No Dart resolver — COMPLETE.**

- Dart reads `navasync.musical_context/1` only. Key names are display text.

### 13.4.3 Manual correction

**Add, edit, delete and verify key and time signatures; the 15 keys plus unknown; numerator/denominator, common, cut, unknown; unsupported values kept — COMPLETE.**

- `signature_corrections.cpp` (`checkSignatureCorrection`, `applySignatureCorrections`), `symbol_editor.cpp`, `signature_dialog.dart` and `signature_ops.dart`.
- Tests:
  - `SignatureCorrections.ValidationOfValues`, `OverrideDeleteAddAndContext`, `VerificationUnknownUnsupportedAndEffectivePosition`;
  - the C ABI corrections test;
  - the `signature_ui_test.dart` correction workflow.
- Real app: add time (`02b`), delete key (`07`, `08`).

**Localized recognition, with forced addition when it fails — COMPLETE.**

- `ns_session_assist` actions `key_signature` and `time_signature` (`proposeKeySignature`, `proposeTimeSignature`).
- Tests: `SignatureCorrections.LocalizedKeyProposal` and the C ABI proposals.
- Real app:
  - `02a_dialog_forced_manual.png`: nothing was read, and the user enters the value;
  - `02b_dialog_localized_4_4.png`: reads 4/4.
- Bug found in the real app and fixed: proposals failed because the system-support filter needs the other staves (`TimeSignatureConfig::require_system_support`).

**Staff and measure association, effective position, courtesy and repeated — COMPLETE.**

- Dialog fields Staff, "Takes effect" and Courtesy/Repeated; attributes `staff_index`, `effective_x`, `courtesy`, `repeated`.
- Test: `VerificationUnknownUnsupportedAndEffectivePosition`.

**Moving or resizing a signature's region in the GUI — PARTIAL.**

- The native update op accepts new bounds, but the GUI has no move or resize handle for a signature.
- Workaround: delete it and draw it again.

**Accidental (member) association — PARTIAL.**

- Members are recomputed from the accidentals inside the region, with a warning when their count differs from the value.
- Single accidentals are corrected with the existing accidental tools. There is no per-member picker.

**Conflicting verified signatures — COMPLETE.**

- Two corrections of one place with different values both become ambiguous with a warning, and the context does not choose either value. The graph validation reports `conflicting_signatures`.
- Test: `SignatureCorrections.ConflictingCorrectionsAreNotResolvedSilently` (added in 13.4.4).

**Toolbar (Add Key, Add Time, Edit, Delete, Verify, Association, Undo, Redo) — COMPLETE.**

- `correction.dart` (tools K, T) and `correction_toolbar.dart` (options row).
- Real app: the tools, delete, undo and redo were used. The existing correction tests pass.

**Undo and redo as one atomic step with context — COMPLETE.**

- The existing editor history.
- Tests: C ABI undo/redo with context; the GUI test.
- Real app: `06_after_undo.png` (the context returned to `? · ? · ?`). Redo was shown in the status line.

**Persistence (corrections, tombstones, signature bundle) and backward compatibility — COMPLETE.**

- Correction sets plus `ProjectPage.signatures`, which is optional.
- Tests: the C ABI correction set round trip; GUI save and reopen; `signatures_test.dart` "pages of projects saved before Step 13 load without signatures" (added in 13.4.4).

**Reprocessing: kept, no duplicates, deleted occurrences stay deleted — COMPLETE.**

- Geometric override with a tolerance of half an interline; tombstones.
- Tests: C ABI rerun; GUI rerun; the real Bach scan (below).

**Flagging corrections for review when geometry changes — PARTIAL.**

- A correction is never discarded. It stands as an addition when nothing automatic remains under it.
- There is no explicit "needs review" mark for that case.

**Confirmation before resetting corrections — COMPLETE.**

- The existing `confirmDiscardCorrections` dialog, which covers signature corrections.

**Corrected exports (the four files, page and document level) — COMPLETE.**

- `musical_context_export.cpp` writes `correction_id`, `replaces`, `effective_x`, `deleted`, `entered_value` and the corrections counts.
- Tests: C ABI document export; GUI export.

### 13.4.4 Final verification

**Final evaluation — COMPLETE.** See Evaluation.

**Regression comparison — COMPLETE.** See Regression.

**Code review — COMPLETE.**

- See Code review.
- 1 gap fixed: conflicting corrections had been resolved by order.
- 2 additions to the inspector.

**Full application acceptance (25 steps) — PARTIAL.**

- Steps 1–8, 11–13, 15–16 and 25 were performed in the real app. All 25 steps are covered by automated tests.
- Steps 9, 10, 14 and 17–24 were not performed by hand in the real app. See the Acceptance section.

## Regression results

All runs are from 2026-12-12, on the final tree.

**CMake**

| Check | Result |
|---|---|
| `cmake --preset default` | Passed |
| `cmake --build --preset default -j8` | Passed |

**C++ tests**

| Suite | Result | Baseline |
|---|---|---|
| Full `ctest --preset default -j8` | **432/432 passed**: 327 unit, 84 integration, 21 C ABI; 0 failed, 0 skipped | 423/423 |
| Focused, original regex `KeySignature\|TimeSignature\|MusicalContext\|CApi.SignatureContext\|CApi.DocumentSignature\|CApi.MultiPageSignature` | **107/107 passed** | 104/104 (3 tests were added in `8d74947`) |
| Focused regex plus `SignatureCorrections\|CApi.SignatureCorrections` | **113/113 passed** | — |
| C ABI (`^CApi`) | **21/21 passed** | — |

**Flutter**

| Check | Result |
|---|---|
| `flutter test --no-pub`: unit, widget and Dart FFI tests (`native_engine_test.dart` loads the real engine) | **78/78 passed** (74 before 13.4.2) |
| Flutter `integration_test` | **Not executed**: the repository has no `integration_test` directory. The widget tests drive the real native engine. |
| `flutter analyze --no-pub` | No issues |
| `flutter build linux --no-pub` (release) | Passed |

Nothing was blocked.

## Evaluation (`tools/evaluate_signatures.py`, reference `tests/data/step13/signature_reference.json`)

**Dataset**

- 9 inputs, 17 scored pages, 171 staves. 1 page is excluded: BWV 1007 page 6 is turned by 180° in Step 3.
- It covers:
  - a real scan (Bach Invention 5);
  - LilyPond multi-page scores, including piano grand staves, sharps, flats, zero keys and meter changes between movements;
  - 300 dpi, simulated-scan, rotated and 72 dpi derivatives.
- The dataset is small and was inspected during tuning (no held-out split). The numbers are not production accuracy.

**Results**

| | Expected | TP | FP | FN | Ambiguous | Precision | Recall | F1 | Classification |
|---|---|---|---|---|---|---|---|---|---|
| Key signatures | 103 | 87 | 2 | 16 | 3 | 0.978 | 0.845 | 0.906 | 84/87 (0.966) |
| Time signatures | 18 | 15 | 0 | 3 | 0 | 1.000 | 0.833 | 0.909 | 15/15 (1.000) |

**Context resolution** (434 measure contexts)

- Key correct: 378 (0.871).
- Meter correct: 408 (0.940).

The metrics are identical to Phase B (`8d74947`). The 13.4.2 and 13.4.3 changes only affect corrections and localized proposals.

**Bach Invention 5**

- Original (13.3 recognizers):
  - time: 2/2 common time found on staves 1 and 2;
  - key: 3 ambiguous occurrences (−1, −3, −1).
- Final:
  - unchanged for key: 9 of 12 missed, 2 read as −1;
  - common time is still found on both staves.
- The key weakness comes from Step 11 accidental detection and missing clef recognition on this scan.

**Manual correction preservation on Bach** (C ABI, `ns_session_edit` → `ns_session_run` RERUN from noteheads)

- Before correction: 0/36 measure contexts have key −3.
- After one key correction of K1 to 3 flats: 18/36 have −3. These are all treble-staff measures across the systems, sourced from `P1:K100001`. Their status moved from ambiguous to partially_resolved.
- After reprocessing: the same 18/36 and exactly 1 manual occurrence. The correction was preserved without duplicates.

**Remaining recognition weaknesses**

- Bach key signatures (above).
- 2 key false positives: a single local accidental after the clef at a system start.
- Common time missed on the simulated-scan fugue and the rotated cello page.
- On the 72 dpi page, staff detection finds 8 staves instead of 7.
- Additive and fractional meters are unsupported.

## Full application acceptance

**Method**

- The release build ran under WSLg with `GDK_BACKEND=x11`. Input was driven through XTEST, and windows were captured with `import -window <id>`.
- The audit had believed capture was impossible; root-window capture fails, but per-window capture works.
- Fixture: a two-staff synthetic scan, `sample_scan.png`.
- Screenshots: `docs/step13_acceptance/`.

**Steps 1–4: import, run through Step 13, display keys and times**

- Real app (`01`, `03`). Keys are shown as `K 2♯`.
- On this scan the automatic 4/4 was not read. It was added manually.

**Steps 5–6: select a signature and inspect it**

- Real app (`07`).

**Steps 7–8: select a measure and inspect its context**

- Real app (`04`). Source navigation worked (`05`).

**Steps 9–10: add and modify a key signature**

- Automated only: the GUI test, plus the C ABI test (2♯ changed to 3♯).

**Step 11: add a time signature**

- Real app (`02b`, `03`).

**Step 12: delete a signature**

- Real app (`07`, `08`).

**Steps 13–14: context propagation**

- Real app for one page (`03`: 4/4 propagated to all measures of both staves).
- Across pages: automated only (C ABI, page 2 gets `P1:T100001`).

**Steps 15–16: undo and redo**

- Real app (`06`, plus "Redone: Correct time signature").

**Steps 17–24: save, close, reopen, persistence, rerun, protection, export, validation**

- Automated only (`signature_ui_test.dart` corrections workflow; C ABI test).
- Not performed by hand in the real app.

**Step 25: earlier stages still work**

- The full C++ and Flutter suites pass.
- In the real app, stages 1–12 completed and the existing correction tools rendered.

## Code review

**Scope**

- The Step 13 diff since `5b13325` (C++, C ABI, Dart).
- Checked: placeholders, hardcoded results, mocks, TODO/FIXME, disconnected controls, FFI, errors, ownership, references, identifiers, persistence and propagation.

**Found and fixed in this verification**

- Two corrections of one place with different values were resolved silently by order. They are now both ambiguous with a warning, and a test covers it.
- The signature inspector now shows the engine's effective position.
- The measure context inspector lists the context changes in the measure.

**Found and fixed during 13.4.2 and 13.4.3**

- The localized time proposal always failed (system-support filter).
- The release icon font was stale: the Flutter build cache stamp ignores `app.dill`. Delete `.dart_tool/flutter_build/*/release_bundle_linux-x64_assets.stamp` after adding icons.
- The correction symbol showed as an "Other" filter chip.
- A slow document-export test exceeded the default 30 s timeout under parallel load; it now has a 3 min timeout.
- `applySignatureCorrections` was not idempotent.

**Checks with no finding**

- No TODO/FIXME or placeholder in the Step 13 code.
- No Dart copy of the resolver.
- Ids come from the editor, so corrections cannot be duplicated (`K100001`…).
- Correction references are validated by `validateGraph`.

**Not done**

- Sanitizer run.

## Known limitations and remaining work

1. Moving or resizing a signature region in the GUI (PARTIAL).
2. A "needs review" mark for corrections whose geometry changed on reprocessing (PARTIAL).
3. No per-member key accidental picker (PARTIAL).
4. Real-app manual verification of acceptance steps 9, 10, 14 and 17–24 (automated only).
5. A sanitizer run for C ABI memory ownership (UNVERIFIED).
6. The recognition weaknesses listed under Evaluation.
7. Cross-page staff correspondence assumes the same staff slots. Instrument identity is not tracked.

None of these blocks the use of Step 13 results with manual correction. No Step 14 work was started.

## Environment commands

```bash
export PATH=$PWD/third_party/toolchain/bin:$PATH
cmake --preset default && cmake --build --preset default -j8 && ctest --preset default -j8
python3 tools/evaluate_signatures.py --cli build/default/tools/navasync-cli --out /tmp/eval --json /tmp/eval.json
cd app && flutter test --no-pub && flutter analyze --no-pub && flutter build linux --no-pub
```
