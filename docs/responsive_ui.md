# Responsive UI: desktop, tablet and mobile

> The mobile and tablet interface was redesigned in V2: see
> [ui_redesign_v2.md](ui_redesign_v2.md). The global-key architecture and
> the desktop layout below still apply.

Status: implemented and statically verified (analysis, pure Dart tests,
release build). **Not yet visually verified** on any device, emulator or
resized window.

## Architecture

| Piece | File | Role |
|---|---|---|
| Breakpoints and layout rules (pure) | `app/lib/src/ui/responsive/form_factor.dart` | `FormFactor.of(size)`, `ResponsivePolicy` (panel fitting, bottom panel, Edit → digital view, Undo target, side inspector) |
| Form factor for every route | `app/lib/src/ui/responsive/responsive_scope.dart`, `app/lib/main.dart` | `MaterialApp.builder` provides `ResponsiveScope`; touch sizes get standard density and 48 dp tap targets (sheets and dialogs included) |
| Shell selection | `app/lib/src/ui/workspace.dart` | `LayoutBuilder` → `_DesktopShell` or `TouchWorkspace`. The score (`CentralWorkspace`) and the metronome panel are passed in under **global keys**, so a layout change moves them instead of recreating them: zoom, scroll, selection, gestures and playback survive rotation and resizing |
| Tablet and mobile shells | `app/lib/src/ui/responsive/touch_workspace.dart` | Top bar, bottom bar, drawers, run strip, full-screen exit |
| Panels as sheets | `app/lib/src/ui/responsive/panel_sheets.dart` | The desktop panel widgets inside bottom sheets; the Recognition and diagnostics sheet |
| Contextual editing | `app/lib/src/ui/responsive/contextual_edit_bar.dart` | Phone and tablet bar for selected notes and rests; calls existing `AppState` operations |

The layout comes from the logical size of the window, not from the
operating system:

| Logical size | Layout |
|---|---|
| width < 600 | Mobile |
| height < 480 and width < 960 (landscape phone) | Mobile |
| 600 ≤ width < 1200 | Tablet |
| width ≥ 1200 | Desktop |

No business logic is duplicated: every button calls the existing
`AppState`, `AppCommands`, `MetronomeController` or `AnnotationController`
methods. The only state added is `AppState.focusMode` (full-screen reading,
not persisted) and `AppState.setScoreInteractionMode` (the one shared
Read / Edit / Annotate switch; it cancels pending edit gestures as the pane
selectors did). The bottom panel is now hidden by default.

## Layouts

**Desktop (≥ 1200).** Same menu bar and keyboard shortcuts.
- New toolbar toggles: left panel, bottom panel, right panel, and
  full-screen reading (F11; Esc leaves).
- Page zoom controls are hidden in the Digital score view, which has its
  own zoom controls.
- Side panels shrink (minimum 180 / 220 px) so the score keeps at least 45%
  of the width. They remain collapsible from the toolbar and the View menu,
  and resizable by dragging.
- The bottom panel (progress, log, warnings, errors, statistics) is hidden
  by default, appears automatically while recognition runs, and opens from
  the toolbar.
- The toolbar's extra "Stop metronome" button now appears only when the
  metronome panel is closed.

**Tablet (600–1199).**
- Compact top bar:
  - left: menu (opens the Pages and pipeline drawer);
  - middle: document name and save status, in words;
  - right: Undo and Redo (for the current mode), View, Save, Inspector
    (opens the Inspector, Properties and Overlays drawer), Full screen, and
    More options.
- Bottom bar: Pages, Read, Edit, Annotate, Metronome, More tools.
- More tools sheet:
  - panels: Pages, Inspector, Overlays, and Recognition and diagnostics;
  - recognition: run, stop, correct and parameters;
  - export, and clear log.
- While recognition runs, a strip with Stop appears above the score.

**Mobile (< 600, landscape phones).**
- Top bar: Back (closes the document), name and save status, Save, and
  More. More holds Open, Undo/Redo, the view, full screen, theme, help and
  about.
- Bottom bar: Read, Edit, Annotate, More, and a green Metronome button.
- The metronome panel sits between the score and the bottom bar and
  scrolls when taller than 42% of the screen, so it never covers notes.
- Panels open as dismissible bottom sheets, which move above the on-screen
  keyboard.
- In Edit mode, selecting notes shows the contextual bar:
  - Pitch up and Pitch down;
  - Duration and Accidental (menus);
  - Copy, Paste and Delete;
  - Properties (opens a sheet).
- The full editing toolbar reappears when nothing is selected.

**Workspace modes.** One selector (desktop: the pane's segmented button;
touch: the bottom bar):
- **Read:** panning only. Double-tap zooms 2× at the point, and a second
  double-tap returns to the chosen fit. Right-click "Start metronome here"
  works as before.
- **Edit:** switches to the digital score when one exists; otherwise it
  offers to generate it.
- **Annotate:** shows only the annotation tools. On touch screens the mode
  selector is hidden and buttons get 48 dp targets. The existing "finger
  pans, stylus or mouse draws" option separates stylus and finger.

