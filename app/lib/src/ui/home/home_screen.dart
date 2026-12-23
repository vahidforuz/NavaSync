// The home screen of the touch layouts (no document open): import, recent
// scores and projects, the metronome for practice without a score, and the
// settings. Phones and portrait tablets navigate with a bottom bar;
// landscape tablets with a navigation rail. Everything is local: no
// account, server or cloud.

import 'dart:convert';
import 'dart:io' show File;
import 'dart:typed_data';

import 'package:flutter/material.dart';

import '../../metronome/display_mode.dart';
import '../../state/app_state.dart';
import '../../state/recent_documents.dart';
import '../actions.dart';
import '../app_scope.dart';
import '../design/components.dart';
import '../design/tokens.dart';
import '../parameters_dialog.dart';
import '../pitch_lab/pitch_lab_screen.dart' show openPitchLab;
import '../practice/practice_bar.dart';
import '../responsive/form_factor.dart';
import '../workspace.dart' show showAboutNavaSync, showShortcutsDialog;
import 'home_format.dart';

enum HomeTab {
  home('Home', Icons.home_outlined, Icons.home_rounded),
  library('Library', Icons.library_music_outlined, Icons.library_music_rounded),
  practice('Practice', Icons.av_timer_outlined, Icons.av_timer_rounded),
  settings('Settings', Icons.settings_outlined, Icons.settings_rounded);

  const HomeTab(this.label, this.icon, this.selectedIcon);
  final String label;
  final IconData icon, selectedIcon;
}

class HomeScreen extends StatefulWidget {
  const HomeScreen({super.key, required this.commands});
  final AppCommands commands;

  @override
  State<HomeScreen> createState() => _HomeScreenState();
}

class _HomeScreenState extends State<HomeScreen> {
  HomeTab _tab = HomeTab.home;

  @override
  void didChangeDependencies() {
    super.didChangeDependencies();
    AppScope.read(context).recents.load();
  }

  void _go(HomeTab t) => setState(() => _tab = t);

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    return LayoutBuilder(
      builder: (context, box) {
        final layout = TouchLayout.of(box.biggest);
        final body = ListenableBuilder(
          listenable: s.recents,
          builder: (context, _) => AnimatedSwitcher(
            duration: NavaMotion.of(context, NavaMotion.normal),
            child: KeyedSubtree(
              key: ValueKey(_tab),
              child: switch (_tab) {
                HomeTab.home => _HomeTab(
                  state: s,
                  commands: widget.commands,
                  onTab: _go,
                ),
                HomeTab.library => _LibraryTab(
                  state: s,
                  commands: widget.commands,
                ),
                HomeTab.practice => _PracticeTab(state: s),
                HomeTab.settings => _SettingsTab(state: s),
              },
            ),
          ),
        );
        if (layout.usesRail) {
          return Scaffold(
            body: Row(
              children: [
                NavigationRail(
                  key: const ValueKey('home-rail'),
                  selectedIndex: _tab.index,
                  labelType: NavigationRailLabelType.all,
                  groupAlignment: -0.85,
                  leading: const Padding(
                    padding: EdgeInsets.symmetric(vertical: 12),
                    child: NavaLogo(size: 44),
                  ),
                  onDestinationSelected: (i) => _go(HomeTab.values[i]),
                  destinations: [
                    for (final t in HomeTab.values)
                      NavigationRailDestination(
                        icon: Icon(t.icon),
                        selectedIcon: Icon(t.selectedIcon),
                        label: Text(t.label),
                      ),
                  ],
                ),
                Expanded(child: SafeArea(left: false, child: body)),
              ],
            ),
          );
        }
        return Scaffold(
          body: SafeArea(bottom: false, child: body),
          bottomNavigationBar: MediaQuery.withClampedTextScaling(
            maxScaleFactor: 1.3,
            child: NavigationBar(
              key: const ValueKey('home-nav'),
              selectedIndex: _tab.index,
              onDestinationSelected: (i) => _go(HomeTab.values[i]),
              destinations: [
                for (final t in HomeTab.values)
                  NavigationDestination(
                    icon: Icon(t.icon),
                    selectedIcon: Icon(t.selectedIcon),
                    label: t.label,
                  ),
              ],
            ),
          ),
        );
      },
    );
  }
}

/// Centred content of readable width with page padding.
class _Page extends StatelessWidget {
  const _Page({required this.children, this.maxWidth = 1040});
  final List<Widget> children;
  final double maxWidth;

