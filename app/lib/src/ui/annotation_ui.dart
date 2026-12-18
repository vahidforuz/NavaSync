import 'dart:math' as math;

import 'package:flutter/gestures.dart';
import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../models/annotations.dart';
import '../models/score_layout.dart';
import '../geometry/geometry_guard.dart';
import '../models/music_edit.dart';
import '../models/preview.dart';
import '../state/annotations.dart';
import 'responsive/responsive_scope.dart';

class AnnotationToolbar extends StatelessWidget {
  const AnnotationToolbar({
    super.key,
    required this.controller,
    this.digital = false,
    this.unresolved = const [],
    this.onModeSelected,
    this.showModeSelector = true,
  });
  final AnnotationController controller;
  final bool digital;
  final List<ScoreAnnotation> unresolved;
  final ValueChanged<ScoreInteractionMode>? onModeSelected;

  /// False on touch layouts, whose bottom bar selects Read / Edit / Annotate.
  final bool showModeSelector;

  /// Whether the toolbar has anything to show (touch layouts show it only
  /// in Annotate mode, without the mode selector).
  static bool visibleOnTouch(AnnotationController c) =>
      c.mode == ScoreInteractionMode.annotate;

  @override
  Widget build(BuildContext context) {
    final c = controller;
    final touch = ResponsiveScope.of(context).touchFirst;
    IconButton button(
      IconData icon,
      String tip,
      VoidCallback? action, {
      bool active = false,
    }) => IconButton(
      icon: Icon(
        icon,
        color: active ? Theme.of(context).colorScheme.primary : null,
      ),
      tooltip: tip,
      onPressed: action,
      visualDensity: touch ? VisualDensity.standard : VisualDensity.compact,
    );
    Future<String?> ask(String title, String value) async {
      final input = TextEditingController(text: value);
      final result = await showDialog<String>(
        context: context,
        builder: (d) => AlertDialog(
          title: Text(title),
          content: TextField(
            controller: input,
            autofocus: true,
            maxLines: title == 'Edit comment' ? 6 : 1,
          ),
          actions: [
            TextButton(
              onPressed: () => Navigator.pop(d),
              child: const Text('Cancel'),
            ),
            FilledButton(
              onPressed: () => Navigator.pop(d, input.text),
              child: const Text('Save'),
            ),
          ],
        ),
      );
      input.dispose();
      return result;
    }

    return SizedBox(
      height: touch ? 52 : 44,
      child: ListView(
        scrollDirection: Axis.horizontal,
        children: [
          if (showModeSelector)
          SegmentedButton<ScoreInteractionMode>(
            showSelectedIcon: false,
            selected: {c.mode},
            segments: [
              const ButtonSegment(
                value: ScoreInteractionMode.read,
                label: Text('Read'),
                icon: Icon(Icons.pan_tool_alt_outlined),
              ),
              const ButtonSegment(
                value: ScoreInteractionMode.edit,
                label: Text('Edit'),
                icon: Icon(Icons.music_note),
              ),
              const ButtonSegment(
                value: ScoreInteractionMode.annotate,
                label: Text('Annotate'),
                icon: Icon(Icons.draw_outlined),
              ),
            ],
            onSelectionChanged: (v) => onModeSelected == null
                ? c.setMode(v.first)
                : onModeSelected!(v.first),
          ),
          if (c.mode == ScoreInteractionMode.annotate) ...[
            for (final (tool, icon, tip) in [
              (
                AnnotationTool.select,
                Icons.select_all,
                'Select or move annotation',
              ),
              (AnnotationTool.pen, Icons.edit, 'Pen'),
              (AnnotationTool.pencil, Icons.create_outlined, 'Pencil'),
              (AnnotationTool.highlighter, Icons.border_color, 'Highlighter'),
              (AnnotationTool.eraser, Icons.auto_fix_off, 'Erase annotation'),
              (AnnotationTool.text, Icons.text_fields, 'Text comment'),
            ])
              button(icon, tip, () => c.setTool(tool), active: c.tool == tool),
            if (c.tool == AnnotationTool.eraser)
              button(
                c.partialEraser
                    ? Icons.content_cut
                    : Icons.delete_sweep_outlined,
                c.partialEraser
                    ? 'Partial stroke eraser'
                    : 'Whole stroke eraser',
                () => c.setPartialEraser(!c.partialEraser),
                active: c.partialEraser,
              ),
            button(
              Icons.touch_app_outlined,
              c.fingerNavigates
                  ? 'Finger pans; stylus or mouse draws'
                  : 'Finger draws',
              () => c.setFingerNavigates(!c.fingerNavigates),
              active: c.fingerNavigates,
            ),
            PopupMenuButton<AnchorKind>(
              tooltip: 'Anchor type',
              initialValue: c.anchor,
              onSelected: (v) {
                c.setAnchor(v);
                if (c.selected != null) c.startReassign();
              },
              itemBuilder: (_) => [
                for (final v in AnchorKind.values)
                  PopupMenuItem(
                    value: v,
                    child: Text(
                      '${v.name[0].toUpperCase()}${v.name.substring(1)} anchor',
                    ),
                  ),
              ],
              child: Padding(
                padding: const EdgeInsets.symmetric(horizontal: 8),
                child: Center(child: Text('Anchor: ${c.anchor.name}')),
              ),
            ),
            PopupMenuButton<Color>(
              tooltip: 'Ink color',
              onSelected: (v) {
                c.setColor(v);
                final selected = c.selected;
                if (selected != null) c.update(selected.copyWith(color: v));
              },
              itemBuilder: (_) => [
                for (final (name, color) in [
                  ('Black', Colors.black),
                  ('Blue', Colors.blue),
                  ('Red', Colors.red),
                  ('Green', Colors.green),
                  ('Yellow', Colors.yellow),
                  ('Orange', Colors.orange),
                  ('Purple', Colors.purple),
                ])
                  PopupMenuItem(value: color, child: Text(name)),
              ],
              icon: Icon(Icons.palette_outlined, color: c.color),
            ),
            button(Icons.colorize, 'Custom ink color (hex)', () async {
              final raw = await ask(
                'Custom color (RGB hex)',
                '#${c.color.toARGB32().toRadixString(16).padLeft(8, '0').substring(2)}',
              );
              if (raw == null) return;
              final hex = raw.trim().replaceFirst('#', '');
              if (!RegExp(r'^[0-9a-fA-F]{6}([0-9a-fA-F]{2})?$').hasMatch(hex)) {
                if (context.mounted)
                  ScaffoldMessenger.of(context).showSnackBar(
                    const SnackBar(
                      content: Text('Enter 6 or 8 hexadecimal digits.'),
                    ),
                  );
                return;
              }
              final color = Color(
                hex.length == 6
                    ? 0xFF000000 | int.parse(hex, radix: 16)
                    : int.parse(hex, radix: 16),
              );
              c.setColor(color);
              final selected = c.selected;
              if (selected != null) c.update(selected.copyWith(color: color));
            }),
            SizedBox(
              width: 110,
              child: Slider(
                value: c.thickness.clamp(0.5, 30),
                min: 0.5,
                max: 30,
                label: 'Thickness',
                onChanged: c.setThickness,
                onChangeEnd: (v) {
                  final selected = c.selected;
                  if (selected != null)
                    c.update(selected.copyWith(thickness: v));
                },
              ),
            ),
            SizedBox(
              width: 105,
              child: Slider(
                value: c.opacity,
                min: 0.05,
                max: 1,
                label: 'Opacity',
                onChanged: c.setOpacity,
                onChangeEnd: (v) {
                  final selected = c.selected;
                  if (selected != null) c.update(selected.copyWith(opacity: v));
                },
              ),
            ),
            PopupMenuButton<String>(
              tooltip: 'Annotation layers',
              onSelected: (value) async {
                if (value == 'new') {
                  final name = await ask('New layer', '');
                  if (name != null) c.addLayer(name);
                } else if (value == 'rename') {
                  final layer = c.layerOf(c.activeLayer);
                  if (layer != null) {
                    final name = await ask('Rename layer', layer.name);
                    if (name != null && name.trim().isNotEmpty)
                      c.updateLayer(layer.copyWith(name: name.trim()));
                  }
                } else if (value == 'delete') {
                  final ok = await showDialog<bool>(
                    context: context,
                    builder: (d) => AlertDialog(
                      title: const Text('Delete annotation layer?'),
                      content: const Text(
                        'All annotations in this layer will be deleted.',
                      ),
                      actions: [
                        TextButton(
                          onPressed: () => Navigator.pop(d, false),
                          child: const Text('Cancel'),
                        ),
                        FilledButton(
                          onPressed: () => Navigator.pop(d, true),
                          child: const Text('Delete'),
                        ),
                      ],
                    ),
                  );
                  if (ok == true) c.deleteLayer(c.activeLayer);
                } else if (value == 'toggle') {
                  final l = c.layerOf(c.activeLayer)!;
                  c.updateLayer(l.copyWith(visible: !l.visible));
                } else if (value == 'lock') {
                  final l = c.layerOf(c.activeLayer)!;
                  c.updateLayer(l.copyWith(locked: !l.locked));
                } else
                  c.setActiveLayer(value);
              },
              itemBuilder: (_) => [
                for (final l in c.layers)
                  CheckedPopupMenuItem(
                    value: l.id,
                    checked: l.id == c.activeLayer,
                    child: Text(
                      '${l.name}${l.visible ? '' : ' (hidden)'}${l.locked ? ' (locked)' : ''}',
                    ),
                  ),
                const PopupMenuDivider(),
                const PopupMenuItem(value: 'new', child: Text('New layer…')),
                const PopupMenuItem(
                  value: 'rename',
                  child: Text('Rename active layer…'),
                ),
                const PopupMenuItem(
                  value: 'toggle',
                  child: Text('Show or hide active layer'),
                ),
                const PopupMenuItem(
                  value: 'lock',
                  child: Text('Lock or unlock active layer'),
                ),
                const PopupMenuItem(
                  value: 'delete',
                  child: Text('Delete active layer…'),
                ),
              ],
              icon: const Icon(Icons.layers_outlined),
            ),
            if (c.selected != null)
              PopupMenuButton<String>(
                tooltip: 'Selected annotation',
                onSelected: (v) async {
                  final selected = c.selected;
                  if (selected == null) return;
                  if (v.startsWith('layer:')) {
                    c.update(selected.copyWith(layerId: v.substring(6)));
                    return;
                  }
                  if (v == 'reassign') {
                    c.startReassign();
                    return;
                  }
                  if (v == 'larger') {
                    c.update(
                      selected.copyWith(fontSize: selected.fontSize + 2),
                    );
                    return;
                  }
                  if (v == 'smaller') {
                    c.update(
                      selected.copyWith(
                        fontSize: math.max(6, selected.fontSize - 2),
                      ),
                    );
                    return;
                  }
                  if (v == 'border') {
                    c.update(selected.copyWith(border: !selected.border));
                    return;
                  }
                  if (v == 'background') {
                    c.update(
                      selected.copyWith(
                        background:
                            selected.background == null ||
                                selected.background!.a == 0
                            ? Colors.white70
                            : Colors.transparent,
                      ),
                    );
                    return;
                  }
                  if (v.startsWith('align:')) {
                    c.update(
                      selected.copyWith(
                        align: TextAlign.values.byName(v.substring(6)),
                      ),
                    );
                    return;
                  }
                },
                itemBuilder: (_) => [
                  const PopupMenuItem(
                    value: 'reassign',
                    child: Text('Reassign anchor: click target'),
                  ),
                  for (final l in c.layers)
                    PopupMenuItem(
                      value: 'layer:${l.id}',
                      child: Text('Move to ${l.name}'),
                    ),
                  if (c.selected?.kind == AnnotationKind.text) ...[
                    const PopupMenuItem(
                      value: 'larger',
                      child: Text('Increase font size'),
                    ),
                    const PopupMenuItem(
                      value: 'smaller',
                      child: Text('Decrease font size'),
                    ),
                    const PopupMenuItem(
                      value: 'align:left',
                      child: Text('Align left'),
                    ),
                    const PopupMenuItem(
                      value: 'align:center',
                      child: Text('Align center'),
                    ),
                    const PopupMenuItem(
                      value: 'align:right',
                      child: Text('Align right'),
                    ),
                    const PopupMenuItem(
                      value: 'border',
                      child: Text('Toggle border'),
                    ),
                    const PopupMenuItem(
                      value: 'background',
                      child: Text('Toggle background'),
                    ),
                  ],
                ],
                icon: const Icon(Icons.tune),
              ),
            if (unresolved.isNotEmpty)
              PopupMenuButton<String>(
                tooltip: 'Unresolved anchors',
                onSelected: (id) {
                  c.select(id);
                  c.startReassign();
                },
                itemBuilder: (_) => [
                  for (final a in unresolved)
                    PopupMenuItem(
                      value: a.id,
                      child: Text('${a.kind.name} ${a.id}: ${a.anchorId}'),
                    ),
                ],
                child: Center(child: Text('${unresolved.length} unresolved')),
              ),
            button(Icons.undo, 'Undo annotation', c.canUndo ? c.undo : null),
            button(Icons.redo, 'Redo annotation', c.canRedo ? c.redo : null),
            button(
              Icons.delete_outline,
              'Delete selected annotation',
              c.selectedId == null ? null : c.deleteSelected,
            ),
            button(
              c.visible ? Icons.visibility : Icons.visibility_off,
              'Show or hide annotations',
              () => c.setVisible(!c.visible),
            ),
          ],
        ],
      ),
    );
  }
}

