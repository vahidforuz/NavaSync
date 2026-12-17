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
| Add accidental | A | crosshair | click (assisted detection) or drag a box |
| Move, Resize | — | move / resize arrows | |
| Delete | — | hand | |
| Link, Unlink | — | alias arrow | |
| Re-recognize region | — | cell | |
| Undo, Redo | Ctrl+Z, Ctrl+Shift+Z / Ctrl+Y | | |

Each tool has a tooltip, and the toolbar shows the active tool's
instructions. **Escape** first abandons the operation in progress, then
returns to the Select tool, then clears the selection. Single-letter keys
work only in correction mode and never while a text field has focus. Tools
of a later implementation step are shown disabled. Tool options (snap to
ink, beam from selected stems, stages to re-recognise) and the current hint
appear in a second row under the tools. Letter keys: V select,
H pan, N notehead, S stem, B beam, F flag, C clef, R rest, A accidental.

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

Running a stage of a page again rebuilds its automatic result. The
corrections are kept and reconciled with the new result (see *Persistence
and reprocessing* below). Results restored from a project are read-only
until the page is processed again; the corrections are kept when that
happens.

### C API (ABI version 3)

| Function | Purpose |
|----------|---------|
| `ns_session_edit(s, page, request, &result)` | Apply a `navasync.edit/1` request as one undoable transaction. |
| `ns_session_undo(s, page, &label)` / `ns_session_redo` | Undo or redo the page's last transaction. |
| `ns_session_assist(s, page, request)` | Proposals from the page images; changes nothing. |
| `ns_session_json(s, page, NS_JSON_CORRECTIONS)` | History, earlier history, summary, graph validation and review notes (`navasync.corrections/1`). |
| `ns_session_json(s, page, NS_JSON_CORRECTION_SET)` | The page's corrections as a difference from the automatic result (`navasync.correction_set/1`). |
| `ns_session_import_corrections(s, page, set)` | Replace the page's corrections (e.g. from a project). |
| `ns_session_discard_corrections(s, page)` | Drop the page's corrections. |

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
* `{"action": "stem", "from": [x, y], "to": [x, y], "snap": true}` (or
  `"point"` for a click): a stem along a drawn line;
* `{"action": "beam", "from": [x, y], "to": [x, y]}` or
  `{"action": "beam", "stems": ["S3", "S4"]}`: a beam along a line or
  joining stems;
* `{"action": "flag", "point": [x, y], "count": 1}` or `{"action": "flag",
  "stem": "S3", "count": 2}`: a flag on a stem;
* `{"action": "describe", "type": "clef", "bounds": {...}, "subtype": ""}`:
  a user-drawn box of any type. The answer gives the staff association,
  duplicates and derived attributes. If no class is given, it suggests one:
  filled/hollow for noteheads, and for clefs and rests the result of running
  the recogniser on the box.

The answer (`navasync.proposal/1`) holds `method`, `message`, the proposed
`symbol`, `staff_alternatives`, `duplicates`, `detector_confidence` and the
suggested relationships (`links`; `"$new"` stands for the proposed symbol).
Nothing is linked until the user confirms. The GUI sends the confirmed
symbol and the links the user kept as one transaction (`add` plus `relate`
with `"$0"`).

When a symbol is added or its class, position or staff changes, the engine
re-derives the attributes that follow from them (`deriveAttributes`):

* noteheads and rests: `staff_step`;
* rests: `line_step` (whole rests hang from a line, half rests sit on one)
  and `hooks`;
* clefs: `shape`, `reference_step`, `reference_line` (lines counted from the
  bottom: treble 2, bass 4, alto 3, tenor 4), `measured_step`, and `change`
  (more than 4 staff spaces from the staff start);
* flags: `count`;
* stems: `length_interlines` and `width_px`.

Attributes given explicitly in a request are kept as given.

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

## Adding stems, beams, flags, clefs and rests

All of them use the same draft panel as noteheads: class, staff, the
suggested relationships (each can be unticked), duplicates, and Add / Cancel.
The draft's box can be moved and resized; the stem and beam end points
follow it.

