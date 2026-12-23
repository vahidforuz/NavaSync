// Step 16.6: interaction state of the digital score editor — tools, insert
// settings, selection rules and the direct-drag state machine. Pure Dart (no
// widgets): the pane feeds it pointer positions in SVG page units and turns
// its results into engine requests. Nothing here changes music: a drag only
// proposes a displacement; the engine validates and applies it on commit.

import 'package:flutter/foundation.dart';

import '../models/music_edit.dart';
import '../models/score_layout.dart';

/// Editing tools of the digital score.
enum ScoreTool {
  select('Select'),
  pan('Pan'),
  insertNote('Insert note'),
  insertRest('Insert rest'),
  /// Step 17: click a staff position to add a note to the selected note's chord.
  addToChord('Add note to chord');

  bool get inserts => this == insertNote || this == insertRest || this == addToChord;

  const ScoreTool(this.label);
  final String label;
}

/// States of a direct drag (16.6.5).
enum DragPhase { idle, hover, selected, dragInitiated, dragging, valid, invalid, committing, cancelled }

/// Pointer travel (logical pixels) before a press on a note becomes a drag.
const double kDragThreshold = 4;

/// Selection rules over the events in reading order.
abstract final class ScoreSelection {
  /// Click on [id]: plain → only it; [toggle] (Ctrl) → added or removed;
  /// [range] (Shift) → every event from [anchor] to [id] in [ordered].
  static Set<String> click(Set<String> current, String id, List<String> ordered,
      {bool toggle = false, bool range = false, String? anchor}) {
    if (range && anchor != null) {
      final a = ordered.indexOf(anchor), b = ordered.indexOf(id);
      if (a >= 0 && b >= 0) {
        final lo = a < b ? a : b, hi = a < b ? b : a;
        return {...(toggle ? current : const <String>{}), ...ordered.sublist(lo, hi + 1)};
      }
    }
    if (toggle) {
      final next = {...current};
      if (!next.remove(id)) next.add(id);
      return next;
    }
    return {id};
  }

  /// Rectangle selection: [hits] replace the selection, or are added to it.
  static Set<String> rectangle(Set<String> current, Iterable<String> hits, {bool additive = false}) =>
      {...(additive ? current : const <String>{}), ...hits};

  /// Keeps the selected events that still exist after a regeneration.
  static Set<String> retain(Set<String> current, Iterable<String> existing) {
    final e = existing.toSet();
    return {for (final id in current) if (e.contains(id)) id};
  }
}

/// A drag proposal: the dragged events, the shared diatonic displacement
/// and, per event, the proposed staff position and pitch name.
class DragProposal {
  const DragProposal(this.ids, this.steps, this.positions, this.names, this.valid, this.reason);
  final List<String> ids;
  final int steps;
  final Map<String, int> positions;
  final Map<String, String> names;
  final bool valid;
  final String? reason;
}

sealed class ScoreHistoryEntry {
  const ScoreHistoryEntry();
}

class MusicHistoryEntry extends ScoreHistoryEntry {
  const MusicHistoryEntry(this.label, {required this.page, this.pageUid});
  final String label;
  final int page;

  /// Stable id of the page (blank score creation: pages can be inserted,
  /// moved and deleted; the edit follows its page). Null: use [page].
  final int? pageUid;
}

/// Blank score creation: one page operation (add, duplicate, delete, move),
/// undone and redone by the engine's page history.
class PageHistoryEntry extends ScoreHistoryEntry {
  const PageHistoryEntry(this.label);
  final String label;
}

class LayoutHistoryEntry extends ScoreHistoryEntry {
  const LayoutHistoryEntry(this.before, this.after, this.label);
  final ScoreLayoutConfig before, after;
  final String label;
}

class ScoreHistory {
  final List<ScoreHistoryEntry> _undo = [], _redo = [];
  ScoreHistoryEntry? get nextUndo => _undo.isEmpty ? null : _undo.last;
  ScoreHistoryEntry? get nextRedo => _redo.isEmpty ? null : _redo.last;
  void push(ScoreHistoryEntry entry) { _undo.add(entry); _redo.clear(); }
  ScoreHistoryEntry? undo() {
    if (_undo.isEmpty) return null;
    final entry = _undo.removeLast();
    _redo.add(entry);
    return entry;
  }
  ScoreHistoryEntry? redo() {
    if (_redo.isEmpty) return null;
    final entry = _redo.removeLast();
    _undo.add(entry);
    return entry;
  }
  void clear() { _undo.clear(); _redo.clear(); }

