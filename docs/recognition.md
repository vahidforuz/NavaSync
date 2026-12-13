# Symbol recognition (phase 2)

Phase 2 turns the staff-free page produced by phase 1 into structured musical
symbols. Every recogniser is classical computer vision (no machine-learning
runtime), works in units of the local staff interline `d` (so staff sizes and
resolutions are handled alike) and only reads its inputs.

```text
PageResult (phase 1)
   └─ recognitionInput(page): deskewed binary (staff lines present),
      staff-removed image, staff-line mask, staves, deskew transform
SymbolRecognizer::recognize(input)
   1. noteheads       NoteheadDetector
   2. stems           StemDetector (needs noteheads); hollow heads with a
                      stem become half notes
   3. beams_flags     BeamFlagDetector (needs stems)
   4. clefs           ClefRecognizer (uses noteheads/stems when available);
                      noteheads inside recognised clefs are removed
   5. rests           RestRecognizer (ignores ink already recognised)
   → SymbolGraph: MusicalSymbol list + SymbolRelationship list
     (deskewed and original-page coordinates)
```

## Shared symbol model (`models/symbol.hpp`)

* `SymbolType` (notehead, stem, beam, flag, clef, rest; accidental, barline,
  key/time signature and ledger line are reserved for later phases) and
  `RecognitionStatus` (recognized / ambiguous / unresolved) have stable
  integer values for the future C ABI.
* `SymbolId` = type + 1-based index assigned in reading order (staff, x, y);
  serialised as `N12`, `S3`, `B4`, `F2`, `C1`, `R5`. Ids are unique and stable
  within one recognition result of a page.
* `MusicalSymbol`: id, type, stable `subtype` label, page and staff index,
  bounding box and centre in deskewed coordinates **and** in original-page
  coordinates (`original_bounds`/`original_center`, mapped through the
  inverse deskew transform), confidence, `alternatives` (other labels with
  their scores), numeric `attributes` (kind-specific measurements such as
  `staff_step`) and provenance for manual correction (see
  [correction.md](correction.md)): `origin` (`automatic` or `manual`),
  `user_edited` (changed by a user) and `verified`. Manual symbols have no
  recognition confidence; it is serialised as `null`.
* `SymbolRelationship`: directed `from → to` with a kind
  (`notehead_stem`, `beam_stem`, `flag_stem`), a confidence and an
  `ambiguous` flag; competing candidate relationships are all kept.
* `SymbolGraph`: symbols + relationships with lookup, removal (drops the
  symbol's relationships, for consolidation and future editing), coordinate
  mapping and a consistency check.

Recognisers keep their own typed results (`Notehead`, ... with every
examined candidate and its rejection reason); the graph is the
recogniser-independent view consumed by later stages and serialised to JSON.

## Notehead detection (step 6)

```text
NoteheadDetector::detect(input)
  0. working image: staff removal re-run with one-sided contacts trimmed
     (heads in a space touch both lines; the kept line stubs would distort
     them), then healStaffGaps(): removed line pixels with symbol ink
     directly above and below are restored (heads cut by a line)
  per staff, in a region extending max_staff_distance interlines around it:
  1. hole filling: interior holes of 0.03–0.9 d² (≤ 1.4 d × 1.1 d), searched
     after a 0.2 d closing so that rings broken by thin gaps still close;
     hollow heads become solid blobs, the hole pixels are remembered
  2. elliptical opening, diameter 0.55 d: keeps solid blobs, removes stems,
     ledger lines, flags, slurs, accidental strokes and beams ≤ 0.55 d thick
  3. connected components: head-sized → single candidates; larger →
     clusters (chords, seconds, heads touching other symbols)
  4. template = best confident single filled head of the staff (adapts to
     the engraving), fallback a tilted ellipse
  5. cluster splitting by greedy template matching: a placement must fit the
     cluster (≥ 86 % coverage of the original cluster) and explain mostly
     new ink (≥ 55 % of the remaining pixels); among those, the placement
     maximising head coverage minus ink in a 2-pixel ring around the head
     wins (so the match sits on a head, not in the middle of a union). A
     match touching unexplained cluster ink along > 30 % of its outline is
     part of a larger shape (clef, accidental) and is rejected
  6. per candidate: width/height (d), aspect, moment-ellipse fit, convexity,
     box fill (rectangles = rests), hole fraction, hole shape (convex-hull
     ellipse fit, centring), stem evidence (a ≥ 1.5 d vertical run at the left
     or right edge), staff association and continuous staff step
  page level:
  7. size consistency: median size of confident single filled heads is the
     page reference; heads outside ±15 % (whole notes up to +68 % wide) are
     rejected (digits, clef parts, cue/grace notes)
  8. duplicate suppression (IoU > 0.3 or centres < 0.35 d), ids N1… in
     reading order
```

Classification:

* filled vs hollow from the hole fraction (≤ 0.04 filled, ≥ 0.12 hollow,
  linear in between, ambiguous if the margin < 0.2);
* hollow: stem evidence → `half`; no stem and width/height ≥ 1.3 → `whole`
  (scores 0.55–0.95 from the aspect); otherwise `hollow` (ambiguous). Both
  alternatives are reported with their scores;
* confidence = geometric mean of size (bell curves around 1.3 d × 0.95 d),
  shape (ellipse fit, convexity), staff-position regularity (centre on a
  line or space) and type certainty.

Rejections, each reported as a candidate with its reason: size and aspect
limits, not elliptical / not convex, rectangular, part of a longer stroke
(ink on both sides over most of the height: beam fragments), long vertical
strokes at both edges of a hollow blob (sharps, naturals), irregular or
off-centre hole, weak hole, narrow hollow blob without stem (closed counters
of digits), filled blob without stem (dots, closed digits, clef balls), text
(glyphs within 0.3 d on both sides, or a stemless hollow blob beside a
letter-sized glyph), far from every staff, low confidence, duplicate.

`Notehead` carries id, page, staff, bounds, centre, `staff_step` (geometry
only; pitch is computed in a later phase), type, confidence, status,
alternatives, hole fraction, stem evidence and whether it came from a
cluster.

## Stem detection (step 7)

```text
StemDetector::detect(input, noteheads)
  working image: staff-removed page with healed line gaps
  1. two views of thin vertical strokes, each reduced to horizontal runs
     ≤ 0.3 d and closed vertically over gaps ≤ 0.35 d:
       a) the page opened with a vertical line of 1.0 d — keeps the stem
          column through flags, beams and heads (their columns are short)
       b) the page itself — keeps inclined stems (their columns are short)
  2. components ≥ 1.0 d tall with mean width ≤ 0.3 d → least-squares centre
     line x = a + b·y (slant b, residual)
  3. tracing: each stroke is followed along its centre line (±1 px) through
     beams, heads, flags and interruptions ≤ 0.35 d, up to 12 d; strokes on the
     same line are merged (counting bridged gaps)
  4. association: a notehead is attached when the line passes along its left
     or right edge (≤ 0.15 d outside the box, not through its middle) at its
     centre row, within the traced extent; contact score from the gap
  5. direction: heads at the bottom end → up, at the top end → down; heads at
     both ends → the end whose head has the stem on the conventional side
     (up stems right of their heads, down stems left); otherwise unknown
  6. rejections: no notehead (and "barline" when the stroke spans a staff
     from top to bottom line), heads only along the stroke, no free end,
     too short (< 1.8 d head centre → free end) or too long, inclined
     (|slant| > 0.12), curved, only confident whole notes attached
  7. page checks: stems much wider than the page's median stem (flag
     outlines) are rejected; competing stems on one column or terminated by
     the same head keep the one on the conventional side, then the more
     confident
```

A stem runs from the centre of its end head (`head_end`) to its free end
(`free_end`: under the outer beam or at the flag tip). Its confidence is the
geometric mean of head contact (× head confidence), straightness,
verticality, thinness, length, direction certainty and side convention.
Chords share one stem: every head along it is associated, the end head first.
Two voices sharing one stroke (an up-stem note and a down-stem note with heads
at the two ends) give a stem of unknown direction with status `ambiguous`; its
associations, and associations of heads attached to two stems, are marked
`ambiguous` (competing associations split the contact confidence).

After the stage, `applyStemEvidence()` turns hollow heads (`hollow`, `whole`)
with a stem into half notes (`stem.retype_stemmed_hollow_heads`); the old
label is kept as an alternative. The notehead stage's own stem evidence (a
long vertical run at the head edge) tolerates gaps of 0.3 d and slight
inclination.

