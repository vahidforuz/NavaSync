// Step 23.5–23.6: the Pitch Detection Lab, a permanent diagnostic and
// educational tool. It opens from the home screen, the Tools menu and the
// desktop toolbar without a score.
//
// Layouts follow the NavaSync form factors:
//  * desktop: large tuner, waveform and pitch history, and a side panel with
//    algorithm, microphone and diagnostics;
//  * tablet: compact tuner beside the charts, collapsible advanced settings;
//  * mobile: large note, compact tuner, a Start/Stop button always in reach
//    at the bottom, optional waveform, collapsible advanced information.
// Simple mode (the default) shows the note, frequency, cents and tuner;
// Advanced adds algorithm, waveform, confidence, latency, level, history,
// settings and statistics.

import 'dart:io' show Platform;

import 'package:flutter/material.dart';

import '../../pitch/native_pitch.dart';
import '../../pitch/pitch_engine.dart';
import '../../pitch/pitch_export.dart';
import '../../pitch/pitch_lab_controller.dart';
import '../../pitch/pitch_models.dart';
import '../design/components.dart';
import '../design/tokens.dart';
import '../responsive/form_factor.dart';
import 'pitch_lab_export.dart';
import 'pitch_lab_settings.dart';
import 'pitch_visuals.dart';

/// Opens the Lab as a full-screen route.
Future<void> openPitchLab(BuildContext context, {PitchEngine Function()? engineFactory}) =>
    pushPitchLab(Navigator.of(context), engineFactory: engineFactory);

/// Same, with a navigator captured earlier (menus that close first).
Future<void> pushPitchLab(NavigatorState navigator, {PitchEngine Function()? engineFactory}) =>
    navigator.push(
      MaterialPageRoute<void>(
        settings: const RouteSettings(name: 'pitch-lab'),
        builder: (_) => PitchLabScreen(engineFactory: engineFactory ?? NativePitchDetector.new),
      ),
    );

class PitchLabScreen extends StatefulWidget {
  const PitchLabScreen({super.key, required this.engineFactory, this.controller});
  final PitchEngine Function() engineFactory;

  /// Supplied by tests; otherwise the screen owns its controller.
  final PitchLabController? controller;

  @override
  State<PitchLabScreen> createState() => _PitchLabScreenState();
}

class _PitchLabScreenState extends State<PitchLabScreen> {
  late final PitchLabController c;
  late final AppLifecycleListener _lifecycle;
  bool _owns = false;

  @override
  void initState() {
    super.initState();
    if (widget.controller != null) {
      c = widget.controller!;
    } else {
      c = PitchLabController(engineFactory: widget.engineFactory);
      _owns = true;
    }
    c.initialize();
    // Never listen in the background.
    _lifecycle = AppLifecycleListener(onPause: c.onAppHidden, onHide: c.onAppHidden);
  }

  @override
  void dispose() {
    _lifecycle.dispose();
    c.stop();
    if (_owns) c.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    return ListenableBuilder(
      listenable: c,
      builder: (context, _) => LayoutBuilder(
        builder: (context, box) {
          final form = FormFactor.of(box.biggest);
          return Scaffold(
            appBar: _appBar(context, form),
            body: SafeArea(
              top: false,
              child: switch (form) {
                FormFactor.desktop => _DesktopBody(c: c),
                FormFactor.tablet => _TabletBody(c: c),
                FormFactor.mobile => _MobileBody(c: c),
              },
            ),
            bottomNavigationBar: form == FormFactor.mobile ? _MobileStartBar(c: c) : null,
          );
        },
      ),
    );
  }