/// A score overlay in its own document coordinate system. The child is the
/// existing renderer. Only annotation mode claims pointer gestures.
class AnnotationSurface extends StatefulWidget {
  const AnnotationSurface({
    super.key,
    required this.controller,
    required this.document,
    required this.page,
    required this.size,
    required this.child,
    this.viewportTransform,
    this.score,
    this.slots = const [],
  });
  final AnnotationController controller;
  final String document;
  final int page;
  final Size size;
  final Widget child;
  final TransformationController? viewportTransform;
  final RenderedScore? score;
  final List<StaffSlot> slots;
  @override
  State<AnnotationSurface> createState() => _AnnotationSurfaceState();
}

class _AnnotationSurfaceState extends State<AnnotationSurface> {
  late ScoreInteractionMode _observedMode;
  ScoreAnnotation? _draft;
  final List<InkPoint> _draftPoints = [];
  Offset? _down;
  ScoreAnnotation? _moving;
  bool _resizing = false;
  int? _pointer;
  final Map<int, Offset> _navigationPointers = {};

  @override
  void initState() {
    super.initState();
    _observedMode = widget.controller.mode;
    widget.controller.addListener(_onControllerChanged);
  }

  void _cancelInput() {
    _pointer = null;
    _down = null;
    _draft = null;
    _draftPoints.clear();
    _moving = null;
    _resizing = false;
    _navigationPointers.clear();
  }