Graph: stems are `MusicalSymbol`s of type `stem` (subtype up/down/unknown,
attributes `length_interlines`, `width_px`, `slant`, `head_end_x/y`,
`free_end_x/y`, `gaps`, `noteheads`); associations are `notehead_stem`
relationships (notehead → stem). Overlay `07_stems.png`: stems as centre
lines (green up, blue down, orange ambiguous) with id and confidence, links
to their heads, rejected candidates in grey.

## Beam and flag detection (step 8)

```text
BeamFlagDetector::detect(input, noteheads, stems)
  beams
  1. opening of the healed staff-free page with a disk of 0.3 d: removes
     stems, staff/ledger line remnants, slurs, thin flags and text; beams
     (≈ 0.5 d) survive; components mostly inside detected noteheads skipped
  2. each component is split into bands: column runs linked to the
     overlapping run of the previous column; where two beam levels touch
     (white gap closed at small sizes) the run is split between the tracks
  3. collinear bands with gaps ≤ 0.6 d are joined (interrupted beams); each
     band is fitted with a centre line (slope, thickness, thickness
     variation, residual)
  4. stems attach where the beam crosses them near their free end (depth ≤
     3.5 d, nearer the free end than the heads, ±0.35 d beyond the ends)
  5. accepted: thickness 0.3–0.85 d, length ≥ 0.7 d, |slope| ≤ 0.6, straight
     band with parallel edges, ≥ 2 stems (full beam) or 1 stem at one end and
     ≤ 1.8 d long (partial beam / hook, stricter thickness regularity);
     page check: segments thicker than 1.6× the median beam are rejected
  6. level per stem: beams ordered by depth from the free end (1 = outer);
     the beam's level is the majority over its stems (disagreement or two
     beams at the same depth → ambiguous); groups = stems joined by beams
     (union-find), with their beams per level
  flags (stems without beams, known direction)
  7. residual = page without stems (± 1 px) and notehead boxes; components
     touching the 2-pixel strip right of the stem between its free end and
     0.6 d before the heads (≤ 5 d), within 1.6 d to the right
  8. must start ≤ 0.6 d from the free end and be ≥ 0.5 d wide; the count is
     the median number of strokes crossing vertical scan lines 0.2/0.3/0.4 d
     right of the stem (close to the stem every flag crosses once), checked
     against the count implied by the flag group's extent along the stem
     (disagreement → ambiguous, the other count as alternative)
```

Confidence: beams from thickness (bell around 0.5 d), straightness,
regularity, support (full/partial) and overhang beyond the outer stems;
flags from tip contact, width, count agreement and the end head being
filled. Graph: beams (`full`/`partial`, attributes `level`, `group`,
`slope`, `thickness_px`, end points), flags (`single`, `double`, `triple`,
`quadruple`; attributes `count`, `stem_up`), relationships `beam_stem`
(with level) and `flag_stem`. The report lists groups with their stems and
beams per level. Overlay `08_beams_flags.png`: beams coloured by level
(dashed = partial), flags with count, groups boxed, rejected beam
candidates grey.

## Clef recognition (step 9)