  PreferredSizeWidget _appBar(BuildContext context, FormFactor form) {
    final narrow = form == FormFactor.mobile;
    return AppBar(
      title: Text(narrow ? 'Pitch Lab' : 'Pitch Detection Lab', overflow: TextOverflow.ellipsis),
      actions: [
        if (c.listening)
          const Padding(
            padding: EdgeInsets.symmetric(horizontal: 4),
            child: MicrophoneActiveIndicator(),
          ),
        if (!narrow) ...[
          Padding(
            padding: const EdgeInsets.symmetric(horizontal: 8),
            child: _ModeSelector(c: c),
          ),
          IconButton(
            key: const ValueKey('pitch-reset'),
            tooltip: 'Reset history',
            icon: const Icon(Icons.restart_alt_rounded),
            onPressed: c.hasResults ? c.resetHistory : null,
          ),
          IconButton(
            key: const ValueKey('pitch-export'),
            tooltip: 'Export results',
            icon: const Icon(Icons.download_rounded),
            onPressed: c.hasResults ? () => showPitchExportMenu(context, c) : null,
          ),
          IconButton(
            key: const ValueKey('pitch-settings'),
            tooltip: 'Settings',
            icon: const Icon(Icons.tune_rounded),
            onPressed: () => showPitchLabSettings(context, c),
          ),
        ] else
          PopupMenuButton<String>(
            key: const ValueKey('pitch-more'),
            tooltip: 'More',
            onSelected: (v) {
              switch (v) {
                case 'mode':
                  c.setMode(c.mode == PitchLabMode.simple ? PitchLabMode.advanced : PitchLabMode.simple);
                case 'reset':
                  c.resetHistory();
                case 'export':
                  showPitchExportMenu(context, c);
                case 'settings':
                  showPitchLabSettings(context, c);
              }
            },
            itemBuilder: (_) => [
              PopupMenuItem(
                value: 'mode',
                child: Text(c.mode == PitchLabMode.simple ? 'Advanced mode' : 'Simple mode'),
              ),
              PopupMenuItem(value: 'reset', enabled: c.hasResults, child: const Text('Reset history')),
              PopupMenuItem(value: 'export', enabled: c.hasResults, child: const Text('Export results…')),
              const PopupMenuItem(value: 'settings', child: Text('Settings')),
            ],
          ),
        const SizedBox(width: NavaSpace.sm),
      ],
    );
  }
}

/// Always visible while the microphone is open.
class MicrophoneActiveIndicator extends StatelessWidget {
  const MicrophoneActiveIndicator({super.key});

  @override
  Widget build(BuildContext context) => const StatusPill(
    key: ValueKey('pitch-mic-active'),
    icon: Icons.mic_rounded,
    label: 'Microphone on',
    accent: ModeAccent.danger,
    tooltip: 'The microphone is in use. Audio is analysed on this device only and is not recorded.',
  );
}

class _ModeSelector extends StatelessWidget {
  const _ModeSelector({required this.c});
  final PitchLabController c;

  @override
  Widget build(BuildContext context) => SegmentedButton<PitchLabMode>(
    key: const ValueKey('pitch-mode'),
    showSelectedIcon: false,
    style: const ButtonStyle(visualDensity: VisualDensity.compact),
    segments: const [
      ButtonSegment(value: PitchLabMode.simple, label: Text('Simple')),
      ButtonSegment(value: PitchLabMode.advanced, label: Text('Advanced')),
    ],
    selected: {c.mode},
    onSelectionChanged: (s) => c.setMode(s.first),
  );
}

// =============================================================================
// Shared building blocks
// =============================================================================

class StartStopButton extends StatelessWidget {
  const StartStopButton({super.key, required this.c, this.expanded = false});
  final PitchLabController c;
  final bool expanded;

  @override
  Widget build(BuildContext context) {
    final listening = c.listening;
    final enabled = !c.starting && c.available && (listening || c.captureSupported);
    final button = FilledButton.icon(
      key: const ValueKey('pitch-start-stop'),
      style: FilledButton.styleFrom(
        backgroundColor: listening ? NavaColors.red : NavaColors.emerald,
        foregroundColor: Colors.white,
        minimumSize: const Size(160, 52),
        textStyle: Theme.of(context).textTheme.titleMedium?.copyWith(fontWeight: FontWeight.w700),
      ),
      onPressed: enabled ? (listening ? c.stop : c.start) : null,
      icon: c.starting
          ? const SizedBox.square(dimension: 20, child: CircularProgressIndicator(strokeWidth: 2.5, color: Colors.white))
          : Icon(listening ? Icons.stop_rounded : Icons.mic_rounded),
      label: Text(listening ? 'Stop Listening' : 'Start Listening'),
    );
    return expanded ? SizedBox(width: double.infinity, child: button) : button;
  }
}

