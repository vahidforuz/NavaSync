// Command-line check: results are printed.
// ignore_for_file: avoid_print

import 'package:navasync_app/src/metronome/tap_tempo.dart';

void main() {
  final tap = TapTempo();
  assert(tap.tap(0) == null);
  assert(tap.tap(500000) == 120);
  assert(tap.tap(1010000) == 119);
  assert(tap.tap(1500000) == 120);
  assert(tap.tap(1510000) == null); // accidental double tap
  assert((tap.tap(2000000)! - 120).abs() <= 2);
  assert(tap.tap(6000000) == null); // pause clears history
  assert(tap.tap(6500000) == 120);
  print('Tap tempo smoothing, invalid interval, and pause reset: passed');
}
