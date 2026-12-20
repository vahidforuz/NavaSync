// Practice mode: musician-friendly metronome controls for the touch
// layouts and the home screen's Practice tab. Every control calls the
// existing MetronomeController (start, pause, resume, stop, change, tap,
// setOperatingMode, setDisplayMode, setTimeSignaturePreset, ...); timing
// and audio are untouched. Each piece listens to the metronome itself, so
// a beat rebuilds only these widgets, never the workspace.

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../../metronome/display_mode.dart';
import '../../metronome/metronome_controller.dart';
import '../../metronome/metronome_panel.dart';
import '../../metronome/playback_controls.dart';
import '../design/components.dart';
import '../design/tokens.dart';
import '../responsive/panel_sheets.dart';

/// Large circular Play/Pause and Stop (existing playback semantics:
/// Play starts, Pause holds the position, Play resumes, Stop resets).
class PracticePlayButtons extends StatelessWidget {
  const PracticePlayButtons({
    super.key,
    required this.metronome,
    this.diameter = 64,
  });
  final MetronomeController metronome;
  final double diameter;

  @override
  Widget build(BuildContext context) => ListenableBuilder(
    listenable: metronome,
    builder: (context, _) {
      final m = metronome;
      final primary = PrimaryPlayback.of(running: m.running, paused: m.paused);
      final stopSide = (diameter * 0.72).clamp(48.0, 72.0);
      return Row(
        mainAxisSize: MainAxisSize.min,
        children: [
          _Round(
            key: const ValueKey('practice-stop'),
            tooltip: 'Stop metronome',
            icon: Icons.stop_rounded,
            color: PlaybackColors.stop,
            diameter: stopSide,
            onPressed: m.running ? m.stop : null,
          ),
          SizedBox(width: diameter < 64 ? NavaSpace.sm : NavaSpace.md),
          _Round(
            key: const ValueKey('practice-play-pause'),
            tooltip: primary.tooltip,
            icon: primary.icon,
            color: primary.isPause ? PlaybackColors.pause : PlaybackColors.play,
            diameter: diameter,
            onPressed: switch (primary) {
              PrimaryPlayback.start => m.start,
              PrimaryPlayback.pause => m.pause,
              PrimaryPlayback.resume => m.resume,
            },
          ),
        ],
      );
    },
  );
}

class _Round extends StatelessWidget {
  const _Round({
    super.key,
    required this.tooltip,
    required this.icon,
    required this.color,
    required this.diameter,
    required this.onPressed,
  });
  final String tooltip;
  final IconData icon;
  final Color color;
  final double diameter;
  final VoidCallback? onPressed;

  @override
  Widget build(BuildContext context) => IconButton(
    tooltip: tooltip,
    onPressed: onPressed,
    icon: Icon(icon, size: diameter * 0.55),
    padding: EdgeInsets.zero,
    style: IconButton.styleFrom(
      fixedSize: Size.square(diameter),
      minimumSize: Size.square(diameter),
      shape: const CircleBorder(),
      backgroundColor: color,
      foregroundColor: PlaybackColors.icon,
      disabledBackgroundColor: color.withValues(alpha: .3),
      disabledForegroundColor: PlaybackColors.icon.withValues(alpha: .8),
      elevation: onPressed == null ? 0 : 2,
      shadowColor: color.withValues(alpha: .5),
    ),
  );
}

/// The BPM, large, with − and + (press and hold repeats through the
/// system's long-press; tap the number to type or slide a value).
class BpmControl extends StatelessWidget {
  const BpmControl({super.key, required this.metronome, this.large = false});
  final MetronomeController metronome;
  final bool large;