* **Stem (S).** Drag along the stem, or click on it. With *Snap to ink*
  (default), the engine looks within half a staff space for the column with
  the most vertical ink and follows it to the stem's ends (up to ¾ staff
  space beyond a drawn line; up to 4 staff spaces each way from a click). If
  there is no stem-like ink, the stem is placed as drawn. Noteheads touching
  one end set the direction (heads at the bottom: up) and are suggested as
  notehead–stem links; several heads mean a chord. Changing the direction
  swaps the head and free ends.
* **Beam (B).** Drag along the beam's centre from left to right. The stems it
  crosses are suggested as beam–stem links. The level is 1 plus the number
  of beams on those stems nearer their free ends. Alternatively, click stems
  to choose them and press *Beam the selected stems*: the beam joins their
  free ends, at the lowest level their beams leave free (inner levels move
  ¾ staff space towards the heads). One stem gives a partial beam. Slope,
  thickness (measured from the ink when possible) and level are stored; the
  level can be changed in the panel.
* **Flag (F).** Click near the free end of a stem. The flag hangs from that
  end on the right of the stem, and the box is fitted to the ink beside the
  stem. A different count (single to quadruple) places it again. A stem
  that already has a flag is reported as a duplicate.
* **Clef (C) and rest (R).** Drag a box around the symbol. The recogniser
  runs on the box (with one staff space of context) to suggest the class;
  if it finds nothing, the user chooses from the classes the engine supports
  (clefs: treble, bass, alto, tenor; rests: whole to thirty-second).

Every added symbol is a complete native symbol: deskewed and original
coordinates, page, staff, `origin: manual`, no confidence, and the
attributes the recognisers produce. Transactions that would add validation
errors (for example an incompatible relationship) are refused.

## Accidentals (step 11)

* **Add accidental (A).** Click a missed accidental. The engine runs the
  recognisers up to step 11 in a window of 8 × 8 staff spaces centred on
  the click. The surrounding noteheads and stems give the same context as
  a full run, with the same images, staff geometry and classifier as the
  automatic stage. The detection nearest the click is kept: it must contain
  the click or lie within 1.2 staff spaces of it. Assist request:
  `{"action": "accidental", "point": [x, y], "space": "original"}`. The
  proposal holds:
  * the class (sharp, flat, natural, double sharp or double flat), the
    fitted box and the staff;
  * the notehead it would alter, suggested as an `accidental_notehead`
    link;
  * any existing accidental it would duplicate.

  The detector score is shown but not stored: a manual accidental has no
  confidence. If nothing is found, the reply says so. Dragging a box instead
  is the fallback: the engine describes the box (class suggested by the
  classifier, staff, duplicates). The draft panel also lets the user set the
  context (local, potential key signature, unknown) and the courtesy flag.
  Choosing *potential key signature* unticks the notehead link.
* **Modify.** In the inspector (correction mode), the class, staff, box,
  context, courtesy flag and verification can be edited. Each Apply is one
  transaction. A new class re-derives `semitones` and the reference point;
  the user's context and courtesy values are kept on reprocessing. Move and
  Resize work as for other symbols.
* **Associate.** The link tool connects an accidental and a notehead in
  either click order; the relationship always goes accidental → notehead
  and is marked `manual`. The rules:
  * An accidental alters at most one notehead, and a notehead takes at most
    one accidental. A conflicting firm link is replaced only after
    confirmation (`replace`). Without it, the edit is refused with
    `conflict:`.
  * Ambiguous alternatives of the same accidental are removed when the user
    chooses one.
  * *Keep this one* (`resolve`) works on ambiguous candidates as for other
    kinds.
  * Unlink, or the remove button in the inspector, leaves the accidental
    unassociated.
* **Association status** comes from the graph, both in the engine
  (`accidentalAssociationStatus`) and in the GUI:
  * `potential key signature`: context is key signature and there are no
    links;
  * `unassociated`: no links otherwise;
  * `manually associated`: one manual link;
  * `ambiguous`: several links or an ambiguous one;
  * `associated`: otherwise.
