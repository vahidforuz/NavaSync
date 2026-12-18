// The Read / Edit / Annotate mode selector, shared by every layout: the
// desktop row above the score (segmented), the phone and portrait tablet
// bottom bar and the landscape tablet rail (with Practice).
//
// Its look never depends on the active mode: every button always shows
// the same icon and label, with fixed sizes, font, spacing and radius.
// Selecting a mode changes only colours (background, icon, text) of the
// selected button, in its mode colour; the others stay neutral. The
// selection is also announced to assistive technology (not colour alone).

import 'package:flutter/material.dart';

import '../state/annotations.dart';
import 'design/tokens.dart';

/// One mode of the selector.
class ModeOption<T> {
  const ModeOption({
    required this.value,
    required this.label,
    required this.icon,
    required this.accent,
    required this.description,
    this.key,
  });
  final T value;
  final String label;
  final IconData icon;
  final ModeAccent accent;
  final String description;
  final Key? key;
}

/// Read, Edit and Annotate: one icon, label and colour each, everywhere.
abstract final class ScoreModes {
  static const readIcon = Icons.auto_stories_outlined;
  static const editIcon = Icons.music_note;
  static const annotateIcon = Icons.draw_outlined;

  static const read = ModeOption(
    value: ScoreInteractionMode.read,
    label: 'Read',
    icon: readIcon,
    accent: ModeAccent.read,
    description: 'Read the score',
    key: ValueKey('mode-read'),
  );
  static const edit = ModeOption(
    value: ScoreInteractionMode.edit,
    label: 'Edit',
    icon: editIcon,
    accent: ModeAccent.edit,
    description: 'Edit notes and rests of the digital score',
    key: ValueKey('mode-edit'),
  );
  static const annotate = ModeOption(
    value: ScoreInteractionMode.annotate,
    label: 'Annotate',
    icon: annotateIcon,
    accent: ModeAccent.annotate,
    description: 'Write and highlight on the score',
    key: ValueKey('mode-annotate'),
  );

  static const all = <ModeOption<ScoreInteractionMode>>[read, edit, annotate];
}

enum ModeSelectorLayout {
  /// A horizontal segmented control: icon and label side by side.
  segmented,

  /// Equal-width buttons filling a row: icon above label (bottom bar).
  bar,

  /// Buttons in a column: icon above label (navigation rail).
  rail,
}

class ModeSelector<T> extends StatelessWidget {
  const ModeSelector({
    super.key,
    required this.options,
    required this.selected,
    required this.onSelected,
    this.layout = ModeSelectorLayout.segmented,
  });
  final List<ModeOption<T>> options;
  final T selected;

  /// Null: disabled (e.g. no document).
  final ValueChanged<T>? onSelected;
  final ModeSelectorLayout layout;

  /// Fixed sizes of the segmented layout.
  static const segmentWidth = 108.0, segmentHeight = 34.0;

  /// Its total width (hosts reserve this space; it never changes).
  static double segmentedWidth(int count) => count * segmentWidth + 8;

  @override
  Widget build(BuildContext context) {
    final buttons = [
      for (final o in options)
        _ModeButton<T>(
          key: o.key,
          option: o,
          selected: o.value == selected,
          layout: layout,
          onTap: onSelected == null ? null : () => onSelected!(o.value),
        ),
    ];
    switch (layout) {
      case ModeSelectorLayout.segmented:
        final scheme = Theme.of(context).colorScheme;
        return Semantics(
          container: true,
          label: 'Mode',
          child: Container(
            key: const ValueKey('mode-selector'),
            width: segmentedWidth(options.length),
            height: segmentHeight + 8,
            padding: const EdgeInsets.all(3),
            decoration: BoxDecoration(
              color: scheme.surfaceContainerHighest.withValues(alpha: 0.5),
              borderRadius: BorderRadius.circular(12),
              border: Border.all(color: scheme.outlineVariant),
            ),
            child: Row(children: buttons),
          ),
        );
      case ModeSelectorLayout.bar:
        return Row(
          key: const ValueKey('mode-selector'),
          children: [for (final b in buttons) Expanded(child: b)],
        );
      case ModeSelectorLayout.rail:
        return Column(
          key: const ValueKey('mode-selector'),
          mainAxisSize: MainAxisSize.min,
          children: [
            for (final b in buttons)
              Padding(
                padding: const EdgeInsets.symmetric(vertical: 4, horizontal: 6),
                child: b,
              ),
          ],
        );
    }
  }
}

class _ModeButton<T> extends StatelessWidget {
  const _ModeButton({
    super.key,
    required this.option,
    required this.selected,
    required this.layout,
    required this.onTap,
  });
  final ModeOption<T> option;
  final bool selected;
  final ModeSelectorLayout layout;
  final VoidCallback? onTap;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final scheme = theme.colorScheme;
    final o = option;
    final enabled = onTap != null;
    final fg = !enabled
        ? scheme.onSurface.withValues(alpha: 0.38)
        : selected
        ? o.accent.foreground(context)
        : scheme.onSurfaceVariant;
    final bg = selected && enabled
        ? o.accent.container(context)
        : Colors.transparent;
    final duration = NavaMotion.of(context, NavaMotion.fast);
    // One text style whatever the state: only its colour changes.
    final textStyle =
        (layout == ModeSelectorLayout.segmented
                ? theme.textTheme.labelLarge
                : theme.textTheme.labelMedium)
            ?.copyWith(color: fg, fontWeight: FontWeight.w600);
    final label = Text(
      o.label,
      maxLines: 1,
      overflow: TextOverflow.ellipsis,
      style: textStyle,
    );

    final Widget content = switch (layout) {
      ModeSelectorLayout.segmented => AnimatedContainer(
        duration: duration,
        curve: NavaMotion.curve,
        width: ModeSelector.segmentWidth,
        height: ModeSelector.segmentHeight,
        decoration: BoxDecoration(
          color: bg,
          borderRadius: BorderRadius.circular(9),
        ),
        child: Row(
          mainAxisAlignment: MainAxisAlignment.center,
          children: [
            Icon(o.icon, size: 18, color: fg),
            const SizedBox(width: 6),
            Flexible(child: label),
          ],
        ),
      ),
      ModeSelectorLayout.bar || ModeSelectorLayout.rail => SizedBox(
        height: 56,
        child: Column(
          mainAxisAlignment: MainAxisAlignment.center,
          children: [
            AnimatedContainer(
              duration: duration,
              curve: NavaMotion.curve,
              width: 56,
              height: 32,
              decoration: BoxDecoration(
                color: bg,
                borderRadius: BorderRadius.circular(16),
              ),
              child: Icon(o.icon, size: 24, color: fg),
            ),
            const SizedBox(height: 4),
            label,
          ],
        ),
      ),
    };

    return Semantics(
      button: true,
      selected: selected,
      enabled: enabled,
      label: '${o.label} mode',
      hint: o.description,
      excludeSemantics: true,
      child: Tooltip(
        message: o.description,
        child: InkWell(
          onTap: onTap,
          borderRadius: BorderRadius.circular(
            layout == ModeSelectorLayout.segmented ? 9 : NavaRadii.lg,
          ),
          child: content,
        ),
      ),
    );
  }
}
