// Step 16.9: inserting, deleting and restructuring staff lines of the digital
// score: the Insert Staff Line dialog, the staff line context menu (right
// click on a staff, or the toolbar's Staff Line menu on touch screens) and
// confirmations. Every command is one engine request (one undo step).

import 'package:flutter/material.dart';

import '../state/app_state.dart';

/// The Insert Staff Line dialog. [position] preselects where the lines go;
/// without one: below the selected staff line, else at the end.
Future<void> showInsertStaffLineDialog(BuildContext context, AppState s, {StaffLinePosition? position}) async {
  final selected = s.selectedStaffLine;
  var where = position ?? (selected != null ? StaffLinePosition.below : StaffLinePosition.end);
  if (where.needsAnchor && selected == null) where = StaffLinePosition.end;

  StaffLineSettings defaultsFor(StaffLinePosition p) {
    final page = s.staffLinePage(p);
    final lines = page == null ? const <StaffLineSystem>[] : s.staffLinesOf(page);
    return StaffLineSettings.at(lines, p, anchor: p.needsAnchor ? selected?.line : null);
  }

  var settings = defaultsFor(where);
  final count = TextEditingController(text: '${settings.count}');
  final measures = TextEditingController(text: '${settings.measures}');
  String? problem;
  final result = await showDialog<(StaffLinePosition, StaffLineSettings)>(
    context: context,
    builder: (c) => StatefulBuilder(
      builder: (c, set) {
        final theme = Theme.of(c);
        final inherited = settings.inherited;
        String note(bool same) => same ? ' (as before)' : '';
        Widget row(String label, Widget child) => Padding(
              padding: const EdgeInsets.symmetric(vertical: 4),
              child: Wrap(
                crossAxisAlignment: WrapCrossAlignment.center,
                spacing: 12,
                runSpacing: 4,
                children: [SizedBox(width: 150, child: Text(label)), child],
              ),
            );
        int? parse(TextEditingController t) => int.tryParse(t.text.trim());
        void read() {
          settings = settings.copyWith(
            count: parse(count) ?? 0,
            measures: parse(measures) ?? 0,
          );
          problem = settings.validate();
        }

        return AlertDialog(
          key: const ValueKey('insert-staff-line-dialog'),
          title: const Text('Insert Staff Line'),
          scrollable: true,
          content: ConstrainedBox(
            constraints: const BoxConstraints(maxWidth: 480),
            child: Column(mainAxisSize: MainAxisSize.min, crossAxisAlignment: CrossAxisAlignment.start, children: [
              row(
                'Position',
                DropdownButton<StaffLinePosition>(
                  key: const ValueKey('staff-line-position'),
                  value: where,
                  isDense: true,
                  items: [
                    for (final p in StaffLinePosition.values)
                      DropdownMenuItem(
                        value: p,
                        enabled: !p.needsAnchor || selected != null,
                        child: Text(p.label),
                      ),
                  ],
                  onChanged: (p) {
                    if (p == null || (p.needsAnchor && selected == null)) return;
                    set(() {
                      where = p;
                      final keepCount = parse(count) ?? 1;
                      settings = defaultsFor(p).copyWith(count: keepCount);
                      measures.text = '${settings.measures}';
                      problem = null;
                    });
                  },
                ),
              ),
              if (where.needsAnchor && selected != null)
                Padding(
                  padding: const EdgeInsets.only(left: 162, bottom: 4),
                  child: Text(selected.line.label, style: theme.textTheme.bodySmall),
                ),
              row(
                'Number of staff lines',
                SizedBox(
                  width: 80,
                  child: TextField(
                    key: const ValueKey('staff-line-count'),
                    controller: count,
                    keyboardType: TextInputType.number,
                    decoration: const InputDecoration(isDense: true),
                    onChanged: (_) => set(read),
                  ),
                ),
              ),
              row(
                'Measures per line',
                SizedBox(
                  width: 80,
                  child: TextField(
                    key: const ValueKey('staff-line-measures'),
                    controller: measures,
                    keyboardType: TextInputType.number,
                    decoration: const InputDecoration(isDense: true),
                    onChanged: (_) => set(read),
                  ),
                ),
              ),
              row(
                'Staves per line',
                DropdownButton<int>(
                  key: const ValueKey('staff-line-staves'),
                  value: settings.staves,
                  isDense: true,
                  items: [
                    for (var n = 1; n <= kMaxStaffLineStaves; n++)
                      DropdownMenuItem(value: n, child: Text(n == 2 ? '2 (e.g. piano)' : '$n')),
                  ],
                  onChanged: (n) => set(() => settings = settings.copyWith(staves: n)),
                ),
              ),
              for (var k = 0; k < settings.staves; k++)
                row(
                  settings.staves == 1 ? 'Clef' : 'Clef, staff ${k + 1}',
                  DropdownButton<String>(
                    key: ValueKey('staff-line-clef-$k'),
                    value: settings.clefs[k],
                    isDense: true,
                    items: [
                      for (final c in kStaffLineClefs)
                        DropdownMenuItem(value: c, child: Text('${clefLabel(c)}${note(inherited.clefOf(k) == c)}')),
                    ],
                    onChanged: (v) => set(() {
                      if (v == null) return;
                      settings = settings.copyWith(clefs: [...settings.clefs]..[k] = v);
                    }),
                  ),
                ),
              row(
                'Key signature',
                DropdownButton<int>(
                  key: const ValueKey('staff-line-key'),
                  value: settings.fifths,
                  isDense: true,
                  items: [
                    for (var f = -7; f <= 7; f++)
                      DropdownMenuItem(value: f, child: Text('${keyLabel(f)}${note(inherited.fifths == f)}')),
                  ],
                  onChanged: (v) => set(() => settings = settings.copyWith(fifths: v)),
                ),
              ),
              row(
                'Time signature',
                DropdownButton<StaffLineTime>(
                  key: const ValueKey('staff-line-time'),
                  value: settings.time,
                  isDense: true,
                  items: [
                    for (final t in {...kStaffLineTimes, settings.time})
                      DropdownMenuItem(value: t, child: Text('${t.label}${note(inherited.time == t)}')),
                  ],
                  onChanged: (v) => set(() => settings = settings.copyWith(time: v)),
                ),
              ),
              const SizedBox(height: 8),
              Text(
                inherited.complete
                    ? 'By default, the new lines continue the clef, key and time of the music before them. '
                        'Empty measures show a full-measure rest until you enter notes.'
                    : 'The clef, key or time at this place is not known: check the values above.',
                style: theme.textTheme.bodySmall,
              ),
              if (problem != null)
                Padding(
                  padding: const EdgeInsets.only(top: 6),
                  child: Text(problem!, style: theme.textTheme.bodySmall?.copyWith(color: theme.colorScheme.error)),
                ),
            ]),
          ),
          actions: [
            TextButton(onPressed: () => Navigator.pop(c), child: const Text('Cancel')),
            FilledButton(
              key: const ValueKey('staff-line-insert'),
              onPressed: () {
                read();
                if (problem != null) {
                  set(() {});
                  return;
                }
                Navigator.pop(c, (where, settings));
              },
              child: const Text('Insert'),
            ),
          ],
        );
      },
    ),
  );
  count.dispose();
  measures.dispose();
  if (result == null) return;
  s.insertStaffLines(result.$1, result.$2);
}

