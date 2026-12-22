// Step 23.5: technical settings of the Pitch Detection Lab. A dialog on
// wide screens, a scrollable bottom sheet on phones. Engine settings are
// validated by the native engine when applied; capture settings (sample
// rate, buffer, input processing) take effect at the next start.

import 'dart:io' show Platform;

import 'package:flutter/material.dart';

import '../../pitch/pitch_lab_controller.dart';
import '../../pitch/pitch_models.dart';
import '../design/tokens.dart';
import '../responsive/form_factor.dart';
import 'pitch_lab_screen.dart' show pitchPlatformNote;

Future<void> showPitchLabSettings(BuildContext context, PitchLabController c) {
  final form = FormFactor.of(MediaQuery.sizeOf(context));
  if (form == FormFactor.mobile) {
    return showModalBottomSheet<void>(
      context: context,
      isScrollControlled: true,
      showDragHandle: true,
      builder: (sheet) => DraggableScrollableSheet(
        expand: false,
        initialChildSize: 0.85,
        maxChildSize: 0.95,
        builder: (context, scroll) => PitchLabSettingsForm(c: c, scrollController: scroll),
      ),
    );
  }
  return showDialog<void>(
    context: context,
    builder: (dialog) => Dialog(
      child: ConstrainedBox(
        constraints: const BoxConstraints(maxWidth: 560, maxHeight: 720),
        child: PitchLabSettingsForm(c: c),
      ),
    ),
  );
}

class PitchLabSettingsForm extends StatefulWidget {
  const PitchLabSettingsForm({super.key, required this.c, this.scrollController});
  final PitchLabController c;
  final ScrollController? scrollController;

  @override
  State<PitchLabSettingsForm> createState() => _PitchLabSettingsFormState();
}

class _PitchLabSettingsFormState extends State<PitchLabSettingsForm> {
  late PitchSettings s = widget.c.settings;
  late double tolerance = widget.c.tunerTolerance;
  late double warning = widget.c.tunerWarning;
  late bool waveform = widget.c.showWaveformOnMobile;
  String? error;

  String get _rangeKey =>
      PitchSettings.ranges.entries
          .where((e) => e.value.$1 == s.minFrequencyHz && e.value.$2 == s.maxFrequencyHz)
          .map((e) => e.key)
          .firstOrNull ??
      'Custom (${s.minFrequencyHz.toStringAsFixed(0)}–${s.maxFrequencyHz.toStringAsFixed(0)} Hz)';

  int get _blockMs => (s.captureBlock * 1000 / s.sampleRate).round();

