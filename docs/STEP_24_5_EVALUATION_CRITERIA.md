# Step 24.5: Configurable Performance Evaluation Criteria

Status: implemented and automatically tested on Linux/WSL2. Not yet tried
with a real instrument, and the panel has not been checked by eye on any
device (see the manual guide).

## 1. Behaviour

| | Before | Now |
|---|---|---|
| Graded | Pitch, timing and duration (duration could be switched off in the settings dialog) | Any combination of Pitch, Timing, Duration |
| Default | All three | Pitch + Timing |
| A result becomes final | After the note's release (or once far too long), even with duration off | With Duration off: once the attack window has closed, also while the note sounds |
| Current note on the score | Blue until the cursor had passed it | With Duration off: its verdict as soon as there is one |
| Overall score | pitch 40, rhythm 30, intonation 20, duration 10 | pitch 40, timing 30, duration 10, normalised over the enabled criteria |

At least one criterion must be on. The rule is enforced in the panel, the
controller and the native engine. Free mode has no clock to compare with, so
it grades pitch only; the other two buttons are dimmed there.

## 2. What each criterion does

`EvaluationCriteria` exists in C++ (`practice_types.hpp`), in
`ns_practice_config` (`evaluate_pitch`, `evaluate_timing`,
`evaluate_duration`; ABI 16) and in Dart (`practice_models.dart`). Expected
pitches, onsets and durations always stay in the score model: the clock, the
cursor, rests and measures do not depend on the criteria.

- **Pitch off.** A played note gets the verdict `played`. Any pitch can match
  an expected note; the pitch is only a weak tie-break. No octave resolution
  and no intonation.
- **Timing off.** No timing verdict or error. The search window is doubled (up
  to two beats, at most 1.8 s) and distance only breaks ties, so an off-beat
  note is matched instead of being reported as missed plus extra.
- **Duration off.** No duration verdict or measurement. `align()` does not
  wait for the release. A note finalised while it still sounds is remembered
  by its id, so its later completion is not a second note.

Unchanged: pitch and timing tolerances, confidence threshold, exclusion of
chords and unreliable notation, tie-or-repeat handling (uncertain, never
missed), click rejection, signal-loss handling.

## 3. Scoring

- overall = Σ weight × accuracy / Σ weight over the enabled criteria, minus
  the extra-note penalty (at most 15 points). Pitch + Timing is therefore
  40 : 30 (57 % / 43 %): the existing weights are preserved, not replaced by
  a plain average.
- **Missed notes count once**, against the first enabled criterion (Pitch,
  else Timing, else Duration). Otherwise silence would score 100 % with Pitch
  off.
- **Extra notes** are penalised when Pitch or Timing is on.
- **Intonation** is shown with Pitch as information. It is not one of the
  three criteria, so its default weight is 0. The C API can still give it one.
- Disabled criteria are shown as "Not evaluated".

## 4. Interface

- Three toggle buttons in the evaluation panel: Pitch (note), Timing (timer),
  Duration (hourglass). On: filled and bold. Off: outlined. They wrap on narrow
  screens and are fixed while a session runs.
- A reset button appears when the selection differs from the default.
- Start is disabled, with an explanation, when nothing is selected.
- Green: everything graded is correct. Orange: early/late, or too short/long
  when Duration is on. Red: wrong pitch. Gray: missed. A legend with the
  meaning for the graded criteria is shown in the panel.
- Results, legend, report and export use the criteria the session was started
  with, also when the buttons are changed afterwards.
- The "being evaluated" badge is now three dots; the hourglass means Duration.

## 5. Settings

Saved as `criteria` in `navasync.performance.v1`. Settings saved by earlier
versions contain `evaluateDuration: true` whether or not the user chose it, so
it is ignored: existing users get the new default and keep all other settings.

## 6. Limitations

- Ties are not recognised by OMR: the second of two identical pitches held
  with one attack is "uncertain", not judged.
- Chords and notes of unknown pitch stay excluded, also with Pitch off.
- With Timing off, a missed note is reported up to two beats later.
- A session ends with the score: a last note played after the end is not heard.
- With Pitch off, a tone whose pitch is not detected reliably is "uncertain",
  because its onset is not reliable either.

## 7. Manual test guide

Use a recognised single-line score at a slow tempo with headphones. Open the
Performance Evaluation panel (Guided mode).

1. **Default.** Pitch and Timing are filled, Duration is outlined. Play in time
   but release every note early: all green, 100, Duration "Not evaluated". Hold
   one note over the next bar: it is judged while it sounds and the cursor goes on.
2. **Errors with the default.** A wrong note turns red, a clearly late one
   orange, a skipped one gray.
3. **Pitch only.** Play the right notes loosely around the beat: all green.
4. **Timing only.** Play any single pitch in rhythm (separate attacks): all
   green. Play one late: orange.
5. **Duration only.** Play any pitches at roughly the right time; clip one:
   only that one is orange.
6. **Pitch + Duration, Timing + Duration, all three.** Repeat a clipped note
   and one other error; each is reported only if its criterion is on.
7. **Nothing selected.** Start is disabled and the reason is shown. The reset
   button restores Pitch and Timing.
8. **During a session** the buttons do not react. Close and reopen the
   application: the selection is restored.
9. Repeat 1 and 7 on a phone and a tablet and check that the buttons wrap.
