// Test fixtures: synthetic scores produced by the repository's
// navasync-make-sample tool (no binary fixtures are committed). The tool is
// found in the CMake build tree, or through NAVASYNC_MAKE_SAMPLE.

import 'dart:io';

import 'package:path/path.dart' as p;

class Fixtures {
  Fixtures._(this.dir);
  final String dir;

  String get singlePage => p.join(dir, 'sample_scan.png');
  String get multiPagePdf => p.join(dir, 'sample_score.pdf');
  String get corrupt => p.join(dir, 'corrupt.png');

  /// Clean page with known rhythms (treble clef, 4/4, two systems, six
  /// measures); see tests/tools/make_sample.cpp.
  String get followScore => p.join(dir, 'follow_score.png');

  /// Piano grand staff (two systems, barlines across both staves) with
  /// different rhythms in the two staves.
  String get followGrand => p.join(dir, 'follow_grand.png');

  /// Feature 20: [followScore] as a JPEG and as a single-page PDF, three
  /// copies of it in one PDF, and a blank page.
  String get followJpeg => p.join(dir, 'follow_score.jpg');
  String get followPdf => p.join(dir, 'follow_score.pdf');
  String get followPagesPdf => p.join(dir, 'follow_pages.pdf');
  String get blankPage => p.join(dir, 'blank_page.png');

  static Fixtures? _cached;

  static Future<Fixtures> create() async {
    if (_cached != null) return _cached!;
    final tool = _findTool();
    final dir = await Directory.systemTemp.createTemp('navasync_fixtures');
    final r = await Process.run(tool, [dir.path]);
    if (r.exitCode != 0) throw StateError('navasync-make-sample failed: ${r.stderr}');
    await File(p.join(dir.path, 'corrupt.png'))
        .writeAsBytes([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 1, 2, 3]);
    return _cached = Fixtures._(dir.path);
  }

  static String _findTool() {
    final env = Platform.environment['NAVASYNC_MAKE_SAMPLE'];
    if (env != null && File(env).existsSync()) return env;
    var d = p.absolute(Directory.current.path);
    for (var i = 0; i < 6; i++) {
      for (final preset in const ['default', 'debug', 'asan']) {
        final c = p.join(d, 'build', preset, 'tests', 'navasync-make-sample');
        if (File(c).existsSync()) return c;
      }
      d = p.dirname(d);
    }
    throw StateError('navasync-make-sample not found: build the C++ project (cmake --build --preset default) '
        'or set NAVASYNC_MAKE_SAMPLE');
  }
}
