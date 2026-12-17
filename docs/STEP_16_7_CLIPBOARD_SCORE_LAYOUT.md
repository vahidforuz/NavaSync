# Step 16.7 — Musical clipboard and score layout control

Branch: `feature/16.7-clipboard-score-layout` (managed by the user).

Step 16.7 builds on the Step 16.6 editor in two ways:

1. **Musical clipboard.** You can copy, cut, paste and duplicate notes,
   rests and passages. Paste works in Insert or Replace mode, and there is a
   Paste at Pitch command.
2. **Score layout control.** You can set the number of measures per system,
   add manual system breaks, override single systems, move a measure to the
   next or previous system, and show or hide measure numbers.

Everything is offline. The C++ engine stays the authority on the music: the
clipboard is built, checked and applied natively. Layout is written as
MusicXML layout directives that Verovio lays out. Nothing edits SVG,
MusicXML strings or image pixels.

---

## 1. Musical clipboard

### 1.1 Clipboard format (`navasync.music_clipboard/1`)

The engine creates the clipboard on `copy` (and `cut`). It is plain,
versioned JSON:

```json
{"format": "navasync.music_clipboard/1", "source_page": 0,
 "counts": {"notes": 3, "rests": 1, "measures": 2, "staves": 1},
 "events": [{"kind": "note", "step": "E", "octave": 4, "alter": 0,
             "written_accidental": "", "type": "quarter", "dots": 0,
             "tuplet": null, "full_measure": false,
             "measure_index": 3, "staff_in_system": 0, "page": 0,
             "x": 412.5, "chord": 1}, ...]}
```

What each event keeps:

| Kept | How |
|---|---|
| Pitch | Absolute: step, octave and alter. C4 stays C4 in any clef. |
| Written accidental | So a courtesy or required natural or sharp survives. |
| Duration | Type, dots and tuplet. |
| Full-measure rests | Yes. |
| Order | Relative measure (`measure_index`), then page, then `x`. |
| Staff | Relative staff within its system (`staff_in_system`). |
| Chords | A group number. Recognised chords come from a firm stem with two or more heads; inserted chords come from `event_chord`. |

What it never holds:

- No symbol ids, image boxes, confidence values or source noteheads.
- No onsets and no voices. Nothing in Step 17 (chord and polyphony
  reconstruction) is attempted.

What copy refuses:

- Multi-measure rests.
- Notes without a pitch or a duration.

The Dart clipboard (`MusicClipboard`) keeps the payload across selection and
page changes. Copying again replaces it. `copySelection(append: true)` merges
payloads from several pages; the engine orders them by measure, page and x.
The clipboard is not saved in projects or exports.

### 1.2 Operations (`ns_session_music_edit`; the ABI is still 10, JSON additive)

| op | Effect | History |
|---|---|---|
| `copy {events}` | Returns the clipboard. | none |
| `cut {events}` | Builds the clipboard, then deletes the events. The result carries `clipboard`. | one step |
| `paste {clipboard, mode: insert, destination}` | Inserts new events `E…`. | one step |
| `paste {clipboard, mode: replace, replace: [ids]}` | Deletes the listed events and inserts the passage where the first of them was. | one step |
| `paste {…, at_pitch {step, octave, alter}}` | The first copied note lands on that pitch; the other notes keep their intervals. | one step |
| `duplicate {events, destination?}` | Copy and paste after the last selected event. | one step |
| `validate_clipboard {clipboard}` | Checks the format only. | none |

`validate_only: true` checks a paste without changing anything. The
editor uses it to show whether the destination under the pointer is valid.

**Destination.** `{staff, measure_id, after | before: id | position: start | end}`.

- The copy's first measure maps to the destination measure; later measures
  follow in score order.
- The copy's top staff maps to the destination staff; lower staves follow
  in the same system.
- If the passage does not fit (not enough measures after the destination, or
  not enough staves below it), the paste is refused with an explanation and
  nothing changes.

