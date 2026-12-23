// Step 16.5.3 / 16.5.4: the digital score pane (the score rendered from the
// recognised musical data), its toolbar, diagnostics and selection.

import 'dart:io';
import 'dart:math' as math;

import 'package:flutter/gestures.dart';
import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../models/preview.dart' hide RenderBox;
import '../models/preview.dart' as score_model show RenderBox;
import '../metronome/metronome_controller.dart';
import '../metronome/score_timeline.dart' show CursorStyle;
import '../models/annotations.dart';
import '../export/annotation_svg.dart';
import '../geometry/geometry_guard.dart';
import '../preview/svg_scene.dart';
import '../state/app_state.dart';
import '../state/annotations.dart';
import '../state/log.dart';
import 'actions.dart';
import 'annotation_ui.dart';
import 'app_scope.dart';
import 'pdf_export_dialog.dart';
import 'practice/performance_overlay.dart';
import 'design/components.dart';
import 'design/tokens.dart';
import 'editing/adaptive_toolbars.dart';
import 'editing/floating_toolbars.dart' show FloatingEditToolbar;
import 'responsive/form_factor.dart';
import 'responsive/responsive_scope.dart';
import 'score_editor_ui.dart';
import 'staff_line_ui.dart';

/// Generates (or regenerates) the digital score and shows it: the action of
/// [GenerateScoreButton] and of the application menu.
Future<void> generateDigitalScore(AppState s) async {
  final pv = s.preview;
  // Feature 20: with nothing recognized yet, the default interface runs the
  // complete pipeline (recognition, then the digital score, shown when
  // ready) instead of asking for the individual stages.
  if (!s.canGeneratePreview && canRecognizeForScore(s)) {
    await s.startAutomaticRecognition();
    return;
  }
  if (pv.mode == ScoreMode.original || pv.mode == ScoreMode.recognition) {
    pv.setMode(ScoreMode.digital);
  }
  await s.generatePreview();
}

/// Generate Digital Score may start the complete pipeline (default
/// interface, some page not recognized, the engine idle).
bool canRecognizeForScore(AppState s) =>
    !s.recognitionSettings.advancedTools &&
    s.scoreStatus.canGenerate &&
    !s.scoreStatus.allRecognized;

/// "Generate Digital Score" / "Regenerate" (main toolbar and pane).
class GenerateScoreButton extends StatelessWidget {
  const GenerateScoreButton({super.key, this.compact = false});
  final bool compact;

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final pv = s.preview;
    final regenerate = pv.result != null;
    final label = pv.busy
        ? pv.status.label
        : (regenerate ? 'Regenerate' : 'Generate Digital Score');
    final enabled = s.canGeneratePreview || canRecognizeForScore(s);
    return Tooltip(
      message: !s.canGeneratePreview && enabled
          ? 'Recognize the score and generate its digital score'
          : enabled
          ? 'Export the corrected musical data as MusicXML (${pv.config.policy}) and render it offline'
          : s.autoRecognition.active
          ? 'The digital score is generated automatically while the score is recognized'
          : s.running
          ? 'Wait for the recognition run to finish'
          : pv.busy
          ? 'Rendering…'
          : s.recognitionSettings.advancedTools
          ? 'Needs Step 16 (Duration) on ${pv.allPages ? 'at least one page' : 'this page'}'
          : 'Recognize the score first',
      child: FilledButton.icon(
        key: ValueKey(compact ? 'preview-generate-pane' : 'tb-generate-score'),
        style: FilledButton.styleFrom(visualDensity: VisualDensity.compact),
        onPressed: enabled ? () => generateDigitalScore(s) : null,
        icon: pv.busy
            ? const SizedBox(
                width: 14,
                height: 14,
                child: CircularProgressIndicator(strokeWidth: 2),
              )
            : regenerate
            ? const Icon(Icons.refresh, size: 18)
            : const Icon(Icons.music_note, size: 18),
        label: Text(label),
      ),
    );
  }
}

/// Original / Recognition / Digital score / Side by side.
class ScoreModeSelector extends StatelessWidget {
  const ScoreModeSelector({super.key});

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    return SegmentedButton<ScoreMode>(
      key: const ValueKey('tb-score-mode'),
      showSelectedIcon: false,
      style: const ButtonStyle(visualDensity: VisualDensity.compact),
      segments: [
        for (final m in ScoreMode.shown(
            advanced: s.recognitionSettings.advancedTools,
            current: s.preview.mode,
            created: s.isCreatedScore,
          ))
          ButtonSegment(value: m, tooltip: m.description, label: Text(m.label)),
      ],
      selected: {s.preview.mode},
      onSelectionChanged: s.hasDocument
          ? (v) => s.preview.setMode(v.first)
          : null,
    );
  }
}

class DigitalScorePane extends StatefulWidget {
  const DigitalScorePane({super.key});

  @override
  State<DigitalScorePane> createState() => _DigitalScorePaneState();
}

class _DigitalScorePaneState extends State<DigitalScorePane> {
  final _transform = TransformationController();
  MetronomeController? _metronome;
  Size _viewport = Size.zero;
  Object? _fittedFor; // (document, page, fit, page size) last fitted
  bool _invalidGeometryReported = false;
  bool _showDiagnostics = false;

  // Step 16.6 editing interaction (positions in SVG page units).
  final _focus = FocusNode(debugLabel: 'digital-score');
  final Set<int> _pointers = {};
  Offset? _rectStart, _rectEnd;
  bool _dragArmed = false;
  Offset? _insertDown;
  Offset? _pasteDown;

  @override
  void dispose() {
    _metronome?.removeListener(_followTick);
    _transform.dispose();
    _focus.dispose();
    super.dispose();
  }

  @override
  void didChangeDependencies() {
    super.didChangeDependencies();
    final next = AppScope.of(context).metronome;
    if (!identical(next, _metronome)) {
      _metronome?.removeListener(_followTick);
      _metronome = next;
      next.addListener(_followTick);
    }
  }

  void _followTick() {
    if (!mounted) return;
    final m = _metronome;
    final cursor = m?.followCursor;
    if (cursor == null || m?.autoScroll != true || !m!.running) return;
    final s = AppScope.read(context);
    if (s.preview.page != cursor.page) {
      WidgetsBinding.instance.addPostFrameCallback((_) {
        if (!mounted ||
            s.preview.result == null ||
            s.preview.page == cursor.page) {
          return;
        }
        final sc = s.preview.result?.scene(cursor.page);
        _fittedFor = (
          s.preview.result?.documentKey,
          cursor.page,
          s.preview.fit,
          sc?.width,
          sc?.height,
        );
        s.preview.setPage(cursor.page);
      });
      return;
    }
    if (_viewport.isEmpty) return;
    final center = Offset(cursor.x, (cursor.top + cursor.bottom) / 2);
    final screen = MatrixUtils.transformPoint(_transform.value, center);
    final left = _viewport.width * .2, right = _viewport.width * .8;
    final top = _viewport.height * .15, bottom = _viewport.height * .85;
    final dx = screen.dx < left
        ? left - screen.dx
        : screen.dx > right
        ? right - screen.dx
        : 0.0;
    final dy = screen.dy < top
        ? top - screen.dy
        : screen.dy > bottom
        ? bottom - screen.dy
        : 0.0;
    if (dx != 0 || dy != 0) {
      final matrix = _transform.value.clone();
      matrix.setTranslationRaw(
        matrix.storage[12] + dx,
        matrix.storage[13] + dy,
        0,
      );
      _transform.value = matrix;
    }
  }

  /// The selected notes and rests on the shown rendered page, in score
  /// (scene) units; null without a selection there.
  Rect? _selectionBounds(AppState s) {
    final r = s.preview.result;
    if (r == null || s.selection.isEmpty) return null;
    Rect? bounds;
    for (final x in r.score.entries) {
      final box = x.box;
      if (x.renderedPage != s.preview.page ||
          box == null ||
          x.sourcePageIndex != s.currentPage ||
          !s.selection.contains(x.sourceSymbolId)) {
        continue;
      }
      final rect = Rect.fromLTWH(box.x, box.y, box.width, box.height);
      bounds = bounds == null ? rect : bounds.expandToInclude(rect);
    }
    return bounds;
  }