  @override
  Widget build(BuildContext context) => ListenableBuilder(
    listenable: metronome,
    builder: (context, _) {
      final m = metronome;
      final theme = Theme.of(context);
      final accent = ModeAccent.practice.foreground(context);
      return Row(
        mainAxisSize: MainAxisSize.min,
        children: [
          IconButton.filledTonal(
            tooltip: 'Decrease BPM',
            onPressed: m.bpm > 20 ? () => m.change((m) => m.bpm--) : null,
            onLongPress: m.bpm > 20
                ? () => m.change((m) => m.bpm = (m.bpm - 5).clamp(20, 300))
                : null,
            icon: const Icon(Icons.remove_rounded),
            constraints: const BoxConstraints.tightFor(width: 48, height: 48),
          ),
          Tooltip(
            message: 'Set the tempo',
            child: InkWell(
              key: const ValueKey('practice-bpm'),
              borderRadius: BorderRadius.circular(NavaRadii.md),
              onTap: () => showTempoSheet(context, m),
              child: ConstrainedBox(
                constraints: BoxConstraints(
                  minWidth: large ? 112 : 64,
                  minHeight: 48,
                ),
                child: Padding(
                  padding: const EdgeInsets.symmetric(horizontal: 6),
                  child: Column(
                    mainAxisSize: MainAxisSize.min,
                    children: [
                      Text(
                        '${m.bpm}',
                        style:
                            (large
                                    ? theme.textTheme.displaySmall
                                    : theme.textTheme.headlineSmall)
                                ?.copyWith(
                                  fontWeight: FontWeight.w800,
                                  color: accent,
                                  height: 1.0,
                                  fontFeatures: const [
                                    FontFeature.tabularFigures(),
                                  ],
                                ),
                      ),
                      Text(
                        large ? 'BPM · ${m.tempoTerm}' : 'BPM',
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: theme.textTheme.labelSmall?.copyWith(
                          color: theme.colorScheme.onSurfaceVariant,
                        ),
                      ),
                    ],
                  ),
                ),
              ),
            ),
          ),
          IconButton.filledTonal(
            tooltip: 'Increase BPM',
            onPressed: m.bpm < 300 ? () => m.change((m) => m.bpm++) : null,
            onLongPress: m.bpm < 300
                ? () => m.change((m) => m.bpm = (m.bpm + 5).clamp(20, 300))
                : null,
            icon: const Icon(Icons.add_rounded),
            constraints: const BoxConstraints.tightFor(width: 48, height: 48),
          ),
        ],
      );
    },
  );
}

/// Tempo slider (20–300 BPM).
class TempoSlider extends StatelessWidget {
  const TempoSlider({super.key, required this.metronome});
  final MetronomeController metronome;

  @override
  Widget build(BuildContext context) => ListenableBuilder(
    listenable: metronome,
    builder: (context, _) => Slider(
      min: 20,
      max: 300,
      divisions: 280,
      value: metronome.bpm.toDouble().clamp(20, 300),
      label: '${metronome.bpm} BPM',
      activeColor: ModeAccent.practice.foreground(context),
      semanticFormatterCallback: (v) => '${v.round()} beats per minute',
      onChanged: (v) => metronome.change((m) => m.bpm = v.round()),
    ),
  );
}

/// Animated beat dots from the existing metronome state (accent first).
class BeatDots extends StatelessWidget {
  const BeatDots({super.key, required this.metronome, this.dot = 18});
  final MetronomeController metronome;
  final double dot;