**Placement.** Inserted events have no onsets. Their order is what matters:

- In the destination measure, events go into the gap after the anchor,
  spaced evenly.
- In later measures, they go at the measure start.
- A chord occupies one slot.

**What a pasted event gets:**

- A new id (`E…`, unique and never reused), marked manual, with an empty box.
- No recognition id, confidence or source notehead.
- Pitch, written accidental (dropped when transposed by Paste at Pitch),
  duration, `event_measure_index`, and a new `event_chord` group, so chord
  relationships are remapped to the new events.

The recognition pipeline (Step 16 durations) and the MusicXML exporter treat
`event_chord` groups as one chord (`<chord/>`).

**Measure diagnostics.** After each paste, the result lists the affected
staff-measures: `incomplete`, `overfilled` (possibly a polyphonic conflict),
`unknown_meter`, `unresolved_events` or `not_sequential`. Nothing is fixed
automatically. The editor shows these in its message line.

### 1.3 User interface (digital score pane, editing row)

**Toolbar:** Copy, Cut, Paste, a Paste mode selector (Insert or Replace),
and Duplicate.

**Context menu on a note or rest:** Copy, Cut, Paste Before, Paste After,
Paste Replace, Paste at Pitch…, Duplicate.

**Context menu on empty staff space:** Paste Here, Paste at Pitch Here…,
Start New System Here or Remove System Break Here, Move Measure to Next or
Previous System, Score Layout….

**Shortcuts.** These work only while the digital score has keyboard focus,
so they never fire while a text field is being edited.

| Keys | Action |
|---|---|
| Ctrl/Cmd+C | Copy |
| Ctrl/Cmd+X | Cut |
| Ctrl/Cmd+V | Paste: Insert mode starts choosing a destination; Replace mode replaces the selection |
| Ctrl/Cmd+D | Duplicate |
| Ctrl/Cmd+A | Select all |
| Ctrl/Cmd+Z | Undo |
| Ctrl/Cmd+Shift+Z, Ctrl+Y | Redo |
| Escape | Cancel paste placement, then a drag, then the selection |

**Choosing a destination.** After Ctrl+V or Paste in Insert mode, a banner
shows the content (for example "Paste 3 notes, 1 rest in 2 measures"), the
target measure and staff under the pointer, and the target pitch for Paste
at Pitch.

- The measure under the pointer is tinted and a vertical marker shows the
  insertion point.
- The marker is blue when the destination is valid and red when it is not;
  the reason comes from the engine.
- Click to paste. Escape or Cancel leaves the music unchanged.

After any paste or duplicate, the new events are selected. The score is
regenerated 300 ms later.

---

## 2. Score layout control

### 2.1 Model (`ScoreLayout`, C++; `ScoreLayoutConfig`, Dart)

| Field | Meaning |
|---|---|
| `measures_per_system` | 0 = automatic, or 1..64. The panel offers Automatic, 1, 2, 3, 4, 5, 6, 8 or Custom. |
| `breaks` | A system starts at these measures. |
| `system_overrides` | A system starting at this measure holds n measures (1..64). |
| `measure_numbers` | Show or hide measure numbers. |

Measures are named by stable keys, `"p<scanned page>:<measure id>"` (for
example `p0:ML5`), never by rendered positions. Keys survive re-rendering
and layout changes.

**Precedence** (`layoutSystemStarts`):

1. A manual break always starts a system.
2. A system whose first measure has an override holds that many measures.
3. Otherwise the global `measures_per_system` applies.
4. Automatic (0): the renderer fills systems, and manual breaks are still
   honoured.

A break inside an overridden system starts a new system there. Later systems
shift, and an override applies only to a system that actually starts at its
measure.

### 2.2 How it is rendered

- **Export.** The MusicXML exporter writes `<print new-system="yes"/>` at each
  requested system start. When a fixed layout or breaks are requested, these
  replace the breaks taken from the scan. Hidden numbers are written as
  `<print><measure-numbering>none</measure-numbering></print>`.
