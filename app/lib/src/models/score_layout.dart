// Step 16.7: presentation layout of the digital score (measures per system,
// manual system breaks, per-system overrides, measure numbers). Layout
// never changes musical data: the engine writes it as MusicXML layout
// directives (<print new-system>) and the renderer lays the score out anew.
//
// Measures are named by stable keys "p<scanned page>:<measure id>" (never
// rendered coordinates). Precedence: a manual break always starts a system;
// a system whose first measure has an override holds that many measures;
// otherwise the global count applies; automatic = the renderer fills each
// system (manual breaks are still honoured).

/// Preset choices of the layout panel (0 = automatic).
const List<int> kMeasuresPerSystemPresets = [0, 1, 2, 3, 4, 5, 6, 8];

/// Largest measures per system accepted by the engine.
const int kMaxMeasuresPerSystem = 64;

/// Stable key of a measure (as the engine's measureLayoutKey).
String measureLayoutKey(int page, String measureId) => 'p$page:$measureId';

class ScoreLayoutConfig {
  const ScoreLayoutConfig({
    this.measuresPerSystem = 0,
    this.breaks = const [],
    this.systemOverrides = const {},
    this.measureNumbers = true,
  });

  /// 0 = automatic.
  final int measuresPerSystem;
  final List<String> breaks;
  final Map<String, int> systemOverrides;
  final bool measureNumbers;

  static const automatic = ScoreLayoutConfig();

  bool get isAutomatic => measuresPerSystem == 0 && breaks.isEmpty && systemOverrides.isEmpty;

  /// Whether the engine needs a layout object at all.
  bool get isDefault => isAutomatic && measureNumbers;

  String get label {
    if (measuresPerSystem == 0) return breaks.isEmpty && systemOverrides.isEmpty ? 'Automatic' : 'Automatic with breaks';
    return '$measuresPerSystem measure${measuresPerSystem == 1 ? '' : 's'} per system';
  }

  /// Null when valid, else the reason (same bounds as the engine).
  String? validate() {
    if (measuresPerSystem < 0 || measuresPerSystem > kMaxMeasuresPerSystem) {
      return 'Measures per system must be between 1 and $kMaxMeasuresPerSystem (or automatic).';
    }
    for (final e in systemOverrides.entries) {
      if (e.key.isEmpty) return 'A system override needs a measure.';
      if (e.value < 1 || e.value > kMaxMeasuresPerSystem) {
        return 'A system must hold between 1 and $kMaxMeasuresPerSystem measures.';
      }
    }
    if (breaks.any((b) => b.isEmpty)) return 'A system break needs a measure.';
    return null;
  }

  /// Parses a custom measure count typed by the user (null: invalid).
  static int? parseCustomCount(String text) {
    final v = int.tryParse(text.trim());
    return v != null && v >= 1 && v <= kMaxMeasuresPerSystem ? v : null;
  }

  ScoreLayoutConfig copyWith({
    int? measuresPerSystem,
    List<String>? breaks,
    Map<String, int>? systemOverrides,
    bool? measureNumbers,
  }) =>
      ScoreLayoutConfig(
        measuresPerSystem: measuresPerSystem ?? this.measuresPerSystem,
        breaks: breaks ?? this.breaks,
        systemOverrides: systemOverrides ?? this.systemOverrides,
        measureNumbers: measureNumbers ?? this.measureNumbers,
      );

  /// Automatic layout, keeping the measure-number choice.
  ScoreLayoutConfig reset() => ScoreLayoutConfig(measureNumbers: measureNumbers);

  bool hasBreakAt(String key) => breaks.contains(key);

  ScoreLayoutConfig withBreak(String key) => hasBreakAt(key) ? this : copyWith(breaks: [...breaks, key]);

  ScoreLayoutConfig withoutBreak(String key) => copyWith(breaks: [for (final b in breaks) if (b != key) b]);

  ScoreLayoutConfig withSystemOverride(String firstMeasureKey, int? count) {
    final m = {...systemOverrides};
    if (count == null) {
      m.remove(firstMeasureKey);
    } else {
      m[firstMeasureKey] = count;
    }
    return copyWith(systemOverrides: m);
  }

  /// Moves [key] to the next system: a system starts at it, and the next
  /// system's own manual start is removed so the measure joins it. Uses the
  /// actual rendered systems ([systems]: measure keys per system).
  ScoreLayoutConfig moveToNextSystem(String key, List<List<String>> systems) {
    final i = systems.indexWhere((s) => s.contains(key));
    if (i < 0) return this;
    var c = _explicit(systems).withBreak(key);
    if (i + 1 < systems.length) c = c.withoutBreak(systems[i + 1].first);
    // The measure count of the joined system no longer applies.
    if (i + 1 < systems.length) c = c.withSystemOverride(systems[i + 1].first, null);
    return c;
  }

