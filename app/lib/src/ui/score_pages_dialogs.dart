// Blank score creation: the New Score dialog, the Add Blank Page dialog and
// the Delete Page confirmation. Pure input: the commands live in
// AppCommands, the operations in AppState (score_pages_ops.dart).

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../models/score_pages.dart';

/// New Score. Returns the settings, or null when cancelled.
Future<NewScoreSettings?> showNewScoreDialog(BuildContext context, {NewScoreSettings initial = const NewScoreSettings()}) =>
    showDialog<NewScoreSettings>(
      context: context,
      builder: (c) => _NewScoreDialog(initial: initial),
    );

/// What Add Blank Page should do.
typedef BlankPageRequest = ({BlankPagePosition position, BlankPageSettings settings, bool customized});

/// Add Blank Page. [defaults] are the settings inherited from the current
/// page; [currentPage] is 0-based. Returns null when cancelled.
Future<BlankPageRequest?> showAddBlankPageDialog(
  BuildContext context, {
  required BlankPageSettings defaults,
  required int currentPage,
  required int pageCount,
  BlankPagePosition position = BlankPagePosition.after,
}) =>
    showDialog<BlankPageRequest>(
      context: context,
      builder: (c) => _AddBlankPageDialog(
        defaults: defaults,
        currentPage: currentPage,
        pageCount: pageCount,
        position: position,
      ),
    );

/// Delete Page confirmation (only asked when the page holds notes, rests or
/// annotations). True = delete.
Future<bool> confirmDeletePage(BuildContext context, {required int page, required int events, required int annotations}) async {
  final parts = [
    if (events > 0) '$events note${events == 1 ? '' : 's'} or rest${events == 1 ? '' : 's'}',
    if (annotations > 0) '$annotations annotation${annotations == 1 ? '' : 's'}',
  ];
  final r = await showDialog<bool>(
    context: context,
    builder: (c) => AlertDialog(
      title: Text('Delete page ${page + 1}?'),
      content: Text(
        'Page ${page + 1} contains ${parts.join(' and ')}. '
        'They are removed with the page. You can restore the page with Undo.',
      ),
      actions: [
        TextButton(onPressed: () => Navigator.pop(c, false), child: const Text('Cancel')),
        FilledButton(
          key: const ValueKey('delete-page-confirm'),
          style: FilledButton.styleFrom(backgroundColor: Theme.of(c).colorScheme.error),
          onPressed: () => Navigator.pop(c, true),
          child: const Text('Delete Page'),
        ),
      ],
    ),
  );
  return r ?? false;
}

// --- New Score ----------------------------------------------------------------------

class _NewScoreDialog extends StatefulWidget {
  const _NewScoreDialog({required this.initial});
  final NewScoreSettings initial;

  @override
  State<_NewScoreDialog> createState() => _NewScoreDialogState();
}

class _NewScoreDialogState extends State<_NewScoreDialog> {
  late final _title = TextEditingController(text: widget.initial.title);
  late final _composer = TextEditingController(text: widget.initial.composer);
  late BlankPageSettings _page = widget.initial.page;

  @override
  void dispose() {
    _title.dispose();
    _composer.dispose();
    super.dispose();
  }

  NewScoreSettings get _settings => NewScoreSettings(title: _title.text, composer: _composer.text, page: _page);

  void _create() {
    final s = _settings;
    if (s.validate() != null) return;
    Navigator.pop(context, s);
  }

  @override
  Widget build(BuildContext context) {
    final problem = _settings.validate();
    return AlertDialog(
      key: const ValueKey('new-score-dialog'),
      title: const Text('New Score'),
      scrollable: true,
      content: SizedBox(
        width: 520,
        child: Column(
          mainAxisSize: MainAxisSize.min,
          crossAxisAlignment: CrossAxisAlignment.stretch,
          children: [
            TextField(
              key: const ValueKey('new-score-title'),
              controller: _title,
              autofocus: true,
              maxLength: 200,
              decoration: const InputDecoration(labelText: 'Title', counterText: ''),
              onChanged: (_) => setState(() {}),
              onSubmitted: (_) => _create(),
            ),
            const SizedBox(height: 12),
            TextField(
              key: const ValueKey('new-score-composer'),
              controller: _composer,
              maxLength: 200,
              decoration: const InputDecoration(labelText: 'Composer (optional)', counterText: ''),
              onChanged: (_) => setState(() {}),
            ),
            const SizedBox(height: 16),
            BlankPageSettingsForm(
              settings: _page,
              onChanged: (v) => setState(() => _page = v),
            ),
            if (problem != null) ...[
              const SizedBox(height: 12),
              Text(problem, style: TextStyle(color: Theme.of(context).colorScheme.error)),
            ],
          ],
        ),
      ),
      actions: [
        TextButton(onPressed: () => Navigator.pop(context), child: const Text('Cancel')),
        FilledButton(
          key: const ValueKey('new-score-create'),
          onPressed: problem == null ? _create : null,
          child: const Text('Create Score'),
        ),
      ],
    );
  }
}

