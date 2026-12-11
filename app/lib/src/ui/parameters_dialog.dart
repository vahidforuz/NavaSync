// Engine parameters grouped by stage. Every value is validated by the
// engine; changing one marks the results of its stage and later stages as
// outdated.

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../models/parameters.dart';
import '../models/pipeline.dart';
import 'app_scope.dart';

Future<void> showParametersDialog(BuildContext context) =>
    showDialog<void>(context: context, builder: (_) => const ParametersDialog());

class ParametersDialog extends StatefulWidget {
  const ParametersDialog({super.key});

  @override
  State<ParametersDialog> createState() => _ParametersDialogState();
}

class _ParametersDialogState extends State<ParametersDialog> {
  Stage _stage = Stage.preprocessing;
  final Map<String, String> _errors = {};
  String _filter = '';

  @override
  Widget build(BuildContext context) {
    final s = AppScope.of(context);
    final theme = Theme.of(context);
    final byStage = <Stage, List<ParameterInfo>>{};
    for (final p in s.parameters) {
      byStage.putIfAbsent(p.stage, () => []).add(p);
    }
    final stages = Stage.values.where(byStage.containsKey).toList();
    if (!stages.contains(_stage) && stages.isNotEmpty) _stage = stages.first;
    final list = (byStage[_stage] ?? const <ParameterInfo>[])
        .where((p) => _filter.isEmpty || p.name.contains(_filter))
        .toList();
    final changed = s.parameters.where((p) => !p.isDefault).length;
    return Dialog(
      child: SizedBox(
        width: 860,
        height: 620,
        child: Column(
          children: [
            Padding(
              padding: const EdgeInsets.fromLTRB(20, 16, 12, 8),
              child: Row(
                children: [
                  Text('Recognition parameters', style: theme.textTheme.titleLarge),
                  const SizedBox(width: 12),
                  Text('$changed changed', style: theme.textTheme.labelMedium),
                  const Spacer(),
                  SizedBox(
                    width: 200,
                    child: TextField(
                      decoration: const InputDecoration(isDense: true, prefixIcon: Icon(Icons.search, size: 18), hintText: 'Filter'),
                      onChanged: (v) => setState(() => _filter = v.trim()),
                    ),
                  ),
                ],
              ),
            ),
            if (s.running)
              Padding(
                padding: const EdgeInsets.symmetric(horizontal: 20),
                child: Text('Parameters cannot change while recognition is running.',
                    style: TextStyle(color: theme.colorScheme.error)),
              ),
            const Divider(),
            Expanded(
              child: Row(
                children: [
                  SizedBox(
                    width: 200,
                    child: ListView(
                      children: [
                        for (final st in stages)
                          ListTile(
                            dense: true,
                            selected: st == _stage,
                            title: Text(st.label),
                            trailing: byStage[st]!.any((p) => !p.isDefault)
                                ? const Icon(Icons.circle, size: 8)
                                : null,
                            onTap: () => setState(() => _stage = st),
                          ),
                      ],
                    ),
                  ),
                  const VerticalDivider(width: 1),
                  Expanded(
                    child: ListView.separated(
                      padding: const EdgeInsets.all(12),
                      itemCount: list.length,
                      separatorBuilder: (_, _) => const Divider(height: 12),
                      itemBuilder: (context, i) => _ParameterRow(
                        key: ValueKey('param-${list[i].name}'),
                        info: list[i],
                        enabled: !s.running,
                        error: _errors[list[i].name],
                        onSubmit: (v) {
                          final err = s.setParameter(list[i].name, v);
                          setState(() => err == null ? _errors.remove(list[i].name) : _errors[list[i].name] = err);
                        },
                      ),
                    ),
                  ),
                ],
              ),
            ),
            const Divider(height: 1),
            Padding(
              padding: const EdgeInsets.all(12),
              child: Row(
                children: [
                  Expanded(
                    child: Text(
                      'Changes take effect immediately and mark the results of the affected stages as outdated.',
                      style: theme.textTheme.bodySmall,
                    ),
                  ),
                  TextButton(
                    onPressed: changed == 0 || s.running ? null : () => setState(() {
                      _errors.clear();
                      s.resetParameters();
                    }),
                    child: const Text('Reset all to defaults'),
                  ),
                  const SizedBox(width: 8),
                  FilledButton(onPressed: () => Navigator.pop(context), child: const Text('Close')),
                ],
              ),
            ),
          ],
        ),
      ),
    );
  }
}

class _ParameterRow extends StatefulWidget {
  const _ParameterRow({super.key, required this.info, required this.enabled, required this.onSubmit, this.error});
  final ParameterInfo info;
  final bool enabled;
  final String? error;
  final ValueChanged<String> onSubmit;

  @override
  State<_ParameterRow> createState() => _ParameterRowState();
}

class _ParameterRowState extends State<_ParameterRow> {
  late final TextEditingController _c = TextEditingController(text: widget.info.value);

  @override
  void didUpdateWidget(covariant _ParameterRow old) {
    super.didUpdateWidget(old);
    if (old.info.value != widget.info.value) _c.text = widget.info.value;
  }

  @override
  void dispose() {
    _c.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final p = widget.info;
    final theme = Theme.of(context);
    final Widget editor = switch (p.type) {
      'bool' => Switch(
          value: p.value == '1',
          onChanged: widget.enabled ? (v) => widget.onSubmit(v ? '1' : '0') : null,
        ),
      'enum' => DropdownButton<String>(
          value: p.options.contains(p.value) ? p.value : null,
          items: [for (final o in p.options) DropdownMenuItem(value: o, child: Text(o))],
          onChanged: widget.enabled ? (v) => v == null ? null : widget.onSubmit(v) : null,
        ),
      _ => SizedBox(
          width: 130,
          child: TextField(
            controller: _c,
            enabled: widget.enabled,
            textAlign: TextAlign.right,
            inputFormatters: [FilteringTextInputFormatter.allow(RegExp(r'[0-9eE+\-.]'))],
            decoration: InputDecoration(isDense: true, errorText: widget.error == null ? null : ''),
            onSubmitted: widget.onSubmit,
            onTapOutside: (_) {
              if (_c.text != p.value) widget.onSubmit(_c.text);
            },
          ),
        ),
    };
    return Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        Row(
          children: [
            Expanded(
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  Text(p.name, style: theme.textTheme.bodyMedium?.copyWith(fontWeight: p.isDefault ? null : FontWeight.w600)),
                  Text(
                    [
                      p.description,
                      'default ${p.defaultValue}',
                      if (p.min != null && p.max != null) 'range ${_fmt(p.min!)}…${_fmt(p.max!)}',
                    ].join(' · '),
                    style: theme.textTheme.labelSmall?.copyWith(color: theme.colorScheme.outline),
                  ),
                ],
              ),
            ),
            if (!p.isDefault)
              IconButton(
                tooltip: 'Restore default',
                icon: const Icon(Icons.undo, size: 16),
                onPressed: widget.enabled ? () => widget.onSubmit(p.defaultValue) : null,
              ),
            editor,
          ],
        ),
        if (widget.error != null)
          Text(widget.error!, style: theme.textTheme.bodySmall?.copyWith(color: theme.colorScheme.error)),
      ],
    );
  }

  static String _fmt(double v) => v == v.roundToDouble() ? v.toStringAsFixed(0) : v.toString();
}