* **Validation warnings.**
  * `accidental_unclassified`
  * `key_signature_accidental_linked` (a key-signature accidental linked to
    a notehead)
  * `accidental_without_notehead` (a local accidental)
  * `accidental_on_several_noteheads`
  * `accidental_association_implausible` (the notehead is not to the right
    at the same height)
  * `notehead_with_several_accidentals`

  The relationship warnings are listed with the unresolved relationships,
  and the symbol gets a dashed frame.
* **Reprocessing.**
  * Deleted accidentals stay rejected.
  * Manual links are restored with their `manual` flag, including when
    the automatic result has the same link without it.
  * When the notehead of a manual link is no longer found, the link is
    dropped. A review note (`review_relationship`) flags the accidental for checking.

## Barlines and measures (step 12)

Measures are derived from the barlines (detected and manual), so every
barline correction changes the measures immediately. There is no separate
measure editor that could disagree with the barlines.

* **Add barline (L).** Click a missed barline, or drag along it from top to
  bottom. The engine runs the barline recogniser on a window of ± 3 staff
  spaces around the point, over the staves of the system ± 2 spaces, with
  the page's stems, noteheads, clefs and accidentals as context. Assist
  request: `{"action": "barline", "point": [x, y]}` (or `"from"`/`"to"`),
  with `"space"`. The `method` field of the proposal says what was found:
  * `detector`: a barline within 1.5 spaces that covers the point. Its type,
    lines, staves spanned and repeat dots are proposed. The dots come back
    in `extra_symbols` with their link kind (`repeat_dot_barline`), and
    existing unattached repeat dots nearby are suggested as links.
  * `candidate`: a stroke the recogniser rejected. The reason is in the
    message, and it is proposed as a single barline.
  * `ink` or `none`: a single barline over the staves the drawn line
    touches.

  The draft panel lets the user choose the type, the first and last staff
  (a barline through a grand staff is one barline spanning both), and
  whether to add the proposed dots. On confirmation the barline, its dots
  and their links are added in one transaction (one undo step). A manual
  barline has no confidence (`score: null`).
* **Modify.** In the inspector (correction mode) the user can edit:
  * the type: the line pattern is re-derived, so `final` gives thin + heavy;
  * the first and last staff (`first_staff`/`last_staff` attributes,
    kept as given);
  * the box and the verification.

  Move and Resize work as for other symbols. Moving a barline moves the
  boundary between its measures.
* **Split and merge measures.** Add a barline to split a measure; delete
  one to merge the measures on either side. When a system's staves
  disagree (a barline deleted on one staff only), the measures are rebuilt
  per staff and the system's grouping is flagged uncertain rather than
  merged silently.
* **Correct an association.** In the inspector, choose *pin to measure N*
  for any symbol. This sets the attribute `measure_anchor` to an x inside
  that measure; *automatic* removes it (`"measure_anchor": null`). Pinned
  symbols are reported with method `manual`. Linked stems, beams, flags
  and accidentals follow their noteheads automatically.
* **Validation warnings.**
  * `barline_unclassified`
  * `barline_invalid_staves`
  * `repeat_barline_without_dots`
  * `repeat_dots_on_plain_barline`
  * `barline_stem_conflict` (a barline and a stem on the same stroke)
  * `repeat_dot_unattached`
* **Reprocessing.** Barline corrections are stored in the correction set
  like any other symbol:
  * deleted barlines and dots stay rejected and do not reappear;
  * manual barlines are restored;
  * type changes and measure pins are kept.

  The integration test `BarlineCorrection.CorrectionsSurviveReprocessing`
  checks these. Staff ranges are attributes stored the same way, but they
  are not covered by that test.
* **GUI.**
  * Overlay layers: barlines, repeat dots, measures, measure numbers, and
    inferred or uncertain boundaries (dashed orange: never shown as
    detections).
  * Manual barlines have a double frame.
  * A barline spanning several staves has a bar on its left.
  * With the Measures layer on, click inside a measure away from symbols
    to select it. The inspector then shows:
    * logical number (provisional while earlier pages are unprocessed);
    * staves and boundaries (barline ids, type, inferred or not,
      uncertainty);
    * the number of symbols, and the empty and possible-pickup flags;
    * warnings.