// --- Add Blank Page -----------------------------------------------------------------

class _AddBlankPageDialog extends StatefulWidget {
  const _AddBlankPageDialog({
    required this.defaults,
    required this.currentPage,
    required this.pageCount,
    required this.position,
  });
  final BlankPageSettings defaults;
  final int currentPage, pageCount;
  final BlankPagePosition position;

  @override
  State<_AddBlankPageDialog> createState() => _AddBlankPageDialogState();
}

class _AddBlankPageDialogState extends State<_AddBlankPageDialog> {
  late BlankPagePosition _position = widget.position;
  late BlankPageSettings _page = widget.defaults;
  bool _customize = false;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final settings = _customize ? _page : widget.defaults;
    final problem = settings.validate();
    final newIndex = _position.indexFor(widget.currentPage, widget.pageCount);
    final d = widget.defaults;
    return AlertDialog(
      key: const ValueKey('add-blank-page-dialog'),
      title: const Text('Add Blank Page'),
      scrollable: true,
      content: SizedBox(
        width: 520,
        child: Column(
          mainAxisSize: MainAxisSize.min,
          crossAxisAlignment: CrossAxisAlignment.stretch,
          children: [
            Text('Position', style: theme.textTheme.titleSmall),
            RadioGroup<BlankPagePosition>(
              groupValue: _position,
              onChanged: (v) => setState(() => _position = v ?? _position),
              child: Column(
                children: [
                  for (final pos in BlankPagePosition.values)
                    RadioListTile<BlankPagePosition>(
                      key: ValueKey('blank-page-${pos.name}'),
                      dense: true,
                      contentPadding: EdgeInsets.zero,
                      value: pos,
                      title: Text(
                        pos == BlankPagePosition.end
                            ? pos.label
                            : '${pos.label} (page ${widget.currentPage + 1})',
                      ),
                    ),
                ],
              ),
            ),
            Text(
              'The new page becomes page ${newIndex + 1} of ${widget.pageCount + 1}. '
              'Page and measure numbers update automatically.',
              style: theme.textTheme.bodySmall?.copyWith(color: theme.colorScheme.onSurfaceVariant),
            ),
            const Divider(height: 24),
            Text(
              'Same as the current page: ${d.instrument}, ${d.staffType.label}, '
              '${keySignatureName(d.fifths).split(' (').first}, ${d.timeLabel}, '
              '${d.systems} systems × ${d.measures} measures, '
              '${d.paper.label} ${d.orientation.label.toLowerCase()}.',
              style: theme.textTheme.bodyMedium,
            ),
            SwitchListTile(
              key: const ValueKey('blank-page-customize'),
              contentPadding: EdgeInsets.zero,
              title: const Text('Customize this page'),
              value: _customize,
              onChanged: (v) => setState(() => _customize = v),
            ),
            if (_customize)
              BlankPageSettingsForm(
                settings: _page,
                onChanged: (v) => setState(() => _page = v),
              ),
            if (problem != null) ...[
              const SizedBox(height: 12),
              Text(problem, style: TextStyle(color: theme.colorScheme.error)),
            ],
          ],
        ),
      ),
      actions: [
        TextButton(onPressed: () => Navigator.pop(context), child: const Text('Cancel')),
        FilledButton(
          key: const ValueKey('blank-page-add'),
          onPressed: problem == null
              ? () => Navigator.pop<BlankPageRequest>(
                    context,
                    (position: _position, settings: settings, customized: _customize && _page != d),
                  )
              : null,
          child: const Text('Add Page'),
        ),
      ],
    );
  }
}

