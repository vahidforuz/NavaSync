// Blank score creation and page management: the settings of a blank page
// (navasync.blank_page/1), the score's page list as the engine returns it
// (navasync.pages/1) and the pure helpers the application uses around page
// operations (insertion index, index remapping by stable page id).
//
// A blank page is an engine page without a source image; its staves are the
// engine's inserted staff lines (Step 16.9). There is no second score model.

import 'package:flutter/foundation.dart';

import 'annotations.dart';

/// Staff configuration of a blank page. New configurations (other
/// instruments) are added here and map to the engine's clef list.
enum StaffType {
  grandStaff('grand_staff', 'Piano — Grand Staff', ['treble', 'bass']),
  treble('treble', 'Single Treble Staff', ['treble']),
  bass('bass', 'Single Bass Staff', ['bass']);

  const StaffType(this.id, this.label, this.clefs);
  final String id;
  final String label;
  final List<String> clefs;

  int get staves => clefs.length;

  /// Instruments suggested for the staff type (free text otherwise).
  List<String> get instruments => switch (this) {
        StaffType.grandStaff => const ['Piano', 'Keyboard', 'Harp', 'Organ'],
        StaffType.treble => const ['Violin', 'Flute', 'Oboe', 'Clarinet', 'Trumpet', 'Voice', 'Treble instrument'],
        StaffType.bass => const ['Cello', 'Double Bass', 'Bassoon', 'Trombone', 'Tuba', 'Bass instrument'],
      };

  static StaffType fromId(String? id) =>
      StaffType.values.firstWhere((t) => t.id == id, orElse: () => StaffType.grandStaff);
}

enum ScorePaperSize {
  a4('a4', 'A4', 210, 297),
  letter('letter', 'US Letter', 215.9, 279.4),
  a3('a3', 'A3', 297, 420),
  a5('a5', 'A5', 148, 210),
  legal('legal', 'US Legal', 215.9, 355.6),
  tabloid('tabloid', 'Tabloid', 279.4, 431.8);

  const ScorePaperSize(this.id, this.label, this.widthMm, this.heightMm);
  final String id;
  final String label;
  final double widthMm, heightMm; // portrait

  static ScorePaperSize fromId(String? id) =>
      ScorePaperSize.values.firstWhere((p) => p.id == id, orElse: () => ScorePaperSize.a4);
}

enum PageOrientation {
  portrait('portrait', 'Portrait'),
  landscape('landscape', 'Landscape');

  const PageOrientation(this.id, this.label);
  final String id;
  final String label;

  static PageOrientation fromId(String? id) =>
      id == 'landscape' ? PageOrientation.landscape : PageOrientation.portrait;
}

enum TimeSymbol { numeric, common, cut }

/// Key signatures offered when creating a score (fifths -7..7).
String keySignatureName(int fifths) {
  const majors = ['C♭', 'G♭', 'D♭', 'A♭', 'E♭', 'B♭', 'F', 'C', 'G', 'D', 'A', 'E', 'B', 'F♯', 'C♯'];
  const minors = ['A♭', 'E♭', 'B♭', 'F', 'C', 'G', 'D', 'A', 'E', 'B', 'F♯', 'C♯', 'G♯', 'D♯', 'A♯'];
  final i = fifths.clamp(-7, 7) + 7;
  final count = fifths == 0
      ? 'no sharps or flats'
      : '${fifths.abs()} ${fifths > 0 ? 'sharp' : 'flat'}${fifths.abs() == 1 ? '' : 's'}';
  return '${majors[i]} major / ${minors[i]} minor ($count)';
}

/// Settings of a blank page (engine: navasync.blank_page/1).
@immutable
class BlankPageSettings {
  const BlankPageSettings({
    this.instrument = 'Piano',
    this.staffType = StaffType.grandStaff,
    this.fifths = 0,
    this.beats = 4,
    this.beatType = 4,
    this.timeSymbol = TimeSymbol.numeric,
    this.systems = 4,
    this.measures = 4,
    this.paper = ScorePaperSize.a4,
    this.orientation = PageOrientation.portrait,
  });

