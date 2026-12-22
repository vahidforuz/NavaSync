// Step 23.7: export of Pitch Detection Lab results for analysis and
// algorithm comparison. Only measurements are exported (frame estimates,
// note events, settings, statistics): never audio.

import 'dart:convert';

import 'pitch_models.dart';

enum PitchExportKind {
  json('Diagnostics (JSON)', 'json', 'application/json'),
  framesCsv('Pitch frames (CSV)', 'csv', 'text/csv'),
  eventsCsv('Note events (CSV)', 'csv', 'text/csv');

  const PitchExportKind(this.label, this.extension, this.mimeType);
  final String label, extension, mimeType;
}

/// Suggested file name, e.g. maestrovision-pitch-frames-20261220-143005.csv.
String pitchExportFileName(PitchExportKind kind, DateTime at) {
  String two(int v) => v.toString().padLeft(2, '0');
  final stamp =
      '${at.year}${two(at.month)}${two(at.day)}-${two(at.hour)}${two(at.minute)}${two(at.second)}';
  final what = switch (kind) {
    PitchExportKind.json => 'diagnostics',
    PitchExportKind.framesCsv => 'frames',
    PitchExportKind.eventsCsv => 'notes',
  };
  return 'maestrovision-pitch-$what-$stamp.${kind.extension}';
}

/// The complete diagnostic record as JSON (format navasync.pitch_lab/1).
String pitchExportJson({
  required DateTime exportedAt,
  required PitchSettings settings,
  required List<PitchReading> readings,
  required List<NoteEventRecord> events,
  Map<String, dynamic> engine = const {},
  String platform = '',
  String inputDevice = '',
  double tunerTolerance = 5,
  bool truncated = false,
}) {
  final doc = {
    'format': 'navasync.pitch_lab/1',
    'exportedAt': exportedAt.toIso8601String(),
    'platform': platform,
    'inputDevice': inputDevice,
    'note':
        'Frame timestamps are the centre of the analysis window in ms since '
        'listening started. Note onsets and offsets are experimental. No '
        'audio is included.',
    'truncatedHistory': truncated,
    'tunerToleranceCents': tunerTolerance,
    'settings': settings.toJson(),
    'engine': engine,
    'summary': PitchSummary.of(readings).toJson(),
    'noteEvents': [for (final e in events) e.toJson()],
    'frames': [for (final r in readings) r.toJson()],
  };
  return const JsonEncoder.withIndent('  ').convert(doc);
}

const _frameColumns = [
  'index',
  'timestamp_ms',
  'status',
  'voiced',
  'frequency_hz',
  'raw_frequency_hz',
  'midi_note',
  'note_name',
  'octave',
  'cents',
  'confidence',
  'level_db',
  'noise_floor_db',
  'clipped',
  'octave_corrected',
  'processing_ms',
  'estimated_latency_ms',
  'algorithm',
];

String pitchFramesCsv(List<PitchReading> readings) {
  final b = StringBuffer()..writeln(_frameColumns.join(','));
  for (final r in readings) {
    b.writeln(
      [
        r.index,
        r.timestampMs.toStringAsFixed(2),
        r.status.key,
        r.voiced ? 1 : 0,
        r.voiced ? r.frequencyHz.toStringAsFixed(3) : '',
        r.rawFrequencyHz > 0 ? r.rawFrequencyHz.toStringAsFixed(3) : '',
        r.voiced ? r.midi : '',
        r.voiced ? _csv(r.noteName) : '',
        r.voiced ? r.octave : '',
        r.voiced ? r.cents.toStringAsFixed(2) : '',
        r.confidence.toStringAsFixed(4),
        r.levelDb.toStringAsFixed(2),
        r.noiseFloorDb.toStringAsFixed(2),
        r.clipped ? 1 : 0,
        r.octaveCorrected ? 1 : 0,
        r.processingMs.toStringAsFixed(4),
        r.latencyMs >= 0 ? r.latencyMs.toStringAsFixed(2) : '',
        r.algorithm.key,
      ].join(','),
    );
  }
  return b.toString();
}

const _eventColumns = [
  'id',
  'note_name',
  'midi_note',
  'octave',
  'onset_ms',
  'offset_ms',
  'duration_ms',
  'average_frequency_hz',
  'average_confidence',
  'average_cents',
  'pitch_stability_cents',
  'peak_level_db',
  'frames',
  'reattack',
];

String pitchEventsCsv(List<NoteEventRecord> events) {
  final b = StringBuffer()..writeln(_eventColumns.join(','));
  for (final e in events) {
    b.writeln(
      [
        e.id,
        _csv(e.noteName),
        e.midi,
        e.octave,
        e.onsetMs.toStringAsFixed(1),
        e.offsetMs.toStringAsFixed(1),
        e.durationMs.toStringAsFixed(1),
        e.averageFrequencyHz.toStringAsFixed(3),
        e.averageConfidence.toStringAsFixed(4),
        e.averageCents.toStringAsFixed(2),
        e.stabilityCents.toStringAsFixed(2),
        e.peakLevelDb.toStringAsFixed(2),
        e.frameCount,
        e.reattack ? 1 : 0,
      ].join(','),
    );
  }
  return b.toString();
}

/// RFC 4180 quoting where needed (note names never need it, but keep the
/// writer safe for any text).
String _csv(String s) =>
    s.contains(RegExp(r'[",\r\n]')) ? '"${s.replaceAll('"', '""')}"' : s;