/// Detected note in large text with frequency, MIDI, octave and cents.
class NoteDisplay extends StatelessWidget {
  const NoteDisplay({super.key, required this.c, this.large = true, this.showDetails = true});
  final PitchLabController c;
  final bool large, showDetails;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final r = c.displayReading;
    final voiced = r != null && r.voiced;
    final readout = c.tuner;
    final color = voiced && !c.displayHeld
        ? tunerColor(context, readout.zone)
        : theme.colorScheme.onSurfaceVariant.withValues(alpha: 0.6);
    final noteStyle = (large ? theme.textTheme.displayLarge : theme.textTheme.displayMedium)!.copyWith(
      fontWeight: FontWeight.w800,
      color: voiced ? (c.displayHeld ? color : theme.colorScheme.onSurface) : color,
      height: 1.0,
    );
    final cls = voiced ? r.pitchClass : '—';
    final oct = voiced ? '${r.octave}' : '';
    String fmt(double v, int d) => v.toStringAsFixed(d);
    final details = <(String, String)>[
      ('Frequency', voiced ? '${fmt(r.frequencyHz, 2)} Hz' : '—'),
      ('Cents', voiced ? '${r.cents >= 0 ? '+' : ''}${fmt(r.cents, 1)}' : '—'),
      ('MIDI', voiced ? '${r.midi}' : '—'),
      ('Octave', voiced ? '${r.octave}' : '—'),
    ];
    return Semantics(
      liveRegion: true,
      label: voiced
          ? 'Detected note ${r.noteName}, ${fmt(r.frequencyHz, 1)} hertz'
          : 'No note detected',
      child: Column(
        mainAxisSize: MainAxisSize.min,
        children: [
          FittedBox(
            fit: BoxFit.scaleDown,
            child: Row(
              mainAxisSize: MainAxisSize.min,
              crossAxisAlignment: CrossAxisAlignment.end,
              children: [
                Text(cls, key: const ValueKey('pitch-note'), style: noteStyle.copyWith(fontSize: (noteStyle.fontSize ?? 57) * (large ? 1.6 : 1.2))),
                if (oct.isNotEmpty)
                  Padding(
                    padding: const EdgeInsets.only(left: 4, bottom: 6),
                    child: Text(oct, style: noteStyle.copyWith(fontSize: (noteStyle.fontSize ?? 57) * 0.7)),
                  ),
              ],
            ),
          ),
          if (c.displayHeld)
            Text('Last note', style: theme.textTheme.labelMedium?.copyWith(color: theme.colorScheme.onSurfaceVariant)),
          if (showDetails) ...[
            const SizedBox(height: NavaSpace.md),
            Wrap(
              alignment: WrapAlignment.center,
              spacing: NavaSpace.xl,
              runSpacing: NavaSpace.sm,
              children: [
                for (final (k, v) in details)
                  Column(
                    mainAxisSize: MainAxisSize.min,
                    children: [
                      Text(k, style: theme.textTheme.labelMedium?.copyWith(color: theme.colorScheme.onSurfaceVariant)),
                      Text(
                        v,
                        style: theme.textTheme.titleLarge?.copyWith(
                          fontWeight: FontWeight.w600,
                          fontFeatures: const [FontFeature.tabularFigures()],
                        ),
                      ),
                    ],
                  ),
              ],
            ),
          ],
        ],
      ),
    );
  }
}

/// Permission, platform and interruption notices with their actions.
class PitchProblemBanner extends StatelessWidget {
  const PitchProblemBanner({super.key, required this.c});
  final PitchLabController c;