  @override
  Widget build(BuildContext context) => ListenableBuilder(
    listenable: metronome,
    builder: (context, _) {
      final m = metronome;
      final theme = Theme.of(context);
      final scheme = theme.colorScheme;
      final count = m.beatCount;
      final current = m.running && !m.countingIn ? m.beat : -1;
      if (count > 12) {
        return Semantics(
          label: m.running ? 'Beat ${m.beat + 1} of $count' : '$count beats',
          child: Text(
            m.running ? '${m.beat + 1} / $count' : '– / $count',
            style: theme.textTheme.titleMedium,
          ),
        );
      }
      final duration = NavaMotion.of(context, const Duration(milliseconds: 90));
      return Semantics(
        label: m.running
            ? 'Beat ${m.beat + 1} of $count'
            : 'Stopped, $count beats per measure',
        excludeSemantics: true,
        child: Wrap(
          spacing: dot * 0.35,
          runSpacing: 4,
          alignment: WrapAlignment.center,
          children: [
            for (var i = 0; i < count; i++)
              AnimatedContainer(
                duration: duration,
                curve: Curves.easeOut,
                width: i == current ? dot * 1.25 : dot,
                height: i == current ? dot * 1.25 : dot,
                decoration: BoxDecoration(
                  shape: BoxShape.circle,
                  color: i == current
                      ? (i == 0 ? NavaColors.amber : NavaColors.emerald)
                      : scheme.surfaceContainerHighest,
                  // The accent beat has a ring: not colour alone.
                  border: i == 0
                      ? Border.all(
                          color: i == current
                              ? NavaColors.amberDeep
                              : scheme.outline,
                          width: 2,
                        )
                      : null,
                ),
              ),
          ],
        ),
      );
    },
  );
}

/// Time signature: the score's in Follow Score, otherwise a quick menu.
class TimeSignatureChip extends StatelessWidget {
  const TimeSignatureChip({super.key, required this.metronome});
  final MetronomeController metronome;

  @override
  Widget build(BuildContext context) => ListenableBuilder(
    listenable: metronome,
    builder: (context, _) {
      final m = metronome;
      final theme = Theme.of(context);
      final label = m.followScore
          ? '${m.activeNumerator}/${m.activeDenominator}'
          : '${m.numerator}/${m.denominator}';
      final chip = Container(
        constraints: const BoxConstraints(minHeight: 40, minWidth: 56),
        padding: const EdgeInsets.symmetric(horizontal: 12),
        alignment: Alignment.center,
        decoration: BoxDecoration(
          color: theme.colorScheme.surfaceContainer,
          borderRadius: BorderRadius.circular(NavaRadii.md),
        ),
        child: Text(
          label,
          style: theme.textTheme.titleMedium?.copyWith(
            fontWeight: FontWeight.w800,
          ),
        ),
      );
      if (m.followScore) {
        return Tooltip(
          message: 'Time signature from the current score measure',
          child: chip,
        );
      }
      return PopupMenuButton<String>(
        key: const ValueKey('practice-time-signature'),
        tooltip: 'Time signature',
        onSelected: (value) {
          if (value == 'custom') {
            m.showCustomTimeSignature();
            m.setDisplayMode(MetronomeDisplayMode.advanced);
            showMetronomeSettingsSheet(context, m);
          } else {
            final parts = value.split('/');
            m.setTimeSignaturePreset(int.parse(parts[0]), int.parse(parts[1]));
          }
        },
        itemBuilder: (_) => [
          for (final v in kCommonMeters)
            CheckedPopupMenuItem(
              value: v,
              checked: v == '${m.numerator}/${m.denominator}',
              child: Text(v),
            ),
          const PopupMenuDivider(),
          const PopupMenuItem(value: 'custom', child: Text('Custom…')),
        ],
        child: chip,
      );
    },
  );
}

/// Standard metronome or Follow Score (the existing operating modes).
class OperationSelector extends StatelessWidget {
  const OperationSelector({
    super.key,
    required this.metronome,
    this.dense = false,
  });
  final MetronomeController metronome;
  final bool dense;

  @override
  Widget build(BuildContext context) => ListenableBuilder(
    listenable: metronome,
    builder: (context, _) => SegmentedButton<bool>(
      key: const ValueKey('practice-operation'),
      showSelectedIcon: false,
      style: SegmentedButton.styleFrom(
        selectedBackgroundColor: ModeAccent.practice.container(context),
        selectedForegroundColor: ModeAccent.practice.foreground(context),
        visualDensity: dense ? VisualDensity.compact : VisualDensity.standard,
      ),
      segments: const [
        ButtonSegment(
          value: false,
          icon: Icon(Icons.av_timer_rounded),
          label: Text('Standard'),
          tooltip: 'Standard metronome (independent of the score)',
        ),
        ButtonSegment(
          value: true,
          icon: Icon(Icons.queue_music_rounded),
          label: Text('Follow Score'),
          tooltip: 'Follow the digital score with a cursor',
        ),
      ],
      selected: {metronome.followScore},
      onSelectionChanged: (v) => metronome.setOperatingMode(v.first),
    ),
  );
}

