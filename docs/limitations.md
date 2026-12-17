# Known limitations

## Import (step 1)

* JPEG EXIF orientation is not applied: pixels are imported exactly as stored.
  Orientation is corrected by the deskew stage instead.
* JPEG resolution is read from the JFIF APP0 segment only (EXIF
  `XResolution` is ignored); PNG resolution requires a `pHYs` chunk.
* Images are normalised to 8-bit; 16-bit precision is not kept.
* Multi-page TIFF files are decoded completely when opened (PDF pages are
  rendered lazily).
* Encrypted PDFs need `ImportOptions::pdf_password`; PDFs using unsupported
  security handlers return `kUnsupportedFormat`.
* PDF forms (XFA) and JavaScript are not supported (PDFium is built without
  V8/XFA).
* The bootstrap script maps Linux and macOS hosts only; Windows and mobile
  builds must point `PDFium_DIR`/`OpenCV_DIR` at the matching packages.

## Preprocessing (step 2)

* Median filtering removes 1-pixel-thick lines; it is opt-in only.
* Local methods (adaptive, Sauvola) hollow out filled shapes wider than the
  window (large noteheads, beams, titles at low resolution). The automatic
  window is 1/40 of the shorter image side (≈ 63 px at 300 dpi A4), which is
  sized for typical staff spacing at 300 dpi; set `window_size` explicitly
  for other resolutions.
* Percentile contrast stretching assumes at least ~0.5 % of the page is ink.
  Nearly empty pages fall back to the blank-page guard or to Otsu on paper
  texture.
* Bleed-through from the reverse side of thin paper is not compensated.

## Deskewing (step 3)

* Skew is searched within ±10° by default (`max_skew_deg`, up to 45°).
  Larger rotations that are not quarter turns are not recovered; an estimate
  at the search limit produces a warning.
* A single global angle is estimated: pages with differently skewed regions
  (book curvature, two scanned halves) or non-linear warping (photographs)
  are not dewarped.
* The 180° decision relies on music layout (clefs/key/time signatures at the
  left of staves). Pages without them (e.g. continuation staves without
  clefs, unusual layouts, tablature) may be reported as uncertain; the page
  is then assumed upright and a warning is returned.
* Pages with tables or ruled text can produce line evidence and will be
  deskewed according to those lines.
* Interpolated rotation slightly rounds stroke edges; thin lines are kept
  continuous by the gap bridge, but ink area can change by a few percent.

## Staff detection (step 4)

* Only five-line staves are detected. Percussion (1-line), tablature
  (6-line) and early-music (4-line) staves are ignored.
* Five long, equally spaced lines that are not a staff (ruled tables, form
  fields) are indistinguishable from a staff and will be detected.
* Staves shorter than 5 interlines (tiny ossia fragments, incipits) are
  ignored by default (`min_staff_length_interlines`).
* Heavily curved lines (photographs, book gutters) are followed only within
  ±0.3 interline per half-interline step; strong warping needs dewarping
  first.
* Staff sizes are taken from run-length peaks; a staff size present only
  once on a crowded page may be missed (set `min_interline`/`max_interline`
  to override the peaks).
* System grouping only recognises staves joined by a continuous system
  barline at their start; braces/brackets alone are not used.

## Staff line removal (step 5)

* Removal is decided column by column from vertical run lengths. In the
  default, conservative mode a symbol touching a line from one side
  (a notehead or rest sitting in a space, a stem ending on a line) keeps a
  short line stub as wide as the symbol; on the synthetic test pages 2–5 % of
  the pure staff pixels remain this way (line thickness 1–4 px), while
  ≥ 99.6 % of the symbol pixels are kept. `trim_one_sided_contacts` (CLI
  `--trim-contacts`) raises removal to ≈ 98–98.7 % but shaves the symbol
  pixels that overlap the line rows (filled noteheads 97.8–99.5 % kept,
  barlines 95.5–98.9 %).
* A thick symbol stroke lying exactly on a line and no thicker than the line
  (e.g. part of a horizontal hairpin or a tie tangent to the line) is
  indistinguishable from the line and is removed with it.
* Crossing reconstruction only handles thin strokes that cross the whole
  line within ≈ 2·t + 2 columns; nearly horizontal slurs and ties that run
  along a line are removed where they overlap it.
* Removal uses the line model from staff detection: if a line was
  interpolated far from its real position (large gaps, strong curvature),
  pixels outside the band yc ± (t/2 + 1.5) are left in place.
* Ledger lines are treated as symbols (they are not part of the staff
  model) and are always kept.

## Pipeline, artifacts and CLI (step 5)

* Pages are processed sequentially; there is no internal multi-threading
  yet (≈ 0.2–0.4 s per A4 page at 200–300 dpi on one core).