  void _onControllerChanged() {
    if (_observedMode != widget.controller.mode) {
      _observedMode = widget.controller.mode;
      _cancelInput();
    }
  }

  @override
  void didUpdateWidget(covariant AnnotationSurface oldWidget) {
    super.didUpdateWidget(oldWidget);
    if (oldWidget.controller != widget.controller) {
      oldWidget.controller.removeListener(_onControllerChanged);
      widget.controller.addListener(_onControllerChanged);
      _observedMode = widget.controller.mode;
      _cancelInput();
    }
    if (oldWidget.page != widget.page || oldWidget.document != widget.document ||
        oldWidget.size != widget.size || oldWidget.score != widget.score) {
      _cancelInput();
    }
  }

  @override
  void dispose() {
    widget.controller.removeListener(_onControllerChanged);
    _cancelInput();
    super.dispose();
  }
  Rect? _anchorRect(ScoreAnnotation a) => widget.controller.resolve(
    a,
    document: widget.document,
    page: widget.page,
    size: widget.size,
    score: widget.score,
    slots: widget.slots,
  );

  ({AnchorKind kind, String id, int page, Rect rect})? _anchorAt(Offset p) {
    final c = widget.controller;
    final page = Offset.zero & widget.size;
    if (c.anchor == AnchorKind.page)
      return (kind: AnchorKind.page, id: '', page: widget.page, rect: page);
    if (widget.score == null) return null;
    if (c.anchor == AnchorKind.note) {
      final e = widget.score!.hit(widget.page, p.dx, p.dy);
      final b = e?.box;
      if (e == null || b == null) return null;
      return (
        kind: AnchorKind.note,
        id: e.sourceSymbolId,
        page: e.sourcePageIndex,
        rect: Rect.fromLTWH(
          b.x,
          b.y,
          math.max(1, b.width),
          math.max(1, b.height),
        ),
      );
    }
    final slot = slotAt(widget.slots, widget.page, p.dx, p.dy);
    if (slot == null) return null;
    final id = measureLayoutKey(slot.sourcePage, slot.measureId);
    final probe = ScoreAnnotation(
      id: '',
      layerId: '',
      kind: AnnotationKind.pen,
      anchor: AnchorKind.measure,
      anchorId: id,
      document: widget.document,
      page: slot.sourcePage,
      points: const [InkPoint(0, 0)],
      width: 0,
      height: 0,
      color: Colors.black,
      thickness: 1,
      opacity: 1,
    );
    final rect = _anchorRect(probe);
    return rect == null
        ? null
        : (kind: AnchorKind.measure, id: id, page: slot.sourcePage, rect: rect);
  }

