// Pointer interaction with recognised symbols, in image coordinates (the
// layer sits inside the InteractiveViewer child, so pointer positions are
// already transformed into the displayed image's coordinate space).
//
// Inspection (and the Select tool of correction mode):
//  * hover highlights the symbol under the pointer;
//  * click selects it; Ctrl+click toggles it; Shift+click adds it;
//    click on empty paper clears the selection;
//  * with the selection tool, dragging selects every symbol touched by the
//    rectangle (Shift: add to the selection).
//
// Correction tools (see CorrectionTool) draw on the page; a symbol being
// added (the draft) can be moved by dragging inside it and resized with its
// handles.

import 'package:flutter/gestures.dart';
import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../models/pipeline.dart';
import '../models/recognition.dart';
import '../state/app_state.dart';
import '../state/correction.dart';
import 'app_scope.dart';
import 'overlay_painter.dart';

/// Handles of a box: corners, edges, or the inside (move).
enum BoxHandle { tl, tr, br, bl, t, r, b, l, move }

/// The handle of [r] at [p] (within [tol]), or null.
BoxHandle? hitHandle(Rect r, Offset p, double tol) {
  final pts = {
    BoxHandle.tl: r.topLeft,
    BoxHandle.tr: r.topRight,
    BoxHandle.br: r.bottomRight,
    BoxHandle.bl: r.bottomLeft,
    BoxHandle.t: r.topCenter,
    BoxHandle.r: r.centerRight,
    BoxHandle.b: r.bottomCenter,
    BoxHandle.l: r.centerLeft,
  };
  for (final e in pts.entries) {
    if ((e.value - p).distance <= tol) return e.key;
  }
  return r.inflate(tol / 2).contains(p) ? BoxHandle.move : null;
}

/// [r] after dragging handle [h] by [delta] (normalised: never inverted).
Rect applyHandle(Rect r, BoxHandle h, Offset delta) {
  double l = r.left, t = r.top, rt = r.right, b = r.bottom;
  switch (h) {
    case BoxHandle.move:
      return r.shift(delta);
    case BoxHandle.tl:
      l += delta.dx;
      t += delta.dy;
    case BoxHandle.tr:
      rt += delta.dx;
      t += delta.dy;
    case BoxHandle.br:
      rt += delta.dx;
      b += delta.dy;
    case BoxHandle.bl:
      l += delta.dx;
      b += delta.dy;
    case BoxHandle.t:
      t += delta.dy;
    case BoxHandle.r:
      rt += delta.dx;
    case BoxHandle.b:
      b += delta.dy;
    case BoxHandle.l:
      l += delta.dx;
  }
  return Rect.fromPoints(Offset(l, t), Offset(rt, b));
}

MouseCursor cursorForHandle(BoxHandle h) => switch (h) {
      BoxHandle.tl || BoxHandle.br => SystemMouseCursors.resizeUpLeftDownRight,
      BoxHandle.tr || BoxHandle.bl => SystemMouseCursors.resizeUpRightDownLeft,
      BoxHandle.t || BoxHandle.b => SystemMouseCursors.resizeUpDown,
      BoxHandle.l || BoxHandle.r => SystemMouseCursors.resizeLeftRight,
      BoxHandle.move => SystemMouseCursors.move,
    };

class SymbolInteractionLayer extends StatefulWidget {
  const SymbolInteractionLayer({super.key, required this.view});
  final ScoreView view;

  @override
  State<SymbolInteractionLayer> createState() => _SymbolInteractionLayerState();
}

class _SymbolInteractionLayerState extends State<SymbolInteractionLayer> {
  Offset? _down;
  Rect? _drag;
  Offset? _hoverPoint;
  Offset? _lineEnd;
  // Draft being moved or resized.
  BoxHandle? _draftHandle;
  Rect? _draftStart;
  Rect? _draftLive;

  bool get _ctrl => HardwareKeyboard.instance.isControlPressed || HardwareKeyboard.instance.isMetaPressed;
  bool get _shift => HardwareKeyboard.instance.isShiftPressed;

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final space = widget.view.space;
    final geometry = s.current?.geometry;
    final tool = s.correcting ? s.correctionTool : null;
    final selecting = s.correcting ? tool == CorrectionTool.select : s.tool == ViewerTool.select;
    final draft = s.draft;
    final draftRect = _draftLive ?? draft?.boundsIn(space, geometry);
    final tol = 7 / s.zoom;