// --- the settings of a blank page -----------------------------------------------

/// Instrument, staves, key, time, systems, measures and paper of a blank
/// page (shared by New Score and Add Blank Page).
class BlankPageSettingsForm extends StatefulWidget {
  const BlankPageSettingsForm({super.key, required this.settings, required this.onChanged});
  final BlankPageSettings settings;
  final ValueChanged<BlankPageSettings> onChanged;

  @override
  State<BlankPageSettingsForm> createState() => _BlankPageSettingsFormState();
}

class _BlankPageSettingsFormState extends State<BlankPageSettingsForm> {
  late final _instrument = TextEditingController(text: widget.settings.instrument);

  @override
  void dispose() {
    _instrument.dispose();
    super.dispose();
  }

  BlankPageSettings get s => widget.settings;

  void _set(BlankPageSettings v) => widget.onChanged(v);

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final narrow = MediaQuery.sizeOf(context).width < 520;
    Widget pair(Widget a, Widget b) => narrow
        ? Column(crossAxisAlignment: CrossAxisAlignment.stretch, children: [a, const SizedBox(height: 12), b])
        : Row(crossAxisAlignment: CrossAxisAlignment.start, children: [
            Expanded(child: a),
            const SizedBox(width: 12),
            Expanded(child: b),
          ]);

    final staff = DropdownButtonFormField<StaffType>(
      key: const ValueKey('blank-staff-type'),
      initialValue: s.staffType,
      isExpanded: true,
      decoration: const InputDecoration(labelText: 'Staff type'),
      items: [for (final t in StaffType.values) DropdownMenuItem(value: t, child: Text(t.label))],
      onChanged: (t) {
        if (t == null) return;
        // A matching instrument name when the current one belongs to another staff type.
        final keepName = t.instruments.contains(s.instrument) ||
            !StaffType.values.any((o) => o != t && o.instruments.contains(s.instrument));
        final name = keepName ? s.instrument : t.instruments.first;
        if (!keepName) _instrument.text = name;
        _set(s.copyWith(staffType: t, instrument: name).fitted());
      },
    );
    final instrument = Autocomplete<String>(
      initialValue: TextEditingValue(text: s.instrument),
      optionsBuilder: (v) => s.staffType.instruments
          .where((o) => o.toLowerCase().contains(v.text.toLowerCase())),
      onSelected: (v) => _set(s.copyWith(instrument: v)),
      fieldViewBuilder: (context, controller, focus, onSubmit) {
        if (controller.text != _instrument.text && !focus.hasFocus) controller.text = _instrument.text;
        return TextField(
          key: const ValueKey('blank-instrument'),
          controller: controller,
          focusNode: focus,
          maxLength: 64,
          decoration: const InputDecoration(labelText: 'Instrument', counterText: ''),
          onChanged: (v) {
            _instrument.text = v;
            _set(s.copyWith(instrument: v));
          },
        );
      },
    );
    final key = DropdownButtonFormField<int>(
      key: const ValueKey('blank-key'),
      initialValue: s.fifths,
      isExpanded: true,
      decoration: const InputDecoration(labelText: 'Key signature'),
      items: [
        for (var f = -7; f <= 7; f++)
          DropdownMenuItem(value: f, child: Text(keySignatureName(f), overflow: TextOverflow.ellipsis)),
      ],
      onChanged: (f) => f == null ? null : _set(s.copyWith(fifths: f)),
    );
    final timeKind = DropdownButtonFormField<TimeSymbol>(
      key: const ValueKey('blank-time-symbol'),
      initialValue: s.timeSymbol,
      isExpanded: true,
      decoration: const InputDecoration(labelText: 'Time signature'),
      items: const [
        DropdownMenuItem(value: TimeSymbol.numeric, child: Text('Numbers')),
        DropdownMenuItem(value: TimeSymbol.common, child: Text('Common time (C)')),
        DropdownMenuItem(value: TimeSymbol.cut, child: Text('Cut time (¢)')),
      ],
      onChanged: (t) => t == null ? null : _set(s.copyWith(timeSymbol: t)),
    );
    final time = s.timeSymbol != TimeSymbol.numeric
        ? Padding(
            padding: const EdgeInsets.only(top: 16),
            child: Text(s.timeLabel, style: theme.textTheme.bodyMedium),
          )
        : Row(children: [
            Expanded(
              child: _NumberField(
                key: const ValueKey('blank-beats'),
                label: 'Beats',
                value: s.beats,
                min: 1,
                max: 32,
                onChanged: (v) => _set(s.copyWith(beats: v)),
              ),
            ),
            const Padding(padding: EdgeInsets.symmetric(horizontal: 8), child: Text('/')),
            Expanded(
              child: DropdownButtonFormField<int>(
                key: const ValueKey('blank-beat-type'),
                initialValue: BlankPageSettings.beatTypes.contains(s.beatType) ? s.beatType : 4,
                decoration: const InputDecoration(labelText: 'Beat unit'),
                items: [
                  for (final b in BlankPageSettings.beatTypes) DropdownMenuItem(value: b, child: Text('$b')),
                ],
                onChanged: (b) => b == null ? null : _set(s.copyWith(beatType: b)),
              ),
            ),
          ]);
    final systems = _NumberField(
      key: ValueKey('blank-systems-${s.maxSystems}'),
      label: 'Systems per page (1–${s.maxSystems})',
      value: s.systems,
      min: 1,
      max: s.maxSystems,
      onChanged: (v) => _set(s.copyWith(systems: v)),
    );
    final measures = _NumberField(
      key: const ValueKey('blank-measures'),
      label: 'Measures per system (1–${BlankPageSettings.maxMeasures})',
      value: s.measures,
      min: 1,
      max: BlankPageSettings.maxMeasures,
      onChanged: (v) => _set(s.copyWith(measures: v)),
    );
    final paper = DropdownButtonFormField<ScorePaperSize>(
      key: const ValueKey('blank-paper'),
      initialValue: s.paper,
      isExpanded: true,
      decoration: const InputDecoration(labelText: 'Page size'),
      items: [for (final p in ScorePaperSize.values) DropdownMenuItem(value: p, child: Text(p.label))],
      onChanged: (p) => p == null ? null : _set(s.copyWith(paper: p).fitted()),
    );
    final orientation = DropdownButtonFormField<PageOrientation>(
      key: const ValueKey('blank-orientation'),
      initialValue: s.orientation,
      isExpanded: true,
      decoration: const InputDecoration(labelText: 'Orientation'),
      items: [for (final o in PageOrientation.values) DropdownMenuItem(value: o, child: Text(o.label))],
      onChanged: (o) => o == null ? null : _set(s.copyWith(orientation: o).fitted()),
    );
    return Column(
      mainAxisSize: MainAxisSize.min,
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        pair(staff, instrument),
        const SizedBox(height: 12),
        pair(key, timeKind),
        if (s.timeSymbol == TimeSymbol.numeric) const SizedBox(height: 12),
        time,
        const SizedBox(height: 12),
        pair(systems, measures),
        const SizedBox(height: 12),
        pair(paper, orientation),
      ],
    );
  }
}