/// Master volume.
class VolumeControl extends StatelessWidget {
  const VolumeControl({super.key, required this.metronome, this.width = 160});
  final MetronomeController metronome;
  final double width;

  @override
  Widget build(BuildContext context) => ListenableBuilder(
    listenable: metronome,
    builder: (context, _) {
      final m = metronome;
      return Row(
        mainAxisSize: MainAxisSize.min,
        children: [
          IconButton(
            tooltip: m.volume == 0 ? 'Unmute' : 'Mute',
            icon: Icon(
              m.volume == 0
                  ? Icons.volume_off_rounded
                  : Icons.volume_up_rounded,
            ),
            onPressed: () => m.change((m) => m.volume = m.volume == 0 ? 1 : 0),
          ),
          SizedBox(
            width: width,
            child: Slider(
              value: m.volume,
              label: '${(m.volume * 100).round()}%',
              activeColor: ModeAccent.practice.foreground(context),
              semanticFormatterCallback: (v) =>
                  'Volume ${(v * 100).round()} percent',
              onChanged: (v) => m.change((m) => m.volume = v),
            ),
          ),
        ],
      );
    },
  );
}

/// Tap Tempo (the existing tap-tempo estimator).
class TapTempoButton extends StatelessWidget {
  const TapTempoButton({
    super.key,
    required this.metronome,
    this.compact = false,
  });
  final MetronomeController metronome;
  final bool compact;

  @override
  Widget build(BuildContext context) {
    final style = OutlinedButton.styleFrom(
      minimumSize: const Size(48, 48),
      padding: EdgeInsets.symmetric(horizontal: compact ? 10 : 16),
    );
    return Tooltip(
      message: 'Tap Tempo: tap in time to set the BPM',
      child: compact
          ? OutlinedButton(
              key: const ValueKey('practice-tap'),
              style: style,
              onPressed: metronome.tap,
              child: const Text('Tap'),
            )
          : OutlinedButton.icon(
              key: const ValueKey('practice-tap'),
              style: style,
              onPressed: metronome.tap,
              icon: const Icon(Icons.touch_app_rounded),
              label: const Text('Tap Tempo'),
            ),
    );
  }
}

/// Simple / Advanced (the existing presentation modes). Advanced opens the
/// settings sheet.
class DisplayModeToggle extends StatelessWidget {
  const DisplayModeToggle({super.key, required this.metronome});
  final MetronomeController metronome;

  @override
  Widget build(BuildContext context) => ListenableBuilder(
    listenable: metronome,
    builder: (context, _) {
      final advanced = metronome.displayMode == MetronomeDisplayMode.advanced;
      return ToolButton(
        key: const ValueKey('practice-settings'),
        icon: Icons.tune_rounded,
        tooltip: advanced
            ? 'Advanced metronome settings'
            : 'Metronome settings (Simple mode; open for Advanced)',
        label: advanced ? 'Advanced' : 'Simple',
        selected: advanced,
        accent: ModeAccent.practice,
        onPressed: () => showMetronomeSettingsSheet(context, metronome),
      );
    },
  );
}