  /// Tablets: the floating editing toolbar over the score, inside the pane
  /// and on the edge away from the selection (it moves when the view pans
  /// or zooms under it). The toolbar only takes its own taps: the score
  /// keeps every gesture elsewhere.
  Widget _withFloatingEditToolbar(
    BuildContext context,
    AppState s,
    SvgScene scene,
    Widget score,
  ) {
    final toolbar = AdaptiveEditToolbar.forSlot(
      context,
      s,
      ToolbarSlot.paneOverlay,
    );
    if (toolbar == null) return score;
    return LayoutBuilder(
      builder: (context, box) => Stack(
        children: [
          Positioned.fill(child: score),
          AnimatedBuilder(
            animation: _transform,
            builder: (context, child) {
              final bounds = _selectionBounds(s);
              final onScreen = bounds == null
                  ? null
                  : MatrixUtils.transformRect(_transform.value, bounds);
              final edge = FloatingToolbarPlacement.edgeFor(
                pane: box.biggest,
                toolbarHeight: FloatingEditToolbar.height,
                selection: onScreen,
              );
              return AnimatedAlign(
                duration: NavaMotion.of(context, NavaMotion.normal),
                curve: NavaMotion.curve,
                alignment: edge == FloatingEdge.top
                    ? Alignment.topCenter
                    : Alignment.bottomCenter,
                child: child,
              );
            },
            child: Padding(
              padding: const EdgeInsets.all(FloatingToolbarPlacement.margin),
              child: ConstrainedBox(
                constraints: BoxConstraints(
                  maxWidth: math.max(0, box.maxWidth - 24),
                ),
                child: toolbar,
              ),
            ),
          ),
        ],
      ),
    );
  }

  void _changeInteractionMode(AppState s, ScoreInteractionMode mode) {
    if (s.annotations.mode == mode) return;
    _resetGestures();
    s.setScoreInteractionMode(mode);
  }

  /// Pending pointer gestures of this pane; also dropped when the mode is
  /// changed from elsewhere (the touch layouts' bottom bar).
  void _resetGestures() {
    _pointers.clear();
    _dragArmed = false;
    _insertDown = null;
    _pasteDown = null;
    _rectStart = _rectEnd = null;
  }

  ScoreInteractionMode? _lastMode;
  Offset? _doubleTapAt;
  bool _doubleTapZoomed = false;

  /// Read mode: double tap zooms in twice around the tapped point, and a
  /// second double tap returns to the chosen fit (width or page).
  void _doubleTap(AppState s, SvgScene scene) {
    final at = _doubleTapAt;
    if (at == null) return;
    if (_doubleTapZoomed) {
      _fit(s, scene, s.preview.fit);
      _doubleTapZoomed = false;
    } else {
      _zoom(2, around: at);
      _doubleTapZoomed = true;
    }
  }

  bool get _ctrl =>
      HardwareKeyboard.instance.isControlPressed ||
      HardwareKeyboard.instance.isMetaPressed;
  bool get _shift => HardwareKeyboard.instance.isShiftPressed;

  Future<void> _showFollowMenu(AppState s, PointerDownEvent e) async {
    if (e.buttons != kSecondaryMouseButton) return;
    final result = s.preview.result;
    final hit = result?.score.hit(
      s.preview.page,
      e.localPosition.dx,
      e.localPosition.dy,
    );
    final slot = slotAt(
      s.staffSlots(s.preview.page),
      s.preview.page,
      e.localPosition.dx,
      e.localPosition.dy,
    );
    if (hit == null && slot == null) return;
    final overlay = Overlay.of(context).context.findRenderObject() as RenderBox;
    final choice = await showMenu<String>(
      context: context,
      position: RelativeRect.fromRect(
        e.position & const Size(1, 1),
        Offset.zero & overlay.size,
      ),
      items: const [
        PopupMenuItem(value: 'start', child: Text('Start Metronome Here')),
      ],
    );
    if (!mounted || choice != 'start') return;
    final m = s.metronome;
    m.showPanel();
    if (hit != null) {
      m.startAtEvent(hit.sourceSymbolId, s.preview.page);
    } else if (slot != null) {
      m.setOperatingMode(true);
      final timeline = m.prepareFollow();
      final measure = timeline?.measures
          .where(
            (x) => x.input.sourceIds.any(
              (id) =>
                  id ==
                  '${slot.sourcePage}|${slot.staffIndex}|${slot.measureId}',
            ),
          )
          .firstOrNull;
      if (measure != null) {
        m.setStartPosition(measure.start.value, play: true);
      } else if (timeline != null) {
        m.reportFollowError(
          'This measure is not part of the follow-along timeline.',
        );
      }
    }
  }

  Future<void> _showStaffAndFollowMenu(
    AppState s,
    Offset globalPosition,
    StaffSlot slot,
  ) async {
    final overlay = Overlay.of(context).context.findRenderObject() as RenderBox;
    final choice = await showMenu<String>(
      context: context,
      position: RelativeRect.fromRect(
        globalPosition & const Size(1, 1),
        Offset.zero & overlay.size,
      ),
      items: [
        const PopupMenuItem(
          value: 'start-metronome',
          child: Text('Start Metronome Here'),
        ),
        const PopupMenuDivider(),
        ...staffLineMenuItems(s),
      ],
    );
    if (!mounted || choice == null) return;
    if (choice == 'start-metronome') {
      final m = s.metronome;
      m.showPanel();
      m.setOperatingMode(true);
      final timeline = m.prepareFollow();
      final measure = timeline?.measures
          .where(
            (x) => x.input.sourceIds.any(
              (id) =>
                  id ==
                  '${slot.sourcePage}|${slot.staffIndex}|${slot.measureId}',
            ),
          )
          .firstOrNull;
      if (timeline == null) return; // the reason is shown in the panel
      if (measure == null) {
        m.reportFollowError(
          'This measure is not part of the follow-along timeline.',
        );
        return;
      }
      m.setStartPosition(measure.start.value, play: true);
    } else {
      await runStaffLineCommand(context, s, choice);
    }
  }

  void _pointerDown(AppState s, PointerDownEvent e) {
    if (!s.annotations.mode.allowsMusicInput) return;
    _pointers.add(e.pointer);
    final pv = s.preview;
    final r = pv.result;
    final ed = s.scoreEditor;
    if (_pointers.length > 1) {
      // Pinch / multi-touch: zoom only, never an edit.
      ed.cancelDrag();
      _dragArmed = false;
      _insertDown = null;
      setState(() => _rectStart = _rectEnd = null);
      return;
    }
    _focus.requestFocus();
    if (r == null || !s.canEditMusic) return;
    final hit = r.score.hit(pv.page, e.localPosition.dx, e.localPosition.dy);
    final measureSlot = slotAt(
      s.staffSlots(pv.page),
      pv.page,
      e.localPosition.dx,
      e.localPosition.dy,
    );
    // Digital pages are not scanned pages (16.9): an event or staff shown
    // here may come from another scanned page; edit that one.
    final sourcePage = hit?.sourcePageIndex ?? measureSlot?.sourcePage;
    if (sourcePage != null && sourcePage >= 0 && sourcePage != s.currentPage) {
      s.goToPage(sourcePage);
    }
    if (measureSlot != null) {
      s.scoreEditor.setLayoutMeasure(
        measureLayoutKey(measureSlot.sourcePage, measureSlot.measureId),
      );
    }
    if (e.buttons == kSecondaryMouseButton) {
      ed.cancelPaste();
      if (hit != null) {
        if (!s.selection.contains(hit.sourceSymbolId)) {
          s.clickScoreEvent(hit.sourceSymbolId);
        }
        showScoreContextMenu(context, s, e.position);
      } else if (measureSlot != null) {
        // Empty staff space: the staff line commands (16.9).
        _showStaffAndFollowMenu(s, e.position, measureSlot);
      }
      return;
    }
    if (ed.placingPaste) {
      _pasteDown = e.localPosition;
      return;
    }
    switch (ed.tool) {
      case ScoreTool.pan:
        return;
      case ScoreTool.insertNote || ScoreTool.insertRest || ScoreTool.addToChord:
        _insertDown = e.localPosition;
      case ScoreTool.select:
        if (hit == null) {
          setState(() {
            _rectStart = e.localPosition;
            _rectEnd = e.localPosition;
          });
          return;
        }
        final id = hit.sourceSymbolId;
        if (_ctrl || _shift || !s.selection.contains(id)) {
          s.clickScoreEvent(id, toggle: _ctrl, range: _shift);
        } else {
          s.scoreEditor.anchor = id;
        }
        if (!s.selection.contains(id) || _ctrl || _shift) return;
        final slot = s.slotOfEntry(hit);
        if (slot == null) return;
        _dragArmed = true;
        ed.pressNote(
          s.selectedMusicEvents,
          e.localPosition.dy,
          e.position.dx,
          e.position.dy,
          slot.halfSpace,
        );
    }
  }