## Key and time signatures (step 13)

Key and time signatures are corrected like every other symbol: a
correction is a symbol of type `key_signature` or `time_signature` in the
corrected symbol graph, edited with `ns_session_edit`. Undo/redo,
correction sets, project persistence and reprocessing protection therefore
behave as described in the other sections. The engine turns the automatic
occurrences plus these symbols into the effective occurrences
(`applySignatureCorrections`, `core/src/recognition/context/signature_corrections.cpp`)
and resolves the musical context from them in the same call, so a
correction and its context change are one transaction.

* **Where it applies.** A correction stands at its bounds on its staff and
  replaces every automatic occurrence it overlaps there (matched by
  geometry, with half an interline of tolerance, so it still matches after
  reprocessing changes ids or shifts a detection slightly). The exports
  list the replaced ids (`replaces`) and the correction id
  (`correction_id`).
* **Values.** Key: `fifths` (-7..7), `cancelled` (naturals), or `unknown`.
  Time: subtype `numeric`, `common` or `cut`, `numerator`/`denominator`
  (1..99), or `unknown`. A value outside the usual meters (numerator over
  32, or a denominator that is not a power of two) is kept as entered
  (`entered_value`), with status `unknown`, no meter and a warning. Invalid
  values are refused and nothing changes. A missing value is never
  defaulted (no implicit 4/4, no mode inferred from the key signature).
* **Roles and association.** `courtesy` and `repeated` set the role;
  `effective_x` (deskewed x) moves the point where the signature takes
  effect, e.g. to the start of the next measure; `staff_index` moves it to
  another staff.
* **Provenance.** `manual` for values entered by the user; `verified`
  when the automatic value is confirmed unchanged (attribute
  `verification` = 1). The context records the provenance of its source.
* **Deletion.** `deleted` = 1 makes the correction a tombstone: the
  automatic occurrences at its place are suppressed and listed under
  `deleted` in the exports, including after reprocessing. Deleting a
  signature the user added removes its correction symbol.
* **Localized recognition.** `ns_session_assist` with
  `{"action":"key_signature"|"time_signature","bounds":{...}}` reads the
  signature inside a drawn region (time: the time-signature recogniser on
  the region's ink only; key: the sharps/flats of the staff in the region
  against the clef's standard pattern) and returns a proposal (`detector`,
  `ambiguous` or `none`). A region where nothing is read gives an
  `unknown` proposal, never a default value.
* **Validation.** The graph validation reports invalid values (errors),
  unsupported meters and two corrections of one place with different
  values (warnings).

In the GUI (correction mode): **Add key signature (K)** and **Add time
signature (T)** take a dragged box, run the localized recognition and open
the signature dialog (15 keys plus unknown, with both relative keys named;
numerator/denominator, common, cut, unknown; courtesy/repeated; staff;
effective measure; verified). With a signature selected, the options row
and the inspector offer **Edit**, **Delete** (with confirmation; a deleted
signature can be restored), **Verify** and **Correct association**.
Ctrl+Z / Ctrl+Shift+Z undo and redo.

## Ledger lines and staff assignment (step 14)

The extended staff geometry is derived from the corrected symbols, so every
correction below updates the positions and evidence at once.

* **Add ledger line (G).** Click a missed ledger line, or drag along it.
  The proposal snaps to the nearest ledger position of the staff and to the
  ink there, and is linked to the notehead that needs it. Without ink at
  that position it is a forced (manual) addition at the expected height.
* Move, resize, delete, verify and reset work as for other symbols. The
  position and endpoints are re-derived from the box.
* **Link / Unlink** connect a ledger line and a notehead
  (`ledger_line_notehead`). Duplicate and incompatible links are refused.
* **Staff assignment.** The inspector of a notehead lists its candidate
  staves. Choosing one sets the staff and verifies the notehead, so later
  recalculations keep it. Ambiguous assignments are drawn with a dashed red
  frame (layer *Ambiguous staff assignment*).
