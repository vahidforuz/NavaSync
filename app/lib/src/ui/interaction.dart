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
import 'signature_dialog.dart';
import 'theme.dart';

/// Handles of a box: corners, edges, or the inside (move).
enum BoxHandle { tl, tr, br, bl, t, r, b, l, move }

/// The handle of [r] at [p] (within [tol]), or null.
BoxHandle? hitHandle(Rect r, Offset p, double tol) {
  // The middle of a box always moves it, however small the box is on screen
  // (a notehead at normal zoom is only about 15 px): handles are grabbed on
  // the border and just outside it, and only the nearest one.
  // A box smaller than about three handle widths moves from anywhere inside.
  final margin = r.shortestSide < 3 * tol ? 0.0 : tol;
  if (margin == 0 ? r.contains(p) : r.deflate(margin).contains(p)) return BoxHandle.move;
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
  BoxHandle? best;
  var bestDistance = tol;
  for (final e in pts.entries) {
    final d = (e.value - p).distance;
    if (d <= bestDistance) {
      best = e.key;
      bestDistance = d;
    }
  }
  if (best != null) return best;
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
  // Never collapsed: at least [minBoxSide] image pixels each way.
  var out = Rect.fromPoints(Offset(l, t), Offset(rt, b));
  if (out.width < minBoxSide) out = Rect.fromLTWH(out.center.dx - minBoxSide / 2, out.top, minBoxSide, out.height);
  if (out.height < minBoxSide) out = Rect.fromLTWH(out.left, out.center.dy - minBoxSide / 2, out.width, minBoxSide);
  return out;
}

/// Smallest box side a resize can produce (image pixels).
const double minBoxSide = 4;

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

enum _Gesture { none, rubber, draft, move, resize }

class _SymbolInteractionLayerState extends State<SymbolInteractionLayer> {
  _Gesture _gesture = _Gesture.none;
  Offset? _down;
  Offset? _last;
  Offset? _hoverPoint;
  // Draft (symbol being added) or selected symbol being resized.
  BoxHandle? _handle;
  Rect? _startRect;
  Rect? _liveRect;
  String? _resizing;

  bool get _ctrl => HardwareKeyboard.instance.isControlPressed || HardwareKeyboard.instance.isMetaPressed;
  bool get _shift => HardwareKeyboard.instance.isShiftPressed;

  static bool _drawsBox(CorrectionTool? t) => const {
        CorrectionTool.recognizeRegion,
        CorrectionTool.addNotehead,
        CorrectionTool.addStem,
        CorrectionTool.addBeam,
        CorrectionTool.addClef,
        CorrectionTool.addRest,
        CorrectionTool.addAccidental,
        CorrectionTool.addBarline,
        CorrectionTool.addLedgerLine,
      }.contains(t);

  /// Tools whose drag is a line (from the press to the release point).
  static bool _drawsLine(CorrectionTool? t) =>
      t == CorrectionTool.addStem ||
      t == CorrectionTool.addBeam ||
      t == CorrectionTool.addBarline ||
      t == CorrectionTool.addLedgerLine;

  /// Tools that move or resize existing symbols.
  static bool _edits(CorrectionTool? t) =>
      t == CorrectionTool.select || t == CorrectionTool.move || t == CorrectionTool.resize;

  /// The single selected symbol's box (handles are shown on it).
  Rect? _handleRect(AppState s, CorrectionTool? tool) {
    if (tool != CorrectionTool.select && tool != CorrectionTool.resize) return null;
    if (s.selection.length != 1 || s.draft != null || !s.canCorrect) return null;
    return s.current?.symbol(s.selection.first)?.boundsIn(widget.view.space);
  }

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final space = widget.view.space;
    final geometry = s.current?.geometry;
    final tool = s.correcting ? s.correctionTool : null;
    final selecting = s.correcting ? tool == CorrectionTool.select : s.tool == ViewerTool.select;
    final draft = s.draft;
    final draftRect = _gesture == _Gesture.draft ? _liveRect : draft?.boundsIn(space, geometry);
    final handleRect = _gesture == _Gesture.resize ? _liveRect : _handleRect(s, tool);
    final tol = 7 / s.zoom;
    final moveDelta = _gesture == _Gesture.move && _down != null && _last != null ? _last! - _down! : null;