  void _pointerMove(AppState s, PointerMoveEvent e) {
    if (!s.annotations.mode.allowsMusicInput) return;
    if (_pointers.length > 1) return;
    if (_dragArmed) {
      s.scoreEditor.movePointer(
        e.localPosition.dy,
        e.position.dx,
        e.position.dy,
      );
    } else if (_rectStart != null) {
      setState(() => _rectEnd = e.localPosition);
    }
  }

  void _pointerHover(AppState s, PointerHoverEvent e) {
    if (!s.annotations.mode.allowsMusicInput) return;
    final pv = s.preview;
    final ed = s.scoreEditor;
    if (!s.canEditMusic || pv.result == null) return;
    if (ed.placingPaste) {
      final slot = slotAt(
        s.staffSlots(pv.page),
        pv.page,
        e.localPosition.dx,
        e.localPosition.dy,
      );
      ed.movePasteIndicator(
        slot,
        e.localPosition.dx,
        problem: slot == null
            ? null
            : s.validatePasteAt(slot, e.localPosition.dx),
      );
      return;
    }
    if (ed.tool.inserts) {
      final slot = slotAt(
        s.staffSlots(pv.page),
        pv.page,
        e.localPosition.dx,
        e.localPosition.dy,
      );
      ed.moveGhost(slot, e.localPosition.dx, e.localPosition.dy);
    } else {
      ed.setHover(
        pv.result!.score
            .hit(pv.page, e.localPosition.dx, e.localPosition.dy)
            ?.sourceSymbolId,
      );
    }
  }

  void _pointerUp(AppState s, PointerUpEvent e) {
    _pointers.remove(e.pointer);
    if (!s.annotations.mode.allowsMusicInput) return;
    final pv = s.preview;
    final ed = s.scoreEditor;
    final pasteDown = _pasteDown;
    _pasteDown = null;
    if (pasteDown != null && ed.placingPaste) {
      if ((pasteDown - e.localPosition).distance >= 6) return;
      final slot = slotAt(
        s.staffSlots(pv.page),
        pv.page,
        e.localPosition.dx,
        e.localPosition.dy,
      );
      if (slot == null) {
        s.correctionMessage = 'Click on a staff of the digital score to paste there (Esc cancels).';
        return;
      }
      s.pasteAt(slot, e.localPosition.dx);
      return;
    }
    if (_dragArmed) {
      _dragArmed = false;
      final proposed = ed.proposal;
      final p = ed.release();
      if (p != null) {
        s.commitDrag(p);
      } else if (proposed != null && !proposed.valid) {
        // Invalid position: nothing changed; say why.
        s.correctionMessage = proposed.reason;
      }
      return;
    }
    if (_rectStart != null) {
      final rect = Rect.fromPoints(_rectStart!, _rectEnd ?? _rectStart!);
      setState(() => _rectStart = _rectEnd = null);
      final r = pv.result;
      if (r == null) return;
      if (rect.width < 3 && rect.height < 3) {
        if (!_ctrl && !_shift) s.clearSelection();
        return;
      }
      final hits = <String>{
        for (final x in r.score.entries)
          if (x.renderedPage == pv.page &&
              x.box != null &&
              x.sourcePageIndex == s.currentPage)
            if (rect.overlaps(
              Rect.fromLTWH(x.box!.x, x.box!.y, x.box!.width, x.box!.height),
            ))
              x.sourceSymbolId,
      };
      s.selectMany(
        ScoreSelection.rectangle(s.selection, hits, additive: _ctrl || _shift),
      );
      return;
    }
    final down = _insertDown;
    _insertDown = null;
    _pasteDown = null;
    if (down != null && (down - e.localPosition).distance < 6) {
      final slot = slotAt(
        s.staffSlots(pv.page),
        pv.page,
        e.localPosition.dx,
        e.localPosition.dy,
      );
      if (slot == null) {
        s.correctionMessage =
            'Click on a staff of the digital score to insert there.';
        s.scoreEditor.moveGhost(null, 0, 0);
        return;
      }
      if (ed.tool == ScoreTool.addToChord) {
        s.addNoteToChordAt(
          slot,
          clampPosition(slot.positionAt(e.localPosition.dy)),
        );
        return;
      }
      s.insertAt(
        slot,
        e.localPosition.dx,
        clampPosition(slot.positionAt(e.localPosition.dy)),
        rest: ed.tool == ScoreTool.insertRest,
      );
    }
  }

  void _pointerCancel(AppState s, PointerCancelEvent e) {
    _pointers.remove(e.pointer);
    _dragArmed = false;
    _insertDown = null;
    s.scoreEditor.cancelDrag();
    setState(() => _rectStart = _rectEnd = null);
  }

  /// Keyboard shortcuts of the digital score (only while it has the focus,
  /// so never while a text field is being edited).
  KeyEventResult _key(AppState s, KeyEvent e) {
    if (!s.annotations.mode.allowsMusicInput) return KeyEventResult.ignored;
    if (e is! KeyDownEvent && e is! KeyRepeatEvent) {
      return KeyEventResult.ignored;
    }
    if (!s.canEditMusic) return KeyEventResult.ignored;
    final k = e.logicalKey;
    final ctrl = _ctrl, shift = _shift;
    if (k == LogicalKeyboardKey.escape) {
      if (s.scoreEditor.placingPaste) {
        s.scoreEditor.cancelPaste();
      } else if (s.scoreEditor.tool == ScoreTool.addToChord) {
        s.scoreEditor.setTool(ScoreTool.select);
      } else if (s.scoreEditor.dragActive) {
        _dragArmed = false;
        s.scoreEditor.cancelDrag();
      } else {
        s.clearSelection();
      }
      return KeyEventResult.handled;
    }
    if (k == LogicalKeyboardKey.delete || k == LogicalKeyboardKey.backspace) {
      s.deleteSelectedEvents();
    } else if (k == LogicalKeyboardKey.arrowUp ||
        k == LogicalKeyboardKey.arrowDown) {
      final up = k == LogicalKeyboardKey.arrowUp ? 1 : -1;
      if (ctrl) {
        s.moveSelectedOctaves(up);
      } else if (shift) {
        s.moveSelectedSemitones(up);
      } else {
        s.moveSelectedDiatonic(up);
      }
    } else if (ctrl && k == LogicalKeyboardKey.keyA) {
      s.selectAllMusicEvents();
    } else if (ctrl && k == LogicalKeyboardKey.keyC) {
      s.copySelection();
    } else if (ctrl && k == LogicalKeyboardKey.keyX) {
      s.cutSelection();
    } else if (ctrl && k == LogicalKeyboardKey.keyV) {
      s.pasteCommand();
    } else if (ctrl &&
        (k == LogicalKeyboardKey.keyY ||
            (shift && k == LogicalKeyboardKey.keyZ))) {
      s.redoMusicEdit();
    } else if (ctrl && k == LogicalKeyboardKey.keyZ) {
      s.undoMusicEdit();
    } else if (ctrl && k == LogicalKeyboardKey.keyS) {
      AppCommands(context).saveProject();
    } else {
      return KeyEventResult.ignored;
    }
    return KeyEventResult.handled;
  }