```text
ClefRecognizer::recognize(input, noteheads, stems)
  1. components of the healed staff-free page; seeds: parts ≥ 2.2 d tall
     (clef changes are ≈ 0.75 size), ≤ 10 d tall and ≤ 4 d wide, within 3 d
     of a staff; largest first
  2. grouping: tall neighbours ≤ 0.45 d apart overlapping vertically (the
     two bars and the arcs of a C clef), then small pieces inside or ≤ 0.9 d
     right of the group (the dots of an F clef)
  3. a group containing a recognised stem is a note, not a clef
  4. scale-free features: height and width (interlines), holes, a thick bar
     along the left edge (rows whose leftmost run is ≥ 0.28 d), top/bottom
     mirror symmetry, a pair of dots one interline apart on the right, and
     the extent above/below the staff
  5. shape scores (geometric mean of supporting features × the gate of the
     defining feature): G = height 5–8.5 d (holes, no bar, extends beyond
     the staff); F = two dots (height 2.4–4.4 d, no bar, asymmetric);
     C = thick bar × symmetry (height 2.9–4.6 d); best < 0.45 → rejected
  6. reference point: G at 61 % of the glyph height (refined by a spiral hole
     within 0.5 d), F midway between the dots, C at the axis of symmetry;
     converted to a staff step and snapped to the nearest line (rejected if
     > 0.75 step off a line)
  7. type = shape + line: G on step 6 treble, F on step 2 bass, C on step 4
     alto, C on step 2 tenor. Other combinations (French violin, baritone,
     sub-bass, soprano, mezzo-soprano clefs) are kept with type `unknown`,
     status `unresolved` and their name as alternative
  8. per staff in x order: the first clef is the initial clef, later ones are
     clef changes; `small` when < 88 % of the full glyph height
  9. recovery pass for staves with no clef within 8 d of their start: the
     binary page with the staff lines cut (vertical runs no taller than a
     line plus blur on each line, restored where ink continues above and
     below) and vertical runs > 8.5 d (system barlines, braces) removed;
     seeds and groups are restricted to those staff starts. In this pass
     only, dot pieces may be up to 1 d tall (a dot touching a line keeps a
     remnant), and a lone F-clef dot places the reference line half an
     interline above or below it (side nearest the body estimate)
```

`recognized_clefs.json` (`navasync.clefs/1`) lists the clefs and every
examined candidate with its features, scores and rejection reason.

Confidence = shape score × line-snapping quality × reference-point quality;
`ambiguous` when the second shape scores within 0.15. Alternatives list the
other shapes on the same reference line. Staff association: the staff
nearest to the glyph; the reference line is reported as a step (6 = second
line from the bottom) and as `reference_line` 1–5 counted from the bottom.
Noteheads lying inside a recognised clef (clef parts taken for heads) are
removed with the stems, beams and flags that only depended on them; the
report counts them. Each staff without a clef gets a warning.

Graph: clefs (`treble`, `bass`, `alto`, `tenor`, `unknown`; attributes
`shape` 0 G / 1 F / 2 C, `reference_step`, `reference_line`,
`measured_step`, `small`, `change`). Overlay `09_clefs.png`: clef boxes with
type, reference line mark, confidence and change flag; unsupported clefs
orange with their alternative name.

**Glyphs and licences.** No font, glyph image or template is used: clefs
are recognised from geometric features computed on the page, and the test
glyphs are drawn procedurally by `tests/support/labeled_score.cpp`
(project code). No SMuFL/Bravura, Audiveris or other third-party glyph data
is included.

## Rest recognition (step 10)

```text
RestRecognizer::recognize(input, occupied boxes)
  whole / half rests
    1. healed staff-free page opened with a 1 × 0.2 d and a 0.5 d × 1
       rectangle (drops ledger lines, stems, thin strokes)
    2. blobs 0.7–1.8 d wide, 0.28–0.75 d tall, fill ≥ 0.85, that are (nearly)
       their whole component (bars cut out of digits, naturals or letters
       are not rests; a ledger line may extend the component sideways)
    3. line contact: distance of the upper edge to the underside of every
       staff/ledger line position, and of the lower edge to the top of it;
       neither ≤ 0.2 d → "not touching a line"
    4. upper edge hangs from a line → whole rest, lower edge sits on a line
       → half rest; `line_step` = that line; ambiguous when both contacts
       are within 0.15 d of each other (the other type is the alternative)
  quarter and flagged rests (components 1.6–5.2 d tall, 0.4–1.7 d wide,
  ≤ 1.5 d from a staff, not overlapping recognised symbols)
    5. features: zigzag turns of the row-centre line (hysteresis 0.2 d),
       enclosed holes, fraction of rows with two ink runs, straightness and
       slope of the right edge (least-squares fit), hooks = runs of rows
       with ink ≥ 0.35 d left of that edge, and the hook count implied by
       the height (≈ height − 1.3 d)
    6. quarter = zigzag (≥ 2 turns) × no hole × single stroke × size;
       flagged = straight spine leaning ≈ 1/4 to the left × hooks ×
       agreement of the two hook counts
    7. flagged rests: 1, 2, 3 hooks → eighth, 16th, 32nd; 4+ hooks are kept
       as `unknown` / unresolved (64th and shorter are not supported);
       ambiguous when the hook counts disagree or the two shape scores are
       within 0.15
```

Ink already recognised as noteheads, stems, beams, flags or clefs
(boxes, ≥ 30 % overlap) is skipped, so the stage runs after the others.
Graph: rests with subtype `whole`, `half`, `quarter`, `eighth`,
`sixteenth`, `thirty_second` or `unknown`; attributes `staff_step`,
`line_step` (whole/half) and `hooks` (flagged). Overlay `10_rests.png`.

