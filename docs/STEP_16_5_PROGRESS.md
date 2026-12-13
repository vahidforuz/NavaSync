# Step 16.5 — Early digital score preview: progress

| Substep | Status |
|---|---|
| 16.5.1 Basic MusicXML generation | **Done** (implemented and unit-tested) |
| 16.5.2 Offline notation rendering | Not started; its specification (§15 on) was not received |
| 16.5.3 Flutter digital score workspace | Not started |
| 16.5.4 Interactive preview and correction sync | Not started (the source map and Dart model it needs exist) |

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

**Remaining tasks:** 16.5.2–16.5.4. They need the rest of the specification
(from §15).