## Recognition toolbar (Run Current Page / Run All Pages)

A slim toolbar directly above the score (`app/lib/src/ui/recognition_toolbar.dart`) holds the two main recognition commands from the moment a PDF or an image is open. Nothing runs automatically on import: opening loads the page (the Import stage) only.

* **Run Current Page** (scan icon, filled indigo) and **Run All Pages** (multiple-pages icon, tonal sky blue). Both colours come from `ModeAccent`, with the deep tones in the light theme and the light tones in the dark one.
* **Where it sits.** Desktop: at the top of the score column, under the application toolbar. It stays when the left, right or bottom panels are collapsed. Tablet and phone: at the top of the score area, under the top bar, in every mode. It is hidden in full-screen reading, except while a run is in progress.
* **Layout.** Desktop: dense buttons (36 px) with icons and full labels, and the page status on the right ("Page 2 recognized · 3 of 10 pages done"). Tablet: 48 px touch targets, with the status shown when there is room. Phone: two 48 px buttons on one row without the status. When the measured labels do not fit (very narrow screens or large text), the buttons are stacked full width instead of being clipped. The rule is `RecognitionToolbarLayout.of`.
* **Commands.** The buttons call `AppCommands.recognize`. F5 / Shift+F5, the menu entries and the Recognition workspace cards go through the same flow. It runs the existing `AppState.runCurrentPage(Stage.last, RunMode.upTo)` / `runAllPages()`, with no separate recognition logic.
* **States.** Both buttons are disabled when there is no document, while one is opening, while a run is in progress, or while the digital score is being generated or a correction applied. Run All Pages is disabled for single-page documents (images). Pressing a button for a page that is already fully recognized only says so.
* **Progress and feedback.** A progress line under the bar shows "Recognizing page 3 of 10 · Noteheads". On narrow screens the progress text and **Stop** replace the disabled buttons during the run; tap the text for the Recognition messages. When the run ends, a message says whether it succeeded, was stopped or failed. A failure message has a **Details** action, which opens the diagnostics panel on desktop and the Recognition messages on touch.
* **Manual corrections.** Before re-running pages that have manual corrections or note edits (a correction set), a dialog lists them and asks for confirmation. The engine keeps corrections and reconciles them with the new result. A correction it cannot place reliably is listed for review.

Tests: `app/test/recognition_toolbar_test.dart`. These are pure rules plus the real engine on an image and on a multi-page PDF; no widgets are pumped.

## Known limitations

- Full-screen reading hides the application chrome. It does not switch the
  OS window to full screen (that would need a window-manager plugin).
- After a rotation or resize the zoom is kept as it was, deliberately. Use
  Fit width or Fit page to refit.
- Responsive reflow of the digital score (systems re-laid out to the screen
  width) is not implemented. The original engraved page layout is always
  used, and the existing Score layout panel (measures per system) still
  applies.
- Recognition correction mode (symbol editing on the scanned page) keeps its
  desktop toolbar. On touch screens it scrolls horizontally and its buttons
  get 48 dp hit areas, but it was not redesigned.
- The desktop panels inside drawers and sheets keep their desktop internal
  layout (tabs, lists).
- iOS and Android builds were not set up or built here. Only Linux is
  configured in this repository, so tablet and phone layouts can currently
  be tried by resizing the Linux window.

## Manual verification checklist

Resize the Linux window to each logical size, or use a device or emulator.
With a document open and recognised through Duration, and a digital score
generated, check:

| Size | Expected layout | Check |
|---|---|---|
| 360 × 800 | Mobile | Bottom bar Read/Edit/Annotate/More and the green Metronome button; no overflow stripes; text not clipped |
| 390 × 844 | Mobile | Select a note in Edit: the contextual bar appears; Pitch up/down, Duration, Accidental, Copy/Paste, Delete and Properties all work, and Undo (More menu) reverts |
| 844 × 390 (rotate) | Mobile | Rotating keeps the document, zoom, selection and a running metronome |
| 600 × 960 | Tablet | Menu opens the Pages drawer and Inspector opens the right drawer; the score is not narrowed while a drawer is closed |
| 768 × 1024 | Tablet | Annotate: pen, highlighter, eraser and text; with "Finger pans" on, a finger pans and a stylus or mouse draws |
| 1024 × 768 | Tablet | Metronome in Follow Score with Vertical Bar and then Note Circle: the cursor stays on the notes while zooming, scrolling and resizing; full-screen reading and its exit |
| 1280 × 800 | Desktop | Menu bar and shortcuts (Ctrl+O/S/Z, F5, F11, Esc); panel toggles; dragging panels; the score keeps at least 45% of the width |
| 1920 × 1080 | Desktop | Bottom panel hidden at start, shown during F5 and togglable; all four views; export; save; reopen the project |

Also check:
- The layout switches when you resize live across 600 and 1200 px.
- Nothing resets: document, selection, zoom, annotations, unsaved marker,
  metronome playback.
- Light and dark themes, and system text scaling (labels ellipsize rather
  than overflow).
- Keyboard focus is visible when tabbing through controls.