* **Recalculate** (pipeline panel, step 14): *Recalculate links* redoes the
  automatic associations, and *Re-detect* runs the detector again on the
  corrected noteheads. Manual, edited and verified ledger lines are kept and
  deleted ones stay deleted. Each is one undoable transaction (C ABI:
  `ns_session_recalculate_ledger_lines`).

Ledger lines and their relationships are ordinary symbols in the correction
set. They are therefore saved, restored and reconciled after reprocessing
like other symbols: a deleted ledger line is not re-added.

## Corrections from the digital score (step 16.5.4)

- Clicking a note or rest in the digital score selects the recognised
  notehead or rest it comes from.
- Its pitch and duration corrections are the usual inspector ones:
  - pitch, octave, alteration;
  - duration, type, dots;
  - verify, clear override;
  - undo and redo.
- They change the native recognition, which stays authoritative. The
  digital score is then marked Outdated and is regenerated from the
  corrected data, either by hand or automatically if enabled.
- MusicXML and SVG are never edited directly.
- Omitted notes and rests (no pitch, no duration, no measure) are listed by
  reason in the digital score diagnostics. Clicking one selects its
  recognised symbol on its page, ready to correct.

## Modifying, deleting and verifying symbols

Selection works as in inspection mode: click, Ctrl+click (toggle),
Shift+click (add), a rectangle drawn with the Select tool, and Ctrl+A (all
visible symbols).

* **Move.** With the Select tool, drag a selected symbol to move the whole
  selection. With the Move tool, drag any symbol. Arrow keys nudge the
  selection by one processed-page pixel (Shift: ten). Boxes keep their size;
  a box moved on the original page is placed at the mapped centre.
* **Resize.** A single selected symbol shows handles (Select and Resize
  tools); drag a corner or an edge.
* **Delete.** Delete or Backspace (not while typing in a field), the Delete
  tool (click a symbol), the context menu, or the inspector. The symbol and
  its relationships leave the engine's model in one transaction; unrelated
  symbols and the page image are not touched. Deleted automatic detections
  are counted in the correction summary, and undo restores them with their
  relationships.
* **Context menu** (right-click a symbol in correction mode): Edit
  properties… (opens the inspector), Change classification…, Move, Resize,
  Assign to staff…, Link…, Unlink…, Mark verified / Unmark verified, Reset
  to automatic, Delete. It applies to the whole selection when the clicked
  symbol is part of it.
* **Inspector.** In correction mode, a single selected symbol has an editor:
  classification, staff (or none), box (x, y, width, height on the processed
  page) and verification, with *Apply* (one transaction), *Cancel* (discard
  the form's changes), *Mark verified*, *Reset to automatic* (automatic
  symbols the user changed) and *Delete*. With several symbols selected, the
  inspector offers Mark verified, Reset to automatic, Delete, Assign to staff,
  and (all of one kind) Change classification.

A modification keeps the symbol's id. The engine re-derives its dependent
attributes, and stem and beam end points move and scale with the box. The
engine also re-validates the graph, and the symbol is marked `user_edited`
(orange, "modified"). Verification alone is not an edit. The inspector,
overlays and correction summary are re-read from the engine after every
change.

## Relationships and graph validation

Relationship kinds: notehead–stem, beam–stem and flag–stem (always from the
notehead, beam or flag to the stem), and accidental–notehead (from the
accidental; see *Accidentals* above). Staff association is a property of
each symbol (clefs and rests included), not a relationship.

* **Link tool.** Click two symbols in any order; the engine infers the kind
  and direction. Incompatible pairs (for example two noteheads),
  duplicates, missing or deleted symbols and pairs on different pages are
  refused with the engine's reason. A flag has only one stem. If the new link
  conflicts with an existing one (a flag already on another stem), the GUI
  asks before replacing it. Shared stems (chords) and cross-staff
  relationships are allowed.
* **Unlink tool.** Click two related symbols. Escape abandons a half-made
  link.