  @override
  Widget build(BuildContext context) => LayoutBuilder(
    builder: (context, box) {
      final pad = box.maxWidth < 600 ? NavaSpace.lg : NavaSpace.xxl;
      return ListView(
        padding: EdgeInsets.fromLTRB(pad, NavaSpace.lg, pad, NavaSpace.xxl),
        children: [
          Center(
            child: ConstrainedBox(
              constraints: BoxConstraints(maxWidth: maxWidth),
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.stretch,
                children: children,
              ),
            ),
          ),
        ],
      );
    },
  );
}

// =============================================================================
// Home
// =============================================================================

class _HomeTab extends StatelessWidget {
  const _HomeTab({
    required this.state,
    required this.commands,
    required this.onTab,
  });
  final AppState state;
  final AppCommands commands;
  final ValueChanged<HomeTab> onTab;

  @override
  Widget build(BuildContext context) {
    final s = state;
    final theme = Theme.of(context);
    final cmd = commands;
    final idle = s.canImport && s.engineAvailable;
    final recents = s.recents.items;
    final latest = s.recents.latest;
    final pdf = s.engine?.pdfSupported ?? false;
    return _Page(
      children: [
        Row(
          children: [
            const NavaWordmark(),
            const Spacer(),
            IconButton(
              tooltip: 'Settings',
              icon: const Icon(Icons.settings_outlined),
              onPressed: () => onTab(HomeTab.settings),
            ),
          ],
        ),
        const SizedBox(height: NavaSpace.xl),
        Text(greeting(DateTime.now()), style: theme.textTheme.headlineMedium),
        const SizedBox(height: 4),
        Text(
          'Read, edit, annotate and practice your scores.',
          style: theme.textTheme.bodyLarge?.copyWith(
            color: theme.colorScheme.onSurfaceVariant,
          ),
        ),
        const SizedBox(height: NavaSpace.lg),
        if (s.engineLoadError != null)
          _Notice(
            icon: Icons.memory,
            accent: ModeAccent.danger,
            text:
                'The MaestroVision engine could not be loaded: ${s.engineLoadError}',
          ),
        if (s.lastError != null)
          _Notice(
            icon: Icons.error_outline_rounded,
            accent: ModeAccent.danger,
            text: s.lastError!,
          ),
        _ImportHero(
          enabled: idle,
          onImport: () => cmd.openDocument(),
          onNewScore: () => cmd.newScore(),
        ),
        const SizedBox(height: NavaSpace.md),
        LayoutBuilder(
          builder: (context, box) {
            final cols = box.maxWidth >= 720 ? 4 : 2;
            final actions = [
              _QuickAction(
                key: const ValueKey('home-import-pdf'),
                icon: Icons.picture_as_pdf_outlined,
                accent: ModeAccent.danger,
                title: 'Import PDF',
                subtitle: pdf
                    ? 'A score as a PDF'
                    : 'Not available in this build',
                onTap: idle && pdf ? cmd.importPdf : null,
              ),
              _QuickAction(
                key: const ValueKey('home-import-image'),
                icon: Icons.image_outlined,
                accent: ModeAccent.annotate,
                title: 'Import image',
                subtitle: 'PNG, JPEG, TIFF or BMP',
                onTap: idle ? cmd.importImage : null,
              ),
              _QuickAction(
                key: const ValueKey('home-open-project'),
                icon: Icons.inventory_2_outlined,
                accent: ModeAccent.edit,
                title: 'Open project',
                subtitle: 'A saved MaestroVision project',
                onTap: idle ? () => cmd.openProject() : null,
              ),
              _QuickAction(
                key: const ValueKey('home-continue'),
                icon: Icons.play_circle_outline_rounded,
                accent: ModeAccent.practice,
                title: 'Continue',
                subtitle: latest == null ? 'No recent session' : latest.name,
                onTap: idle && latest != null
                    ? () => _open(context, s, cmd, latest)
                    : null,
              ),
            ];
            return _Grid(
              columns: cols,
              spacing: NavaSpace.md,
              children: actions,
            );
          },
        ),
        SectionTitle(
          'Recent scores',
          trailing: recents.length > 4
              ? TextButton(
                  onPressed: () => onTab(HomeTab.library),
                  child: const Text('See all'),
                )
              : null,
        ),
        if (recents.isEmpty)
          _EmptyRecents(onImport: idle ? () => cmd.openDocument() : null)
        else
          _DocumentGrid(
            items: recents.take(4).toList(),
            state: s,
            commands: cmd,
          ),
        const SectionTitle('Practice'),
        NavaCard(
          key: const ValueKey('home-practice-card'),
          onTap: () => onTab(HomeTab.practice),
          semanticsLabel: 'Open the metronome',
          child: Row(
            children: [
              const IconBadge(
                icon: Icons.av_timer_rounded,
                accent: ModeAccent.practice,
                size: 52,
              ),
              const SizedBox(width: NavaSpace.lg),
              Expanded(
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  children: [
                    Text('Metronome', style: theme.textTheme.titleMedium),
                    Text(
                      'Practice with a steady beat, tap tempo and accents. '
                      'Open a score to follow it.',
                      style: theme.textTheme.bodySmall?.copyWith(
                        color: theme.colorScheme.onSurfaceVariant,
                      ),
                    ),
                  ],
                ),
              ),
              Icon(
                Icons.chevron_right_rounded,
                color: theme.colorScheme.onSurfaceVariant,
              ),
            ],
          ),
        ),
        const SizedBox(height: NavaSpace.md),
        const PitchLabCard(),
      ],
    );
  }
}