  @override
  Widget build(BuildContext context) {
    final (String text, String? action, VoidCallback? onAction, ModeAccent accent) = switch (c.problem) {
      PitchLabProblem.none => ('', null, null, ModeAccent.warning),
      PitchLabProblem.engineUnavailable => (
        c.engineError ?? 'The MaestroVision engine could not be loaded.',
        null,
        null,
        ModeAccent.danger,
      ),
      PitchLabProblem.captureUnsupported => (
        c.problemDetail ?? 'Microphone capture is not available on this platform.',
        null,
        null,
        ModeAccent.warning,
      ),
      PitchLabProblem.permissionDenied => (
        'MaestroVision needs access to the microphone to detect notes. Audio is analysed on this device only.',
        'Try again',
        c.start,
        ModeAccent.warning,
      ),
      PitchLabProblem.permissionPermanentlyDenied => (
        'Microphone access is turned off for MaestroVision. Allow it in the system settings, then return here.',
        'Open Settings',
        c.openSystemSettings,
        ModeAccent.danger,
      ),
      PitchLabProblem.openFailed => (
        'The microphone could not be opened${c.problemDetail == null ? '.' : ': ${c.problemDetail}'}',
        'Try again',
        c.start,
        ModeAccent.danger,
      ),
      PitchLabProblem.interrupted => (
        'Listening stopped: ${c.problemDetail ?? 'the microphone was interrupted'}.',
        'Restart',
        c.start,
        ModeAccent.warning,
      ),
      PitchLabProblem.pausedByApp => (
        'Listening stopped because MaestroVision went to the background.',
        'Restart',
        c.start,
        ModeAccent.warning,
      ),
    };
    if (c.problem == PitchLabProblem.none) return const SizedBox.shrink();
    final theme = Theme.of(context);
    return Padding(
      padding: const EdgeInsets.only(bottom: NavaSpace.md),
      child: Material(
        key: const ValueKey('pitch-problem'),
        color: accent.container(context),
        borderRadius: BorderRadius.circular(NavaRadii.md),
        child: Padding(
          padding: const EdgeInsets.fromLTRB(NavaSpace.lg, NavaSpace.md, NavaSpace.sm, NavaSpace.md),
          child: Row(
            children: [
              Icon(Icons.info_outline_rounded, color: accent.foreground(context)),
              const SizedBox(width: NavaSpace.md),
              Expanded(child: Text(text, style: theme.textTheme.bodyMedium)),
              if (action != null)
                TextButton(onPressed: onAction, child: Text(action)),
            ],
          ),
        ),
      ),
    );
  }
}

/// Confidence, level, latency and processing figures.
class LiveMetrics extends StatelessWidget {
  const LiveMetrics({super.key, required this.c});
  final PitchLabController c;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final r = c.latest;
    final st = c.engineState;
    String ms(double? v) => v == null || v < 0 ? '—' : '${v.toStringAsFixed(1)} ms';
    final items = <(String, String, String)>[
      (
        'Confidence',
        r == null || r.status == FrameStatus.silence || r.status == FrameStatus.noise
            ? '—'
            : '${(r.confidence * 100).toStringAsFixed(0)} %',
        'Periodicity measure of the algorithm (YIN: 1 − aperiodicity; MPM: clarity).',
      ),
      (
        'Processing',
        ms(r?.processingMs),
        'Time the engine spent analysing the latest frame.',
      ),
      (
        'Est. latency',
        ms(r?.latencyMs),
        'Estimated time from the centre of the analysis window to the result, including '
            'capture buffering. Excludes display refresh and hardware converter delay.',
      ),
      (
        'Window',
        st == null ? '—' : '${st.windowMs.toStringAsFixed(1)} ms',
        'Analysis window; a note needs about half of it to be recognised.',
      ),
      (
        'Status',
        r == null ? '—' : _statusLabel(r.status),
        'Silence, noise, low confidence, unstable or stable.',
      ),
    ];
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Text('Input level', style: theme.textTheme.labelLarge),
        const SizedBox(height: NavaSpace.xs),
        LevelMeter(
          levelDb: c.listening ? (r?.levelDb ?? st?.levelDb) : null,
          noiseFloorDb: c.listening ? r?.noiseFloorDb : null,
          silenceDb: c.settings.silenceThresholdDb,
          clipped: r?.clipped ?? false,
        ),
        const SizedBox(height: NavaSpace.md),
        Wrap(
          spacing: NavaSpace.lg,
          runSpacing: NavaSpace.sm,
          children: [
            for (final (k, v, tip) in items)
              Tooltip(
                message: tip,
                child: SizedBox(
                  width: 112,
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [
                      Text(k, style: theme.textTheme.labelSmall?.copyWith(color: theme.colorScheme.onSurfaceVariant)),
                      Text(
                        v,
                        style: theme.textTheme.titleSmall?.copyWith(fontFeatures: const [FontFeature.tabularFigures()]),
                      ),
                    ],
                  ),
                ),
              ),
          ],
        ),
      ],
    );
  }
}

String _statusLabel(FrameStatus s) => switch (s) {
  FrameStatus.silence => 'Silence',
  FrameStatus.noise => 'Background noise',
  FrameStatus.lowConfidence => 'Low confidence',
  FrameStatus.unstable => 'Unstable',
  FrameStatus.stable => 'Stable',
};

