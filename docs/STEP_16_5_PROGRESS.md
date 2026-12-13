# Step 16.5 — Early digital score preview: progress

| Substep | Status |
|---|---|
| 16.5.1 Basic MusicXML generation | **Done** (implemented and unit-tested) |
| 16.5.2 Offline notation rendering | **Done** (implemented and unit-tested; real Verovio output) |
| 16.5.3 Flutter digital score workspace | **Implemented** (pure Dart tests; not verified in the running application) |
| 16.5.4 Interactive preview and correction sync | **Implemented** for notes and rests (pure Dart tests; not verified in the running application) |

## 16.5.1 — Basic MusicXML generation

**Implementation.** `core/include/navasync/notation/musicxml.hpp` and
`core/src/notation/musicxml.cpp` hold the exporter (`exportMusicXml`). It reads
the corrected native structures directly, with no JSON round trip:
staves, measures, the step 13 context, interpreted notes with step 16
durations, rests and measure rhythm, and the symbol graph (for chords). It
writes:

* `preview_score.musicxml`: MusicXML 4.0 score-partwise;
* `preview_source_map.json`: navasync.preview_source_map/1;
* `preview_export_report.json`: navasync.preview_export_report/1.

The writer is a small internal escaper; no new dependency was added.

**Completed requirements**

* Score metadata:
  * work title and encoding software;
  * the policy, in `miscellaneous-field`.
* Parts and structure:
  * part list and parts: one part per staff position in the system (piano:
    P1 treble, P2 bass);
  * measures numbered across systems and pages, with `implicit="yes"` for
    a pickup;
  * `new-system` / `new-page` print hints.
* Durations:
  * integer `divisions`: the exact least common multiple of all exported
    durations' denominators, checked for overflow (64-bit arithmetic, 32-bit
    duration values, configurable limit);
  * a duration that cannot be represented is omitted and reported, never
    rounded.
* Context:
  * clef (G2, F4, C3, C4), key (`fifths`, with `cancel` when changing to
    no accidentals) and time (`symbol="common"` / `"cut"`), all from the
    effective step 13 context;
  * changes are emitted only when the effective value changes, so courtesy
    or restated signatures are not duplicated;
  * changes inside a measure are emitted at their x position.