/// Opens the Pitch Detection Lab (no score needed).
class PitchLabCard extends StatelessWidget {
  const PitchLabCard({super.key});

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    return NavaCard(
      key: const ValueKey('home-pitch-lab-card'),
      onTap: () => openPitchLab(context),
      semanticsLabel: 'Open the Pitch Detection Lab',
      child: Row(
        children: [
          const IconBadge(
            icon: Icons.graphic_eq_rounded,
            accent: ModeAccent.edit,
            size: 52,
          ),
          const SizedBox(width: NavaSpace.lg),
          Expanded(
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                Text('Pitch Detection Lab', style: theme.textTheme.titleMedium),
                Text(
                  'Play or sing a note: see its name, frequency and tuning '
                  'live from the microphone.',
                  style: theme.textTheme.bodySmall?.copyWith(
                    color: theme.colorScheme.onSurfaceVariant,
                  ),
                ),
              ],
            ),
          ),
          Icon(
            Icons.chevron_right_rounded,
            color: theme.colorScheme.onSurfaceVariant,
          ),
        ],
      ),
    );
  }
}

class _ImportHero extends StatelessWidget {
  const _ImportHero({
    required this.enabled,
    required this.onImport,
    required this.onNewScore,
  });
  final bool enabled;
  final VoidCallback onImport;

  /// Blank score creation: a score written here, without a scan.
  final VoidCallback onNewScore;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final dark = theme.brightness == Brightness.dark;
    return Container(
      decoration: BoxDecoration(
        borderRadius: BorderRadius.circular(NavaRadii.xl),
        color: dark ? const Color(0xFF1E1B4B) : const Color(0xFFEEF2FF),
        border: Border.all(
          color: NavaColors.indigo.withValues(alpha: dark ? 0.5 : 0.25),
        ),
      ),
      padding: const EdgeInsets.all(NavaSpace.xl),
      child: LayoutBuilder(
        builder: (context, box) {
          final wide = box.maxWidth >= 560;
          final text = Column(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: [
              Text(
                'Bring a score to life',
                style: theme.textTheme.titleLarge?.copyWith(
                  fontWeight: FontWeight.w800,
                ),
              ),
              const SizedBox(height: 6),
              Text(
                'Import a PDF or a photo of sheet music: MaestroVision recognises the notes '
                'on this device. Or start a new score on blank staff paper. Then read, edit, '
                'annotate and practice.',
                style: theme.textTheme.bodyMedium?.copyWith(
                  color: theme.colorScheme.onSurfaceVariant,
                ),
              ),
            ],
          );
          final button = FilledButton.icon(
            key: const ValueKey('home-import'),
            onPressed: enabled ? onImport : null,
            style: FilledButton.styleFrom(
              minimumSize: const Size(0, 56),
              padding: const EdgeInsets.symmetric(horizontal: 28),
              textStyle: theme.textTheme.titleMedium?.copyWith(
                fontWeight: FontWeight.w700,
              ),
            ),
            icon: const Icon(Icons.add_rounded),
            label: const Text('Import Score'),
          );
          final newScore = OutlinedButton.icon(
            key: const ValueKey('home-new-score'),
            onPressed: enabled ? onNewScore : null,
            style: OutlinedButton.styleFrom(
              minimumSize: const Size(0, 56),
              padding: const EdgeInsets.symmetric(horizontal: 24),
              textStyle: theme.textTheme.titleMedium?.copyWith(
                fontWeight: FontWeight.w700,
              ),
            ),
            icon: const Icon(Icons.note_add_outlined),
            label: const Text('New Score'),
          );
          return wide
              ? Row(
                  children: [
                    Expanded(child: text),
                    const SizedBox(width: NavaSpace.xl),
                    Column(
                      mainAxisSize: MainAxisSize.min,
                      crossAxisAlignment: CrossAxisAlignment.stretch,
                      children: [
                        button,
                        const SizedBox(height: NavaSpace.sm),
                        newScore,
                      ],
                    ),
                  ],
                )
              : Column(
                  crossAxisAlignment: CrossAxisAlignment.stretch,
                  children: [
                    text,
                    const SizedBox(height: NavaSpace.lg),
                    button,
                    const SizedBox(height: NavaSpace.sm),
                    newScore,
                  ],
                );
        },
      ),
    );
  }
}