  ScoreAnnotation? _hit(Offset p) {
    for (final a in widget.controller.items.reversed) {
      if (!widget.controller.canSee(a.layerId)) continue;
      final r = _anchorRect(a);
      if (r == null) continue;
      final pts = a.points
          .map((q) => AnnotationCoordinates.fromLocal(Offset(q.x, q.y), r))
          .toList();
      if (a.kind == AnnotationKind.text) {
        if (Rect.fromLTWH(
          pts.first.dx,
          pts.first.dy,
          a.width * r.width,
          a.height * r.height,
        ).inflate(8).contains(p))
          return a;
      } else {
        for (var i = 1; i < pts.length; i++) {
          if (AnnotationCoordinates.distanceToSegment(p, pts[i - 1], pts[i]) <=
              math.max(8, a.thickness / 2))
            return a;
        }
        if (pts.length == 1 && (p - pts.first).distance < 8) return a;
      }
    }
    return null;
  }

  Rect? _bounds(ScoreAnnotation a) {
    final r = _anchorRect(a);
    if (r == null) return null;
    final points = a.points
        .map((p) => AnnotationCoordinates.fromLocal(Offset(p.x, p.y), r))
        .toList();
    if (a.kind == AnnotationKind.text)
      return Rect.fromLTWH(
        points.first.dx,
        points.first.dy,
        a.width * r.width,
        a.height * r.height,
      );
    return Rect.fromLTRB(
      points.map((p) => p.dx).reduce(math.min),
      points.map((p) => p.dy).reduce(math.min),
      points.map((p) => p.dx).reduce(math.max),
      points.map((p) => p.dy).reduce(math.max),
    );
  }

