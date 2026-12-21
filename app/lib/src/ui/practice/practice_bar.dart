// Practice mode surfaces: the floating playback bar of the score
// workspace, the mini player shown in other modes while the metronome
// runs, and the full-page console of the home screen's Practice tab.

import 'package:flutter/material.dart';

import '../../metronome/metronome_controller.dart';
import '../../metronome/metronome_panel.dart';
import '../../metronome/playback_controls.dart';
import '../design/components.dart';
import '../design/tokens.dart';
import 'practice_controls.dart';

/// The Practice bar above the mode bar. Phones: three compact rows
/// (operation, beats, playback); tablets: one or two wrapped rows with the
/// tempo slider and the volume.
class PracticeBar extends StatelessWidget {
  const PracticeBar({
    super.key,
    required this.metronome,
    required this.compact,
    this.onEvaluate,
  });
  final MetronomeController metronome;
  final bool compact;

  /// Opens Performance Evaluation (step 24); hidden when null.
  final VoidCallback? onEvaluate;

  Widget _evaluate() => IconButton(
    key: const ValueKey('practice-evaluate'),
    tooltip: 'Performance Evaluation',
    onPressed: onEvaluate,
    icon: const Icon(Icons.insights_rounded),
  );

  @override
  Widget build(BuildContext context) {
    final m = metronome;
    return FloatingBar(
      key: const ValueKey('practice-bar'),
      accent: ModeAccent.practice,
      padding: const EdgeInsets.fromLTRB(10, 8, 10, 8),
      child: MediaQuery.withClampedTextScaling(
        maxScaleFactor: 1.3,
        child: compact ? _phone(context, m) : _tablet(context, m),
      ),
    );
  }

  Widget _phone(BuildContext context, MetronomeController m) => Column(
    mainAxisSize: MainAxisSize.min,
    children: [
      Row(
        children: [
          Expanded(
            child: Align(
              alignment: Alignment.centerLeft,
              child: FittedBox(
                fit: BoxFit.scaleDown,
                child: OperationSelector(metronome: m, dense: true),
              ),
            ),
          ),
          const SizedBox(width: NavaSpace.xs),
          TimeSignatureChip(metronome: m),
          DisplayModeToggle(metronome: m),
          if (onEvaluate != null) _evaluate(),
        ],
      ),
      Padding(
        padding: const EdgeInsets.symmetric(vertical: 6),
        child: BeatDots(metronome: m, dot: 14),
      ),
      _FollowStatus(metronome: m),
      Row(
        children: [
          PracticePlayButtons(metronome: m, diameter: 56),
          Expanded(
            child: Center(
              child: FittedBox(
                fit: BoxFit.scaleDown,
                child: BpmControl(metronome: m),
              ),
            ),
          ),
          TapTempoButton(metronome: m, compact: true),
        ],
      ),
    ],
  );

  Widget _tablet(BuildContext context, MetronomeController m) => Column(
    mainAxisSize: MainAxisSize.min,
    children: [
      Wrap(
        alignment: WrapAlignment.center,
        crossAxisAlignment: WrapCrossAlignment.center,
        spacing: NavaSpace.lg,
        runSpacing: NavaSpace.sm,
        children: [
          PracticePlayButtons(metronome: m, diameter: 64),
          BpmControl(metronome: m),
          SizedBox(width: 200, child: TempoSlider(metronome: m)),
          BeatDots(metronome: m, dot: 18),
          TimeSignatureChip(metronome: m),
          TapTempoButton(metronome: m),
          VolumeControl(metronome: m, width: 120),
          OperationSelector(metronome: m, dense: true),
          DisplayModeToggle(metronome: m),
          if (onEvaluate != null) _evaluate(),
        ],
      ),
      _FollowStatus(metronome: m),
    ],
  );
}

/// Follow Score: what the cursor is following (and why it cannot), from
/// the existing status line.
class _FollowStatus extends StatelessWidget {
  const _FollowStatus({required this.metronome});
  final MetronomeController metronome;

  @override
  Widget build(BuildContext context) => ListenableBuilder(
    listenable: metronome,
    builder: (context, _) => metronome.followScore || metronome.error != null
        ? MetronomeStatusLine(metronome: metronome)
        : const SizedBox.shrink(),
  );
}

/// While the metronome runs outside Practice mode (or in full-screen
/// reading): a small pill with the beat, the BPM, Pause/Play and Stop, and
/// a way back to Practice.
class MiniPlayer extends StatelessWidget {
  const MiniPlayer({super.key, required this.metronome, this.onOpen});
  final MetronomeController metronome;
  final VoidCallback? onOpen;