* **Inspector** (correction mode). The selected symbol's relationships are
  listed, each with a remove button. Ambiguous candidates have *Keep this
  one* (the `resolve` operation: the other ambiguous candidates of that
  kind are removed, and the kept one becomes unambiguous). Unresolved
  associations are listed too. *Suggest relationships* asks the engine for
  geometric candidates:
  * a notehead touching a stem near its head end, both ways (several heads
    may share a stem);
  * a beam whose line crosses a stem;
  * a flag starting at a stem's free end.

  It also gives the nearest staff. Existing relationships are never
  suggested again, nothing is created until the user clicks *Link* (or
  *Assign* for the staff), and the engine never adds relationships by
  itself.
* **Validation.** With nothing selected in correction mode, the inspector
  lists the page's validation issues (errors and warnings); clicking one
  selects its symbols. Errors: invalid or duplicate ids, invalid staff,
  dangling, duplicate, incompatible and cross-page relationships; the
  engine refuses transactions that would add any. Warnings: ambiguous
  relationships, noteheads (filled or half) without a stem, stems without
  noteheads, flags without a stem or on several stems, unattached beams,
  symbols without a staff. In the correction-status colouring, symbols with
  unresolved or ambiguous relationships get a dashed purple frame, and
  ambiguous relationships are drawn dashed.

Assist request for suggestions: `{"action": "links", "id": "N12"}` →
`navasync.link_suggestions/1` (`links` with from, to, kind, reason and
distance in staff spaces; `staff_index`, `staff_alternatives`). Edit
operation: `{"op": "resolve", "from": "N12", "to": "S4"}`.

## Re-recognising a region

With the *Re-recognize region* tool, choose the kinds of symbols in the
options row (noteheads, stems, beams and flags, clefs, rests; all by
default), then drag a rectangle. The engine (`recognizeRegion`) runs every
existing recognition stage on the region, enlarged by three staff spaces of
context, using the page's staff-removed images (stems need noteheads, beams
need stems). It returns the detections of the chosen kinds whose centre lies
in the region. A region drawn on the original page is converted to the
deskewed box of its four mapped corners. Nothing changes until the user
applies.

The candidates appear on the page (accepted: cyan, rejected: grey,
protected: red) and in a panel:

* new detections are accepted by default;
* a detection matching an existing symbol is not accepted by default.
  Accepting it lets the detection replace that symbol's geometry and class,
  keeping its id;
* a detection matching a *verified* symbol is protected and can only be
  rejected.

*Apply* (Enter) makes one transaction. New detections are added with
automatic provenance, their recogniser confidence and a new id (`add` with
`"detected": true`). Matches the user accepted update their symbol. The
recognisers' relationships are created whenever one end is a newly added
detection; the other end may be an existing symbol that a detection
matched. Escape discards the candidates. Assist request:
`{"action": "region", "bounds": {...}, "space": "original", "stages":
["noteheads", "stems"]}` → `navasync.region_candidates/1`.

## History

Every operation is one command (a transaction of primitive changes). Undo
reverts it entirely; a refused transaction changes nothing and is not
recorded. A new change clears the redo stack. Each page has its own history.
The toolbar's history menu lists the transactions with their times; choosing
one returns to the state right after it (*Undo all corrections of this page*
returns to the automatic result).

Undo is Ctrl/Cmd+Z; redo is Ctrl/Cmd+Shift+Z or Ctrl+Y (correction mode
only, not in text fields).

## Pitch (step 15)

The inspector of a notehead shows its interpreted pitch: name, status,
MIDI number (or why it is unavailable), source, staff position and
evidence, clef, key, accidental (or the note it is carried from),
alternatives and warnings. In correction mode:

* **Set** step, alteration and octave as an explicit override, or use one of
  the listed alternatives.
* **Verify** confirms the current pitch. It is kept if the interpretation
  later changes, with a warning.
* **Remove override / Restore automatic** clears the manual pitch.
* **Position +1 / −1** moves the notehead one staff position. This is a
  graphical correction, not an override: the pitch follows from the new
  position.

All of these are single undoable edits. The engine validates them
(`ns_session_pitch_correction`), and they are stored as notehead attributes
`pitch_*`. They are never copied to other symbols, are kept through
recalculation, saving, loading and reprocessing, and there is no global
transposition. The pipeline panel (step 15) lists ambiguous, unresolved and
manual pitches and has a *Recalculate* button.

