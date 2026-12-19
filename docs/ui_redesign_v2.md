# UI/UX redesign V2: mobile and tablet

Status: implemented and statically verified (`flutter analyze`, pure Dart
tests). **Not visually verified.** The application was not launched, and no
widget, application or end-to-end test was run. Builds on
[responsive_ui.md](responsive_ui.md) (V1), which describes the global-key
architecture that keeps the score state across layouts.

## Design system

| Piece | File |
|---|---|
| Tokens: colours, mode accents, radii, spacing, motion, shadow | `app/lib/src/ui/design/tokens.dart` |
| Theme: light and dark colour schemes, component themes | `app/lib/src/ui/theme.dart` (`navaColorScheme`, `buildTheme`) |
| Components: `NavaLogo`, `NavaWordmark`, `NavaCard`, `FloatingBar`, `ToolButton`, `StatusPill`, `SectionTitle`, `IconBadge` | `app/lib/src/ui/design/components.dart` |

Mode accents:

| Mode | Solid | Text and icons, light / dark |
|---|---|---|
| Read | Indigo #6366F1 | #4F46E5 / #A5B4FC |
| Edit | Sky blue #0EA5E9 | #0369A1 / #7DD3FC |
| Annotate | Purple #A855F7 | #7E22CE / #D8B4FE |
| Practice | Emerald #10B981 | #047857 / #6EE7B7 |
| Warning | Amber #F59E0B | #B45309 / #FCD34D |
| Delete and stop | Red #EF4444 | #B91C1C / #FCA5A5 |

- **Colour contrast.** The suggested solid tones are used for fills only.
  Text and icons use a deeper tone (light theme) or a lighter tone (dark
  theme), so they keep about 4.5:1 contrast.
- **Surfaces.**
  - Light: background #F8FAFC, white cards and panels, text #0F172A.
  - Dark: background #0F172A, slate containers.
- **Score paper** stays white in both themes. Imported pages are never
  inverted.
- **Selected states** combine a tinted pill, a filled icon, a bold label and
  the accent colour. Colour is never the only signal.
- **Motion** comes from `NavaMotion.of(context, …)`. It returns zero when the
  system asks for reduced motion.

## Architecture

| Piece | File |
|---|---|
| Workspace modes, touch layouts, touch policies (pure) | `app/lib/src/ui/responsive/form_factor.dart` (`WorkspaceMode`, `TouchLayout`, `TouchPolicy`) |
| Home screen: Home, Library, Practice, Settings | `app/lib/src/ui/home/home_screen.dart` |
| Recent documents (stored locally with shared preferences) | `app/lib/src/state/recent_documents.dart` and `app/lib/src/ui/home/recent_tracker.dart` |
| Score workspace (phone, tablet portrait, tablet landscape) | `app/lib/src/ui/responsive/touch_workspace.dart` |
| Practice bar, mini player, Practice console | `app/lib/src/ui/practice/practice_bar.dart` and `practice_controls.dart` |
| Floating annotation toolbar and its settings sheet | `app/lib/src/ui/responsive/annotate_bar.dart` |
| Recognition workspace (full-screen page) | `app/lib/src/ui/responsive/recognition_workspace.dart` |

- **Practice mode adds no new state.** It is Read interaction plus an open
  metronome panel (`WorkspaceMode.of`).
  - Choosing Practice opens the panel.
  - Choosing another mode closes the bar but never stops the metronome.
    While it runs, a floating mini player keeps Pause, Stop and the BPM in
    reach.
- **Metronome beats rebuild only the practice widgets.** The workspace
  listens to whether the panel is open, not to every beat.

## Layouts

| Logical size | Layout |
|---|---|
| < 600 wide, or a landscape phone | Phone: top bar, floating contextual bar, rounded bottom mode bar |
| 600–1199, portrait or narrower than 900 | Tablet portrait: mode bar; Pages and Inspector open as drawers |
| 600–1199, landscape and at least 900 wide | Tablet landscape: mode rail with Pages and Inspector toggles; inline, collapsible side panels |
| ≥ 1200 | Desktop: unchanged structure (menu bar, toolbar, panels) with the new theme |