  bool _fit(AppState s, SvgScene scene, PreviewFit fit) {
    void defer() {
      if (_invalidGeometryReported) return;
      _invalidGeometryReported = true;
      s.addLog(
        LogLevel.warning,
        'preview-geometry',
        'Score fit deferred: page or viewport geometry is unavailable.',
      );
    }

    if (!hasPositiveFiniteSize(_viewport) ||
        !hasPositiveFiniteSize(Size(scene.width, scene.height))) {
      defer();
      return false;
    }
    const pad = 16.0;
    final w = (_viewport.width - 2 * pad).clamp(50.0, double.infinity);
    final h = (_viewport.height - 2 * pad).clamp(50.0, double.infinity);
    final k = fit == PreviewFit.width
        ? w / scene.width
        : (w / scene.width < h / scene.height
              ? w / scene.width
              : h / scene.height);
    final dx = (_viewport.width - scene.width * k) / 2;
    if (!hasPositiveFiniteScale(k) || !dx.isFinite) {
      defer();
      return false;
    }
    final matrix = Matrix4.identity()
      ..translateByDouble(dx, pad, 0, 1)
      ..scaleByDouble(k, k, 1, 1);
    if (!hasInvertibleFiniteMatrix(matrix.storage, matrix.determinant())) {
      defer();
      return false;
    }
    _invalidGeometryReported = false;
    _transform.value = matrix;
    return true;
  }

  void _zoom(double f, {Offset? around}) {
    if (!hasPositiveFiniteSize(_viewport) ||
        !hasPositiveFiniteScale(f) ||
        !hasInvertibleFiniteMatrix(
          _transform.value.storage,
          _transform.value.determinant(),
        )) {
      return;
    }
    final c = around ?? _viewport.center(Offset.zero);
    final matrix = Matrix4.identity()
      ..translateByDouble(c.dx, c.dy, 0, 1)
      ..scaleByDouble(f, f, 1, 1)
      ..translateByDouble(-c.dx, -c.dy, 0, 1)
      ..multiply(_transform.value);
    if (hasInvertibleFiniteMatrix(matrix.storage, matrix.determinant())) {
      _transform.value = matrix;
    }
  }

  Future<void> _export(AppState s, {required String variant}) async {
    final withSvg = variant != 'xml';
    final annotated =
        variant == 'annotated_visible' || variant == 'annotated_selected';
    final result = s.preview.result;
    if (annotated && (result == null || s.preview.outdated)) {
      ScaffoldMessenger.of(context).showSnackBar(
        const SnackBar(
          content: Text(
            'Regenerate the digital score before exporting annotations.',
          ),
        ),
      );
      return;
    }
    Set<String>? layerSelection;
    if (variant == 'annotated_selected') {
      final chosen = <String>{s.annotations.activeLayer};
      layerSelection = await showDialog<Set<String>>(
        context: context,
        builder: (dialog) => StatefulBuilder(
          builder: (dialog, refresh) => AlertDialog(
            title: const Text('Select annotation layers'),
            content: SizedBox(
              width: 320,
              height: 300,
              child: ListView(
                children: [
                  for (final layer in s.annotations.layers)
                    CheckboxListTile(
                      title: Text(layer.name),
                      value: chosen.contains(layer.id),
                      onChanged: (value) => refresh(() {
                        if (value == true) {
                          chosen.add(layer.id);
                        } else {
                          chosen.remove(layer.id);
                        }
                      }),
                    ),
                ],
              ),
            ),
            actions: [
              TextButton(
                onPressed: () => Navigator.pop(dialog),
                child: const Text('Cancel'),
              ),
              FilledButton(
                onPressed: () => Navigator.pop(dialog, Set<String>.of(chosen)),
                child: const Text('Export'),
              ),
            ],
          ),
        ),
      );
      if (layerSelection == null || !mounted) return;
    }
    final dialogs = AppScope.dialogsOf(context);
    final dir = await dialogs.chooseDirectory();
    if (dir == null || !mounted) return;
    String? error = withSvg
        ? await s.exportDigitalScore(dir)
        : await s.exportMusicXmlOnly(dir);
    if (error == null && annotated && result != null) {
      try {
        for (var i = 1; i <= result.svgPages.length; i++) {
          final scene = result.scene(i);
          if (scene == null) {
            throw FormatException('Rendered page $i cannot be read');
          }
          final content = composeAnnotatedSvg(
            result.svgPages[i - 1],
            s.annotations,
            page: i,
            size: Size(scene.width, scene.height),
            score: result.score,
            slots: s.staffSlots(i),
            viewBoxOrigin: scene.viewBoxOrigin,
            layerIds: layerSelection,
          );
          await File(
            '$dir/preview_page_${i.toString().padLeft(3, '0')}_annotated.svg',
          ).writeAsString(content);
        }
      } on FileSystemException catch (e) {
        error = e.message;
      } on FormatException catch (e) {
        error = e.message;
      }
    }
    if (error == null) {
      try {
        // Android: copies the export to the folder chosen in the system dialog.
        await dialogs.finishSave(dir);
      } on FileSystemException catch (e) {
        error = e.message;
      }
    }
    if (!mounted) return;
    ScaffoldMessenger.of(context).showSnackBar(
      SnackBar(
        content: Text(
          error == null
              ? (annotated
                    ? 'Exported MusicXML, clean SVG and annotated SVG pages to $dir'
                    : withSvg
                    ? 'Exported preview_score.musicxml, preview_page_*.svg and the render reports to $dir'
                    : 'Exported preview_score.musicxml, its source map and export report to $dir')
              : 'Export failed: $error',
        ),
      ),
    );
  }

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final pv = s.preview;
    final theme = Theme.of(context);
    final form = ResponsiveScope.of(context);
    final touch = form.touchFirst;
    final desktop = form == FormFactor.desktop;
    // Touch layouts in Read and Practice: the score alone, with a small
    // floating column of zoom, fit, export and settings controls instead of
    // the technical toolbar.
    final touchReading =
        touch && s.annotations.mode == ScoreInteractionMode.read;
    if (_lastMode != s.annotations.mode) {
      if (_lastMode != null) _resetGestures();
      _lastMode = s.annotations.mode;
    }
    final r = pv.result;
    final scene = r?.scene(pv.page);
    final d = r?.diagnostics;
    bool anchorResolves(ScoreAnnotation item) {
      if (r == null) return true; // No new map yet: preserve the prior status.
      for (var page = 1; page <= r.score.pages.length; page++) {
        final pageScene = r.scene(page);
        if (pageScene == null) continue;
        if (s.annotations.resolve(
              item,
              document: 'digital',
              page: page,
              size: Size(pageScene.width, pageScene.height),
              score: r.score,
              slots: s.staffSlots(page),
            ) !=
            null) {
          return true;
        }
      }
      return false;
    }

