# Step 16.5 — Empty digital score and incorrect toolbar characters: fix report

## Reproduction

The problem page is `example/BachInvention5.jpg`. The symbol counts of the
reported application state match this page exactly: 328 noteheads, 303
stems, 113 beams, 29 flags, 1 rest, 23 accidentals, 22 barlines and 94
ledger lines.

```
cmake --build --preset default
build/default/tools/navasync-cli example/BachInvention5.jpg -o build/preview-fix/bach-after --render-preview
```

The before artifacts are in `build/preview-fix/bach-before`. They were
produced by the same command from the tree before the fix. Their
`preview_page_001.svg`, drawn by the application's SVG renderer, shows what
the screenshot showed:

- empty staves;
- overlapping "N omitted" labels;
- repeated common-time signs.

## 1. Incorrect characters on the toolbar

**Confirmed cause: a stale tree-shaken icon font in the release bundle.** No
text was involved.

- **Mismatched build outputs.** The bundle's code (`lib/libapp.so`) had been
  rebuilt on 2026-12-13. Its icon font,
  `data/flutter_assets/fonts/MaterialIcons-Regular.otf` (11,204 bytes, 91
  glyphs), was still the one built on 2026-12-12 at 22:17.
- **Icons without glyphs.** These icons were first used by the Step 16.5 UI,
  and their glyphs were not in that font: `refresh` (Regenerate),
  `library_music` (Generate), `ios_share` (Export), `analytics_outlined` and
  `expand_less` (Diagnostics), and `music_off_outlined`.
- **Why it looked like Chinese.** These are private-use codepoints. Without
  a glyph, the system font fallback draws an arbitrary character for them,
  often a CJK one.
- **The build cache did not refresh the font.**
  - A normal `flutter build linux --release` reproduced the problem: it
    relinked the code but kept the old font (`app/build/flutter_assets`).
  - Deleting that one derived file made the next build regenerate it:
    12,252 bytes, 102 glyphs.
  - Afterwards all 93 icons used in `lib/` are present in the bundled font.
    This was checked by parsing the font's cmap.
- **Ruled out:**
  - a source-level scan found no non-English text in any application,
    native or CLI source;
  - no localisation resources exist;
  - `pubspec.yaml` has `uses-material-design: true` and no other icon font.

**Fixes**

- **Toolbar icons** use the standard Material icons:
  - Generate Digital Score: `music_note`;
  - Regenerate: `refresh`;
  - Export: `download`;
  - Settings: `settings`;
  - Diagnostics: `info_outline` (one icon instead of a toggled pair).

  Every icon-only control has an English tooltip.
- **English locale:** `locale` and `supportedLocales` are fixed to English
  in `MaterialApp`.
- **Guard tests:**
  - `test/bundle_icons_test.dart`: when a release bundle exists, every
    `Icons.*` used in `lib/` must have a glyph in the bundled font. It is
    skipped when no bundle exists.
  - `test/interface_text_test.dart`: application code contains no other
    script and no private-use characters. Typographic, mathematical and
    musical symbols are allowed. It also checks the English locale.
- **Release bundle:** rebuilt from the current tree (compiled only, not
  launched). See the build commands below.

## 2. Almost no notes in the digital score

**Confirmed cause: recognition, Step 9.** The exporter, the renderer and the
Flutter display were working.

| Stage | Before | Finding |
|---|---|---|
| Steps 6–8 (noteheads, stems, beams, flags) | 328, 303, 113, 29 | present |
| Step 9 (clefs) | **0** (`recognized_symbols.json` has no clef) | **notes are lost here** |
| Step 13 (context) | 36 contexts, all `ambiguous`, clef `null` | consequence |
| Step 15 (pitch) | 328 / 328 `unresolved` ("clef unknown: step and octave cannot be determined") | consequence |
| Step 16 (duration) | 304 resolved, 24 unresolved | fine |
| Draft export | policy `draft`; 0 notes; 328 omitted, **all** `pitch unknown (unknown)` | correct, given the data |
| Renderer | 0 notes, 1 rest, 0 warnings | correct |
| Flutter SVG display | every element drawn (0 skipped) | correct |

**Why the clefs were missed.**

- On this photograph the staff lines are 2–3 times thicker than estimated.
- Staff removal leaves stubs that join each clef to the system barline,
  brace and key signature.
- Clef recognition therefore sees one tall non-clef shape.

