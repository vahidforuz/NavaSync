// Reusable NavaSync components: logo, cards, floating toolbars, tool
// buttons with a coloured selected state, status pills and section titles.
// Every interactive element has a 48 × 48 minimum target on touch layouts,
// a tooltip and a semantics label; selection is never shown by colour alone
// (filled background, filled icon and bold label).

import 'package:flutter/material.dart';

import '../responsive/responsive_scope.dart';
import 'tokens.dart';

/// The NavaSync icon (the bundled application icon, never redrawn).
class NavaLogo extends StatelessWidget {
  const NavaLogo({super.key, this.size = 40});
  final double size;

  static const asset = 'assets/icons/navasync_icon.png';

  @override
  Widget build(BuildContext context) => Semantics(
    label: 'MaestroVision',
    image: true,
    child: Image.asset(
      asset,
      width: size,
      height: size,
      filterQuality: FilterQuality.medium,
      excludeFromSemantics: true,
      // Only if the asset is missing from a broken bundle.
      errorBuilder: (context, error, stack) =>
          Icon(Icons.music_note_rounded, size: size * 0.8),
    ),
  );
}

/// Logo and application name.
class NavaWordmark extends StatelessWidget {
  const NavaWordmark({super.key, this.size = 36});
  final double size;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    return Row(
      mainAxisSize: MainAxisSize.min,
      children: [
        NavaLogo(size: size),
        SizedBox(width: size * 0.3),
        Text(
          'MaestroVision',
          style: theme.textTheme.titleLarge?.copyWith(
            fontWeight: FontWeight.w800,
            letterSpacing: -0.3,
          ),
        ),
      ],
    );
  }
}

/// A rounded white card with a soft border; tappable when [onTap] is set.
class NavaCard extends StatelessWidget {
  const NavaCard({
    super.key,
    required this.child,
    this.onTap,
    this.onLongPress,
    this.padding = const EdgeInsets.all(NavaSpace.lg),
    this.color,
    this.semanticsLabel,
  });
  final Widget child;
  final VoidCallback? onTap;
  final VoidCallback? onLongPress;
  final EdgeInsetsGeometry padding;
  final Color? color;
  final String? semanticsLabel;

  @override
  Widget build(BuildContext context) {
    final scheme = Theme.of(context).colorScheme;
    final card = Material(
      color: color ?? scheme.surfaceContainerLowest,
      shape: RoundedRectangleBorder(
        borderRadius: BorderRadius.circular(NavaRadii.lg),
        side: BorderSide(color: scheme.outlineVariant.withValues(alpha: 0.7)),
      ),
      clipBehavior: Clip.antiAlias,
      child: InkWell(
        onTap: onTap,
        onLongPress: onLongPress,
        child: Padding(padding: padding, child: child),
      ),
    );
    return semanticsLabel == null
        ? card
        : Semantics(button: onTap != null, label: semanticsLabel, child: card);
  }
}

/// A floating rounded toolbar container (contextual tools over the score).
class FloatingBar extends StatelessWidget {
  const FloatingBar({
    super.key,
    required this.child,
    this.padding = const EdgeInsets.symmetric(horizontal: 6, vertical: 4),
    this.accent,
    this.radius = NavaRadii.xl,
  });
  final Widget child;
  final EdgeInsetsGeometry padding;

  /// A thin accent line on the top edge (the mode colour).
  final ModeAccent? accent;
  final double radius;

  @override
  Widget build(BuildContext context) {
    final scheme = Theme.of(context).colorScheme;
    return DecoratedBox(
      decoration: BoxDecoration(
        color: scheme.surfaceContainerLow,
        borderRadius: BorderRadius.circular(radius),
        boxShadow: navaShadow(context),
        border: Border.all(
          color: accent == null
              ? scheme.outlineVariant.withValues(alpha: 0.7)
              : accent!.solid.withValues(alpha: 0.45),
        ),
      ),
      child: Material(
        type: MaterialType.transparency,
        child: Padding(padding: padding, child: child),
      ),
    );
  }
}

/// A tool button: icon (and optional label) with a 48 dp target on touch.
/// The selected state has a tinted background, the accent colour and a
/// filled icon when one is given.
class ToolButton extends StatelessWidget {
  const ToolButton({
    super.key,
    required this.icon,
    required this.tooltip,
    required this.onPressed,
    this.selectedIcon,
    this.label,
    this.selected = false,
    this.accent = ModeAccent.read,
    this.destructive = false,
    this.size,
  });
  final IconData icon;
  final IconData? selectedIcon;
  final String tooltip;
  final String? label;
  final VoidCallback? onPressed;
  final bool selected;
  final ModeAccent accent;
  final bool destructive;