* Staff geometry is reported in deskewed coordinates; consumers map back to
  the original page with `deskew.transform.inverse`.
* The JSON format (`navasync.page/1`) is versioned but not yet frozen; there
  is no JSON reader in the engine.
* The CLI keeps processing remaining pages when one page fails and exits
  with code 3; the summary then lists only successful pages.

## Notehead detection (step 6)

* Only common-notation oval heads are recognised; slash, cross, diamond,
  shape-note and percussion heads are not.
* Filled heads must have a stem (`notehead.require_stem_for_filled`); in
  stemless notation (chant, some modern scores) disable this parameter.
* Cue and grace notes are smaller than the page's reference head and are
  rejected by the size-consistency check.
* At ≤ 12 px per interline, recall and precision drop (≈ 0.92–0.97 on the
  synthetic tuning pages at 11 px): heads merge with ledger lines and
  beams, and stacked flags or "4/4" time-signature digits can form
  head-like blobs at a stem.
* Time-signature digits with a closed counter (4, 6, 8, 9, 0) and stems can
  be confused with half notes; time signatures are recognised in a later
  phase.
* Hollow heads whose ring is broken by more than ≈ 0.2 interline (very
  light scans) lose their hole and are reported as filled or rejected.
* A hollow head without a visible stem is classified `whole` only if it is
  wider than ≈ 1.3 × its height; narrower ones are `hollow` (ambiguous).
* Staff step is reported for the nearest staff; heads between two staves of
  a grand staff are assigned to the nearer one.
* All quality numbers come from procedurally drawn synthetic pages; real
  engraved and scanned scores have not been evaluated yet.

## Stem detection (step 7)

* Stems are only found for detected noteheads; a missed head means a missed
  stem (and vice versa a false head can gain a stem, e.g. flag lumps at
  ≤ 12 px per interline).
* Stems inclined by more than ≈ 7° (`stem.max_slant`), curved stems and
  interruptions longer than ≈ 0.35 interline are not recognised.
* A barline is only told apart from a stem by the absence of a notehead at
  one of its ends; a head touching a barline can make the barline a stem.
* The head end is the centre of the end head; the free end is where the
  stem's ink column ends, so a stem touching another symbol vertically
  (lyrics, a dynamic, an adjacent staff) can be traced too far.
* Cross-staff stems (heads on two staves) are reported with the staff of
  their end head.

## Beam and flag detection (step 8)

* Beams and flags are only searched at detected stems: a beam over a missed
  stem loses that link, a beam without any detected stem is rejected.
* Beams thinner than 0.3 interline (some fonts, light scans) are removed by
  the opening; two beam levels merged into one thick band (gap filled by
  the scan) are rejected as "thicker than the page's beams" instead of
  being split.
* Curved (feathered) beams, beams crossing between staves and beams
  interrupted by more than 0.6 interline are not handled.
* Flags are expected on the right of the stem (standard engraving); flags
  on stems without a known direction are not searched.
* At ≤ 11 px per interline flag recall/precision drop to ≈ 0.6–0.9 on the
  synthetic pages: flag strokes merge, and thick flag parts can be taken as
  partial beams.

## Clef recognition (step 9)

* Only the classical G, F and C glyph families are recognised. Percussion
  and tablature clefs, octave-transposing clefs (the small 8 above/below is
  not examined: an "8va bassa" treble clef is reported as treble) and
  modern/handwritten clef designs are not.
* The features were designed on procedurally drawn glyphs; the reference
  height ratio of the G clef (61 %) and the dot test of the F clef must be
  validated on real engraving fonts and scans.
* A clef touching other symbols (a barline, a key signature, a brace) forms
  one component with them and is usually rejected.
* At ≤ 11 px per interline clef recall drops (≈ 0.77 on one synthetic
  style).
* The phase-1 sample generator (`navasync-make-sample`, used for the CLI
  demo) draws a simplified clef stand-in (a circle crossed by a vertical
  line), not a G-clef shape. It is not recognised: the demo reports
  "no clef found" for every staff, and the circle is detected as a notehead.
  The phase-2 generator (`tests/support/labeled_score.*`) draws proper
  G/F/C clef shapes.
* Noteheads inside a recognised clef are removed; a real notehead written
  inside a clef's bounding box (rare) would be lost.

## Rest recognition (step 10)

* Only the conventional glyphs are recognised: whole/half rectangles,
  the zigzag quarter rest and flagged rests with a straight spine leaning
  left. Older "reversed eighth" quarter rests, multi-measure rests (H-bars,
  church rests) and rests drawn with heavy curves are not.
* 64th and shorter rests are kept as `unknown`; the hook count of 32nd
  rests at ≤ 12 px per interline relies partly on the glyph height.
* A whole/half rest touching a note, a barline or another symbol is one
  component with it and is missed; a whole or half rest on a ledger line far
  from the staff (> 4 interlines) is not searched.
