// The recognition toolbar: Run Current Page and Run All Pages directly above
// the score, from the moment a document is open, in every layout. It starts
// the existing recognition commands (AppCommands.recognize →
// AppState.runCurrentPage / runAllPages); the rules are in
// state/recognition_toolbar_model.dart.

import 'package:flutter/material.dart';

import '../state/app_state.dart';
import 'actions.dart';
import 'app_scope.dart';
import 'design/tokens.dart';
import 'responsive/form_factor.dart';
import 'responsive/responsive_scope.dart';

class RecognitionToolbar extends StatelessWidget {
  const RecognitionToolbar({super.key, this.showStop = false, this.onDetails});

  /// Show a Stop button while a run is in progress (touch layouts; the
  /// desktop application toolbar has its own Stop).
  final bool showStop;

  /// Opens the recognition messages (progress text and error feedback).
  final VoidCallback? onDetails;

  static const _iconSize = 18.0;
  static const _gap = 8.0;

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final form = ResponsiveScope.of(context);
    final model = s.recognitionToolbar;
    final theme = Theme.of(context);
    final cmd = AppCommands(context);
    final desktop = form == FormFactor.desktop;
    final mobile = form == FormFactor.mobile;
    final labelStyle = (theme.textTheme.labelLarge ?? const TextStyle())
        .copyWith(fontWeight: FontWeight.w600);
    final statusStyle = theme.textTheme.bodySmall;
    final scaler = MediaQuery.textScalerOf(context);
    final hPad = desktop ? 12.0 : 14.0;
    final height = desktop ? 36.0 : 48.0;

    double textWidth(String text, TextStyle? style) {
      final tp = TextPainter(
        text: TextSpan(text: text, style: style),
        textDirection: TextDirection.ltr,
        textScaler: scaler,
        maxLines: 1,
      )..layout();
      final w = tp.width;
      tp.dispose();
      return w;
    }

    double buttonWidth(String label) =>
        hPad * 2 + _iconSize + _gap + textWidth(label, labelStyle) + 2;

    final progress = model.progress;
    final status = progress?.text ?? model.statusText;

    void run(RecognitionScope scope) =>
        cmd.recognize(scope, onDetails: onDetails);

    Widget button(RecognitionScope scope, {bool expand = false}) {
      final current = scope == RecognitionScope.currentPage;
      final accent = current ? ModeAccent.read : ModeAccent.edit;
      final dark = theme.brightness == Brightness.dark;
      final style = current
          ? FilledButton.styleFrom(
              backgroundColor: dark ? accent.solid : accent.deep,
              foregroundColor: Colors.white,
              minimumSize: Size(0, height),
              padding: EdgeInsets.symmetric(horizontal: hPad),
              textStyle: labelStyle,
              visualDensity: desktop ? VisualDensity.compact : null,
            )
          : FilledButton.styleFrom(
              backgroundColor: accent.container(context),
              foregroundColor: accent.foreground(context),
              minimumSize: Size(0, height),
              padding: EdgeInsets.symmetric(horizontal: hPad),
              textStyle: labelStyle,
              side: BorderSide(
                color: accent.foreground(context).withValues(alpha: 0.45),
              ),
              visualDensity: desktop ? VisualDensity.compact : null,
            );
      final b = FilledButton.icon(
        key: ValueKey(
          current ? 'recognize-current-page' : 'recognize-all-pages',
        ),
        style: style,
        onPressed: model.enabled(scope) ? () => run(scope) : null,
        icon: Icon(
          current
              ? Icons.document_scanner_outlined
              : Icons.library_books_outlined,
          size: _iconSize,
        ),
        label: Text(
          scope.label,
          maxLines: 1,
          overflow: TextOverflow.ellipsis,
          softWrap: false,
        ),
      );
      return Tooltip(
        message: model.tooltip(scope),
        child: expand ? SizedBox(width: double.infinity, child: b) : b,
      );
    }

    final stop = showStop && progress != null
        ? TextButton.icon(
            key: const ValueKey('recognize-stop'),
            style: TextButton.styleFrom(
              foregroundColor: ModeAccent.danger.foreground(context),
              minimumSize: Size(0, height),
            ),
            onPressed: progress.cancelling ? null : s.cancelRun,
            icon: const Icon(Icons.stop_rounded, size: _iconSize),
            label: const Text('Stop'),
          )
        : null;

