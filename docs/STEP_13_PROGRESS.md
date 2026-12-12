# Step 13 progress (key and time signatures)

Branch `feature/13-key-time-signature` (from `feature/12-barline-measure-detection`, Step 12 = `653f791`).

## 13.1 Key signature recognition (native C++) — done

### Completed
- **The 15 key signatures.** 0–7 sharps and 0–7 flats in treble, bass, alto and tenor clefs. Tenor sharps use the low pattern.
- **Order and position validation.** Each member is checked against its standard staff step (±0.65 step). An octave-displaced member gets partial credit.
  - Members out of the standard order → ambiguous.
  - Undetected members are handled by in-order gapped alignment (at least 2 detected) → ambiguous, with a warning.
- **Clefs.** The clef in effect is the last one before the signature; failing that, the clef of the same staff slot in the previous system. If no clef is known, the clef whose positions fit best is used, and the result is ambiguous.
- **Signature vs local accidentals.**
  - Grouping starts within 2.6 d of an anchor (staff start, clef, barline), with gaps ≤ 1.1 d and no notehead in between.
  - A trailing accidental is local if a notehead follows within 0.6 d at its height, or if step 11 linked it to a nearby notehead while it does not fit the next standard position.
  - Trailing members that break the pattern are released.
  - After a single barline, a lone accidental is local.
  - An unknown group of 1–2 accidentals is local.
- **Changes and cancellations.** Leading naturals cancel the previous key; naturals only → C, with `cancelled` = n.
- **Roles.**
  - `initial`;
  - `restatement` (same key at a system start);
  - `change`;
  - `courtesy` (after the last note of a system; takes effect at the next system start, and a mismatch is warned);
  - `repeated` (same key mid-system).
- **Effective keys.** Key segments per staff, and `keyAt(staff, x)`.
- **Warnings.** A missing start signature is carried over with a warning; staves of one system starting in different keys are warned.
- **Unknown and ambiguous signatures are explicit.** Unknown has no `fifths`; alternatives are listed. The mode is never inferred.
- **Manual work is preserved.** `applyKeySignatureContexts` sets the accidentals' `context`:
  - members → key signature, and their automatic notehead links are removed;
  - stray step-11 key-signature guesses → local if linked, else unknown;
  - verified or edited accidentals, and those with manual links, are never changed, and they end a group.

### Files
- `core/include/navasync/recognition/key/key_signature.hpp`, `core/src/recognition/key/key_signature.cpp` (new)
- `core/include/navasync/recognition/symbol_recognition.hpp`, `core/src/recognition/symbol_recognition.cpp`
  - config `key_signature`, result `key_signatures`;
  - runs after the final graph build when the accidental stage is enabled.
- `core/CMakeLists.txt`, `tests/CMakeLists.txt`, `tests/unit/test_key_signature.cpp` (new)

### Decisions
- Signatures are derived from the symbol graph (accidentals, clefs, barlines, noteheads); there is no new image pass and no new `SymbolType`. They are not stored as symbols, only in `SymbolRecognitionResult::key_signatures`, plus the accidentals' `context`.
- No new `RecognitionStage`, which keeps the C ABI and GUI stage lists unchanged for now.
- Ids are `K1…` in reading order (staff, then x). Roles are computed per staff slot within its system, so keys carry across systems of the page. `KeySignatureConfig::initial_fifths` carries a key from earlier pages; the caller sets it.

### Tests (2026-12-12)
- `tests/unit/test_key_signature.cpp`: 68 tests.
  - All 15 keys × 4 clefs.
  - Order, positions and unknown.
  - Local accidentals.
  - Changes, cancellations, courtesy and repeated.
  - Restatement and carried-over keys.
  - Grand staff with clef carry.
  - Manual work preserved.
  - Missing staves or clef.
- Full suite: 389/389 pass (`ctest --preset default -j8`).
- Accidental evaluation (`navasync-evaluate`), Step 11 → now:

| | Step 11 | Now |
|---|---|---|
| Clean: key-signature members labelled | 131/132 | 132/132 |
| Clean: local accidentals not taken for a key | 127/127 | 127/127 |
| Clean: notehead links | 121/121 | 121/121 |
| Noisy (3001+): key-signature members labelled | 111/112 | 112/112 |
| Noisy (3001+): local accidentals | 148/150 | 150/150 |
| Noisy (3001+): notehead links | 145/146 | 145/146 |
| Bach: detected key-zone flats labelled key signature | 6/8 | 5/8 |

  Bach detects only 8 of its 36 key-signature members (a detector limitation), and its clefs are not recognised.
- Key signatures themselves (fifths per staff) are not yet scored on synthetic pages: the generator does not label them.

### Known limitations
- On photographed pages, recognition is limited by the step-11 detector (missed members) and by clefs that are not recognised.
- A single accidental near a staff start with no clef recognised may be read as an ambiguous one-member key.
- Unusual layouts are not supported:
  - signatures split across a line break;
  - non-standard (Bartók-style) signatures;
  - mixed sharps and flats → the group ends at the first type change.
- No JSON export, overlay, C ABI or GUI yet.

## Remaining (13.2+)
1. Time signature recognition (common/cut time, numeric).
2. Musical context: key, time and clef per measure; carry keys across pages (`initial_fifths`).
3. Exports, JSON, overlays.
4. C ABI, Dart FFI, Flutter GUI.
5. Manual signature correction.
6. Evaluation (label key and time signatures in the generator).

## Next task
13.2: native time signature recognition in `core/src/recognition/time/`, reusing `KeySignatureResult` (a time signature follows the key signature) and the measure model. Then add `key_signature.json` / `time_signature.json` export.