* Rests are not yet related to voices or measures (no rhythm semantics).

## Barline and measure detection (step 12)

* **Brace-merged system starts.** A system-start barline is missed when
  staff detection places the staff start on the brace. This happens on the
  Bach page's last system, at the bottom edge of the photograph. The system
  start is then inferred, and shown as inferred.
* **Stems mistaken for barlines.** A stem can be taken for a single barline
  when all of these hold:
  * the notehead stage missed its open head;
  * staff removal broke that head;
  * the stem reaches both outer staff lines.

  This is 2–3 of about 265 barlines on the synthetic evaluation. Such
  barlines carry no special flag. Delete them in correction mode.
* **Staff detection on noisy, tilted scans.** Staves are sometimes found
  much shorter than they are. The barline stage extends them along the
  inked lines, but symbols far beyond the detected end can still be left
  out of the measure regions.
* **Not recognised:**
  * barlines drawn only between staves (Mensurstrich);
  * dashed and invisible barlines;
  * volta brackets;
  * multi-measure rests;
  * printed measure numbers (`displayed_number` stays null).
* **Repeat dots** are searched only on the 2nd and 3rd spaces of 5-line
  staves.
* **Measures are structural, not rhythmic.** There is no time signature or
  duration check (`rhythm_complete` is null). "Possible pickup" is a width
  heuristic on the first measure of the first page.
* **Uncertain grouping.** When the staves of a system disagree, measures are
  reconstructed per staff and the grouping is marked uncertain. On
  synthetic pages that draw barlines staff by staff, deleting the barline of
  one staff therefore splits the system's measures per staff rather than
  merging them.
* **Repeat signs** are classified, but no repeat or playback structure is
  built from them.

## Phase-2 evaluation

* All measured numbers (docs/evaluation.md) come from synthetic pages drawn
  by the project's own generator. They show the algorithms work on their
  design domain; they are **not** an estimate of accuracy on real engraved
  or scanned scores, which has not been measured (no licensed real-score
  dataset is included).
* One evaluated page in 72 was turned upside down by the phase-1
  orientation check (confidence 0.63), which makes every symbol on it wrong.

## Durations (step 16)

* Some noteheads and rests are missed by steps 6 and 10. Their dots then
  have no anchor, and measures look incomplete.
* There is no voice reconstruction. Measures with simultaneous events, or
  overfilled with stems in both directions, get no total
  (`not_sequential`).
* Tuplets, ties, grace notes and tremolos are not recognised. Tuplet ratios
  can only be set by hand.
* Multi-measure rests can only be set by hand.
* The duration GUI (overlays, inspector, corrections, pipeline tile) has
  not been verified at application level.

## Digital score preview (step 16.5)

* The MusicXML has one part per staff position. Instruments and grand
  staves are not recognised, notes are in graphical order in one voice, and
  polyphonic measures are provisional (draft) or omitted (strict).
* Rendered pages (Verovio) are a new layout. They do not correspond to the
  scanned pages.
* Draft scores show the recognition gaps as they are: incomplete or
  overfilled measures, coloured provisional notes.
* Not exported or rendered from recognition: ties, slurs, stem directions,
  articulations, dynamics. Only level-1 beam groups are exported.
* The note geometry in the render map is the notehead box.
* Verovio is LGPL-3.0 and dynamically linked. iOS distribution needs a
  dynamic framework. Android and iOS builds have not been tried.
* Application level (16.5.3–16.5.4): implemented, and the logic is
  unit-tested in pure Dart. It has not been verified in the running
  application.
* **Missing notes.** A digital score shows only notes whose pitch and
  duration were recognised. Notes without a clef context (Step 9) or without
  a duration (Step 16) are omitted and listed in the diagnostics.
  * On `example/BachInvention5.jpg`, 23 of 327 notes are omitted.
  * The treble key is read as −1 instead of −3 (touching flats, Step 11), so
    treble A♭ and E♭ render as A and E until K1 is corrected.
  * 8 of 12 staff-start clefs are still not read there.
* **Selection** maps notes and rests through the render map (notehead or
  rest box). Clefs, keys, meters and barlines in the digital score are not
  selectable. Omitted events have no rendered counterpart.
* **Side by side** gives each pane its own zoom and pan. Selecting a symbol
  shows its rendered counterpart; scrolling is not synchronised.
* **Text** in the SVG (labels, tuplet numbers) is drawn with the platform
  serif font, not Verovio's text font.
* **Rendering** runs on a worker isolate. The SVG is turned into a display
  list on the UI isolate, once per rendered page.

## Musical editing (step 16.6)

