import 'dart:math' as math;

import 'package:flutter/material.dart';

import '../models/annotations.dart';
import '../geometry/geometry_guard.dart';
import '../models/preview.dart';
import '../models/music_edit.dart';

enum AnnotationTool { select, pen, pencil, highlighter, eraser, text }

enum ScoreInteractionMode { read, edit, annotate }

extension ScoreInteractionInput on ScoreInteractionMode {
  bool get allowsMusicInput => this == ScoreInteractionMode.edit;
  bool get allowsAnnotationInput => this == ScoreInteractionMode.annotate;
}

class _AnnotationSnapshot {
  _AnnotationSnapshot(
    List<ScoreAnnotation> items,
    List<AnnotationLayer> layers,
    this.activeLayer,
  ) : items = List.of(items),
      layers = List.of(layers);
  final List<ScoreAnnotation> items;
  final List<AnnotationLayer> layers;
  final String activeLayer;
}

class AnnotationController extends ChangeNotifier {
  final List<ScoreAnnotation> items = [];
  final List<AnnotationLayer> layers = [
    const AnnotationLayer('personal', 'Personal'),
    const AnnotationLayer('teacher', 'Teacher'),
    const AnnotationLayer('student', 'Student'),
  ];
  final List<_AnnotationSnapshot> _undo = [], _redo = [];
  final List<String> loadWarnings = [];
  int contentRevision = 0;
  int _serial = 0;
  String activeLayer = 'personal';
  String? selectedId;
  final Set<String> selectedIds = {};
  bool reassigning = false;
  AnnotationTool tool = AnnotationTool.pen;
  ScoreInteractionMode mode = ScoreInteractionMode.read;
  AnchorKind anchor = AnchorKind.page;
  Color color = Colors.black;
  double thickness = 3, opacity = 1;
  bool visible = true;
  bool partialEraser = false;
  bool fingerNavigates = false;
  ScoreAnnotation? draft;

  String nextId() =>
      'a${DateTime.now().toUtc().microsecondsSinceEpoch}-${_serial++}';
  AnnotationLayer? layerOf(String id) =>
      layers.where((l) => l.id == id).firstOrNull;
  bool canEdit(String id) => layerOf(id)?.locked == false;
  bool canSee(String id) => visible && layerOf(id)?.visible == true;
  bool get canUndo => _undo.isNotEmpty;
  bool get canRedo => _redo.isNotEmpty;
  _AnnotationSnapshot _snapshot() =>
      _AnnotationSnapshot(items, layers, activeLayer);
  void _restoreSnapshot(_AnnotationSnapshot snapshot) {
    items
      ..clear()
      ..addAll(snapshot.items);
    layers
      ..clear()
      ..addAll(snapshot.layers);
    activeLayer = snapshot.activeLayer;
    selectedIds.removeWhere((id) => !items.any((a) => a.id == id));
    if (selectedId != null && !selectedIds.contains(selectedId)) {
      selectedId = selectedIds.firstOrNull;
    }
    reassigning = false;
  }

  void _checkpoint() {
    _undo.add(_snapshot());
    if (_undo.length > 100) _undo.removeAt(0);
    _redo.clear();
    contentRevision++;
  }

  /// Page operations (insert, delete, move, duplicate): every annotation,
  /// including those of the undo and redo snapshots, is rewritten by [map]
  /// (null: its page was removed). The removed live annotations are taken
  /// out and returned (to be restored if the operation is undone).
  List<ScoreAnnotation> remapPages(ScoreAnnotation? Function(ScoreAnnotation a) map) {
    final removed = <ScoreAnnotation>[];
    final kept = <ScoreAnnotation>[];
    for (final a in items) {
      final m = map(a);
      if (m == null) {
        removed.add(a);
      } else {
        kept.add(m);
      }
    }
    items
      ..clear()
      ..addAll(kept);
    _AnnotationSnapshot remapSnapshot(_AnnotationSnapshot s) =>
        _AnnotationSnapshot([for (final a in s.items) ?map(a)], s.layers, s.activeLayer);
    for (final list in [_undo, _redo]) {
      for (var i = 0; i < list.length; i++) {
        list[i] = remapSnapshot(list[i]);
      }
    }
    selectedIds.removeWhere((id) => !items.any((a) => a.id == id));
    if (selectedId != null && !selectedIds.contains(selectedId)) selectedId = selectedIds.firstOrNull;
    if (removed.isNotEmpty || kept.isNotEmpty) contentRevision++;
    notifyListeners();
    return removed;
  }