## Duration (step 16)

The inspector of a notehead or rest shows its duration: pitch and duration
label ("F#4 — Dotted quarter", "Rest — Half"), base type and value, dots,
written and effective duration as exact fractions, tuplet, stem, beams,
flags and dot symbols, measure, time signature and measure rhythm, source,
candidates and warnings. In correction mode:

* **Set duration**: type, dots (0–3), optional tuplet ratio, and for rests
  *full measure* or a multi-measure count. The selector shows the rule the
  engine applies (base × dot factor × tuplet ratio); the engine computes the
  result. Candidates can be applied directly.
* **Verify** keeps the current duration even if the evidence later changes
  (with a warning). **Remove override / Restore automatic** clears it.
* **Add dot / Delete dot** are graphical corrections (an `augmentation_dot`
  symbol and its link), not overrides. Selecting a dot shows its notes; an
  ambiguous dot can be resolved with **Keep …**.

Each action is one undoable edit, validated by the engine
(`ns_session_duration_correction`) and stored as `duration_*` attributes or
symbol corrections, so it survives recalculation, saving, loading and
reprocessing; deleted dots do not come back. Corrections of noteheads,
stems, beams, flags, rests, dots, barlines or time signatures change the
durations on the next read. The pipeline panel (step 16) lists uncertain and
manual durations and measure diagnostics, and has *Recalculate*.

## Persistence and reprocessing

### Correction sets

The engine stores a page's corrections as a difference from its automatic
result (`exportCorrections`, `navasync.correction_set/1`, version 1):

| Key | Content |
|-----|---------|
| `added` | Symbols that are not in the automatic result: manual symbols and accepted re-recognised detections, with their provenance. |
| `modified` | Automatic symbols the user changed or verified: `before` (the automatic version, used to find it again) and `after` (the user's version). |
| `deleted` | Automatic detections the user deleted (rejected). |
| `anchors` | Unchanged automatic symbols that changed relationships refer to. |
| `relationships_added` / `relationships_removed` | Relationship changes relative to the automatic result. |
| `history` | Labels and times of the transactions, oldest first. |

Every symbol keeps both its processed (deskewed) and its original-page
geometry.

### Reprocessing protection

Invalidating a page or running its recognition again does not lose the
corrections. The page's set is kept pending (also when the user has changed
nothing since the last reconciliation, so that a partial run cannot drop
what it could not place yet). When the run ends, `reconcileCorrections`
applies the set to the new automatic result in one base step (not
undoable):

1. Stored automatic symbols are matched one-to-one with the new detections
   by type and position. The stored original-page centre is mapped through
   the *current* deskew transform, so the match still works when the deskew
   changed. Ids may differ.
2. Rejected detections are removed again; they do not reappear.
3. Corrections and verification are re-applied to the matched detections.
   A corrected symbol whose detection is gone is kept as the user's version
   and flagged for review.
4. Manual symbols are re-added at their remapped position. An unverified,
   uncorrected automatic detection now in the same place is dropped: the
   user's version wins, so there are no duplicates.
5. Relationship changes are replayed through the id mapping. Those that
   cannot be restored are flagged.

Review notes (`review` in `navasync.corrections/1`; codes `review_position`,
`review_staff`, `review_match`, `review_missing`, `review_relationship`)
flag cases that need checking:

* the symbol moved more than two staff spaces on the processed page;
* it fell outside the page;
* its staff no longer fits;
* it matched only loosely;
* its detection is missing;
* its relationship could not be restored.

The GUI lists them with the validation issues and highlights the symbols.
The transactions made before reprocessing appear in the history menu under
*Before the page was last processed* (kept, not undoable).

Re-recognising a region also respects rejections. A detection that matches
one the user deleted is offered as *deleted before* and is not accepted by
default. *Accept all new* or its checkbox accepts it explicitly.

### Options (correction toolbar → page menu)

* **Reprocess page, keeping corrections**: runs every stage again and
  reconciles. Any ordinary run or re-run does the same.
