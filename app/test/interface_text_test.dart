// The application interface is English only. Source-level check of the
// application's own Dart code: every non-ASCII character must be a
// typographic, mathematical or musical symbol, never another script, and
// never a private-use codepoint (icon fonts and SMuFL glyphs are referenced
// through IconData / the renderer, not typed into strings).

import 'dart:io';

import 'package:flutter_test/flutter_test.dart';

bool allowed(int c) =>
    c < 0x80 ||
    (c >= 0xA0 && c <= 0xFF) || // Latin-1 punctuation and signs (×, °, ·)
    (c >= 0x370 && c <= 0x3FF) || // Greek letters used as math symbols (π, µ)
    (c >= 0x2000 && c <= 0x206F) || // general punctuation (— … “ ” •)
    (c >= 0x2190 && c <= 0x22FF) || // arrows and mathematical operators (↔ − ≤)
    (c >= 0x2500 && c <= 0x27BF) || // box drawing, shapes, symbols (● ▸ ⚠ ♭ ♮ ♯ ✓ ✕ ✎)
    (c >= 0x1D100 && c <= 0x1D1FF); // musical symbols (𝄞 𝄢)

void main() {
  test('application-owned text contains no other script and no private-use glyphs', () {
    final offending = <String>[];
    final files = Directory('lib').listSync(recursive: true).whereType<File>().where((f) => f.path.endsWith('.dart'));
    var checked = 0;
    for (final f in files) {
      checked++;
      final lines = f.readAsLinesSync();
      for (var i = 0; i < lines.length; i++) {
        for (final r in lines[i].runes) {
          if (!allowed(r)) {
            offending.add('${f.path}:${i + 1}: U+${r.toRadixString(16).toUpperCase()} '
                '"${String.fromCharCode(r)}"');
          }
        }
      }
    }
    expect(checked, greaterThan(20));
    expect(offending, isEmpty);
  });

  test('the interface language is fixed to English', () {
    final main = File('lib/main.dart').readAsStringSync();
    expect(main, contains("locale: const Locale('en')"));
    expect(main, contains("supportedLocales: const [Locale('en')]"));
    expect(Directory('lib/l10n').existsSync(), isFalse, reason: 'no translations are shipped');
  });
}
