// Feature 20: the score status bar above the score in the default
// (production) interface. It replaces the technical recognition toolbar
// (Run Current Page / Run All Pages, kept with the advanced recognition
// tools): while a score is recognized it shows "Recognizing your score…",
// the page in progress, the real overall progress and Cancel; afterwards
// Retry or Resume when something is missing, and Generate Digital Score
// when automatic recognition is off. The rules are in
// state/auto_recognition.dart (ScoreStatusModel).

import 'package:flutter/material.dart';

import '../state/app_state.dart';
import 'app_scope.dart';
import 'design/tokens.dart';
import 'responsive/form_factor.dart';
import 'responsive/responsive_scope.dart';

class ScoreStatusBar extends StatelessWidget {
  const ScoreStatusBar({super.key, this.onDetails});

  /// Opens the recognition messages (Details of an error), or null.
  final VoidCallback? onDetails;

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final m = s.scoreStatus;
    if (!m.visible) return const SizedBox.shrink(key: ValueKey('score-status-hidden'));
    final theme = Theme.of(context);
    final form = ResponsiveScope.of(context);
    final desktop = form == FormFactor.desktop;
    final mobile = form == FormFactor.mobile;
    final height = desktop ? 34.0 : 44.0;
    final accent = m.isError
        ? ModeAccent.danger
        : m.active
        ? ModeAccent.read
        : ModeAccent.warning;

    final icon = m.active
        ? SizedBox(
            width: 16,
            height: 16,
            child: CircularProgressIndicator(
              strokeWidth: 2,
              value: m.status.fraction,
              color: accent.foreground(context),
            ),
          )
        : Icon(
            m.isError
                ? Icons.error_outline_rounded
                : m.status.phase == AutoRecognitionPhase.cancelled
                ? Icons.pause_circle_outline_rounded
                : Icons.music_note_outlined,
            size: 18,
            color: accent.foreground(context),
          );

    final text = Column(
      mainAxisSize: MainAxisSize.min,
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Text(
          m.title,
          key: const ValueKey('score-status-title'),
          maxLines: 1,
          overflow: TextOverflow.ellipsis,
          style: theme.textTheme.labelLarge?.copyWith(fontWeight: FontWeight.w600),
        ),
        Text(
          m.detail,
          key: const ValueKey('score-status-detail'),
          maxLines: mobile ? 2 : 1,
          overflow: TextOverflow.ellipsis,
          style: theme.textTheme.bodySmall?.copyWith(
            color: theme.colorScheme.onSurfaceVariant,
          ),
        ),
      ],
    );

    final buttonStyle = FilledButton.styleFrom(
      minimumSize: Size(0, height),
      visualDensity: desktop ? VisualDensity.compact : null,
    );
    final actions = <Widget>[
      if (m.active)
        Tooltip(
          message: 'Stop recognition after the step in progress. Recognized pages are kept.',
          child: TextButton.icon(
            key: const ValueKey('score-status-cancel'),
            style: TextButton.styleFrom(
              foregroundColor: ModeAccent.danger.foreground(context),
              minimumSize: Size(0, height),
            ),
            onPressed: m.canCancel ? s.cancelAutomaticRecognition : null,
            icon: const Icon(Icons.close_rounded, size: 18),
            label: const Text('Cancel'),
          ),
        ),
      if (m.canRetry)
        Tooltip(
          message: m.status.phase == AutoRecognitionPhase.cancelled
              ? 'Continue recognizing the pages that are not recognized yet'
              : 'Recognize the failed pages again and regenerate the digital score',
          child: FilledButton.tonalIcon(
            key: const ValueKey('score-status-retry'),
            style: buttonStyle,
            onPressed: () => s.startAutomaticRecognition(),
            icon: const Icon(Icons.refresh_rounded, size: 18),
            label: Text(m.retryLabel),
          ),
        ),
      if (m.canGenerate)
        Tooltip(
          message: 'Recognize the score and generate its digital score',
          child: FilledButton.icon(
            key: const ValueKey('score-status-generate'),
            style: buttonStyle,
            onPressed: () => s.startAutomaticRecognition(),
            icon: const Icon(Icons.auto_awesome_rounded, size: 18),
            label: const Text('Generate Digital Score'),
          ),
        ),
      if (m.isError && onDetails != null && !mobile)
        TextButton(
          key: const ValueKey('score-status-details'),
          onPressed: onDetails,
          child: const Text('Details'),
        ),
    ];

    final row = Row(
      children: [
        icon,
        const SizedBox(width: 10),
        Expanded(child: text),
        if (actions.isNotEmpty) const SizedBox(width: 8),
        ...actions,
      ],
    );

    return Material(
      key: const ValueKey('score-status-bar'),
      color: m.isError
          ? accent.container(context).withValues(alpha: 0.5)
          : theme.colorScheme.surface,
      child: Container(
        decoration: BoxDecoration(
          border: Border(bottom: BorderSide(color: theme.colorScheme.outlineVariant)),
        ),
        child: Column(
          mainAxisSize: MainAxisSize.min,
          children: [
            SizedBox(
              height: 3,
              child: m.active
                  ? LinearProgressIndicator(
                      key: const ValueKey('score-status-progress'),
                      minHeight: 3,
                      // Real progress only: indeterminate until it is known.
                      value: m.status.phase == AutoRecognitionPhase.generating
                          ? null
                          : m.status.fraction,
                    )
                  : null,
            ),
            Semantics(
              liveRegion: m.active,
              container: true,
              child: Padding(
                padding: EdgeInsets.fromLTRB(12, desktop ? 3 : 6, 8, desktop ? 4 : 6),
                child: mobile && actions.length > 1
                    ? Column(
                        crossAxisAlignment: CrossAxisAlignment.stretch,
                        mainAxisSize: MainAxisSize.min,
                        children: [
                          Row(children: [icon, const SizedBox(width: 10), Expanded(child: text)]),
                          const SizedBox(height: 4),
                          Wrap(alignment: WrapAlignment.end, spacing: 8, children: actions),
                        ],
                      )
                    : row,
              ),
            ),
          ],
        ),
      ),
    );
  }
}