This was diagnosed and fixed earlier, in the Step 13 context task, but that
fix was not in this working tree.

**Fix: the staff-start clef recovery pass from that task was restored**, in
`core/src/recognition/clef/clef_recognition.cpp`:

- Pass 1 is unchanged.
- Staves that still have no clef at their start are segmented a second time,
  on a line-free image. Staff-line runs are cut and long vertical runs
  (barlines, braces) are removed.
- A clef is accepted only at a staff start, under the same shape scores.
- Nothing is defaulted.

Regression test: `ClefRecognition.ClefsTouchingTheSystemBarlineAreRecovered`.
It fails with the pass disabled and passes with it.

The other Step 13 changes from that task were not restored, because they do
not cause the empty preview: `recognized_clefs.json`, per-field context
status, and "conflicting key ⇒ ambiguous pitch".

**Checks along the way (nothing wrong found):**

- **Draft mode.**
  - The app's default `RenderConfig.policy` is `draft`.
  - The same request now goes to the MusicXML export and to the render;
    before, the export call sent only policy and title.
  - The C ABI parses `policy`, and the report confirms `"policy": "draft"`.
  - The policy actually used is now shown first in the diagnostics.
- **Per-event eligibility.**
  - A note with a pitch and a usable duration is exported whatever its
    measure (incomplete, overfilled, unresolved events), its neighbours or
    its key and meter.
  - New tests: `DraftExportsEveryValidNoteWhateverItsMeasure`, which covers
    incomplete, overfilled and unresolved measures, unknown key and meter,
    a manual pitch, mixed resolved and unresolved notes, and strict
    behaviour.
- **One gap was found and fixed.** A note or rest without a staff or measure
  association, or in a staff-measure missing from the exported layout, was
  skipped *without* an omission entry. It is now reported with the reason
  `no staff or measure association` (test
  `EventsWithoutAMeasureAreReportedNotDropped`). There are no such events on
  the Bach page.
- **Renderer in isolation.**
  - New test `ScoreRenderer.KnownGoodMusicXmlRendersRealNotesDirectly`.
  - It uses hand-written MusicXML: treble and bass, E♭ major, 3/4, quarter,
    half, eighth, dotted notes, rests, accidentals, a beam, 2 measures and
    2 parts.
  - It checks exact counts: 8 notes, 8 noteheads, 8 stems, 2 rests, 2 clefs,
    2 key signatures, 2 meters, 2 dots, 1 beam and the accidentals.
  - Every `xlink:href` glyph reference resolves, and every requested id is
    found on page 1 inside the page.
- **Repeated common-time signs.**
  - The MusicXML has one `<time>` per part (2 in total), before and after.
  - The repeats (5 `meterSig` in the SVG) were Verovio's layout of the
    clef-less, empty score.
  - After the fix the SVG has 2 `meterSig`, one per part at the start.
- **Regeneration.**
  - Each Regenerate exports and renders the current native session state,
    from the revision captured at its start.
  - Older renders cannot overwrite newer ones: there are existing tests for
    tokens and document keys.
  - The C API test now also checks:
    - a pitch correction is in the next preview (E♯3), and undo removes it;
    - the corrected note keeps its MusicXML id, because mapping is by source
      symbol and not by pitch or order;
    - the existing duration-correction check still passes.

**Status and diagnostics (Flutter)**

- **New status, "No renderable musical events":**
  - set when the recognised noteheads produced no rendered note, even if a
    rest or empty staves were rendered;
  - its message is "No musical notes could be rendered. Check pitch
    interpretation, duration calculation and export diagnostics.", plus the
    main omission reasons;
  - the rendered page stays viewable under a red banner;
  - a score with only rests is not reported this way.
- **Diagnostics now show:**
  - export policy;
  - recognised noteheads;
  - pitches resolved, with alternatives, and unknown;
  - resolved durations;
  - exportable notes (pitch and duration known);
  - exported, rendered, omitted;
  - provisional staff-measures;
  - unmapped elements and renderer rejections;
  - expandable groups of omitted notes and rests by reason (unknown pitch,
    unknown duration, missing staff or measure association, strict policy,
    unsupported event). Each entry gives its source symbol, page, staff,
    measure and exact reason, and clicking it selects the symbol on its
    page for correction.
- **"N omitted" marks:**
  - New `omission_marks` request option in the C ABI. It defaults to true,
    so the CLI and existing callers are unchanged.
  - The application sends false by default. A setting, *Show "N omitted"
    marks in the score*, turns them on.
  - Omissions stay in the report and in the diagnostics either way.

