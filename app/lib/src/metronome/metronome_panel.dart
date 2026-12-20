import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../ui/app_scope.dart';
import 'display_mode.dart';
import 'metronome_controller.dart';
import 'playback_controls.dart';
import 'score_timeline.dart';

const _commonMeters = <String>[
  '2/4',
  '3/4',
  '4/4',
  '5/4',
  '6/4',
  '3/8',
  '6/8',
  '7/8',
  '9/8',
  '12/8',
];

class MetronomePanel extends StatelessWidget {
  const MetronomePanel({super.key});

  @override
  Widget build(BuildContext context) {
    final metronome = AppScope.of(context).metronome;
    if (!metronome.panelOpen) return const SizedBox.shrink();
    return Material(
      color: Theme.of(context).colorScheme.surfaceContainerLow,
      child: Column(
        mainAxisSize: MainAxisSize.min,
        children: [
          _MetronomeHeader(metronome: metronome),
          if (!metronome.minimized) ...[
            _BasicControls(metronome: metronome),
            if (metronome.displayMode == MetronomeDisplayMode.simple)
              _SimpleStatus(metronome: metronome)
            else
              _AdvancedControls(metronome: metronome),
          ],
          const Divider(height: 1),
        ],
      ),
    );
  }
}

class _MetronomeHeader extends StatelessWidget {
  const _MetronomeHeader({required this.metronome});
  final MetronomeController metronome;

  @override
  Widget build(BuildContext context) {
    final m = metronome;
    final scheme = Theme.of(context).colorScheme;
    final title = Row(
      mainAxisSize: MainAxisSize.min,
      children: [
        const Icon(Icons.av_timer, size: 19),
        const SizedBox(width: 5),
        Text(
          m.minimized ? '${m.bpm} BPM' : 'Metronome',
          style: Theme.of(context).textTheme.titleSmall,
        ),
        if (m.minimized) ...[
          const SizedBox(width: 9),
          CircleAvatar(
            radius: 13,
            backgroundColor: m.running && m.beat == 0
                ? scheme.tertiary
                : scheme.primaryContainer,
            child: Text(
              m.running ? '${m.beat + 1}' : '–',
              style: Theme.of(context).textTheme.labelSmall,
            ),
          ),
        ],
      ],
    );
    final actions = Row(
      mainAxisSize: MainAxisSize.min,
      children: [
        if (m.minimized) ...[
          MetronomePlaybackButtons(metronome: m, compact: true),
          const SizedBox(width: 4),
        ],
        _CompactIcon(
          tooltip: m.minimized ? 'Expand metronome' : 'Minimize metronome',
          icon: m.minimized ? Icons.expand_more : Icons.expand_less,
          onPressed: m.minimized ? m.showPanel : m.minimize,
        ),
        _CompactIcon(
          tooltip: 'Close metronome panel',
          icon: Icons.close,
          onPressed: m.hidePanel,
        ),
      ],
    );
    final modes = SegmentedButton<MetronomeDisplayMode>(
      key: const ValueKey('metronome-display-mode'),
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
      selected: {m.displayMode},
      onSelectionChanged: (value) => m.setDisplayMode(value.first),
      style: const ButtonStyle(
        visualDensity: VisualDensity.compact,
        padding: WidgetStatePropertyAll(EdgeInsets.symmetric(horizontal: 7)),
      ),
    );
    return LayoutBuilder(
      builder: (context, constraints) {
        final narrow = constraints.maxWidth < 420;
        return Padding(
          padding: const EdgeInsets.symmetric(horizontal: 6, vertical: 2),
          child: m.minimized
              ? constraints.maxWidth < 260
                    ? Wrap(
                        spacing: 4,
                        runSpacing: 2,
                        children: [title, actions],
                      )
                    : Row(children: [title, const Spacer(), actions])
              : narrow
              ? Wrap(
                  spacing: 6,
                  runSpacing: 2,
                  crossAxisAlignment: WrapCrossAlignment.center,
                  children: [title, modes, actions],
                )
              : Row(
                  children: [
                    title,
                    const Spacer(),
                    modes,
                    const SizedBox(width: 5),
                    actions,
                  ],
                ),
        );
      },
    );
  }
}

class _CompactIcon extends StatelessWidget {
  const _CompactIcon({
    required this.tooltip,
    required this.icon,
    required this.onPressed,
  });
  final String tooltip;
  final IconData icon;
  final VoidCallback onPressed;
  @override
  Widget build(BuildContext context) => IconButton(
    tooltip: tooltip,
    icon: Icon(icon, size: 19),
    onPressed: onPressed,
    visualDensity: VisualDensity.compact,
    constraints: const BoxConstraints(minWidth: 36, minHeight: 36),
    padding: EdgeInsets.zero,
  );
}

class _BasicControls extends StatelessWidget {
  const _BasicControls({required this.metronome});
  final MetronomeController metronome;