    MouseCursor cursor;
    if (tool != null) {
      final h = draftRect != null && _hoverPoint != null ? hitHandle(draftRect, _hoverPoint!, tol) : null;
      if (h != null) {
        cursor = cursorForHandle(h);
      } else if (tool == CorrectionTool.select && s.hovered != null) {
        cursor = SystemMouseCursors.click;
      } else {
        cursor = tool.cursor;
      }
    } else {
      cursor = selecting ? SystemMouseCursors.precise : (s.hovered != null ? SystemMouseCursors.click : MouseCursor.defer);
    }

    return MouseRegion(
      key: ValueKey('interaction-${widget.view.name}'),
      cursor: cursor,
      onHover: (e) {
        s.setHovered(s.symbolAt(e.localPosition, space, tolerance: 3 / s.zoom));
        if (tool != null && draftRect != null) setState(() => _hoverPoint = e.localPosition);
      },
      onExit: (_) => s.setHovered(null),
      child: Listener(
        behavior: HitTestBehavior.opaque,
        onPointerDown: (e) {
          if (e.buttons != kPrimaryButton) return;
          if (tool == CorrectionTool.pan) return;
          _down = e.localPosition;
          // Adjusting the draft takes precedence over every tool.
          if (tool != null && draftRect != null) {
            final h = hitHandle(draftRect, e.localPosition, tol);
            if (h != null) {
              setState(() {
                _draftHandle = h;
                _draftStart = draftRect;
                _draftLive = draftRect;
              });
              return;
            }
          }
          if (selecting || _drawsBox(tool)) setState(() => _drag = Rect.fromPoints(_down!, _down!));
        },
        onPointerMove: (e) {
          final down = _down;
          if (down == null) return;
          if (_draftHandle != null) {
            setState(() => _draftLive = applyHandle(_draftStart!, _draftHandle!, e.localPosition - down));
          } else if (_drag != null) {
            setState(() {
              _drag = Rect.fromPoints(down, e.localPosition);
              _lineEnd = e.localPosition;
            });
          }
        },
        onPointerCancel: (_) => setState(_reset),
        onPointerUp: (e) {
          final down = _down;
          if (down == null) return;
          final movedOnScreen = (e.localPosition - down).distance * s.zoom;
          if (_draftHandle != null) {
            final r = _draftLive;
            setState(_reset);
            if (r != null && movedOnScreen >= 2) {
              s.updateDraft((d) => d.setBoundsFrom(r, space, geometry));
              s.refreshDraft();
            }
            return;
          }
          final drag = _drag;
          setState(_reset);
          if (tool != null && tool != CorrectionTool.select) {
            _correctionGesture(s, tool, down, e.localPosition, movedOnScreen < 5 ? null : drag, space);
            return;
          }
          if (movedOnScreen < 5) {
            final id = s.symbolAt(e.localPosition, space, tolerance: 3 / s.zoom);
            if (id == null) {
              if (!_ctrl && !_shift) s.clearSelection();
            } else {
              s.select(id, toggle: _ctrl, additive: _shift);
            }
          } else if (selecting && drag != null) {
            s.selectMany(s.symbolsIn(drag, space), additive: _shift);
          }
        },
        child: CustomPaint(
          painter: _InteractionPainter(
            drag: _drawsLine(tool) ? null : _drag,
            line: _drawsLine(tool) && _drag != null && _down != null ? (_down!, _lineEnd ?? _down!) : null,
            draft: draftRect,
            duplicates: [
              for (final id in draft?.duplicates ?? const <String>[])
                if (s.current?.symbol(id) case final RecognizedSymbol d) d.boundsIn(space),
            ],
            scale: s.zoom,
          ),
          child: const SizedBox.expand(),
        ),
      ),
    );
  }

  void _reset() {
    _lineEnd = null;
    _down = null;
    _drag = null;
    _draftHandle = null;
    _draftStart = null;
    _draftLive = null;
  }

  static bool _drawsBox(CorrectionTool? t) => const {
        CorrectionTool.addNotehead,
        CorrectionTool.addStem,
        CorrectionTool.addBeam,
        CorrectionTool.addClef,
        CorrectionTool.addRest,
      }.contains(t);

  /// Tools whose drag is a line (from the press to the release point).
  static bool _drawsLine(CorrectionTool? t) => t == CorrectionTool.addStem || t == CorrectionTool.addBeam;

  /// A click ([drag] null) or a drag with a correction tool.
  void _correctionGesture(AppState s, CorrectionTool tool, Offset down, Offset up, Rect? drag, CoordinateSpace space) {
    switch (tool) {
      case CorrectionTool.addNotehead:
        if (drag == null) {
          s.assistNotehead(up, space);
        } else {
          s.drawDraft(SymbolKind.notehead, drag, space);
        }
      case CorrectionTool.addStem:
        s.assistStem(drag == null ? up : down, up, space);
      case CorrectionTool.addBeam:
        if (drag != null) {
          s.assistBeamLine(down, up, space);
        } else {
          // A click chooses stems for "Beam the selected stems".
          final id = s.symbolAt(up, space, tolerance: 4 / s.zoom);
          if (id != null && s.current?.symbol(id)?.kind == SymbolKind.stem) {
            s.select(id, toggle: true);
          } else {
            s.showCorrectionHint('Click stems to choose them, or drag along the beam.');
          }
        }
      case CorrectionTool.addFlag:
        s.assistFlag(point: up, space: space);
      case CorrectionTool.addClef || CorrectionTool.addRest:
        if (drag == null) {
          s.showCorrectionHint('Drag a box around the ${tool == CorrectionTool.addClef ? 'clef' : 'rest'}.');
        } else {
          s.drawDraft(tool == CorrectionTool.addClef ? SymbolKind.clef : SymbolKind.rest, drag, space);
        }
      default:
        break;
    }
  }
}