    final unresolved = [
      for (final item in s.annotations.items)
        if (item.document == 'digital' && !anchorResolves(item)) item,
    ];
    if (scene != null) {
      // Feature 20: a regenerated score (a page added by progressive
      // recognition, an edit) keeps the reader's zoom and scroll; the page
      // is fitted again only for another document, page, fit or page size.
      final key = (r!.documentKey, pv.page, pv.fit, scene.width, scene.height);
      if (_fittedFor != key) {
        WidgetsBinding.instance.addPostFrameCallback((_) {
          if (mounted &&
              identical(pv.result, r) &&
              pv.page == key.$2 &&
              pv.fit == key.$3 &&
              _fit(s, scene, pv.fit)) {
            _fittedFor = key;
          }
        });
      }
    }
    Widget iconBtn(IconData icon, String tip, VoidCallback? f, {Key? key}) =>
        IconButton(
          key: key,
          icon: Icon(icon, size: touch ? 22 : 18),
          tooltip: tip,
          onPressed: f,
          visualDensity: touch ? VisualDensity.standard : VisualDensity.compact,
        );
    final statusColor = switch (pv.status) {
      PreviewStatus.ready => const Color(0xFF2E7D32),
      PreviewStatus.readyWithWarnings ||
      PreviewStatus.outdated => const Color(0xFFE65100),
      PreviewStatus.failed ||
      PreviewStatus.noRenderableEvents => theme.colorScheme.error,
      _ => theme.colorScheme.outline,
    };
    // Export and preview settings (the toolbar, and the floating reading
    // controls of the touch layouts).
    final menus = <Widget>[
            PopupMenuButton<String>(
              key: const ValueKey('preview-export'),
              tooltip: 'Export',
              icon: const Icon(Icons.download, size: 18),
              enabled: s.canGeneratePreview,
              onSelected: (v) => v == 'pdf'
                  ? showPdfExportDialog(context, s)
                  : _export(s, variant: v),
              itemBuilder: (_) => [
                PopupMenuItem(
                  value: 'pdf',
                  enabled: pv.result != null && !s.running,
                  child: const Text('Export PDF…'),
                ),
                const PopupMenuDivider(),
                const PopupMenuItem(
                  value: 'xml',
                  child: Text('Export MusicXML…'),
                ),
                const PopupMenuItem(
                  value: 'svg',
                  child: Text('Export MusicXML and SVG pages…'),
                ),
                const PopupMenuItem(
                  value: 'annotated_visible',
                  child: Text('Export SVG with visible annotation layers…'),
                ),
                const PopupMenuItem(
                  value: 'annotated_selected',
                  child: Text('Export SVG with selected annotation layers…'),
                ),
              ],
            ),
            PopupMenuButton<String>(
              key: const ValueKey('preview-settings'),
              tooltip: 'Preview settings',
              icon: const Icon(Icons.settings, size: 18),
              onSelected: (v) {
                switch (v) {
                  case 'draft' || 'strict':
                    pv.setConfig(pv.config.copyWith(policy: v));
                  case 'marks':
                    pv.setConfig(
                      pv.config.copyWith(
                        omissionMarks: !pv.config.omissionMarks,
                      ),
                    );
                  case 'all':
                    pv.setAllPages(!pv.allPages);
                  case 'auto':
                    pv.setAutoRegenerate(!pv.autoRegenerate);
                }
              },
              itemBuilder: (_) => [
                CheckedPopupMenuItem(
                  value: 'draft',
                  checked: pv.config.policy == 'draft',
                  child: const Text(
                    'Draft: every event with pitch and duration',
                  ),
                ),
                CheckedPopupMenuItem(
                  value: 'strict',
                  checked: pv.config.policy == 'strict',
                  child: const Text('Strict: complete, resolved measures only'),
                ),
                CheckedPopupMenuItem(
                  value: 'marks',
                  checked: pv.config.omissionMarks,
                  child: const Text('Show “N omitted” marks in the score'),
                ),
                const PopupMenuDivider(),
                CheckedPopupMenuItem(
                  value: 'all',
                  checked: pv.allPages,
                  child: const Text('All pages (off: current page)'),
                ),
                CheckedPopupMenuItem(
                  value: 'auto',
                  checked: pv.autoRegenerate,
                  child: const Text(
                    'Regenerate automatically after corrections',
                  ),
                ),
              ],
            ),
    ];
    final toolbar = Container(
      height: touch ? 52 : 40,
      color: theme.colorScheme.surfaceContainer,
      padding: const EdgeInsets.symmetric(horizontal: 6),
      child: SingleChildScrollView(
        scrollDirection: Axis.horizontal,
        child: Row(
          children: [
            Text('Digital score', style: theme.textTheme.labelMedium),
            const SizedBox(width: 8),
            Text(
              pv.status.label,
              key: const ValueKey('preview-status'),
              style: theme.textTheme.labelSmall?.copyWith(color: statusColor),
            ),
            // On the desktop the application toolbar carries Generate /
            // Regenerate, and, when the digital score is shown alone, its
            // page navigation: the pane does not repeat them. Side by side,
            // the toolbar pages through the scan, so the pane keeps its own.
            if (!desktop) ...[
              const SizedBox(width: 8),
              const GenerateScoreButton(compact: true),
            ],
            const SizedBox(width: 4),
            if (!desktop || pv.mode != ScoreMode.digital) ...[
              iconBtn(
                Icons.navigate_before,
                'Previous rendered page',
                pv.page > 1 ? () => pv.setPage(pv.page - 1) : null,
                key: const ValueKey('preview-prev'),
              ),
              Text(
                pv.pageCount == 0 ? '–' : '${pv.page} / ${pv.pageCount}',
                style: theme.textTheme.labelMedium,
              ),
              iconBtn(
                Icons.navigate_next,
                'Next rendered page',
                pv.page < pv.pageCount ? () => pv.setPage(pv.page + 1) : null,
                key: const ValueKey('preview-next'),
              ),
            ],
            iconBtn(
              Icons.zoom_out,
              'Zoom out',
              scene == null ? null : () => _zoom(0.8),
            ),
            iconBtn(
              Icons.zoom_in,
              'Zoom in',
              scene == null ? null : () => _zoom(1.25),
            ),
            iconBtn(
              Icons.width_full,
              'Fit width',
              scene == null
                  ? null
                  : () {
                      pv.setFit(PreviewFit.width);
                      _fit(s, scene, PreviewFit.width);
                    },
            ),
            iconBtn(
              Icons.fit_screen,
              'Fit page',
              scene == null
                  ? null
                  : () {
                      pv.setFit(PreviewFit.page);
                      _fit(s, scene, PreviewFit.page);
                    },
            ),
            ...menus,
            iconBtn(
              Icons.info_outline,
              _showDiagnostics
                  ? 'Hide preview diagnostics'
                  : 'Show preview diagnostics',
              r == null && pv.error == null
                  ? null
                  : () => setState(() => _showDiagnostics = !_showDiagnostics),
              key: const ValueKey('preview-diagnostics'),
            ),
            iconBtn(
              Icons.view_column_outlined,
              'Score layout (measures per system and manual breaks)',
              r == null ? null : () => showScoreLayoutPanel(context, s),
              key: const ValueKey('preview-layout'),
            ),
          ],
        ),
      ),
    );

    final banners = <Widget>[
      if (pv.busy) const LinearProgressIndicator(minHeight: 2),
      if (s.annotations.mode == ScoreInteractionMode.edit &&
          s.scoreEditor.placingPaste)
        _Banner(
          key: const ValueKey('paste-placement'),
          color: const Color(0xFFE3F2FD),
          text:
              'Paste ${s.scoreEditor.clipboard?.summary ?? 'clipboard'}: click a staff position (Esc cancels).',
          action: TextButton(
            onPressed: s.scoreEditor.cancelPaste,
            child: const Text('Cancel'),
          ),
        ),
      if (pv.outdated)
        _Banner(
          key: const ValueKey('preview-outdated'),
          color: const Color(0xFFFFF3E0),
          text: 'Outdated: the recognition changed after this score was rendered.',
          action: TextButton(
            onPressed: s.canGeneratePreview ? s.generatePreview : null,
            child: const Text('Regenerate'),
          ),
        ),
      if (pv.status == PreviewStatus.failed && r != null)
        _Banner(
          key: const ValueKey('preview-regeneration-failed'),
          color: const Color(0xFFFFEBEE),
          text:
              'Regeneration failed at ${pv.failureStage ?? 'an unknown stage'}: ${pv.error ?? 'Unknown error'}. The previous score is still shown.',
          action: TextButton(
            onPressed: s.canGeneratePreview ? s.generatePreview : null,
            child: const Text('Retry'),
          ),
        ),
      if (d != null && d.draftIncomplete)
        const _Banner(
          key: ValueKey('preview-draft-banner'),
          color: Color(0xFFFFF8E1),
          text: PreviewDiagnostics.draftBanner,
        ),
      if (d != null && d.emptyReason != null && scene != null)
        _Banner(
          key: const ValueKey('preview-no-notes'),
          color: const Color(0xFFFFEBEE),
          text: d.emptyReason!,
        ),
      if (_showDiagnostics && (d != null || pv.error != null))
        _Diagnostics(
          diagnostics: d,
          error: pv.error,
          onOmission: s.selectOmittedEvent,
        ),
    ];