### Home screen (touch, no document open)

- **Home tab.**
  - Logo and greeting.
  - "Import Score" hero button.
  - Quick actions: Import PDF (disabled when the build has no PDF support),
    Import image, Open project, and Continue (reopens the most recent
    entry).
  - Recent scores as cards: thumbnail, name, date, kind and page count,
    status (Saved, Not saved or Missing), and a More menu (Open, Details,
    Remove from recent).
  - A Practice card.
- **Library tab.** Search, filters (All, Saved projects, Imported scores),
  Open project, and the cards.
- **Practice tab.** The metronome without a score: large Play, BPM, beats,
  time signature, Tap Tempo, volume, and Simple/Advanced.
- **Settings tab.**
  - Theme (System, Light or Dark) and the white-paper note.
  - The "Finger pans, stylus draws" switch.
  - The metronome's Simple/Advanced setting.
  - Recognition parameters.
  - Clear recent scores.
  - Keyboard shortcuts and About.

### Score workspace (touch)

- **Top bar:**
  - Back (closes the score and returns to the library);
  - the title and its save status (icon and words);
  - an amber recognition warning pill when there are page warnings, errors
    or an uncertain digital score (it opens the Recognition workspace);
  - Undo and Redo of the current mode's history;
  - the view selector: a segmented control at 980 px and wider, a menu on
    narrower tablets, chips in the More sheet on phones;
  - Save;
  - Pages and Inspector (portrait tablets 700 px and wider);
  - More options.
- **More options sheet:**
  - View, Fit width, Fit page, Full screen, Pages, Page settings (score
    layout);
  - Save, Save as, Export (PDF, PNG of the view, recognition results),
    Document properties, Open, Close;
  - Recognition workspace, Correct recognition results, Overlays,
    Recognition parameters;
  - Theme, Shortcuts, About.
- **Modes:**
  - **Read:**
    - a floating page pill: previous, number (opens the pages), next; zoom
      and fit for the scanned page views; full screen;
    - on the digital score, a floating column with zoom, fit, export,
      settings, layout and diagnostics replaces the technical toolbar;
    - a tap on the original page or the digital score hides or shows the
      controls (full-screen reading); double tap still zooms.
  - **Edit:**
    - the digital score's edit toolbar is restyled in sky blue with 48 dp
      targets;
    - while notes are selected, the floating contextual bar offers Pitch
      up and down, Duration, Accidental, Copy, Paste, Properties and
      Delete.
  - **Annotate:**
    - a floating purple toolbar: Pen, Highlighter, Eraser, Text, Select
      (and Pencil on tablets); the ink colour dot with six presets; Undo and
      Redo (tablets); settings;
    - the settings sheet holds thickness, opacity, "Finger pans, stylus
      draws", the partial eraser, and the complete existing annotation
      toolbar (layers, anchors, custom colour, the selected annotation);
    - annotations whose anchor was lost get a Reassign banner.
  - **Practice:**
    - a floating green bar: Stop, large Play/Pause, BPM with − and +
      (tapping the number opens a tempo sheet with a slider, typed value
      and Tap Tempo), animated beat dots (accent ringed), time signature,
      Tap Tempo, Standard or Follow Score, and Simple/Advanced;
    - tablets also show the tempo slider and the volume;
    - the settings sheet holds the operation mode, Simple/Advanced, volume,
      Cursor Style, the Follow Score status, and the complete Advanced
      settings of the desktop panel.
- **Recognition workspace:**
  - **Overview:**
    - a status card: stages complete, progress, warnings, errors, the
      digital score's status, and Generate;
    - an actions card: recognise this page or all pages, Stop, Correct,
      Parameters, Export results, Clear log.
  - **Pipeline, Messages** (progress, log, warnings, errors, statistics),
    **Inspector** (inspector, properties, overlays) and **Overlays.**
- **Side by side:** on a portrait phone the two panes are stacked instead of
  squeezed.