    MouseCursor cursor;
    if (tool != null) {
      final hp = _hoverPoint;
      final dh = draftRect != null && hp != null ? hitHandle(draftRect, hp, tol) : null;
      final sh = handleRect != null && hp != null ? hitHandle(handleRect, hp, tol) : null;
      if (dh != null) {
        cursor = cursorForHandle(dh);
      } else if (sh != null && (sh != BoxHandle.move || tool != CorrectionTool.resize)) {
        cursor = cursorForHandle(sh);
      } else if (tool == CorrectionTool.move && s.hovered != null) {
        cursor = SystemMouseCursors.move;
      } else if (tool == CorrectionTool.select && s.hovered != null) {
        cursor = s.selection.contains(s.hovered) ? SystemMouseCursors.move : SystemMouseCursors.click;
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
        if (tool != null) setState(() => _hoverPoint = e.localPosition);
      },
      onExit: (_) => s.setHovered(null),
      child: Listener(
        behavior: HitTestBehavior.opaque,
        onPointerDown: (e) {
          // The tool as of now (not of the last build).
          final tool = s.correcting ? s.correctionTool : null;
          final selecting = s.correcting ? tool == CorrectionTool.select : s.tool == ViewerTool.select;
          if (e.buttons == kSecondaryButton) {
            if (tool != null) _contextMenu(s, e.localPosition, e.position, space);
            return;
          }
          if (e.buttons != kPrimaryButton) return;
          if (tool == CorrectionTool.pan) return;
          final p = e.localPosition;
          _down = p;
          _last = p;
          // Adjusting the draft takes precedence over every tool.
          if (tool != null && draftRect != null) {
            final h = hitHandle(draftRect, p, tol);
            if (h != null) {
              setState(() {
                _gesture = _Gesture.draft;
                _handle = h;
                _startRect = draftRect;
                _liveRect = draftRect;
              });
              return;
            }
          }
          if (_edits(tool) && s.canCorrect) {
            final h = handleRect == null ? null : hitHandle(handleRect, p, tol);
            if (h != null && (h != BoxHandle.move || tool == CorrectionTool.resize)) {
              if (h == BoxHandle.move) {
                // Resize tool: dragging inside does nothing but select.
              } else {
                setState(() {
                  _gesture = _Gesture.resize;
                  _handle = h;
                  _resizing = s.selection.first;
                  _startRect = handleRect;
                  _liveRect = handleRect;
                });
                return;
              }
            }
            if (tool != CorrectionTool.resize) {
              final id = s.symbolAt(p, space, tolerance: 3 / s.zoom);
              if (id != null && (s.selection.contains(id) || tool == CorrectionTool.move)) {
                if (!s.selection.contains(id)) s.select(id);
                setState(() => _gesture = _Gesture.move);
                return;
              }
            }
          }
          if (selecting || _drawsBox(tool)) setState(() => _gesture = _Gesture.rubber);
        },
        onPointerMove: (e) {
          final down = _down;
          if (down == null || _gesture == _Gesture.none) return;
          setState(() {
            _last = e.localPosition;
            if (_gesture == _Gesture.draft || _gesture == _Gesture.resize) {
              _liveRect = applyHandle(_startRect!, _handle!, e.localPosition - down);
            }
          });
        },
        onPointerCancel: (_) => setState(_reset),
        onPointerUp: (e) {
          final tool = s.correcting ? s.correctionTool : null;
          final selecting = s.correcting ? tool == CorrectionTool.select : s.tool == ViewerTool.select;
          final down = _down;
          if (down == null) return;
          final up = e.localPosition;
          final movedOnScreen = (up - down).distance * s.zoom;
          final gesture = _gesture;
          final live = _liveRect;
          final resizing = _resizing;
          setState(_reset);
          switch (gesture) {
            case _Gesture.draft:
              if (live != null && movedOnScreen >= 2) {
                s.updateDraft((d) => d.setBoundsFrom(live, space, geometry));
                s.refreshDraft();
              }
              return;
            case _Gesture.resize:
              if (live != null && resizing != null && movedOnScreen >= 2) s.setSymbolBounds(resizing, live, space);
              return;
            case _Gesture.move:
              if (movedOnScreen >= 3) {
                s.moveSymbols(s.selection.toList(), up - down, space);
                return;
              }
            case _Gesture.rubber || _Gesture.none:
              break;
          }
          final drag = Rect.fromPoints(down, up);
          if (tool != null && !_edits(tool)) {
            _correctionGesture(s, tool, down, up, movedOnScreen < 5 ? null : drag, space);
            return;
          }
          if (movedOnScreen < 5) {
            // Signatures (shown layers) first: their boxes contain the
            // accidentals of a key signature, which stay selectable with a
            // rectangle or with Ctrl/Shift+click.
            final sig = _ctrl || _shift ? null : s.signatureAt(up, space, tolerance: 3 / s.zoom);
            if (sig != null) {
              s.selectSignature(sig);
              return;
            }
            final id = s.symbolAt(up, space, tolerance: 3 / s.zoom);
            if (id == null) {
              final measure = _ctrl || _shift ? null : s.measureAt(up, space);
              if (measure != null) {
                s.selectMeasure(measure);
              } else if (!_ctrl && !_shift) {
                s.clearSelection();
              }
            } else {
              s.select(id, toggle: _ctrl, additive: _shift);
            }
          } else if (gesture == _Gesture.rubber && (selecting || tool == CorrectionTool.move || tool == CorrectionTool.resize)) {
            s.selectMany(s.symbolsIn(drag, space), additive: _shift);
          }
        },
        child: CustomPaint(
          painter: _InteractionPainter(
            drag: _gesture == _Gesture.rubber && !_drawsLine(tool) && _down != null && _last != null
                ? Rect.fromPoints(_down!, _last!)
                : null,
            line: _gesture == _Gesture.rubber && _drawsLine(tool) && _down != null && _last != null ? (_down!, _last!) : null,
            draft: draftRect,
            handles: handleRect,
            candidates: [
              if (s.regionResult case final RegionCandidates rr)
                for (final c in rr.candidates)
                  (c.symbol.boundsIn(space), c.isProtected ? 2 : (c.accepted ? 0 : 1)),
            ],
            region: switch (s.regionResult) {
              final RegionCandidates rr => space == CoordinateSpace.original && geometry != null
                  ? Rect.fromCenter(
                      center: geometry.toSpace(rr.region.center, space), width: rr.region.width, height: rr.region.height)
                  : rr.region,
              null => null,
            },
            linkSource: s.linkSource == null ? null : s.current?.symbol(s.linkSource!)?.boundsIn(space),
            ghosts: moveDelta == null
                ? const []
                : [
                    for (final x in s.selectedSymbols) x.boundsIn(space).shift(moveDelta),
                  ],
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
    _gesture = _Gesture.none;
    _down = null;
    _last = null;
    _handle = null;
    _startRect = null;
    _liveRect = null;
    _resizing = null;
  }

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
      case CorrectionTool.addBarline:
        s.assistBarline(drag == null ? up : down, drag == null ? null : up, space);
      case CorrectionTool.addLedgerLine:
        s.assistLedgerLine(drag == null ? up : down, drag == null ? null : up, space);
      case CorrectionTool.addAccidental:
        if (drag == null) {
          s.assistAccidental(up, space);
        } else {
          s.drawDraft(SymbolKind.accidental, drag, space);
        }
      case CorrectionTool.addClef || CorrectionTool.addRest:
        if (drag == null) {
          s.showCorrectionHint('Drag a box around the ${tool == CorrectionTool.addClef ? 'clef' : 'rest'}.');
        } else {
          s.drawDraft(tool == CorrectionTool.addClef ? SymbolKind.clef : SymbolKind.rest, drag, space);
        }
      case CorrectionTool.recognizeRegion:
        if (drag == null) {
          s.showCorrectionHint('Drag a rectangle around the region to recognise again.');
        } else {
          s.recognizeRegion(drag, space);
        }
      case CorrectionTool.addKeySignature || CorrectionTool.addTimeSignature:
        if (drag == null) {
          s.showCorrectionHint('Drag a box around the ${tool == CorrectionTool.addKeySignature ? 'key' : 'time'} signature.');
        } else {
          _addSignature(s, tool == CorrectionTool.addKeySignature, drag, space);
        }
      case CorrectionTool.link || CorrectionTool.unlink:
        final id = s.symbolAt(up, space, tolerance: 3 / s.zoom);
        if (id == null) {
          s.showCorrectionHint('Click a symbol.');
          return;
        }
        final outcome = s.pickLinkEnd(id, unlink: tool == CorrectionTool.unlink);
        if (outcome == LinkOutcome.conflict) _confirmReplace(s);
      case CorrectionTool.delete:
        final id = s.symbolAt(up, space, tolerance: 3 / s.zoom);
        if (id != null) {
          s.deleteSymbols([id]);
        } else {
          s.showCorrectionHint('Click a symbol to delete it.');
        }
      default:
        break;
    }
  }

  /// Localized recognition in the drawn region, then the dialog to confirm
  /// or enter the value (never defaulted), then the correction.
  Future<void> _addSignature(AppState s, bool isKey, Rect drag, CoordinateSpace space) async {
    final proposal = await s.proposeSignature(isKey, drag, space);
    if (proposal == null || !mounted) return;
    final (edit, message) = proposal;
    final result = await showSignatureDialog(context, s, edit,
        title: isKey ? 'Add key signature' : 'Add time signature', message: message);
    if (result != null) s.saveSignature(result);
  }

  /// The link conflicts with an existing relationship: ask before replacing.
  Future<void> _confirmReplace(AppState s) async {
    final message = s.correctionMessage ?? '';
    final yes = await showDialog<bool>(
      context: context,
      builder: (c) => AlertDialog(
        title: const Text('Replace the existing relationship?'),
        content: Text(message),
        actions: [
          TextButton(key: const ValueKey('replace-no'), onPressed: () => Navigator.pop(c, false), child: const Text('Keep it')),
          FilledButton(key: const ValueKey('replace-yes'), onPressed: () => Navigator.pop(c, true), child: const Text('Replace')),
        ],
      ),
    );
    if (yes ?? false) s.replaceConflictingLink();
  }

  /// Right-click menu of the symbol under the pointer (correction mode).
  Future<void> _contextMenu(AppState s, Offset local, Offset global, CoordinateSpace space) async {
    final id = s.symbolAt(local, space, tolerance: 3 / s.zoom);
    if (id == null) return;
    if (!s.selection.contains(id)) s.select(id);
    final ids = s.selection.toList();
    final x = s.current?.symbol(id);
    if (x == null) return;
    final editable = s.canCorrect;
    final allVerified = s.selectedSymbols.every((y) => y.verified);
    final sameKind = s.selectedSymbols.every((y) => y.kind == x.kind);
    final position = RelativeRect.fromLTRB(global.dx, global.dy, global.dx, global.dy);
    PopupMenuItem<String> item(String value, IconData icon, String label, {bool enabled = true}) => PopupMenuItem(
          key: ValueKey('ctx-$value'),
          value: value,
          enabled: enabled && editable,
          height: 36,
          child: Row(children: [
            Icon(icon, size: 18),
            const SizedBox(width: 10),
            Flexible(child: Text(label, overflow: TextOverflow.ellipsis)),
          ]),
        );
    final title = ids.length == 1 ? '${x.id} · ${x.kind.label} ${x.subtype}' : '${ids.length} symbols';
    final choice = await showMenu<String>(context: context, position: position, items: [
      PopupMenuItem(
          enabled: false,
          height: 28,
          child: Text(title, overflow: TextOverflow.ellipsis, style: Theme.of(context).textTheme.labelMedium)),
      item('edit', Icons.edit_outlined, 'Edit properties…'),
      item('class', Icons.category_outlined, 'Change classification…', enabled: sameKind && subtypesOf(x.kind).isNotEmpty),
      item('move', Icons.open_with, 'Move'),
      item('resize', Icons.aspect_ratio, 'Resize', enabled: ids.length == 1),
      item('staff', Icons.table_rows_outlined, 'Assign to staff…'),
      item('link', Icons.link, 'Link…', enabled: availableCorrectionTools.contains(CorrectionTool.link)),
      item('unlink', Icons.link_off, 'Unlink…', enabled: availableCorrectionTools.contains(CorrectionTool.unlink)),
      item('verify', allVerified ? Icons.remove_done : Icons.done_all, allVerified ? 'Unmark verified' : 'Mark verified'),
      item('reset', Icons.restore, 'Reset to automatic', enabled: s.selectedSymbols.any(s.canReset)),
      const PopupMenuDivider(),
      item('delete', Icons.delete_outline, 'Delete'),
    ]);
    if (!mounted || choice == null) return;
    switch (choice) {
      case 'edit':
        s.showInspector();
      case 'class':
        final sub = await showMenu<String>(context: context, position: position, items: [
          for (final t in subtypesOf(x.kind))
            PopupMenuItem(key: ValueKey('ctx-class-$t'), value: t, height: 34, child: Text(t)),
        ]);
        if (sub != null) s.changeClass(ids, sub);
      case 'move':
        s.setCorrectionTool(CorrectionTool.move);
      case 'resize':
        s.setCorrectionTool(CorrectionTool.resize);
      case 'staff':
        final staves = s.current?.geometry?.staves.length ?? 0;
        final sub = await showMenu<int>(context: context, position: position, items: [
          PopupMenuItem(key: const ValueKey('ctx-staff-none'), value: -1, height: 34, child: const Text('No staff')),
          for (var i = 0; i < staves; i++)
            PopupMenuItem(key: ValueKey('ctx-staff-$i'), value: i, height: 34, child: Text('Staff $i')),
        ]);
        if (sub != null) s.assignStaff(ids, sub < 0 ? null : sub);
      case 'link':
        s.setCorrectionTool(CorrectionTool.link);
      case 'unlink':
        s.setCorrectionTool(CorrectionTool.unlink);
      case 'verify':
        s.setVerified(ids, !allVerified);
      case 'reset':
        s.resetToAutomatic(ids);
      case 'delete':
        s.deleteSymbols(ids);
    }
  }
}

/// Rubber band, the draft symbol (dashed green with handles) and the
/// existing symbols the draft probably duplicates (orange).
class _InteractionPainter extends CustomPainter {
  _InteractionPainter({
    required this.drag,
    required this.line,
    required this.draft,
    required this.handles,
    required this.linkSource,
    required this.candidates,
    required this.region,
    required this.ghosts,
    required this.duplicates,
    required this.scale,
  });
  final Rect? drag;
  final (Offset, Offset)? line;
  final Rect? handles;
  final Rect? linkSource;