/// A whole number within [min]..[max]; out-of-range input is kept in the
/// field (so the settings report it) until corrected.
class _NumberField extends StatefulWidget {
  const _NumberField({
    super.key,
    required this.label,
    required this.value,
    required this.min,
    required this.max,
    required this.onChanged,
  });
  final String label;
  final int value, min, max;
  final ValueChanged<int> onChanged;

  @override
  State<_NumberField> createState() => _NumberFieldState();
}

class _NumberFieldState extends State<_NumberField> {
  late final _c = TextEditingController(text: '${widget.value}');

  @override
  void didUpdateWidget(_NumberField old) {
    super.didUpdateWidget(old);
    if (_c.text.isNotEmpty && int.tryParse(_c.text) != widget.value) _c.text = '${widget.value}';
  }

  @override
  void dispose() {
    _c.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final v = int.tryParse(_c.text);
    final bad = v == null || v < widget.min || v > widget.max;
    return TextField(
      controller: _c,
      keyboardType: TextInputType.number,
      inputFormatters: [FilteringTextInputFormatter.digitsOnly, LengthLimitingTextInputFormatter(2)],
      decoration: InputDecoration(
        labelText: widget.label,
        errorText: bad ? '${widget.min} to ${widget.max}' : null,
      ),
      onChanged: (t) {
        setState(() {});
        final n = int.tryParse(t);
        if (n != null) widget.onChanged(n);
      },
    );
  }
}
