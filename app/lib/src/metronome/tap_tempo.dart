/// Recent-interval tap tempo, independent of Flutter and the audio engine.
class TapTempo {
  final List<int> _intervals = [];
  int? _lastMicros;

  int? tap(int micros) {
    final last = _lastMicros;
    _lastMicros = micros;
    if (last == null) return null;
    final interval = micros - last;
    if (interval > 3000000) {
      _intervals.clear();
      return null;
    }
    // 20..300 BPM, with some tolerance so a mistap cannot skew the average.
    if (interval < 180000 || interval > 3200000) return null;
    _intervals.add(interval);
    if (_intervals.length > 6) _intervals.removeAt(0);
    final sorted = [..._intervals]..sort();
    final median = sorted[sorted.length ~/ 2];
    final filtered = _intervals
        .where((v) => (v - median).abs() < median * 0.3)
        .toList();
    if (filtered.isEmpty) return null;
    final mean = filtered.reduce((a, b) => a + b) / filtered.length;
    return (60000000 / mean).round().clamp(20, 300);
  }

  void reset() {
    _lastMicros = null;
    _intervals.clear();
  }
}
