# Step 16.6 — Interactive musical note editing: progress

Branch (managed by the user): `feature/16.6-interactive-note-editing`.
Design and usage: `docs/STEP_16_6_INTERACTIVE_NOTE_EDITING.md`.

"Implemented" below means the code is written, compiles and passes static
analysis. "Natively verified" means C++ unit, C API or CLI tests ran and
passed. Graphical interactions were **not** run: launching the application
and widget tests were outside the permitted scope.

| Substep | Content | Status |
|---|---|---|
| 16.6.1 | Native editing model: `kMusicalEvent` ("E" ids, manual, empty box, no invented evidence); `Session::musicEdit`; `ns_session_music_edit` (ABI 10, additive) | Implemented; natively verified |
| 16.6.2 | Selection: single, Ctrl, Shift range, rectangle, Ctrl+A, Escape; shared with the page view; persists across regeneration (ids) | Implemented; selection rules covered by pure Dart tests; UI not run |
| 16.6.3 | Insert note or rest (staff position under the effective clef; after, before or at the end; full-measure rest only with a known meter); delete | Native verified; insert tool with ghost and snapping implemented; UI not run |
| 16.6.4 | Edit pitch, accidental, duration, dots and tuplet; replace; convert note ↔ rest; verify; restore; context menu | Native verified; toolbar, dialogs and context menu implemented; UI not run |
| 16.6.5 | Direct vertical drag: state machine, threshold, ghost, ledger lines, proposed name, commit = one edit, cancel = nothing | State machine covered by pure Dart tests; pane wiring implemented; UI not run |
| 16.6.6 | Multi-note move (shared diatonic / semitone / octave displacement, each note with its own clef, atomic) and batch operations | Native verified (one transaction, all or nothing); Dart proposal tested |
| 16.6.7 | Debounced regeneration, undo/redo, persistence, rerun protection, reset with confirmation | Native verified (undo/redo of every step, correction-set export/import, rerun from noteheads, `reset_edits`); Dart regeneration scheduling implemented |
| 16.6.8 | Docs, tests, regression, native verification | Done |

## Tests executed and passed

- **C++:** `ctest --preset default`: **574/574**. This includes the
  `MusicEdit.*` helper tests (6) and
  `CApi.MusicEditingSequenceHistoryPersistenceAndRerun`.
- **Pure Dart** (every test file without `testWidgets`/`pumpWidget`, 12
  files): **74/74**. This includes `test/music_edit_test.dart` (15 tests) and
  `bundle_icons_test.dart` against the rebuilt release bundle.
- **Static analysis:** `flutter analyze --no-pub`: no issues.
- **Release build:** `flutter build linux --release` (compile only; not
  launched).
- **Native verification (§71)** on `example/BachInvention5.jpg`:
  `build/edit-demo/` holds `before/`, `after/`, `correction_set.json`,
  `verification.log` and `music_edit_demo.py`. Ten edits were applied, then
  undone and redone, and the corrections were discarded, re-imported and
  rerun. The MusicXML was identical at each expected point.

## Not executed (by instruction)

- Launching the application.
- Flutter widget tests.
- Graphical acceptance tests.

## Next exact task (if continued)

Manual verification in the running application, following the steps in the
final report. Then fix any interaction issues found. The most likely areas are
pointer handling inside `InteractiveViewer` and keyboard focus.
