# Step 16.9: Inserting empty staff lines

Status: engine, C API and Dart logic are implemented and tested. The graphical
behaviour has **not** been verified in the running application, which was not
launched. See "Verification" below.

## What the user can do

In the digital score, in Edit mode:

- **Insert Staff Line…** toolbar button (`edit-insert-staff-line`). It opens
  a dialog with these settings:
  - position: at the beginning, at the end, or above or below the selected
    staff line;
  - number of staff lines (1–32);
  - measures per line (1–64);
  - staves per line (1–8);
  - a clef per staff (treble, bass, alto, tenor);
  - key signature (−7…7);
  - time signature (numeric, common or cut).

  The defaults come from the insertion place. Values equal to the inherited
  context are marked "(as before)" and left out of the request, so the new
  lines keep following the music before them.
- **Staff line menu**, available in two places:
  - the toolbar's Staff Line button (`edit-staff-line-menu`), which is
    usable on touch screens;
  - a right click on empty staff space.

  The menu acts on the staff line of the measure that was last clicked:
  - Insert Staff Line…
  - Insert Staff Line Above / Below
  - Insert at Beginning / End: one line with the inherited context. When the
    context is unknown, the dialog opens instead.
  - Add Measure to Staff Line / Remove Last Measure of Staff Line
  - Measures in Staff Line…
  - Staff Line Clef, Key and Time… ("as before" means inherited)
  - Delete Staff Line: for inserted lines only. A line that holds notes or
    rests asks for confirmation first. Removing measures that hold content
    asks for confirmation as well.
- Notes and rests are entered on an inserted line with the existing tools:
  insert, delete, pitch and octave, duration, rests, accidentals, chords,
  selection, copy, cut, paste, transpose and the score layout.

Each command is one engine transaction, which means one undo or redo step.
Edits are saved in the project and kept when recognition reruns.

## Model (no second model)

An inserted staff line is a correction of a scanned page in the existing
`SymbolGraph` / `CorrectionEditor` model.

- **The line itself** is a `kMusicalEvent` symbol ("E" id) with the subtype
  `system`. Its attributes hold:
  - `system_order`: its place among the page's systems;
  - `system_staves`: the number of staves;
  - its measure serials, `system_next_measure` and `system_measure_<k>`;
  - an optional clef per staff (`system_clef_<k>`);
  - optional key and time (`system_fifths`, `system_beats`,
    `system_beat_type`, `system_time_symbol`).

  The helpers are in `core/include/navasync/correction/inserted_systems.hpp`.
- **Events on the line** are the existing Step 16.6 inserted notes and rests.
  They are bound by the attributes `inserted_system`, `inserted_staff`,
  `inserted_measure` and `inserted_position`. They are stored without a staff
  index or image box. When the data is evaluated, `bindInsertedSymbols`
  places them on the synthetic staves.
- **Synthetic staves**: `withInsertedStaves` appends one `Staff` for each
  staff of each line after the detected staves. Each gets the new field
  `Staff::inserted_system`.
  - Staff and system indices follow creation order, so they are stable.
  - The vertical position follows page order. The staves sit in a virtual
    area below the image and are never drawn on the scan.
  - The session uses these "effective staves" for measures, context,
    pitches, durations, the musical data, the preview and export. Image
    overlays and correction geometry keep the detected staves.
- **Measures**: `buildMeasures` orders systems by `system_order`. Detected
  systems keep their rank, and inserted ones sit between them. An inserted
  line builds its own measures with stable ids `ME<id>m<serial>`.
  - Logical measure numbers are renumbered automatically.
  - Existing measure ids never change, so annotations and layout keys
    (`p<page>:<measureId>`) stay attached.
- **Context**: `MusicalContextResolver` adds the line's clef, key and time as
  header events in its first measure. Any value that is not set is inherited.
  - The context in force before a run of inserted lines is restored at the
    next scanned line, so later music is unaffected.
  - A line with its own key or time therefore shows a change, and the scanned
    music after it returns to its own context.
- **Empty measures** are exported as `<rest measure="yes"/>` with the
  measure's capacity, which is a full-measure rest.
- **Multi-staff lines**, such as piano, are one system with several staves.
  They stay together, and the MusicXML part is chosen in the same way as for
  scanned systems.
- **Layout**: each inserted line starts a new rendered system. The measure
  after it also starts a new system. These forced breaks are applied in the
  MusicXML layout and passed to the renderer as "smart" breaks.
  - Pages are added by the renderer as needed.
  - Measures per system and manual breaks still apply inside the line.
  - The original PDF or image is never modified.

### Positions

- "Beginning" means before the first system of the first page that has
  musical data (Step 16 completed).
