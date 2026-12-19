# Adaptive Edit and Annotate toolbars

Status: implemented and checked with `flutter analyze` and the pure Dart
tests. **Not visually verified**: the application was not launched and no
widget tests were run.

## Architecture (`app/lib/src/ui/editing/`)

| File | Role |
|---|---|
| `tool_groups.dart` | One catalogue of every Edit and Annotate action, grouped (`EditContext`, `AnnotateContext`, `ToolGroup`). Each entry calls the existing AppState / ScoreEditController / AnnotationController operation. |
| `toolbar_layout.dart` | Pure rules: `ToolbarPresentation.of(FormFactor)` and `FloatingToolbarPlacement.edgeFor`. |
| `adaptive_toolbars.dart` | `AdaptiveEditToolbar` / `AdaptiveAnnotationToolbar`: picks the presentation and the place it goes (slot). |
| `grouped_toolbars.dart` | Desktop: `DesktopModeToolbar`, `InteractionModeSelector`, `ToolGroupButton`. |
| `floating_toolbars.dart` | Tablet: `FloatingEditToolbar`, `FloatingAnnotationToolbar`, "All tools" sheets. |
| `bottom_toolbars.dart` | Phone: `BottomEditToolbar`, `BottomAnnotationToolbar`. |
| `tool_panels.dart` | Touch panels (tiles, chips, swatches, sliders) and touch dropdowns. |

There is one editing system. Every presentation reads and changes the same
controllers, so a layout change keeps all of the following:

- the selection and the active tool;
- the ink and the stroke thickness;
- the undo history;
- the document, zoom and scroll position;
- metronome playback and Follow Score.

## Automatic selection

The workspace's `LayoutBuilder` gives its logical size to `FormFactor.of`,
which decides the form factor. The operating system plays no part, so
resizing a window, rotating a tablet or using split screen switches the
presentation automatically.

| Workspace | Presentation | Where |
|---|---|---|
| width ≥ 1200 | grouped | a row above each score pane, with the Read / Edit / Annotate selector |
| 600 to 1199 | floating | Edit: over the digital score pane, on the edge away from the selection. Annotate: over the score area. |
| < 600, or a short landscape phone (height < 480 and width < 960) | bottom bar | below the score, above the mode bar; the score gets the rest of the height |

## Action mapping

The old toolbars were:

- **Desktop edit row:** `ScoreEditToolbar`, plus the pane's "More editing
  commands" menu.
- **Desktop annotation row:** `AnnotationToolbar`.
- **Touch:** `ContextualEditBar` and `AnnotateBar`.

### Edit

| Existing action | Desktop group | Tablet (floating) | Phone (bottom) |
|---|---|---|---|
| Select / Pan tool | Selection (main tool) | essential tools | Notes |
| Insert note / rest / note to chord | Notes (main tool, arrow for the rest) | essential tools | Notes |
| Replace with chosen duration, Convert note / rest | Notes | All tools; Convert also when a rest is selected | Notes |
| Create chord, Separate from chord | Notes | All tools; Whole chord and Separate when a chord is selected | Notes |
| Delete | Notes (red) | with a selection | Notes |
| Step, semitone, octave up / down | Pitch | Pitch up / down with notes selected; the rest in All tools | Pitch |
| Duration, augmentation dots | Duration (shows the value) | essential tools, and with a selection | Duration |
| Accidental, keep accidentals when moving | Accidentals | Accidental with notes selected | Pitch |
| Staff line commands (insert, above, below, start, end, add or remove measure, measures, clef / key / time, delete) | Measures | "Staff line" when a measure is selected; All tools | Measures |
| Full-measure rests, Page settings | Measures | All tools | Measures |
| Copy, Cut, Paste, Paste mode | Clipboard | Copy with a selection; the rest in All tools | More |
| Select chord, Select voice, Clear selection | Selection | selection chip (clear); All tools | More |
| Voice of new notes, Move to voice, Voice colours, Editing colours | More tools | All tools | More |
| Verify, Restore automatic recognition, Reset musical edits | More tools | All tools | More |
| Properties | More tools | with a selection | More |
| Undo / Redo | always in the row | always on the bar | panel header (and the top bar) |
| Save | moved: app toolbar / touch top bar (it was duplicated) | top bar | top bar |

### Annotate

| Existing action | Desktop group | Tablet | Phone |
|---|---|---|---|
| Pen, Pencil | Draw | Pen (Pen / Pencil in its settings) | Pen |
| Highlighter | Highlight | Highlight | Highlight |
| Text comment; font size, alignment, border, background of a selected text | Text | Text (settings) | Text |
| Eraser, partial eraser, delete selected | Erase | Eraser (settings) | Eraser |
| Colour presets, custom hex colour, thickness, opacity | Style | 5 inks on the bar; the rest in settings | in the settings of Pen, Highlight and Text |
| Select / move | More tools | Select | More |
| Anchor type, reassign anchor, move to layer | More tools | settings of Select; All tools | More |
| Layers (active, new, rename, show or hide, lock, delete) | More tools | All tools | More |
| Unresolved anchors | More tools | the banner above the score | the banner above the score |
| Show or hide annotations, finger pans / stylus draws | More tools (Draw also has the finger option) | All tools | More |
| Undo / Redo | in the row | on the bar | panel header |

The colour presets are unified across all layouts. The desktop's previous
Material colours (Black, Blue, Red, Green, Yellow, Orange, Purple) became
the design-system inks plus Orange. They have the same names, with slightly
different shades. Annotations that already exist keep their colours.

## Manual checklist

- **Desktop:**
  - in Edit and in Annotate, one row: the mode selector, coloured group
    buttons and Undo / Redo;
  - each group's dropdown lists its actions, with shortcuts on the menu
    items;
  - the main part of a split button picks the tool, and its arrow opens
    the menu;
  - narrow panes (side panels open, Side by side) drop the labels, then
    scroll.
- **Tablet (768 × 1024, 1024 × 768):**
  - with nothing selected, the essential tools;
  - selecting a note, a rest or a chord changes the actions;
  - the toolbar moves to the top when the selection is near the bottom;
  - pinch, pan and drawing still work around the toolbar.
- **Phone (390 × 844, 844 × 390):**
  - the five categories;
  - a panel opens above the bar and closes on a second tap or with the
    collapse button;
  - no horizontal overflow;
  - the score is not covered.
- **Resizing across 600 and 1200 px:** the tool, selection, ink, history,
  zoom and playback stay as they were.
- **Light and dark themes.**
