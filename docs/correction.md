# Manual correction of recognition results

The recognisers miss some symbols and misclassify others. Correction mode
lets a user fix the **recognition data** of a scanned score: add missed
symbols, move, resize, reclassify or delete detections, and repair their
relationships. This is not a music notation editor. It corrects what was
recognised on the page and never changes the score image. Later stages
(pitch, rhythm, MusicXML) read the corrected symbol model.

The C++ engine owns the data. The GUI sends every change to the engine and
displays the engine's result; it keeps no symbol model of its own.

## Interaction modes and tools

* **Inspection mode** (default) is read-only: hover, select, inspect.
* **Correction mode** is entered with the *Correct* chip on the toolbar,
  *Edit → Correction mode* or **Ctrl+E**, and left the same way or with
  *Exit correction mode*. Entering and leaving never changes results.

The correction toolbar holds these tools:

| Tool | Key | Pointer | Use |
|------|-----|---------|-----|
| Select | V | arrow (hand over a symbol) | click, Ctrl/Shift+click, rectangle selection, right-click menu |
| Pan | H | open hand | move the page (the wheel zooms in every tool) |
| Add notehead | N | crosshair | see the sections below |
| Add stem | S | crosshair | |
| Add beam | B | crosshair | |
| Add flag, clef, rest | — | crosshair | |
| Move, Resize | — | move / resize arrows | |
| Delete | — | hand | |
| Link, Unlink | — | alias arrow | |
| Re-recognize region | — | cell | |
| Undo, Redo | Ctrl+Z, Ctrl+Shift+Z / Ctrl+Y | | |

Each tool has a tooltip, and the toolbar shows the active tool's
instructions. **Escape** first abandons the operation in progress, then
returns to the Select tool, then clears the selection. Single-letter keys
work only in correction mode and never while a text field has focus. Tools
of a later implementation step are shown disabled.

## Provenance and visualisation

Every symbol (`MusicalSymbol`, JSON `navasync.symbols/1`) records:

* `origin`: `automatic` (a recogniser) or `manual` (added by a user);
* `user_edited`: changed by a user (always true for manual symbols);
* `verified`: confirmed by a user;
* `confidence`: the recogniser's score. Manual symbols get no artificial
  score; their confidence is `null`, and confidence thresholds ignore them.

*Overlays → Colour symbols* switches between the symbol-type colours and the
correction-status colours:

| Status | Colour | Style |
|--------|--------|-------|
| Automatic detection | blue | solid box |
| Low-confidence automatic detection (below the Inspector threshold, default 0.6) | red | dashed box |
| Manually added | green | solid box |
| Automatic, modified by the user | orange | solid box |
| Verified by the user | teal | solid box with a check mark |

Selected symbols get a highlighted outline, and ambiguous relationships are
dashed. A check box per status hides or shows those symbols in either colour
mode. The colour mode and the switches are saved with the project's
workspace. Overlays are drawn in image coordinates inside the zoomable view,
so they stay aligned when zooming, panning, resizing, changing pages,
comparing side by side, or switching between original and processed views.

## Engine model, transactions and history

The C++ engine is the only owner of recognition data. Each recognised page has
a `CorrectionEditor` (`core/include/navasync/correction/symbol_editor.hpp`)
holding the automatic result (the baseline) and the corrected symbol graph.
Every user action is a transaction: a list of primitive changes (a symbol
before/after, a relationship added or removed). The engine commits it only if
it does not introduce new validation errors, and undo/redo replays the
inverse. Manual symbols get ids above 100000 (`N100001`, …), which are never
reused. Overlays, the inspector, the session JSON (`ns_session_json`) and the
export all read the corrected graph.

Until reprocessing protection is implemented (substep 7), running a stage of
a page again rebuilds that page's automatic result and discards its
corrections. Results restored from a project are read-only.

### C API (ABI version 2)

| Function | Purpose |
|----------|---------|
| `ns_session_edit(s, page, request, &result)` | Apply a `navasync.edit/1` request as one undoable transaction. |
| `ns_session_undo(s, page, &label)` / `ns_session_redo` | Undo or redo the page's last transaction. |
| `ns_session_assist(s, page, request)` | Proposals from the page images; changes nothing. |
| `ns_session_json(s, page, NS_JSON_CORRECTIONS)` | History, summary and graph validation (`navasync.corrections/1`). |

Edits are refused while a recognition run is active (`NS_STATE`).

Edit request:

```json
{"format": "navasync.edit/1", "label": "Add notehead", "operations": [
  {"op": "add", "type": "notehead", "subtype": "filled",
   "bounds": {"x": 410, "y": 220, "width": 18, "height": 14},
   "space": "processed", "staff_index": "auto", "allow_duplicate": false},
  {"op": "relate", "from": "$0", "to": "S12", "replace": false}
]}
```

Operations: `add`, `update` (same id; any of subtype, bounds, staff_index,
attributes, verified), `reset` (back to the automatic version), `delete`,
`relate` and `unrelate`. `"$k"` refers to the symbol added by operation k.
`space` is `processed` (deskewed page) or `original`; an original-space box
keeps its size around the mapped centre. The result
(`navasync.edit_result/1`) lists the added, changed and removed ids and the
validation warnings.

Assist requests:

* `{"action": "notehead", "point": [x, y], "space": "original"}`: single-click
  detection (below);
* `{"action": "describe", "type": "notehead", "bounds": {...}, "subtype": ""}`:
  staff association, duplicates and (for noteheads with no class given) a
  filled/hollow estimate for a user-drawn box.

The answer (`navasync.proposal/1`) holds `method`, `message`, the proposed
`symbol`, `staff_alternatives`, `duplicates` and `detector_confidence`.

## Adding noteheads (N)

* **Single click (assisted).** The click is mapped to processed coordinates.
  The engine runs the notehead recogniser on a window of ±3 staff spaces
  around it (other ink blanked) and takes the head closest to the click
  (within 0.9 staff space). If the recogniser rejected it, the rejected
  candidate is offered with the reason; if there is no candidate, a
  head-sized box is centred on the connected ink; on empty paper, a default
  head-sized box is offered. Filled or hollow is estimated from the ink
  inside the head's ellipse.
* **Drawn box.** Dragging with the tool draws the box; the engine associates
  the staff and estimates the fill.
* **Forced addition.** Any proposal, even one without detection, can be
  added.

The proposal appears as a dashed green box with handles: drag inside it to
move it and drag a handle to resize it. The panel shows how it was found and
lets the user change the class and the staff (nearest staff by default; other
close staves and "none" are listed, e.g. for ledger lines between piano
staves). Enter adds it; Escape cancels.

If the box overlaps an existing notehead (more than 30% of the smaller box,
or centres closer than half its size), the existing one is outlined in
orange. The user can select it instead, or tick *Add anyway* (for example a
unison); otherwise adding is refused. Manual symbols have no confidence;
detector scores appear only in the proposal. No pitch is computed.

Undo is Ctrl/Cmd+Z; redo is Ctrl/Cmd+Shift+Z or Ctrl+Y (correction mode
only, not in text fields).
