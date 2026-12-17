# Step 17 — Chord Recognition, Multi-Note Editing and Polyphony

Branch: `feature/17-chords-polyphony`. Status: **implemented, but the graphical
behaviour has not been verified.** Step 17 is not marked complete. The
interaction in the running app (toolbar, context menu, Add Note to Chord
clicks, voice colours, and the desktop, tablet and mobile layouts) still has to
be checked by hand. Recognition accuracy on real scans has not been measured
(see "Accuracy" below).

## Design

There is no new data model. Chords and voices are derived from the corrected
SymbolGraph, after pitch and duration, by a new stage inside the duration step:
`core/src/recognition/voice/voices.cpp`. Manual corrections are symbol
attributes, so the existing correction set, undo/redo and persistence carry them
unchanged.

| Attribute | Meaning |
|---|---|
| `voice` | Manual voice (1..16); wins over the evidence. |
| `event_chord` | Manual chord group. It now applies to any notehead (inserted or recognised). |
| `chord_separate` | Removes a head from its stem chord. |

### Chord recognition (17.1)

A chord is one of the following:
- the heads attached to one stem (firm stem link), including displaced seconds, ledger-line heads and heads with accidentals;
- a manual group;
- stemless heads (whole notes) that are **vertically aligned**: they overlap horizontally by at least 50 % of the narrower head, on the same staff and in the same measure, with the same duration. Horizontal proximity alone never groups heads.

Each event reports `chord_source` (stem, manual or alignment) and
`chord_confidence`. Chord members count once in the rhythm.

### Voices (17.2)

The evidence is, in order of precedence:
1. a manual voice;
2. stem direction when stems go both ways in a staff-measure (up 1, down 2), used as evidence and not as a fixed rule;
3. beam groups (the majority voice of the group);
4. stemless notes, by pitch against a simultaneous partner;
5. rests, by height against the staff middle, else opposite their partner;
6. overlaps: an event that overlaps another in the same voice moves to the next free voice.

There is no fixed maximum number of voices. The editor offers voices 1–4; the
engine accepts up to 16 on request. Uncertain assignments are flagged
(`voice_ambiguous`) with the warning "uncertain voice assignment … correct it by
hand if needed". Notes are never dropped.

### Rhythmic timeline (17.3)

`RhythmicEvent` holds:
- id, page, system, staff and measure;
- member notes (lowest pitch first), or the rest;
- chord source and confidence;
- voice, voice source and voice confidence;
- stem direction;
- an exact `Rational` onset and duration (in quarter notes);
- warnings.

Onsets accumulate per voice. A later voice's first event aligns with a
simultaneous event of an earlier voice. Each voice is checked against the meter
on its own (`MeasureRhythm.voices`). Voices are never summed. The measure total
is the latest voice end. Incomplete or overfilled voices are kept and reported
("voice 2 potentially incomplete: …").

### MusicXML (17.10)

Monophonic measures are written exactly as before. A polyphonic measure is
written voice by voice:
- `<voice>n</voice>`;
- `<backup>` back to the measure start between voices, and `<forward>` over gaps;
- `<stem>` (up for odd voices, down for even ones);
- `<chord/>` for every chord member after the first.

Voice colours (`color_voices`) are an editing aid only. They are never part of
the normal export.

## C ABI (17.9)

This is documented in `navasync_c.h` under `ns_session_music_edit`. The ABI is
unchanged; everything is additive JSON.

- The `list` op gains the fields `voice`, `onset`, `event_id`, `chord_id`, `chord_members`, `chord_source`, `chord_confidence`, `voice_source`, `voice_confidence`, `voice_ambiguous`, `manual_voice` and `stem_direction`.
- New ops:
  - `add_to_chord`;
  - `make_chord`;
  - `separate_from_chord`;
  - `set_voice` (whole chords move; null means automatic).
- `insert_note` and `insert_rest` accept `voice`.
- `set_duration` on one chord member changes the whole chord.
- `reset_edits` also clears voices and chord edits.
- The clipboard keeps the voice and onset of each event.
- The musical data and measure rhythm JSON reports gain voices, onsets and chord ids.

All the logic stays in C++. Dart only builds requests and filters lists for
display.

## App (17.5–17.7)

The editing toolbar (Digital score) adds:
- **Add Note to Chord** tool: select a note or chord, then click the pitch to add;
- **Voice** selector: All Voices, Voice 1–4. New notes and rests go into the chosen voice, and Select Voice uses it;
- **Select Voice**;
- **Create Chord**;
- **Select Chord**;
- **Separate from Chord** (into the chosen voice, if one is chosen);
- **Move to Voice** (1–4 or Automatic Voice);
- **Show/Hide Voice Colors**.