  @override
  Widget build(BuildContext context) {
    final m = metronome;
    return Padding(
      padding: const EdgeInsets.fromLTRB(6, 0, 6, 3),
      child: Wrap(
        spacing: 5,
        runSpacing: 3,
        crossAxisAlignment: WrapCrossAlignment.center,
        children: [
          // Play/Pause (primary, green/orange) and Stop (red), first.
          MetronomePlaybackButtons(metronome: m),
          _Select<bool>(
            label: 'Operation',
            value: m.followScore,
            width: 152,
            options: const [(false, 'Independent'), (true, 'Follow Score')],
            onChanged: m.setOperatingMode,
          ),
          if (m.followScore) _CursorStyleSelect(metronome: m),
          if (m.followScore) _ValidationSelect(metronome: m),
          _BeatIndicators(metronome: m),
          _CompactIcon(
            tooltip: 'Decrease BPM',
            icon: Icons.remove,
            onPressed: () => m.change((m) => m.bpm--),
          ),
          _NumberField(
            label: 'BPM',
            value: m.bpm,
            width: 67,
            min: 20,
            max: 300,
            onSubmitted: (value) => m.change((m) => m.bpm = value),
          ),
          _CompactIcon(
            tooltip: 'Increase BPM',
            icon: Icons.add,
            onPressed: () => m.change((m) => m.bpm++),
          ),
          SizedBox(
            width: 145,
            child: Slider(
              min: 20,
              max: 300,
              divisions: 280,
              value: m.bpm.toDouble(),
              label: '${m.bpm} BPM',
              onChanged: (value) => m.change((m) => m.bpm = value.round()),
            ),
          ),
          _MeterSelector(metronome: m),
          _MasterVolume(metronome: m),
          Tooltip(
            message: 'Tap tempo (Ctrl+Shift+T)',
            child: OutlinedButton.icon(
              onPressed: m.tap,
              icon: const Icon(Icons.touch_app, size: 17),
              label: const Text('Tap Tempo'),
              style: OutlinedButton.styleFrom(
                visualDensity: VisualDensity.compact,
                padding: const EdgeInsets.symmetric(horizontal: 8),
              ),
            ),
          ),
        ],
      ),
    );
  }
}

class _BeatIndicators extends StatelessWidget {
  const _BeatIndicators({required this.metronome});
  final MetronomeController metronome;
  @override
  Widget build(BuildContext context) {
    final m = metronome;
    final scheme = Theme.of(context).colorScheme;
    if (m.beatCount > 8) {
      return Tooltip(
        message: 'Current beat of ${m.beatCount}',
        child: Chip(
          visualDensity: VisualDensity.compact,
          label: Text(
            m.running ? '${m.beat + 1}/${m.beatCount}' : '–/${m.beatCount}',
          ),
        ),
      );
    }
    return Row(
      mainAxisSize: MainAxisSize.min,
      children: [
        for (var i = 0; i < m.beatCount; i++)
          Tooltip(
            message: 'Beat ${i + 1}${i == 0 ? ' (accent)' : ''}',
            child: Container(
              margin: const EdgeInsets.only(right: 2),
              width: 22,
              height: 22,
              alignment: Alignment.center,
              decoration: BoxDecoration(
                shape: BoxShape.circle,
                color: m.running && m.beat == i && m.subBeat == 0
                    ? (i == 0 ? scheme.tertiary : scheme.primary)
                    : scheme.surfaceContainerHighest,
              ),
              child: Text(
                '${i + 1}',
                style: Theme.of(context).textTheme.labelSmall?.copyWith(
                  color: m.running && m.beat == i && m.subBeat == 0
                      ? scheme.onPrimary
                      : scheme.onSurface,
                ),
              ),
            ),
          ),
      ],
    );
  }
}

class _MeterSelector extends StatelessWidget {
  const _MeterSelector({required this.metronome});
  final MetronomeController metronome;
  @override
  Widget build(BuildContext context) {
    final m = metronome;
    if (m.followScore) {
      return Tooltip(
        message: 'Time signature from the current score measure',
        child: Chip(label: Text('${m.activeNumerator}/${m.activeDenominator}')),
      );
    }
    final meter = '${m.numerator}/${m.denominator}';
    final custom = m.customTimeSignature || !_commonMeters.contains(meter);
    return _Select<String>(
      label: 'Time',
      value: custom ? 'Custom' : meter,
      width: 116,
      options: [
        for (final value in _commonMeters) (value, value),
        ('Custom', custom ? 'Custom ($meter)' : 'Custom…'),
      ],
      onChanged: (value) {
        if (value == 'Custom') {
          m.showCustomTimeSignature();
          m.setDisplayMode(MetronomeDisplayMode.advanced);
        } else {
          final parts = value.split('/');
          m.setTimeSignaturePreset(int.parse(parts[0]), int.parse(parts[1]));
        }
      },
    );
  }
}

