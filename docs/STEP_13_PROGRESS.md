# Step 13 progress (key and time signatures)

Branch `feature/13-key-time-signature` (from `feature/12-barline-measure-detection`, Step 12 = `653f791`).

**Status (2026-12-12, final):** 13.1–13.4.4 are implemented and committed. Requirement-by-requirement evidence, the regression results and the remaining PARTIAL items are in `docs/STEP_13_VERIFICATION_REPORT.md`. The sections below are a chronological log; statements such as "Next" or "missing" in earlier sections are superseded by later ones.

## 13.1 Key signature recognition (native C++) — done

### Completed
- **The 15 key signatures.** 0–7 sharps and 0–7 flats in treble, bass, alto and tenor clefs. Tenor sharps use the low pattern.
- **Order and position validation.** Each member is checked against its standard staff step (±0.65 step). An octave-displaced member gets partial credit.
  - Members out of the standard order → ambiguous.
  - Undetected members are handled by in-order gapped alignment (at least 2 detected) → ambiguous, with a warning.
- **Clefs.** The clef in effect is the last one before the signature; failing that, the clef of the same staff slot in the previous system. If no clef is known, the clef whose positions fit best is used, and the result is ambiguous.
- **Signature vs local accidentals.**
  - Grouping starts within 2.6 d of an anchor (staff start, clef, barline), with gaps ≤ 1.1 d and no notehead in between.
  - A trailing accidental is local if a notehead follows within 0.6 d at its height, or if step 11 linked it to a nearby notehead while it does not fit the next standard position.
  - Trailing members that break the pattern are released.
  - After a single barline, a lone accidental is local.
  - An unknown group of 1–2 accidentals is local.
- **Changes and cancellations.** Leading naturals cancel the previous key; naturals only → C, with `cancelled` = n.
- **Roles.**
  - `initial`;
  - `restatement` (same key at a system start);
  - `change`;
  - `courtesy` (after the last note of a system; takes effect at the next system start, and a mismatch is warned);
  - `repeated` (same key mid-system).
- **Effective keys.** Key segments per staff, and `keyAt(staff, x)`.
- **Warnings.** A missing start signature is carried over with a warning; staves of one system starting in different keys are warned.
- **Unknown and ambiguous signatures are explicit.** Unknown has no `fifths`; alternatives are listed. The mode is never inferred.
- **Manual work is preserved.** `applyKeySignatureContexts` sets the accidentals' `context`:
  - members → key signature, and their automatic notehead links are removed;
  - stray step-11 key-signature guesses → local if linked, else unknown;
  - verified or edited accidentals, and those with manual links, are never changed, and they end a group.

### Files
- `core/include/navasync/recognition/key/key_signature.hpp`, `core/src/recognition/key/key_signature.cpp` (new)
- `core/include/navasync/recognition/symbol_recognition.hpp`, `core/src/recognition/symbol_recognition.cpp`
  - config `key_signature`, result `key_signatures`;
  - runs after the final graph build when the accidental stage is enabled.
- `core/CMakeLists.txt`, `tests/CMakeLists.txt`, `tests/unit/test_key_signature.cpp` (new)

### Decisions
- Signatures are derived from the symbol graph (accidentals, clefs, barlines, noteheads); there is no new image pass and no new `SymbolType`. They are not stored as symbols, only in `SymbolRecognitionResult::key_signatures`, plus the accidentals' `context`.
- No new `RecognitionStage`, which keeps the C ABI and GUI stage lists unchanged for now.
- Ids are `K1…` in reading order (staff, then x). Roles are computed per staff slot within its system, so keys carry across systems of the page. `KeySignatureConfig::initial_fifths` carries a key from earlier pages; the caller sets it.

### Tests (2026-12-12)
- `tests/unit/test_key_signature.cpp`: 68 tests.
  - All 15 keys × 4 clefs.
  - Order, positions and unknown.
  - Local accidentals.
  - Changes, cancellations, courtesy and repeated.
  - Restatement and carried-over keys.
  - Grand staff with clef carry.
  - Manual work preserved.
  - Missing staves or clef.
- Full suite: 389/389 pass (`ctest --preset default -j8`).
- Accidental evaluation (`navasync-evaluate`), Step 11 → now:

| | Step 11 | Now |
|---|---|---|
| Clean: key-signature members labelled | 131/132 | 132/132 |
| Clean: local accidentals not taken for a key | 127/127 | 127/127 |
| Clean: notehead links | 121/121 | 121/121 |
| Noisy (3001+): key-signature members labelled | 111/112 | 112/112 |
| Noisy (3001+): local accidentals | 148/150 | 150/150 |
| Noisy (3001+): notehead links | 145/146 | 145/146 |
| Bach: detected key-zone flats labelled key signature | 6/8 | 5/8 |

  Bach detects only 8 of its 36 key-signature members (a detector limitation). Its clefs were not recognised; since the context fix (`docs/STEP_13_CONTEXT_FIX_REPORT.md`) 4 of 12 are.
- Key signatures themselves (fifths per staff) are not yet scored on synthetic pages: the generator does not label them.

### Known limitations
- On photographed pages, recognition is limited by the step-11 detector (missed members) and by clefs that are not recognised.
- A single accidental near a staff start with no clef recognised may be read as an ambiguous one-member key.
- Unusual layouts are not supported:
  - signatures split across a line break;
  - non-standard (Bartók-style) signatures;
  - mixed sharps and flats → the group ends at the first type change.
- At the end of 13.1 there was no JSON export, overlay, C ABI or GUI. Native JSON export was added in 13.3.

## 13.2 Time signature recognition (native C++) — done

### Completed
- Image-based recognition on the healed staff-removed image (`recognizeTimeSignatures(input, graph, config)`): staff-band connected components clustered horizontally (digits of one number merged across wider gaps unless a key-signature accidental or clef is there).
- Numeric: two digit rows must fill the upper/lower staff halves (height 1.35–2.7 d, edges within 0.75 d of the lines). Digits split by column gaps, touching digits split at the thinnest column; each classified by normalised correlation against 120 rendered prototypes (4 Hershey fonts × 3 weights) with a hole-count check. Readings combine best/second choices; meters must be valid (numerator 1–32, denominator power of 2). 2/4, 3/4, 4/4, 5/4, 6/8, 7/8, 9/8, 12/8, 3/2, 3/16, 12/16 tested.
- Common (C) and cut time (C + vertical stroke) by shape (left bowl, top/bottom arcs, open right side, no hole); display type kept (`numeric`/`common`/`cut`).
- Not signatures: small numbers (fingering, tuplet, measure numbers) and text fail size/position; candidates with notes between the previous barline (or staff start) and them are rejected ("not at a measure start").
- Roles per staff slot: initial, change, repeated, courtesy (after the last note of a system; effective at the next system, warned if not restated). Segments + `meterAt(staff, x)`; nullopt when unknown — 4/4 is never assumed. `TimeSignatureConfig::initial` carries a meter from the previous page.
- Grand staves/systems: each staff read independently; disagreement or a missing counterpart is warned; agreement on all staves upgrades an ambiguous reading.
- Ambiguous/unknown kept with alternatives and digit scores; rejected candidates listed with reasons.
- Manual work: candidates over verified/user-edited symbols are rejected; the graph is never modified (overlapping automatic symbols listed as `conflicts`).
- `associateTimeSignatures(result, measures)` sets `measure_id` / `measure_index` from `buildMeasures`.

### Files
- `core/include/navasync/recognition/time/time_signature.hpp`, `core/src/recognition/time/time_signature.cpp` (new)
- `symbol_recognition.hpp/.cpp` (config `time_signature`, result `time_signatures`; runs with the barline stage after the final graph), `core/CMakeLists.txt`
- `tests/unit/test_time_signature.cpp` (new), `tests/support/labeled_score.hpp/.cpp` (`commonTime()` drawer), `tests/CMakeLists.txt`

### Tests (2026-12-12)
- 18 new tests (digit classifier, 11 numeric meters, common/cut, styles 1–2 × interlines 14/20/28, change/repeated/courtesy + measure association, distractor numbers/text + mid-measure digits, grand staff, carried meter, verified symbol). Full suite 407/407 pass.
- Bach Invention 5 (real scan, common time): the C on both staves of system 1 recognised; no false positives (before the C-shape tuning, an unrecognised eighth rest gave a false C — fixed by width/aspect limits).

### Known limitations
- Prototypes are Hershey fonts; engraved music-font digits are untested on real scans (only one real page, with a C).
- Digits merged with neighbouring symbols (gap < 0.25 d) or broken by heavy staff-line removal can fail; additive (3+2/8) and fractional signatures are not supported.
- At the end of 13.2 measure association was an API only; 13.3 now uses it in the resolver and exports.

