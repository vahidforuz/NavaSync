import 'dart:ui';

/// Geometry is unavailable while a page or viewport has no finite extent.
bool hasPositiveFiniteSize(Size size) =>
    size.width.isFinite &&
    size.height.isFinite &&
    size.width > 0 &&
    size.height > 0;

bool hasFiniteOffset(Offset offset) => offset.dx.isFinite && offset.dy.isFinite;

bool hasPositiveFiniteScale(double scale) => scale.isFinite && scale > 0;

bool hasFiniteRect(Rect rect) =>
    rect.left.isFinite &&
    rect.top.isFinite &&
    rect.right.isFinite &&
    rect.bottom.isFinite;

/// Checks values before a Matrix4 reaches a Flutter transformation layer.
bool hasFiniteMatrixValues(Iterable<double> values) {
  var count = 0;
  for (final value in values) {
    if (!value.isFinite) return false;
    count++;
  }
  return count == 16;
}

bool hasInvertibleFiniteMatrix(Iterable<double> values, double determinant) =>
    hasFiniteMatrixValues(values) && determinant.isFinite && determinant != 0;