  /// Rewrites every entry (page operations move page-keyed layouts).
  void mapEntries(ScoreHistoryEntry Function(ScoreHistoryEntry e) f) {
    for (final list in [_undo, _redo]) {
      for (var i = 0; i < list.length; i++) {
        list[i] = f(list[i]);
      }
    }
  }
}

/// Interaction state of the editor.
class ScoreEditController extends ChangeNotifier {
  final ScoreHistory history = ScoreHistory();
  String? layoutMeasure;
  MusicClipboard? clipboard;
  PasteMode pasteMode = PasteMode.insert;
  bool placingPaste = false;
  StaffSlot? pasteSlot;
  double pasteX = 0;
  String? pasteProblem;
  ({String step, int octave, int alter})? pasteAtPitch;

  bool get canPaste => clipboard != null && !clipboard!.isEmpty;

  void setClipboard(MusicClipboard value, {bool append = false}) {
    clipboard = append && clipboard != null ? clipboard!.merge(value) : value;
    notifyListeners();
  }

  void setPasteMode(PasteMode value) {
    pasteMode = value;
    notifyListeners();
  }

  bool startPastePlacement({({String step, int octave, int alter})? atPitch}) {
    if (!canPaste) return false;
    placingPaste = true;
    pasteAtPitch = atPitch;
    pasteSlot = null;
    pasteProblem = null;
    cancelDrag();
    notifyListeners();
    return true;
  }

  void movePasteIndicator(StaffSlot? slot, double x, {String? problem}) {
    pasteSlot = slot;
    pasteX = x;
    pasteProblem = slot == null ? 'Point at a staff of the digital score.' : problem;
    notifyListeners();
  }

  void cancelPaste() {
    if (!placingPaste) return;
    placingPaste = false;
    pasteSlot = null;
    pasteProblem = null;
    pasteAtPitch = null;
    notifyListeners();
  }

  void setLayoutMeasure(String? value) {
    if (layoutMeasure == value) return;
    layoutMeasure = value;
    notifyListeners();
  }
  ScoreTool tool = ScoreTool.select;
  String durationType = 'quarter';
  int dots = 0;
  AccidentalChoice accidental = AccidentalChoice.context;
  bool fullMeasureRest = false;

  /// Accidental policy of diatonic moves: false = use key and measure.
  bool keepAccidentalOnMove = false;

  /// Shows provenance colours; off = clean black-and-white score.
  bool showEditColors = true;

  /// Step 17: the voice new notes and rests are written in, and the voice
  /// of "Select Voice"; null = All Voices (automatic voice).
  int? voice;

  /// Step 17: colour notes by voice (an editing aid; exports stay black).
  bool showVoiceColors = false;

  void setVoice(int? v) {
    if (voice == v) return;
    voice = v;
    notifyListeners();
  }

  void setShowVoiceColors(bool v) {
    if (showVoiceColors == v) return;
    showVoiceColors = v;
    notifyListeners();
  }

  /// Last clicked event (Shift-range anchor).
  String? anchor;
  String? hovered;

  DragPhase phase = DragPhase.idle;
  DragProposal? proposal;
  List<EditableEvent> _dragged = const [];
  double _startY = 0, _startPixelsX = 0, _startPixelsY = 0;
  double _halfSpace = 0;

  /// Ghost of the Insert Note / Insert Rest tools: staff slot and position.
  StaffSlot? ghostSlot;
  int ghostPosition = 4;
  double ghostX = 0;

  void setTool(ScoreTool t) {
    if (tool == t) return;
    tool = t;
    ghostSlot = null;
    cancelDrag();
    notifyListeners();
  }

  void setDuration(String type) {
    durationType = type;
    notifyListeners();
  }

  void setDots(int d) {
    dots = d.clamp(0, 3);
    notifyListeners();
  }

  void setAccidental(AccidentalChoice a) {
    accidental = a;
    notifyListeners();
  }

  void setFullMeasureRest(bool v) {
    fullMeasureRest = v;
    notifyListeners();
  }