  /// Moves [key] to the previous system: the system break at it (it must
  /// start its system) is removed, and the measures after it keep their own
  /// system (a break at the next measure).
  ScoreLayoutConfig moveToPreviousSystem(String key, List<List<String>> systems) {
    final i = systems.indexWhere((s) => s.isNotEmpty && s.first == key);
    if (i <= 0) return this;
    var c = _explicit(systems).withoutBreak(key).withSystemOverride(key, null);
    if (systems[i].length > 1) c = c.withBreak(systems[i][1]);
    return c;
  }

  /// The current rendered systems as explicit breaks (so that moving one
  /// measure does not reflow the others), keeping a fixed count automatic
  /// between them.
  ScoreLayoutConfig _explicit(List<List<String>> systems) {
    var c = this;
    for (final s in systems.skip(1)) {
      if (s.isNotEmpty) c = c.withBreak(s.first);
    }
    return c.copyWith(measuresPerSystem: 0);
  }

  Map<String, dynamic>? toRequest() => isDefault
      ? null
      : {
          'measures_per_system': measuresPerSystem,
          'breaks': breaks,
          'system_overrides': systemOverrides,
          'measure_numbers': measureNumbers,
        };

  static ScoreLayoutConfig fromJson(Object? j) {
    if (j is! Map<String, dynamic>) return automatic;
    final c = ScoreLayoutConfig(
      measuresPerSystem: (j['measures_per_system'] as num?)?.toInt() ?? 0,
      breaks: [for (final b in j['breaks'] as List<dynamic>? ?? const []) b.toString()],
      systemOverrides: {
        for (final e in (j['system_overrides'] as Map<String, dynamic>? ?? const {}).entries)
          if (e.value is num) e.key: (e.value as num).toInt()
      },
      measureNumbers: j['measure_numbers'] as bool? ?? true,
    );
    return c.validate() == null ? c : automatic;
  }

  @override
  bool operator ==(Object other) =>
      other is ScoreLayoutConfig &&
      other.measuresPerSystem == measuresPerSystem &&
      other.measureNumbers == measureNumbers &&
      _listEq(other.breaks, breaks) &&
      other.systemOverrides.length == systemOverrides.length &&
      systemOverrides.entries.every((e) => other.systemOverrides[e.key] == e.value);

  @override
  int get hashCode => Object.hash(measuresPerSystem, measureNumbers, Object.hashAll(breaks), systemOverrides.length);
}

bool _listEq(List<String> a, List<String> b) {
  if (a.length != b.length) return false;
  for (var i = 0; i < a.length; i++) {
    if (a[i] != b[i]) return false;
  }
  return true;
}

/// Requested versus actual layout from the render report.
class RenderedLayout {
  const RenderedLayout({
    this.systems = const [],
    this.requestedStarts = const [],
    this.achieved = true,
    this.pageWidth,
    this.requestedPageWidth,
  });

  static RenderedLayout fromReport(Map<String, dynamic>? report) {
    if (report == null) return const RenderedLayout();
    final l = report['layout'] as Map<String, dynamic>? ?? const {};
    List<int> ints(Object? v) => [for (final x in v as List<dynamic>? ?? const []) (x as num).toInt()];
    return RenderedLayout(
      systems: [
        for (final s in (report['systems'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
          (page: (s['page'] as num?)?.toInt() ?? 1, measures: ints(s['measures'])),
      ],
      requestedStarts: ints(l['requested_system_starts']),
      achieved: l['requested_achieved'] as bool? ?? true,
      pageWidth: (l['page_width'] as num?)?.toInt(),
      requestedPageWidth: (l['requested_page_width'] as num?)?.toInt(),
    );
  }

  /// Rendered systems: rendered page and measure columns (1-based).
  final List<({int page, List<int> measures})> systems;
  final List<int> requestedStarts;
  final bool achieved;
  final int? pageWidth;
  final int? requestedPageWidth;

  int get measureCount => systems.fold(0, (n, s) => n + s.measures.length);
  bool get pageWidened => pageWidth != null && requestedPageWidth != null && pageWidth != requestedPageWidth;

  /// Measures per system, e.g. "4, 4, 4, 1".
  String get summary => systems.map((s) => s.measures.length).join(', ');
}