Future<bool> _confirm(BuildContext context, String title, String message, String action) async =>
    await showDialog<bool>(
      context: context,
      builder: (c) => AlertDialog(
        title: Text(title),
        content: Text(message),
        actions: [
          TextButton(onPressed: () => Navigator.pop(c, false), child: const Text('Cancel')),
          FilledButton(onPressed: () => Navigator.pop(c, true), child: Text(action)),
        ],
      ),
    ) ??
    false;

/// Deletes an inserted staff line, after a confirmation when it holds notes
/// or rests.
Future<void> deleteStaffLineCommand(BuildContext context, AppState s, int page, StaffLineSystem line) async {
  if (!line.inserted) {
    s.deleteStaffLine(page, line);
    return;
  }
  var confirm = false;
  if (!line.isEmpty) {
    confirm = await _confirm(
      context,
      'Delete Staff Line',
      'This staff line contains ${line.events} ${line.events == 1 ? 'note or rest' : 'notes or rests'}. '
          'Delete it with its content? This can be undone.',
      'Delete',
    );
    if (!confirm || !context.mounted) return;
  }
  s.deleteStaffLine(page, line, confirm: confirm);
}

/// Changes the number of measures of an inserted line, after a
/// confirmation when measures holding notes or rests are removed.
Future<void> setStaffLineMeasuresCommand(
    BuildContext context, AppState s, int page, StaffLineSystem line, int measures) async {
  if (line.id == null || measures < 1) return;
  final why = s.checkStaffLineEdit(page, StaffLineRequests.setMeasures(line.id!, measures));
  var confirm = false;
  if (why != null && why.contains('confirm')) {
    confirm = await _confirm(
      context,
      'Remove Measures',
      'The removed measures contain notes or rests. Remove them with their content? This can be undone.',
      'Remove',
    );
    if (!confirm || !context.mounted) return;
  }
  s.setStaffLineMeasures(page, line, measures, confirm: confirm);
}

