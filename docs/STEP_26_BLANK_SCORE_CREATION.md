# Step 26 — Blank Score Creation and Page Insertion

MaestroVision can create a score on blank staff paper (**New Score**) and add
blank pages to any digital score: a created score, a saved project, or an
imported scan (**Add Blank Page**). Pages can be duplicated, deleted and
moved, with Undo/Redo. Everything uses the existing score model. No image
is generated, and nothing goes through recognition.

## Model

* **A blank page is an ordinary engine page with no source image**
  (`PageData::source == -1`).
  * Its stages are marked complete with empty results, and the session never
    processes it.
  * Its staves are inserted staff lines (Step 16.9 `insert_system`), written
    with an explicit clef, key and time.
  * The page's initial systems are baked into its correction baseline, so
    Undo cannot remove the staff paper.
* **Notes, rests, clipboard and staff-line editing on blank pages** use the
  existing music editor and correction sets. Empty measures export as
  whole-measure rests (`<rest measure="yes"/>`).
* **Pages have stable ids** (`uid`), and the engine keeps a page-level undo
  history:
  * insert blank, duplicate, delete, move
  * undo and redo
  * restore from a project
* **The application remaps by page id after every page operation:**
  * page results, caches and revisions
  * annotations: note, measure and original-page anchors; digital-page
    anchors in created scores
  * layout directives (`p<page>:` keys), including those inside layout
    history entries
  * musical-edit history entries
  
  Annotations and layout directives of a deleted page are kept by page id
  and come back when the deletion is undone.

## C ABI (version 15, additive)

`ns_session_pages(session, request_json, &result_json)`. Its ops are:

* `list`
* `new_score {page, pages}`
* `insert_blank {index, page}`
* `duplicate {index}`
* `delete {index, confirm}`
* `move {from, to}`
* `undo`, `redo`
* `restore {pages: [{source}|{blank}]}`

Page settings use the `navasync.blank_page/1` format:

* instrument
* `staff_type`: `grand_staff`, `treble` or `bass` (or `custom` with
  `clefs`)
* `fifths`
* time: `beats`, `beat_type`, `symbol` (`numeric`, `common` or `cut`)
* `systems` (1–12) and `measures` (1–16)
* `paper` (`a4`, `letter`, `a3`, `a5`, `legal`, `tabloid`) and `orientation`

With `inherit` (the default), a new page continues the musical context of the
page before it.

The result is `navasync.pages/1`: pages with index, uid, source, blank,
events and settings, plus `can_undo`, `can_redo` and labels.

## Export and rendering

* **MusicXML:**
  * Pages of a piano grand staff are braced (`<part-group>`).
  * The exported MusicXML file of a created piano score is one part with two
    staves (`merge_parts`).
  * A blank page starts a new page (`<print new-page="yes"/>`).
  * A single-staff created score names its part after the instrument.
* **Rendering:**
  * A score made only of blank pages is rendered with encoded breaks: one
    rendered page per score page, one system per inserted system.
  * When the systems would overflow the paper height, it falls back to
    automatic breaks.
  * Title, composer and paper size come from the New Score settings.
* **Other exports:** PDF and all other exports use the existing paths.

## Projects

Format version 3 is written only when needed:

* For a created score: `score` (title, composer, settings) and no document.
* For a document whose pages were added, moved, duplicated or deleted:
  `page_layout`, the page order.

Other projects are still written as version 2. Blank pages are rebuilt from
their settings, and their correction sets are imported.

## Limits

* **Systems per page** follow the renderer's measured capacity at its default
  size:
  * grand staff: 6 portrait, 4 landscape
  * single staff: 12 portrait, 8 landscape
  * scaled by the paper height
* **Digital-page annotations in imported scores** stay on their rendered page
  number after a page operation. In imported scores, rendered pages do not
  correspond one-to-one with score pages.
* **Reopened imported projects:** as before, the scanned pages need
  recognition again before they appear in the digital score. Blank pages need
  none.

## Fix: red error screen after Insert Staff Line

**Symptom.** Clicking Insert in the Insert Staff Line dialog showed the red
error screen with `framework.dart: Failed assertion: line 6430 pos 14`. That
assertion is `InheritedElement.notifyClients`, which checks that each
dependent is still below its inherited widget.

**Root cause.** The assertion is a consequence, not the cause. The first
exception is "A TextEditingController was used after being disposed", thrown
while the dialog's `TextField`s were being built:

* `showInsertStaffLineDialog` (`app/lib/src/ui/staff_line_ui.dart`) created
  its two controllers in the calling function and disposed them as soon as
  `showDialog` returned.
* `Navigator.pop` completes that Future at once, while the dialog route keeps
  building its content during the exit transition.
* As the route's animation reverses, it rebuilds its `IgnorePointer` and
  focus scope (`canRequestFocus = false`). The `TextField`s rebuild with the
  disposed controllers.
* Each exception thrown while building replaces a subtree with an error
  widget. That leaves elements registered as dependents of inherited
  widgets they are no longer below. The next inherited-widget update fails
  the 6430 assertion (and `_dependents.isEmpty`, 6281), which is the red
  screen.

The trigger is closing the dialog, not the score update, so Cancel had the
same defect.

**Origin.** The pattern dates from Step 16.9 (commit 37fdb8e, "Add line
insetion"). The same pattern was in the Measures in Staff Line dialog, the
Score Layout dialog (`score_editor_ui.dart`) and the comment and colour
dialogs (`annotation_ui.dart`, `editing/tool_groups.dart`). Neither the
rebranding nor the blank score feature introduced it. The blank score
dialogs keep their controllers in `State`, so they were not affected.

**Correction.**

* `app/lib/src/ui/dialog_controllers.dart` adds `DialogTextControllers`. Its
  controllers belong to the dialog content and are disposed in
  `State.dispose`, after the route's widgets are unmounted.
* Its `pop` closes the dialog at most once, so a double click cannot pop the
  workspace or insert twice.
* `showTextFieldDialog` is the shared one-field dialog.
* All six dialogs now use it. The staff lines are inserted once, after the
  dialog has closed.
* Robustness fixes found on the same paths:
  * `AppCommands` resolves the app state on first use, before any `await`.
  * `_snack` does nothing once its widget has left the tree.
  * The page actions menu checks `context.mounted` before running an
    action.
  * The Insert dialog ellipsizes long dropdown labels.
  * The digital thumbnail label ellipsizes in a narrow side panel.

**Regression tests.** `app/test/staff_line_insert_test.dart` drives the real
widget tree over the real engine. With the old dialog code, the reported case
fails with the same 6430 assertion.