Notehead clean-up added in this step (after stem detection): hollow heads
without a stem that sit on a rejected stroke extending only 0.4–1.5 d beyond
the outermost of them on both sides (the closed part of a digit "4" in a
time signature) are removed (`noteheads_removed_on_strokes` in the report).
The clef recogniser additionally requires a G clef to rise above the top
staff line (half-note chords with ledger lines were taken for G clefs).

## Accidental recognition (step 11)

Sources: `recognition/accidental/accidental_recognition.{hpp,cpp}` (recogniser,
classifier, association) and `accidental_export.cpp` (JSON, overlay,
warnings). The algorithms were written for NavaSync. Audiveris (AGPL-3.0) was
consulted only as a description of the problem, and no code, templates or
parameters were taken from it.

```text
AccidentalRecognizer::recognize(input, noteheads, stems, clefs, occupied boxes)
  images
    1. staff-free page healed across the removed lines, plus a "repaired"
       copy: within each staff line's band, thin vertically isolated runs
       left by staff removal (≤ 1.6 × line thickness) are cut, so that
       neighbouring key-signature glyphs do not merge
    2. ink of recognised symbols removed (stems, beams, flags, clefs, rests,
       noteheads). Exception: "suspect" noteheads (no stem, or a stem
       shorter than 2.6 d shared with no other head) stay, because the bowl
       of a flat or the box of a natural is often taken for a head.
  candidates (per connected component near a staff, ≤ 4 d away)
    3. size gate 0.6–4.0 d tall, 0.3–2.4 d wide; components touching the
       clef zone (< 3 d after the staff start), hanging from a stem's free
       end (flag remnants) or covered by occupied boxes are rejected
    4. fragments split by staff removal are grouped (a sorted sweep over x,
       merged when they overlap horizontally and are vertically close)
    5. accidentals touching noteheads: components that are oversized or
       contain a notehead centre are opened with a 0.62 d × 0.45 d ellipse.
       Opened blobs at least 0.95 d wide (heads) are dilated and subtracted,
       and the remainder becomes new candidates
       (`source: split_from_noteheads`, accepted only at score ≥ 0.6)
    6. stubs of staff/ledger lines on the left and right of a glyph (single
       thin runs centred on a line position, ≤ 0.5 d per side) are trimmed;
       both the trimmed and untrimmed glyph are classified and the better
       one is kept
  classification (local interline d)
    7. structural features: vertical strokes (count, length, slant),
       thick horizontal/slanted bars, stroke crossings, X-shaped diagonals,
       the bowl of a flat (ink below the middle on the right, upper right
       empty), corner emptiness (top right / bottom left), symmetry, ink
       runs in the lower rows (two bowls → double flat), density, aspect
    8. per-class gates (multiplicative, e.g. a sharp needs both opposite
       corners filled, a natural one of them empty, a flat an empty upper
       right) times soft evidence (geometric mean)
    9. template matching against prototypes drawn procedurally (two stroke
       weights per class): the glyph is resized to the prototype, and the
       score is the overlap within one pixel tolerance × agreement of the
       aspect ratios
   10. score = structural^0.65 × template^0.35 (`template_weight`);
       best below `min_confidence` → rejected (kept in the report with the
       reason); the second class within `ambiguity_margin` → status
       `ambiguous` with that alternative
   11. duplicates: of detections whose boxes overlap by more than 30 % of
       the smaller box, the higher score is kept
  courtesy accidentals
   12. thin components (≤ 0.5 d wide, 0.55–1.6 × the accidental's height)
       right beside an accidental at its height whose middle rows bulge
       outwards (parentheses) mark it as `parenthesized` and `courtesy`
       (`detect_parentheses`)
  preliminary context (no key is computed; that is step 13)
   13. per staff, accidentals after the initial clef (or after the space a
       missing clef would take, 3.5 d), spaced ≤ 1.8 d apart, of one kind
       (sharps or flats, naturals for cancellations), whose staff steps
       follow the standard order for the clef (an octave shift allowed)
       → context `key_signature`; glyphs that break the pattern with a note
       right after them are local; undecided groups → `unknown`
  notehead association (not "nearest head")
   14. candidate pairs: the head to the right (gap −0.35 … 3.2 d), the
       accidental's reference point (centre; the bowl of a flat) within
       0.45 d of the head centre vertically; another head at that height
       between them blocks the pair. Widths of other accidentals standing
       between them (staggered chord columns) do not count as distance.
   15. score = bell(dy) × bell(effective gap); greedy one-to-one
       assignment by score (an accidental alters one head, a head takes one
       accidental); other heads scoring ≥ 0.8 × the best stay as ambiguous
       alternatives; key-signature accidentals are never associated
   16. noteheads lying inside an accepted accidental (its bowl or box) are
       removed from the graph (`noteheads_inside` in the report)
```

Graph: `accidental` symbols (id prefix `A`) with subtype `sharp`, `flat`,
`natural`, `double_sharp` or `double_flat`. Attributes:

* `semitones` (+1, −1, 0, +2, −2), `staff_step`, `reference_x` and
  `reference_y`, `interline`;
* `context` (0 local, 1 potential key signature, 2 unknown) and
  `key_signature_score`;
* `courtesy` and `parenthesized`.

Relationships `accidental_notehead` (accidental → notehead; `ambiguous` for
alternatives, `manual` for user links).

The association status is derived from the graph:

* `unassociated`: no link;
* `associated`: one automatic link;
* `ambiguous`: several links or an ambiguous one;
* `potential_key_signature`: key-signature context and no link;
* `manually_associated`: one manual link.

The status is recomputed after every correction. Pitches are not computed
here. Key signatures, measures and the propagation of accidentals through a
measure belong to steps 12–15.

Parameters (`accidental.*`, CLI `--param`):

* sizes: `min_height`, `max_height`, `min_width`, `max_width`,
  `max_staff_distance`;
