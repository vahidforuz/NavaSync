import 'dart:ffi';

import '../lib/src/metronome/native_metronome.dart';

Future<void> main() async {
  assert(sizeOf<NativeMetronomeConfig>() == 160);
  assert(sizeOf<NativeMetronomeState>() == 48);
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
    metronome.start();
    await Future<void>.delayed(const Duration(milliseconds: 100));
    final state = metronome.state();
    assert(state.running && !state.audioError && state.serial > 0);
    metronome.stop();
    assert(!metronome.state().running);
    print('Metronome FFI layout, visual-only start/state/stop: passed');
  } finally {
    metronome.dispose();
  }
}