  void _downEvent(PointerDownEvent e) {
    final c = widget.controller;
    if (!hasPositiveFiniteSize(widget.size) || !hasFiniteOffset(e.localPosition)) return;
    if (c.fingerNavigates &&
        e.kind == PointerDeviceKind.touch &&
        widget.viewportTransform != null) {
      _navigationPointers[e.pointer] = e.position;
      return;
    }
    if (!c.mode.allowsAnnotationInput ||
        _pointer != null ||
        e.buttons == kSecondaryMouseButton ||
        (c.layerOf(c.activeLayer)?.locked == true &&
            c.tool != AnnotationTool.select &&
            c.tool != AnnotationTool.eraser))
      return;
    _pointer = e.pointer;
    _down = e.localPosition;
    if (c.reassigning) {
      final selected = c.selected;
      final target = _anchorAt(e.localPosition);
      if (selected != null && target != null) {
        final old = _anchorRect(selected);
        final points = old == null
            ? [for (final p in selected.points) InkPoint(p.x, p.y, p.pressure)]
            : [
                for (final p in selected.points)
                  (() {
                    final absolute = AnnotationCoordinates.fromLocal(
                      Offset(p.x, p.y),
                      old,
                    );
                    final q = AnnotationCoordinates.toLocal(
                      absolute,
                      target.rect,
                    );
                    return InkPoint(q.dx, q.dy, p.pressure);
                  })(),
              ];
        c.finishReassign(
          selected.copyWith(
            anchor: target.kind,
            anchorId: target.id,
            page: target.page,
            points: points,
            width: old == null
                ? selected.width
                : selected.width * old.width / target.rect.width,
            height: old == null
                ? selected.height
                : selected.height * old.height / target.rect.height,
          ),
        );
      }
      return;
    }
    var hit = _hit(e.localPosition);
    if (c.tool == AnnotationTool.select && c.selected != null) {
      final selectedBounds = _bounds(c.selected!);
      if (selectedBounds != null &&
          (e.localPosition - selectedBounds.bottomRight).distance <= 12)
        hit = c.selected;
    }
    if (c.tool == AnnotationTool.eraser) {
      if (hit != null) {
        if (c.partialEraser && hit.kind != AnnotationKind.text) {
          final rect = _anchorRect(hit);
          if (rect != null) {
            c.replaceStroke(
              hit,
              splitStrokeAt(
                hit,
                rect,
                e.localPosition,
                math.max(6, c.thickness * 1.5),
                c.nextId,
              ),
            );
          }
        } else {
          c.select(hit.id);
          c.deleteSelected();
        }
      }
      return;
    }
    if (c.tool == AnnotationTool.select) {
      final toggle =
          HardwareKeyboard.instance.isControlPressed ||
          HardwareKeyboard.instance.isShiftPressed;
      c.select(
        hit?.id,
        toggle: toggle,
        preserveGroup: !toggle && hit != null && c.selectedIds.contains(hit.id),
      );
      _moving = toggle ? null : hit;
      final bounds = hit == null ? null : _bounds(hit);
      _resizing =
          bounds != null &&
          (e.localPosition - bounds.bottomRight).distance <= 12;
      return;
    }
    if (c.tool == AnnotationTool.text) {
      _createText(e.localPosition);
      return;
    }
    final anchor = _anchorAt(e.localPosition);
    if (anchor == null) {
      ScaffoldMessenger.of(context).showSnackBar(
        const SnackBar(
          content: Text('Select a rendered note or measure for this anchor.'),
        ),
      );
      return;
    }
    final local = AnnotationCoordinates.toLocal(e.localPosition, anchor.rect);
    _draftPoints
      ..clear()
      ..add(
        InkPoint(
          local.dx,
          local.dy,
          (e.pressure > 0 ? e.pressure : 1).clamp(0.0, 2.0).toDouble(),
        ),
      );
    _draft = ScoreAnnotation(
      id: c.nextId(),
      layerId: c.activeLayer,
      kind: switch (c.tool) {
        AnnotationTool.pencil => AnnotationKind.pencil,
        AnnotationTool.highlighter => AnnotationKind.highlighter,
        _ => AnnotationKind.pen,
      },
      anchor: anchor.kind,
      anchorId: anchor.id,
      document: widget.document,
      page: anchor.page,
      points: _draftPoints,
      width: 0,
      height: 0,
      color: c.color,
      thickness: c.thickness,
      opacity: c.tool == AnnotationTool.highlighter
          ? math.min(c.opacity, 0.4)
          : c.tool == AnnotationTool.pencil
          ? math.min(c.opacity, 0.72)
          : c.opacity,
    );
    setState(() {});
  }

