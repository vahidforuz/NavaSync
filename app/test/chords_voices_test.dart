// Step 17: pure tests of the chord and voice model and requests.
import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/music_edit.dart';
import 'package:navasync_app/src/models/preview.dart';

EditableEvent ev(Map<String, dynamic> j) => EditableEvent.fromJson({
      'kind': 'note',
      'staff_index': 0,
      'measure_id': 'M1',
      'measure_index': 1,
      'order': 0,
      'type': 'quarter',
      ...j,
    });

void main() {
  test('rhythmic fields are read from the engine list', () {
    final e = ev({
      'id': 'N1',
      'voice': 2,
      'onset': '3/2',
      'event_id': 'ev_note_N1',
      'chord_id': 'ev_note_N1',
      'chord_members': ['N1', 'N2', 'N3'],
      'chord_source': 'stem',
      'chord_confidence': 0.9,
      'voice_source': 'manual',
      'voice_confidence': 1,
      'voice_ambiguous': false,
      'manual_voice': true,
      'stem_direction': -1,
    });
    expect(e.voice, 2);
    expect(e.onsetValue, 1.5);
    expect(e.isChord, isTrue);
    expect(e.chordMembers, ['N1', 'N2', 'N3']);
    expect(e.stemDirection, -1);
    expect(rhythmSummary(e), 'Voice 2 (set by hand) · onset 3/2 beats · chord of 3');
    // Older engines without the fields still parse.
    final old = ev({'id': 'N9'});
    expect(old.voice, isNull);
    expect(old.isChord, isFalse);
    expect(old.onsetValue, isNull);
  });

  test('requests for chords and voices', () {
    expect(MusicEditRequests.addToChord('N1', 6, accidental: AccidentalChoice.sharp),
        {'op': 'add_to_chord', 'event': 'N1', 'position': 6, 'accidental': 'sharp'});
    expect(MusicEditRequests.makeChord(['N1', 'N2']), {'op': 'make_chord', 'events': ['N1', 'N2']});
    expect(MusicEditRequests.separateFromChord(['N1']), {'op': 'separate_from_chord', 'events': ['N1']});
    expect(MusicEditRequests.separateFromChord(['N1'], voice: 2)['voice'], 2);
    expect(MusicEditRequests.setVoice(['N1'], 3), {'op': 'set_voice', 'events': ['N1'], 'voice': 3});
    final auto = MusicEditRequests.setVoice(['N1'], null);
    expect(auto.containsKey('voice'), isTrue);
    expect(auto['voice'], isNull);
    expect(MusicEditRequests.insertNote(staff: 0, measureId: 'M', position: 4, type: 'quarter', voice: 2)['voice'], 2);
    expect(MusicEditRequests.insertNote(staff: 0, measureId: 'M', position: 4, type: 'quarter').containsKey('voice'),
        isFalse);
    expect(MusicEditRequests.insertRest(staff: 0, measureId: 'M', type: 'half', voice: 2)['voice'], 2);
  });

  test('chord expansion, voice selection and chord checks', () {
    final events = [
      ev({'id': 'A', 'voice': 1, 'chord_id': 'c', 'chord_members': ['A', 'B']}),
      ev({'id': 'B', 'voice': 1, 'chord_id': 'c', 'chord_members': ['A', 'B']}),
      ev({'id': 'C', 'voice': 2, 'type': 'half'}),
      ev({'id': 'D', 'voice': 1}),
      ev({'id': 'R', 'kind': 'rest', 'voice': 2}),
      ev({'id': 'E', 'voice': 1, 'measure_id': 'M2', 'measure_index': 2}),
    ];
    expect(expandToChords(['B', 'D'], events), ['A', 'B', 'D']);
    expect(eventsOfVoice(events, 2), ['C', 'R']);
    expect(eventsOfVoice(events, 1, staff: 0, measureId: 'M1'), ['A', 'B', 'D']);
    expect(eventsOfVoice(events, null).length, 6);
    EditableEvent by(String id) => events.firstWhere((e) => e.id == id);
    expect(chordProblem([by('D')]), 'Select two or more notes.');
    expect(chordProblem([by('A'), by('D'), by('R')]), 'Rests cannot be part of a chord.');
    expect(chordProblem([by('D'), by('C')]), 'Give the notes one duration first.');
    expect(chordProblem([by('D'), by('E')]), 'Chord notes must be on one staff in one measure.');
    expect(chordProblem([by('A'), by('B')]), 'These notes already form a chord.');
    expect(chordProblem([by('A'), by('D')]), isNull);
    expect(voiceFilterLabel(null), 'All Voices');
    expect(voiceFilterLabel(3), 'Voice 3');
  });

  test('voice colours are a render option that is off by default', () {
    expect(const RenderConfig().toRequest().containsKey('color_voices'), isFalse);
    expect(const RenderConfig().copyWith(colorVoices: true).toRequest()['color_voices'], isTrue);
  });
}