  /// Minimum side of the button (default: 48 on touch, 36 on desktop).
  final double? size;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final scheme = theme.colorScheme;
    final touch = ResponsiveScope.of(context).touchFirst;
    final side = size ?? (touch ? 48.0 : 36.0);
    final enabled = onPressed != null;
    final fg = !enabled
        ? scheme.onSurface.withValues(alpha: 0.38)
        : destructive
        ? ModeAccent.danger.foreground(context)
        : selected
        ? accent.foreground(context)
        : scheme.onSurfaceVariant;
    final iconWidget = Icon(
      selected ? (selectedIcon ?? icon) : icon,
      color: fg,
      size: touch ? 24 : 20,
    );
    final content = label == null
        ? iconWidget
        : Column(
            mainAxisSize: MainAxisSize.min,
            children: [
              iconWidget,
              const SizedBox(height: 2),
              Text(
                label!,
                maxLines: 1,
                overflow: TextOverflow.ellipsis,
                style: theme.textTheme.labelSmall?.copyWith(
                  color: fg,
                  fontWeight: selected ? FontWeight.w700 : FontWeight.w500,
                ),
              ),
            ],
          );
    return Semantics(
      button: true,
      selected: selected,
      enabled: enabled,
      label: label ?? tooltip,
      excludeSemantics: true,
      child: Tooltip(
        message: tooltip,
        child: Padding(
          padding: const EdgeInsets.all(2),
          child: Material(
            color: selected ? accent.container(context) : Colors.transparent,
            shape: RoundedRectangleBorder(
              borderRadius: BorderRadius.circular(NavaRadii.md),
            ),
            clipBehavior: Clip.antiAlias,
            child: InkWell(
              onTap: onPressed,
              child: ConstrainedBox(
                constraints: BoxConstraints(
                  minWidth: label == null ? side : side + 12,
                  minHeight: side,
                ),
                child: Padding(
                  padding: const EdgeInsets.symmetric(horizontal: 6),
                  child: Center(child: content),
                ),
              ),
            ),
          ),
        ),
      ),
    );
  }
}

/// A compact pill with an icon and a short text (status, warnings). Always
/// carries text: never colour alone.
class StatusPill extends StatelessWidget {
  const StatusPill({
    super.key,
    required this.icon,
    required this.label,
    this.accent = ModeAccent.warning,
    this.onTap,
    this.tooltip,
  });
  final IconData icon;
  final String label;
  final ModeAccent accent;
  final VoidCallback? onTap;
  final String? tooltip;

  @override
  Widget build(BuildContext context) {
    final fg = accent.foreground(context);
    final pill = Material(
      color: accent.container(context),
      shape: const StadiumBorder(),
      clipBehavior: Clip.antiAlias,
      child: InkWell(
        onTap: onTap,
        child: ConstrainedBox(
          constraints: const BoxConstraints(minHeight: 32),
          child: Padding(
            padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 4),
            child: Row(
              mainAxisSize: MainAxisSize.min,
              children: [
                Icon(icon, size: 16, color: fg),
                const SizedBox(width: 6),
                Flexible(
                  child: Text(
                    label,
                    maxLines: 1,
                    overflow: TextOverflow.ellipsis,
                    style: Theme.of(context).textTheme.labelMedium
                        ?.copyWith(color: fg, fontWeight: FontWeight.w700),
                  ),
                ),
              ],
            ),
          ),
        ),
      ),
    );
    return Semantics(
      button: onTap != null,
      label: tooltip ?? label,
      excludeSemantics: true,
      child: tooltip == null ? pill : Tooltip(message: tooltip!, child: pill),
    );
  }
}

/// A section title with an optional trailing action.
class SectionTitle extends StatelessWidget {
  const SectionTitle(this.text, {super.key, this.trailing, this.padding});
  final String text;
  final Widget? trailing;
  final EdgeInsetsGeometry? padding;

  @override
  Widget build(BuildContext context) => Padding(
    padding:
        padding ??
        const EdgeInsets.fromLTRB(
          NavaSpace.xs,
          NavaSpace.lg,
          NavaSpace.xs,
          NavaSpace.sm,
        ),
    child: Row(
      children: [
        Expanded(
          child: Semantics(
            header: true,
            child: Text(
              text,
              maxLines: 1,
              overflow: TextOverflow.ellipsis,
              style: Theme.of(context).textTheme.titleMedium
                  ?.copyWith(fontWeight: FontWeight.w700),
            ),
          ),
        ),
        ?trailing,
      ],
    ),
  );
}

/// A round coloured icon badge (quick actions, list leading icons).
class IconBadge extends StatelessWidget {
  const IconBadge({
    super.key,
    required this.icon,
    required this.accent,
    this.size = 44,
  });
  final IconData icon;
  final ModeAccent accent;
  final double size;

  @override
  Widget build(BuildContext context) => Container(
    width: size,
    height: size,
    decoration: BoxDecoration(
      color: accent.container(context),
      borderRadius: BorderRadius.circular(size * 0.32),
    ),
    child: Icon(icon, color: accent.foreground(context), size: size * 0.52),
  );
}