class _QuickAction extends StatelessWidget {
  const _QuickAction({
    super.key,
    required this.icon,
    required this.accent,
    required this.title,
    required this.subtitle,
    required this.onTap,
  });
  final IconData icon;
  final ModeAccent accent;
  final String title, subtitle;
  final VoidCallback? onTap;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final enabled = onTap != null;
    return Opacity(
      opacity: enabled ? 1 : 0.55,
      child: NavaCard(
        onTap: onTap,
        semanticsLabel: '$title. $subtitle',
        padding: const EdgeInsets.all(NavaSpace.md),
        child: Row(
          children: [
            IconBadge(icon: icon, accent: accent),
            const SizedBox(width: NavaSpace.md),
            Expanded(
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  Text(
                    title,
                    maxLines: 1,
                    overflow: TextOverflow.ellipsis,
                    style: theme.textTheme.titleSmall,
                  ),
                  Text(
                    subtitle,
                    maxLines: 1,
                    overflow: TextOverflow.ellipsis,
                    style: theme.textTheme.bodySmall?.copyWith(
                      color: theme.colorScheme.onSurfaceVariant,
                    ),
                  ),
                ],
              ),
            ),
          ],
        ),
      ),
    );
  }
}

class _Notice extends StatelessWidget {
  const _Notice({required this.icon, required this.accent, required this.text});
  final IconData icon;
  final ModeAccent accent;
  final String text;

  @override
  Widget build(BuildContext context) => Padding(
    padding: const EdgeInsets.only(bottom: NavaSpace.md),
    child: NavaCard(
      color: accent.container(context),
      child: Row(
        children: [
          Icon(icon, color: accent.foreground(context)),
          const SizedBox(width: NavaSpace.md),
          Expanded(
            child: SelectableText(
              text,
              style: TextStyle(
                color: accent.foreground(context),
                fontWeight: FontWeight.w600,
              ),
            ),
          ),
        ],
      ),
    ),
  );
}

class _EmptyRecents extends StatelessWidget {
  const _EmptyRecents({required this.onImport});
  final VoidCallback? onImport;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    return NavaCard(
      padding: const EdgeInsets.all(NavaSpace.xl),
      child: Column(
        children: [
          Icon(
            Icons.library_music_outlined,
            size: 48,
            color: theme.colorScheme.primary,
          ),
          const SizedBox(height: NavaSpace.sm),
          Text('No scores yet', style: theme.textTheme.titleMedium),
          const SizedBox(height: 4),
          Text(
            'Scores and projects you open appear here.',
            textAlign: TextAlign.center,
            style: theme.textTheme.bodySmall?.copyWith(
              color: theme.colorScheme.onSurfaceVariant,
            ),
          ),
          const SizedBox(height: NavaSpace.md),
          OutlinedButton.icon(
            onPressed: onImport,
            icon: const Icon(Icons.add_rounded),
            label: const Text('Import your first score'),
          ),
        ],
      ),
    );
  }
}

// =============================================================================
// Documents
// =============================================================================

