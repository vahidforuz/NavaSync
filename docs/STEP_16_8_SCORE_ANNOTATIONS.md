> **Linux rendering investigation (2026-12-16):** Read-only WSL2/Mesa/Flutter and shared-library diagnostics are in [STEP_16_8_LINUX_RENDERING_DIAGNOSTICS.md](STEP_16_8_LINUX_RENDERING_DIAGNOSTICS.md). [STEP_16_8_ANNOTATION_CRASH_REPORT.md](STEP_16_8_ANNOTATION_CRASH_REPORT.md) records the source mismatch, unconfirmed crash cause, opt-in Impeller diagnostic runner change, tests and blockers. The current release app predates this change; Step 16.8 is not ready for acceptance.

> **Critical fault inspection (2026-12-16):** The annotation Dart sources remain absent although the old compiled app contains them. A fresh scan found independent non-finite geometry paths in the current viewer and SVG parser; guarded source fixes and pure tests were added. Direct Dart analysis passed and the existing ASan C API suite passed 30/30. The compiled annotation matrix fault and segmentation fault remain unverified and blocked without matching source or a stack trace. See the current bug fix report.

> **Latest manual result:** Preview now appears with the replaced native library, but Annotate does not activate and Flutter reports invalid transform matrices. The compiled bundle contains annotation code, while this checkout lacks its source. The current viewer rejects non-finite fit/zoom matrices, but a rebuilt matching application is required to test that guard; annotation behavior remains blocked.

> **Current checkout note (2026-12-16):** User-confirmed branch `feature/16.8-score-annotations-second`, working directory `/home/vahid/NavaSync`. The annotation architecture described below is **absent from the current application source**; the matching toolbar, model, controller, overlay and tests must be recovered before using this checklist. Native layout support exists, but the Dart layout controls are absent. See [the current bug fix report](STEP_16_8_BUG_FIX_REPORT.md). No graphical verification was performed.

# Step 16.8 — Score annotations

## Current implementation

Annotations are project-owned vector objects, separate from C++ musical events and corrections. They do not enter the C ABI or MusicXML. `*.nvsproj` keeps an optional `annotations` object with schema version 1; older projects load with Personal, Teacher and Student layers. An unknown annotation schema prevents opening the project so it cannot be overwritten. Malformed individual entries are skipped with warnings.

The annotation model stores an ID, layer, optional local author label, creation and modification times, kind, document view, anchor type and ID, page number, normalized points and pressure, text geometry and formatting, color, thickness and opacity. The three anchors are:

| Anchor | Identity and coordinates | Resolution |
| --- | --- | --- |
| Page | Imported page index or 1-based digital rendered page; coordinates normalized to page size | Original or recognition image view, or digital rendered page |
| Measure | Existing `p<source page>:<measure ID>` key; coordinates relative to the union of rendered staff slots for that measure | Digital score after each render |
| Note | Existing source symbol ID and source page; coordinates relative to the mapped SVG event box | Digital score after each render |

Page coordinates on processed recognition views are stored separately under their view name. There is no assumed mapping from imported PDF image pixels to digital score SVG units. A measure or note anchor that cannot be resolved remains in the project. The digital annotation toolbar lists unresolved anchors and can select one for reassignment to a new page, measure or note.

The score canvas has Read, Edit and Annotate modes. On the digital score the annotation overlay is drawn in all three modes over every regenerated render, but it receives pointer events only in Annotate mode. `AnnotationSurface` sizes itself to its page. Before the bug fix it expanded to the incoming constraints, which `InteractiveViewer(constrained: false)` leaves unbounded. That forced an infinite size and left the digital score blank grey in Annotate mode in release builds. Pen, Pencil, Highlighter, Eraser, Text and Select are available. Pointer pressure is stored and affects stroke width where the platform supplies it. Points are sampled by a minimum distance and capped at 100,000 per stroke. Drawing repaints the overlay without FFI calls or MusicXML regeneration. Selecting a stroke or text box shows a blue outline and a resize handle. Ctrl/Shift-click adds to selection; dragging moves the selection, and dragging the lower right handle resizes a single annotation. The eraser can remove a whole annotation or split a sampled stroke into editable pieces. A Finger draws/Finger pans toggle lets touch pan while a stylus or mouse draws; this device behavior still needs hardware verification. Text supports multiline Unicode, font size, alignment, border and background controls. The toolbar controls color, custom hex color, thickness, opacity, active layer, layer visibility and locking. Ctrl+Z, Ctrl+Shift+Z, Ctrl+Y and Delete target annotation history in Annotate mode. Annotation history stores shallow snapshots of immutable annotation records; music history remains separate.

The toolbar uses Flutter Material `Icons.*` constants and English tooltips. The CJK-looking glyphs came from a stale tree-shaken release icon font, not from the source. In the installed Flutter SDK, the Linux asset target that tree-shakes `MaterialIcons-Regular.otf` does not list `app.dill` among its inputs. A Dart-only change that adds icons therefore reuses the previous subset font, and the new private-use codepoints fall back to a system CJK font. Build with `tools/build_linux_release.sh`, which uses `--no-tree-shake-icons` and runs `tools/check_material_icons.py`. `app/test/annotation_toolbar_icons_test.dart` guards the toolbar source, and `app/test/bundle_icons_test.dart` guards a built bundle. Bravura/Leipzig notation fonts are independent of this UI icon font.