class AlgorithmSelector extends StatelessWidget {
  const AlgorithmSelector({super.key, required this.c});
  final PitchLabController c;

  @override
  Widget build(BuildContext context) {
    final infos = c.algorithms;
    return DropdownButtonFormField<PitchAlgorithm>(
      key: const ValueKey('pitch-algorithm'),
      initialValue: c.settings.algorithm,
      isExpanded: true,
      decoration: const InputDecoration(labelText: 'Algorithm', border: OutlineInputBorder(), isDense: true),
      items: [
        for (final a in PitchAlgorithm.values)
          DropdownMenuItem(
            value: a,
            child: Tooltip(
              message: infos.where((i) => i.algorithm == a).map((i) => i.description).firstOrNull ?? a.label,
              child: Text(a.label, overflow: TextOverflow.ellipsis),
            ),
          ),
      ],
      onChanged: (a) {
        if (a == null) return;
        final note = c.setAlgorithm(a);
        if (note != null) ScaffoldMessenger.of(context).showSnackBar(SnackBar(content: Text(note)));
      },
    );
  }
}

class MicrophoneSelector extends StatelessWidget {
  const MicrophoneSelector({super.key, required this.c});
  final PitchLabController c;

  @override
  Widget build(BuildContext context) {
    final devices = c.devices;
    if (devices.isEmpty) {
      return Tooltip(
        message: 'This platform does not list its inputs here; the system default microphone is used.',
        child: InputDecorator(
          decoration: const InputDecoration(labelText: 'Microphone', border: OutlineInputBorder(), isDense: true),
          child: Text('System default', style: Theme.of(context).textTheme.bodyMedium),
        ),
      );
    }
    return DropdownButtonFormField<String?>(
      key: const ValueKey('pitch-device'),
      initialValue: c.deviceId,
      isExpanded: true,
      decoration: InputDecoration(
        labelText: 'Microphone',
        border: const OutlineInputBorder(),
        isDense: true,
        helperText: c.listening ? 'Applies at the next start' : null,
      ),
      items: [
        const DropdownMenuItem<String?>(value: null, child: Text('System default')),
        for (final d in devices)
          DropdownMenuItem<String?>(
            value: d.id,
            child: Text('${d.name}${d.isDefault ? ' (default)' : ''}', overflow: TextOverflow.ellipsis),
          ),
      ],
      onChanged: c.setDevice,
    );
  }
}

class DiagnosticsTable extends StatelessWidget {
  const DiagnosticsTable({super.key, required this.c});
  final PitchLabController c;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final st = c.engineState;
    final summary = PitchSummary.of(c.readings);
    String n(num? v, [int d = 0]) => v == null ? '—' : v.toStringAsFixed(d);
    final rows = <(String, String)>[
      ('Algorithm', c.settings.algorithm.label),
      ('Sample rate', st == null ? '—' : '${st.sampleRate} Hz'),
      ('Window / hop', st == null ? '—' : '${st.windowSize} / ${st.hopSize} samples'),
      ('Frames analysed', n(st?.frames)),
      ('Voiced / stable', st == null ? '—' : '${st.voicedFrames} / ${st.stableFrames}'),
      ('Note events', n(st?.noteEvents)),
      ('Mean |cents| (voiced)', n(summary.meanAbsCents, 1)),
      ('Processing avg / max', st == null ? '—' : '${n(st.averageProcessingMs, 3)} / ${n(st.maxProcessingMs, 3)} ms'),
      ('CPU load (analysis)', st == null ? '—' : '${n(st.cpuLoad * 100, 2)} %'),
      ('Capture buffering', st == null || st.captureLatencyMs < 0 ? '—' : '${n(st.captureLatencyMs, 1)} ms'),
      ('Mean est. latency', summary.meanLatencyMs == null ? '—' : '${n(summary.meanLatencyMs, 1)} ms'),
      ('Octave corrections', n(st?.octaveCorrections)),
      ('Clipped frames', n(st?.clippedFrames)),
      ('Capture overruns', n(st?.overruns)),
      ('Dropped results', n(st?.droppedResults)),
    ];
    return Column(
      children: [
        for (final (k, v) in rows)
          Padding(
            padding: const EdgeInsets.symmetric(vertical: 2),
            child: Row(
              children: [
                Expanded(
                  child: Text(k, style: theme.textTheme.bodySmall?.copyWith(color: theme.colorScheme.onSurfaceVariant)),
                ),
                Flexible(
                  child: Text(
                    v,
                    textAlign: TextAlign.end,
                    style: theme.textTheme.bodySmall?.copyWith(fontFeatures: const [FontFeature.tabularFigures()]),
                  ),
                ),
              ],
            ),
          ),
      ],
    );
  }
}