  void setKeepAccidentalOnMove(bool v) {
    keepAccidentalOnMove = v;
    notifyListeners();
  }

  void setShowEditColors(bool v) {
    showEditColors = v;
    notifyListeners();
  }

  void setHover(String? id) {
    if (hovered == id) return;
    hovered = id;
    if (phase == DragPhase.idle || phase == DragPhase.hover) phase = id == null ? DragPhase.idle : DragPhase.hover;
    notifyListeners();
  }

  /// Insert tools: the ghost follows the pointer, snapped to the staff.
  void moveGhost(StaffSlot? slot, double x, double y) {
    ghostSlot = slot;
    ghostX = x;
    ghostPosition = slot == null ? 4 : clampPosition(slot.positionAt(y));
    notifyListeners();
  }

  // --- direct drag -------------------------------------------------------------

  bool get dragActive =>
      phase == DragPhase.dragInitiated ||
      phase == DragPhase.dragging ||
      phase == DragPhase.valid ||
      phase == DragPhase.invalid;

  /// Press on a selected note: arms a drag of [events] (all notes) at SVG
  /// ordinate [y] (screen point [pixels] for the threshold).
  void pressNote(List<EditableEvent> events, double y, double pixelsX, double pixelsY, double halfSpace) {
    _dragged = [for (final e in events) if (e.isNote) e];
    _startY = y;
    _startPixelsX = pixelsX;
    _startPixelsY = pixelsY;
    _halfSpace = halfSpace;
    proposal = null;
    phase = _dragged.isEmpty ? DragPhase.selected : DragPhase.dragInitiated;
    notifyListeners();
  }

  /// Pointer moved: starts the drag after the threshold, then proposes the
  /// snapped displacement. Vertical only: x is ignored for the music.
  void movePointer(double y, double pixelsX, double pixelsY) {
    if (!dragActive) return;
    if (phase == DragPhase.dragInitiated) {
      final dx = pixelsX - _startPixelsX, dy = pixelsY - _startPixelsY;
      if (dx * dx + dy * dy < kDragThreshold * kDragThreshold) return;
      phase = DragPhase.dragging;
    }
    final steps = dragSteps(y - _startY, _halfSpace);
    proposal = propose(_dragged, steps);
    phase = proposal!.valid ? DragPhase.valid : DragPhase.invalid;
    notifyListeners();
  }

  /// The shared displacement for every dragged note, each with its own clef.
  static DragProposal propose(List<EditableEvent> events, int steps) {
    final positions = <String, int>{}, names = <String, String>{};
    String? reason;
    for (final e in events) {
      final p = e.position;
      if (p == null || e.clef == null || clefBottomLine(e.clef) == null) {
        reason ??= 'The clef of ${e.id} is unknown: use the pitch editor.';
        continue;
      }
      final np = p + steps;
      if (np < kMinEditPosition || np > kMaxEditPosition) reason ??= '${e.id} would leave the editable staff range.';
      positions[e.id] = np;
      names[e.id] = pitchNameAt(e.clef, np) ?? '?';
    }
    if (events.isEmpty) reason = 'Only notes can be dragged.';
    return DragProposal([for (final e in events) e.id], steps, positions, names, reason == null, reason);
  }

  /// Pointer released: the committed proposal (null when nothing to do: a
  /// click, no movement, or an invalid position — then nothing changes).
  DragProposal? release() {
    final p = proposal;
    final wasDrag = phase == DragPhase.valid || phase == DragPhase.invalid || phase == DragPhase.dragging;
    if (wasDrag && p != null && p.valid && p.steps != 0) {
      phase = DragPhase.committing;
      notifyListeners();
      return p;
    }
    phase = wasDrag ? DragPhase.cancelled : DragPhase.selected;
    proposal = null;
    _dragged = const [];
    notifyListeners();
    return null;
  }

  /// Commit finished (accepted or refused by the engine).
  void committed() {
    phase = DragPhase.selected;
    proposal = null;
    _dragged = const [];
    notifyListeners();
  }

  /// Escape or pointer cancel: nothing changes, no history entry.
  void cancelDrag() {
    if (phase == DragPhase.idle) return;
    final active = dragActive;
    phase = active ? DragPhase.cancelled : DragPhase.idle;
    proposal = null;
    _dragged = const [];
    notifyListeners();
  }
}