  @override
  Widget build(BuildContext context) => ListenableBuilder(
    listenable: metronome,
    builder: (context, _) {
      final m = metronome;
      if (!m.running) return const SizedBox.shrink();
      final theme = Theme.of(context);
      final primary = PrimaryPlayback.of(running: m.running, paused: m.paused);
      return FloatingBar(
        key: const ValueKey('mini-player'),
        accent: ModeAccent.practice,
        padding: const EdgeInsets.symmetric(horizontal: 4, vertical: 2),
        child: Row(
          mainAxisSize: MainAxisSize.min,
          children: [
            IconButton(
              tooltip: primary.tooltip,
              icon: Icon(primary.icon),
              color: primary.isPause
                  ? PlaybackColors.pause
                  : PlaybackColors.play,
              onPressed: switch (primary) {
                PrimaryPlayback.start => m.start,
                PrimaryPlayback.pause => m.pause,
                PrimaryPlayback.resume => m.resume,
              },
            ),
            Tooltip(
              message: 'Open Practice',
              child: InkWell(
                borderRadius: BorderRadius.circular(NavaRadii.sm),
                onTap: onOpen,
                child: ConstrainedBox(
                  constraints: const BoxConstraints(minHeight: 48),
                  child: Padding(
                    padding: const EdgeInsets.symmetric(horizontal: 6),
                    child: Row(
                      mainAxisSize: MainAxisSize.min,
                      children: [
                        _Pulse(metronome: m),
                        const SizedBox(width: 8),
                        Text(
                          '${m.bpm} BPM',
                          style: theme.textTheme.labelLarge?.copyWith(
                            fontWeight: FontWeight.w800,
                          ),
                        ),
                      ],
                    ),
                  ),
                ),
              ),
            ),
            IconButton(
              tooltip: 'Stop metronome',
              icon: const Icon(Icons.stop_rounded),
              color: PlaybackColors.stop,
              onPressed: m.stop,
            ),
          ],
        ),
      );
    },
  );
}

class _Pulse extends StatelessWidget {
  const _Pulse({required this.metronome});
  final MetronomeController metronome;

  @override
  Widget build(BuildContext context) {
    final m = metronome;
    final on = m.running && !m.paused && m.subBeat == 0;
    return AnimatedContainer(
      duration: NavaMotion.of(context, const Duration(milliseconds: 80)),
      width: 26,
      height: 26,
      alignment: Alignment.center,
      decoration: BoxDecoration(
        shape: BoxShape.circle,
        color: on
            ? (m.beat == 0 ? NavaColors.amber : NavaColors.emerald)
            : Theme.of(context).colorScheme.surfaceContainerHighest,
      ),
      child: Text(
        '${m.beat + 1}',
        style: Theme.of(context).textTheme.labelSmall?.copyWith(
          fontWeight: FontWeight.w800,
          color: on ? Colors.black : null,
        ),
      ),
    );
  }
}

/// The home screen's Practice tab: the metronome alone (Standard mode
/// works without a score), large and centred.
class PracticeConsole extends StatelessWidget {
  const PracticeConsole({super.key, required this.metronome});
  final MetronomeController metronome;

  @override
  Widget build(BuildContext context) {
    final m = metronome;
    final theme = Theme.of(context);
    return LayoutBuilder(
      builder: (context, box) {
        final wide = box.maxWidth >= 600;
        return SingleChildScrollView(
          padding: const EdgeInsets.all(NavaSpace.lg),
          child: Center(
            child: ConstrainedBox(
              constraints: const BoxConstraints(maxWidth: 560),
              child: NavaCard(
                padding: const EdgeInsets.all(NavaSpace.xl),
                child: Column(
                  children: [
                    Row(
                      children: [
                        const IconBadge(
                          icon: Icons.av_timer_rounded,
                          accent: ModeAccent.practice,
                        ),
                        const SizedBox(width: NavaSpace.md),
                        Expanded(
                          child: Column(
                            crossAxisAlignment: CrossAxisAlignment.start,
                            children: [
                              Text(
                                'Metronome',
                                style: theme.textTheme.titleLarge,
                              ),
                              Text(
                                'Practice with a steady pulse. Open a score to follow it.',
                                style: theme.textTheme.bodySmall?.copyWith(
                                  color: theme.colorScheme.onSurfaceVariant,
                                ),
                              ),
                            ],
                          ),
                        ),
                        DisplayModeToggle(metronome: m),
                      ],
                    ),
                    const SizedBox(height: NavaSpace.xl),
                    BpmControl(metronome: m, large: true),
                    TempoSlider(metronome: m),
                    const SizedBox(height: NavaSpace.md),
                    BeatDots(metronome: m, dot: wide ? 24 : 20),
                    const SizedBox(height: NavaSpace.xl),
                    PracticePlayButtons(metronome: m, diameter: 84),
                    const SizedBox(height: NavaSpace.xl),
                    Wrap(
                      alignment: WrapAlignment.center,
                      crossAxisAlignment: WrapCrossAlignment.center,
                      spacing: NavaSpace.md,
                      runSpacing: NavaSpace.md,
                      children: [
                        TimeSignatureChip(metronome: m),
                        TapTempoButton(metronome: m),
                        VolumeControl(metronome: m, width: 140),
                      ],
                    ),
                    const SizedBox(height: NavaSpace.sm),
                    MetronomeStatusLine(metronome: m),
                  ],
                ),
              ),
            ),
          ),
        );
      },
    );
  }
}