## 13.3 Musical context reconstruction (native C++) — done

- `MusicalContextResolver` derives measure-start and intra-measure contexts from corrected graph clefs, Step 13.1 keys, Step 13.2 times and Step 12 logical measures. `contextAt(page, staff, measure, x)` uses an indexed lookup. Inputs are read only; `recalculateMusicalContext(s)` rebuilds measures and contexts after corrections.
- Values carry across measures, systems and pages by established staff slot. Uncertain or changed staff grouping stops automatic carry. Established logical grand-staff measures supply missing key/meter evidence without overriding an explicit unknown; differing values remain conflicting.
- Graphical occurrences and effective changes are separate. Repeats/restatements do not change context; courtesy signatures take effect at the next system unless an explicit restatement conflicts. Intra-measure clef changes take effect at their position. Resolved, inherited, partial, unknown, ambiguous and conflicting states are explicit.
- A written cancellation to zero is confirmed; Step 13.1's *implicit* zero is not treated as confirmed evidence. Key alterations follow the seven pitch classes across octaves, without inferring mode. Unknown meters never default to 4/4. Numeric/common/cut display types and page-qualified source IDs are retained.
- Native exports: `recognized_key_signatures.json`, `recognized_time_signatures.json`, `musical_context.json`, `signature_recognition_report.json`. `processDocument` resolves across pages; independent `writePageArtifacts` calls re-resolve their current corrected page, so their standalone context file cannot include prior-page carry. A document caller can export `PageResult::musical_context` directly.

### Files and tests
- New: `core/include/navasync/recognition/context/musical_context.hpp`, `core/src/recognition/context/musical_context.cpp`, `musical_context_export.cpp`, `tests/unit/test_musical_context.cpp`.
- Updated: `core/CMakeLists.txt`, `core/include/navasync/pipeline/omr_pipeline.hpp`, `core/src/pipeline/omr_pipeline.cpp`, `core/src/pipeline/artifacts.cpp`, `tests/CMakeLists.txt`, `tests/integration/test_end_to_end.cpp`, `tests/integration/test_accidental_pipeline.cpp` (test now retains an ID across graph edits).
- 13 focused context tests; C++ build succeeded. Full regression suite: **420/420 passed** (baseline 407/407).
- Commit: `9371ac9 feat(omr): implement musical context reconstruction and propagation`.

### Remaining limitations and Step 13.4
- Cross-page staff correspondence uses established staff slot and count; instrument identity and unusual changes in staff layout remain unresolved. Independent page artifact export has no earlier-page context.
- Step 13.4: interactive key/time signature correction, correction-aware document export and overlays, C ABI/Dart FFI/Flutter integration, and final end-to-end verification. Broader recognition accuracy evaluation remains separate. No pitch, duration, MusicXML or Step 14 work is included.

## 13.4.1 Native API, Dart FFI and document exports — implementation complete

- The existing C ABI stage 12 executes Step 13 recognition. Added JSON kinds 16–20 (keys, times, context, report, context issues); `ns_session_context_at`, `ns_session_recalculate_context`, `ns_session_export_document`. Returned strings use `ns_string_free`; existing ABI values remain intact.
- Session context resolves from the current corrected graph and contiguous completed pages. Per-page exports pass document context to the existing exporter, retaining inherited clef/key/time and previous-page source IDs. Isolated pages keep unknown values. Document export writes all four signature/context files at the root and in each page directory. The CLI rewrites per-page context after complete-document processing.
- Dart bindings, typed key/time/context/change models and `NativeEngine` methods expose native results, lookup, recalculation and export. No interpretation algorithm is duplicated in Dart. Native key/time JSON now includes deskewed and original bounds, provenance and verification fields.
- Files: `bindings/c_api/include/navasync/navasync_c.h`, `bindings/c_api/src/{navasync_c.cpp,session.cpp,session.hpp}`, `core/include/navasync/{pipeline/omr_pipeline.hpp,recognition/context/musical_context.hpp}`, `core/src/{pipeline/artifacts.cpp,recognition/context/musical_context_export.cpp}`, `tools/navasync_cli/main.cpp`, `app/lib/src/{models/pipeline.dart,models/signatures.dart,native/bindings.dart,native/engine.dart}`, `tests/{capi/test_c_api.cpp,unit/test_musical_context.cpp}`, `app/test/{native_engine_test.dart,signatures_test.dart}`.
- C++ build passed; 3 new C ABI tests and 13 context tests passed. Full suite **423/423 passed** (previous 420/420). `flutter analyze --no-pub` and `flutter test --no-pub test/signatures_test.dart test/native_engine_test.dart` were attempted but stopped before analysis/tests because `/home/vahid/flutter/bin/cache` is read only. Direct `dart analyze` also stopped because `/home/vahid/.dartServer` is read only. Dart files were formatted; Flutter test results remain unverified.
- Limitations: Native key/time recognition arrays are not edited interactively yet; correction of signature occurrences belongs to 13.4.3. Core callers exporting a genuinely isolated page without document context still receive unknown values. CLI document carry requires all pages processed successfully.
- Commit pending: `.git` remains read only (`git add` cannot create `.git/index.lock`). Preserve the listed worktree files and commit with `feat(omr): integrate signature recognition and musical context through C ABI and Dart FFI` when repository metadata is writable.

