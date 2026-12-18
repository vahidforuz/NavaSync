// The Read / Edit / Annotate selector is the same everywhere: one icon,
// label and colour per mode, and a size that does not depend on the mode.

import 'package:flutter_test/flutter_test.dart';
import 'package:navasync_app/src/state/annotations.dart';
import 'package:navasync_app/src/ui/mode_selector.dart';
import 'package:navasync_app/src/ui/responsive/form_factor.dart';
import 'package:navasync_app/src/ui/responsive/touch_workspace.dart';

void main() {
  test('desktop and touch selectors share icons, labels and colours', () {
    final touch = {
      ScoreInteractionMode.read: WorkspaceMode.read,
      ScoreInteractionMode.edit: WorkspaceMode.edit,
      ScoreInteractionMode.annotate: WorkspaceMode.annotate,
    };
    expect(ScoreModes.all.map((o) => o.label), ['Read', 'Edit', 'Annotate']);
    for (final o in ScoreModes.all) {
      final m = touch[o.value]!;
      expect(m.icon, o.icon, reason: o.label);
      expect(m.label, o.label);
      expect(m.accent, same(o.accent));
    }
  });

  test('the segmented selector has one width whatever the mode', () {
    // The width is a function of the number of modes only.
    expect(ModeSelector.segmentedWidth(3), 3 * ModeSelector.segmentWidth + 8);
  });
}