Future<void> _open(
  BuildContext context,
  AppState s,
  AppCommands cmd,
  RecentDocument r,
) async {
  final ok = await cmd.openRecent(r);
  if (!ok && context.mounted) {
    final remove = await showDialog<bool>(
      context: context,
      builder: (c) => AlertDialog(
        title: const Text('File not found'),
        content: Text('${r.key}\n\nRemove it from the recent list?'),
        actions: [
          TextButton(
            onPressed: () => Navigator.pop(c, false),
            child: const Text('Keep'),
          ),
          FilledButton(
            onPressed: () => Navigator.pop(c, true),
            child: const Text('Remove'),
          ),
        ],
      ),
    );
    if (remove == true) await s.recents.remove(r.key);
  }
}

/// A simple responsive grid (fixed columns, natural heights).
class _Grid extends StatelessWidget {
  const _Grid({
    required this.columns,
    required this.children,
    this.spacing = NavaSpace.lg,
  });
  final int columns;
  final double spacing;
  final List<Widget> children;

  @override
  Widget build(BuildContext context) {
    final rows = <Widget>[];
    for (var i = 0; i < children.length; i += columns) {
      final row = <Widget>[];
      for (var j = 0; j < columns; j++) {
        if (j > 0) row.add(SizedBox(width: spacing));
        row.add(
          Expanded(
            child: i + j < children.length ? children[i + j] : const SizedBox(),
          ),
        );
      }
      if (rows.isNotEmpty) rows.add(SizedBox(height: spacing));
      rows.add(
        IntrinsicHeight(
          child: Row(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: row,
          ),
        ),
      );
    }
    return Column(children: rows);
  }
}

class _DocumentGrid extends StatelessWidget {
  const _DocumentGrid({
    required this.items,
    required this.state,
    required this.commands,
  });
  final List<RecentDocument> items;
  final AppState state;
  final AppCommands commands;

  @override
  Widget build(BuildContext context) => LayoutBuilder(
    builder: (context, box) {
      final cols = box.maxWidth >= 900
          ? 4
          : box.maxWidth >= 640
          ? 3
          : 2;
      return _Grid(
        columns: cols,
        children: [
          for (final r in items)
            DocumentCard(
              key: ValueKey('recent-${r.key}'),
              document: r,
              onOpen: state.running
                  ? null
                  : () => _open(context, state, commands, r),
              onRemove: () => state.recents.remove(r.key),
            ),
        ],
      );
    },
  );
}

/// One recent score or project: thumbnail, name, date, pages, status and
/// more options.
class DocumentCard extends StatelessWidget {
  const DocumentCard({
    super.key,
    required this.document,
    required this.onOpen,
    required this.onRemove,
  });
  final RecentDocument document;
  final VoidCallback? onOpen;
  final VoidCallback onRemove;

  static final Map<String, Uint8List> _decoded = {};