  /// The defaults of a new score: piano grand staff (treble and bass), C
  /// major, 4/4, four systems of four measures, A4 portrait.
  static const BlankPageSettings defaults = BlankPageSettings();

  final String instrument;
  final StaffType staffType;
  final int fifths;
  final int beats, beatType;
  final TimeSymbol timeSymbol;
  final int systems, measures;
  final ScorePaperSize paper;
  final PageOrientation orientation;

  static const int maxMeasures = 16;
  static const List<int> beatTypes = [1, 2, 4, 8, 16, 32];

  double get widthMm => orientation == PageOrientation.portrait ? paper.widthMm : paper.heightMm;
  double get heightMm => orientation == PageOrientation.portrait ? paper.heightMm : paper.widthMm;

  /// Systems that fit on the page at the renderer's default size (measured:
  /// six grand staves or twelve single staves on A4 portrait, four and eight
  /// on A4 landscape), scaled by the paper height.
  int get maxSystems {
    final perA4Height = staffType == StaffType.grandStaff ? 6 : 12;
    final perA4Width = staffType == StaffType.grandStaff ? 4 : 8;
    final n = orientation == PageOrientation.portrait
        ? (perA4Height * heightMm / 297).floor()
        : (perA4Width * heightMm / 210).floor();
    return n.clamp(1, 12);
  }

  String get timeLabel => switch (timeSymbol) {
        TimeSymbol.common => 'Common time (4/4)',
        TimeSymbol.cut => 'Cut time (2/2)',
        TimeSymbol.numeric => '$beats/$beatType',
      };

  /// Null when valid, else the reason (the engine checks the same bounds).
  String? validate() {
    if (instrument.trim().isEmpty) return 'Enter an instrument name.';
    if (instrument.length > 64) return 'The instrument name is too long.';
    if (fifths < -7 || fifths > 7) return 'Choose a key signature.';
    if (timeSymbol == TimeSymbol.numeric) {
      if (beats < 1 || beats > 32) return 'The time signature needs 1 to 32 beats.';
      if (!beatTypes.contains(beatType)) return 'The beat unit must be 1, 2, 4, 8, 16 or 32.';
    }
    if (systems < 1 || systems > maxSystems) {
      return 'A ${paper.label} ${orientation.label.toLowerCase()} page holds 1 to $maxSystems systems of this staff type.';
    }
    if (measures < 1 || measures > maxMeasures) return 'A system holds 1 to $maxMeasures measures.';
    return null;
  }

  Map<String, dynamic> toJson() => {
        'instrument': instrument.trim(),
        'staff_type': staffType.id,
        'fifths': fifths,
        'time': {
          'beats': timeSymbol == TimeSymbol.common ? 4 : (timeSymbol == TimeSymbol.cut ? 2 : beats),
          'beat_type': timeSymbol == TimeSymbol.common ? 4 : (timeSymbol == TimeSymbol.cut ? 2 : beatType),
          'symbol': timeSymbol.name,
        },
        'systems': systems,
        'measures': measures,
        'paper': paper.id,
        'orientation': orientation.id,
      };

  factory BlankPageSettings.fromJson(Map<String, dynamic>? j) {
    if (j == null) return defaults;
    final time = j['time'] is Map<String, dynamic> ? j['time'] as Map<String, dynamic> : const <String, dynamic>{};
    int i(Object? v, int d) => v is num ? v.toInt() : d;
    return BlankPageSettings(
      instrument: (j['instrument'] as String?)?.trim().isNotEmpty == true ? j['instrument'] as String : 'Piano',
      staffType: StaffType.fromId(j['staff_type'] as String?),
      fifths: i(j['fifths'], 0).clamp(-7, 7),
      beats: i(time['beats'], 4),
      beatType: i(time['beat_type'], 4),
      timeSymbol: TimeSymbol.values.firstWhere((t) => t.name == time['symbol'], orElse: () => TimeSymbol.numeric),
      systems: i(j['systems'], 4),
      measures: i(j['measures'], 4),
      paper: ScorePaperSize.fromId(j['paper'] as String?),
      orientation: PageOrientation.fromId(j['orientation'] as String?),
    );
  }

