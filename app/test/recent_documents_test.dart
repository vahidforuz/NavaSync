// Pure tests of the recent-documents list (no widgets, no platform
// storage: an in-memory store).

import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/state/recent_documents.dart';
import 'package:navasync_app/src/ui/home/home_format.dart';

void main() {
  final t0 = DateTime(2026, 12, 18, 10, 0);

  RecentDocument doc(String path, {String? project, int min = 0, int pages = 1, String? thumb}) =>
      RecentDocument(
        documentPath: path,
        projectPath: project,
        pages: pages,
        openedAt: t0.add(Duration(minutes: min)),
        thumbnail: thumb,
      );

  group('upsert', () {
    test('the newest entry comes first and a reopened score moves up', () {
      var items = <RecentDocument>[];
      items = RecentDocuments.upsert(items, doc('/a.pdf'));
      items = RecentDocuments.upsert(items, doc('/b.png', min: 1));
      items = RecentDocuments.upsert(items, doc('/a.pdf', min: 2));
      expect(items.map((e) => e.key), ['/a.pdf', '/b.png']);
    });

    test('saving a score as a project replaces its unsaved entry', () {
      var items = [doc('/a.pdf', thumb: 'T', pages: 3)];
      items = RecentDocuments.upsert(items, doc('/a.pdf', project: '/a.nvsproj', min: 1, pages: 0));
      expect(items, hasLength(1));
      expect(items.single.key, '/a.nvsproj');
      expect(items.single.isProject, isTrue);
      expect(items.single.thumbnail, 'T', reason: 'the thumbnail is kept');
      expect(items.single.pages, 3, reason: 'a known page count is kept');
    });

    test('a project and an unrelated score stay separate', () {
      var items = [doc('/a.pdf', project: '/p.nvsproj')];
      items = RecentDocuments.upsert(items, doc('/a.pdf', min: 1));
      expect(items.map((e) => e.key), ['/a.pdf', '/p.nvsproj']);
    });

    test('the list is bounded', () {
      var items = <RecentDocument>[];
      for (var i = 0; i < 20; i++) {
        items = RecentDocuments.upsert(items, doc('/s$i.pdf', min: i), maxEntries: 5);
      }
      expect(items, hasLength(5));
      expect(items.first.key, '/s19.pdf');
    });
  });

  group('storage', () {
    test('round trip through JSON', () {
      final items = [doc('/a.pdf', project: '/a.nvsproj', pages: 4, thumb: 'abc'), doc('/b.png', min: -5)];
      final back = RecentDocuments.decode(RecentDocuments.encode(items));
      expect(back.map((e) => e.key), ['/a.nvsproj', '/b.png']);
      expect(back.first.pages, 4);
      expect(back.first.thumbnail, 'abc');
      expect(back.first.openedAt, items.first.openedAt);
    });

    test('corrupt or foreign data is ignored', () {
      expect(RecentDocuments.decode('not json'), isEmpty);
      expect(RecentDocuments.decode('{"a": 1}'), isEmpty);
      final mixed = RecentDocuments.decode('[1, {"document": ""}, {"document": "/x.pdf", "opened": "2026-12-01T10:00:00.000"}]');
      expect(mixed.map((e) => e.key), ['/x.pdf']);
    });

    test('record, thumbnail, remove and clear persist through the store', () async {
      final store = MemoryRecentStore();
      final r = RecentDocuments(store: store);
      await r.record(documentPath: '/a.pdf', pages: 2, now: t0);
      await r.record(documentPath: '/b.pdf', now: t0.add(const Duration(minutes: 1)));
      await r.setThumbnail('/a.pdf', 'PNG');
      expect(r.latest?.key, '/b.pdf');

      final reloaded = RecentDocuments(store: store);
      await reloaded.load();
      expect(reloaded.items.map((e) => e.key), ['/b.pdf', '/a.pdf']);
      expect(reloaded.items.last.thumbnail, 'PNG');

      await reloaded.remove('/b.pdf');
      expect(RecentDocuments.decode(store.value!).map((e) => e.key), ['/a.pdf']);
      await reloaded.clear();
      expect(RecentDocuments.decode(store.value!), isEmpty);
    });

    test('a failing store leaves an empty, usable list', () async {
      final r = RecentDocuments(store: _FailingStore());
      await r.load();
      expect(r.loaded, isTrue);
      await r.record(documentPath: '/a.pdf', now: t0);
      expect(r.items.single.key, '/a.pdf');
    });
  });

  group('labels', () {
    test('kind', () {
      expect(doc('/a.PDF').kindLabel, 'PDF');
      expect(doc('/a.jpg').kindLabel, 'Image');
      expect(doc('/a.pdf', project: '/a.nvsproj').kindLabel, 'Project');
      expect(doc('/dir/My Score.pdf').name, 'My Score');
    });

    test('dates, pages and greeting', () {
      final now = DateTime(2026, 12, 18, 15, 30);
      expect(formatOpened(DateTime(2026, 12, 18, 9, 5), now: now), 'Today, 09:05');
      expect(formatOpened(DateTime(2026, 12, 17, 23, 59), now: now), 'Yesterday, 23:59');
      expect(formatOpened(DateTime(2026, 12, 14), now: now), '4 days ago');
      expect(formatOpened(DateTime(2026, 11, 2), now: now), '2 Nov 2026');
      expect(formatPages(0), '');
      expect(formatPages(1), '1 page');
      expect(formatPages(12), '12 pages');
      expect(greeting(DateTime(2026, 1, 1, 8)), 'Good morning');
      expect(greeting(DateTime(2026, 1, 1, 13)), 'Good afternoon');
      expect(greeting(DateTime(2026, 1, 1, 21)), 'Good evening');
    });
  });
}

class _FailingStore implements RecentStore {
  @override
  Future<String?> read() => Future.error(StateError('no storage'));
  @override
  Future<void> write(String value) => Future.error(StateError('no storage'));
}