  static Uint8List? _bytes(String? base64) {
    if (base64 == null) return null;
    final cached = _decoded[base64];
    if (cached != null) return cached;
    try {
      if (_decoded.length > 40) _decoded.clear();
      return _decoded[base64] = base64Decode(base64);
    } on FormatException {
      return null;
    }
  }

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final r = document;
    final exists = File(r.key).existsSync();
    final bytes = _bytes(r.thumbnail);
    final meta = [
      r.kindLabel,
      if (r.pages > 0) formatPages(r.pages),
    ].join(' · ');
    final (String status, ModeAccent accent, IconData icon) = !exists
        ? ('Missing', ModeAccent.danger, Icons.link_off_rounded)
        : r.isProject
        ? ('Saved', ModeAccent.practice, Icons.cloud_done_outlined)
        : ('Not saved', ModeAccent.read, Icons.description_outlined);
    return NavaCard(
      onTap: onOpen,
      padding: EdgeInsets.zero,
      semanticsLabel:
          '${r.name}, $meta, ${formatOpened(r.openedAt, now: DateTime.now())}, $status',
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          AspectRatio(
            aspectRatio: 4 / 3,
            child: Container(
              color: NavaColors.canvas(theme.brightness),
              padding: const EdgeInsets.fromLTRB(16, 12, 16, 0),
              child: Container(
                decoration: BoxDecoration(
                  color: NavaColors.paper,
                  borderRadius: const BorderRadius.vertical(
                    top: Radius.circular(6),
                  ),
                  boxShadow: navaShadow(context, strength: 0.4),
                ),
                clipBehavior: Clip.antiAlias,
                child: bytes != null
                    ? Image.memory(
                        bytes,
                        fit: BoxFit.cover,
                        alignment: Alignment.topCenter,
                        gaplessPlayback: true,
                        excludeFromSemantics: true,
                      )
                    : const Center(
                        child: Icon(
                          Icons.music_note_rounded,
                          size: 40,
                          color: NavaColors.slate300,
                        ),
                      ),
              ),
            ),
          ),
          Padding(
            padding: const EdgeInsets.fromLTRB(12, 10, 0, 10),
            child: Row(
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                Expanded(
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [
                      Text(
                        r.name,
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: theme.textTheme.titleSmall,
                      ),
                      const SizedBox(height: 2),
                      Text(
                        formatOpened(r.openedAt, now: DateTime.now()),
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: theme.textTheme.bodySmall?.copyWith(
                          color: theme.colorScheme.onSurfaceVariant,
                        ),
                      ),
                      Text(
                        meta,
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: theme.textTheme.bodySmall?.copyWith(
                          color: theme.colorScheme.onSurfaceVariant,
                        ),
                      ),
                      const SizedBox(height: 6),
                      Row(
                        children: [
                          Icon(
                            icon,
                            size: 14,
                            color: accent.foreground(context),
                          ),
                          const SizedBox(width: 4),
                          Flexible(
                            child: Text(
                              status,
                              maxLines: 1,
                              overflow: TextOverflow.ellipsis,
                              style: theme.textTheme.labelSmall?.copyWith(
                                color: accent.foreground(context),
                                fontWeight: FontWeight.w700,
                              ),
                            ),
                          ),
                        ],
                      ),
                    ],
                  ),
                ),
                PopupMenuButton<String>(
                  tooltip: 'More options for ${r.name}',
                  icon: const Icon(Icons.more_vert_rounded),
                  onSelected: (v) {
                    switch (v) {
                      case 'open':
                        onOpen?.call();
                      case 'remove':
                        onRemove();
                      case 'details':
                        showDialog<void>(
                          context: context,
                          builder: (c) => AlertDialog(
                            title: Text(r.name),
                            content: SelectableText(
                              [
                                if (r.isProject) 'Project: ${r.projectPath}',
                                'Score: ${r.documentPath}',
                                if (r.pages > 0) 'Pages: ${r.pages}',
                                'Last opened: ${formatOpened(r.openedAt, now: DateTime.now())}',
                                if (!exists) 'The file was moved or deleted.',
                              ].join('\n'),
                            ),
                            actions: [
                              TextButton(
                                onPressed: () => Navigator.pop(c),
                                child: const Text('Close'),
                              ),
                            ],
                          ),
                        );
                    }
                  },
                  itemBuilder: (_) => [
                    PopupMenuItem(
                      value: 'open',
                      enabled: onOpen != null,
                      child: const Text('Open'),
                    ),
                    const PopupMenuItem(
                      value: 'details',
                      child: Text('Details'),
                    ),
                    const PopupMenuItem(
                      value: 'remove',
                      child: Text('Remove from recent'),
                    ),
                  ],
                ),
              ],
            ),
          ),
        ],
      ),
    );
  }
}

// =============================================================================
// Library
// =============================================================================

enum _Filter { all, projects, scores }

class _LibraryTab extends StatefulWidget {
  const _LibraryTab({required this.state, required this.commands});
  final AppState state;
  final AppCommands commands;

  @override
  State<_LibraryTab> createState() => _LibraryTabState();
}

class _LibraryTabState extends State<_LibraryTab> {
  final _search = TextEditingController();
  _Filter _filter = _Filter.all;