- **Render.** Verovio runs with `breaks: "smart"` and `breaksSmartSb: 0`. It
  honours every encoded break and still wraps systems that are too wide.
- **Fitting a fixed count.** If a fixed count is not reached because the
  measures are too wide, the session widens the layout page (×5/4 per try, up
  to 4 tries, at most 2× the requested width) and scales the page height to
  match. A probe showed that Verovio's `scale` option does not change line
  breaking, while page width does. The viewer fits the wider page to the
  window. Send `"layout": {"fit": "none"}` to turn this off.
- **No SVG cropping** and no SVG editing.

**Requested versus actual.** The render report has:

- `systems: [{page, measures}]`, read from the SVG `<g class="system">` and
  measure ids;
- `layout: {requested_system_starts, actual_system_starts, requested_exact,
  requested_achieved, page_width, requested_page_width,
  page_width_adjusted}`.

A fixed count must match exactly. Automatic layout with breaks only has to
include the breaks. The panel shows the rendered systems, the number of
measures per system, a warning when the request was not achieved, and a note
when the page was widened.

**Layout never changes the music.** Native tests and the demo compare the
`<note>` content with and without a layout. Layout is not an engine
correction. It is a presentation setting in `RenderConfig.layout`, sent with
every preview, render and export request.

### 2.3 User interface

**Score Layout panel** (toolbar button "Score layout", or the staff context
menu):

- Measures per system: Automatic, 1, 2, 3, 4, 5, 6, 8 or Custom (1–64,
  validated).
- Show measure numbers.
- Apply and Reset. Reset returns to automatic and keeps the measure-number
  choice.
- The selected measure (the measure last clicked or right-clicked), with
  Start New System Here, Remove Break, Move to Next System and Move to
  Previous System.
- The current and rendered layout, as described above.

**Moving measures.** These commands use the actual rendered systems. They turn
the current systems into explicit breaks and then move one break, so the other
systems do not reflow.

- *Move to next system*: a system starts at the measure, and the next system's
  own start is removed.
- *Move to previous system*: works only on the first measure of a system other
  than the first. It removes that system's start and keeps the following
  measures together with a break at the next measure.

### 2.4 Persistence and regeneration

- The layout is saved with the project's preview settings
  (`preview.render.layout`) and keyed by stable measure ids.
- Projects saved before 16.7 have no `layout` and load as automatic. An
  invalid saved layout also falls back to automatic.
- A layout change triggers a regeneration (export and render only). OMR never
  reruns.
- Each preview generation has a token. A result that arrives after a newer
  request is dropped, so stale renders are never shown.
- After a layout change, note dragging uses the new rendered geometry: the
  staff slots are rebuilt from the new SVG.

---

## 3. History, persistence and exports

- **One step per operation.** Each paste, cut, duplicate or replace is one
  engine correction transaction, so it is one undo/redo step. Copy creates no
  entry. Musical edits are saved with the project and kept when recognition
  is rerun.
- **Layout history.** Layout changes are undoable in the score pane through a
  Dart journal (`ScoreHistory`), with one entry per change.
- **Unified undo/redo in the score pane.** The journal holds music and layout
  entries in order:
  - Undo of a layout entry restores the previous layout.
  - Undo of a music entry calls the engine undo, on the entry's scanned page.
  - When the journal is empty, the engine's own history is used, which covers
    corrections made outside the score pane.
  - The journal is cleared when a document is opened or closed.
- **Exports.** "Export MusicXML" and "Export MusicXML and SVG pages" send the
  same request as the preview: policy, layout directives and the musical
  edits from the corrected data.
  - Editing highlights (selection, marks, ghosts, the paste marker) are drawn
    by Flutter over the SVG and never exported.
  - No clipboard data is ever exported.

---

## 4. Tests and verification

### 4.1 C++ (`ctest --preset default`: 583 of 583 pass)