    Widget statusLine({bool expand = true}) {
      final icon = progress != null
          ? SizedBox(
              width: 14,
              height: 14,
              child: CircularProgressIndicator(
                strokeWidth: 2,
                color: ModeAccent.read.foreground(context),
              ),
            )
          : Icon(
              model.currentRecognized
                  ? Icons.check_circle_outline_rounded
                  : Icons.info_outline_rounded,
              size: 16,
              color: model.currentRecognized
                  ? ModeAccent.practice.foreground(context)
                  : theme.colorScheme.onSurfaceVariant,
            );
      final text = Text(
        status,
        key: const ValueKey('recognition-status'),
        maxLines: 1,
        overflow: TextOverflow.ellipsis,
        style: statusStyle?.copyWith(
          color: progress != null
              ? theme.colorScheme.onSurface
              : theme.colorScheme.onSurfaceVariant,
          fontWeight: progress != null ? FontWeight.w600 : null,
        ),
      );
      final row = Row(
        mainAxisSize: expand ? MainAxisSize.max : MainAxisSize.min,
        children: [
          icon,
          const SizedBox(width: 6),
          if (expand) Expanded(child: text) else Flexible(child: text),
        ],
      );
      final tappable = progress != null && onDetails != null
          ? InkWell(
              onTap: onDetails,
              borderRadius: BorderRadius.circular(8),
              child: Padding(
                padding: const EdgeInsets.symmetric(vertical: 6),
                child: row,
              ),
            )
          : row;
      return Semantics(liveRegion: progress != null, child: tappable);
    }

    return LayoutBuilder(
      builder: (context, box) {
        final buttonsWidth =
            buttonWidth(RecognitionScope.currentPage.label) +
            _gap +
            buttonWidth(RecognitionScope.allPages.label);
        final statusWidth =
            24 + 22 + textWidth(status, statusStyle) + (stop == null ? 0 : 96);
        final layout = RecognitionToolbarLayout.of(
          desktop: desktop,
          mobile: mobile,
          width: box.maxWidth,
          buttonsWidth: buttonsWidth,
          // The status may shrink (ellipsis): ask for a useful minimum.
          statusWidth: statusWidth.clamp(0, 220 + (stop == null ? 0 : 96)),
        );
        final Widget body;
        if (progress != null && !layout.showStatus) {
          // No room for both: while a run is in progress (the buttons are
          // disabled anyway) the bar shows what is happening and Stop.
          body = SizedBox(
            height: height,
            child: Row(
              children: [
                Expanded(child: statusLine()),
                ?stop,
              ],
            ),
          );
        } else if (layout.arrangement == RecognitionToolbarArrangement.row &&
            mobile) {
          // Phones: two equal halves of the width (large touch targets).
          body = Row(
            children: [
              Expanded(
                child: button(RecognitionScope.currentPage, expand: true),
              ),
              const SizedBox(width: _gap),
              Expanded(child: button(RecognitionScope.allPages, expand: true)),
            ],
          );
        } else if (layout.arrangement == RecognitionToolbarArrangement.row) {
          body = Row(
            children: [
              button(RecognitionScope.currentPage),
              const SizedBox(width: _gap),
              button(RecognitionScope.allPages),
              if (layout.showStatus) ...[
                const SizedBox(width: 16),
                Expanded(child: statusLine()),
              ] else
                const Spacer(),
              ?stop,
            ],
          );
        } else {
          body = Column(
            mainAxisSize: MainAxisSize.min,
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: [
              button(RecognitionScope.currentPage, expand: true),
              const SizedBox(height: 6),
              button(RecognitionScope.allPages, expand: true),
            ],
          );
        }
        return Material(
          key: const ValueKey('recognition-toolbar'),
          color: theme.colorScheme.surface,
          child: Container(
            decoration: BoxDecoration(
              border: Border(
                bottom: BorderSide(color: theme.colorScheme.outlineVariant),
              ),
            ),
            child: Column(
              mainAxisSize: MainAxisSize.min,
              children: [
                SizedBox(
                  height: 3,
                  child: progress == null
                      ? null
                      : LinearProgressIndicator(
                          minHeight: 3,
                          value: progress.fraction,
                        ),
                ),
                Padding(
                  padding: EdgeInsets.fromLTRB(
                    8,
                    desktop ? 1 : 2,
                    8,
                    desktop ? 4 : 5,
                  ),
                  child: body,
                ),
              ],
            ),
          ),
        );
      },
    );
  }
}