  @override
  void dispose() {
    _search.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final s = widget.state;
    final cmd = widget.commands;
    final theme = Theme.of(context);
    final idle = s.canImport && s.engineAvailable;
    final q = _search.text.trim().toLowerCase();
    final items = [
      for (final r in s.recents.items)
        if ((_filter == _Filter.all ||
                (_filter == _Filter.projects) == r.isProject) &&
            (q.isEmpty || r.name.toLowerCase().contains(q)))
          r,
    ];
    return _Page(
      children: [
        Row(
          children: [
            Expanded(
              child: Text('Library', style: theme.textTheme.headlineMedium),
            ),
            OutlinedButton.icon(
              key: const ValueKey('library-new-score'),
              onPressed: idle ? () => cmd.newScore() : null,
              icon: const Icon(Icons.note_add_outlined),
              label: const Text('New Score'),
            ),
            const SizedBox(width: NavaSpace.sm),
            FilledButton.icon(
              onPressed: idle ? () => cmd.openDocument() : null,
              icon: const Icon(Icons.add_rounded),
              label: const Text('Import'),
            ),
          ],
        ),
        const SizedBox(height: NavaSpace.lg),
        TextField(
          controller: _search,
          onChanged: (_) => setState(() {}),
          decoration: InputDecoration(
            hintText: 'Search your scores',
            prefixIcon: const Icon(Icons.search_rounded),
            filled: true,
            fillColor: theme.colorScheme.surfaceContainerLowest,
            suffixIcon: _search.text.isEmpty
                ? null
                : IconButton(
                    tooltip: 'Clear search',
                    icon: const Icon(Icons.close_rounded),
                    onPressed: () => setState(_search.clear),
                  ),
            border: OutlineInputBorder(
              borderRadius: BorderRadius.circular(NavaRadii.xl),
              borderSide: BorderSide(color: theme.colorScheme.outlineVariant),
            ),
            enabledBorder: OutlineInputBorder(
              borderRadius: BorderRadius.circular(NavaRadii.xl),
              borderSide: BorderSide(color: theme.colorScheme.outlineVariant),
            ),
          ),
        ),
        const SizedBox(height: NavaSpace.md),
        Wrap(
          spacing: NavaSpace.sm,
          runSpacing: NavaSpace.sm,
          children: [
            for (final (f, label) in const [
              (_Filter.all, 'All'),
              (_Filter.projects, 'Saved projects'),
              (_Filter.scores, 'Imported scores'),
            ])
              ChoiceChip(
                label: Text(label),
                selected: _filter == f,
                onSelected: (_) => setState(() => _filter = f),
              ),
            ActionChip(
              avatar: const Icon(Icons.inventory_2_outlined, size: 18),
              label: const Text('Open project…'),
              onPressed: idle ? () => cmd.openProject() : null,
            ),
          ],
        ),
        const SizedBox(height: NavaSpace.lg),
        if (items.isEmpty)
          s.recents.items.isEmpty
              ? _EmptyRecents(onImport: idle ? () => cmd.openDocument() : null)
              : Padding(
                  padding: const EdgeInsets.all(NavaSpace.xl),
                  child: Text(
                    'No score matches.',
                    textAlign: TextAlign.center,
                    style: theme.textTheme.bodyMedium,
                  ),
                )
        else
          _DocumentGrid(items: items, state: s, commands: cmd),
        const SizedBox(height: NavaSpace.lg),
        Text(
          'The library lists the scores and projects opened on this device. '
          'Files stay where you keep them.',
          style: theme.textTheme.bodySmall?.copyWith(
            color: theme.colorScheme.onSurfaceVariant,
          ),
        ),
      ],
    );
  }
}

// =============================================================================
// Practice and settings
// =============================================================================

class _PracticeTab extends StatelessWidget {
  const _PracticeTab({required this.state});
  final AppState state;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Padding(
          padding: const EdgeInsets.fromLTRB(
            NavaSpace.xl,
            NavaSpace.lg,
            NavaSpace.xl,
            0,
          ),
          child: Row(
            children: [
              Expanded(
                child: Text('Practice', style: theme.textTheme.headlineMedium),
              ),
              TextButton.icon(
                key: const ValueKey('practice-pitch-lab'),
                onPressed: () => openPitchLab(context),
                icon: const Icon(Icons.graphic_eq_rounded),
                label: const Text('Pitch Lab'),
              ),
            ],
          ),
        ),
        Expanded(child: PracticeConsole(metronome: state.metronome)),
      ],
    );
  }
}

class _SettingsTab extends StatelessWidget {
  const _SettingsTab({required this.state});
  final AppState state;