- **Sheets:** rounded top corners, a drag handle, a title with an icon,
  Expand and Collapse, Close, and room for the keyboard.

## Known limitations

- **Visual verification.** Nothing has been visually verified, at any size.
- **Thumbnails** of recent documents are captured once page 1's thumbnail is
  available (about 132 px wide PNG, stored as base64 in shared preferences).
  Projects opened before this change have no thumbnail until reopened.
- **Camera import** is not offered: the application has no camera support.
- **Import PDF and Import image** use the same import as Open document, with
  the file picker limited to that kind.
- **MusicXML and SVG export** stay in the digital score's menus (its
  floating column in Read and Practice, its toolbar in Edit). The More
  sheet's Export lists PDF, PNG and recognition results.
- **Score layout and Diagnostics** in the digital score's floating column
  stay disabled until a digital score exists.
- **Desktop.** No home screen; the desktop keeps the V1 empty state.
- **Tap to hide the controls.** Read mode on the Original and Digital views
  only. In the Recognition view a tap selects symbols, as before.
- **Recognition correction toolbar.** Not redesigned. Its V1 touch sizes
  still apply.
- **The desktop panels** inside sheets, drawers and the Recognition
  workspace keep their internal desktop layout.
- **The "Standard" label.** The Practice bar calls the operating mode
  "Standard". The desktop panel still calls it "Independent". It is the
  same mode.

## Manual verification checklist

Resize the Linux window to each logical size, or use a device or emulator.

| Size | Expected | Check |
|---|---|---|
| 360 × 800 | Phone home | Bottom bar Home/Library/Practice/Settings. Import Score, the four quick actions, recent cards with no overflow. Practice tab plays and stops. |
| 390 × 844 | Phone workspace | Mode bar Read/Edit/Annotate/Practice with distinct colours. Read: page pill and tap to hide. Edit: select a note, the floating sky bar works, Undo/Redo in the top bar. |
| 412 × 915 | Phone workspace | Annotate: pen, highlighter, eraser, text, colour presets, settings sheet. Practice: bar with Play, BPM, beats, Standard/Follow Score; the mini player appears when leaving Practice while playing. |
| 600 × 960 | Tablet portrait | Drawers from the More sheet (Pages, Document properties). Icon-only warning. Title not clipped. |
| 768 × 1024 | Tablet portrait | Pages and Inspector buttons in the top bar. View menu. Annotate toolbar with labels and Undo/Redo. |
| 820 × 1180 | Tablet portrait | Practice bar on one or two rows with slider and volume. Follow Score with Vertical Bar and Circle cursors. |
| 1024 × 768 | Tablet landscape | Mode rail. Pages and Inspector toggle inline panels and close when returning to Read. Segmented view selector. |
| 1180 × 820 | Tablet landscape | Both inline panels in Edit. Side by side readable. Recognition workspace tabs. |
| 1280 × 800 | Desktop | V1 desktop with the new theme. Menus, shortcuts, panels. |
| 1920 × 1080 | Desktop | Same, plus every V1 desktop check. |

Also check:
- **State is kept:**
  - when rotating or resizing across 600, 900 and 1200 px: document, zoom,
    selection, annotations, the unsaved marker and a running metronome;
  - when switching modes: no reload, no recognition restart.
- **Themes:** light, dark and system. In dark mode the score paper is white
  and the warning pill and banners stay readable.
- **System text scaling at 1.3× and 2×:** no clipped labels or overflow
  stripes in the bars.
- **Reduced motion:** with the system's "remove animations" setting, the
  transitions are instant.

## Commands

```bash
# Static analysis and the pure Dart tests
cd app
flutter analyze
flutter test $(grep -L testWidgets test/*_test.dart)

# Widget tests (not run during this work)
flutter test

# Launch (Linux desktop; resize the window to try the tablet and phone layouts)
flutter run -d linux

# Release bundle (new Material icons: delete the icon-font stamp first)
rm -f .dart_tool/flutter_build/*/release_bundle_linux-x64_assets.stamp
flutter build linux --release
./build/linux/x64/release/bundle/navasync_app
```
