import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/recognition.dart';
import 'package:navasync_app/src/models/signatures.dart';
import 'package:navasync_app/src/project/project_file.dart';

void main() {
  test('native signature JSON retains null values, display and provenance', () {
    final parsed = SignatureRecognitionResult.fromNative(
      {
        'signatures': [
          {
            'id': 'K1',
            'page_id': 'page_001',
            'staff_id': 'staff_001',
            'system_id': 'system_001',
            'measure_id': 'M1',
            'fifths': 2,
            'key_signature': {
              'alterations': {'F': 1, 'C': 1},
            },
            'role': 'courtesy',
            'user_confirmed': true,
            'warnings': <String>[],
          },
        ],
      },
      {
        'signatures': [
          {
            'id': 'T1',
            'page_id': 'page_001',
            'staff_id': 'staff_001',
            'system_id': 'system_001',
            'time_signature': {
              'numerator': null,
              'denominator': null,
              'display_type': 'cut',
            },
            'status': 'unknown',
            'role': 'initial',
          },
        ],
      },
      {
        'contexts': [
          {
            'id': 'C1',
            'page_id': 'page_002',
            'system_id': 'system_001',
            'staff_id': 'staff_001',
            'measure_id': 'M2',
            'context_status': 'conflicting',
            'clef': null,
            'key_signature': null,
            'time_signature': null,
            'key_source': 'P1:K1',
            'conflicts': ['different verified signatures'],
          },
        ],
        'changes': [
          {
            'context_id': 'C1',
            'occurrence_id': 'P1:K1',
            'kind': 'key',
            'role': 'courtesy',
            'applied': false,
          },
        ],
        'warnings': ['context warning'],
      },
      {
        'key_warnings': ['recognition warning'],
      },
    );
    expect(parsed.keys.single.alterations, {'F': 1, 'C': 1});
    expect(parsed.keys.single.courtesy, isTrue);
    expect(parsed.keys.single.userConfirmed, isTrue);
    expect(parsed.times.single.numerator, isNull);
    expect(parsed.times.single.displayType, 'cut');
    expect(parsed.contexts.single.unresolved, isTrue);
    expect(parsed.contexts.single.keySource, 'P1:K1');
    expect(parsed.changes.single.applied, isFalse);
    expect(parsed.warnings, contains('recognition warning'));
  });

  test('pages of projects saved before Step 13 load without signatures', () {
    // A page as written before Step 13: no 'signatures' entry.
    final old = ProjectPage.fromJson({
      'index': 0,
      'status': {'completed': 12},
      'measures': {'format': 'navasync.measures/1'},
    });
    expect(old.signatures, isNull);
    expect(old.toJson().containsKey('signatures'), isFalse);
    // A partial or empty bundle never yields invented values.
    final empty = signaturesFromBundle(<String, dynamic>{});
    expect(empty.keys, isEmpty);
    expect(empty.times, isEmpty);
    expect(empty.contexts, isEmpty);
    // Saved Step 13 results round trip unchanged.
    final bundle = {
      'key_signatures': {'signatures': <Object>[]},
      'musical_context': {'contexts': <Object>[]},
    };
    final saved = ProjectPage.fromJson({'index': 1, 'status': <String, dynamic>{}, 'signatures': bundle});
    expect(saved.toJson()['signatures'], bundle);
  });
}