class NoteEventList extends StatelessWidget {
  const NoteEventList({super.key, required this.c, this.limit = 8});
  final PitchLabController c;
  final int limit;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final list = [?c.currentNote, ...c.events.reversed].take(limit).toList();
    if (list.isEmpty) {
      return Text('No notes yet.', style: theme.textTheme.bodySmall);
    }
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        for (final e in list)
          Padding(
            padding: const EdgeInsets.symmetric(vertical: 2),
            child: Row(
              children: [
                SizedBox(
                  width: 44,
                  child: Text(e.noteName, style: theme.textTheme.titleSmall?.copyWith(fontWeight: FontWeight.w700)),
                ),
                Expanded(
                  child: Text(
                    '${(e.onsetMs / 1000).toStringAsFixed(2)} s · ${e.durationMs.toStringAsFixed(0)} ms'
                    '${e.open ? ' (sounding)' : ''}',
                    overflow: TextOverflow.ellipsis,
                    style: theme.textTheme.bodySmall,
                  ),
                ),
                Text(
                  '${e.averageCents >= 0 ? '+' : ''}${e.averageCents.toStringAsFixed(0)}¢ · '
                  '${(e.averageConfidence * 100).toStringAsFixed(0)} %',
                  style: theme.textTheme.bodySmall?.copyWith(fontFeatures: const [FontFeature.tabularFigures()]),
                ),
              ],
            ),
          ),
        const SizedBox(height: NavaSpace.xs),
        Text(
          'Note onsets and offsets are experimental.',
          style: theme.textTheme.labelSmall?.copyWith(color: theme.colorScheme.onSurfaceVariant),
        ),
      ],
    );
  }
}

class _Panel extends StatelessWidget {
  const _Panel({required this.title, required this.child});
  final String title;
  final Widget child;

  @override
  Widget build(BuildContext context) => NavaCard(
    padding: const EdgeInsets.all(NavaSpace.lg),
    child: Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Text(title, style: Theme.of(context).textTheme.titleSmall?.copyWith(fontWeight: FontWeight.w700)),
        const SizedBox(height: NavaSpace.sm),
        child,
      ],
    ),
  );
}

Widget _privacyNote(BuildContext context) {
  final theme = Theme.of(context);
  return Text(
    'Audio is analysed on this device while you listen. Nothing is recorded, stored or sent.',
    textAlign: TextAlign.center,
    style: theme.textTheme.bodySmall?.copyWith(color: theme.colorScheme.onSurfaceVariant),
  );
}

// =============================================================================
// Desktop
// =============================================================================

class _DesktopBody extends StatelessWidget {
  const _DesktopBody({required this.c});
  final PitchLabController c;