/// The tempo sheet: big number, slider, typed value and tap tempo.
Future<void> showTempoSheet(BuildContext context, MetronomeController m) =>
    showModalBottomSheet<void>(
      context: context,
      isScrollControlled: true,
      useSafeArea: true,
      showDragHandle: true,
      builder: (sheet) => Padding(
        padding: EdgeInsets.only(
          bottom: MediaQuery.viewInsetsOf(sheet).bottom + NavaSpace.lg,
          left: NavaSpace.xl,
          right: NavaSpace.xl,
        ),
        child: ListenableBuilder(
          listenable: m,
          builder: (context, _) => Column(
            mainAxisSize: MainAxisSize.min,
            children: [
              Text('Tempo', style: Theme.of(context).textTheme.titleLarge),
              const SizedBox(height: NavaSpace.md),
              BpmControl(metronome: m, large: true),
              TempoSlider(metronome: m),
              Row(
                mainAxisAlignment: MainAxisAlignment.center,
                children: [
                  SizedBox(
                    width: 120,
                    child: TextFormField(
                      key: ValueKey('practice-bpm-field-${m.bpm}'),
                      initialValue: '${m.bpm}',
                      textAlign: TextAlign.center,
                      keyboardType: TextInputType.number,
                      inputFormatters: [FilteringTextInputFormatter.digitsOnly],
                      decoration: const InputDecoration(labelText: 'BPM'),
                      onFieldSubmitted: (t) {
                        final v = int.tryParse(t);
                        if (v != null) {
                          m.change((m) => m.bpm = v.clamp(20, 300));
                        }
                      },
                    ),
                  ),
                  const SizedBox(width: NavaSpace.md),
                  TapTempoButton(metronome: m),
                ],
              ),
            ],
          ),
        ),
      ),
    );

/// Every metronome setting: operation, Simple / Advanced, volume, Follow
/// Score cursor and the complete Advanced settings of the desktop panel.
Future<void> showMetronomeSettingsSheet(
  BuildContext context,
  MetronomeController m,
) => showWorkspaceSheet(
  context,
  title: 'Metronome settings',
  heightFactor: 0.85,
  child: ListenableBuilder(
    listenable: m,
    builder: (context, _) {
      final advanced = m.displayMode == MetronomeDisplayMode.advanced;
      return Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          Padding(
            padding: const EdgeInsets.fromLTRB(16, 12, 16, 4),
            child: Wrap(
              spacing: NavaSpace.md,
              runSpacing: NavaSpace.sm,
              crossAxisAlignment: WrapCrossAlignment.center,
              children: [
                OperationSelector(metronome: m),
                SegmentedButton<MetronomeDisplayMode>(
                  key: const ValueKey('practice-display-mode'),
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
                  selected: {m.displayMode},
                  onSelectionChanged: (v) => m.setDisplayMode(v.first),
                ),
                VolumeControl(metronome: m),
                if (m.followScore) MetronomeCursorStyleSelect(metronome: m),
                if (m.followScore) MetronomeValidationSelect(metronome: m),
              ],
            ),
          ),
          MetronomeStatusLine(metronome: m),
          const Divider(height: 1),
          Expanded(
            child: advanced
                ? MetronomeAdvancedSettings(metronome: m)
                : Center(
                    child: Padding(
                      padding: const EdgeInsets.all(NavaSpace.xl),
                      child: Column(
                        mainAxisSize: MainAxisSize.min,
                        children: [
                          Icon(
                            Icons.tune_rounded,
                            size: 40,
                            color: ModeAccent.practice.foreground(context),
                          ),
                          const SizedBox(height: NavaSpace.sm),
                          const Text(
                            'Simple mode shows only the essential controls. '
                            'Choose Advanced for subdivisions, accents, sounds, '
                            'count-in, timed and progressive practice, and the '
                            'Follow Score cursor appearance.',
                            textAlign: TextAlign.center,
                          ),
                          const SizedBox(height: NavaSpace.md),
                          FilledButton.tonal(
                            onPressed: () =>
                                m.setDisplayMode(MetronomeDisplayMode.advanced),
                            child: const Text('Show Advanced settings'),
                          ),
                        ],
                      ),
                    ),
                  ),
          ),
        ],
      );
    },
  ),
);