  /// Puts back annotations taken out by [remapPages] (undo of a removal).
  void restoreRemoved(List<ScoreAnnotation> list) {
    if (list.isEmpty) return;
    items.addAll(list.where((a) => !items.any((b) => b.id == a.id)));
    contentRevision++;
    notifyListeners();
  }

  void setMode(ScoreInteractionMode value) {
    mode = value;
    draft = null;
    reassigning = false;
    notifyListeners();
  }

  void setTool(AnnotationTool value) {
    tool = value;
    notifyListeners();
  }

  void setAnchor(AnchorKind value) {
    anchor = value;
    notifyListeners();
  }

  void setColor(Color value) {
    color = value;
    notifyListeners();
  }

  void setThickness(double value) {
    thickness = value.clamp(0.5, 80);
    notifyListeners();
  }

  void setOpacity(double value) {
    opacity = value.clamp(0.05, 1);
    notifyListeners();
  }

  void setVisible(bool value) {
    visible = value;
    notifyListeners();
  }

  void setPartialEraser(bool value) {
    partialEraser = value;
    notifyListeners();
  }

  void setFingerNavigates(bool value) {
    fingerNavigates = value;
    notifyListeners();
  }

  void select(String? id, {bool toggle = false, bool preserveGroup = false}) {
    if (!toggle && !preserveGroup) selectedIds.clear();
    if (id != null) {
      if (toggle && selectedIds.contains(id)) {
        selectedIds.remove(id);
      } else {
        selectedIds.add(id);
      }
    }
    selectedId = selectedIds.contains(id) ? id : selectedIds.firstOrNull;
    notifyListeners();
  }

  ScoreAnnotation? get selected =>
      items.where((a) => a.id == selectedId).firstOrNull;
  void startReassign() {
    if (selected == null) return;
    reassigning = true;
    tool = AnnotationTool.select;
    notifyListeners();
  }

  void finishReassign(ScoreAnnotation item) {
    update(item);
    reassigning = false;
    notifyListeners();
  }

  void add(ScoreAnnotation item) {
    if (!canEdit(item.layerId)) return;
    _checkpoint();
    items.add(item);
    selectedIds
      ..clear()
      ..add(item.id);
    selectedId = item.id;
    draft = null;
    notifyListeners();
  }

  void update(ScoreAnnotation item) {
    final i = items.indexWhere((x) => x.id == item.id);
    if (i < 0 || !canEdit(items[i].layerId) || !canEdit(item.layerId)) return;
    _checkpoint();
    items[i] = item;
    notifyListeners();
  }

  void deleteSelected() {
    if (!items.any((x) => selectedIds.contains(x.id) && canEdit(x.layerId))) {
      return;
    }
    _checkpoint();
    items.removeWhere((x) => selectedIds.contains(x.id) && canEdit(x.layerId));
    selectedIds.clear();
    selectedId = null;
    notifyListeners();
  }

  void updateMany(List<ScoreAnnotation> replacements) {
    final byId = {for (final a in replacements) a.id: a};
    if (byId.isEmpty) return;
    _checkpoint();
    for (var i = 0; i < items.length; i++) {
      final next = byId[items[i].id];
      if (next != null && canEdit(items[i].layerId) && canEdit(next.layerId)) {
        items[i] = next;
      }
    }
    notifyListeners();
  }

  void replaceStroke(
    ScoreAnnotation original,
    List<ScoreAnnotation> fragments,
  ) {
    final index = items.indexWhere((a) => a.id == original.id);
    if (index < 0 || !canEdit(original.layerId)) return;
    _checkpoint();
    items.removeAt(index);
    items.insertAll(index, fragments);
    selectedIds.clear();
    selectedId = null;
    notifyListeners();
  }

  void undo() {
    if (_undo.isEmpty) return;
    _redo.add(_snapshot());
    _restoreSnapshot(_undo.removeLast());
    contentRevision++;
    notifyListeners();
  }

  void redo() {
    if (_redo.isEmpty) return;
    _undo.add(_snapshot());
    _restoreSnapshot(_redo.removeLast());
    contentRevision++;
    notifyListeners();
  }

  void addLayer(String name) {
    if (name.trim().isEmpty) return;
    _checkpoint();
    final id = nextId();
    layers.add(AnnotationLayer(id, name.trim()));
    activeLayer = id;
    notifyListeners();
  }

  void updateLayer(AnnotationLayer layer) {
    final i = layers.indexWhere((x) => x.id == layer.id);
    if (i < 0) return;
    _checkpoint();
    layers[i] = layer;
    notifyListeners();
  }

