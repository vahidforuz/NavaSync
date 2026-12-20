# Unified application toolbar

Status: implemented. Checked with `flutter analyze` and the pure Dart tests.
**Not visually verified**: the application was not launched, and the widget
tests were updated but not run.

## Before and after

- **Before (desktop):**
  - a traditional `MenuBar` with File, Edit, View, Recognition, Tools and
    Help (about 40 px);
  - a 42 px main toolbar holding about 30 controls;
  - dividers below both.
- **After (desktop):**
  - one 52 px toolbar (`lib/src/ui/app_toolbar.dart`);
  - every former menu command moved into its three-dot menu
    (`lib/src/ui/app_menu.dart`);
  - the score gains about 30 px of height.

### Desktop layout (`AppToolbar`)

| Section | Controls |
|---|---|
| Left | NavaSync icon and name · Open · Save (amber dot when unsaved) · Undo · Redo |
| Centre | ‹ page field › · Original / Recognition / Digital / Side by side (indigo when selected, #E0E7FF in light mode) · Fit page, Fit width · zoom % menu · Compare two page views |
| Right | **Recognize** (indigo; Stop while running) or **Generate / Regenerate** in the Digital and Side-by-side views · Correct · Metronome · left / diagnostics / right panels · Full screen · ⋮ |

The tiers depend on the toolbar width (`ToolbarTier`):

- **full**, 1560 px or wider: everything listed above.
- **medium**, 1320 to 1559 px:
  - view names without icons;
  - Fit page and Fit width move into the zoom % menu;
  - Compare two page views moves to View › Scanned page views.
- **compact**, under 1320 px:
  - icon-only views, with names in their tooltips;
  - Correct, the diagnostics panel and Full screen move to the ⋮ menu.

If the centre section is ever still too wide, it scrolls rather than
overflowing.

### The three-dot menu (`appMenuCategories`)

The menu is defined once and rendered two ways:

- **desktop:** nested menus, with category icons and the keyboard
  shortcuts shown;
- **tablets and phones:** a bottom sheet with expandable sections, rows of
  48 px or more, switches and choice chips.

The shortcuts themselves are still bound in `buildShortcuts`
(`workspace.dart`), so they work exactly as before.

### Tablets and phones

- **Top bar (unchanged in structure):**
  - Back (closes the score and returns to the library);
  - the document title and save status, with the NavaSync icon on tablets;
  - Save, now always shown on phones;
  - Undo and Redo, on phones only from 380 px wide (they are also in
    Edit);
  - the ⋮ menu.
- The "More options" sheet is replaced by the categorised menu.

## Where the old menu items went

| Old location | New location |
|---|---|
| File › Open document… (Ctrl+O) | Toolbar **Open**; ⋮ › File |
| File › Open project… (Ctrl+Shift+O) | ⋮ › File |
| File › Save project (Ctrl+S) | Toolbar **Save**; ⋮ › File |
| File › Save project as… (Ctrl+Shift+S) | ⋮ › File |
| File › Export recognition results… | ⋮ › File (touch: File › Export…) |
| File › Export PDF… (Ctrl+Shift+P) | ⋮ › File (touch: File › Export…) |
| File › Export current view (PNG)… | ⋮ › File (touch: File › Export…) |
| File › Close document (Ctrl+W) | ⋮ › File; touch: Back |
| Edit › Correction mode (Ctrl+E) | Toolbar **Correct** (full and medium tiers); ⋮ › Edit › Correct recognition results |
| Edit › Select all symbols (Ctrl+A), Clear selection | ⋮ › Edit |
| Edit › Next / Previous low-confidence (F3 / Shift+F3) | ⋮ › Edit |
| Edit › Rectangle selection tool | ⋮ › Edit |
| Edit › "Recognition results are read-only" (a disabled label, out of date since correction mode) | removed (not an action) |
| View › Primary view, Comparison view | ⋮ › View › Scanned page views |
| View › Side-by-side comparison | Toolbar **Compare two page views** (full tier); ⋮ › View › Scanned page views |
| View › Overlays › layers | ⋮ › View › Overlays; desktop right panel › Overlays |
| View › Zoom in / out, Fit page / width | Toolbar zoom % menu and Fit buttons; ⋮ › View; same shortcuts |
| View › Left, Right, Bottom panel | Toolbar panel toggles; ⋮ › View (Bottom is now "Diagnostics panel") |
| View › Theme | ⋮ › Settings › Theme |
| Recognition › Run all stages, page / all (F5 / Shift+F5) | Recognition toolbar above the score: **Run Current Page** / **Run All Pages** (see responsive_ui.md); toolbar **Recognize** (page); ⋮ › Recognition |
| Recognition › Run up to stage, Run selected stage, Re-run selected stage | ⋮ › Recognition |
| Recognition › Reset results (page / all), Parameters… | ⋮ › Recognition |
| Recognition › Stop (Esc) | Toolbar **Stop** while running; ⋮ › Recognition |
| Tools › Metronome | Toolbar **Metronome**; ⋮ › Tools |
| Tools › Export recognition results…, Recognition parameters… | merged into File and Recognition (they were listed twice) |
| Tools › Clear log | ⋮ › Tools |
| Help › Keyboard shortcuts, About NavaSync | ⋮ › Help & About |

The menu also gained some existing commands that had no menu item before:

- Undo and Redo;
- Score view;
- Page settings…;
- Generate / Regenerate digital score;
- Tap tempo (Ctrl+Shift+T);
- Full screen (F11).

## Duplicates removed

- **Separate menu bar and toolbar:** merged into one toolbar.
- **Tools menu:** Export recognition results and Recognition parameters
  repeated File and Recognition. Each now appears once.
- **Digital score pane on the desktop:**
  - The pane's own Regenerate button is gone; the toolbar's indigo button
    does the job.
  - Its own page arrows are hidden while the Digital view is shown alone,
    because the toolbar's page controls then move through the digital pages.
  - In Side by side the pane keeps its arrows, because the toolbar then
    moves through the scanned pages.
- **Pan / rectangle selection toggle:** removed from the toolbar; it is
  under Edit.

## Kept on purpose (different jobs)

- **Zoom:** the digital-score pane keeps its own zoom, fit, export, preview
  settings, diagnostics and layout buttons. They act on the rendered score,
  and the toolbar's zoom acts on the scanned page (it is shown only for the
  scanned views).