### Next: 13.4.2
Graphical signature overlays and musical context inspector using these native models. Then 13.4.3 interactive correction/persistence and 13.4.4 final recognition evaluation.

## Step 13 audit (2026-12-12)

See `docs/STEP_13_VERIFICATION_REPORT.md` for the evidence table. Commits 13.1 `19a5996`, 13.2 `8e45ebf`, and 13.3 `9371ac9` are present. The 13.4.1 C ABI/Dart/export implementation remains uncommitted because `.git` is read-only; 13.4.2 overlays/inspector and 13.4.3 signature correction/persistence are missing. 13.4.4 final accuracy and application acceptance are incomplete.

CMake configure/build passed; focused Step 13 tests **104/104** and full C++ regression **423/423** passed (0 failed/skipped). Flutter test, analyze, and Linux build were attempted but all blocked before execution by the read-only SDK cache. The Bach image completed the native pipeline and produced valid signature/context JSON; full key/time/context accuracy metrics remain unavailable without scored reference data. No source regression was found; no source fix was made. **Step 13 is NOT READY for Step 14.** Next: commit 13.4.1 and verify Flutter, then complete 13.4.2, 13.4.3, and 13.4.4 in order.

## Stabilisation, Phase B: recognition robustness and real-score evaluation (2026-12-12)

### Environment
- `.git` and the Flutter SDK cache are now writable. CMake/Ninja come from `third_party/toolchain/bin` and are not on `PATH`.
- Commits `d918a3b` (13.4.1) and `5b13325` (audit documentation).
- Unblocking Flutter exposed a real 13.4.1 defect: the Dart binding of `ns_session_recalculate_context` declared three arguments for a two-argument C function, so no Flutter test compiled. This was fixed in `d918a3b`.

### Evaluation workflow
- `tests/data/step13/signature_reference.json` holds the reference annotations, verified by viewing every processed page:
  - 9 inputs, 18 pages, of which 17 are scored, and 171 staves;
  - 103 graphical key signatures and 18 graphical time signatures;
  - the effective key and meter of every page.
- The inputs:
  - Bach Invention 5 (a real scan);
  - BWV 1001, BWV 1007, WTK I prelude 1 and fugue 1 (LilyPond, multi-page);
  - the 300 dpi, simulated-scan, rotated and 72 dpi derivatives.
- `tools/evaluate_signatures.py` runs the CLI and scores the result. The matching rules are documented in the script's header:
  - staff-start occurrences only;
  - implicit (glyph-less) and inherited keys are never counted as detections;
  - context is scored per measure.
- **No held-out split:** every score was inspected while tuning.
- BWV 1007 page 6 is excluded: Step 3 turns it upside down (`orientation_deg = 180`).

### Before / after (same harness; "before" = the 13.3 recognisers)

| | Before | After |
|---|---|---|
| Time: TP / FP / FN | 6 / 13 / 12 | 15 / 0 / 3 |
| Time: precision / recall / F1 | 0.316 / 0.333 / 0.324 | 1.000 / 0.833 / 0.909 |
| Time: classification | 3/6 | 15/15 |
| Key: TP / FP / FN, P / R / F1 | 87 / 2 / 16, 0.978 / 0.845 / 0.906 | unchanged |
| Key: classification | 84/87 | 84/87 |
| Context: meter correct (434 measure contexts) | 68/444 (0.153) | 408/434 (0.940) |
| Context: key correct | 218/444 (0.491) | 378/434 (0.871) |