  void deleteLayer(String id) {
    if (layers.length <= 1 || !layers.any((l) => l.id == id)) return;
    _checkpoint();
    layers.removeWhere((l) => l.id == id);
    items.removeWhere((a) => a.layerId == id);
    if (activeLayer == id) activeLayer = layers.first.id;
    selectedId = null;
    selectedIds.clear();
    notifyListeners();
  }

  void setActiveLayer(String id) {
    if (layerOf(id) != null && id != activeLayer) {
      _checkpoint();
      activeLayer = id;
      notifyListeners();
    }
  }

  Map<String, dynamic> toJson() => {
    'version': 1,
    'layers': layers.map((l) => l.toJson()).toList(),
    'items': items.map((a) => a.toJson()).toList(),
    'active_layer': activeLayer,
  };
  void load(Object? raw) {
    _undo.clear();
    _redo.clear();
    loadWarnings.clear();
    contentRevision = 0;
    _restore(raw);
    notifyListeners();
  }

  void _restore(Object? raw) {
    items.clear();
    layers.clear();
    selectedId = null;
    selectedIds.clear();
    draft = null;
    reassigning = false;
    if (raw is Map && raw['version'] == 1) {
      final seen = <String>{};
      for (final value
          in raw['layers'] is List ? raw['layers'] as List : const []) {
        try {
          final l = AnnotationLayer.fromJson(value);
          if (seen.add(l.id)) {
            layers.add(l);
          } else {
            loadWarnings.add('A duplicate annotation layer was skipped.');
          }
        } on FormatException {
          loadWarnings.add('A malformed annotation layer was skipped.');
        } on TypeError {
          loadWarnings.add('A malformed annotation layer was skipped.');
        }
      }
      for (final value
          in raw['items'] is List ? raw['items'] as List : const []) {
        try {
          final a = ScoreAnnotation.fromJson(value);
          if (!seen.add(a.id)) {
            loadWarnings.add('A duplicate annotation was skipped.');
          } else if (!layers.any((l) => l.id == a.layerId)) {
            loadWarnings.add('An annotation with a missing layer was skipped.');
          } else {
            items.add(a);
          }
        } on FormatException {
          loadWarnings.add('A malformed annotation was skipped.');
        } on TypeError {
          loadWarnings.add('A malformed annotation was skipped.');
        }
      }
      activeLayer = raw['active_layer'] is String
          ? raw['active_layer'] as String
          : 'personal';
    }
    if (layers.isEmpty) {
      layers.addAll(const [
        AnnotationLayer('personal', 'Personal'),
        AnnotationLayer('teacher', 'Teacher'),
        AnnotationLayer('student', 'Student'),
      ]);
    }
    if (layerOf(activeLayer) == null) activeLayer = layers.first.id;
  }

  /// Returns a document-space rectangle. Null means the anchor is unresolved;
  /// data remains in the project and can be reassigned by the user.
  Rect? resolve(
    ScoreAnnotation a, {
    required String document,
    required int page,
    required Size size,
    RenderedScore? score,
    List<StaffSlot> slots = const [],
  }) {
    if (a.document != document || !hasPositiveFiniteSize(size)) return null;
    if (a.anchor == AnchorKind.page) {
      return a.page == page ? Offset.zero & size : null;
    }
    if (a.anchor == AnchorKind.note) {
      if (score == null) return null;
      final e = score.entries
          .where(
            (e) =>
                e.sourceSymbolId == a.anchorId &&
                e.sourcePageIndex == a.page &&
                e.renderedPage == page &&
                e.box != null,
          )
          .firstOrNull;
      final b = e?.box;
      return b == null || !b.x.isFinite || !b.y.isFinite ||
              !b.width.isFinite || !b.height.isFinite
          ? null
          : Rect.fromLTWH(
              b.x,
              b.y,
              math.max(b.width, 1),
              math.max(b.height, 1),
            );
    }
    final matching = slots
        .where(
          (s) =>
              s.renderedPage == page &&
              measureLayoutKey(s.sourcePage, s.measureId) == a.anchorId,
        )
        .toList();
    if (matching.isEmpty) return null;
    if (matching.any((s) => !s.left.isFinite || !s.right.isFinite ||
        !s.top.isFinite || !s.bottom.isFinite)) {
      return null;
    }
    final left = matching.map((s) => s.left).reduce(math.min),
        right = matching.map((s) => s.right).reduce(math.max);
    final top = matching.map((s) => s.top).reduce(math.min),
        bottom = matching.map((s) => s.bottom).reduce(math.max);
    return Rect.fromLTRB(
      left,
      top,
      math.max(right, left + 1),
      math.max(bottom, top + 1),
    );
  }
}
