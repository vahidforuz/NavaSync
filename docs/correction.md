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