* classification: `min_confidence`, `ambiguity_margin`, `template_weight`;
* association: `max_association_gap`, `max_association_dy`,
  `association_ambiguity`;
* key signatures: `key_signature_reach`, `key_signature_spacing`;
* switches: `detect_parentheses`, `keep_rejected`.

Exports, per page in `recognition/`:

* `recognized_accidentals.json` (`navasync.accidentals/1`): each accidental
  with type, semitones, score, alternatives, staff, staff step, context,
  courtesy, association status, notehead, source and warnings;
* `accidental_associations.json` (`navasync.accidental_associations/1`);
* `accidental_recognition_report.json`: counts per type, context and
  status, rejected candidates with reasons, timing;
* overlay `11_accidentals.png`:
  * accidentals coloured by role (local magenta, potential key signature
    indigo, unassociated orange);
  * arrows to the associated noteheads, dashed when ambiguous;
  * rejected candidates in grey.

Known limitations (measured, see [evaluation.md](evaluation.md)):

* Accidentals that touch noteheads or beams in blurred photographs are often
  missed. Step 5 can only separate a glyph whose notehead part is
  recognisably round.
* Degraded key signatures (merged or broken glyphs) are partly missed, or
  found but not labelled as a key signature.
* At a 12 px interline, double flats in heavy or narrow fonts are sometimes
  read as flats. The synthetic test allows this (documented in the test).

## Barline and measure detection (step 12)

Sources: `recognition/barline/barline_recognition.{hpp,cpp}` (strokes,
grouping, types, repeat dots), `recognition/measure/measure.hpp`,
`measure_reconstruction.cpp` (measures, numbering, symbol association) and
`measure_export.cpp` (JSON, overlays). The algorithms were written for
NavaSync. Audiveris (AGPL-3.0) was consulted only as a description of the
problem, and no code, templates or parameters were taken from it. Every
length is in interlines `d` of the staff concerned, so the stage does not
depend on the resolution.

```text
BarlineRecognizer::recognize(input, context: stems, noteheads, clefs, accidentals)
  0. staff extents: the detected staves, extended along the page while at
     least 4 of the 5 lines are inked and at most one space is (gaps up to
     2 d bridged). Scanned staff lines often fade before the real end.
  1. candidate columns per staff: columns inked over >= 85 % of the staff
     height (min_coverage); adjacent columns form one stroke (width <= 0.85 d)
  2. each stroke is traced up and down on the binary page (gaps <= 0.3 d;
     1 px of horizontal slack for noisy thin lines) and classified:
       - ends must reach the outer staff lines (+-0.5 d) of the staff, or of
         other staves of the same system (a system barline)
       - free-standing: little ink beside it along the staff (clef, text,
         accidental strokes), no notehead, flag or beam attached near an end
         (measured on the staff-free image, line stubs ignored, open noteheads
         included through the glyph's connected component)
       - staff lines must run into it (>= 60 % of the lines); a brace,
         bracket or slur fragment fails this
       - a stem the stem stage confirmed with a notehead is never taken:
         the stroke is accepted only with stronger evidence (both ends on
         staff lines and aligned with a barline on another staff), flagged
         ambiguous; a manually verified stem is never reclassified
  3. a stroke stopping just below its staff that continues on the next
     staff of the system after a gap (<= 3 d, |dx| <= 0.75 d) is joined:
     an interrupted system barline ("interrupted or faded" warning)
  4. lines closer than group_gap (1 d) form one barline; a line is heavy if
     >= 1.8 x the page's thin width (median of the accepted lines) and >= 0.28 d
  5. repeat dots: compact blobs (0.22-0.8 d) within 1.3 d of the outer line,
     centred on the 2nd and 3rd spaces (steps 3 and 5 +-0.8 step), in pairs.
     A single dot just right of a notehead at its height is an augmentation
     dot; staccato dots (above or below heads) do not form such pairs.
  6. system starts: dots left of a system-start barline are rejected, and a
     leading heavy line without dots on the right is a brace or bracket edge
  7. type from the line pattern and dots (single T, double TT, final TH,
     start repeat HT+dots right, end repeat dots left+TH, end-start repeat
     dots on both sides); alternatives and their scores are kept, and a
     margin < 0.15 between the best two makes the barline ambiguous.
     A barline on one staff of a multi-staff system with nothing aligned on
     the other staves is kept but marked ambiguous (confidence x 0.7).
  8. confidence = sqrt(stroke evidence x type certainty); below
     min_confidence (0.35) the barline is a rejected candidate (kept with
     its reason in the report). Ids in reading order (staff, then x).
```

Barlines become `SymbolType::kBarline` (prefix `L`) with the attributes
`first_staff`, `last_staff`, `system_start`, `connected`, `interline`,
`lines` and `line{i}_x/_width/_top_y/_bottom_y/_heavy`; repeat dots are
`SymbolType::kRepeatDot` (prefix `D`) linked to their barline
(`repeat_dot_barline`). Manual barlines get no confidence (`null` score).

### Measures

`buildMeasures(graph, staves, transform, page_index, first_measure_index,
is_first_page)` reconstructs the measures from the graph (detected and
manual barlines alike), so every correction is reflected at once.

* **Systems.** Staves sharing a `system_index` share measures (a grand
  staff has one measure across both staves). When the staves' barlines
  rarely align (fewer than half the boundaries cover every staff), the
  grouping is marked uncertain and measures are built per staff. Nothing is
  merged silently.
* **Boundaries.** Barlines touching the system's staves are clustered by x
  (tolerance 1 d). A boundary is `observed` (barline ids, type, complete or
  missing some staves). A system start without a barline, or a system end
  without one, becomes an `inferred` boundary. It is never presented as a
  detection: it has no barline id, is drawn dashed orange, and the measure
  status is `inferred`. Statuses are `resolved`, `partial`, `inferred`
  and `ambiguous`.