  @override
  Widget build(BuildContext context) {
    final advanced = c.mode == PitchLabMode.advanced;
    final main = ListView(
      padding: const EdgeInsets.all(NavaSpace.xl),
      children: [
        PitchProblemBanner(c: c),
        NavaCard(
          padding: const EdgeInsets.all(NavaSpace.xl),
          child: Row(
            children: [
              Expanded(flex: 4, child: NoteDisplay(c: c)),
              const SizedBox(width: NavaSpace.xl),
              Expanded(
                flex: 5,
                child: ConstrainedBox(
                  constraints: const BoxConstraints(maxWidth: 520),
                  child: TunerGauge(readout: c.tuner, tolerance: c.tunerTolerance, warning: c.tunerWarning),
                ),
              ),
            ],
          ),
        ),
        const SizedBox(height: NavaSpace.lg),
        Row(
          children: [
            StartStopButton(c: c),
            const SizedBox(width: NavaSpace.lg),
            Expanded(child: _privacyNote(context)),
          ],
        ),
        if (advanced) ...[
          const SizedBox(height: NavaSpace.lg),
          _Panel(title: 'Waveform', child: WaveformView(samples: c.waveform, height: 110)),
          const SizedBox(height: NavaSpace.lg),
          _Panel(
            title: 'Pitch history',
            child: PitchHistoryChart(readings: c.readings, events: c.events, current: c.currentNote, height: 220),
          ),
        ],
      ],
    );
    if (!advanced) return main;
    return Row(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Expanded(child: main),
        SizedBox(
          width: 360,
          child: ListView(
            padding: const EdgeInsets.fromLTRB(0, NavaSpace.xl, NavaSpace.xl, NavaSpace.xl),
            children: [
              _Panel(
                title: 'Input',
                child: Column(
                  children: [
                    AlgorithmSelector(c: c),
                    const SizedBox(height: NavaSpace.md),
                    MicrophoneSelector(c: c),
                  ],
                ),
              ),
              const SizedBox(height: NavaSpace.lg),
              _Panel(title: 'Signal', child: LiveMetrics(c: c)),
              const SizedBox(height: NavaSpace.lg),
              _Panel(title: 'Note events', child: NoteEventList(c: c)),
              const SizedBox(height: NavaSpace.lg),
              _Panel(title: 'Diagnostics', child: DiagnosticsTable(c: c)),
            ],
          ),
        ),
      ],
    );
  }
}

// =============================================================================
// Tablet
// =============================================================================

class _TabletBody extends StatelessWidget {
  const _TabletBody({required this.c});
  final PitchLabController c;

  @override
  Widget build(BuildContext context) {
    final advanced = c.mode == PitchLabMode.advanced;
    return LayoutBuilder(
      builder: (context, box) {
        final twoColumns = box.maxWidth >= 840 && advanced;
        final tuner = NavaCard(
          padding: const EdgeInsets.all(NavaSpace.lg),
          child: Column(
            children: [
              NoteDisplay(c: c, large: false),
              const SizedBox(height: NavaSpace.lg),
              TunerGauge(readout: c.tuner, tolerance: c.tunerTolerance, warning: c.tunerWarning, compact: true),
              const SizedBox(height: NavaSpace.lg),
              StartStopButton(c: c, expanded: true),
              const SizedBox(height: NavaSpace.sm),
              _privacyNote(context),
            ],
          ),
        );
        final charts = <Widget>[
          _Panel(title: 'Signal', child: LiveMetrics(c: c)),
          const SizedBox(height: NavaSpace.lg),
          _Panel(title: 'Waveform', child: WaveformView(samples: c.waveform)),
          const SizedBox(height: NavaSpace.lg),
          _Panel(
            title: 'Pitch history',
            child: PitchHistoryChart(readings: c.readings, events: c.events, current: c.currentNote),
          ),
        ];
        final settings = Card.outlined(
          clipBehavior: Clip.antiAlias,
          child: ExpansionTile(
            key: const ValueKey('pitch-advanced-settings'),
            title: const Text('Advanced settings and diagnostics'),
            childrenPadding: const EdgeInsets.fromLTRB(NavaSpace.lg, 0, NavaSpace.lg, NavaSpace.lg),
            children: [
              AlgorithmSelector(c: c),
              const SizedBox(height: NavaSpace.md),
              MicrophoneSelector(c: c),
              const SizedBox(height: NavaSpace.lg),
              NoteEventList(c: c),
              const Divider(height: NavaSpace.xl),
              DiagnosticsTable(c: c),
            ],
          ),
        );
        if (twoColumns) {
          return ListView(
            padding: const EdgeInsets.all(NavaSpace.xl),
            children: [
              PitchProblemBanner(c: c),
              Row(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  Expanded(flex: 5, child: tuner),
                  const SizedBox(width: NavaSpace.lg),
                  Expanded(flex: 6, child: Column(children: charts)),
                ],
              ),
              const SizedBox(height: NavaSpace.lg),
              settings,
            ],
          );
        }
        return ListView(
          padding: const EdgeInsets.all(NavaSpace.xl),
          children: [
            PitchProblemBanner(c: c),
            Center(child: ConstrainedBox(constraints: const BoxConstraints(maxWidth: 640), child: tuner)),
            if (advanced) ...[const SizedBox(height: NavaSpace.lg), ...charts, const SizedBox(height: NavaSpace.lg), settings],
          ],
        );
      },
    );
  }
}

