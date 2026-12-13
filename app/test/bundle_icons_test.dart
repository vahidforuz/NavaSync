// Guard for the "Chinese characters on the toolbar" defect: a Flutter build
// reused a stale tree-shaken MaterialIcons font (from an earlier build) with
// newer code, so icons first used by the newer code had no glyph and the
// system font drew fallback characters for their private-use codepoints.
//
// When a release bundle exists, every Icons.* used in lib/ must have a glyph
// in the bundled icon font. Skipped when no bundle was built.

import 'dart:io';
import 'dart:typed_data';

import 'package:flutter_test/flutter_test.dart';

/// Codepoints of an OpenType font's cmap (formats 4 and 12).
Set<int> cmapOf(Uint8List bytes) {
  final d = ByteData.sublistView(bytes);
  final tables = d.getUint16(4);
  int? base;
  for (var i = 0; i < tables; i++) {
    final r = 12 + 16 * i;
    if (String.fromCharCodes(bytes.sublist(r, r + 4)) == 'cmap') base = d.getUint32(r + 8);
  }
  if (base == null) throw const FormatException('no cmap table');
  final out = <int>{};
  final n = d.getUint16(base + 2);
  for (var i = 0; i < n; i++) {
    final t = base + d.getUint32(base + 4 + 8 * i + 4);
    switch (d.getUint16(t)) {
      case 4:
        final segs = d.getUint16(t + 6) ~/ 2;
        for (var s = 0; s < segs; s++) {
          final end = d.getUint16(t + 14 + 2 * s), start = d.getUint16(t + 16 + 2 * segs + 2 * s);
          if (start == 0xFFFF) continue;
          for (var c = start; c <= end; c++) {
            out.add(c);
          }
        }
      case 12:
        final groups = d.getUint32(t + 12);
        for (var g = 0; g < groups; g++) {
          final r = t + 16 + 12 * g;
          for (var c = d.getUint32(r); c <= d.getUint32(r + 4); c++) {
            out.add(c);
          }
        }
    }
  }
  return out;
}

void main() {
  const bundled = 'build/linux/x64/release/bundle/data/flutter_assets/fonts/MaterialIcons-Regular.otf';
  final root = Platform.environment['FLUTTER_ROOT'];
  final iconsSource = root == null ? null : File('$root/packages/flutter/lib/src/material/icons.dart');

  test('every icon the application uses has a glyph in the built bundle', () {
    final used = <String>{
      for (final f in Directory('lib').listSync(recursive: true).whereType<File>().where((f) => f.path.endsWith('.dart')))
        for (final m in RegExp(r'Icons\.([a-z0-9_]+)').allMatches(f.readAsStringSync())) m.group(1)!,
    };
    final defs = iconsSource!.readAsStringSync();
    final glyphs = cmapOf(File(bundled).readAsBytesSync());
    final missing = <String>[];
    for (final name in used) {
      final m = RegExp('static const IconData $name = IconData\\(\\s*0x([0-9a-f]+)').firstMatch(defs);
      expect(m, isNotNull, reason: 'Icons.$name is not a Flutter icon');
      if (!glyphs.contains(int.parse(m!.group(1)!, radix: 16))) missing.add(name);
    }
    expect(used.length, greaterThan(50));
    expect(missing, isEmpty,
        reason: 'stale tree-shaken icon font: delete app/build/flutter_assets (or run flutter clean) and rebuild');
  },
      skip: !File(bundled).existsSync()
          ? 'no release bundle built'
          : iconsSource == null || !iconsSource.existsSync()
              ? 'Flutter SDK sources not found'
              : false);
}