* **Header.** Clef, key and time signature before the first internal barline
  belong to the first measure. A start repeat placed after the key signature
  opens the first measure.
* **Numbering.** Logical numbers run on through systems and pages
  (`first_logical_index` = 1 + the measures of earlier pages; the C ABI and
  GUI mark the numbering `numbering_provisional` while an earlier page has
  not been through stage 12). Printed measure numbers are not read
  (`displayed_number` null).
* **Flags.** An empty measure (no notehead or rest) and a possible pickup
  (first measure of the first page narrower than 0.6 x the median width)
  are flagged, never removed.
* **Symbol association.** The assignment follows the structure, not only x:
  * a manual pin (`measure_anchor`) wins;
  * noteheads, rests, clefs and other free symbols go by position on their staff;
  * stems follow their noteheads;
  * beams and flags follow their stems;
  * accidentals follow their notehead;
  * a beam crossing a boundary is listed with `crosses_boundary`.

  `symbol_measure_associations.json` records the method used: `manual`, `position`, `header`,
  `notehead` (through a linked notehead) or `stem` (through a linked stem).
  A symbol whose links point into several measures is marked `ambiguous` and its candidates are listed.

### Outputs

| File | Content |
|------|---------|
| `recognized_barlines.json` | `navasync.barlines/1`: barlines (type, staves, lines, dots, score or null, provenance, warnings) and repeat dots |
| `recognized_measures.json` | `navasync.measures/1`: measures, staff regions, boundaries, symbols, flags; systems with their boundaries |
| `symbol_measure_associations.json` | `navasync.symbol_measures/1`: per symbol its measure and the method |
| `barline_recognition_report.json` | `navasync.barline_report/1`: counts by type/status, rejected candidates and dots with reasons, inferred and partial boundaries, timings |
| `12_barlines.png` | barlines by type (thin/heavy lines, dots, ambiguous dashed) (`--debug` / `--overlays`) |
| `12_measures.png` | measure regions, logical numbers, inferred boundaries dashed orange (`--debug` / `--overlays`) |

Parameters: `barline.*` (`--list-params`): `min_coverage`, `end_tolerance`,
`max_gap`, `max_line_width`, `group_gap`, `heavy_ratio`, `min_heavy_width`,
`dot_min_size`, `dot_max_size`, `dot_max_distance`, `dot_step_tolerance`,
`side_margin`, `min_confidence`, `ambiguity_margin`,
`resolve_stem_conflicts`, `keep_rejected`.

### Known limits

* A system-start barline is missed when staff detection merges it with the
  brace (Bach page, last system: the staff starts at the brace).
* An open notehead whose ring is broken by staff removal and whose stem
  stays inside the staff can pass as a single barline when the notehead
  stage also missed it (2-3 cases in 268 on the synthetic evaluation).
* Barlines drawn only between staves (Mensurstrich) are not recognised.
* Printed measure numbers are not read. Multi-measure rests, volta brackets
  and invisible barlines are not detected.

## Ledger lines and extended staff geometry (step 14)

`LedgerLineDetector` (`recognition/ledger/`) is the last recognition stage
(`RecognitionStage::kLedgerLines`, engine stage 13, after key/time
signatures). It needs noteheads and uses stems, beams, accidentals, rests
and clefs as context. Pitch and octave are not computed (step 15).

Positions: bottom line 0, first space 1, middle line 4, top line 8; above
9, 10 (first ledger line), 12, …; below -1, -2 (first ledger line), -4, ….
Each line and notehead stores the continuous position, the quantised
position, the residual and an uncertainty. Positions come from the local
staff geometry (`Staff::stepAt`, so curved staves are followed).

Detection, per staff and per ledger position up to `max_ledger_count`:

1. Columns are tracked along the expected height. A column is accepted when
   it has a thin ink run (≤ min(`max_thickness`·d, `thickness_factor`·line
   thickness + 1)) within ±0.3 d; the track follows the previous column.
   Thicker ink (a notehead or stem crossing the line) is a gap.
2. Runs of at least `min_segment`·d become pieces. Pieces either side of a
   notehead are joined across gaps up to `merge_gap`·d. They are compared
   by the heights at their facing ends, and the gap must be ≥ 85 % ink.
3. Geometric checks, each with a rejection code: thickness, length
   (`min_length`–`max_length`·d), slope relative to the staff
   (`max_slope`), position residual (`position_tolerance`). A line seen
   from two staves is one physical line with two fits. Lines overlapping a
   beam, accidental, rest or clef are rejected.
4. Association: a line is linked (`kLedgerLineNotehead`, many-to-many) to
   every notehead whose position needs it and that it covers horizontally
   (`min_head_overlap`). Its overhang beyond the heads it explains is
   limited (`max_overhang`). A line no notehead needs is rejected as
   `no_notehead`: this removes tenuto marks, underlines and lone dashes. Two
   exceptions keep it as *ambiguous*: an unrecognised notehead-sized blob
   touches it, or it is an inner rung of a ladder whose outer line was kept.
5. Staff assignment: each notehead scores every nearby staff by ledger lines
   found vs required, distance and stem support. The decision is ambiguous
   when the best two differ by less than `assignment_margin`. Alternatives
   are kept. Manually assigned or verified noteheads are never reassigned.

`buildExtendedStaffGeometry()` derives the geometry from the (corrected)
graph whenever it is needed, like measures. For each notehead it records
the required ledger positions with evidence *detected*, *manual* or
*inferred* (needed but not found). Inferred positions are never reported as
physical lines. Noteheads outside the staff are measured from the nearest
observed ledger line when there is one.

`planLedgerRecalculation()` redoes the stage on the corrected graph. With
redetection it replaces only automatic, unedited ledger lines and suppresses
detections the user deleted. It recomputes automatic associations and never
removes manual relationships.