- `tests/unit/test_score_layout.cpp` (7 tests):
  - fixed counts, automatic layout and manual breaks;
  - precedence of breaks, overrides and count, including a break inside an
    overridden system and measures without keys;
  - validation bounds;
  - reading rendered systems from SVG;
  - exact and subset achievement;
  - inserted chord keys.
- `tests/capi/test_c_api.cpp`:
  - `MusicalClipboardCopyPasteCutDuplicate`, on a synthetic two-staff system
    in F major (treble and bass) with a chord:
    - copy makes no history entry, and the payload has no ids, boxes or
      confidences;
    - paste into another staff with another clef keeps the pitch (Bb4 in the
      bass clef);
    - a non-consecutive copy including a chord is pasted after an event:
      ordering is correct, ids are unique, and MusicXML contains `<chord/>`;
    - a passage over two staves is refused when the staves do not fit, and
      pasted correctly at the top staff;
    - replace, duplicate, cut and paste back, and Paste at Pitch (C5);
    - B natural pasted under the key keeps its pitch;
    - refusals: bad format, unknown measure, empty replace, unknown id;
    - undo and redo of every step restore the MusicXML exactly;
    - discard and re-import the correction set, then rerun from notehead
      detection: the edits are kept.
  - `ScoreLayoutChangesPresentationOnly`: `<note>` content is unchanged;
    `new-system` and `measure-numbering none` are present; the report's layout
    fields are right; invalid layouts are refused; one measure per system is
    rendered and achieved; no history entry is created.

### 4.2 Pure Dart (96 of 96 non-widget tests pass; `test/clipboard_layout_test.dart` adds 22)

These cover:

- clipboard format checks, counts, summary and merge, and the absence of
  ids or boxes;
- request builders for copy, cut, duplicate, paste insert and replace, and
  at pitch;
- edit results with diagnostics and clipboard, and older results;
- `ScoreHistory` ordering and redo clearing;
- paste placement and Escape;
- layout defaults, request, validation, custom counts, breaks and reset;
- moving to the next or previous system;
- the persistence round trip and pre-16.7 projects (automatic);
- `RenderedLayout` parsing.

Widget and application tests were not run, as instructed.

### 4.3 Native rendering artifacts (§29)

The script `build/clipboard-layout-demo/clipboard_layout_demo.py` uses
ctypes with `libnavasync_c.so` on `example/BachInvention5.jpg`. It wrote
these artifacts to `build/clipboard-layout-demo/`, each folder holding
`preview_score.musicxml`, the SVG pages and the reports:

| Folder | Content |
|---|---|
| `01-original` | Recognised score |
| `02-after-copy-paste` | E4 pasted into a bass-staff measure (pitch kept); [N6, N8, N9] pasted after N47 |
| `03-after-replace` | N50 and N51 replaced by the clipboard (validated first) |
| `04-after-duplicate` | N10 and N11 duplicated |
| `05-layout-automatic` | Automatic |
| `06-layout-2-per-system` | 2 per system |
| `07-layout-3-per-system` | 3 per system |
| `08-layout-4-per-system` | 4 per system |
| `09-layout-6-per-system` | 6 per system |
| `10-layout-manual-breaks` | 4 per system, breaks at 5, 6 and 11, the system at 6 overridden to 2 |
| `11-layout-auto-with-break` | Automatic with a break at 3, measure numbers hidden |

The log is `build/clipboard-layout-demo/verification.log`.

Requested versus actual (17 measures):

| Request | Actual measures per system | Achieved | Layout page width |
|---|---|---|---|
| Automatic | 2, 3, 3, 3, 3, 3 | — | 2100 |
| 2 per system | 2, 2, 2, 2, 2, 2, 2, 2, 1 | yes | 2100 |
| 3 per system | 3, 3, 3, 3, 3, 2 | yes | 2625 |
| 4 per system | 4, 4, 4, 4, 1 | yes | 3281 |
| 6 per system | 6, 6, 5 | yes | 4101 |
| 4 per system, breaks at 5, 6, 11, override(6) = 2 | [1–4] [5] [6–7] [8–10] [11–14] [15–17] | yes | 3281 |
| Automatic, break at 3, numbers hidden | starts 1, 3, 6, 9, 12, 15 | yes (break honoured) | 2100 |