  BlankPageSettings copyWith({
    String? instrument,
    StaffType? staffType,
    int? fifths,
    int? beats,
    int? beatType,
    TimeSymbol? timeSymbol,
    int? systems,
    int? measures,
    ScorePaperSize? paper,
    PageOrientation? orientation,
  }) =>
      BlankPageSettings(
        instrument: instrument ?? this.instrument,
        staffType: staffType ?? this.staffType,
        fifths: fifths ?? this.fifths,
        beats: beats ?? this.beats,
        beatType: beatType ?? this.beatType,
        timeSymbol: timeSymbol ?? this.timeSymbol,
        systems: systems ?? this.systems,
        measures: measures ?? this.measures,
        paper: paper ?? this.paper,
        orientation: orientation ?? this.orientation,
      );

  /// The same settings with the systems clamped to what the page holds.
  BlankPageSettings fitted() => copyWith(systems: systems.clamp(1, maxSystems));

  @override
  bool operator ==(Object other) =>
      other is BlankPageSettings &&
      other.instrument == instrument &&
      other.staffType == staffType &&
      other.fifths == fifths &&
      other.beats == beats &&
      other.beatType == beatType &&
      other.timeSymbol == timeSymbol &&
      other.systems == systems &&
      other.measures == measures &&
      other.paper == paper &&
      other.orientation == orientation;

  @override
  int get hashCode =>
      Object.hash(instrument, staffType, fifths, beats, beatType, timeSymbol, systems, measures, paper, orientation);
}

/// A score created in the application (no imported document).
@immutable
class NewScoreSettings {
  const NewScoreSettings({this.title = 'Untitled Score', this.composer = '', this.page = BlankPageSettings.defaults});
  final String title;
  final String composer;
  final BlankPageSettings page;

  String? validate() {
    if (title.trim().isEmpty) return 'Enter a title.';
    if (title.length > 200) return 'The title is too long.';
    if (composer.length > 200) return 'The composer name is too long.';
    return page.validate();
  }

  Map<String, dynamic> toJson() => {
        'title': title.trim(),
        if (composer.trim().isNotEmpty) 'composer': composer.trim(),
        'page': page.toJson(),
      };

  factory NewScoreSettings.fromJson(Map<String, dynamic>? j) => NewScoreSettings(
        title: (j?['title'] as String?)?.trim().isNotEmpty == true ? j!['title'] as String : 'Untitled Score',
        composer: j?['composer'] as String? ?? '',
        page: BlankPageSettings.fromJson(j?['page'] as Map<String, dynamic>?),
      );

  NewScoreSettings copyWith({String? title, String? composer, BlankPageSettings? page}) =>
      NewScoreSettings(title: title ?? this.title, composer: composer ?? this.composer, page: page ?? this.page);
}

/// One page of the score in the engine's order.
@immutable
class ScorePageInfo {
  const ScorePageInfo({
    required this.index,
    required this.uid,
    required this.source,
    required this.blank,
    this.events = 0,
    this.settings,
  });

  factory ScorePageInfo.fromJson(Map<String, dynamic> j) => ScorePageInfo(
        index: (j['index'] as num?)?.toInt() ?? 0,
        uid: (j['uid'] as num?)?.toInt() ?? 0,
        source: (j['source'] as num?)?.toInt() ?? -1,
        blank: j['blank'] as bool? ?? false,
        events: (j['events'] as num?)?.toInt() ?? 0,
        settings: j['settings'] is Map<String, dynamic>
            ? BlankPageSettings.fromJson(j['settings'] as Map<String, dynamic>)
            : null,
      );

  final int index;

  /// Stable identity while pages are inserted, moved and deleted.
  final int uid;