  @override
  Widget build(BuildContext context) {
    final s = state;
    final theme = Theme.of(context);
    Widget card(List<Widget> children) => NavaCard(
      padding: const EdgeInsets.symmetric(vertical: NavaSpace.sm),
      child: Column(children: children),
    );
    return _Page(
      maxWidth: 720,
      children: [
        Text('Settings', style: theme.textTheme.headlineMedium),
        const SectionTitle('Appearance'),
        card([
          Padding(
            padding: const EdgeInsets.all(NavaSpace.lg),
            child: Align(
              alignment: Alignment.centerLeft,
              child: ThemeModeSelector(state: s),
            ),
          ),
          const ListTile(
            leading: Icon(Icons.description_outlined),
            title: Text('Score paper stays white'),
            subtitle: Text(
              'In the dark theme the interface turns dark; scores and imported pages are never inverted.',
            ),
          ),
        ]),
        const SectionTitle('Annotations'),
        card([
          ListenableBuilder(
            listenable: s.annotations,
            builder: (context, _) => SwitchListTile(
              value: s.annotations.fingerNavigates,
              onChanged: s.annotations.setFingerNavigates,
              secondary: const Icon(Icons.touch_app_outlined),
              title: const Text('Finger pans, stylus draws'),
              subtitle: const Text(
                'With a stylus, your finger scrolls and zooms while the pen writes.',
              ),
            ),
          ),
        ]),
        const SectionTitle('Metronome'),
        card([
          ListenableBuilder(
            listenable: s.metronome,
            builder: (context, _) => Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                const ListTile(
                  leading: Icon(Icons.av_timer_outlined),
                  title: Text('Controls'),
                  subtitle: Text(
                    'Simple shows the essentials; Advanced adds every setting.',
                  ),
                ),
                Padding(
                  padding: const EdgeInsets.fromLTRB(
                    NavaSpace.lg,
                    0,
                    NavaSpace.lg,
                    NavaSpace.sm,
                  ),
                  child: SegmentedButton<MetronomeDisplayMode>(
                    showSelectedIcon: false,
                    segments: const [
                      ButtonSegment(
                        value: MetronomeDisplayMode.simple,
                        label: Text('Simple'),
                      ),
                      ButtonSegment(
                        value: MetronomeDisplayMode.advanced,
                        label: Text('Advanced'),
                      ),
                    ],
                    selected: {s.metronome.displayMode},
                    onSelectionChanged: (v) =>
                        s.metronome.setDisplayMode(v.first),
                  ),
                ),
              ],
            ),
          ),
        ]),
        const SectionTitle('Recognition'),
        card([
          ListTile(
            leading: const Icon(Icons.tune_rounded),
            title: const Text('Recognition parameters'),
            subtitle: Text(
              s.engineAvailable
                  ? 'Thresholds and options of the engine'
                  : 'Engine not available',
            ),
            enabled: s.engineAvailable,
            onTap: s.engineAvailable
                ? () => showParametersDialog(context)
                : null,
          ),
        ]),
        const SectionTitle('Library'),
        card([
          ListTile(
            leading: const Icon(Icons.history_rounded),
            title: const Text('Clear recent scores'),
            subtitle: const Text(
              'Forget the list; your files are not deleted.',
            ),
            enabled: s.recents.items.isNotEmpty,
            onTap: s.recents.items.isEmpty ? null : s.recents.clear,
          ),
        ]),
        const SectionTitle('Help'),
        card([
          ListTile(
            leading: const Icon(Icons.keyboard_outlined),
            title: const Text('Keyboard shortcuts'),
            onTap: () => showShortcutsDialog(context),
          ),
          ListTile(
            leading: const Icon(Icons.info_outline_rounded),
            title: const Text('About MaestroVision'),
            subtitle: const Text('Offline: everything runs on this device.'),
            onTap: () => showAboutNavaSync(context),
          ),
        ]),
      ],
    );
  }
}

/// System / Light / Dark.
class ThemeModeSelector extends StatelessWidget {
  const ThemeModeSelector({super.key, required this.state});
  final AppState state;

  @override
  Widget build(BuildContext context) => SegmentedButton<ThemeMode>(
    key: const ValueKey('theme-mode'),
    showSelectedIcon: false,
    segments: const [
      ButtonSegment(
        value: ThemeMode.system,
        icon: Icon(Icons.brightness_auto_outlined),
        label: Text('System'),
      ),
      ButtonSegment(
        value: ThemeMode.light,
        icon: Icon(Icons.light_mode_outlined),
        label: Text('Light'),
      ),
      ButtonSegment(
        value: ThemeMode.dark,
        icon: Icon(Icons.dark_mode_outlined),
        label: Text('Dark'),
      ),
    ],
    selected: {state.themeMode},
    onSelectionChanged: (v) => state.setThemeMode(v.first),
  );
}