| File | Content |
|------|---------|
| `recognized_ledger_lines.json` | `navasync.ledger_lines/1`: lines (staff, system, side, positions, residual, bounds and endpoints in both spaces, noteheads, confidence or null, provenance, evidence, verification, warnings) |
| `ledger_line_associations.json` | `navasync.ledger_line_associations/1`: line–notehead links; per notehead its required ledgers with evidence |
| `extended_staff_geometry.json` | `navasync.extended_staff_geometry/1`: per staff the position range and the observed and inferred ledger positions; per notehead the positions, uncertainty and reference |
| `staff_assignment_report.json` | `navasync.staff_assignment/1`: assignment status and scored candidate staves per notehead |
| `ledger_line_recognition_report.json` | `navasync.ledger_line_report/1`: counts, candidates with rejection codes, ambiguous noteheads, unresolved associations |
| `14_ledger_lines.png`, `14_extended_staff_geometry.png` | overlays (`--debug` / `--overlays`) |

Parameters: `ledger.*` (`--list-params`): `max_thickness`,
`thickness_factor`, `min_length`, `max_length`, `min_segment`, `merge_gap`,
`max_slope`, `position_tolerance`, `max_ledger_count`, `max_overhang`,
`min_head_overlap`, `keep_unassociated_with_blob`, `assignment_margin`,
`max_staff_distance`, `min_confidence`, `keep_rejected`.

Known limits: a ledger line is found only where a recognised (or
blob-shaped) notehead needs it, so a notehead missed by step 6 can leave
its inner ledger lines ambiguous or rejected. Ledger lines drawn at
irregular spacing (hand-written) fall outside `position_tolerance`.

## Pitch and octave interpretation (step 15)

`interpretPitches()` (`recognition/pitch/`) turns every notehead into an
`InterpretedNote` with its written pitch: step, octave, alteration, MIDI
number and display name ("C4", "F#5", "Bb3"). It detects nothing. It is
rebuilt on demand from the corrected graph, the staves, the measures
(step 12), the musical context (step 13) and the extended staff geometry
(step 14). The engine stage is 14; in the pipeline it runs after the
context. Rests never produce notes; the duration is filled by step 16.

**Position.** The staff position follows the step 14 convention (bottom
line 0, middle line 4, top line 8, first ledger above 10, first below −2).
The continuous position, quantised position, residual and uncertainty all
come from `buildExtendedStaffGeometry`, which works without ledger
symbols. The position evidence is one of:

* `staff_lines`: no ledger needed;
* `ledger_lines`: every needed ledger line was observed;
* `staff_geometry`: a needed line was not found. The pitch is kept, and
  when the ledger stage ran a warning is added and the uncertainty raised.

A residual above `ambiguous_residual` (default 0.3 positions) is not
rounded silently: the neighbouring position is kept as an alternative and
the note is *ambiguous*.

**Clef.** Bottom-line references: treble E4, bass G2, alto F3, tenor D3.
Clef changes (also mid-measure) and inheritance across systems and pages
come from the step 13 context. The clef model has no octave-transposing
clefs. An unknown or unsupported clef makes the note *unresolved*: no step,
octave or MIDI. Treble is never substituted.

**Alteration**, in priority order:

1. manual override;
2. a firm accidental linked to the notehead (step 11);
3. the latest earlier firm accidental in the same staff and measure on the
   same step *and octave* (`measure_accidental`, with `carried_from`);
4. the key signature, in every octave (`key_signature`, or `natural` when
   the key leaves the step unaltered).

Accidental state resets at every barline and is never shared between
staves or octaves. A notehead overlapping another on the same pitch
(`simultaneous_overlap`) does not inherit its accidental: the order is
undetermined, so that reading becomes an alternative. Conflicting firm
accidentals and ambiguously linked accidentals also give alternatives. A
courtesy accidental is applied; if it changes the pitch, a warning is
added. An unknown key gives the alteration `null` (name "F?4"), alternatives
0/+1/−1 and no MIDI number: it is never assumed to be C major. Ties are not
used, since no tie relationships exist.

**Staff ambiguity.** An ambiguous step 14 assignment (e.g. between grand
staff staves) adds the pitch on each other candidate staff, using that
staff's clef and key.

