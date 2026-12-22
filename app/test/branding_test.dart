// Source-level checks of the MaestroVision branding (no widgets): the bundled
// icon, the Linux window title, desktop entry and icon theme files agree on
// one name and one application ID.

import 'dart:io';
import 'dart:typed_data';

import 'package:flutter_test/flutter_test.dart';

(int, int) pngSize(File f) {
  final b = ByteData.sublistView(f.readAsBytesSync());
  expect(b.getUint32(0), 0x89504E47, reason: '${f.path} is a PNG');
  return (b.getUint32(16), b.getUint32(20));
}

void main() {
  final appId = RegExp(r'set\(APPLICATION_ID "([^"]+)"\)')
      .firstMatch(File('linux/CMakeLists.txt').readAsStringSync())!
      .group(1)!;

  test('the icon is bundled as an asset, with its original kept', () {
    expect(File('pubspec.yaml').readAsStringSync(), contains('- assets/icons/'));
    expect(pngSize(File('assets/icons/navasync_icon.png')), (256, 256));
    expect(File('assets/icons/source/Nava_Sync_Waveform_Icon.png').existsSync(), isTrue);
  });

  test('the Linux window is titled MaestroVision and loads the bundled icon', () {
    final runner = File('linux/runner/my_application.cc').readAsStringSync();
    expect(runner, isNot(contains('"navasync_app"')));
    expect(runner, contains('kApplicationName[] = "MaestroVision"'));
    expect(runner, contains('"navasync_icon.png"'));
    expect(runner, contains('gtk_window_set_icon('));
  });

  test('desktop entry and icon theme files match the application ID', () {
    final desktop = File('linux/packaging/$appId.desktop').readAsStringSync();
    expect(desktop, contains('\nName=MaestroVision\n'));
    expect(desktop, contains('\nIcon=$appId\n'));
    expect(desktop, contains('\nStartupWMClass=$appId\n'));
    for (final n in [16, 24, 32, 48, 64, 128, 256, 512]) {
      final f = File('linux/packaging/icons/hicolor/${n}x$n/apps/$appId.png');
      expect(pngSize(f), (n, n), reason: f.path);
    }
  });
}