/// Asks for a number of measures for an inserted line.
Future<void> _measuresDialog(BuildContext context, AppState s, int page, StaffLineSystem line) async {
  final text = TextEditingController(text: '${line.measures.length}');
  final n = await showDialog<int>(
    context: context,
    builder: (c) => AlertDialog(
      title: const Text('Measures in Staff Line'),
      content: TextField(
        key: const ValueKey('staff-line-measure-count'),
        controller: text,
        autofocus: true,
        keyboardType: TextInputType.number,
        decoration: const InputDecoration(labelText: 'Number of measures (1–$kMaxStaffLineMeasures)'),
      ),
      actions: [
        TextButton(onPressed: () => Navigator.pop(c), child: const Text('Cancel')),
        FilledButton(
          onPressed: () {
            final v = int.tryParse(text.text.trim());
            if (v != null && v >= 1 && v <= kMaxStaffLineMeasures) Navigator.pop(c, v);
          },
          child: const Text('Apply'),
        ),
      ],
    ),
  );
  text.dispose();
  if (n != null && context.mounted) await setStaffLineMeasuresCommand(context, s, page, line, n);
}

/// Clef, key and time of an inserted line ("As before" = inherited).
Future<void> _contextDialog(BuildContext context, AppState s, int page, StaffLineSystem line) async {
  final own = line.settings ?? const StaffLineContext();
  final clefs = [for (var k = 0; k < line.staves.length; k++) own.clefOf(k)];
  int? fifths = own.fifths;
  StaffLineTime? time = own.time;
  final ok = await showDialog<bool>(
    context: context,
    builder: (c) => StatefulBuilder(
      builder: (c, set) => AlertDialog(
        title: const Text('Staff Line Clef, Key and Time'),
        scrollable: true,
        content: Column(mainAxisSize: MainAxisSize.min, crossAxisAlignment: CrossAxisAlignment.start, children: [
          for (var k = 0; k < clefs.length; k++)
            DropdownButton<String?>(
              value: clefs[k],
              isDense: true,
              items: [
                DropdownMenuItem<String?>(
                    value: null, child: Text('Clef${clefs.length > 1 ? ' ${k + 1}' : ''}: as before')),
                for (final cl in kStaffLineClefs)
                  DropdownMenuItem<String?>(
                      value: cl, child: Text('Clef${clefs.length > 1 ? ' ${k + 1}' : ''}: ${clefLabel(cl)}')),
              ],
              onChanged: (v) => set(() => clefs[k] = v),
            ),
          DropdownButton<int?>(
            value: fifths,
            isDense: true,
            items: [
              const DropdownMenuItem<int?>(value: null, child: Text('Key: as before')),
              for (var f = -7; f <= 7; f++) DropdownMenuItem<int?>(value: f, child: Text('Key: ${keyLabel(f)}')),
            ],
            onChanged: (v) => set(() => fifths = v),
          ),
          DropdownButton<StaffLineTime?>(
            value: time,
            isDense: true,
            items: [
              const DropdownMenuItem<StaffLineTime?>(value: null, child: Text('Time: as before')),
              for (final t in {...kStaffLineTimes, ?time})
                DropdownMenuItem<StaffLineTime?>(value: t, child: Text('Time: ${t.label}')),
            ],
            onChanged: (v) => set(() => time = v),
          ),
        ]),
        actions: [
          TextButton(onPressed: () => Navigator.pop(c, false), child: const Text('Cancel')),
          FilledButton(onPressed: () => Navigator.pop(c, true), child: const Text('Apply')),
        ],
      ),
    ),
  );
  if (ok != true) return;
  s.setStaffLineContext(
    page,
    line,
    clefs: clefs.every((c) => c == null) ? null : clefs,
    fifths: fifths,
    time: time,
    inherit: {
      if (clefs.every((c) => c == null)) 'clefs',
      if (fifths == null) 'fifths',
      if (time == null) 'time',
    },
  );
}