// =============================================================================
// Mobile
// =============================================================================

class _MobileBody extends StatelessWidget {
  const _MobileBody({required this.c});
  final PitchLabController c;

  @override
  Widget build(BuildContext context) {
    final advanced = c.mode == PitchLabMode.advanced;
    return ListView(
      padding: const EdgeInsets.fromLTRB(NavaSpace.lg, NavaSpace.md, NavaSpace.lg, NavaSpace.xl),
      children: [
        PitchProblemBanner(c: c),
        NoteDisplay(c: c),
        const SizedBox(height: NavaSpace.lg),
        TunerGauge(readout: c.tuner, tolerance: c.tunerTolerance, warning: c.tunerWarning, compact: true),
        if (advanced || c.showWaveformOnMobile) ...[
          const SizedBox(height: NavaSpace.lg),
          WaveformView(samples: c.waveform, height: 72),
        ],
        const SizedBox(height: NavaSpace.lg),
        _privacyNote(context),
        if (advanced) ...[
          const SizedBox(height: NavaSpace.md),
          Card.outlined(
            clipBehavior: Clip.antiAlias,
            child: ExpansionTile(
              key: const ValueKey('pitch-advanced-info'),
              title: const Text('Advanced information'),
              initiallyExpanded: true,
              childrenPadding: const EdgeInsets.fromLTRB(NavaSpace.md, 0, NavaSpace.md, NavaSpace.md),
              children: [
                AlgorithmSelector(c: c),
                const SizedBox(height: NavaSpace.md),
                LiveMetrics(c: c),
                const SizedBox(height: NavaSpace.md),
                PitchHistoryChart(readings: c.readings, events: c.events, current: c.currentNote, height: 150),
              ],
            ),
          ),
          const SizedBox(height: NavaSpace.sm),
          Card.outlined(
            clipBehavior: Clip.antiAlias,
            child: ExpansionTile(
              title: const Text('Notes and diagnostics'),
              childrenPadding: const EdgeInsets.fromLTRB(NavaSpace.md, 0, NavaSpace.md, NavaSpace.md),
              children: [
                MicrophoneSelector(c: c),
                const SizedBox(height: NavaSpace.md),
                NoteEventList(c: c),
                const Divider(height: NavaSpace.xl),
                DiagnosticsTable(c: c),
              ],
            ),
          ),
        ],
      ],
    );
  }
}

class _MobileStartBar extends StatelessWidget {
  const _MobileStartBar({required this.c});
  final PitchLabController c;

  @override
  Widget build(BuildContext context) => Material(
    color: Theme.of(context).colorScheme.surfaceContainerLow,
    child: SafeArea(
      top: false,
      child: Padding(
        padding: const EdgeInsets.fromLTRB(NavaSpace.lg, NavaSpace.sm, NavaSpace.lg, NavaSpace.sm),
        child: StartStopButton(c: c, expanded: true),
      ),
    ),
  );
}

/// Platform note for the about text of the Lab (desktop builds under WSL).
String pitchPlatformNote() {
  try {
    if (Platform.isLinux && Platform.environment.containsKey('WSL_DISTRO_NAME')) {
      return 'WSL: the microphone is reached through WSLg (PulseAudio "RDP Source"). '
          'Windows must allow microphone access for the WSL host; latency is higher than native Linux.';
    }
  } catch (_) {}
  return '';
}

/// Export entry (used by the menus).
Future<void> showPitchExportMenu(BuildContext context, PitchLabController c) async {
  final kind = await showModalBottomSheet<PitchExportKind>(
    context: context,
    showDragHandle: true,
    builder: (sheet) => SafeArea(
      child: Column(
        mainAxisSize: MainAxisSize.min,
        children: [
          const ListTile(
            title: Text('Export results'),
            subtitle: Text('Measurements only: no audio is exported.'),
          ),
          for (final k in PitchExportKind.values)
            ListTile(
              key: ValueKey('pitch-export-${k.name}'),
              leading: Icon(k == PitchExportKind.json ? Icons.data_object_rounded : Icons.table_chart_outlined),
              title: Text(k.label),
              onTap: () => Navigator.pop(sheet, k),
            ),
        ],
      ),
    ),
  );
  if (kind == null || !context.mounted) return;
  await savePitchExport(context, c, kind);
}
