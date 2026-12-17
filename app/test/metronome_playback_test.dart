// Metronome Play/Pause/Stop buttons: state mapping, colours and contrast, and
// the controller actions they call (Independent mode, real native clock in
// visual-only mode through Dart FFI; no widgets are built).
import 'dart:math' as math;
import 'dart:ui';

import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/metronome/metronome_controller.dart';
import 'package:navasync_app/src/metronome/playback_controls.dart';
import 'package:shared_preferences/shared_preferences.dart';

double luminance(Color c) {
  double ch(double v) => v <= 0.03928 ? v / 12.92 : math.pow((v + 0.055) / 1.055, 2.4).toDouble();
  return 0.2126 * ch(c.r) + 0.7152 * ch(c.g) + 0.0722 * ch(c.b);
}

double contrast(Color a, Color b) {
  final x = luminance(a), y = luminance(b);
  return (math.max(x, y) + 0.05) / (math.min(x, y) + 0.05);
}

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();
  setUp(() => SharedPreferences.setMockInitialValues({}));

  test('primary button: Play when stopped, Pause when running, Resume when paused', () {
    expect(PrimaryPlayback.of(running: false, paused: false), PrimaryPlayback.start);
    expect(PrimaryPlayback.of(running: true, paused: false), PrimaryPlayback.pause);
    expect(PrimaryPlayback.of(running: true, paused: true), PrimaryPlayback.resume);
    expect(PrimaryPlayback.start.tooltip, 'Start metronome');
    expect(PrimaryPlayback.pause.tooltip, 'Pause metronome');
    expect(PrimaryPlayback.resume.tooltip, 'Resume metronome');
    expect(PrimaryPlayback.resume.isPause, isFalse); // green Play when paused
  });

  test('colours, sizes and contrast', () {
    expect(PlaybackColors.play, const Color(0xFF15803D));
    expect(PlaybackColors.pause, const Color(0xFFD97706));
    expect(PlaybackColors.stop, const Color(0xFFDC2626));
    // White icons: at least 3:1 (graphics) on every button.
    for (final c in [PlaybackColors.play, PlaybackColors.pause, PlaybackColors.stop]) {
      expect(contrast(PlaybackColors.icon, c), greaterThanOrEqualTo(3.0), reason: '$c');
    }
    // The buttons stand out from typical light and dark panel surfaces.
    for (final surface in [const Color(0xFFF7F2FA), const Color(0xFF141218)]) {
      expect(contrast(PlaybackColors.play, surface), greaterThanOrEqualTo(3.0), reason: '$surface');
    }
    const full = PlaybackSizes.full, compact = PlaybackSizes.compact;
    expect(full.primary, inInclusiveRange(44, 48));
    expect(full.primaryIcon, inInclusiveRange(26, 28));
    expect(full.stop, lessThan(full.primary));
    expect(compact.primary, lessThan(full.primary));
    expect(compact.stop, lessThan(compact.primary));
    // Not taller than the slider row (48) of the panel toolbar.
    expect(full.primary, lessThanOrEqualTo(48));
  });

  test('Play, Pause, Resume and Stop drive the existing controller (Independent)', () async {
    final m = MetronomeController();
    await Future<void>.delayed(const Duration(milliseconds: 50));
    m.change((m) {
      m.visualOnly = true;
      m.bpm = 240;
      m.countIn = 0;
    });
    expect(m.followScore, isFalse);
    m.start(); // green Play
    expect(PrimaryPlayback.of(running: m.running, paused: m.paused), PrimaryPlayback.pause);
    await Future<void>.delayed(const Duration(milliseconds: 300));
    expect(m.serial, greaterThan(0));
    m.pause(); // orange Pause
    expect(PrimaryPlayback.of(running: m.running, paused: m.paused), PrimaryPlayback.resume);
    await Future<void>.delayed(const Duration(milliseconds: 100));
    final held = m.serial;
    await Future<void>.delayed(const Duration(milliseconds: 400));
    expect(m.serial, held); // no clicks while paused
    m.resume(); // green Play (Resume)
    await Future<void>.delayed(const Duration(milliseconds: 400));
    expect(m.serial, greaterThan(held));
    expect(m.paused, isFalse);
    m.stop(); // red Stop
    expect(m.running, isFalse);
    expect(PrimaryPlayback.of(running: m.running, paused: m.paused), PrimaryPlayback.start);
    expect(m.bpm, 240); // settings kept
    m.dispose();
  });
}