Preview regeneration keeps the previous `PreviewResult` until MusicXML and render results are parsed, the manifest agrees with the SVG page count, page dimensions are valid, and the first page can be displayed. A failure reports its stage, clears the busy state, and leaves annotations and the last successful preview in memory. A reopened project can generate a score from restored recognition: the existing recognition runner first rebuilds the missing native duration stages for those pages using imported corrections. An active editing session renders directly from current native data. Regeneration logs request number, source counts, policy, elapsed time, result counts and annotation count. Each result records its render request. A layout change made while a render is running is rendered once that render finishes; before the fix, the deferred re-render was dropped because the musical revision had not changed. This code path still requires graphical verification; the native CLI and C ABI render the reported Bach score successfully with its 23 unresolved durations.

The existing Step 16.7 manual system break implementation remains in place. It supplies stable measure keys, layout settings in the preview configuration, and rendered measure slots. The annotation resolver uses those slots and note source maps after each reflow. Layout still writes MusicXML presentation directives and does not change musical event content.

## Export

The digital Export menu offers MusicXML, clean SVG pages, SVG with visible annotation layers, and SVG with user-selected layers. Annotated exports write additional `preview_page_NNN_annotated.svg` files next to the native clean SVG and MusicXML files. They use the current, non-outdated preview and leave the native output intact. The File menu's view PNG export offers no annotations, visible layers, or the active layer. Imported PDF and image pages remain unchanged. There is no PDF export in the existing infrastructure.

## Manual verification checklist

Run these steps yourself on a score with several measures and at least two rendered pages. This checklist was not run by the coding agent.

1. Open an existing musical score.
2. In its score pane, select **Annotate**.
3. Select **Pen** and draw a handwritten comment.
4. Change color and thickness, then draw two more strokes.
5. Select **Highlighter** and draw across a passage; read the notes beneath it.
6. Select **Text**, click the page and enter a multiline comment.
7. Select the comment, click to edit it, drag it, and resize it from the lower right handle.
8. Select and delete an annotation. Ctrl/Shift-click two annotations and delete them together. Try whole and partial **Eraser** on other strokes.
9. Use the annotation Undo and Redo buttons, then Ctrl+Z and Ctrl+Shift+Z.
10. Create a custom layer and switch among Personal, Teacher, Student and the custom layer.
11. Hide and show a layer; lock it and check that its annotations cannot be edited.
12. Zoom in and out using the score controls.
13. Navigate between pages and verify page annotations remain on their pages.
14. Choose **Page anchor** and draw a margin annotation.
15. In the digital score, choose **Measure anchor** and draw within a measure.
16. Choose **Note anchor** and draw starting on a mapped note.
17. In **Edit**, select a measure and use **Move Measure to Next System**.
18. Move a measure back with **Move Measure to Previous System**.
19. Use **Score Layout** to change measures per system.
20. Regenerate and verify the measure annotation follows its measure.
21. Verify the note annotation follows its note after reflow.
22. Verify the page annotation retains its page position, or appears in the unresolved menu if that page disappeared.
23. In **Edit**, delete the note associated with the note annotation.
24. Regenerate and check that the note annotation remains in **Unresolved anchors**; reassign it by choosing a new anchor and clicking a target.
25. Switch between Annotate, Edit and Read.
26. Draw in Annotate mode and verify pitch, duration and symbol selection do not change.
27. Save the project with Ctrl+S.
28. Close and reopen the project.
29. Generate the digital score again if needed; verify annotations, layers and manual layout settings are restored.
30. Export **SVG with visible annotation layers** and inspect `preview_page_NNN_annotated.svg`.
31. Export clean SVG and compare it with the annotated SVG. Also export view PNG with and without annotations.
32. Export MusicXML before and after annotation-only changes and compare its musical notes, rests and layout content.
33. On available touchscreen and stylus hardware, try finger, mouse and stylus input; toggle **Finger draws/Finger pans**, check pressure changes and pinch zoom. Do not infer palm rejection or platform behavior from desktop tests.

## Known limitations

- Partial erasing operates on sampled stroke points and can leave short one-point fragments. Multi-selection supports move and delete; resize acts on one annotation at a time.
- Finger panning while stylus draws is implemented through a mode toggle but unverified on hardware. Hardware palm rejection is not implemented.
- Typed text has a fixed sans-serif font. Font size, alignment, border and background are editable; arbitrary font families are not.
- SVG annotation output is implemented for digital score pages. Imported pages export as PNG, with annotations rasterized. PDF export is unavailable.
- Digital page anchors use the rendered page number. If pagination removes that page, the annotation remains unresolved until reassigned.
- Graphical behavior, device input and annotated export artifacts still require manual verification.
> **Current source and bundle (2026-12-16):** The five recovered annotation files are now present and integrated with the current digital score, project persistence, preview layout, and export paths. The annotation surface has finite page size and guards pointer geometry; Read, Edit and Annotate route input separately. A Linux release build completed with `libapp.so` build ID `9e35ee61a300f9383638ab863fe37dbe` and all 117 Material icons present. The earlier source-missing notes below are historical. Graphical annotation input and the segmentation fault remain unverified until the user tests this new bundle; no crash stack trace is available.