* **Reprocess a region…**: the *Re-recognize region* tool.
* **Discard all corrections of this page…**: asks for confirmation, then
  returns to the automatic result. This cannot be undone.

### Projects and exports

Project format version 2 stores each page's correction set under `corrections`
(the saved `symbols` and `relationships` already include the corrections).
Version 1 projects open unchanged, with no corrections. On opening, the
engine receives the sets. The saved, corrected results are shown read-only,
and the next run on the page reconciles the corrections with live results.

Exports (`recognition/recognized_symbols.json`,
`symbol_relationships.json`, overlays) contain the corrected result.
`recognition/manual_corrections.json` holds the correction set when the page
has corrections.

Tests:
* `CorrectionPipeline.CorrectionsSurviveReprocessingWithAnotherDeskew` covers
  a scan reprocessed without deskew (symbols shift by about 14 px) and the
  review flags;
* `CApi.CorrectionsSurviveReprocessing` covers invalidation, a partial run,
  a re-run from deskew, export, discard and import;
* `app/test/correction_persistence_test.dart` covers the GUI, the project
  round trip, version 1 migration and rejected re-recognition candidates.

## End-to-end acceptance scenario

`app/test/acceptance_correction_test.dart` runs the 20-step workflow
through the GUI with the native engine:

1. Import.
2. Run the pipeline.
3. Find a missed head.
4. Enter correction mode (Ctrl+E).
5. Select Add Notehead.
6. Click the missed head.
7. Confirm or adjust its box.
8. Check the overlay.
9. Check the engine JSON.
10. Attach the staff and stem.
11. Draw a missing stem.
12. Reclassify a symbol from the context menu.
13. Delete a symbol with the Delete key.
14. Undo and redo with the keyboard.
15. Save.
16. Close and reopen.
17. Check that the corrections are preserved.
18. Export.
19. Reprocess twice keeping corrections.
20. Check that nothing is duplicated or invalid.

Missed detections are real: a first run records the heads with default
parameters, then `notehead.min_confidence` is raised so that about a fifth
of them are not detected. The last reprocessing restores the default
threshold, so the automatic detector finds the corrected head again; the
user's head must remain the only one there.

```bash
cd app
flutter test test/acceptance_correction_test.dart            # generated sample scan
NAVASYNC_ACCEPTANCE_SCORE=/path/to/score.png \
  flutter test test/acceptance_correction_test.dart          # any local scan
```

Each step prints an `[acceptance] step N: …` line.

## Musical editing in the digital score (step 16.6)

Musical edits are corrections like any other: one transaction per request,
undo/redo, persistence in the correction set, reconciliation after reruns.

- **Recognised notes and rests** keep their ids. They get pitch overrides,
  `written_accidental` and duration overrides; `restore` returns them to the
  automatic reading.
- **Inserted notes and rests** are `musical_event` symbols (`E` ids) with an
  empty box and no confidence. They have no image evidence; the page view
  does not draw them, and their ids survive project reload and reruns.
- **Converting** a recognised note to a rest (or the reverse) deletes it and
  inserts an `E` event at its place.
- **`reset_edits`** removes the page's inserted events and its pitch,
  duration and accidental edits (it needs `confirm: true` and can be undone).

See `docs/STEP_16_6_INTERACTIVE_NOTE_EDITING.md`.

## Clipboard operations (step 16.7)

- **One transaction each.** `cut`, `paste` (insert or replace) and
  `duplicate` are each one correction transaction, so one undo step. They are
  persisted and kept across reruns like any musical edit.
- **Copy** changes nothing and creates no history entry.
- **Pasted events** are new `E` events. They have no recognition id, box,
  confidence or source notehead.
- **Chord groups** are stored as `event_chord` attributes, renumbered for each
  paste.
- **Diagnostics.** A paste lists the affected staff-measures with their rhythm
  status. Nothing is fixed automatically.
- **Layout is not a correction.** Measures per system and system breaks are
  presentation settings saved with the project's preview settings.

See `docs/STEP_16_7_CLIPBOARD_SCORE_LAYOUT.md`.
