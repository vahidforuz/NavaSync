import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../ui/app_scope.dart';
import 'display_mode.dart';
import 'metronome_controller.dart';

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
        if (m.minimized)
          _CompactIcon(
            tooltip: m.running ? 'Stop metronome' : 'Start metronome',
            icon: m.running ? Icons.stop : Icons.play_arrow,
            onPressed: m.toggle,
          ),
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
          _CompactIcon(
            tooltip: m.running ? 'Stop metronome' : 'Start metronome',
            icon: m.running ? Icons.stop : Icons.play_arrow,
            onPressed: m.toggle,
          ),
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
      if (m.visualOnly) 'Visual only' else if (m.mute) 'Muted',
      if (m.sound != 0)
        const ['', 'Electronic', 'Woodblock', 'Digital'][m.sound],
      if (m.firstLevel != 1 || m.beatLevel != .75 || m.subLevel != .45)
        'Custom accents',
    ];
    if (active.isEmpty && m.error == null) return const SizedBox.shrink();
    return Padding(
      padding: const EdgeInsets.fromLTRB(10, 0, 10, 3),
      child: Align(
        alignment: Alignment.centerLeft,
        child: Text(
          m.error ?? active.join(' · '),
          maxLines: 1,
          overflow: TextOverflow.ellipsis,
          style: Theme.of(context).textTheme.labelSmall?.copyWith(
            color: m.error == null
                ? Theme.of(context).colorScheme.onSurfaceVariant
                : Theme.of(context).colorScheme.error,
          ),
        ),
      ),
    );
  }
}

class _AdvancedControls extends StatelessWidget {
  const _AdvancedControls({required this.metronome});
  final MetronomeController metronome;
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
    return SizedBox(
      height: advancedHeight,
      child: ListView(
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
            if (m.denominator == 8 && m.numerator % 3 == 0)
              _Select<bool>(
                label: 'BPM pulse',
                value: m.compoundPulse,
                width: 168,
                options: const [
                  (false, 'Eighth note'),
                  (true, 'Dotted quarter'),
                ],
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
                        m.compoundPulse =
                            denominator == 8 && numerator % 3 == 0;
                      })
                    : null,
                child: const Text('Use Score Meter'),
              ),
              const Text('Score tempo unavailable; current BPM retained'),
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
      ),
    );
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
  });
  final String label;
  final int value, min, max;
  final double width;
  final ValueChanged<int> onSubmitted;
  @override
  Widget build(BuildContext context) => SizedBox(
    width: width,
    child: TextFormField(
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
  final ValueChanged<T> onChanged;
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
      onChanged: (value) {
        if (value != null) onChanged(value);
      },
    ),
  );
}

class _Level extends StatelessWidget {
  const _Level({
    required this.label,
    required this.value,
    required this.onChanged,
  });
  final String label;
  final double value;
  final ValueChanged<double> onChanged;
  @override
  Widget build(BuildContext context) => SizedBox(
    width: 190,
    child: Column(
      mainAxisSize: MainAxisSize.min,
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Text(
          '$label ${(value * 100).round()}%',
          style: Theme.of(context).textTheme.labelMedium,
        ),
        Slider(value: value, onChanged: onChanged),
      ],
    ),
  );
}
