/// Presentation only. Both modes use the same metronome controller and engine.
enum MetronomeDisplayMode {
  simple,
  advanced;

  static MetronomeDisplayMode parse(Object? value) =>
      value == advanced.name ? advanced : simple;
}