**MIDI** = 12·(octave+1) + pitch class + alteration (B#3 = 60). Outside
0..127 it is unavailable (`midi_status: "out_of_range"`), never clamped.
Spelling is preserved (C#4 ≠ Db4).

**Manual correction** is stored as notehead attributes `pitch_step`,
`pitch_octave`, `pitch_alter`, `pitch_override` and `pitch_verified`
(`pitchOverrideAttributes()`). It therefore follows undo/redo, correction
sets, projects and reprocessing like every other symbol correction.
Recalculation never overwrites it. If a verified pitch later disagrees with
the automatic reading, a warning is added and `automatic_name` is reported.
Manual pitches do not set accidental state for later notes.

Outputs (`recognition/`): `interpreted_notes.json`
(`navasync.interpreted_notes/1`), `pitch_candidates.json`,
`pitch_recognition_report.json` and `interpretation_report.json`, plus
`15_pitch_interpretation.png` with `--debug`/`--overlays`. In the overlay,
labels are green when resolved, orange "?" when ambiguous, red "?" when
unresolved, and blue "*" when manual, and are placed so they do not overlap.
The CLI writes them once the document context is known; `--no-pitch` skips
the step. Parameters: `pitch.ambiguous_residual`, `pitch.simultaneous_overlap`.

## Evaluation

See [evaluation.md](evaluation.md) for the held-out evaluation tool and
the measured numbers.

## Pipeline, artifacts and CLI

`PipelineConfig::recognition` (`RecognitionConfig`) enables the stages; every
numeric parameter is settable by name (`setRecognitionParameter`,
`recognitionParameterNames`, CLI `--param name=value`, `--list-params`).
`PageResult::recognition` holds the typed stage results and the graph.

Per page, `recognition/` receives:

| File | Content |
|------|---------|
| `recognized_symbols.json` | `navasync.symbols/1`: every symbol |
| `symbol_relationships.json` | `navasync.relationships/1` |
| `recognition_report.json` | `navasync.recognition_report/1`: stage timings, counts per type/subtype/status, confidence statistics, rejected-candidate reasons, warnings |
| `06_noteheads.png` | noteheads (red filled, magenta half, blue whole, orange ambiguous; cross = not fully recognised) with id and confidence (`--debug` / `--overlays`) |
| `07_stems.png` | stems and notehead links (`--debug` / `--overlays`) |
| `08_beams_flags.png` | beams by level, flags with count, beam groups (`--debug` / `--overlays`) |
| `09_clefs.png` | clefs with type, reference line and change flag (`--debug` / `--overlays`) |
| `10_rests.png` | rests with type and confidence; rejected candidates grey (`--debug` / `--overlays`) |
| `recognized_accidentals.json`, `accidental_associations.json`, `accidental_recognition_report.json` | accidentals, notehead associations, stage report (when step 11 ran) |
| `11_accidentals.png` | accidentals by role with notehead arrows (`--debug` / `--overlays`) |
| `recognized_barlines.json`, `recognized_measures.json`, `symbol_measure_associations.json`, `barline_recognition_report.json` | barlines and repeat dots, measures, symbol-to-measure associations, stage report (when step 12 ran) |
| `12_barlines.png`, `12_measures.png` | barlines by type and measures with numbers and inferred boundaries (`--debug` / `--overlays`) |
| `all_detected_symbols.png` | every symbol and relationship (`--debug` / `--overlays`) |

CLI: `--no-recognition`, `--stages LIST`, `--min-confidence X`,
`--param NAME=VALUE`, `--list-params`, `--overlays`.

## Augmentation dots and duration (step 16)

**Dots.** `AugmentationDotDetector` (`recognition/dot/`) runs after every
other recogniser on the staff-removed image. Connected components of dot
size (0.2–0.7 interline, round, filled) that do not overlap a recognised
symbol are candidates. Rejected, with a reason kept in
`recognized_augmentation_dots.json`: parts of symbols (accidental or clef
dots, flag tips), staccato and fermata dots (centred above or below a head),
repeat dots (spaces 3 and 5 beside a barline), dots with no note or rest at
their left, and bad shapes. A dot is linked to the note or rest it follows
(gap and height; a line note's dot sits half a space higher); a dot right of
an accepted dot is its second or third dot. Anchors within a margin of the
best one are all kept as ambiguous links.

**Notes.** `interpretDurations()` (`recognition/duration/`) reads the
corrected graph: filled head + stem + 0–4 levels → quarter … 64th; hollow
head + stem → half; whole head without stem → whole. A filled head without
a stem is unresolved (candidate quarter), never a whole note; an undecided
hollow head without a stem is an ambiguous whole (candidate half). Stem
direction is irrelevant. Beam levels are counted per stem (distinct beam
heights at the stem; split detections at one height count once). Flags that
overlap one another or a beam are counted once; a separate beam and flag on
one stem make the reading ambiguous. More than 5 levels or 3 dots are
unsupported. Heads of one stem share its evidence and its dots. Results:
base type and value, dots, written duration (× 3/2, 7/4, 15/8) and effective
duration (tuplet ratio; tuplets are only set by hand), with status
(resolved, ambiguous, unresolved, unsupported), source (automatic, manual
override, verified), evidence ids, candidates and warnings. Pitch and
duration are independent.

**Rests.** The rest class gives the type; dots apply. An undotted whole rest
alone on its staff in a measure is a full-measure rest whose duration is the
measure capacity of the effective meter (3/4 → 3, 6/8 → 3); with an unknown
meter it stays unresolved (never 4/4). Multi-measure rests are a separate
field, set by hand.

**Measures.** Capacity = numerator × 4 / denominator. Per staff and
measure, events (rests, stems, stemless heads; a chord is one event) are
summed only when sequential: horizontally overlapping events, or an
overfilled measure with stems in both directions, give `not_sequential`
with no total. Otherwise the status is complete, incomplete (pickup noted),
overfilled, unknown_meter or unresolved_events. Durations are never adjusted
to fit.

**Exports.** `interpreted_notes.json` (`duration` object: type, base, dots,
written, effective, unit `quarter_note`, tuplet, status, source, evidence),
`interpreted_rests.json`, `duration_candidates.json`,
`duration_recognition_report.json`, `measure_rhythm_report.json`,
`musical_data.json` (systems → staves → measures with clef, key and meter,
notes and rests in graphical order, `voice` and `onset` null) and the
overlays `16_duration_interpretation.png`, `16_augmentation_dots.png`.
Parameters: `dot.*`, `duration.simultaneous_overlap`,
`duration.beam_level_tolerance`.

**Limits.** No tuplet, tie, grace note, tremolo or voice recognition; totals
are preliminary; dot recall depends on step 6–10 detections (missed heads
or rests leave dots unanchored).

## Test data

`tests/support/labeled_score.*` draws labelled synthetic pages: every symbol
with class, exact pixel box, staff and relationships (notehead ↔ stem,
beam → stems with level, flag → stem with count), three glyph styles
(proportions, tilt, stroke weights, flag and rest shapes), chords with
seconds, beamed groups with partial beams, multi-flag notes, all rest types,
treble/bass/alto/tenor clefs (plus unsupported C/G/F positions), mid-staff
clef changes and distractors (accidentals, barlines, time signatures, slurs,
text). `tests/support/symbol_metrics.hpp` matches detections to ground truth
one-to-one and reports TP/FP/FN, precision, recall, F1, classification
accuracy and mean IoU. Glyphs are procedural; no font or score files are
stored.
