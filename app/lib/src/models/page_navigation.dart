// Step 16.9: independent pagination of the scanned document and the digital
// score. The scanned pages are fixed by the imported PDF or images; the
// digital pages are whatever the renderer lays out from the current musical
// data and layout settings (more after inserting staff lines, fewer after
// deleting them). The application's page controls (toolbar, PgUp/PgDn,
// status bar, Pages panel) act on the digital pages in Digital score mode
// and on the scanned pages otherwise. Side by side keeps the scanned pages
// on the main controls; the digital pane has its own page controls. Neither
// numbering is mapped onto the other.

import 'package:flutter/foundation.dart';

enum PageSpace {
  /// Pages of the imported document (recognition, overlays).
  scanned,

  /// Pages rendered from the musical data (digital score).
  digital,
}

@immutable
class PageNavigation {
  const PageNavigation(this.space, this.index, this.count);

  /// [digitalPage] is 1-based (as the preview), the others 0-based.
  /// [digitalMode]: the Digital score mode is shown alone; without rendered
  /// pages the controls stay on the scanned pages.
  factory PageNavigation.of({
    required bool digitalMode,
    required int scannedPage,
    required int scannedCount,
    required int digitalPage,
    required int digitalCount,
  }) {
    if (digitalMode && digitalCount > 0) {
      return PageNavigation(PageSpace.digital, (digitalPage - 1).clamp(0, digitalCount - 1), digitalCount);
    }
    return PageNavigation(
      PageSpace.scanned,
      scannedCount == 0 ? 0 : scannedPage.clamp(0, scannedCount - 1),
      scannedCount,
    );
  }

  final PageSpace space;

  /// 0-based index of the shown page.
  final int index;
  final int count;

  bool get isDigital => space == PageSpace.digital;
  bool get canPrevious => index > 0;
  bool get canNext => index < count - 1;

  /// A valid 0-based index for a requested one, or null (no pages).
  int? clamp(int requested) => count == 0 ? null : requested.clamp(0, count - 1);

  /// "Page 2 of 3" / "Digital page 2 of 3".
  String get statusText =>
      count == 0 ? '' : '${isDigital ? 'Digital page' : 'Page'} ${index + 1} of $count';

  String get previousTooltip => isDigital ? 'Previous digital score page (PgUp)' : 'Previous page (PgUp)';
  String get nextTooltip => isDigital ? 'Next digital score page (PgDn)' : 'Next page (PgDn)';

  @override
  bool operator ==(Object other) =>
      other is PageNavigation && other.space == space && other.index == index && other.count == count;
  @override
  int get hashCode => Object.hash(space, index, count);
  @override
  String toString() => 'PageNavigation($space, ${index + 1}/$count)';
}
