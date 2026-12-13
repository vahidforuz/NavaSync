// Step 13 tile: musical contexts counted per status (pure Dart model test).

import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/signatures.dart';

SignatureRecognitionResult _withStatuses(List<String> statuses) => SignatureRecognitionResult.fromNative(
      const {},
      const {},
      {
        'contexts': [
          for (var i = 0; i < statuses.length; ++i) {'id': 'C$i', 'context_status': statuses[i]}
        ]
      },
      const {},
    );

void main() {
  test('contexts are counted per status in a fixed order', () {
    final r = _withStatuses(
        ['inherited', 'resolved', 'conflicting', 'inherited', 'partially_resolved', 'ambiguous', 'bogus']);
    expect(contextStatusSummary(r.contexts), '1 resolved, 2 inherited, 1 partial, 1 ambiguous, 1 conflicting, 1 unknown');
    expect(contextStatusSummary(const []), 'none');
  });

  test('the Step 13 tile reports the status counts, and inherited contexts are not warnings', () {
    final ok = _withStatuses(['resolved', 'inherited', 'inherited']);
    final status = signatureStepStatus(barlines: 'completed', running: false, result: ok);
    expect(status.state, SignatureStepState.completed);
    expect(status.details, contains('3 context(s): 1 resolved, 2 inherited'));

    final mixed = _withStatuses(['resolved', 'conflicting']);
    final warned = signatureStepStatus(barlines: 'completed', running: false, result: mixed);
    expect(warned.state, SignatureStepState.completedWithWarnings);
    expect(warned.details, contains('2 context(s): 1 resolved, 1 conflicting'));
  });

  test('per-field context status is parsed, and absent in older JSON', () {
    final r = SignatureRecognitionResult.fromNative(const {}, const {}, const {
      'contexts': [
        {
          'id': 'C1',
          'context_status': 'conflicting',
          'field_status': {'clef': 'resolved', 'key': 'conflicting', 'time': 'inherited'}
        },
        {'id': 'C2', 'context_status': 'resolved'}
      ]
    }, const {});
    final c = r.contexts.first;
    expect([c.clefStatus, c.keyStatus, c.timeStatus], ['resolved', 'conflicting', 'inherited']);
    expect(r.contexts.last.keyStatus, isNull);
  });
}
