import 'package:flutter/material.dart';

import 'metronome_controller.dart';

/// What the primary (Play/Pause) metronome button does in a given state.
enum PrimaryPlayback {
  /// Stopped: green Play starts the metronome.
  start('Start metronome', Icons.play_arrow_rounded),

  /// Running: orange Pause pauses it (clicks and the score position hold).
  pause('Pause metronome', Icons.pause_rounded),

  /// Paused: green Play resumes from the held position.
  resume('Resume metronome', Icons.play_arrow_rounded);

  const PrimaryPlayback(this.tooltip, this.icon);
  final String tooltip;
  final IconData icon;

  static PrimaryPlayback of({required bool running, required bool paused}) =>
      !running ? start : (paused ? resume : pause);

  bool get isPause => this == pause;
}

/// Fixed playback colours (the same in light and dark themes; white icons on
/// them have at least 3:1 contrast, the WCAG minimum for graphics).
abstract final class PlaybackColors {
  static const play = Color(0xFF15803D);
  static const pause = Color(0xFFD97706);
  static const stop = Color(0xFFDC2626);
  static const icon = Colors.white;
}

/// Sizes of the playback buttons: full (panel toolbar) and compact
/// (minimized header). The primary button keeps one size in every state so
/// the toolbar does not move when Play turns into Pause.
class PlaybackSizes {
  const PlaybackSizes(this.primary, this.primaryIcon, this.stop, this.stopIcon);
  final double primary, primaryIcon, stop, stopIcon;
  static const full = PlaybackSizes(46, 27, 38, 21);
  static const compact = PlaybackSizes(34, 22, 30, 18);
}

/// The metronome's Play/Pause and Stop buttons (Simple, Advanced and
/// minimized panels; Independent and Follow Score). Uses the existing
/// controller methods only: start, pause, resume and stop.
class MetronomePlaybackButtons extends StatelessWidget {
  const MetronomePlaybackButtons({
    super.key,
    required this.metronome,
    this.compact = false,
  });
  final MetronomeController metronome;
  final bool compact;

  @override
  Widget build(BuildContext context) {
    final m = metronome;
    final size = compact ? PlaybackSizes.compact : PlaybackSizes.full;
    final primary = PrimaryPlayback.of(running: m.running, paused: m.paused);
    return Row(
      mainAxisSize: MainAxisSize.min,
      children: [
        _RoundButton(
          key: const ValueKey('metronome-play-pause'),
          tooltip: primary.tooltip,
          icon: primary.icon,
          color: primary.isPause ? PlaybackColors.pause : PlaybackColors.play,
          diameter: size.primary,
          iconSize: size.primaryIcon,
          onPressed: switch (primary) {
            PrimaryPlayback.start => m.start,
            PrimaryPlayback.pause => m.pause,
            PrimaryPlayback.resume => m.resume,
          },
        ),
        SizedBox(width: compact ? 4 : 6),
        _RoundButton(
          key: const ValueKey('metronome-stop'),
          tooltip: 'Stop metronome',
          icon: Icons.stop_rounded,
          color: PlaybackColors.stop,
          diameter: size.stop,
          iconSize: size.stopIcon,
          // Always shown (no layout movement); enabled while running/paused.
          onPressed: m.running ? m.stop : null,
        ),
      ],
    );
  }
}

class _RoundButton extends StatelessWidget {
  const _RoundButton({
    super.key,
    required this.tooltip,
    required this.icon,
    required this.color,
    required this.diameter,
    required this.iconSize,
    required this.onPressed,
  });
  final String tooltip;
  final IconData icon;
  final Color color;
  final double diameter, iconSize;
  final VoidCallback? onPressed;

  @override
  Widget build(BuildContext context) => IconButton(
    tooltip: tooltip,
    onPressed: onPressed,
    icon: Icon(icon, size: iconSize),
    padding: EdgeInsets.zero,
    style: IconButton.styleFrom(
      fixedSize: Size.square(diameter),
      minimumSize: Size.square(diameter),
      maximumSize: Size.square(diameter),
      shape: const CircleBorder(),
      backgroundColor: color,
      foregroundColor: PlaybackColors.icon,
      disabledBackgroundColor: color.withValues(alpha: .35),
      disabledForegroundColor: PlaybackColors.icon.withValues(alpha: .75),
      tapTargetSize: MaterialTapTargetSize.shrinkWrap,
      visualDensity: VisualDensity.standard,
      elevation: onPressed == null ? 0 : 1,
      shadowColor: Colors.black54,
    ),
  );
}
