// Command-line check: results are printed.
// ignore_for_file: avoid_print

import 'dart:ffi';

import 'package:navasync_app/src/metronome/native_metronome.dart';

Future<void> main() async {
  assert(sizeOf<NativeMetronomeConfig>() == 160);
  assert(sizeOf<NativeMetronomeState>() == 64);
  assert(sizeOf<NativeFollowMeasure>() == 24);
  final metronome = NativeMetronome();
  try {
    metronome.configure((c) {
      c.bpm = 120;
      c.numerator = c.denominator = 4;
      c.visualOnly = 1;
      c.volume = c.firstLevel = c.beatLevel = c.subLevel = 1;
      c.progressStart = 60;
      c.progressTarget = 120;
      c.progressStep = 5;
      c.progressMeasures = 4;
    });
    metronome.setFollowPlan([
      (length: 4.0, numerator: 4, denominator: 4, compound: false),
      (length: 3.0, numerator: 6, denominator: 8, compound: true),
    ]);
    metronome.setFollowStart(1.0);
    metronome.start();
    await Future<void>.delayed(const Duration(milliseconds: 100));
    final state = metronome.state();
    assert(state.running && !state.audioError && state.serial > 0);
    assert(state.heardQuarters >= 1);
    metronome.pause();
    assert(metronome.state().paused);
    metronome.resume();
    assert(!metronome.state().paused);
    metronome.stop();
    assert(!metronome.state().running);
    print(
      'Metronome FFI layout, follow plan, pause/resume, visual-only start/state/stop: passed',
    );
  } finally {
    metronome.dispose();
  }
}