class _MasterVolume extends StatelessWidget {
  const _MasterVolume({required this.metronome});
  final MetronomeController metronome;
  @override
  Widget build(BuildContext context) {
    final m = metronome;
    return Semantics(
      label: 'Master volume ${(m.volume * 100).round()} percent',
      child: Row(
        mainAxisSize: MainAxisSize.min,
        children: [
          Tooltip(
            message: 'Master volume',
            child: Icon(
              m.volume == 0 ? Icons.volume_off : Icons.volume_up,
              size: 18,
            ),
          ),
          SizedBox(
            width: 102,
            child: Slider(
              value: m.volume,
              label: '${(m.volume * 100).round()}%',
              onChanged: (value) => m.change((m) => m.volume = value),
            ),
          ),
        ],
      ),
    );
  }
}

class _SimpleStatus extends StatelessWidget {
  const _SimpleStatus({required this.metronome});
  final MetronomeController metronome;
  @override
  Widget build(BuildContext context) {
    final m = metronome;
    final active = <String>[
      if (m.countIn > 0) 'Count-in ${m.countIn}',
      if (m.progressEnabled) 'Progressive tempo',
      if (m.practiceDuration > 0) 'Timed practice',
      if (m.subdivision > 0)
        const [
          '',
          'Two subdivisions',
          'Triplets',
          'Four subdivisions',
        ][m.subdivision],
      if (m.groups.isNotEmpty) 'Groups ${m.groups.join('+')}',
      if (m.compoundPulse && m.denominator == 8 && m.numerator % 3 == 0)
        'Dotted-quarter pulse',
      if (m.scoreContext) 'Score context',
      if (m.followScore) m.followStatus,
      if (m.followScore && m.followNotice != null) m.followNotice!,
      if (m.visualOnly) 'Visual only' else if (m.mute) 'Muted',
      if (m.sound != 0)
        const ['', 'Electronic', 'Woodblock', 'Digital'][m.sound],
      if (m.firstLevel != 1 || m.beatLevel != .75 || m.subLevel != .45)
        'Custom accents',
    ];
    if (active.isEmpty && m.error == null) return const SizedBox.shrink();
    final scheme = Theme.of(context).colorScheme;
    final hasDetails = m.followScore && m.followIssues.isNotEmpty;
    final text = Text(
      m.error ?? active.join(' · '),
      key: const ValueKey('metronome-status'),
      maxLines: m.error != null ? 2 : 1,
      overflow: TextOverflow.ellipsis,
      style: Theme.of(context).textTheme.labelSmall?.copyWith(
        color: m.error == null ? scheme.onSurfaceVariant : scheme.error,
        fontWeight: m.error == null ? null : FontWeight.w600,
      ),
    );
    // Every reason and warning of the follow-along timeline on hover / long press.
    final details = m.followScore ? _followDetailsText(m) : null;
    final line = details == null ? text : Tooltip(message: details, child: text);
    return Padding(
      padding: const EdgeInsets.fromLTRB(10, 0, 10, 3),
      child: Align(
        alignment: Alignment.centerLeft,
        child: !hasDetails
            ? line
            : Row(
                children: [
                  Expanded(child: line),
                  TextButton.icon(
                    key: const ValueKey('follow-issue-details'),
                    style: TextButton.styleFrom(
                      visualDensity: VisualDensity.compact,
                      padding: const EdgeInsets.symmetric(horizontal: 6),
                      minimumSize: const Size(0, 28),
                    ),
                    onPressed: () => showFollowIssueDetails(context, m),
                    icon: const Icon(Icons.expand_more, size: 16),
                    label: Text('Details (${m.followIssues.length})'),
                  ),
                ],
              ),
      ),
    );
  }
}

/// Opens every Follow Score validation error and warning with its details:
/// a bottom sheet on phones, a dialog on wider screens.
Future<void> showFollowIssueDetails(
  BuildContext context,
  MetronomeController m,
) {
  final narrow = MediaQuery.sizeOf(context).width < 720;
  final title = m.followErrorCount > 0
      ? 'Why Follow Score cannot start'
      : 'Follow Score warnings';
  Widget body(BuildContext context) => FollowIssueList(metronome: m);
  if (narrow) {
    return showModalBottomSheet<void>(
      context: context,
      isScrollControlled: true,
      showDragHandle: true,
      builder: (context) => SafeArea(
        child: ConstrainedBox(
          constraints: BoxConstraints(
            maxHeight: MediaQuery.sizeOf(context).height * .75,
          ),
          child: Padding(
            padding: const EdgeInsets.fromLTRB(16, 0, 16, 12),
            child: Column(
              mainAxisSize: MainAxisSize.min,
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                Text(title, style: Theme.of(context).textTheme.titleMedium),
                const SizedBox(height: 8),
                Flexible(child: body(context)),
              ],
            ),
          ),
        ),
      ),
    );
  }
  return showDialog<void>(
    context: context,
    builder: (context) => AlertDialog(
      title: Text(title),
      content: SizedBox(width: 520, child: body(context)),
      actions: [
        TextButton(
          onPressed: () => Navigator.of(context).pop(),
          child: const Text('Close'),
        ),
      ],
    ),
  );
}