  void _apply() {
    final c = widget.c;
    c.setTunerTolerance(tolerance, warning);
    c.setShowWaveformOnMobile(waveform);
    final note = c.applySettings(s);
    if (note != null && !note.startsWith('Restart')) {
      setState(() => error = note);
      return;
    }
    Navigator.of(context).pop();
    if (note != null) ScaffoldMessenger.of(context).showSnackBar(SnackBar(content: Text(note)));
  }

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final platformNote = pitchPlatformNote();
    Widget section(String t) => Padding(
      padding: const EdgeInsets.fromLTRB(0, NavaSpace.lg, 0, NavaSpace.xs),
      child: Text(t, style: theme.textTheme.titleSmall?.copyWith(fontWeight: FontWeight.w700)),
    );
    Widget slider({
      required String label,
      required String value,
      required double current,
      required double min,
      required double max,
      int? divisions,
      required ValueChanged<double> onChanged,
      String? help,
    }) => Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Row(
          children: [
            Expanded(child: Text(label)),
            Text(value, style: const TextStyle(fontFeatures: [FontFeature.tabularFigures()])),
          ],
        ),
        Slider(value: current.clamp(min, max), min: min, max: max, divisions: divisions, label: value, onChanged: onChanged),
        if (help != null)
          Text(help, style: theme.textTheme.bodySmall?.copyWith(color: theme.colorScheme.onSurfaceVariant)),
      ],
    );
    final form = ListView(
      controller: widget.scrollController,
      padding: const EdgeInsets.fromLTRB(NavaSpace.xl, NavaSpace.lg, NavaSpace.xl, NavaSpace.lg),
      shrinkWrap: widget.scrollController == null,
      children: [
        Text('Pitch Lab settings', style: theme.textTheme.titleLarge),
        if (error != null)
          Padding(
            padding: const EdgeInsets.only(top: NavaSpace.md),
            child: Text(error!, style: TextStyle(color: theme.colorScheme.error)),
          ),
        section('Musical'),
        DropdownButtonFormField<String>(
          initialValue: PitchSettings.ranges.containsKey(_rangeKey) ? _rangeKey : null,
          isExpanded: true,
          decoration: const InputDecoration(labelText: 'Detection range', border: OutlineInputBorder(), isDense: true),
          hint: Text(_rangeKey),
          items: [for (final k in PitchSettings.ranges.keys) DropdownMenuItem(value: k, child: Text(k))],
          onChanged: (k) {
            final r = PitchSettings.ranges[k];
            if (r != null) setState(() => s = s.copyWith(minFrequencyHz: r.$1, maxFrequencyHz: r.$2));
          },
        ),
        const SizedBox(height: NavaSpace.xs),
        Text(
          'Lower notes need a longer analysis window, which adds latency.',
          style: theme.textTheme.bodySmall?.copyWith(color: theme.colorScheme.onSurfaceVariant),
        ),
        slider(
          label: 'Reference A4',
          value: '${s.referenceA4.toStringAsFixed(0)} Hz',
          current: s.referenceA4,
          min: 415,
          max: 466,
          divisions: 51,
          onChanged: (v) => setState(() => s = s.copyWith(referenceA4: v.roundToDouble())),
        ),
        const SizedBox(height: NavaSpace.sm),
        SegmentedButton<bool>(
          segments: const [
            ButtonSegment(value: false, label: Text('Sharps (C#)')),
            ButtonSegment(value: true, label: Text('Flats (Db)')),
          ],
          selected: {s.preferFlats},
          onSelectionChanged: (v) => setState(() => s = s.copyWith(preferFlats: v.first)),
        ),
        section('Tuner'),
        slider(
          label: 'In tune within',
          value: '±${tolerance.toStringAsFixed(0)} cents',
          current: tolerance,
          min: 1,
          max: 25,
          divisions: 24,
          onChanged: (v) => setState(() {
            tolerance = v.roundToDouble();
            if (warning <= tolerance) warning = tolerance + 1;
          }),
          help: 'Green within this deviation.',
        ),
        slider(
          label: 'Slightly off up to',
          value: '±${warning.toStringAsFixed(0)} cents',
          current: warning,
          min: tolerance + 1,
          max: 50,
          onChanged: (v) => setState(() => warning = v.roundToDouble()),
          help: 'Orange up to this deviation, red beyond.',
        ),
        section('Detection'),
        slider(
          label: 'Confidence threshold',
          value: '${(s.confidenceThreshold * 100).toStringAsFixed(0)} %',
          current: s.confidenceThreshold,
          min: 0.5,
          max: 0.98,
          divisions: 48,
          onChanged: (v) => setState(() => s = s.copyWith(confidenceThreshold: (v * 100).roundToDouble() / 100)),
          help: 'Frames below it are reported as low confidence, never as a note.',
        ),
        slider(
          label: 'Silence threshold',
          value: '${s.silenceThresholdDb.toStringAsFixed(0)} dBFS',
          current: s.silenceThresholdDb,
          min: -90,
          max: -20,
          divisions: 70,
          onChanged: (v) => setState(() => s = s.copyWith(silenceThresholdDb: v.roundToDouble())),
        ),
        slider(
          label: 'Smoothing',
          value: s.smoothingFrames == 1 ? 'Off' : '${s.smoothingFrames} frames',
          current: s.smoothingFrames.toDouble(),
          min: 1,
          max: 7,
          divisions: 3,
          onChanged: (v) => setState(() => s = s.copyWith(smoothingFrames: v.round() | 1)),
          help: 'Median of the last frames. More smoothing is steadier but slower.',
        ),
        section('Audio input'),
        DropdownButtonFormField<int>(
          initialValue: s.sampleRate,
          decoration: const InputDecoration(labelText: 'Sample rate', border: OutlineInputBorder(), isDense: true),
          items: [for (final r in PitchSettings.sampleRates) DropdownMenuItem(value: r, child: Text('$r Hz'))],
          onChanged: (r) {
            if (r == null) return;
            final ms = _blockMs;
            setState(() => s = s.copyWith(sampleRate: r, captureBlock: (ms * r / 1000).round()));
          },
        ),
        const SizedBox(height: NavaSpace.md),
        DropdownButtonFormField<int>(
          initialValue: PitchSettings.captureBlockMs.contains(_blockMs) ? _blockMs : null,
          decoration: const InputDecoration(labelText: 'Capture buffer', border: OutlineInputBorder(), isDense: true),
          hint: Text('${s.captureBlock} frames'),
          items: [
            for (final ms in PitchSettings.captureBlockMs)
              DropdownMenuItem(value: ms, child: Text('$ms ms (${(ms * s.sampleRate / 1000).round()} frames)')),
          ],
          onChanged: (ms) {
            if (ms != null) setState(() => s = s.copyWith(captureBlock: (ms * s.sampleRate / 1000).round()));
          },
        ),
        SwitchListTile(
          contentPadding: EdgeInsets.zero,
          title: const Text('Raw microphone input'),
          subtitle: const Text(
            'Asks the system for input without automatic gain control and noise suppression, which '
            'distort musical notes. Not every device supports it.',
          ),
          value: s.unprocessedInput,
          onChanged: (v) => setState(() => s = s.copyWith(unprocessedInput: v)),
        ),
        SwitchListTile(
          contentPadding: EdgeInsets.zero,
          title: const Text('Waveform on phones in Simple mode'),
          value: waveform,
          onChanged: (v) => setState(() => waveform = v),
        ),
        Text(
          'Sample rate, buffer and raw input apply the next time listening starts.',
          style: theme.textTheme.bodySmall?.copyWith(color: theme.colorScheme.onSurfaceVariant),
        ),
        if (platformNote.isNotEmpty || Platform.isAndroid) ...[
          section('Platform'),
          Text(
            platformNote.isNotEmpty
                ? platformNote
                : 'Android: listening stops when MaestroVision goes to the background or another app takes the microphone.',
            style: theme.textTheme.bodySmall,
          ),
        ],
      ],
    );
    return Column(
      mainAxisSize: MainAxisSize.min,
      children: [
        Flexible(child: form),
        Padding(
          padding: const EdgeInsets.fromLTRB(NavaSpace.lg, 0, NavaSpace.lg, NavaSpace.lg),
          child: SafeArea(
            top: false,
            child: Row(
              children: [
                TextButton(
                  onPressed: () => setState(() {
                    s = const PitchSettings();
                    tolerance = 5;
                    warning = 20;
                  }),
                  child: const Text('Restore defaults'),
                ),
                const Spacer(),
                TextButton(onPressed: () => Navigator.of(context).pop(), child: const Text('Cancel')),
                const SizedBox(width: NavaSpace.sm),
                FilledButton(key: const ValueKey('pitch-settings-apply'), onPressed: _apply, child: const Text('Apply')),
              ],
            ),
          ),
        ),
      ],
    );
  }
}