  void _moveEvent(PointerMoveEvent e) {
    if (!hasFiniteOffset(e.localPosition) || !hasFiniteOffset(e.position)) return;
    if (_navigationPointers.containsKey(e.pointer)) {
      final previous = _navigationPointers[e.pointer]!;
      _navigationPointers[e.pointer] = e.position;
      if (_navigationPointers.length == 1 && widget.viewportTransform != null) {
        final delta = e.position - previous;
        final matrix = Matrix4.translationValues(
          delta.dx,
          delta.dy,
          0,
        )..multiply(widget.viewportTransform!.value);
        if (hasInvertibleFiniteMatrix(matrix.storage, matrix.determinant())) {
          widget.viewportTransform!.value = matrix;
        }
      }
      return;
    }
    if (e.pointer != _pointer) return;
    final d = _draft;
    if (d != null) {
      final rect = _anchorRect(d);
      if (rect == null) return;
      final p = AnnotationCoordinates.toLocal(e.localPosition, rect);
      final last = d.points.last;
      if (!AnnotationCoordinates.shouldSample(
        AnnotationCoordinates.fromLocal(Offset(last.x, last.y), rect),
        e.localPosition,
        d.thickness,
      ))
        return;
      if (_draftPoints.length >= 100000) return;
      _draftPoints.add(
        InkPoint(
          p.dx,
          p.dy,
          (e.pressure > 0 ? e.pressure : 1).clamp(0.0, 2.0).toDouble(),
        ),
      );
      setState(() {});
    } else if (_moving != null) {
      setState(() {});
    }
  }