/// Menu entries of the staff line commands (contextual entries need the
/// selected staff line).
List<PopupMenuEntry<String>> staffLineMenuItems(AppState s) {
  final sel = s.selectedStaffLine;
  final line = sel?.line;
  final inserted = line?.inserted ?? false;
  final canStart = s.staffLinePage(StaffLinePosition.start) != null;
  return [
    PopupMenuItem(value: 'insert', enabled: canStart, child: const Text('Insert Staff Line…')),
    PopupMenuItem(value: 'above', enabled: line != null, child: const Text('Insert Staff Line Above')),
    PopupMenuItem(value: 'below', enabled: line != null, child: const Text('Insert Staff Line Below')),
    PopupMenuItem(value: 'start', enabled: canStart, child: const Text('Insert at Beginning')),
    PopupMenuItem(value: 'end', enabled: canStart, child: const Text('Insert at End')),
    const PopupMenuDivider(),
    PopupMenuItem(value: 'add-measure', enabled: inserted, child: const Text('Add Measure to Staff Line')),
    PopupMenuItem(
        value: 'remove-measure',
        enabled: inserted && (line?.measures.length ?? 0) > 1,
        child: const Text('Remove Last Measure of Staff Line')),
    PopupMenuItem(value: 'measures', enabled: inserted, child: const Text('Measures in Staff Line…')),
    PopupMenuItem(value: 'context', enabled: inserted, child: const Text('Staff Line Clef, Key and Time…')),
    const PopupMenuDivider(),
    PopupMenuItem(
      value: 'delete',
      enabled: inserted,
      child: Text(line != null && !inserted ? 'Delete Staff Line (inserted lines only)' : 'Delete Staff Line'),
    ),
  ];
}

/// Runs a command chosen from [staffLineMenuItems].
Future<void> runStaffLineCommand(BuildContext context, AppState s, String? choice) async {
  if (choice == null || !context.mounted) return;
  final sel = s.selectedStaffLine;
  switch (choice) {
    case 'insert':
      await showInsertStaffLineDialog(context, s);
    case 'above' || 'below' || 'start' || 'end':
      // One empty line with the inherited clef, key and time.
      final position = StaffLinePosition.values.byName(choice);
      final page = s.staffLinePage(position);
      if (page == null) return;
      final settings = StaffLineSettings.at(s.staffLinesOf(page), position,
          anchor: position.needsAnchor ? sel?.line : null);
      if (!settings.inherited.complete) {
        // Unknown context here: let the user choose it.
        await showInsertStaffLineDialog(context, s, position: position);
        return;
      }
      s.insertStaffLines(position, settings);
    case 'add-measure':
      if (sel != null) s.setStaffLineMeasures(sel.page, sel.line, sel.line.measures.length + 1);
    case 'remove-measure':
      if (sel != null) await setStaffLineMeasuresCommand(context, s, sel.page, sel.line, sel.line.measures.length - 1);
    case 'measures':
      if (sel != null) await _measuresDialog(context, s, sel.page, sel.line);
    case 'context':
      if (sel != null) await _contextDialog(context, s, sel.page, sel.line);
    case 'delete':
      if (sel != null) await deleteStaffLineCommand(context, s, sel.page, sel.line);
  }
}

/// Context menu of a staff (right click on empty staff space).
Future<void> showStaffLineMenu(BuildContext context, AppState s, Offset globalPosition) async {
  final overlay = Overlay.of(context).context.findRenderObject() as RenderBox;
  final choice = await showMenu<String>(
    context: context,
    position: RelativeRect.fromRect(globalPosition & const Size(1, 1), Offset.zero & overlay.size),
    items: staffLineMenuItems(s),
  );
  if (context.mounted) await runStaffLineCommand(context, s, choice);
}