/// Rubber band, the draft symbol (dashed green with handles) and the
/// existing symbols the draft probably duplicates (orange).
class _InteractionPainter extends CustomPainter {
  _InteractionPainter(
      {required this.drag, required this.line, required this.draft, required this.duplicates, required this.scale});
  final Rect? drag;
  final (Offset, Offset)? line;
  final Rect? draft;
  final List<Rect> duplicates;
  final double scale;

  @override
  void paint(Canvas canvas, Size size) {
    final px = 1 / scale.clamp(0.05, 50);
    if (drag != null) SelectionRectPainter(drag!, scale).paint(canvas, size);
    if (line case (final a, final b)) {
      canvas.drawLine(
          a,
          b,
          Paint()
            ..strokeWidth = 2 * px
            ..color = CorrectionStatus.manual.color);
    }
    for (final d in duplicates) {
      canvas.drawRect(
          d.inflate(3 * px),
          Paint()
            ..style = PaintingStyle.stroke
            ..strokeWidth = 2.5 * px
            ..color = CorrectionStatus.modified.color);
    }
    final r = draft;
    if (r == null) return;
    final color = CorrectionStatus.manual.color;
    canvas.drawRect(r, Paint()..color = color.withValues(alpha: 0.18));
    final stroke = Paint()
      ..style = PaintingStyle.stroke
      ..strokeWidth = 2 * px
      ..color = color;
    final dash = 5 * px;
    void dashed(Offset a, Offset b) {
      final d = b - a, len = d.distance;
      if (len == 0) return;
      final dir = d / len;
      for (var t = 0.0; t < len; t += 2 * dash) {
        canvas.drawLine(a + dir * t, a + dir * (t + dash > len ? len : t + dash), stroke);
      }
    }

    dashed(r.topLeft, r.topRight);
    dashed(r.topRight, r.bottomRight);
    dashed(r.bottomRight, r.bottomLeft);
    dashed(r.bottomLeft, r.topLeft);
    final handle = Paint()..color = color;
    for (final p in [r.topLeft, r.topRight, r.bottomRight, r.bottomLeft, r.topCenter, r.centerRight, r.bottomCenter, r.centerLeft]) {
      canvas.drawRect(Rect.fromCenter(center: p, width: 6 * px, height: 6 * px), handle);
    }
  }

  @override
  bool shouldRepaint(_InteractionPainter old) =>
      old.drag != drag || old.line != line || old.draft != draft || old.scale != scale || old.duplicates.length != duplicates.length;
}