- "End" means after the last system of the last such page.
- "Above" and "below" are relative to any line, scanned or inserted.
- Several inserted lines can follow one another, and lines can be inserted
  between inserted lines.

## Digital pagination (independent of the imported document)

The rendered digital score has its own pages. The renderer lays them out
from the current musical data and layout settings, so their number grows
when staff lines are inserted and shrinks when they are deleted, measures
are removed, or edits are undone. Overflowing systems move whole to the next
page, and the renderer adds pages as needed. Each rendered measure and event
records its `rendered_page` in the render map. The engine never creates
scanned pages or reruns recognition for digital pages.

**Problem found:** the main page controls always used the imported document
(`AppState.currentPage` / `pageCount`), even in Digital score mode. These are
the toolbar's Previous and Next buttons, the page field, PgUp and PgDn, the
status bar and the Pages panel. Only a small pair of arrows in the digital
pane's header followed the rendered pages. A one-page scan whose digital
score had grown to two pages therefore looked limited to one page.

**Fix (`models/page_navigation.dart`, `AppState.pageNavigation` and
`goToNavigationPage`):**

- **Digital score mode:** the toolbar's Previous and Next buttons, the page
  field ("2 / 3 (digital)"), PgUp and PgDn, and the status bar ("Digital
  page 2 of 3") navigate the rendered pages. The Pages panel shows
  thumbnails of the rendered pages; click one to show it.
- **Original and Recognition modes:** the imported document's pages are
  used, as before.
- **Side by side:** the main controls stay on the imported pages, and the
  digital pane keeps its own page controls. Neither numbering is mapped
  onto the other.
- **No rendered score yet:** the controls fall back to the imported pages.
- **Clicks on another scanned page's music:** clicking an event or staff on
  a digital page switches the editing context to the scanned page the music
  comes from, so selection and editing work on every digital page.
- **After a regeneration**, the shown page is kept and clamped to the new
  page count.

The digital page count is derived from the music, so it is never saved. Save
and reopen restores the inserted lines as corrections, and regeneration
paginates them again.

## C ABI and Dart FFI

There are no new C functions and no signature changes. Everything goes
through the existing `ns_session_music_edit` entry point and is additive:

- `list_systems`
- `insert_system`
- `delete_system`
- `set_system_measures`
- `insert_measure`
- `delete_measure`
- `set_system_context`

They are documented in `navasync_c.h`. Results use the `navasync.music_edit/1`
format, and `list_systems` returns `navasync.staff_lines/1`. The Dart binding
(`Engine.musicEdit`) is unchanged.

- Musical data JSON: systems are listed in score order and carry an
  `inserted_system` field.
- Page JSON: synthetic staves carry `inserted_system`.
- MusicXML export result: `inserted_system_starts`.

## Files

Created:

- `core/include/navasync/correction/inserted_systems.hpp`,
  `core/src/correction/inserted_systems.cpp`
- `bindings/c_api/src/staff_line_session.cpp`
- `tests/unit/test_inserted_systems.cpp`, `tests/capi/test_staff_lines.cpp`
- `app/lib/src/models/staff_lines.dart`, `app/lib/src/ui/staff_line_ui.dart`,
  `app/test/staff_line_test.dart`
- this document

Modified:

- Core:
  - `models/staff.hpp`
  - `measure_reconstruction.cpp`
  - `musical_context.cpp`
  - `notation/musicxml.hpp/.cpp`
  - `symbol_editor.cpp`
  - `page_json.cpp`
  - `duration_export.cpp`
  - `core/CMakeLists.txt`
- C API:
  - `session.hpp/.cpp`
  - `music_edit_session.cpp`
  - `music_clipboard_session.cpp`
  - `navasync_c.h` (documentation only)
  - `bindings/c_api/CMakeLists.txt`
  - `tests/CMakeLists.txt`
- App:
  - `state/app_state.dart`
  - `state/music_edit_ops.dart`
  - `ui/score_editor_ui.dart`
  - `ui/digital_score.dart`

## Verification

Automated (run):

- Native suite (`ctest --preset default`): 592/592 passed.
- C API: `StaffLines.*` (6 scenarios). The scenarios also cover the exact requests the Flutter UI sends and the preview source map it uses to map clicks to inserted staves. `RenderedPagesFollowTheMusicNotTheScan`: on a one-page scan with the application's render settings, inserting lines at the beginning adds a rendered page. The last scanned line moves there whole, with its notes; order is kept and nothing is unmapped. A note on the new page can be edited. Undo, redo and deleting the lines restore the page count.
  - **Piano** (2-staff systems): covers these cases:
    - insert below;
    - insert 2 lines at the beginning with alto/bass, D major and 3/4;
    - the context is restored after the inserted lines;
    - renumbering;
    - stable staff indices;
    - notes, rests, transpose and duration;
    - copy and paste of a measure;
    - insert and delete a measure, with confirmation;
    - set the number of measures;
    - set the context;
    - delete with confirmation;
    - undo and redo of every step;
    - correction set save and reload;
    - reruns from noteheads and from staff detection;
    - musical data order;
    - rendering without a layout, with the automatic layout and with a
      fixed measure count. Each inserted line is its own system, and the
      fixed request is achieved.
  - **Between lines with a different meter.**
  - **Empty score** (a blank page).
  - **Multi-page PDF.**
- Core unit: `InsertedSystems.*`, covering the attribute round trip,
  geometry, binding, measures and order, and orphans after a delete.
- Pure Dart: `app/test/staff_line_test.dart` (7 tests) and `app/test/page_navigation_test.dart` (4 tests) pass. The existing
  `interface_text_test.dart`, `music_edit_test.dart`,
  `preview_model_test.dart` and `annotations_test.dart` also pass.
- `flutter analyze`: no errors or warnings.

Not verified (the application was not launched, and widget and end-to-end
tests were not run):

- the dialog, the menus, the touch path and the confirmation dialogs;
- the rendered appearance, scrolling and zoom;
- save and reopen through the GUI. The engine correction-set round trip is
  tested, but the GUI path is not.

### Manual check

1. Open a scanned score, then run recognition up to Step 16 (Duration).
2. Generate the digital score and switch to Edit mode.
3. Click a measure. Then use the Staff Line menu: Insert Staff Line Below.
   An empty line with full-measure rests appears under it. The clef, key
   and time continue from that line, and later measure numbers shift by the
   new count.
4. Insert Staff Line…: choose 2 lines, 3 measures, bass clef and 6/8, then
   Insert. Two lines appear, each with a 6/8 time signature, and the music
   after them returns to its own meter.
5. With the Insert note tool, click on an inserted staff to add notes. Also
   check rests, accidentals, chords, transpose, copy and paste, and undo and
   redo.
6. Right-click empty space on the inserted staff, choose Delete Staff Line
   and confirm.
7. Use Undo to restore the line, then Redo to delete it again.
8. Insert at Beginning and Insert at End. Then try zoom, scrolling and a
   piano score: both staves must stay together.
9. Save the project, close it, reopen it and check that everything is
   unchanged. Export MusicXML and open it in another program.
10. Check that annotations on existing measures stay attached.

### Manual check: digital pagination

1. Open a one-page score that nearly fills its page, then generate the
   digital score and choose the **Digital score** mode.
2. The toolbar shows "1 / 1 (digital)". Insert a staff line at the
   beginning. After regeneration it shows "1 / 2 (digital)", and the status
   bar shows "Digital page 1 of 2".
3. Press Next, PgDn, or type 2 in the page field. Page 2 shows the last
   line. The Pages panel lists "Digital page 1" and "Digital page 2".
4. On page 2, select a note and change its pitch. It stays on page 2.
5. Insert more lines until a third page appears, then delete them until one
   page remains. The page shown stays valid.
6. Undo and redo across these steps.
7. Switch to Original, Recognition and Side by side. The main controls show
   the imported pages again; in Side by side, the digital pane keeps its own
   page arrows.
8. Save, reopen and regenerate. The same digital pages come back.

## Known limitations

- An inserted line belongs to a scanned page that has musical data. A page
  without completed Step 16 cannot receive lines.
- Inserted lines are not drawn on the scanned image view. They exist only in
  the digital score.
- Measures of an inserted line have a fixed virtual width. Note x order is
  kept, and the renderer does the engraving.
- The context is inherited only when the preceding line has the same number
  of staves. Otherwise, explicit values are copied from the following line.
  If those are unknown too, the engine warns and the dialog asks for them.
- `Measure.empty` still ignores inserted events, as in Step 16.6. Rhythm
  status and full-measure rests come from the duration data.
- Annotations anchored to a digital page number may move to another rendered
  page after inserting lines. Measure and note anchors stay attached.
- There is no PDF export pipeline in the project. The data is compatible
  with one, but PDF export was not verified.
- The digital score shows one page at a time; there is no continuous
  scrolling across pages. Use the page controls, PgUp and PgDn, or the Pages
  panel to change page.
- Rubber-band selection on a digital page only selects events from the scanned
  page in use. This is unchanged from Step 16.6.
- Digital page thumbnails show the last render. After an edit they are
  marked "outdated" until regeneration finishes.