/// The validation errors and warnings of Follow Score, each expandable to
/// its page, staff, measure, expected and recognised duration and exact
/// reason. Errors come first.
class FollowIssueList extends StatelessWidget {
  const FollowIssueList({
    super.key,
    required this.metronome,
    this.shrinkWrap = false,
  });
  final MetronomeController metronome;

  /// Lay out inside another scrollable (Advanced settings).
  final bool shrinkWrap;

  @override
  Widget build(BuildContext context) {
    final m = metronome;
    final scheme = Theme.of(context).colorScheme;
    final issues = m.followIssues;
    final mode = m.followValidation;
    final header = [
      if (m.error != null)
        Text(
          m.error!,
          style: TextStyle(color: scheme.error, fontWeight: FontWeight.w600),
        ),
      if (m.followNotice != null)
        Text(m.followNotice!, style: TextStyle(color: scheme.tertiary)),
      Text(
        mode == FollowValidation.strict
            ? 'Strict validation: every incomplete or inconsistent measure blocks Follow Score. '
                  'Flexible validation follows such measures best effort.'
            : 'Flexible validation: affected measures are followed best effort, with estimated '
                  'timing, measure by measure, or skipped. The score itself is not changed.',
        style: Theme.of(context).textTheme.bodySmall,
      ),
      const SizedBox(height: 4),
    ];
    final tiles = [
      for (var i = 0; i < issues.length; i++)
        _FollowIssueTile(issue: issues[i], error: i < m.followErrorCount),
    ];
    if (shrinkWrap) {
      return Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: [...header, ...tiles],
      );
    }
    return ListView(
      shrinkWrap: true,
      children: [...header, ...tiles],
    );
  }
}

class _FollowIssueTile extends StatelessWidget {
  const _FollowIssueTile({required this.issue, required this.error});
  final FollowIssue issue;
  final bool error;

  @override
  Widget build(BuildContext context) {
    final scheme = Theme.of(context).colorScheme;
    final small = Theme.of(context).textTheme.bodySmall;
    Widget row(String label, String value) => Padding(
      padding: const EdgeInsets.only(bottom: 2),
      child: Row(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: [
          SizedBox(
            width: 150,
            child: Text(
              label,
              style: small?.copyWith(fontWeight: FontWeight.w600),
            ),
          ),
          Expanded(child: SelectableText(value, style: small)),
        ],
      ),
    );
    return ExpansionTile(
      tilePadding: EdgeInsets.zero,
      dense: true,
      leading: Icon(
        error ? Icons.error_outline : Icons.warning_amber_outlined,
        color: error ? scheme.error : scheme.tertiary,
        size: 20,
      ),
      title: Text(
        issue.location.isEmpty ? issue.exactReason : issue.location,
        style: TextStyle(
          color: error ? scheme.error : null,
          fontWeight: FontWeight.w600,
        ),
      ),
      subtitle: Text(issue.message, maxLines: 2, overflow: TextOverflow.ellipsis),
      expandedCrossAxisAlignment: CrossAxisAlignment.start,
      childrenPadding: const EdgeInsets.fromLTRB(36, 0, 0, 8),
      children: [
        if (issue.page != null) row('Page', '${issue.page}'),
        if (issue.staff != null) row('Staff', '${issue.staff}'),
        if (issue.measure != null) row('Measure', '${issue.measure}'),
        if (issue.expected != null) row('Expected duration', issue.expected!),
        if (issue.recognised != null)
          row('Recognised duration', issue.recognised!),
        row('Reason', issue.exactReason),
      ],
    );
  }
}

/// Follow Score validation selector (Flexible / Strict).
class _ValidationSelect extends StatelessWidget {
  const _ValidationSelect({required this.metronome});
  final MetronomeController metronome;

  @override
  Widget build(BuildContext context) => Tooltip(
    message:
        'Flexible: draft scores are followed; uncertain measures are followed best effort, '
        'estimated (labelled), measure by measure or skipped. '
        'Strict: valid musical timing is required in every measure.',
    child: _Select<FollowValidation>(
      label: 'Validation',
      value: metronome.followValidation,
      width: 130,
      options: [for (final v in FollowValidation.values) (v, v.label)],
      onChanged: metronome.running ? null : metronome.setFollowValidation,
    ),
  );
}

/// Every advanced metronome setting (tempo and rhythm, sound and accents,
/// practice, Follow Score), for the touch layouts' settings sheet. The same
/// widgets as the desktop panel's Advanced mode.
class MetronomeAdvancedSettings extends StatelessWidget {
  const MetronomeAdvancedSettings({super.key, required this.metronome});
  final MetronomeController metronome;

  @override
  Widget build(BuildContext context) =>
      _AdvancedControls(metronome: metronome, fill: true);
}

/// The one-line summary of the active options and follow status (Simple).
class MetronomeStatusLine extends StatelessWidget {
  const MetronomeStatusLine({super.key, required this.metronome});
  final MetronomeController metronome;