For every layout, the musical content (MusicXML without `<print>`) is
identical to the automatic export.

The clipboard checks in the log:

- Paste at Pitch C5 of [F4, F4, G4] gave [C5, C5, D5].
- The 7 clipboard steps undo to the original and redo to the edited score.
- The correction set re-imports correctly, and a rerun from notehead
  detection keeps the edits.

**Not verified natively.** Graphical clipboard and layout interactions (clicks,
the paste marker, the panel, shortcuts) have **not** been verified in the
running application. They need the manual verification below.

---

## 5. Manual verification

Build (from the repository root):

```bash
export PATH=$PWD/third_party/toolchain/lib/python3.12/site-packages/cmake/data/bin:$PATH
cmake --preset default && cmake --build --preset default -j8
cd app
export PATH=$PWD/../third_party/toolchain/bin:$PATH
flutter build linux --release --no-pub
./build/linux/x64/release/bundle/navasync_app
```

Then:

1. Open `example/BachInvention5.jpg` and run the recognition through
   Step 16 (Duration). Generate the digital score.
2. Select one note and press Ctrl+C. The message line confirms the copy
   (for example "Copied: 1 note"), and the green clipboard banner appears.
3. Press Ctrl+V. The placement banner appears. Move over a bass-staff
   measure: the measure is tinted, and a vertical marker follows the pointer.
4. Click. The note is pasted with the same pitch name (check it in the
   inspector), and it stays selected.
5. Press Escape during a placement. Nothing changes.
6. Ctrl-click several non-adjacent notes, including both heads of a chord,
   and copy. Right-click another note and choose Paste After. The chord is
   pasted as a chord.
7. Select two notes. Set Paste mode to Replace and press Ctrl+V. They are
   replaced in one step.
8. Select notes and press Ctrl+D. Copies appear right after them.
9. Select a note and press Ctrl+X. It disappears. Paste it elsewhere.
10. Right-click a note, choose Paste at Pitch…, pick C5, then click a
    destination. The intervals are kept.
11. Press Ctrl+Z repeatedly: every operation undoes in one step. Ctrl+Shift+Z
    redoes. Click in a text field and press Ctrl+C: the score must not react.
12. Open Score Layout. Choose 4 measures per system and Apply. Check that
    the rendered systems show 4, 4, 4, 4, 1 and that the panel says so.
13. Try 2, 3, 6 and Custom (7, then an invalid 0 or 100, which is refused).
    Untick "Show measure numbers" and Apply. The numbers disappear.
14. Right-click a staff in measure 6 and choose Start New System Here. Then
    use Move Measure to Next and Previous System on other measures. Ctrl+Z
    undoes each layout change.
15. After a layout change, drag a note vertically. The ghost follows the new
    geometry.
16. Save the project, close it and reopen it: the layout and edits are
    restored. Export MusicXML and SVG. The SVG is clean (no selection or
    marks), the MusicXML contains `<print new-system="yes"/>`, and no
    clipboard data appears.

---

## 6. Limitations

- Pasted events have no onsets or voices. They are ordered within the
  measure, and overfilled measures are reported, not repaired. Polyphony
  and voice reconstruction belong to Step 17.
- Paste destinations are clicked; there is no horizontal rhythmic dragging.
- A passage spanning several systems is pasted measure by measure in score
  order. Its staves must exist in each target system.
- With a fixed count, measures that are very wide can still exceed the page
  after the 2× widening limit. The panel then says the layout was not
  achieved.
- The layout applies to the whole preview scope. Measure keys from pages
  not in the scope are ignored.
- The clipboard lives in memory. It is not saved and not shared with the
  system clipboard.
