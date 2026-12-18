// Pure tests of the responsive layout rules (no widgets are pumped).

import 'package:flutter/widgets.dart' show Size;
import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/state/annotations.dart';
import 'package:navasync_app/src/state/preview_controller.dart';
import 'package:navasync_app/src/ui/responsive/form_factor.dart';

void main() {
  group('form factor', () {
    test('the checklist viewports map to the intended layouts', () {
      final cases = {
        Size(360, 800): FormFactor.mobile,
        Size(390, 844): FormFactor.mobile,
        Size(844, 390): FormFactor.mobile, // landscape phone
        Size(800, 360): FormFactor.mobile,
        Size(600, 960): FormFactor.tablet,
        Size(768, 1024): FormFactor.tablet,
        Size(1024, 768): FormFactor.tablet,
        Size(1180, 820): FormFactor.tablet,
        Size(1280, 800): FormFactor.desktop,
        Size(1920, 1080): FormFactor.desktop,
      };
      cases.forEach((size, form) {
        expect(FormFactor.of(size), form, reason: '$size');
      });
    });

    test('breakpoint edges', () {
      expect(FormFactor.of(const Size(599.9, 900)), FormFactor.mobile);
      expect(FormFactor.of(const Size(600, 900)), FormFactor.tablet);
      expect(FormFactor.of(const Size(1199.9, 900)), FormFactor.tablet);
      expect(FormFactor.of(const Size(1200, 900)), FormFactor.desktop);
      // A short but wide desktop window stays a desktop.
      expect(FormFactor.of(const Size(1400, 400)), FormFactor.desktop);
      // A short window wider than a phone is a tablet.
      expect(FormFactor.of(const Size(1000, 460)), FormFactor.tablet);
    });

    test('touch targets', () {
      expect(FormFactor.mobile.touchFirst, isTrue);
      expect(FormFactor.tablet.touchFirst, isTrue);
      expect(FormFactor.desktop.touchFirst, isFalse);
      expect(FormFactor.mobile.minTarget, greaterThanOrEqualTo(48));
      expect(FormFactor.tablet.minTarget, greaterThanOrEqualTo(48));
    });
  });

  group('side panels', () {
    test('kept as they are when the score has room', () {
      final f = ResponsivePolicy.fitSidePanels(
        available: 1920,
        left: 260,
        right: 320,
        leftVisible: true,
        rightVisible: true,
      );
      expect(f.left, 260);
      expect(f.right, 320);
    });

    test('shrink so the score keeps its share', () {
      const available = 1200.0;
      final f = ResponsivePolicy.fitSidePanels(
        available: available,
        left: 500,
        right: 600,
        leftVisible: true,
        rightVisible: true,
      );
      final score = available - f.left - f.right;
      expect(score, greaterThanOrEqualTo(available * 0.45 - 1e-9));
      expect(f.left, greaterThanOrEqualTo(ResponsivePolicy.minLeft));
      expect(f.right, greaterThanOrEqualTo(ResponsivePolicy.minRight));
      expect(f.left, lessThan(500));
      expect(f.right, lessThan(600));
    });

    test('hidden panels take no width; minimums drop the right one first', () {
      final hidden = ResponsivePolicy.fitSidePanels(
        available: 1300,
        left: 260,
        right: 320,
        leftVisible: false,
        rightVisible: true,
      );
      expect(hidden.left, 0);
      expect(hidden.right, 320);
      final tight = ResponsivePolicy.fitSidePanels(
        available: 600,
        left: 260,
        right: 320,
        leftVisible: true,
        rightVisible: true,
      );
      expect(tight.right, 0);
      expect(tight.left, ResponsivePolicy.minLeft);
      final none = ResponsivePolicy.fitSidePanels(
        available: 400,
        left: 260,
        right: 320,
        leftVisible: true,
        rightVisible: true,
      );
      expect(none.left + none.right, 0);
    });
  });

  test('bottom panel: on demand, during recognition, never in full screen', () {
    bool show(bool v, bool r, bool f) => ResponsivePolicy.showBottomPanel(
      visible: v,
      running: r,
      focusMode: f,
    );
    expect(show(false, false, false), isFalse);
    expect(show(true, false, false), isTrue);
    expect(show(false, true, false), isTrue);
    expect(show(true, true, true), isFalse);
  });

  test('Edit switches to the digital score when there is one', () {
    ScoreMode? view(ScoreInteractionMode m, ScoreMode cur, bool has) =>
        ResponsivePolicy.viewForInteraction(
          m,
          current: cur,
          hasDigitalScore: has,
        );
    expect(
      view(ScoreInteractionMode.edit, ScoreMode.recognition, true),
      ScoreMode.digital,
    );
    expect(view(ScoreInteractionMode.edit, ScoreMode.digital, true), isNull);
    expect(
      view(ScoreInteractionMode.edit, ScoreMode.original, false),
      isNull,
    );
    expect(
      view(ScoreInteractionMode.annotate, ScoreMode.original, true),
      isNull,
    );
    expect(view(ScoreInteractionMode.read, ScoreMode.original, true), isNull);
  });

  test('Undo/Redo act on the history of the current mode', () {
    UndoTarget t(ScoreInteractionMode m, bool c) =>
        ResponsivePolicy.undoTarget(mode: m, correcting: c);
    expect(t(ScoreInteractionMode.annotate, true), UndoTarget.annotations);
    expect(t(ScoreInteractionMode.read, true), UndoTarget.recognition);
    expect(t(ScoreInteractionMode.edit, false), UndoTarget.music);
    expect(t(ScoreInteractionMode.read, false), UndoTarget.none);
  });

  test('side music inspector only where there is room', () {
    expect(ResponsivePolicy.sideMusicInspector(FormFactor.desktop, 500), isTrue);
    expect(ResponsivePolicy.sideMusicInspector(FormFactor.tablet, 1000), isTrue);
    expect(ResponsivePolicy.sideMusicInspector(FormFactor.tablet, 760), isFalse);
    expect(ResponsivePolicy.sideMusicInspector(FormFactor.mobile, 1000), isFalse);
  });
}
