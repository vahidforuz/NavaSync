# Step 16.6 — Interactive musical note editing in the digital score

The digital score becomes an editor of the recognised music. The C++ core
stays authoritative: each edit is a request to the engine, which validates
it, applies it to the page's corrected symbol graph as **one correction
transaction**, and the MusicXML / SVG are regenerated from the corrected
data. Nothing edits SVG elements, MusicXML text or image pixels.

## Native model (16.6.1)

| Edited thing | Representation | Identity |
|---|---|---|
| Recognised note (notehead `N…`) | pitch override attributes (`pitch_step`, `pitch_octave`, `pitch_alter`, `pitch_override`), `written_accidental`, duration override attributes | id kept |
| Recognised rest (`R…`) | duration override attributes | id kept |
| Inserted note or rest | new symbol type `musical_event` (`kMusicalEvent`, ids `E100001…`), subtype `note` / `rest`, origin manual, **empty bounding box**, confidence 0, no source notehead, attribute `event_measure_index` | id kept across undo/redo, project save/load and reruns |
| Deleted event | the correction set's deletion record | — |
| Note ↔ rest conversion of a recognised event | recognised symbol deleted + an `E` event at its staff, measure and order | new `E` id |
| Conversion of an inserted event | subtype change | id kept |

Inserted events carry no invented evidence: no box, no confidence, no source
notehead. Their centre only orders them in the measure (`insertionX`: midpoints
between neighbours, so repeated insertions stay ordered). Recognition stages
filter symbols by type, so they never see them. The pitch stage appends them
as interpreted notes (`appendInsertedNotes`, manual source, position computed
from the clef in effect). The duration stage reads inserted rests like
recognised rests.

The MusicXML exporter prints an accidental whenever the alteration differs
from the key signature or from an earlier note of the same step and octave in
the measure, or when an explicit written accidental is requested. A moved note
therefore renders with the accidental its pitch needs.

## Engine request (C ABI 10, additive)

`ns_session_music_edit(session, page, request_json, &result_json)`, as
`Session::musicEdit` in `bindings/c_api/src/music_edit_session.cpp`.
Operations:

* `list`: every note and rest with id, kind, provenance (automatic, corrected
  or inserted), staff, measure, order, clef, key, meter, pitch, position,
  duration, statuses and warnings.
* `insert_note`, `insert_rest`: staff, measure, after or before an event
  (default: at the end of the measure), a staff position under the clef in
  effect or step and octave, accidental, duration. A full-measure rest needs a
  known meter.
* `delete`.
* `set_pitch`, `set_accidental` (`none` = from the key and the measure).
* `move`: by diatonic steps, semitones or octaves. The accidental policy is
  `context` (default) or `keep`.
* `set_duration` (type, dots, tuplet).
* `replace` (note ↔ rest).
* `verify`, `restore`.
* `reset_edits`, which needs `confirm: true`.

Multi-event operations are all or nothing. `validate_only` checks a request
without applying it. An unknown clef or key never leads to a guess: the
request is refused with a message asking for an explicit pitch or accidental.

## Flutter (Part I)

* Editing toolbar (second row of the digital score pane):
  * Select, Pan, Insert note and Insert rest tools;
  * Replace, Convert, Delete;
  * pitch, semitone and octave up and down;
  * duration and accidental selectors, and dots;
  * Undo, Redo, Save;
  * a toggle between editing colours and a clean black-and-white score;
  * more commands: keep accidentals, full-measure rests, verify, restore, and reset with confirmation.
* Musical property inspector beside the score. It shows "Mixed" when the selected events differ.
* Selection works by click, Ctrl-click, Shift range, rectangle and Ctrl+A, and Escape clears it. It is shared with the scanned page view, so selecting in either view selects in both. It persists across regeneration because it is held as ids.
* Direct drag (`ScoreEditController`):
  * A press on a selected note arms the drag; it starts after a 4-pixel threshold.
  * The displacement snaps to staff lines and spaces using the rendered staff geometry (`SvgScene.staffRegions`).
  * While dragging, the editor shows ghost notes, ledger lines and the proposed pitch name, without regenerating the score.
  * Release commits one `move` request, which is one undo entry. Escape or a pointer cancel commits nothing.
  * Pinch zoom (two or more pointers) cancels any drag.
  * The drag is vertical only: only the pitch changes.
* Shortcuts, active only while the score has keyboard focus:
  * Delete or Backspace deletes;
  * Up and Down move by one step, Shift+Up/Down by a semitone, Ctrl+Up/Down by an octave;
  * Ctrl+A selects all, Escape cancels a drag or clears the selection;
  * Ctrl+Z undoes, Ctrl+Shift+Z or Ctrl+Y redoes, Ctrl+S saves.
* Context menu on a note or rest:
  * Edit Pitch, Change Duration, Change Accidental;
  * Replace Note, Convert to Rest or Note;
  * Insert Before or After, Delete;
  * Verify, Restore Automatic Recognition.
* Colours are drawn by the pane, never into the exported files:
  * inserted events in green, corrected in blue, unresolved in red;
  * the selection in the theme colour.
* The clean score option also asks the exporter not to colour provisional events (`color_provisional: false`).
* Regeneration runs 300 ms after each edit, undo or redo. A render that finishes after a newer edit is outdated and is replaced.

## Persistence and reruns (16.6.7)

Edits are corrections, so they are stored in the project's correction set,
undone and redone with the page history, and reconciled after reruns. Inserted
events have no detection to match again and keep their ids.

## Verification

* C++:
  * `MusicEdit.*` (6 unit tests);
  * `CApi.MusicEditingSequenceHistoryPersistenceAndRerun`, covering insert, insert rest, moves, the multi-note move, duration, accidental, replacement both ways, deletion, refused requests, the MusicXML and SVG map, undo and redo of every step, export and import of the correction set, a rerun from notehead detection, and reset.
* Dart: `test/music_edit_test.dart` (15 pure tests).
* Native verification on `example/BachInvention5.jpg`: `build/edit-demo/` holds the `before/` and `after/` MusicXML and SVG, `correction_set.json`, `verification.log`, and `music_edit_demo.py` to reproduce them.