* Notes:
  * step, `alter` and octave; spelling is preserved (C#4 ≠ Db4);
  * written `accidental` only where an accidental symbol exists (courtesy
    ones are `cautionary`);
  * type, dots (up to 3) and effective duration, kept separately;
  * `time-modification` for tuplets set at step 16 (manual);
  * chords only from noteheads on one firm, non-ambiguous stem, never from x
    positions.
* Rests, including full-measure rests (`measure="yes"`). In draft mode a
  multi-measure rest is exported as one measure rest, with a warning.
* Barlines: double, final, start, end and end-start repeats.
* Policies:
  * **strict**: only complete staff-measures whose events are all resolved;
    other measures stay as empty measures (keeping the numbering), and they
    and their events are listed;
  * **draft**: every event with a known pitch and duration. Measures that
    are incomplete, overfilled, `not_sequential`, `unknown_meter` or that
    lost events are listed as provisional, their notes coloured, and an
    "N omitted" direction is written.
* Unresolved information is reported, never invented:
  * unknown pitch or duration: the event is omitted, with its reason;
  * unknown clef, key or meter: that element is left out, and the gap is
    reported in `missing_context`;
  * an ambiguous staff is provisional (draft) or omitted (strict);
  * there are no placeholder notes, and the recognition state is never
    modified.
* Source map:
  * MusicXML `id` → interpreted note/rest id, notehead/rest symbol id,
    page, system, staff and measure ids, part and measure number, chord and
    provisional flags, label;
  * measure entries; padding measures are marked;
  * ids are unique per page (`p<page>_note_N12`), never derived from pitch.
* Report:
  * counts: pages, parts, staves, measures, notes, rests, omitted,
    provisional;
  * omitted events and measures with reasons, provisional measures, missing
    context, warnings, status (complete | partial | empty) and limitations.
* Integration:
  * CLI: `--musicxml[=draft|strict]` writes the three files at the output
    root;
  * `ns_session_export_document` writes the draft preview when at least one
    page has durations;
  * C ABI 8 (additive):
    * `ns_session_preview_musicxml(session, page | -1, {"policy", "title"},
      &json)` returns navasync.preview/1 {status, musicxml, source_map,
      report};
    * `ns_session_export_preview(session, page | -1, request, directory)`
      writes the three files;
    * no exceptions cross the ABI, and strings are freed with
      `ns_string_free`.
  * Dart:
    * `NavaSyncBindings` (ABI 8);
    * `Engine.previewMusicXml` / `exportPreview`;
    * `models/preview.dart` (`ScorePreview`, `PreviewEvent`,
      `PreviewMeasure`, `PreviewOmission`; lookups by MusicXML id and by
      source symbol).

**Modified or created files**

* Created:
  * `core/include/navasync/notation/musicxml.hpp`
  * `core/src/notation/musicxml.cpp`
  * `tests/unit/test_musicxml.cpp`
  * `app/lib/src/models/preview.dart`
  * `app/test/preview_model_test.dart`
  * `docs/STEP_16_5_PROGRESS.md`
* Modified:
  * `core/CMakeLists.txt`, `tests/CMakeLists.txt`
  * `tools/navasync_cli/main.cpp`
  * `bindings/c_api/include/navasync/navasync_c.h`
  * `bindings/c_api/src/navasync_c.cpp`
  * `bindings/c_api/src/session.hpp` / `.cpp`
  * `tests/capi/test_c_api.cpp`
  * `app/lib/src/native/bindings.dart`, `app/lib/src/native/engine.dart`
  * `app/test/pitch_model_test.dart`

**Tests**

* C++: 556/556 pass (545 before).
  * 10 new exporter unit tests: divisions and overflow, context and dotted
    durations, spelling, tuplets and double dots, missing context, unknown
    pitch and duration under strict and draft, non-sequential measures,
    shared-stem chords, context changes and cancellation with two parts,
    invalid input.
  * 1 C API test: state errors, invalid policy, null arguments, draft and
    strict, source map ids present in the MusicXML, regeneration after a
    duration correction, file export.
* Dart: 23/23 pure model tests pass (2 new preview tests); `flutter
  analyze` is clean.
* CLI on `test-scores/single_page_piano.png`, draft:
  * output: 2 parts, 18 measures, 260 notes, 10 rests, divisions 4;
    well-formed XML;
  * all 36 measures provisional: this page's rhythm is incomplete or
    non-sequential after step 16;
  * strict mode exports no events on this page, as intended.
* Not done: validation against the MusicXML XSD (not available offline), and
  opening the file in another notation program.

**Known limitations**

* Parts:
  * one part per staff position; instruments and grand-staff grouping are
    not recognised (no `<staves>` or `<backup>`);
  * if a system has fewer staves or barlines are not aligned across staves,
    parts are padded with empty measures at the end, with a warning.
* Events are in graphical order with voice 1. This is a provisional
  sequence, not verified onsets, and polyphonic measures stay provisional
  (draft) or are omitted (strict).
* Not exported: ties, slurs, beams, stem directions, articulations,
  dynamics, lyrics, tuplet recognition or multi-measure rest bars.
* Draft mode can produce measures whose content does not match the time
  signature. They are flagged as provisional, never corrected.

**Remaining tasks:** none for 16.5.1. For the change made in 16.5.2, see
below.

## 16.5.2 — Offline notation rendering

**Renderer:** Verovio 6.4.1 (`6.4.1-949a808`), LGPL-3.0, built from the
pinned release tarball as a shared library, MusicXML input only. It runs in
process: no server, Python, Node.js or network. Installation, build, license
and resources are described in `docs/dependencies.md` (Verovio section).

**Implementation**

* `notation/score_renderer.hpp/.cpp`:
  * the `ScoreRenderer` interface;
  * `RenderOptions` (page size, scale, margins, staff and system spacing,
    adjust page height, font, input-size and page limits; validated);
  * `makeScoreRenderer`;
  * `renderPreview`: from a `MusicXmlExport` to SVG pages plus manifest,
    map and report;
  * `contentHash` (the revision).
* `notation/verovio_renderer.hpp/.cpp`:
  * the Verovio implementation, with one process-wide mutex;
  * checks that the input is well-formed with a `score-partwise` or
    `score-timewise` root (Verovio itself accepts non-XML input);
  * deterministic ids (`xmlIdSeed`);
  * reflowed layout (`breaks: auto`);
  * bounding boxes are read and then stripped from the delivered SVG.
* **MusicXML compatibility correction (exporter, narrowly scoped):**
  * 16.5.1 wrote no `<beam>` and no `<tuplet>`, so Verovio drew flags and no
    tuplet brackets;
  * the exporter now writes `<beam number="1">` for consecutive notes
    (eighth or shorter) sharing a recognised beam symbol;
  * it writes `<tuplet type="start|stop" bracket="yes">` only for runs whose
    effective durations add up exactly to normal-notes × the first type
    (otherwise only `time-modification`, with a warning);
  * rests in manual tuplets now get their `time-modification` (this was
    missing).
* **Verified compatibility:** the piano and fixture MusicXML **validate
  against the official MusicXML 4.0 XSD** (`w3c/musicxml` v4.0 with lxml,
  in a development-only virtualenv). Verovio imported them with no log
  warnings.
* **Mapping:**
  * Verovio keeps the MusicXML `id` of notes, rests and measures (read from
    its importer source, `iomusxml.cpp`, and confirmed on output), so the
    SVG id is the MusicXML id;
  * the render map links SVG id → native interpreted note/rest id, notehead
    or rest symbol id, scanned page, staff, measure and rendered page, so
    identical pitches stay distinct;
  * elements that are not found are listed as `unmapped`, never guessed.
* **Geometry:**
  * each element's bounding box comes from Verovio's `svgBoundingBoxes`
    output;
  * it is converted to the page's root viewBox units: origin top-left,
    y down, `translate` transforms resolved;
  * a note's box is its self box (notehead), without the stem.
* **Provisional state:**
  * Verovio keeps the `color` of provisional notes in the SVG; the manifest
    records `provisional_colouring_in_svg` from the actual SVG;
  * the map carries a `provisional` flag per event, and the manifest lists
    the provisional measures.
* **Artifacts:**
  * `preview_page_NNN.svg`;
  * `preview_render_manifest.json`: renderer and version, pages (id, file,
    size, viewBox), options, policy, export status, revision, status,
    warnings, provisional measures;
  * `preview_render_map.json`;
  * `preview_render_report.json`: pages, mapped notes and rests, unmapped
    ids, unsupported or omitted content, missing context, import and render
    warnings, errors.
* **Empty strict export:** status `empty`, no pages, and a warning. It is
  never reported as a rendered score.
* **CLI:**
  * `--render-preview [--musicxml=strict] [--render-scale N]
    [--render-page WxH]`;
  * it prints the export and render summaries.
* **C ABI 9 (additive):**
  * `ns_session_render_preview(session, page | -1, request, &json)` returns
    navasync.preview_render/1, and the session keeps the result;
  * `ns_session_rendered_page_count`, `ns_session_rendered_svg(n)` and
    `ns_session_rendered_json(NS_RENDER_MANIFEST | MAP | REPORT)` read it;
  * `ns_session_export_rendered_preview(..., directory)` writes all the
    files;
  * render options come from the request JSON;
  * the renderer is created per session, rendering runs outside the session
    lock, and the cache is cleared by open and close;
  * no exceptions cross the ABI; errors map to `NS_ERR_UNSUPPORTED` (no
    renderer), `NS_ERR_IO` (resources), `NS_ERR_INVALID_ARGUMENT`
    (options, page index) and `NS_ERR_STATE` (nothing rendered).
* **Dart:**
  * ABI 9 bindings;
  * `Engine.renderPreview`, `renderedPageCount`, `renderedSvg`,
    `renderedJson` and `exportRenderedPreview` (synchronous; use a worker
    isolate for large scores);
  * `models/preview.dart`: `RenderConfig` (request and validation),
    `RenderedScore` (pages, map, report, `hit()` in SVG units,
    `bySvgId`, `bySourceSymbol`), `RenderedPage`, `RenderMapEntry` and
    `RenderBox`.

**Results (actual output)**

* Fixture score:
  * single voice, treble, G major, 3/4, four measures;
  * dotted quarter, eighth, quarters, half, sixteenths, rests, ♯/♭
    accidentals, identical repeated G4s, a beamed triplet and a chord;
  * 1 page; 13 notes and 2 rests mapped with geometry, 0 unmapped.
  * Rasterised and inspected: correct clef, key, meter, dots, flags, beams,
    triplet bracket "3", chord and barlines.
* `test-scores/single_page_piano.png` (draft), from
  `navasync-cli test-scores/single_page_piano.png -o build/preview-piano
  --render-preview`:
  * 2 parts, 18 measures, 260 notes, 10 rests, 0 omitted, 36 provisional
    staff-measures;
  * render: 1 page; 260 notes and 10 rests mapped, 0 unmapped; no Verovio
    warnings; the whole CLI run takes about 1.4 s;
  * rasterised and inspected: real two-staff notation in common time with
    beams, the provisional notes coloured.
  * The visible content reflects the recognition: some treble measures are
    incomplete, and in the bass two voices are flattened into one
    provisional sequence.

**Tests**

* C++: 562/562 pass (556 before).
  * 5 renderer tests on real Verovio output:
    * option validation;
    * initialisation and missing or empty resources;
    * the first score: classes, SVG ids, geometry, identical notes,
      manifest;
    * multiple pages, scale, determinism and invalid options;
    * invalid, truncated, non-MusicXML and oversized input; empty strict
      export; draft colouring.
  * 1 C API test: options, nulls, missing resources, SVG pages and range
    errors, JSON kinds, export, cache cleared on close.
  * MusicXML tests extended for beams and tuplet brackets.
* Dart: 26/26 pure model tests pass (3 new, using a fixture made from the
  real native render); `flutter analyze` is clean.
* ASan + UBSan (`asan` preset): the renderer, exporter and preview C API tests are clean (leak detection on). It found a dangling reference in a 16.5.1 test fixture (`ChordOnlyFromAFirmSharedStem`), which is fixed; the engine code was not affected.

**Known limitations**

* Rendered pages are laid out anew: they do not match the scanned pages, and
  the source references are kept separately in the map.
* One part per staff, as in 16.5.1: a piano shows as two parts with no
  grand-staff brace, and the parts' rhythms are not synchronised.
* Notes are drawn as exported: draft measures can be incomplete or
  overfilled, and this is visible in the score; nothing is corrected.
* Beams come only from recognised beam symbols (level 1; the renderer derives
  the number of beam lines from the types). Ties, slurs, stem directions and
  articulations are not exported.
* The geometry is the element's own box (notehead for notes); stems, flags
  and accidentals are not included.
* Document export (`ns_session_export_document`) writes the MusicXML but not
  the SVG; use `ns_session_export_rendered_preview`.
* Not done: application-level display; Android and iOS builds of Verovio;
  stripping or size optimisation of `libverovio.so`.

**Remaining tasks:** none for 16.5.2. 16.5.3 (Flutter workspace) can use
`Engine.renderPreview`, `renderedSvg` and `RenderedScore`.

## 16.5.3 — Flutter digital score workspace

**Audit at the start:**

- 16.5.1 and 16.5.2 were present and working: 562/562 C++ tests (26 C API
  tests); the CLI renders real notation.
- 16.5.3 and 16.5.4 were missing.
- The working tree does **not** contain the later Step 13 context fix or the
  pipeline-audit Dart changes (no `clef_export.cpp`, no `field_status`, no
  `pipelineSteps`). Those live on other branches.

**Implementation**

* `preview/svg_scene.dart`:
  * Verovio's SVG is drawn with `dart:ui` paths; no package and no network
    are needed.
  * Handled: a minimal XML parser, all SVG path commands, translate, scale,
    rotate and matrix transforms, nested viewBox, `use`, fill and
    currentColor, Verovio's stroke rule and hidden placeholders.
  * The drawing is recorded once into a picture and replayed.
* `state/preview_controller.dart`:
  * modes Original, Recognition, Digital score and Side by side;
  * states Not generated, Generating MusicXML, Rendering, Ready, Ready with
    warnings, Outdated and Failed;
  * diagnostics: recognised, exported, rendered and omitted notes and rests,
    unresolved pitches and durations, provisional staff-measures, warnings,
    and the draft banner;
  * protection against stale results;
  * persisted settings: mode, fit, policy, render options, scope and
    automatic regeneration.
* `state/preview_ops.dart`:
  * `generatePreview` runs on worker isolates
    (`Engine.previewMusicXmlAsync`, `renderPreviewAsync`);
  * `recognitionRevision` drives outdating;
  * selection links and export.
* `ui/digital_score.dart`:
  * **Generate Digital Score** / Regenerate;
  * mode selector;
  * pane toolbar: status, rendered page navigation, zoom, fit width or page,
    Export MusicXML, Export MusicXML + SVG, settings (draft/strict, all
    pages or current page, automatic regeneration), diagnostics;
  * outdated and draft banners;
  * an explicit message when nothing can be rendered;
  * independent zoom and pan (its own `TransformationController`).
* `ui/viewer.dart`:
  * Original mode shows the page without overlays;
  * Side by side puts the recognition pane on the left and the digital score
    on the right.
* `ui/workspace.dart`: the main toolbar has the mode selector and the
  Generate Digital Score button.
* Draft is the default policy. The button is enabled as soon as one page in
  scope has Step 16 results, even with unresolved durations or contexts.

## 16.5.4 — Interactive preview and correction sync

* **Rendered → recognised:**
  * a click resolves to the render-map entry: MusicXML id, SVG id,
    interpreted note or rest id, source symbol, scanned page, staff and
    measure;
  * the app switches to the scanned page and selects the notehead or rest
    symbol;
  * the inspector, with the existing pitch and duration inspectors, shows
    its properties.
  * Identical repeated notes stay separate: they are found by box, not by
    pitch or order.
* **Recognised → rendered:** selecting a symbol highlights its rendered
  counterpart and shows its rendered page. Omitted or unmapped symbols
  highlight nothing.
* **Corrections:**
  * the existing native corrections (pitch, octave, alteration, duration,
    note type, dots, verification, clear overrides, undo and redo) are made
    on the selected symbol;
  * every one bumps the recognition revision, so the preview becomes
    Outdated; Regenerate, or the optional debounced automatic regeneration,
    redraws it;
  * the selected MusicXML id is kept when it still exists.
  * SVG and MusicXML are never edited.

**Results (actual output; engine rebuilt from this tree):**

Command:

```
build/default/tools/navasync-cli <score> -o build/preview-16.5/<name> --render-preview
```

| Score | Export | Render |
|---|---|---|
| `test-scores/low_res_violin.png` (single voice) | 91 notes, 6 rests, 25 omitted, 7 provisional | 1 page, 97 events mapped, 0 unmapped |
| `test-scores/single_page_piano.png` | 260 notes, 10 rests, 0 omitted, 36 provisional | 1 page, 270 mapped, 0 unmapped |
| `example/BachInvention5.jpg` | 0 notes, 1 rest, 328 omitted (no clef recognised in this tree) | 1 page, 1 mapped |

The violin, piano and first-score SVGs were drawn through
`svg_scene.dart`, rasterised and inspected:

- the notation is correct, with clefs, keys, meters, beams, flags, dots,
  accidentals, the tuplet bracket and chords;
- provisional notes are orange;
- no element was skipped.

**Tests:**

- C++: 562/562, including 26/26 C API tests (native code unchanged).
- Pure Dart: 52/52 in 9 files. New:
  - `svg_scene_test.dart` (6): real page, map boxes against drawn shapes,
    repeated notes, subset features, malformed input, painting;
  - `preview_controller_test.dart` (9): states, diagnostics, omissions,
    empty strict export, failures, outdating, stale-render protection,
    document change, selection, persistence.
- `flutter analyze`: clean.
- No widget or application tests were run, and the app was not launched.

**Remaining:**

- application-level verification;
- selecting non-note elements;
- synchronised scrolling in Side by side;
- Verovio's text font.

## Preview fix (empty digital score, toolbar characters)

Details: `docs/STEP_16_5_PREVIEW_FIX_REPORT.md`.

- **Empty score on `example/BachInvention5.jpg`.**
  - Cause: Step 9 recognised no clef, so every pitch was unknown and all 328
    notes were omitted.
  - The staff-start clef recovery pass was restored. Result: 304 notes
    exported, rendered and mapped; 23 omitted with reasons.
- **Characters on the toolbar.**
  - Cause: a stale tree-shaken MaterialIcons font in the release bundle.
  - The icons were replaced, the bundle rebuilt, and a guard test added
    (`test/bundle_icons_test.dart`).
- **Exporter.** Events without a staff or measure association are now
  reported as omissions instead of being skipped silently.
- **Diagnostics.**
  - new status "No renderable musical events";
  - diagnostics show the policy, recognition counts and grouped omission
    reasons; clicking an entry selects the omitted symbol;
  - "N omitted" marks in the score are optional, off in the app
    (`omission_marks`).
- **Tests:** C++ 567/567; pure Dart 59/59 in 11 files; `flutter analyze` clean.

## Continued by Step 16.6

Interactive musical editing of the digital score is tracked in
`docs/STEP_16_6_PROGRESS.md`.

- Preview requests gain `color_provisional`, so the score can be shown clean
  (black and white).
- The C ABI is now version 10. The change is additive: `ns_session_music_edit`.