  void _upEvent(PointerUpEvent e) {
    if (!hasFiniteOffset(e.localPosition)) {
      _cancelInput();
      return;
    }
    if (_navigationPointers.remove(e.pointer) != null) return;
    if (e.pointer != _pointer) return;
    _pointer = null;
    final d = _draft;
    _draft = null;
    if (d != null)
      widget.controller.add(d.copyWith(points: List.of(_draftPoints)));
    final m = _moving;
    _moving = null;
    if (m != null &&
        _down != null &&
        (e.localPosition - _down!).distance >= 2) {
      final r = _anchorRect(m);
      if (r != null && _resizing) {
        final box = _bounds(m);
        if (box != null) {
          final delta = e.localPosition - _down!;
          final width = math.max(12, box.width + delta.dx);
          final height = math.max(12, box.height + delta.dy);
          if (m.kind == AnnotationKind.text) {
            widget.controller.update(
              m.copyWith(width: width / r.width, height: height / r.height),
            );
          } else {
            widget.controller.update(
              m.copyWith(
                points: [
                  for (final p in m.points)
                    (() {
                      final absolute = AnnotationCoordinates.fromLocal(
                        Offset(p.x, p.y),
                        r,
                      );
                      final resized = Offset(
                        box.left +
                            (absolute.dx - box.left) *
                                width /
                                math.max(box.width, 1),
                        box.top +
                            (absolute.dy - box.top) *
                                height /
                                math.max(box.height, 1),
                      );
                      final q = AnnotationCoordinates.toLocal(resized, r);
                      return InkPoint(q.dx, q.dy, p.pressure);
                    })(),
                ],
              ),
            );
          }
        }
      } else if (r != null) {
        final delta = e.localPosition - _down!;
        widget.controller.updateMany([
          for (final item in widget.controller.items)
            if (widget.controller.selectedIds.contains(item.id) &&
                _anchorRect(item) != null)
              item.copyWith(
                points: [
                  for (final p in item.points)
                    InkPoint(
                      p.x + delta.dx / _anchorRect(item)!.width,
                      p.y + delta.dy / _anchorRect(item)!.height,
                      p.pressure,
                    ),
                ],
              ),
        ]);
      }
    } else if (m != null && m.kind == AnnotationKind.text && _down != null) {
      _editText(m);
    }
    _down = null;
    _resizing = false;
    setState(() {});
  }

  Future<void> _createText(Offset p) async {
    final document = widget.document;
    final page = widget.page;
    final anchor = _anchorAt(p);
    if (anchor == null) {
      ScaffoldMessenger.of(context).showSnackBar(
        const SnackBar(
          content: Text('Select a rendered note or measure for this anchor.'),
        ),
      );
      return;
    }
    final input = TextEditingController();
    final result = await showDialog<String>(
      context: context,
      builder: (d) => AlertDialog(
        title: const Text('Add comment'),
        content: TextField(controller: input, autofocus: true, maxLines: 6),
        actions: [
          TextButton(
            onPressed: () => Navigator.pop(d),
            child: const Text('Cancel'),
          ),
          FilledButton(
            onPressed: () => Navigator.pop(d, input.text),
            child: const Text('Add'),
          ),
        ],
      ),
    );
    input.dispose();
    if (!mounted || widget.controller.mode != ScoreInteractionMode.annotate ||
        widget.document != document || widget.page != page ||
        result == null || result.isEmpty) return;
    final c = widget.controller;
    final q = AnnotationCoordinates.toLocal(p, anchor.rect);
    c.add(
      ScoreAnnotation(
        id: c.nextId(),
        layerId: c.activeLayer,
        kind: AnnotationKind.text,
        anchor: anchor.kind,
        anchorId: anchor.id,
        document: widget.document,
        page: anchor.page,
        points: [InkPoint(q.dx, q.dy)],
        width: 180 / anchor.rect.width,
        height: 90 / anchor.rect.height,
        color: c.color,
        thickness: 1,
        opacity: c.opacity,
        text: result,
      ),
    );
  }

  Future<void> _editText(ScoreAnnotation item) async {
    final document = widget.document;
    final page = widget.page;
    final input = TextEditingController(text: item.text);
    final result = await showDialog<String>(
      context: context,
      builder: (d) => AlertDialog(
        title: const Text('Edit comment'),
        content: TextField(controller: input, autofocus: true, maxLines: 6),
        actions: [
          TextButton(
            onPressed: () => Navigator.pop(d),
            child: const Text('Cancel'),
          ),
          FilledButton(
            onPressed: () => Navigator.pop(d, input.text),
            child: const Text('Save'),
          ),
        ],
      ),
    );
    input.dispose();
    if (mounted && widget.controller.mode == ScoreInteractionMode.annotate &&
        widget.document == document && widget.page == page && result != null) {
      widget.controller.update(item.copyWith(text: result));
    }
  }