  @override
  Widget build(BuildContext context) => _SimpleStatus(metronome: metronome);
}

/// Cursor Style selector (Follow Score only).
class MetronomeCursorStyleSelect extends StatelessWidget {
  const MetronomeCursorStyleSelect({super.key, required this.metronome});
  final MetronomeController metronome;

  @override
  Widget build(BuildContext context) =>
      _CursorStyleSelect(metronome: metronome);
}

/// Follow Score validation selector (Flexible / Strict; Follow Score only).
class MetronomeValidationSelect extends StatelessWidget {
  const MetronomeValidationSelect({super.key, required this.metronome});
  final MetronomeController metronome;

  @override
  Widget build(BuildContext context) => _ValidationSelect(metronome: metronome);
}

/// The time signatures offered in the quick selector.
const kCommonMeters = _commonMeters;

class _AdvancedControls extends StatelessWidget {
  const _AdvancedControls({required this.metronome, this.fill = false});
  final MetronomeController metronome;

  /// Fills its parent (a sheet) instead of the fixed panel height.
  final bool fill;
  @override
  Widget build(BuildContext context) {
    final m = metronome;
    final state = AppScope.of(context);
    final contexts = state.current?.signatures?.contexts ?? const [];
    final selected = state.selectedMeasure;
    final score = selected == null
        ? contexts.firstOrNull
        : contexts.where((c) => c.measureId == selected).firstOrNull;
    final numerator = score?.numerator;
    final denominator = score?.denominator;
    final reliable =
        score != null &&
        !score.unresolved &&
        numerator != null &&
        denominator != null &&
        [2, 4, 8, 16].contains(denominator);
    final custom =
        m.customTimeSignature ||
        !_commonMeters.contains('${m.numerator}/${m.denominator}');
    final window = MediaQuery.sizeOf(context);
    // Leave room for the app toolbar, the shared controls, and the score.
    final advancedHeight = (window.height - (window.width < 720 ? 460 : 420))
        .clamp(90.0, 330.0);
    final list = ListView(
      padding: const EdgeInsets.fromLTRB(6, 0, 6, 5),
      children: [
        if (m.error != null)
          Padding(
            padding: const EdgeInsets.all(4),
            child: Text(
              m.error!,
              style: TextStyle(color: Theme.of(context).colorScheme.error),
            ),
          ),
        _section(context, 'Tempo and rhythm', Icons.music_note, [
          Text('${m.tempoTerm} · ${m.bpm} BPM = ${m.beatUnit}'),
          Text(
            m.running
                ? (m.countingIn
                      ? 'Count-in'
                      : 'Beat ${m.beat + 1} · measure ${m.measure + 1}')
                : 'Stopped',
          ),
          if (custom) ...[
            _NumberField(
              label: 'Numerator',
              value: m.numerator,
              width: 110,
              min: 1,
              max: 32,
              onSubmitted: (v) => m.change((m) => m.numerator = v),
            ),
            _Select<int>(
              label: 'Denominator',
              value: m.denominator,
              width: 120,
              options: const [(2, '2'), (4, '4'), (8, '8'), (16, '16')],
              onChanged: (v) => m.change((m) => m.denominator = v),
            ),
          ],
          if (!m.followScore && m.denominator == 8 && m.numerator % 3 == 0)
            _Select<bool>(
              label: 'BPM pulse',
              value: m.compoundPulse,
              width: 168,
              options: const [(false, 'Eighth note'), (true, 'Dotted quarter')],
              onChanged: (v) => m.change((m) => m.compoundPulse = v),
            ),
          _Select<int>(
            label: 'Subdivision',
            value: m.subdivision,
            width: 160,
            options: const [
              (0, 'Main beats'),
              (1, 'Two per beat'),
              (2, 'Triplets'),
              (3, 'Four per beat'),
            ],
            onChanged: (v) => m.change((m) => m.subdivision = v),
          ),
          SizedBox(
            width: 160,
            child: TextFormField(
              key: ValueKey('groups-${m.groups.join('+')}'),
              initialValue: m.groups.join('+'),
              decoration: const InputDecoration(
                labelText: 'Groups (e.g. 2+2+3)',
                isDense: true,
                border: OutlineInputBorder(),
              ),
              onFieldSubmitted: (text) {
                if (text.trim().isEmpty) {
                  m.change((m) => m.groups = []);
                  return;
                }
                final values = text
                    .split('+')
                    .map((part) => int.tryParse(part.trim()))
                    .toList();
                if (values.every((v) => v != null && v > 0) &&
                    values.fold<int>(0, (a, b) => a + b!) == m.numerator) {
                  m.change((m) => m.groups = values.cast<int>());
                }
              },
            ),
          ),
        ]),
        _section(context, 'Sound and accents', Icons.volume_up_outlined, [
          _Select<int>(
            label: 'Sound',
            value: m.sound,
            width: 155,
            options: const [
              (0, 'Mechanical'),
              (1, 'Electronic'),
              (2, 'Woodblock'),
              (3, 'Digital'),
            ],
            onChanged: (v) => m.change((m) => m.sound = v),
          ),
          _Level(
            label: 'First beat',
            value: m.firstLevel,
            onChanged: (v) => m.change((m) => m.firstLevel = v),
          ),
          _Level(
            label: 'Regular beats',
            value: m.beatLevel,
            onChanged: (v) => m.change((m) => m.beatLevel = v),
          ),
          _Level(
            label: 'Subdivisions',
            value: m.subLevel,
            onChanged: (v) => m.change((m) => m.subLevel = v),
          ),
          FilterChip(
            label: const Text('Mute'),
            selected: m.mute,
            onSelected: (v) => m.change((m) => m.mute = v),
          ),
          FilterChip(
            label: const Text('Visual only'),
            selected: m.visualOnly,
            onSelected: (v) => m.change((m) => m.visualOnly = v),
          ),
        ]),
        _section(context, 'Score integration', Icons.library_music_outlined, [
          _Select<bool>(
            label: 'Mode',
            value: m.scoreContext,
            width: 170,
            options: const [(false, 'Independent'), (true, 'Score context')],
            onChanged: (v) => m.change((m) => m.scoreContext = v),
          ),
          if (m.scoreContext) ...[
            Text(
              reliable
                  ? 'Score meter $numerator/$denominator · measure ${score.measureId}'
                  : 'Score meter unavailable or ambiguous',
            ),
            OutlinedButton(
              onPressed: reliable
                  ? () => m.change((m) {
                      m.numerator = numerator;
                      m.denominator = denominator;
                      m.compoundPulse = denominator == 8 && numerator % 3 == 0;
                    })
                  : null,
              child: const Text('Use Score Meter'),
            ),
            const Text('Score tempo unavailable; current BPM retained'),
          ],
        ]),
        if (m.followScore)
          _section(context, 'Score Follow-Along', Icons.play_circle_outline, [
            Text(m.followStatus),
            Text(m.followEventLabel),
            if (m.followNotice != null)
              Tooltip(
                message: _followDetailsText(m) ?? '',
                child: Text(
                  m.followNotice!,
                  style: TextStyle(
                    color: Theme.of(context).colorScheme.tertiary,
                  ),
                ),
              ),
            if (m.followIssues.isNotEmpty)
              SizedBox(
                width: double.infinity,
                child: ExpansionTile(
                  key: const ValueKey('follow-issue-expansion'),
                  tilePadding: EdgeInsets.zero,
                  dense: true,
                  title: Text(
                    '${m.followErrorCount > 0 ? 'Why Follow Score cannot start' : 'Validation warnings'}'
                    ' (${m.followIssues.length})',
                  ),
                  children: [FollowIssueList(metronome: m, shrinkWrap: true)],
                ),
              ),
            _CompactIcon(
              tooltip: 'Previous measure',
              icon: Icons.skip_previous,
              onPressed: () => m.moveMeasure(-1),
            ),
            _CompactIcon(
              tooltip: 'Next measure',
              icon: Icons.skip_next,
              onPressed: () => m.moveMeasure(1),
            ),
            _CompactIcon(
              tooltip: 'Restart from start',
              icon: Icons.replay,
              onPressed: m.restart,
            ),
            _Select<String>(
              label: 'Start from',
              value: m.followStartChoice,
              width: 180,
              options: const [
                ('beginning', 'Score beginning'),
                ('page', 'Current page'),
                ('measure', 'Selected measure'),
                ('event', 'Selected note or chord'),
              ],
              onChanged: (value) {
                m.change((m) => m.followStartChoice = value);
                final timeline = m.prepareFollow();
                if (timeline == null) return;
                var quarter = 0.0;
                if (value == 'page') {
                  final match = timeline.measures
                      .where((x) => x.renderedPage == state.preview.page)
                      .firstOrNull;
                  if (match == null) return;
                  quarter = match.start.value;
                } else if (value == 'measure') {
                  final id = state.selectedMeasure;
                  final match = timeline.measures
                      .where(
                        (x) => x.input.sourceIds.any((v) => v.endsWith('|$id')),
                      )
                      .firstOrNull;
                  if (match == null) return;
                  quarter = match.start.value;
                } else if (value == 'event') {
                  final entry = state.preview.selectedEntry;
                  if (entry == null) return;
                  final match = timeline.measures
                      .expand((x) => x.events.map((e) => (x, e)))
                      .where(
                        (v) =>
                            v.$2.id == entry.sourceSymbolId &&
                            v.$2.renderedPage == entry.renderedPage,
                      )
                      .firstOrNull;
                  if (match == null) return;
                  quarter = match.$1.start.value + match.$2.onset.value;
                }
                m.setStartPosition(quarter);
              },
            ),
            _Select<CursorMotion>(
              label: 'Cursor movement',
              value: m.cursorMotion,
              width: 190,
              options: const [
                (CursorMotion.smooth, 'Smooth'),
                (CursorMotion.noteByNote, 'Note-by-note'),
              ],
              onChanged: m.setCursorMotion,
            ),
            _Select<bool>(
              label: 'Compound score pulse',
              value: m.compoundPulse,
              width: 210,
              options: const [(false, 'Eighth note'), (true, 'Dotted quarter')],
              onChanged: m.running
                  ? null
                  : (v) => m.change((m) => m.compoundPulse = v),
            ),
            _CursorStyleSelect(metronome: m),
            _Select<int>(
              label: 'Cursor color',
              value: m.cursorColorValue,
              width: 150,
              options: const [
                (0xff1976d2, 'Blue'),
                (0xffd32f2f, 'Red'),
                (0xff388e3c, 'Green'),
                (0xff7b1fa2, 'Purple'),
              ],
              onChanged: (v) => m.setCursorAppearance(color: v),
            ),
            _Level(
              label: 'Bar thickness',
              text: m.barThickness.toStringAsFixed(1),
              value:
                  (m.barThickness - MetronomeController.barThicknessRange.$1) /
                  (MetronomeController.barThicknessRange.$2 -
                      MetronomeController.barThicknessRange.$1),
              onChanged: (v) => m.setCursorAppearance(
                thickness:
                    MetronomeController.barThicknessRange.$1 +
                    v *
                        (MetronomeController.barThicknessRange.$2 -
                            MetronomeController.barThicknessRange.$1),
              ),
            ),
            _Level(
              label: 'Circle size',
              text: '${(m.circleScale * 100).round()}%',
              value:
                  (m.circleScale - MetronomeController.circleScaleRange.$1) /
                  (MetronomeController.circleScaleRange.$2 -
                      MetronomeController.circleScaleRange.$1),
              onChanged: (v) => m.setCursorAppearance(
                circle:
                    MetronomeController.circleScaleRange.$1 +
                    v *
                        (MetronomeController.circleScaleRange.$2 -
                            MetronomeController.circleScaleRange.$1),
              ),
            ),
            _Level(
              label: 'Highlight opacity',
              value:
                  m.highlightOpacity /
                  MetronomeController.highlightOpacityRange.$2,
              onChanged: (v) => m.setCursorAppearance(
                opacity: v * MetronomeController.highlightOpacityRange.$2,
              ),
            ),
            FilterChip(
              label: const Text('Auto-scroll'),
              selected: m.autoScroll,
              onSelected: (v) => m.change((m) => m.autoScroll = v),
            ),
            const Tooltip(
              message: 'Reliable score tempo markings are not available in this score model',
              child: FilterChip(
                label: Text('Use Score Tempo'),
                selected: false,
                onSelected: null,
              ),
            ),
            const Text('Score tempo unavailable; manual BPM applies'),
            FilterChip(
              label: const Text('Metronome sound'),
              selected: m.followSound,
              onSelected: (v) => m.change((m) => m.followSound = v),
            ),
            _ValidationSelect(metronome: m),
            FilterChip(
              label: const Text('Repeat measures'),
              selected: m.repeatMeasures,
              onSelected: m.running
                  ? null
                  : (v) => m.change((m) => m.repeatMeasures = v),
            ),
            if (m.repeatMeasures) ...[
              _NumberField(
                label: 'Repeat from',
                value: m.repeatFrom,
                width: 120,
                min: 1,
                max: 10000,
                enabled: !m.running,
                onSubmitted: (v) => m.change((m) => m.repeatFrom = v),
              ),
              _NumberField(
                label: 'Repeat to',
                value: m.repeatTo,
                width: 120,
                min: 1,
                max: 10000,
                enabled: !m.running,
                onSubmitted: (v) => m.change((m) => m.repeatTo = v),
              ),
            ],
          ]),
        _section(context, 'Practice settings', Icons.timer_outlined, [
          Text(
            'Elapsed ${Duration(seconds: m.elapsed.floor()).toString().split('.').first}',
          ),
          _Select<int>(
            label: 'Count-in',
            value: m.countIn,
            width: 160,
            options: const [
              (0, 'None'),
              (1, 'One measure'),
              (2, 'Two measures'),
              (4, 'Four measures'),
            ],
            onChanged: (v) => m.change((m) => m.countIn = v),
          ),
          _NumberField(
            label: 'Duration (min)',
            value: m.practiceDuration ~/ 60,
            width: 140,
            min: 0,
            max: 1440,
            onSubmitted: (v) => m.change((m) => m.practiceDuration = v * 60),
          ),
          FilterChip(
            label: const Text('Progressive tempo'),
            selected: m.progressEnabled,
            onSelected: (v) => m.change((m) => m.progressEnabled = v),
          ),
          if (m.progressEnabled) ...[
            _NumberField(
              label: 'Start BPM',
              value: m.progressStart,
              width: 110,
              min: 20,
              max: 300,
              onSubmitted: (v) => m.change((m) => m.progressStart = v),
            ),
            _NumberField(
              label: 'Target BPM',
              value: m.progressTarget,
              width: 115,
              min: 20,
              max: 300,
              onSubmitted: (v) => m.change((m) => m.progressTarget = v),
            ),
            _NumberField(
              label: 'Step BPM',
              value: m.progressStep,
              width: 105,
              min: 1,
              max: 100,
              onSubmitted: (v) => m.change((m) => m.progressStep = v),
            ),
            _NumberField(
              label: 'Every measures',
              value: m.progressMeasures,
              width: 140,
              min: 1,
              max: 999,
              onSubmitted: (v) => m.change((m) => m.progressMeasures = v),
            ),
          ],
        ]),
      ],
    );
    return fill ? list : SizedBox(height: advancedHeight, child: list);
  }

