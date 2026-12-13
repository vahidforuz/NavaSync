# Step 13 — Musical context recognition: debugging and stabilisation report

Scope: the Step 13 problems seen on the photographed page
`example/BachInvention5.jpg`:

- the panel showed 3 key and 2 time signatures;
- it showed 36 contexts, all unresolved;
- "staves start in different keys";
- K1 reported "clef not recognised: treble positions fit best" and
  "A2 does not fit the signature".

The work was:

- find the root cause;
- fix what could be fixed without Bach-specific rules or threshold
  tuning;
- make the context status and its downstream use honest.

## 1. Reproduction and baseline

```
build/default/tools/navasync-cli example/BachInvention5.jpg -o <dir> --musicxml
```

Ground truth (visual inspection of the page):

- 6 systems × 2 staves.
- Every system starts with a treble and a bass clef, and every staff has 3
  flats (E♭ major).
- Common time in system 1.

Native results before the fix:

| | before |
|---|---|
| clefs recognised | **0** (47 candidates, all rejected) |
| key signatures | K1 −1 (staff 1), K2 −3 (staff 2), K3 −1 (staff 8), all `ambiguous`, clef "" |
| contexts | 36, **all `ambiguous`**, clef `null`, key `null` |
| notes with pitch | **0** of 328 (all `unresolved`: "clef unknown") |
| preview / MusicXML | 0 notes, 328 omitted, 34 provisional staff-measures |

The Flutter panel faithfully showed the native result: the tile counted
every non-`resolved`/`inherited` context as "unresolved". The fault was in
the native recognition, not in JSON, ABI, Dart or Flutter.

## 2. Root cause

**Step 9 recognised no clef on the page.** Everything else followed from
that:

1. Without a clef, each key signature was evaluated "by the clef whose
   positions fit best". Every key was therefore `ambiguous`, every context
   that carried it was `ambiguous`, and no pitch could be computed.
2. Why no clef: on this photograph the staff lines are locally 2–3 times
   thicker than the estimated line thickness (2 px). Step 5 removes only the
   core of the line and leaves 4–5 px stubs. Gap healing then joins the
   clef, through those stubs, to the system barline and brace (and to the
   key signature). Clef recognition sees one 12–15 interline tall shape
   (`not a clef shape`), or a group with a stem in it.
   - The new `recognized_clefs.json` artifact shows this directly: for
     example, the candidate at (189, 349) is 14.6 d tall with a bar score
     of 0.72.
3. **The wrong treble key (K1 = −1) has a different cause.**
   - The B♭ and E♭ flats of the key overlap horizontally (x 270–289 and
     285–302) and blur into one component. Only B♭ is classified (A1).
   - A♭ (A2) is then correctly rejected as "does not fit": the circle of
     fifths needs E♭ before A♭.
   - This is a touching-glyph segmentation limit of Step 11. The
     line-remnant cutter works here; the glyphs really touch.
4. **"Staves start in different keys"** is therefore a true finding:
   treble −1 against bass −3. The context resolver correctly marks those
   contexts `conflicting`.

## 3. Implementation

**Diagnostics.**

- New artifact `recognition/recognized_clefs.json` (`navasync.clefs/1`).
  It holds every clef and every examined candidate: bbox, staff,
  height/width in interlines, bar, symmetry, dots, holes, G/F/C scores,
  measured step, and acceptance or rejection reason.
- Files: `core/src/recognition/clef/clef_export.cpp`, declared in
  `symbol_recognition.hpp` and written by `pipeline/artifacts.cpp`.

**Clef recognition: a staff-start recovery pass.**

- Code: `clef_recognition.cpp`.
- Pass 1 is unchanged.
- For each staff with no clef within 8 interlines of its start, pass 2
  segments a *line-free* image built from the binary page:
  - on each staff line, vertical runs no taller than the line plus blur are
    cut;
  - runs with ink continuing directly above and below (a symbol crossing
    the line) are restored;
  - vertical runs longer than 8.5 interlines (system barlines, braces,
    longer than any clef) are removed.
- Pass 2 seeds and accepts only at those staff starts.
- In pass 2 only:
  - a dot may keep a short line remnant (≤ 1 d tall);
  - a single surviving F-clef dot places the reference line half an
    interline away from it, on the side nearer the body estimate.
- Nothing is defaulted. No threshold of pass 1 changed. Every clef still
  has to pass the same shape scores and line snapping.
