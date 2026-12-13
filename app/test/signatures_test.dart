import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/signatures.dart';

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
}