    Widget body;
    if (pv.status == PreviewStatus.failed && r == null) {
      body = _Centered(
        icon: Icons.error_outline,
        title: 'The digital score could not be generated',
        detail: pv.error,
        error: true,
      );
    } else if (r == null) {
      body = _Centered(
        icon: Icons.library_music_outlined,
        title: pv.busy ? pv.status.label : 'No digital score yet',
        detail: pv.busy
            ? null
            : s.canGeneratePreview
            ? 'Click “Generate Digital Score” to render the recognised notes and rests as notation.'
            : 'Run the recognition through Step 16 (Duration), then generate the digital score.',
      );
    } else if (d?.emptyReason != null && scene == null) {
      body = _Centered(
        icon: Icons.music_off_outlined,
        title: 'Nothing to render',
        detail: d!.emptyReason,
      );
    } else if (scene == null) {
      body = _Centered(
        icon: Icons.broken_image_outlined,
        title: 'Rendered page ${pv.page} cannot be displayed',
        detail: r.sceneError(pv.page),
        error: true,
      );
    } else {
      final highlights = <RenderMapEntry>{
        ...s.renderedSelection.where((e) => e.renderedPage == pv.page),
        if (pv.selectedEntry case final e? when e.renderedPage == pv.page) e,
      };
      final editing = s.canEditMusic && s.annotations.mode.allowsMusicInput;
      final overlay = editing ? _editOverlay(s, scene) : const _EditOverlay();
      // Step 24: while performance feedback is shown, the recognition
      // colours of the notation are drawn in ink (display only), so red and
      // orange on the score mean the performance (toggle in the panel).
      final canvas = SizedBox(
        width: scene.width,
        height: scene.height,
        child: RepaintBoundary(
          child: ValueListenableBuilder<bool>(
            valueListenable: s.performance.recognitionColorsHidden,
            builder: (context, neutral, _) => CustomPaint(
              size: Size(scene.width, scene.height),
              painter: _ScorePainter(
                scene,
                highlights.toList(),
                theme.colorScheme.primary,
                overlay: overlay,
                neutral: neutral,
                rect: _rectStart == null
                    ? null
                    : Rect.fromPoints(_rectStart!, _rectEnd!),
              ),
            ),
          ),
        ),
      );
      final pageBoxes = <String, score_model.RenderBox>{
        for (final e in r.score.entries.where(
          (e) => e.renderedPage == pv.page && e.box != null,
        ))
          '${e.sourcePageIndex}|${e.sourceSymbolId}': score_model.RenderBox(
            e.box!.x - scene.viewBoxOrigin.dx,
            e.box!.y - scene.viewBoxOrigin.dy,
            e.box!.width,
            e.box!.height,
          ),
      };
      final followOverlay = IgnorePointer(
        child: RepaintBoundary(
          child: Stack(
            fit: StackFit.expand,
            children: [
              CustomPaint(
                size: Size(scene.width, scene.height),
                painter: _FollowCursorPainter(s.metronome, pv.page, pageBoxes),
              ),
              // Step 24: Performance Evaluation feedback (separate layer).
              CustomPaint(
                size: Size(scene.width, scene.height),
                painter: PerformanceOverlayPainter(
                  s.performance,
                  pv.page,
                  pageBoxes,
                  theme.brightness,
                ),
              ),
            ],
          ),
        ),
      );
      body = LayoutBuilder(
        builder: (context, box) {
          _viewport = box.biggest;
          final viewer = InteractiveViewer(
            transformationController: _transform,
            constrained: false,
            minScale: 0.05,
            maxScale: 20,
            // Select and insert tools use one-finger drags; Pan (and pinch) move the view.
            panEnabled:
                s.annotations.mode == ScoreInteractionMode.read ||
                (editing && s.scoreEditor.tool == ScoreTool.pan),
            boundaryMargin: const EdgeInsets.all(double.infinity),
            child: SizedBox(
              width: scene.width,
              height: scene.height,
              child: Stack(
                fit: StackFit.expand,
                children: [
                  AnnotationSurface(
                    controller: s.annotations,
                    viewportTransform: _transform,
                    document: 'digital',
                    page: pv.page,
                    size: Size(scene.width, scene.height),
                    score: r.score,
                    slots: s.staffSlots(pv.page),
                    child: editing
                        ? Listener(
                            key: const ValueKey('preview-canvas'),
                            behavior: HitTestBehavior.opaque,
                            onPointerDown: (e) => _pointerDown(s, e),
                            onPointerMove: (e) => _pointerMove(s, e),
                            onPointerHover: (e) => _pointerHover(s, e),
                            onPointerUp: (e) => _pointerUp(s, e),
                            onPointerCancel: (e) => _pointerCancel(s, e),
                            child: MouseRegion(
                              cursor: switch (s.scoreEditor.tool) {
                                ScoreTool.pan => SystemMouseCursors.grab,
                                ScoreTool.insertNote ||
                                ScoreTool.insertRest ||
                                ScoreTool.addToChord =>
                                  SystemMouseCursors.precise,
                                ScoreTool.select =>
                                  s.scoreEditor.dragActive
                                      ? SystemMouseCursors.resizeUpDown
                                      : SystemMouseCursors.basic,
                              },
                              child: canvas,
                            ),
                          )
                        : s.annotations.mode == ScoreInteractionMode.read
                        ? Listener(
                            behavior: HitTestBehavior.opaque,
                            onPointerDown: (e) => _showFollowMenu(s, e),
                            child: canvas,
                          )
                        : Listener(
                            behavior: HitTestBehavior.opaque,
                            onPointerDown: (e) => _showFollowMenu(s, e),
                            child: IgnorePointer(child: canvas),
                          ),
                  ),
                  followOverlay,
                ],
              ),
            ),
          );
          if (s.annotations.mode != ScoreInteractionMode.read) return viewer;
          return GestureDetector(
            key: const ValueKey('preview-double-tap'),
            onDoubleTapDown: (d) => _doubleTapAt = d.localPosition,
            onDoubleTap: () => _doubleTap(s, scene),
            child: viewer,
          );
        },
      );
      if (editing) {
        final inner = body;
        body = Focus(
          focusNode: _focus,
          onKeyEvent: (_, e) => _key(s, e),
          child: LayoutBuilder(
            builder: (context, box) => Row(
              children: [
                Expanded(
                  child: _withFloatingEditToolbar(context, s, scene, inner),
                ),
                // Narrow screens: the contextual bar and its Properties
                // sheet replace the side inspector.
                if (ResponsivePolicy.sideMusicInspector(form, box.maxWidth))
                  MusicInspector(events: s.selectedMusicEvents),
              ],
            ),
          ),
        );
      }
    }
    if (touchReading) {
      final inner = body;
      body = LayoutBuilder(
        builder: (context, box) => Stack(
          children: [
            Positioned.fill(child: inner),
            Positioned(
              top: 8,
              left: 8,
              child: ConstrainedBox(
                constraints: BoxConstraints(maxHeight: math.max(0, box.maxHeight - 16)),
                child: _ReadingControls(
                  children: [
                    if (r == null || pv.busy)
                      Padding(
                        padding: const EdgeInsets.all(4),
                        child: pv.busy
                            ? const SizedBox(
                                width: 40,
                                height: 40,
                                child: Padding(
                                  padding: EdgeInsets.all(10),
                                  child: CircularProgressIndicator(strokeWidth: 2.5),
                                ),
                              )
                            : const GenerateScoreButton(compact: true),
                      ),
                    if (scene != null) ...[
                      iconBtn(Icons.zoom_in, 'Zoom in', () => _zoom(1.25)),
                      iconBtn(Icons.zoom_out, 'Zoom out', () => _zoom(0.8)),
                      iconBtn(
                        Icons.width_full,
                        'Fit width',
                        () {
                          pv.setFit(PreviewFit.width);
                          _fit(s, scene, PreviewFit.width);
                        },
                        key: const ValueKey('preview-fit-width'),
                      ),
                      iconBtn(
                        Icons.fit_screen,
                        'Fit page',
                        () {
                          pv.setFit(PreviewFit.page);
                          _fit(s, scene, PreviewFit.page);
                        },
                        key: const ValueKey('preview-fit-page'),
                      ),
                    ],
                    ...menus,
                    iconBtn(
                      Icons.view_column_outlined,
                      'Score layout (measures per system and manual breaks)',
                      r == null ? null : () => showScoreLayoutPanel(context, s),
                    ),
                    iconBtn(
                      Icons.info_outline,
                      _showDiagnostics
                          ? 'Hide preview diagnostics'
                          : 'Show preview diagnostics',
                      r == null && pv.error == null
                          ? null
                          : () => setState(() => _showDiagnostics = !_showDiagnostics),
                    ),
                  ],
                ),
              ),
            ),
          ],
        ),
      );
    }
    return Column(
      children: [
        if (!touchReading) toolbar,
        // Touch layouts have their own floating annotation toolbar; an
        // annotation whose anchor was lost stays reachable here.
        if (touch && unresolved.isNotEmpty &&
            s.annotations.mode == ScoreInteractionMode.annotate)
          _Banner(
            key: const ValueKey('unresolved-anchors'),
            color: const Color(0xFFF3E8FF),
            text:
                '${unresolved.length} annotation${unresolved.length == 1 ? '' : 's'} lost '
                '${unresolved.length == 1 ? 'its' : 'their'} anchor after the score changed.',
            action: PopupMenuButton<String>(
              tooltip: 'Reassign an anchor',
              onSelected: (id) {
                s.annotations.select(id);
                s.annotations.startReassign();
              },
              itemBuilder: (_) => [
                for (final a in unresolved)
                  PopupMenuItem(
                    value: a.id,
                    child: Text('Reassign ${a.kind.name} annotation'),
                  ),
              ],
              child: const Padding(
                padding: EdgeInsets.symmetric(horizontal: 12, vertical: 8),
                child: Text('Reassign'),
              ),
            ),
          ),
        // Desktop: the mode selector and the grouped Edit / Annotate tools
        // in one row. Tablets float their toolbars over the score; phones
        // have a bottom toolbar (adaptive_toolbars.dart).
        ?desktopModeToolbar(
          context,
          s,
          onModeSelected: (mode) => _changeInteractionMode(s, mode),
          musicEditing: s.canEditMusic && r != null,
          unresolved: unresolved,
        ),
        if (s.canEditMusic &&
            s.annotations.mode == ScoreInteractionMode.edit &&
            s.correctionMessage != null &&
            r != null)
          _Banner(
            key: const ValueKey('edit-message'),
            color: const Color(0xFFF5F5F5),
            text: s.correctionMessage!,
          ),
        ...banners,
        Expanded(
          child: ClipRect(
            child: Container(
              color: NavaColors.canvas(theme.brightness),
              child: body,
            ),
          ),
        ),
      ],
    );
  }
}

