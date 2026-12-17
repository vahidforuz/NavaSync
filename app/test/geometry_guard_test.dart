import 'dart:ui';

import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/geometry/geometry_guard.dart';

void main() {
  test(
    'unavailable geometry is rejected before computing viewer transforms',
    () {
      expect(hasPositiveFiniteSize(const Size(100, 200)), isTrue);
      expect(hasPositiveFiniteSize(Size.zero), isFalse);
      expect(hasPositiveFiniteSize(const Size(double.infinity, 100)), isFalse);
      expect(hasFiniteOffset(const Offset(double.nan, 1)), isFalse);
      expect(hasPositiveFiniteScale(0), isFalse);
      expect(hasPositiveFiniteScale(double.infinity), isFalse);
    },
  );

  test('matrix validation checks every entry and invertibility', () {
    final identity = <double>[1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1];
    expect(hasInvertibleFiniteMatrix(identity, 1), isTrue);
    expect(hasInvertibleFiniteMatrix(identity, 0), isFalse);
    expect(hasFiniteMatrixValues([...identity]..[12] = double.nan), isFalse);
  });
}