  Widget _section(
    BuildContext context,
    String title,
    IconData icon,
    List<Widget> controls,
  ) => ExpansionTile(
    key: PageStorageKey('metronome-$title'),
    initiallyExpanded: title == 'Tempo and rhythm',
    title: Text(title, style: Theme.of(context).textTheme.titleSmall),
    leading: Icon(icon, size: 19),
    tilePadding: const EdgeInsets.symmetric(horizontal: 5),
    childrenPadding: const EdgeInsets.fromLTRB(8, 0, 8, 8),
    dense: true,
    children: [
      Align(
        alignment: Alignment.centerLeft,
        child: Wrap(
          spacing: 9,
          runSpacing: 8,
          crossAxisAlignment: WrapCrossAlignment.center,
          children: controls,
        ),
      ),
    ],
  );
}

class _NumberField extends StatelessWidget {
  const _NumberField({
    required this.label,
    required this.value,
    required this.width,
    required this.min,
    required this.max,
    required this.onSubmitted,
    this.enabled = true,
  });
  final String label;
  final int value, min, max;
  final double width;
  final ValueChanged<int> onSubmitted;
  final bool enabled;
  @override
  Widget build(BuildContext context) => SizedBox(
    width: width,
    child: TextFormField(
      enabled: enabled,
      key: ValueKey('metronome-$label-$value'),
      initialValue: '$value',
      decoration: InputDecoration(
        labelText: label,
        isDense: true,
        border: const OutlineInputBorder(),
      ),
      keyboardType: TextInputType.number,
      inputFormatters: [FilteringTextInputFormatter.digitsOnly],
      onFieldSubmitted: (text) {
        final parsed = int.tryParse(text);
        if (parsed != null) onSubmitted(parsed.clamp(min, max));
      },
    ),
  );
}