The number of measure contexts differs (444 vs 434); the cause of that difference was not investigated.

### Confirmed failures fixed (`core/src/recognition/time/time_signature.cpp`)
1. **A narrow symbol spanning both staff halves was read as "1 over 1"** (quarter rest, stem, thick barline). A candidate is rejected when it is no wider than 1.1 interlines and consists of a single stroke. Fused real digits, such as the "1" of 12 touching the "1" of 16, are kept, because the cluster also contains other digits.
2. **A tightly set first note hid the signature.** Its ledger line, stem or beam overlapped the signature horizontally, so the cluster left the staff or grew too wide. Such a cluster is now retried once without the components that leave the staff, then re-split at the cluster gap (`retryInsideStaff`).
3. **Notes were read as digits:** a stem reads as "1" and a head as "5" or "9" ("13/1", "5/1"). A numeric candidate is rejected when it contains a recognised notehead and a recognised stem.
4. **Engraved "4" read as "1"** (3/4 became 3/1 in LilyPond scores). In `classifyDigit`, a "1" must have no ink left of its stroke in the middle rows. Otherwise its score drops by 0.25.
5. **A sharp or natural was read as cut time.** The tallest columns, those within 85 % of the maximum, must form a single run. A ¢ stroke stands above its C; the two verticals of a sharp are about equally tall.
6. **A C split by staff-line removal was missed** (LilyPond common time): its bowl and terminals formed separate clusters. Narrow pieces centred on the middle line, no more than 0.6 interlines apart, are now merged (`cPiece`).
7. **Uncertain readings are rejected in three cases.** Each rule applies only to ambiguous or unknown readings; clearly read digits keep conflicts as warnings, as before.
   - **Over a recognised symbol:** digits over a recognised accidental, clef, notehead or rest.
   - **Unsupported in a system:** in a multi-staff system, no other staff has a signature at that position.
   - **Next to another signature:** immediately after a recognised signature, with no barline between.

Also in context (`musical_context.cpp`): an implicit zero key (no accidental after a recognised clef) now fills an *unknown* key as an **uncertain** zero, giving status `ambiguous`, provenance `automatic` and a warning. This happens only when the page has no key-signature accidentals and no unknown key. An implicit zero never replaces an established or inherited key.

### Regression tests
- `TimeSignature.TightlySetFirstNoteDoesNotHideIt`
- `TimeSignature.NotesRestsAndBarlinesAfterABarlineAreNotSignatures`
- `MusicalContext.ImplicitZeroCorroboratedByThePage`
- `CApi.MultiPageSignatureExportUsesDocumentContext` is strengthened:
  - page 2 restates clef and key but has no time signature (new `SyntheticScoreOptions::with_time_signature`);
  - the test asserts that page 2 inherits 4/4 with source `P1:…`, in the session and in the exported page file.

Both time-signature tests fail on the previous recogniser and pass now.

Results:
- full C++ suite **426/426** (322 unit, 84 integration, 20 C ABI);
- focused Step 13 tests **107/107**;
- Flutter **74/74**;
- `flutter analyze`: no issues.

### Generator observation (no code change)
On `tests/support/synthetic_score` pages the 4/4 is often overlapped by the first event: a rest, an accidental or a note drawn over the "4". With seeds 1–11 the correct 4/4 rose from 0/10 to 6/11 readings. The remaining failures are drawing collisions, reported as unknown or ambiguous; the sharp-over-"4" case (seed 5) reads as a cut C.

### Remaining recognition limitations
- **Key signatures on Bach Invention 5 (scan).** 9 of 12 staff-start keys are missed and 2 are read as −1 instead of −3. The cause is Step 11: the accidental detector finds only a few of the 36 flats on this scan, and no clef is recognised. Key context is therefore unresolved there.
- **Two key false positives** (WTK prelude p2 staff 4, fugue p2 staff 7). A single local accidental right after the clef at a system start is indistinguishable from a one-accidental key on one staff. A cross-staff "key changes on all staves" check would fix this; it is not implemented.
- **Common time missed** on the simulated-scan fugue (staff 1) and on the rotated cello page.
- **72 dpi violin page:** staff detection finds 8 staves instead of 7, so no signature can be matched.
- Additive and fractional meters remain unsupported. Rules 3 and 7 rely on Step 9–11 symbols.
- The dataset is small and was not held out. These numbers are not production accuracy estimates.

## 13.4.2 Graphical interface — commit `599b006`