  /// Region candidates: 0 accepted, 1 rejected, 2 protected.
  final List<(Rect, int)> candidates;
  final Rect? region;
  final List<Rect> ghosts;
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
    final ghost = Paint()
      ..style = PaintingStyle.stroke
      ..strokeWidth = 1.5 * px
      ..color = CorrectionStatus.modified.color;
    for (final g in ghosts) {
      canvas.drawRect(g, ghost);
    }
    if (region case final Rect reg) {
      SelectionRectPainter(reg, scale).paint(canvas, size);
    }
    for (final (r, state) in candidates) {
      final paint = Paint()
        ..style = PaintingStyle.stroke
        ..strokeWidth = (state == 0 ? 2.5 : 1.5) * px
        ..color = switch (state) {
          0 => const Color(0xFF00ACC1),
          1 => const Color(0xFF9E9E9E),
          _ => CorrectionStatus.lowConfidence.color,
        };
      canvas.drawRect(r.inflate(2 * px), paint);
    }
    if (linkSource case final Rect l) {
      canvas.drawRect(
          l.inflate(4 * px),
          Paint()
            ..style = PaintingStyle.stroke
            ..strokeWidth = 3 * px
            ..color = OverlayPainter.unresolvedColor);
    }
    if (handles case final Rect h) {
      final paint = Paint()..color = selectionColor;
      for (final p in [h.topLeft, h.topRight, h.bottomRight, h.bottomLeft, h.topCenter, h.centerRight, h.bottomCenter, h.centerLeft]) {
        canvas.drawRect(Rect.fromCenter(center: p, width: 6 * px, height: 6 * px), paint);
      }
      canvas.drawRect(
          h,
          Paint()
            ..style = PaintingStyle.stroke
            ..strokeWidth = 1 * px
            ..color = selectionColor);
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
    // Small boxes (a notehead at normal zoom) get small corner handles only,
    // so the symbol inside stays visible and the middle can be grabbed.
    final small = r.shortestSide / px < 30;
    final handleSide = (small ? 4 : 6) * px;
    for (final p in [
      r.topLeft,
      r.topRight,
      r.bottomRight,
      r.bottomLeft,
      if (!small) ...[r.topCenter, r.centerRight, r.bottomCenter, r.centerLeft],
    ]) {
      canvas.drawRect(Rect.fromCenter(center: p, width: handleSide, height: handleSide), handle);
    }
  }

  @override
  bool shouldRepaint(_InteractionPainter old) =>
      old.drag != drag ||
      old.line != line ||
      old.draft != draft ||
      old.handles != handles ||
      old.linkSource != linkSource ||
      old.region != region ||
      old.candidates.length != candidates.length ||
      !_sameCandidates(old.candidates, candidates) ||
      old.ghosts.length != ghosts.length ||
      (ghosts.isNotEmpty && old.ghosts.first != ghosts.first) || old.scale != scale || old.duplicates.length != duplicates.length;
}

bool _sameCandidates(List<(Rect, int)> a, List<(Rect, int)> b) {
  for (var i = 0; i < a.length && i < b.length; i++) {
    if (a[i] != b[i]) return false;
  }
  return true;
}
