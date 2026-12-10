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
  `staff_step`) and a `user_edited` flag for future manual correction.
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
| `all_detected_symbols.png` | every symbol and relationship (`--debug` / `--overlays`) |

CLI: `--no-recognition`, `--stages LIST`, `--min-confidence X`,
`--param NAME=VALUE`, `--list-params`, `--overlays`.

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