  @override
  Widget build(BuildContext context) {
    final c = widget.controller;
    if (!hasPositiveFiniteSize(widget.size)) return widget.child;
    return SizedBox.fromSize(size: widget.size, child: Stack(
      fit: StackFit.expand,
      children: [
        RepaintBoundary(child: widget.child),
        IgnorePointer(
          child: CustomPaint(
            painter: AnnotationPainter(
              c,
              widget.document,
              widget.page,
              widget.size,
              widget.score,
              widget.slots,
              draft: _draft,
            ),
          ),
        ),
        if (c.mode == ScoreInteractionMode.annotate)
          Listener(
            behavior: HitTestBehavior.opaque,
            onPointerDown: _downEvent,
            onPointerMove: _moveEvent,
            onPointerUp: _upEvent,
            onPointerCancel: (_) {
              _navigationPointers.clear();
              _pointer = null;
              _down = null;
              _moving = null;
              _resizing = false;
              _draftPoints.clear();
              setState(() => _draft = null);
            },
          ),
      ],
    ));
  }
}

class AnnotationPainter extends CustomPainter {
  AnnotationPainter(
    this.controller,
    this.document,
    this.page,
    this.size,
    this.score,
    this.slots, {
    this.draft,
    this.layerIds,
  });
  final AnnotationController controller;
  final String document;
  final int page;
  final Size size;
  final RenderedScore? score;
  final List<StaffSlot> slots;
  final ScoreAnnotation? draft;
  final Set<String>? layerIds;
  @override
  void paint(Canvas canvas, Size bounds) {
    if (!hasPositiveFiniteSize(size)) return;
    for (final a in [...controller.items, if (draft != null) draft!]) {
      if (!(layerIds?.contains(a.layerId) ?? controller.canSee(a.layerId)))
        continue;
      final r = controller.resolve(
        a,
        document: document,
        page: page,
        size: size,
        score: score,
        slots: slots,
      );
      if (r == null || !hasFiniteRect(r) || r.width <= 0 || r.height <= 0) continue;
      final points = a.points
          .map((p) => AnnotationCoordinates.fromLocal(Offset(p.x, p.y), r))
          .toList();
      if (a.kind == AnnotationKind.text) {
        final box = Rect.fromLTWH(
          points.first.dx,
          points.first.dy,
          a.width * r.width,
          a.height * r.height,
        );
        if (a.background != null)
          canvas.drawRect(box, Paint()..color = a.background!);
        if (a.border)
          canvas.drawRect(
            box,
            Paint()
              ..color = a.color
              ..style = PaintingStyle.stroke,
          );
        final tp = TextPainter(
          text: TextSpan(
            text: a.text,
            style: TextStyle(
              color: a.color.withValues(alpha: a.opacity),
              fontSize: a.fontSize,
            ),
          ),
          textAlign: a.align,
          textDirection: TextDirection.ltr,
          maxLines: null,
        )..layout(maxWidth: math.max(1, box.width));
        canvas.save();
        canvas.clipRect(box);
        tp.paint(canvas, box.topLeft);
        canvas.restore();
        tp.dispose();
        if (controller.selectedIds.contains(a.id)) {
          canvas.drawRect(
            box.inflate(3),
            Paint()
              ..color = Colors.blue
              ..style = PaintingStyle.stroke,
          );
          canvas.drawCircle(box.bottomRight, 5, Paint()..color = Colors.blue);
        }
      } else {
        final paint = Paint()
          ..color = a.color.withValues(alpha: a.opacity)
          ..strokeWidth = a.thickness
          ..strokeCap = StrokeCap.round
          ..strokeJoin = StrokeJoin.round
          ..style = PaintingStyle.stroke;
        if (points.length == 1)
          canvas.drawCircle(
            points.first,
            a.thickness * a.points.first.pressure / 2,
            paint..style = PaintingStyle.fill,
          );
        else {
          for (var i = 1; i < points.length; i++) {
            canvas.drawLine(
              points[i - 1],
              points[i],
              paint
                ..strokeWidth =
                    a.thickness *
                    (a.points[i - 1].pressure + a.points[i].pressure) /
                    2,
            );
          }
        }
        if (controller.selectedIds.contains(a.id)) {
          final box = Rect.fromPoints(
            Offset(
              points.map((p) => p.dx).reduce(math.min),
              points.map((p) => p.dy).reduce(math.min),
            ),
            Offset(
              points.map((p) => p.dx).reduce(math.max),
              points.map((p) => p.dy).reduce(math.max),
            ),
          ).inflate(5);
          canvas.drawRect(
            box,
            Paint()
              ..color = Colors.blue
              ..style = PaintingStyle.stroke,
          );
          canvas.drawCircle(box.bottomRight, 5, Paint()..color = Colors.blue);
        }
      }
    }
  }

  @override
  bool shouldRepaint(covariant AnnotationPainter old) => true;
}
