// Blank score creation: page management in the Pages panel (desktop side
// panel and the touch Pages sheet): a header with Add Blank Page and the
// page actions, and the same actions as a context menu on each page
// (right click, or long press on touch).

import 'package:flutter/material.dart';

import '../models/score_pages.dart';
import '../state/app_state.dart';
import 'actions.dart';

enum _PageAction { addAfter, addBefore, addEnd, duplicate, moveUp, moveDown, delete }

List<PopupMenuEntry<_PageAction>> _items(AppState s, int page) {
  final can = s.canManagePages;
  PopupMenuItem<_PageAction> item(_PageAction a, String label, IconData icon, bool enabled, {bool danger = false}) =>
      PopupMenuItem(
        key: ValueKey('page-action-${a.name}'),
        value: a,
        enabled: enabled,
        child: Builder(
          builder: (context) {
            final color = danger && enabled ? Theme.of(context).colorScheme.error : null;
            return Row(children: [
              Icon(icon, size: 20, color: color),
              const SizedBox(width: 12),
              Flexible(child: Text(label, style: TextStyle(color: color))),
            ]);
          },
        ),
      );
  return [
    item(_PageAction.addAfter, 'Add blank page after', Icons.note_add_outlined, can),
    item(_PageAction.addBefore, 'Add blank page before', Icons.post_add_outlined, can),
    item(_PageAction.addEnd, 'Add blank page at the end', Icons.playlist_add_outlined, can),
    const PopupMenuDivider(),
    item(_PageAction.duplicate, 'Duplicate page', Icons.content_copy_outlined, can),
    item(_PageAction.moveUp, 'Move page up', Icons.arrow_upward_rounded, s.canMovePage(-1, page)),
    item(_PageAction.moveDown, 'Move page down', Icons.arrow_downward_rounded, s.canMovePage(1, page)),
    item(_PageAction.delete, 'Delete page…', Icons.delete_outline_rounded, s.canDeletePage, danger: true),
  ];
}

void _run(AppCommands cmd, _PageAction a, int page) {
  switch (a) {
    case _PageAction.addAfter:
      cmd.addBlankPage(position: BlankPagePosition.after, page: page);
    case _PageAction.addBefore:
      cmd.addBlankPage(position: BlankPagePosition.before, page: page);
    case _PageAction.addEnd:
      cmd.addBlankPage(position: BlankPagePosition.end, page: page);
    case _PageAction.duplicate:
      cmd.duplicatePage(page);
    case _PageAction.moveUp:
      cmd.movePage(-1, page);
    case _PageAction.moveDown:
      cmd.movePage(1, page);
    case _PageAction.delete:
      cmd.deletePage(page);
  }
}

/// The page actions for score page [page] as a menu at [position] (global).
Future<void> showPageActionsMenu(BuildContext context, AppState s, int page, Offset position) async {
  final cmd = AppCommands(context);
  final overlay = Overlay.of(context).context.findRenderObject() as RenderBox;
  final a = await showMenu<_PageAction>(
    context: context,
    position: RelativeRect.fromRect(position & const Size(1, 1), Offset.zero & overlay.size),
    items: _items(s, page),
  );
  if (a != null && context.mounted) _run(cmd, a, page);
}

/// Wraps a page tile: right click (desktop) or long press (touch) opens the
/// page actions for [page].
class PageContextMenu extends StatelessWidget {
  const PageContextMenu({super.key, required this.state, required this.page, required this.child});
  final AppState state;
  final int? page;
  final Widget child;

  @override
  Widget build(BuildContext context) {
    final p = page;
    if (p == null || !state.engineAvailable) return child;
    return GestureDetector(
      onSecondaryTapUp: (d) => showPageActionsMenu(context, state, p, d.globalPosition),
      onLongPressStart: (d) => showPageActionsMenu(context, state, p, d.globalPosition),
      child: child,
    );
  }
}

/// The header of the Pages panel: what the page actions apply to, Add
/// Blank Page and a menu with the other actions.
class PageActionsHeader extends StatelessWidget {
  const PageActionsHeader({super.key, required this.state, required this.page});
  final AppState state;

  /// The score page the actions apply to (0-based).
  final int page;

  @override
  Widget build(BuildContext context) {
    final s = state;
    final theme = Theme.of(context);
    final cmd = AppCommands(context);
    final blocked = s.pageOperationBlockedReason;
    return Padding(
      padding: const EdgeInsets.fromLTRB(8, 4, 4, 0),
      child: Row(
        children: [
          Expanded(
            child: Text(
              s.isCreatedScore
                  ? '${s.pageCount} ${s.pageCount == 1 ? 'page' : 'pages'}'
                  : s.scorePages.hasBlankPages
                  ? '${s.pageCount} pages (${s.scorePages.pages.where((p) => p.blank).length} added here)'
                  : '${s.pageCount} ${s.pageCount == 1 ? 'page' : 'pages'}',
              style: theme.textTheme.labelSmall?.copyWith(color: theme.colorScheme.outline),
              overflow: TextOverflow.ellipsis,
            ),
          ),
          IconButton(
            key: const ValueKey('pages-add-blank'),
            tooltip: blocked ?? 'Add blank page after page ${page + 1}',
            visualDensity: VisualDensity.compact,
            icon: const Icon(Icons.note_add_outlined, size: 20),
            onPressed: blocked == null ? () => cmd.addBlankPage(position: BlankPagePosition.after, page: page) : null,
          ),
          PopupMenuButton<_PageAction>(
            key: const ValueKey('pages-actions'),
            tooltip: 'Page ${page + 1} actions',
            icon: const Icon(Icons.more_vert_rounded, size: 20),
            enabled: s.engineAvailable && s.hasDocument,
            itemBuilder: (_) => _items(s, page),
            onSelected: (a) => _run(cmd, a, page),
          ),
        ],
      ),
    );
  }
}