class _Select<T> extends StatelessWidget {
  const _Select({
    required this.label,
    required this.value,
    required this.width,
    required this.options,
    required this.onChanged,
  });
  final String label;
  final T value;
  final double width;
  final List<(T, String)> options;
  final ValueChanged<T>? onChanged;
  @override
  Widget build(BuildContext context) => SizedBox(
    width: width,
    child: DropdownButtonFormField<T>(
      key: ValueKey('metronome-$label-$value'),
      initialValue: value,
      decoration: InputDecoration(
        labelText: label,
        isDense: true,
        border: const OutlineInputBorder(),
      ),
      isExpanded: true,
      items: [
        for (final (v, text) in options)
          DropdownMenuItem(
            value: v,
            child: Text(text, overflow: TextOverflow.ellipsis),
          ),
      ],
      onChanged: onChanged == null
          ? null
          : (value) {
              if (value != null) onChanged!(value);
            },
    ),
  );
}

class _Level extends StatelessWidget {
  const _Level({
    required this.label,
    required this.value,
    required this.onChanged,
    this.text,
  });
  final String label;
  final double value;
  final ValueChanged<double> onChanged;

  /// Shown value (default: a percentage of [value]).
  final String? text;
  @override
  Widget build(BuildContext context) => SizedBox(
    width: 190,
    child: Column(
      mainAxisSize: MainAxisSize.min,
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Text(
          '$label ${text ?? '${(value * 100).round()}%'}',
          style: Theme.of(context).textTheme.labelMedium,
        ),
        Slider(value: value, onChanged: onChanged),
      ],
    ),
  );
}

/// Every error and warning of the follow-along timeline, for a tooltip;
/// null when there is nothing to report.
String? _followDetailsText(MetronomeController m) {
  final lines = m.followDetails;
  if (lines.isEmpty) return m.error;
  const shown = 12;
  return [
    if (m.error != null) m.error!,
    ...lines.take(shown),
    if (lines.length > shown) '... and ${lines.length - shown} more',
  ].join('\n');
}

/// Cursor Style (Follow Score only): changes the drawing while running,
/// never the clock, position, BPM or page.
class _CursorStyleSelect extends StatelessWidget {
  const _CursorStyleSelect({required this.metronome});
  final MetronomeController metronome;

  @override
  Widget build(BuildContext context) => _Select<CursorStyle>(
    label: 'Cursor Style',
    value: metronome.cursorStyle,
    width: 150,
    options: [for (final v in CursorStyle.values) (v, v.label)],
    onChanged: (v) => metronome.setCursorAppearance(style: v),
  );
}