- **Undo and Redo in the mode toolbars:** the correction, score-editing and
  annotation toolbars keep their own Undo and Redo, as part of those
  contextual tools. The toolbar's Undo and Redo use the same history for the
  current mode (`UndoRedoCommands`).
- **Two kinds of side by side:** *Side by side* (scan beside the digital
  score) is a view. *Compare two page views* shows two processing views of
  the scan. They are separate settings, and both are kept.

## Manual verification

1. **Desktop at 1600, 1400 and 1200 px wide:**
   - one toolbar row, with no overflow;
   - items move between the toolbar and the menu as described above;
   - the selected view is indigo.
2. **⋮ menu:**
   - every category opens;
   - the shortcuts are shown;
   - the checkboxes (panels, overlays, Correct, Compare) reflect the
     current state.
3. **Panels:** the toolbar toggles and the panels' own « and » collapse
   buttons stay in step.
4. **Keyboard:** Ctrl+O, S, W and E, F5, F11, PgUp/PgDn, Ctrl+0 and 9 all
   work with the menu closed.
5. **Nothing resets** while opening menus or resizing the window:
   - with the metronome running in Follow Score: playback, the cursor and
     the score stay as they are;
   - unsaved changes are kept.
6. **Tablet (1024 × 768, 768 × 1024) and phone (390 × 844):**
   - Back, the title, Save and the ⋮ menu are present;
   - the menu sheet's sections expand, and toggles keep the sheet open.
7. **Light and dark themes.**