  /// Page of the imported document, or -1 for a page created here.
  final int source;
  final bool blank;

  /// Notes and rests on the page.
  final int events;
  final BlankPageSettings? settings;

  /// What a saved project stores to rebuild the page order.
  Map<String, dynamic> toLayoutJson() =>
      blank ? {'blank': (settings ?? BlankPageSettings.defaults).toJson()} : {'source': source};
}

/// navasync.pages/1: the page list, plus the page history state.
@immutable
class ScorePages {
  const ScorePages({
    this.pages = const [],
    this.blankScore = false,
    this.canUndo = false,
    this.canRedo = false,
    this.undoLabel = '',
    this.redoLabel = '',
    this.label = '',
    this.focus = -1,
  });

  factory ScorePages.fromJson(Map<String, dynamic> j) => ScorePages(
        pages: [
          for (final p in (j['pages'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
            ScorePageInfo.fromJson(p),
        ],
        blankScore: j['blank_score'] as bool? ?? false,
        canUndo: j['can_undo'] as bool? ?? false,
        canRedo: j['can_redo'] as bool? ?? false,
        undoLabel: j['undo_label'] as String? ?? '',
        redoLabel: j['redo_label'] as String? ?? '',
        label: j['label'] as String? ?? '',
        focus: (j['focus'] as num?)?.toInt() ?? -1,
      );

  static const ScorePages empty = ScorePages();

  final List<ScorePageInfo> pages;

  /// A score created in the application (every page blank, no document).
  final bool blankScore;
  final bool canUndo, canRedo;
  final String undoLabel, redoLabel;

  /// The operation's label and the page it brings into view.
  final String label;
  final int focus;

  List<int> get uids => [for (final p in pages) p.uid];
  bool get hasBlankPages => pages.any((p) => p.blank);

  /// True when the order differs from the imported document's (a page was
  /// added, moved, duplicated or deleted): projects then store the order.
  bool get reordered {
    if (pages.any((p) => p.blank)) return true;
    for (var i = 0; i < pages.length; i++) {
      if (pages[i].source != i) return true;
    }
    return false;
  }

  ScorePageInfo? at(int index) => index >= 0 && index < pages.length ? pages[index] : null;

  /// Settings a new page inherits from page [index]: its own for a blank
  /// page, else those of the nearest blank page, else [fallback].
  BlankPageSettings inheritedSettings(int index, BlankPageSettings fallback) {
    final own = at(index)?.settings;
    if (own != null) return own;
    for (var d = 1; d < pages.length; d++) {
      for (final i in [index - d, index + d]) {
        final s = at(i)?.settings;
        if (s != null) return s;
      }
    }
    return fallback;
  }
}

/// Where Add Blank Page puts the new page.
enum BlankPagePosition {
  before('Before the current page'),
  after('After the current page'),
  end('At the end of the score');

  const BlankPagePosition(this.label);
  final String label;

  /// Engine index of the new page.
  int indexFor(int current, int pageCount) => switch (this) {
        BlankPagePosition.before => current.clamp(0, pageCount),
        BlankPagePosition.after => (current + 1).clamp(0, pageCount),
        BlankPagePosition.end => pageCount,
      };
}

/// Old page index → new page index after a page operation, from the stable
/// page ids before and after (null: the page was removed).
class PageRemap {
  PageRemap(List<int> before, List<int> after)
      : _map = {
          for (var i = 0; i < before.length; i++)
            if (after.indexOf(before[i]) case final j when j >= 0) i: j,
        },
        removed = {for (var i = 0; i < before.length; i++) if (!after.contains(before[i])) before[i]: i},
        added = {for (var j = 0; j < after.length; j++) if (!before.contains(after[j])) after[j]: j};

  final Map<int, int> _map;

  /// Removed pages: uid → old index.
  final Map<int, int> removed;

  /// Added (or restored) pages: uid → new index.
  final Map<int, int> added;

  int? operator [](int oldIndex) => _map[oldIndex];
  bool get identity => removed.isEmpty && added.isEmpty && _map.entries.every((e) => e.key == e.value);
}

// --- Page operations: what follows the pages --------------------------------------

/// Page of a layout key `p<page>:<measure id>`, or null.
int? layoutKeyPage(String key) {
  final m = RegExp(r'^p(\d+):').firstMatch(key);
  return m == null ? null : int.tryParse(m.group(1)!);
}

/// [key] with its page replaced by [page].
String layoutKeyOnPage(String key, int page) {
  final colon = key.indexOf(':');
  return colon < 0 ? key : 'p$page${key.substring(colon)}';
}

/// Layout directives (system breaks, per-system measure counts) of pages
/// that were removed, kept to be restored if the removal is undone.
@immutable
class DetachedLayout {
  const DetachedLayout({this.breaks = const [], this.overrides = const {}});
  final List<String> breaks;
  final Map<String, int> overrides;
  bool get isEmpty => breaks.isEmpty && overrides.isEmpty;
}

/// Moves the layout keys of [layout] to the pages' new indices. Keys of
/// removed pages are returned by old page index.
({ScoreLayoutConfigData config, Map<int, DetachedLayout> detached}) remapLayoutKeys(
  ScoreLayoutConfigData layout,
  int? Function(int oldPage) map,
) {
  final breaks = <String>[];
  final overrides = <String, int>{};
  final detachedBreaks = <int, List<String>>{};
  final detachedOverrides = <int, Map<String, int>>{};
  for (final b in layout.breaks) {
    final page = layoutKeyPage(b);
    final to = page == null ? null : map(page);
    if (page == null) {
      breaks.add(b);
    } else if (to == null) {
      (detachedBreaks[page] ??= []).add(b);
    } else {
      breaks.add(layoutKeyOnPage(b, to));
    }
  }
  for (final e in layout.overrides.entries) {
    final page = layoutKeyPage(e.key);
    final to = page == null ? null : map(page);
    if (page == null) {
      overrides[e.key] = e.value;
    } else if (to == null) {
      (detachedOverrides[page] ??= {})[e.key] = e.value;
    } else {
      overrides[layoutKeyOnPage(e.key, to)] = e.value;
    }
  }
  return (
    config: ScoreLayoutConfigData(breaks, overrides),
    detached: {
      for (final p in {...detachedBreaks.keys, ...detachedOverrides.keys})
        p: DetachedLayout(breaks: detachedBreaks[p] ?? const [], overrides: detachedOverrides[p] ?? const {}),
    },
  );
}

/// The page-keyed part of a score layout (breaks and overrides).
@immutable
class ScoreLayoutConfigData {
  const ScoreLayoutConfigData(this.breaks, this.overrides);
  final List<String> breaks;
  final Map<String, int> overrides;
}

/// The annotation on the pages' new indices, or null when its page was
/// removed. Measure and note anchors and scanned page anchors follow their
/// page. A digital page anchor (1-based rendered page) follows its page only
/// when [digitalPagesFollow] (a created score: one rendered page per page).
ScoreAnnotation? remapAnnotationPage(
  ScoreAnnotation a,
  int? Function(int oldPage) map, {
  required bool digitalPagesFollow,
}) {
  if (a.anchor == AnchorKind.page && a.document == 'digital') {
    if (!digitalPagesFollow) return a;
    final to = map(a.page - 1);
    return to == null ? null : (to + 1 == a.page ? a : a.copyWith(page: to + 1));
  }
  // A measure anchor's page is in its key ("p<page>:<measure id>").
  final keyPage = a.anchor == AnchorKind.measure ? layoutKeyPage(a.anchorId) : null;
  final from = keyPage ?? a.page;
  final to = map(from);
  if (to == null) return null;
  if (to == from) return a;
  return a.copyWith(
    page: a.page == from ? to : a.page,
    anchorId: keyPage != null ? layoutKeyOnPage(a.anchorId, to) : a.anchorId,
  );
}