/// The floating reading controls of the digital score on touch layouts:
/// a vertical rounded column that scrolls when the pane is short.
class _ReadingControls extends StatelessWidget {
  const _ReadingControls({required this.children});
  final List<Widget> children;

  @override
  Widget build(BuildContext context) => FloatingBar(
    key: const ValueKey('preview-reading-controls'),
    padding: const EdgeInsets.all(2),
    radius: NavaRadii.lg,
    child: SingleChildScrollView(
      child: Column(mainAxisSize: MainAxisSize.min, children: children),
    ),
  );
}

/// One ghost note: proposed (drag) or to be inserted (insert tools).
class _Ghost {
  const _Ghost(
    this.slot,
    this.x,
    this.position,
    this.label, {
    this.valid = true,
    this.rest = false,
  });
  final StaffSlot slot;
  final double x;
  final int position;
  final String label;
  final bool valid;
  final bool rest;
}

/// Editing marks drawn over the rendered score (never exported).
class _EditOverlay {
  const _EditOverlay({this.marks = const [], this.ghosts = const []});
  final List<(Rect, Color)> marks;
  final List<_Ghost> ghosts;
}

_EditOverlay _editOverlay(AppState s, SvgScene scene) {
  final pv = s.preview;
  final r = pv.result;
  final ed = s.scoreEditor;
  if (r == null) return const _EditOverlay();
  final marks = <(Rect, Color)>[];
  final byId = {for (final e in s.musicEvents) e.id: e};
  if (ed.showEditColors) {
    for (final x in r.score.entries) {
      if (x.renderedPage != pv.page ||
          x.box == null ||
          x.sourcePageIndex != s.currentPage) {
        continue;
      }
      final ev = byId[x.sourceSymbolId];
      if (ev == null) continue;
      final color = ev.provenance == EventProvenance.inserted
          ? const Color(0xFF2E7D32)
          : ev.provenance == EventProvenance.corrected
          ? const Color(0xFF1565C0)
          : ev.unresolved
          ? const Color(0xFFC62828)
          : null;
      if (color != null) {
        marks.add((
          Rect.fromLTWH(x.box!.x, x.box!.y, x.box!.width, x.box!.height),
          color,
        ));
      }
    }
  }
  final ghosts = <_Ghost>[];
  final p = ed.proposal;
  if (p != null && ed.dragActive) {
    for (final id in p.ids) {
      final pos = p.positions[id];
      if (pos == null) continue;
      for (final x in r.score.bySourceSymbol(s.currentPage, id)) {
        if (x.renderedPage != pv.page || x.box == null) continue;
        final slot = s.slotOfEntry(x);
        if (slot == null) continue;
        ghosts.add(
          _Ghost(
            slot,
            x.box!.x + x.box!.width / 2,
            pos,
            p.names[id] ?? '',
            valid: p.valid,
          ),
        );
      }
    }
  }
  final g = ed.ghostSlot;
  if (g != null && ed.tool.inserts && g.renderedPage == pv.page) {
    final rest = ed.tool == ScoreTool.insertRest;
    final ev = s.musicEvents
        .where(
          (e) => e.staffIndex == g.staffIndex && e.measureId == g.measureId,
        )
        .firstOrNull;
    final name = rest
        ? 'Rest'
        : pitchNameAt(ev?.clef, ed.ghostPosition) ??
              'Clef unknown: choose the pitch after inserting';
    ghosts.add(
      _Ghost(g, ed.ghostX, rest ? 4 : ed.ghostPosition, name, rest: rest),
    );
  }
  return _EditOverlay(marks: marks, ghosts: ghosts);
}

class _FollowCursorPainter extends CustomPainter {
  _FollowCursorPainter(this.metronome, this.page, this.boxes)
    : super(repaint: metronome);
  final MetronomeController metronome;
  final int page;
  final Map<String, score_model.RenderBox> boxes;

  @override
  void paint(Canvas canvas, Size size) {
    final cursor = metronome.followCursor;
    if (cursor == null || cursor.page != page) return;
    final color = Color(metronome.cursorColorValue);
    final opacity = metronome.highlightOpacity;
    switch (metronome.cursorStyle) {
      case CursorStyle.verticalBar:
        // One continuous bar over every staff of the system (the measure's
        // region joins all its staves), from above the top staff to below
        // the bottom one.
        final reach = cursor.staffSpace > 0 ? 1.5 * cursor.staffSpace : 12.0;
        final top = cursor.top - reach, bottom = cursor.bottom + reach;
        final w = metronome.barThickness;
        if (opacity > 0) {
          canvas.drawRect(
            Rect.fromLTRB(cursor.x - 3 * w, top, cursor.x + 3 * w, bottom),
            Paint()..color = color.withValues(alpha: opacity),
          );
        }
        canvas.drawLine(
          Offset(cursor.x, top),
          Offset(cursor.x, bottom),
          Paint()
            ..color = color
            ..strokeWidth = w
            ..strokeCap = StrokeCap.round,
        );
      case CursorStyle.noteCircle:
        // A circle around every note and rest sounding now, on every staff,
        // each at its own rendered position; notes that just started get a
        // stronger outline. Future notes are never in the active set.
        final onsets = cursor.onsetIds.toSet();
        final fill = Paint()..color = color.withValues(alpha: opacity);
        for (final id in cursor.activeIds) {
          final box = boxes[id];
          if (box == null) continue;
          final center = Offset(box.x + box.width / 2, box.y + box.height / 2);
          final radius =
              math.max(box.width, box.height) /
                  2 *
                  1.35 *
                  metronome.circleScale +
              2;
          if (opacity > 0) canvas.drawCircle(center, radius, fill);
          canvas.drawCircle(
            center,
            radius,
            Paint()
              ..color = color.withValues(alpha: onsets.contains(id) ? 1 : .7)
              ..style = PaintingStyle.stroke
              ..strokeWidth = onsets.contains(id) ? 2.5 : 1.5,
          );
        }
    }
  }