- **Not verified in the running application.** The graphical interactions
  (drag, rectangle selection, ghost notes, context menu, shortcuts) were
  implemented and statically analysed, and their logic is covered by pure
  Dart tests. They have not been exercised in the running application,
  because launching it and widget tests were out of scope.
- **Inserting with an unknown clef.** Inserting by staff position needs a
  known clef; otherwise the engine refuses and asks for an explicit pitch.
- **Context accidentals.** These need a known key, or an earlier note of the
  same step in the measure; otherwise the engine asks for an explicit
  accidental.
- **Ordering.** Inserted events are ordered by a provisional graphical x
  (midpoints between neighbours). Rhythmic placement is not recomputed, and
  measures are never fixed automatically.
- **Out of scope** (Step 17 and later): chords, voices, horizontal (rhythmic)
  dragging, and cross-staff moves.
- **No image evidence.** Inserted events have no evidence on the scanned page
  and are not drawn in the page overlay.
- **Pages and atomicity.** Edits apply to the current scanned page.
  Selections that span several scanned pages are not edited atomically
  across pages.
- **Clean score.** It hides the editing colours and the provisional
  colouring. Colours are never written to exported files except the optional
  provisional colour of draft exports.

## Musical clipboard and score layout (step 16.7)

- **Not verified in the running application.** The graphical clipboard and
  layout interactions have not been exercised in the running application:
  the paste marker, the destination click, the context menus, the shortcuts
  and the Score Layout panel. Their engine operations are covered by C++ and
  C API tests and their Dart logic by pure tests.
- **No onsets or voices.** Pasted events are ordered within their measure.
  Overfilled measures, which may be polyphonic conflicts, are reported and
  not repaired. Voices belong to Step 17.
- **Destinations must exist.** A passage over several measures or staves
  needs the same number of following measures and lower staves at the
  destination; otherwise it is refused.
- **Wide measures.** When a fixed number of measures per system does not fit,
  the layout page is widened by up to 2×. Beyond that, the request is
  reported as not achieved.
- **In-memory clipboard.** The clipboard is not saved and is separate from the
  system clipboard.

## Score annotations (step 16.8)

- The implemented annotation path has static analysis and existing native layout regression results, but no graphical or hardware verification. The new pure Dart annotation tests were added but could not be run in this sandbox because the Flutter SDK cache is read only.
- Multi-selection move and delete and sampled partial erasing are implemented but have not been graphically verified. Resizing applies to one selected annotation at a time.
- Stylus pressure is sampled where supplied by Flutter. Apple Pencil and Android stylus behavior, the finger panning toggle and palm rejection are unverified on hardware. There is no custom palm rejection.
- Digital annotations export to separate SVG files; imported pages export to PNG. There is no PDF export writer. SVG and PNG annotation artifacts still need visual inspection.
- A digital page anchor tied to a removed rendered page remains unresolved. Note and measure anchors depend on the renderer source mapping being present. There is no automatic transfer between original and digital score views.

## Inserted staff lines (step 16.9)

- **Not verified in the running application.** The dialog, the menus,
  touch use, rendering, scrolling and zoom have not been checked. The engine
  is covered by C++ and C API tests, and the Dart logic by pure tests.
- **On a scanned page with musical data.** An inserted line belongs to a page
  where Step 16 has completed. "Beginning" and "end" mean the first and last
  such page.
- **Digital score only.** Inserted lines are not drawn on the scanned image.
  Their measures have a fixed virtual width.
- **Context.** Clef, key and time are inherited only when the preceding line
  has the same number of staves. Otherwise, explicit values are copied from
  the following line. When they are unknown, the user chooses them.
- **Page anchors.** Annotations anchored to a digital page number may move to
  another rendered page. Measure and note anchors stay attached.
- **No PDF export.** The project has no PDF export pipeline.
- **Digital pages.** The digital score has its own pagination, derived from
  the music. In Digital score mode, the page controls and the Pages panel
  navigate it. The pages are shown one at a time, without continuous
  scrolling.

## Chords and polyphony (Step 17)

- **No accuracy figures.** There is no labelled dataset of real chords or
  polyphonic scans. The tests use synthetic pages and hand-built graphs, so
  no recognition accuracy is claimed.
- **Voice heuristics.** Voices come from stem direction, beams, rests,
  vertical alignment and overlaps. Crossed voices with stems in the
  "wrong" direction, and voices that start mid-measure without a rest, can
  be assigned wrongly. Those cases are flagged as uncertain where possible
  and are corrected with Move to Voice.
- **Ties are not recognised**, so a held note crossing a barline is two notes.
- **Accidentals across voices** are carried in MusicXML output order (voice
  by voice), not in strict time order.
- **Context changes inside a measure** (clef, key) apply to the voice they
  are written in.
- **Playback** is prepared only: events carry onsets and durations, but
  there is no audio engine.
- **No PDF export** (unchanged).
