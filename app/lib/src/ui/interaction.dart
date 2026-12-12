// Pointer interaction with recognised symbols, in image coordinates (the
// layer sits inside the InteractiveViewer child, so pointer positions are
// already transformed into the displayed image's coordinate space).
//
//  * hover highlights the symbol under the pointer;
//  * click selects it; Ctrl+click toggles it; Shift+click adds it;
//    click on empty paper clears the selection;
//  * with the selection tool, dragging selects every symbol touched by the
//    rectangle (Shift: add to the selection).

import 'package:flutter/gestures.dart';
import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../models/pipeline.dart';
import '../state/app_state.dart';
import '../state/correction.dart';
import 'app_scope.dart';
import 'overlay_painter.dart';

class SymbolInteractionLayer extends StatefulWidget {
  const SymbolInteractionLayer({super.key, required this.view});
  final ScoreView view;

  @override
  State<SymbolInteractionLayer> createState() => _SymbolInteractionLayerState();
}

class _SymbolInteractionLayerState extends State<SymbolInteractionLayer> {
  Offset? _down;
  Rect? _drag;

  bool get _ctrl => HardwareKeyboard.instance.isControlPressed || HardwareKeyboard.instance.isMetaPressed;
  bool get _shift => HardwareKeyboard.instance.isShiftPressed;

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final space = widget.view.space;
    final selecting = s.correcting ? s.correctionTool == CorrectionTool.select : s.tool == ViewerTool.select;
    final MouseCursor cursor;
    if (s.correcting) {
      cursor = s.correctionTool == CorrectionTool.select && s.hovered != null
          ? SystemMouseCursors.click
          : s.correctionTool.cursor;
    } else {
      cursor = selecting ? SystemMouseCursors.precise : (s.hovered != null ? SystemMouseCursors.click : MouseCursor.defer);
    }
    return MouseRegion(
      key: ValueKey('interaction-${widget.view.name}'),
      cursor: cursor,
      onHover: (e) => s.setHovered(s.symbolAt(e.localPosition, space, tolerance: 3 / s.zoom)),
      onExit: (_) => s.setHovered(null),
      child: Listener(
        behavior: HitTestBehavior.opaque,
        onPointerDown: (e) {
          if (e.buttons != kPrimaryButton) return;
          _down = e.localPosition;
          if (selecting) setState(() => _drag = Rect.fromPoints(_down!, _down!));
        },
        onPointerMove: (e) {
          if (selecting && _down != null) setState(() => _drag = Rect.fromPoints(_down!, e.localPosition));
        },
        onPointerCancel: (_) => setState(() {
          _down = null;
          _drag = null;
        }),
        onPointerUp: (e) {
          final down = _down;
          _down = null;
          if (down == null) return;
          final movedOnScreen = (e.localPosition - down).distance * s.zoom;
          if (movedOnScreen < 5) {
            final id = s.symbolAt(e.localPosition, space, tolerance: 3 / s.zoom);
            if (id == null) {
              if (!_ctrl && !_shift) s.clearSelection();
            } else {
              s.select(id, toggle: _ctrl, additive: _shift);
            }
          } else if (selecting && _drag != null) {
            s.selectMany(s.symbolsIn(_drag!, space), additive: _shift);
          }
          if (_drag != null) setState(() => _drag = null);
        },
        child: _drag == null
            ? const SizedBox.expand()
            : CustomPaint(
                painter: SelectionRectPainter(_drag!, s.zoom),
                child: const SizedBox.expand(),
              ),
      ),
    );
  }
}