- Rejected alternatives, recorded so they are not retried:
  - A "mid-staff clefs need higher confidence" gate dropped legitimate
    small clef changes in the synthetic suite.
  - Skipping the stem test for tall start-of-staff groups made a chord at
    the staff start look like a G clef.

**Context semantics (Phase D).**

- `MusicalContext` gains `clef_status`, `key_status` and `time_status`, each
  one of resolved / inherited / partially_resolved (inferred from a grouped
  staff) / ambiguous / conflicting / unknown.
- They are exported as `field_status: {clef, key, time}` in
  `musical_context.json`. This is an additive JSON field; the C ABI is
  unchanged.
- A cross-staff disagreement marks only the field concerned. In the Bach
  run the clef stays `resolved`/`inherited` and the key is `conflicting`.

**Downstream (Phase E).**

- Pitch interpretation now marks a note `ambiguous` when its alteration
  comes from a key that the context marks *conflicting*. The same applies
  to step and octave when the *clef* is conflicting.
- The reading is kept and a warning is added.
- A written accidental on the note (or earlier in the measure) still
  resolves it.
- An uncertain *implicit zero* key keeps its earlier, documented behaviour.

**Dart / Flutter (Phase F).**

- `MusicalContext` parses `field_status` as `clefStatus`, `keyStatus` and
  `timeStatus`. These are null for older JSON.
- The Step 13 tile reports counts per status instead of "N unresolved",
  for example "36 context(s): 36 conflicting" or "1 resolved, 2 inherited".
- Inherited contexts are not warnings.
- No application was launched.

## 4. Before / after on the Bach page

| | before | after |
|---|---|---|
| start clefs found (truth 12) | 0 | 4 (treble ×3, bass ×1), 0 false |
| context clef | null ×36 | treble ×18, bass ×18 (4 read, 32 inherited) |
| context key | null ×36 | −1 ×18 (treble, wrong: truth −3), −3 ×18 (bass, correct) |
| context status | ambiguous ×36 | conflicting ×36; per field: clef resolved 4 / inherited 32, key conflicting 36, time resolved 2 / inherited 32 / unknown 2 |
| notes with a pitch | 0 / 328 | 322 / 327 (18 resolved: written accidentals; 304 ambiguous: key conflicting; 5 unresolved) |
| preview / MusicXML notes | 0 (328 omitted) | 304 (23 omitted), 34 provisional staff-measures |

Pitch names in the treble staff use −1 and are flagged ambiguous. They are
not reported as resolved. No accuracy figures beyond these counts were
measured: the page has no pitch ground truth.

## 5. Verification

- C++ (`ctest --preset default`): **564 / 564** pass (562 before, plus 2).
  New or extended tests:
  - `ClefRecognition.ClefsTouchingTheSystemBarlineAreRecovered`: the
    regression for the root cause. It fails with pass 2 disabled (0 of 2
    clefs) and passes with it.
  - `MusicalContext.GrandStaffSharingAndConflict`: field statuses, inferred
    and conflicting, plus the JSON export.
  - `Pitch.ConflictingKeyContextLeavesKeyAlterationsAmbiguous`.
  - `EndToEnd.ArtifactsAreWrittenForDebugAndNormalMode`: 32 artifacts,
    `recognized_clefs.json` included.
- The C API tests are included in the run above and pass.
- Dart: `test/context_status_summary_test.dart` (3 new tests); all 8 pure
  test files pass (40 tests). `flutter analyze`: no issues.
- Not run, per instructions: widget, application and end-to-end tests, and
  app launch. The ASan preset was not rerun for this change.

## 6. Remaining limitations

- **Treble key on the Bach page:** touching key-signature flats are not
  split (Step 11). K1 stays −1, and grouped contexts stay `conflicting`
  until a user corrects K1 (the existing Step 13 correction flow).
- **8 of 12 start clefs are still missed** on the blurred lower half of the
  photo:
  - the bass-clef dots merge with line remnants;
  - one treble clef (staff 5) contains a stroke that the stem detector reads
    as a stem.
- **The line-free image is used only by clef recovery.** Using it more
  widely, or improving Step 5 removal of thick photographed lines, would
  help notes and accidentals too but was out of scope.
- **Conflicts are attached to every staff in the group.** The bass key (−3)
  is correct but is also marked conflicting, because nothing in the
  evidence says which staff is wrong.

## 7. Readiness

Step 13 now reports the musical context honestly on this page:

- clefs are recognised and carried;
- the key disagreement is visible per field;
- pitches derived from a disputed key are flagged rather than resolved.

The page is not yet correct without a user correction of the treble key.