- Pages read and persist the Step 13 bundle (`signatureBundleKeys`, `ProjectPage.signatures`, optional). Later pages are re-read after an earlier page changes.
- Pipeline: `_SignatureStepTile`, with states from `signatureStepStatus` (not executed, processing, completed, completed with warnings, failed) and native messages.
- Overlays: 4 independent layers (key, time, musical context, signature warnings) drawn by `_paintSignatures`.
  - Text labels give value, role, ✎ manual, ✓ verified, deleted and status, so color is not the only cue.
  - `SignatureLegend` explains them with text samples.
- Selection with `signatureAt`. `SignatureDetails` shows the full properties; the mode is shown as undetermined.
- `MeasureContextDetails` shows per-staff context with inherited marking, changes and source chips (`goToSource`, across pages).
- No context logic in Dart.
- Tests: `app/test/signature_ui_test.dart`; existing tests adapted (lazy lists, clicks that now hit signatures, an explicit timeout for a slow export test).

## 13.4.3 Manual correction and persistence — commit `9cf7200`

**Design**

- A correction is a symbol of type `key_signature` / `time_signature` in the corrected graph, so it reuses the existing editor, undo/redo, correction sets, projects and reconciliation.
- `applySignatureCorrections` (`core/src/recognition/context/signature_corrections.cpp`) turns automatic occurrences plus corrections into the effective occurrences, inside `Session::effectiveRecognition`. Context and all exports follow it.
- Overlap with half an interline of tolerance replaces automatic occurrences. `deleted` makes a tombstone.
- Values are validated (`checkSignatureCorrection`, `validateGraph`). Unsupported meters are kept as entered with status unknown, and nothing is defaulted.

**Localized recognition**

- `ns_session_assist` actions `key_signature` / `time_signature` read a drawn region.
- If nothing is read, the user enters the value (forced addition).

**GUI**

- Tools Add key signature (K) and Add time signature (T).
- `SignatureDialog`: 15 keys plus unknown with both relative key names; numeric/common/cut/unknown; courtesy and repeated; staff; "takes effect" measure; verified.
- Edit, Delete (confirmed; restorable), Verify and Correct association, in the options row and the inspector.

**Tests**

- `SignatureCorrections.*` (unit).
- `CApi.SignatureCorrectionsDriveContextAndPersist`.
- The `signature_ui_test.dart` correction workflow: dialog, undo/redo, delete, verify, add, project save and reopen, reprocessing, export.
- C++ 431/431 and Flutter 77/77 at this commit.

**Bugs found in the real application**

- The localized time proposal always returned nothing: the system-support filter needs the other staves, which the region masks. Fixed with `TimeSignatureConfig::require_system_support`.
- New toolbar icons were blank in the release bundle: the `release_bundle_linux-x64_assets` build stamp does not depend on `app.dill`, so the icon-font subset was stale. Delete the stamp after adding icons.

## 13.4.4 Final verification

**Changes**

- Conflicting corrections of one place (different values) become ambiguous with a warning instead of being resolved by order (`SignatureCorrections.ConflictingCorrectionsAreNotResolvedSilently`).
- The signature inspector shows the engine's effective position, and the measure context inspector lists the changes in the measure.
- A backward-compatibility test for pre-Step-13 projects.
- `docs/correction.md` documents the signature corrections (added in `9cf7200`).

**Results**

| Check | Result |
|---|---|
| C++ full | 432/432 (baseline 423) |
| Focused, original regex | 107/107 (baseline 104) |
| Focused, with corrections | 113/113 |
| C ABI | 21/21 |
| Flutter | 78/78 |
| `flutter analyze` | Clean |
| Linux release build | OK |

- The evaluation metrics are unchanged from Phase B.
- Bach manual-correction check: one key correction gives 18/36 measure contexts −3, preserved after reprocessing with no duplicates.

**Acceptance**

- Release application driven under WSLg (X11, XTEST input, `import -window` capture). Screenshots are in `docs/step13_acceptance/`.
- Steps performed in the real app: 1–8, 11–13, 15–16 and 25.
- Steps 9, 10, 14 and 17–24 are covered by automated GUI and C ABI tests only.

**Remaining (PARTIAL / UNVERIFIED)**

- No GUI move or resize of a signature region.
- No "needs review" mark when reprocessing leaves nothing under a correction.
- No per-member key accidental picker.
- No sanitizer run.
- Recognition limitations as listed in Phase B.