  @override
  bool shouldRepaint(covariant _FollowCursorPainter oldDelegate) =>
      oldDelegate.metronome != metronome ||
      oldDelegate.page != page ||
      oldDelegate.boxes != boxes;
}

class _ScorePainter extends CustomPainter {
  _ScorePainter(
    this.scene,
    this.highlights,
    this.color, {
    this.overlay = const _EditOverlay(),
    this.rect,
    this.neutral = false,
  });
  final SvgScene scene;
  final List<RenderMapEntry> highlights;
  final Color color;
  final _EditOverlay overlay;
  final Rect? rect;

  /// Recognition colours drawn in ink (performance feedback shown).
  final bool neutral;

  @override
  void paint(Canvas canvas, Size size) {
    paintSvgScene(canvas, scene, neutralColors: neutral);
    for (final (b, c) in overlay.marks) {
      canvas.drawRect(
        b.inflate(1.5),
        Paint()
          ..color = c
          ..style = PaintingStyle.stroke
          ..strokeWidth = 1,
      );
    }
    for (final g in overlay.ghosts) {
      final hs = g.slot.halfSpace;
      final c = g.valid ? const Color(0xCC1565C0) : const Color(0xCCC62828);
      final y = g.slot.yForPosition(g.position);
      if (!g.rest) {
        final ledger = Paint()
          ..color = c
          ..strokeWidth = hs * 0.18;
        for (final lp in ledgerPositions(g.position)) {
          final ly = g.slot.yForPosition(lp);
          canvas.drawLine(
            Offset(g.x - hs * 2, ly),
            Offset(g.x + hs * 2, ly),
            ledger,
          );
        }
        canvas.save();
        canvas.translate(g.x, y);
        canvas.rotate(-0.35);
        canvas.drawOval(
          Rect.fromCenter(
            center: Offset.zero,
            width: hs * 2.6,
            height: hs * 1.8,
          ),
          Paint()..color = c,
        );
        canvas.restore();
      } else {
        canvas.drawRect(
          Rect.fromCenter(
            center: Offset(g.x, y),
            width: hs * 1.4,
            height: hs * 3,
          ),
          Paint()..color = c,
        );
      }
      final tp = TextPainter(
        text: TextSpan(
          text: g.label,
          style: TextStyle(
            fontSize: hs * 2.4,
            color: c,
            fontWeight: FontWeight.bold,
          ),
        ),
        textDirection: TextDirection.ltr,
      )..layout();
      tp.paint(canvas, Offset(g.x + hs * 2.2, y - hs * 4));
      tp.dispose();
    }
    if (rect != null) {
      canvas.drawRect(rect!, Paint()..color = color.withValues(alpha: 0.08));
      canvas.drawRect(
        rect!,
        Paint()
          ..color = color
          ..style = PaintingStyle.stroke
          ..strokeWidth = 1,
      );
    }
    final fill = Paint()..color = color.withValues(alpha: 0.18);
    final stroke = Paint()
      ..color = color
      ..style = PaintingStyle.stroke
      ..strokeWidth = 1.2;
    for (final e in highlights) {
      final b = e.box;
      if (b == null) continue;
      final r = Rect.fromLTWH(b.x - 2, b.y - 2, b.width + 4, b.height + 4);
      canvas.drawRect(r, fill);
      canvas.drawRect(r, stroke);
    }
  }

  @override
  bool shouldRepaint(_ScorePainter old) =>
      old.scene != scene ||
      old.neutral != neutral ||
      old.color != color ||
      old.highlights.length != highlights.length ||
      old.rect != rect ||
      old.overlay.marks.length != overlay.marks.length ||
      overlay.ghosts.isNotEmpty ||
      old.overlay.ghosts.isNotEmpty ||
      !Iterable.generate(highlights.length)
          .every((i) => identical(old.highlights[i], highlights[i]));
}

class _Banner extends StatelessWidget {
  const _Banner({
    super.key,
    required this.color,
    required this.text,
    this.action,
  });
  final Color color;
  final String text;
  final Widget? action;

  @override
  Widget build(BuildContext context) => Container(
    color: color,
    padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 4),
    child: Row(
      children: [
        const Icon(Icons.warning_amber, size: 16, color: Color(0xFFE65100)),
        const SizedBox(width: 6),
        Expanded(
          child: Text(
            text,
            style: Theme.of(context).textTheme.bodySmall
                ?.copyWith(color: Colors.black87),
          ),
        ),
        ?action,
      ],
    ),
  );
}

class _Diagnostics extends StatelessWidget {
  const _Diagnostics({
    required this.diagnostics,
    required this.error,
    required this.onOmission,
  });
  final PreviewDiagnostics? diagnostics;
  final String? error;
  final void Function(PreviewOmission) onOmission;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final d = diagnostics;
    final warnings = d?.warnings ?? const <String>[];
    return ConstrainedBox(
      key: const ValueKey('preview-diagnostics-panel'),
      constraints: const BoxConstraints(maxHeight: 320),
      child: Container(
        width: double.infinity,
        color: theme.colorScheme.surfaceContainerLow,
        child: ListView(
          padding: const EdgeInsets.all(8),
          shrinkWrap: true,
          children: [
            if (error != null)
              Text(
                'Error: $error',
                style: TextStyle(color: theme.colorScheme.error),
              ),
            for (final l in d?.lines ?? const <String>[])
              Text(l, style: theme.textTheme.bodySmall),
            // Omission reasons, grouped; each entry selects its source symbol.
            for (final g
                in (d?.omissions ??
                        const <OmissionCategory, List<PreviewOmission>>{})
                    .entries)
              ExpansionTile(
                key: ValueKey('preview-omissions-${g.key.name}'),
                dense: true,
                tilePadding: EdgeInsets.zero,
                title: Text(
                  '${g.key.label}: ${g.value.length} omitted',
                  style: theme.textTheme.labelMedium,
                ),
                children: [
                  for (final o in g.value.take(200))
                    InkWell(
                      onTap: () => onOmission(o),
                      child: Padding(
                        padding: const EdgeInsets.symmetric(vertical: 1),
                        child: Text(
                          '${omissionSourceSymbol(o).isEmpty ? o.id : omissionSourceSymbol(o)} · page ${o.pageIndex + 1}'
                          ' · staff ${o.staffIndex + 1} · ${o.measureId.isEmpty ? 'no measure' : o.measureId}'
                          ' — ${o.reason}',
                          style: theme.textTheme.bodySmall,
                        ),
                      ),
                    ),
                  if (g.value.length > 200)
                    Text(
                      '… ${g.value.length - 200} more',
                      style: theme.textTheme.bodySmall,
                    ),
                ],
              ),
            if (warnings.isNotEmpty) ...[
              const SizedBox(height: 4),
              Text(
                '${warnings.length} warning(s)',
                style: theme.textTheme.labelMedium,
              ),
              for (final w in warnings.take(100))
                Text(
                  '⚠ $w',
                  style: theme.textTheme.bodySmall?.copyWith(
                    color: const Color(0xFFE65100),
                  ),
                ),
              if (warnings.length > 100)
                Text(
                  '… ${warnings.length - 100} more',
                  style: theme.textTheme.bodySmall,
                ),
            ],
          ],
        ),
      ),
    );
  }
}

class _Centered extends StatelessWidget {
  const _Centered({
    required this.icon,
    required this.title,
    this.detail,
    this.error = false,
  });
  final IconData icon;
  final String title;
  final String? detail;
  final bool error;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    return Center(
      child: Padding(
        padding: const EdgeInsets.all(24),
        child: Column(
          mainAxisSize: MainAxisSize.min,
          children: [
            Icon(
              icon,
              size: 40,
              color: error
                  ? theme.colorScheme.error
                  : theme.colorScheme.outline,
            ),
            const SizedBox(height: 8),
            Text(
              title,
              style: theme.textTheme.titleMedium,
              textAlign: TextAlign.center,
            ),
            if (detail != null) ...[
              const SizedBox(height: 6),
              Text(
                detail!,
                style: theme.textTheme.bodySmall,
                textAlign: TextAlign.center,
              ),
            ],
          ],
        ),
      ),
    );
  }
}