The note context menu offers the same actions. The inspector shows the voice,
onset and chord. Pitch, transposition, accidentals, duration, delete,
copy/cut/paste, undo/redo, measure and staff-line insertion all work on chords
and voices through the existing operations. Copy keeps chords, voices and
onsets. Transposing a chord moves all its notes and keeps the intervals.

The Insert and Staff Line menus are unchanged.

Rendering (shared and independent stems, displaced heads, rest positions,
collision avoidance) is done by Verovio from the MusicXML above. The tests
check that every note is mapped. The visual result has not been inspected.

## Files

- Core:
  - `core/include/navasync/recognition/voice/voices.hpp` and `core/src/recognition/voice/voices.cpp` (new);
  - `duration.hpp`, `duration.cpp`, `duration_export.cpp`;
  - `notation/musicxml.hpp`, `musicxml.cpp`;
  - `core/CMakeLists.txt`.
- C API:
  - `bindings/c_api/src/music_edit_session.cpp`, `music_clipboard_session.cpp`, `session.cpp` (`color_voices`);
  - `navasync_c.h` (docs).
- Dart:
  - `app/lib/src/models/music_edit.dart` (event fields, requests, pure helpers);
  - `models/preview.dart` (`colorVoices`);
  - `state/score_editor.dart` (the `addToChord` tool, voice);
  - `state/music_edit_ops.dart` (chord and voice actions);
  - `state/preview_controller.dart`;
  - `ui/score_editor_ui.dart`, `ui/digital_score.dart`.
- Tests:
  - `tests/unit/test_duration.cpp` (Chords.*, Voices.*);
  - `tests/capi/test_polyphony.cpp` (new);
  - `app/test/chords_voices_test.dart` (new).

## Tests run

- Native suite (`ctest --preset default`): **606/606 passed**. This includes:
  - **Chords**:
    - one stem gives one event, counted once;
    - adjacent pitches (a second) stay one chord;
    - stemless aligned whole notes form a chord, but horizontal proximity alone does not;
    - beamed and dotted chords.
  - **Voices**:
    - quarters over halves in 4/4;
    - eighths over a sustained note, with independent rests;
    - a chord in one voice, single notes in another, and crossing voices;
    - three and four voices, with no fixed maximum;
    - manual voice, chord separation and groups;
    - an ambiguous assignment keeps the notes, and misalignment is reported;
    - meter change, and monophonic measures unchanged;
    - MusicXML voices, backup, forward, stems and chords;
    - a stemless chord exported as one chord.
  - **Polyphony (C API, end to end)**, on a synthetic scanned page run through the full OMR pipeline:
    - 2-, 3- and 4-note chords with a sharp and ledger lines, stems up and down;
    - two voices (quarters over halves);
    - a whole-note chord;
    - MusicXML (`<chord/>`, `<backup>`, `<voice>2</voice>`, `<stem>down</stem>`);
    - a Verovio render with every note mapped;
    - voice colours only on request;
    - `add_to_chord` (a duplicate is refused), chord transposition keeping the intervals, a member's own pitch, the chord duration;
    - `separate_from_chord` into voice 2, `set_voice` and automatic voice, `make_chord` (refused for different durations), insert in voice 2;
    - copying a two-voice measure into an inserted staff line keeps voices and onsets;
    - full undo and redo;
    - correction-set round trip, a recognition rerun keeping the edits, and `reset_edits`.
- Pure Dart tests: 39 passed. This includes `chords_voices_test.dart`, plus the earlier music_edit, preview, page navigation, staff line, interface text and annotation tests.
- `flutter analyze`: no errors or warnings.
- Not run, as required: the Flutter app, and widget or end-to-end tests.

## Accuracy

No accuracy is reported. The project has no labelled set of real scans with
chords or several voices. The synthetic pages above are recognised exactly, but
that is not an accuracy measurement. Chord, voice, pitch and duration accuracy
should be measured separately once such a set exists.

## Manual check (not yet done)

1. Open a score with chords and two voices. Run up to Durations, then open the Digital score.
2. Select a chord note and check the inspector (voice, onset, chord).
3. Use Add Note to Chord, then click a pitch. Then try Create Chord on two quarter notes, Separate from Chord, and Move to Voice 2.
4. Choose Voice 2 in the selector and insert a note. Use Select Voice.
5. Show Voice Colors, then hide it again. Export MusicXML and check that it has no colours.
6. Copy a two-voice measure and paste it into an inserted staff line.
7. Undo and redo everything. Save, reopen and check again.
8. Repeat at tablet and mobile window widths. The toolbar must stay usable.

## Limitations

See `docs/limitations.md`, "Chords and polyphony".
