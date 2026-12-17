// Step 16.9: pure tests of the independent scanned / digital pagination
// used by the toolbar, PgUp/PgDn, the status bar and the Pages panel.

import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/models/page_navigation.dart';

PageNavigation nav({bool digital = true, int scanned = 0, int scannedCount = 1, int page = 1, int count = 2}) =>
    PageNavigation.of(
      digitalMode: digital,
      scannedPage: scanned,
      scannedCount: scannedCount,
      digitalPage: page,
      digitalCount: count,
    );

void main() {
  test('digital mode navigates the rendered pages, not the imported ones', () {
    // One imported page, two digital pages after inserting a staff line.
    final first = nav(page: 1, count: 2);
    expect(first.space, PageSpace.digital);
    expect(first.statusText, 'Digital page 1 of 2');
    expect(first.canPrevious, isFalse);
    expect(first.canNext, isTrue);
    final second = nav(page: 2, count: 2);
    expect(second.statusText, 'Digital page 2 of 2');
    expect(second.canNext, isFalse);
    expect(second.canPrevious, isTrue);
    // Direct navigation is clamped to the digital pages.
    expect(second.clamp(7), 1);
    expect(second.clamp(-3), 0);
    // Three digital pages from one imported page.
    expect(nav(page: 3, count: 3).statusText, 'Digital page 3 of 3');
  });

  test('page index stays valid when pages are removed', () {
    // The preview was on page 3; deletions leave one page.
    final n = nav(page: 3, count: 1);
    expect(n.index, 0);
    expect(n.statusText, 'Digital page 1 of 1');
    expect(n.canNext, isFalse);
  });

  test('other modes and an ungenerated digital score use the imported pages', () {
    final scanned = nav(digital: false, scanned: 0, scannedCount: 1, page: 2, count: 3);
    expect(scanned.space, PageSpace.scanned);
    expect(scanned.statusText, 'Page 1 of 1');
    expect(scanned.canNext, isFalse);
    final notRendered = nav(scanned: 1, scannedCount: 4, count: 0);
    expect(notRendered.space, PageSpace.scanned);
    expect(notRendered.statusText, 'Page 2 of 4');
    expect(notRendered.previousTooltip, 'Previous page (PgUp)');
    expect(nav().nextTooltip, 'Next digital score page (PgDn)');
  });

  test('no document', () {
    final none = nav(digital: false, scannedCount: 0, count: 0);
    expect(none.count, 0);
    expect(none.clamp(0), isNull);
    expect(none.statusText, '');
    expect(none.canNext, isFalse);
    expect(none.canPrevious, isFalse);
  });
}