## 3. Before and after (`example/BachInvention5.jpg`, measured)

| Metric | Before | After |
|---|---|---|
| Recognised noteheads | 328 | 327 |
| Interpreted notes | 328 | 327 |
| Clefs recognised (truth: 12 staff starts) | 0 | 4 (others carried by context) |
| Resolved pitches | 0 (328 unknown) | 311 resolved, 11 with alternatives, 5 unknown |
| Resolved durations | 304 | 304 (23 unresolved) |
| Exportable notes (pitch and duration) | 0 | 304 |
| MusicXML notes | 0 | 304 |
| Rendered notes (SVG `note` groups) | 0 | 304 |
| Rendered rests | 1 | 1 |
| Omitted notes | 328 (pitch unknown) | 23: 18 duration unknown, 5 pitch unknown |
| Unmapped notes | 0 | 0 (305 of 305 events mapped) |
| Provisional staff-measures | 34 | 31 |
| Rendering warnings | 0 | 0 |
| Incorrect UI characters (icons without a glyph) | 6 icons | 0 of 93 |

Why 327 noteheads rendered as 304 notes:

- 18 notes have no resolved duration (Step 16);
- 5 have no pitch: their staff still lacks a readable clef context.

The notehead count fell from 328 to 327, and the barlines from 22 to 20,
because a recovered clef absorbs ink that had been read as those symbols.

Other scores rebuilt with the same engine are unchanged:

- `test-scores/low_res_violin.png`: 91 notes and 6 rests, 25 omitted;
- `test-scores/single_page_piano.png`: 260 notes and 10 rests, 0 omitted.

**Artifacts.** `build/preview-fix/<bach-before|bach-after|low_res_violin|single_page_piano>/`
holds `preview_score.musicxml` and `preview_page_001.svg`, plus their source
map, export report, render manifest, render map and render report. Per-page
recognition artifacts are in `page-001/recognition/`.

**MusicXML validation.**

- Well-formed (parsed).
- Every `<duration>` is positive, with one `<divisions>` value.
- Parts and measures are numbered, and there is one `<time>` per part.
- No validation against the official schema: no MusicXML XSD or `xmllint`
  is available locally.

## 4. Tests

- **C++:** `ctest --preset default` — **567/567** pass. The baseline was
  562; 5 tests are new and 1 C API test was extended. The C API tests are
  26/26.
- **Pure Dart:** 59 tests in 11 files, all passing. They include:
  - `preview_controller_test.dart` (13): draft request, policy read back,
    the regression for "notes all omitted ⇒ not ready", a score with only
    rests, omission grouping, settings persistence;
  - `interface_text_test.dart` (2);
  - `bundle_icons_test.dart` (1).
- **`flutter analyze`:** no issues.
- **Not run, per instructions:** widget, application and end-to-end tests.
  The application was not launched.

## 5. Remaining recognition limitations (not fixed here)

- **Treble key signature.** It reads −1 instead of −3, because two flats
  touch and only B♭ is segmented (Step 11). Treble-staff A♭ and E♭ therefore
  render as A and E. Correct K1 in the Step 13 inspector, then Regenerate.
- **Clefs.** 8 of the 12 staff-start clefs are still not read; the context
  carries the first ones. Clefs whose context is unknown leave 5 notes
  without a pitch.
- **Durations.** 23 notes have unresolved durations (Step 16).
- **Voices.** Polyphony and voices are not reconstructed (Step 17), so many
  measures are provisional or overfilled.

## 6. Build and manual verification

```bash
cd /home/vahid/NavaSync
export PATH="$PWD/third_party/toolchain/bin:$PATH"
cmake --build --preset default
cd app
# If icons ever show stray characters again: rm -rf build/flutter_assets (or flutter clean)
/home/vahid/flutter/bin/flutter build linux --release
/home/vahid/flutter/bin/flutter test test/bundle_icons_test.dart   # checks the bundle's icon font
./build/linux/x64/release/bundle/navasync_app
```

1. Open `example/BachInvention5.jpg` and run through Step 16.
2. Click **Generate Digital Score**. Expect about 304 notes in Digital score
   or Side by side mode.
3. Check the toolbar icons and the ⓘ diagnostics: policy draft, omission
   groups.

Graphical behaviour is not verified; it is subject to your manual check.
