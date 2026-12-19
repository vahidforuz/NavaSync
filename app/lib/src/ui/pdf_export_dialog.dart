// Step 21.5: the Export PDF dialog. Desktop and tablet: a dialog with the
// options beside (or above) the preview; mobile: a full-screen page with the
// options first and the preview below. Actions: Preview, Save, Share, Print,
// Cancel.

import 'dart:async';
import 'dart:io';
import 'dart:ui' as ui;

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import '../export/pdf_export.dart';
import '../export/pdf_export_options.dart';
import '../export/pdf_platform.dart';
import '../native/engine.dart';
import '../state/app_state.dart';
import 'responsive/form_factor.dart';
import 'responsive/responsive_scope.dart';

/// Opens the Export PDF dialog for [state]'s digital score.
Future<void> showPdfExportDialog(BuildContext context, AppState state) {
  final exporter = PdfExporter(state);
  if (!exporter.canExport) {
    ScaffoldMessenger.of(context).showSnackBar(
      const SnackBar(
        content: Text(
          'Export PDF needs the digital score: recognise the page up to durations and show the digital score first.',
        ),
      ),
    );
    return Future.value();
  }
  final form = ResponsiveScope.of(context);
  final page = _PdfExportPage(exporter: exporter, form: form);
  return form == FormFactor.mobile
      ? Navigator.of(context).push(
          MaterialPageRoute<void>(fullscreenDialog: true, builder: (_) => page),
        )
      : showDialog<void>(
          context: context,
          builder: (_) => Dialog(
            insetPadding: const EdgeInsets.all(24),
            clipBehavior: Clip.antiAlias,
            child: ConstrainedBox(
              constraints: const BoxConstraints(maxWidth: 1080, maxHeight: 820),
              child: page,
            ),
          ),
        );
}

class _PdfExportPage extends StatefulWidget {
  const _PdfExportPage({required this.exporter, required this.form});
  final PdfExporter exporter;
  final FormFactor form;

  @override
  State<_PdfExportPage> createState() => _PdfExportPageState();
}

class _PdfExportPageState extends State<_PdfExportPage> {
  static const _platform = PdfPlatform();
  late PdfExportOptions _o;
  late final TextEditingController _name, _title, _composer, _range;

  PdfExportPlan? _plan;
  String? _previewPath;
  int _previewPage = 0, _previewCount = 0;
  ui.Image? _previewImage;
  List<String> _warnings = const [];
  String? _error;
  String? _busy; // what is running, for the progress line
  int _generation = 0;
  Timer? _debounce;

  @override
  void initState() {
    super.initState();
    final title = widget.exporter.defaultTitle();
    _o = PdfExportOptions(
      fileName: widget.exporter.defaultFileName(),
      title: title,
      includeTitle: title.isNotEmpty,
    );
    _name = TextEditingController(text: _o.fileName);
    _title = TextEditingController(text: _o.title);
    _composer = TextEditingController();
    _range = TextEditingController();
    _schedulePreview(immediately: true);
  }

  @override
  void dispose() {
    _debounce?.cancel();
    _generation++;
    _previewImage?.dispose();
    for (final c in [_name, _title, _composer, _range]) {
      c.dispose();
    }
    _deletePreview();
    super.dispose();
  }

  void _deletePreview() {
    final path = _previewPath;
    _previewPath = null;
    if (path != null) {
      try {
        File(path).parent.deleteSync(recursive: true);
      } on FileSystemException {
        // A temporary file: the system cleans it later.
      }
    }
  }

  void _update(PdfExportOptions o) {
    final content = !o.sameContent(_o);
    setState(() => _o = o);
    if (content) _schedulePreview();
  }

  void _schedulePreview({bool immediately = false}) {
    _debounce?.cancel();
    _debounce = Timer(
      immediately ? Duration.zero : const Duration(milliseconds: 600),
      _preview,
    );
  }

  /// Renders the export, writes it to a temporary PDF and shows its pages
  /// as the PDF reader draws them.
  Future<void> _preview() async {
    final gen = ++_generation;
    final invalid = _o.validate();
    if (invalid != null) {
      setState(() {
        _error = invalid;
        _plan = null;
      });
      return;
    }
    setState(() {
      _busy = 'Rendering the score…';
      _error = null;
    });
    try {
      final plan = await widget.exporter.prepare(_o);
      if (gen != _generation || !mounted) return;
      setState(() => _busy = 'Creating the PDF…');
      final (path, writerWarnings) = await widget.exporter.writeTemporary(plan);
      final count = await NativeEngine.pdfPageCount(path);
      if (gen != _generation || !mounted) {
        File(path).parent.deleteSync(recursive: true);
        return;
      }
      _deletePreview();
      _previewPath = path;
      _plan = plan;
      _previewCount = count;
      _previewPage = _previewPage.clamp(0, count - 1);
      _warnings = [...plan.warnings, ...writerWarnings];
      await _showPage(_previewPage, gen);
    } on PdfExportException catch (e) {
      if (gen == _generation && mounted) {
        setState(() {
          _error = e.message;
          _plan = null;
        });
      }
    } on EngineException catch (e) {
      if (gen == _generation && mounted) {
        setState(() => _error = 'The preview could not be shown: ${e.message}');
      }
    } on FileSystemException catch (e) {
      if (gen == _generation && mounted) {
        setState(
          () => _error = 'The preview could not be written: ${e.message}',
        );
      }
    } finally {
      if (gen == _generation && mounted) setState(() => _busy = null);
    }
  }

  Future<void> _showPage(int page, [int? gen]) async {
    final path = _previewPath;
    if (path == null || page < 0 || page >= _previewCount) return;
    final g = gen ?? _generation;
    final rgba = await NativeEngine.pdfPageImage(
      path,
      page,
      maxDimension: 1400,
    );
    final image = await decodeRgba(rgba);
    if (g != _generation || !mounted) {
      image.dispose();
      return;
    }
    setState(() {
      _previewImage?.dispose();
      _previewImage = image;
      _previewPage = page;
    });
  }

  bool get _ready =>
      _plan != null && _previewPath != null && _busy == null && _error == null;

  Future<void> _save() async {
    final plan = _plan;
    if (plan == null) return;
    final String? path;
    try {
      path = await _platform.chooseSavePath(_o.sanitizedFileName);
    } on UnimplementedError {
      _snack(
        'Saving is not available on this platform in this build: no system save dialog.',
      );
      return;
    } on Exception catch (e) {
      _snack('The save dialog could not be opened: $e');
      return;
    }
    if (path == null || !mounted) return;
    setState(() => _busy = 'Saving…');
    try {
      final warnings = await widget.exporter.write(
        PdfExportPlan(
          options: _o,
          svgPages: plan.svgPages,
          pageNumbers: plan.pageNumbers,
          totalPages: plan.totalPages,
          warnings: plan.warnings,
          annotationsPlaced: plan.annotationsPlaced,
        ),
        path,
      );
      // Android: copies the PDF to the document chosen in the system dialog.
      await _platform.finishSave(path);
      if (!mounted) return;
      _snack(
        warnings.isEmpty
            ? 'Saved ${plan.svgPages.length} page${plan.svgPages.length == 1 ? '' : 's'} to $path'
            : 'Saved to $path (${warnings.length} warning${warnings.length == 1 ? '' : 's'}: see the dialog)',
      );
      if (warnings.isEmpty) Navigator.of(context).pop();
    } on PdfExportException catch (e) {
      if (mounted) setState(() => _error = e.message);
    } on FileSystemException catch (e) {
      if (mounted) setState(() => _error = e.message);
    } finally {
      if (mounted) setState(() => _busy = null);
    }
  }

  Future<void> _print() async {
    final path = _previewPath;
    if (path == null) return;
    setState(() => _busy = 'Printing…');
    final r = await _platform.printPdf(path);
    if (!mounted) return;
    setState(() => _busy = null);
    _snack(r.message);
  }

  Future<void> _share() async {
    final path = _previewPath;
    if (path == null) return;
    final r = await _platform.sharePdf(path);
    if (mounted) _snack(r.message);
  }

  void _snack(String message) =>
      ScaffoldMessenger.maybeOf(context)
          ?.showSnackBar(SnackBar(content: Text(message)));

  @override
  Widget build(BuildContext context) {
    final mobile = widget.form == FormFactor.mobile;
    final options = _Options(
      o: _o,
      name: _name,
      title: _title,
      composer: _composer,
      range: _range,
      totalPages: _plan?.totalPages,
      onChanged: _update,
    );
    final preview = _Preview(
      image: _previewImage,
      page: _previewPage,
      count: _previewCount,
      busy: _busy,
      error: _error,
      onPage: (p) => _showPage(p),
      selectedPages: _plan?.pageNumbers,
    );
    final body = LayoutBuilder(
      builder: (context, c) {
        if (c.maxWidth >= 760) {
          return Row(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: [
              SizedBox(
                width: 360,
                child: SingleChildScrollView(
                  padding: const EdgeInsets.all(16),
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [options, _Warnings(_warnings)],
                  ),
                ),
              ),
              const VerticalDivider(width: 1),
              Expanded(child: preview),
            ],
          );
        }
        return ListView(
          padding: const EdgeInsets.all(16),
          children: [
            SizedBox(height: mobile ? 420 : 480, child: preview),
            const SizedBox(height: 12),
            _Warnings(_warnings),
            options,
          ],
        );
      },
    );
    final actions = _Actions(
      ready: _ready,
      busy: _busy != null,
      canPrint: _platform.canPrint,
      canShare: _platform.canShare,
      unavailable: _platform.unavailableOnMobile,
      onPreview: () => _schedulePreview(immediately: true),
      onSave: _save,
      onShare: _share,
      onPrint: _print,
      onCancel: () => Navigator.of(context).pop(),
    );
    return Shortcuts(
      shortcuts: const {
        SingleActivator(LogicalKeyboardKey.escape): DismissIntent(),
      },
      child: Scaffold(
        appBar: AppBar(
          title: const Text('Export PDF'),
          automaticallyImplyLeading: false,
          leading: mobile
              ? IconButton(
                  tooltip: 'Cancel',
                  icon: const Icon(Icons.close),
                  onPressed: () => Navigator.of(context).pop(),
                )
              : null,
          actions: [
            if (mobile)
              TextButton(
                onPressed: _ready ? _save : null,
                child: const Text('Save'),
              ),
          ],
        ),
        body: SafeArea(child: body),
        bottomNavigationBar: SafeArea(child: actions),
      ),
    );
  }
}

class _Options extends StatelessWidget {
  const _Options({
    required this.o,
    required this.name,
    required this.title,
    required this.composer,
    required this.range,
    required this.totalPages,
    required this.onChanged,
  });

  final PdfExportOptions o;
  final TextEditingController name, title, composer, range;
  final int? totalPages;
  final ValueChanged<PdfExportOptions> onChanged;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    Widget section(String text) => Padding(
      padding: const EdgeInsets.only(top: 16, bottom: 6),
      child: Text(text, style: theme.textTheme.titleSmall),
    );
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        TextField(
          controller: name,
          decoration: const InputDecoration(
            labelText: 'File name',
            suffixText: '.pdf',
            border: OutlineInputBorder(),
          ),
          onChanged: (v) => onChanged(o.copyWith(fileName: v)),
        ),
        const SizedBox(height: 6),
        Text(
          'You choose the destination folder when saving.',
          style: theme.textTheme.bodySmall,
        ),
        section('Export mode'),
        RadioGroup<PdfExportMode>(
          groupValue: o.mode,
          onChanged: (v) {
            if (v != null && v.available) onChanged(o.copyWith(mode: v));
          },
          child: Column(
            children: [
              for (final m in PdfExportMode.values)
                RadioListTile<PdfExportMode>(
                  contentPadding: EdgeInsets.zero,
                  dense: true,
                  value: m,
                  enabled: m.available,
                  title: Text(m.label),
                  subtitle: Text(
                    m.available
                        ? 'Engraved from the current musical data, with every edit.'
                        : PdfExportMode.unavailableReason,
                  ),
                ),
            ],
          ),
        ),
        section('Paper'),
        Row(
          children: [
            Expanded(
              child: DropdownButtonFormField<PaperSize>(
                initialValue: o.paper,
                decoration: const InputDecoration(
                  labelText: 'Size',
                  border: OutlineInputBorder(),
                ),
                items: [
                  for (final p in PaperSize.values)
                    DropdownMenuItem(value: p, child: Text(p.label)),
                ],
                onChanged: (v) => onChanged(o.copyWith(paper: v)),
              ),
            ),
            const SizedBox(width: 8),
            SegmentedButton<PdfOrientation>(
              showSelectedIcon: false,
              segments: const [
                ButtonSegment(
                  value: PdfOrientation.portrait,
                  icon: Icon(Icons.crop_portrait),
                  tooltip: 'Portrait',
                ),
                ButtonSegment(
                  value: PdfOrientation.landscape,
                  icon: Icon(Icons.crop_landscape),
                  tooltip: 'Landscape',
                ),
              ],
              selected: {o.orientation},
              onSelectionChanged: (v) =>
                  onChanged(o.copyWith(orientation: v.first)),
            ),
          ],
        ),
        _SliderRow(
          label: 'Margins',
          value: o.marginMm,
          min: PdfExportOptions.minMarginMm,
          max: PdfExportOptions.maxMarginMm,
          divisions: 35,
          text: '${o.marginMm.round()} mm',
          onChanged: (v) => onChanged(o.copyWith(marginMm: v.roundToDouble())),
        ),
        _SliderRow(
          label: 'Score scale',
          value: o.scalePercent.toDouble(),
          min: PdfExportOptions.minScale.toDouble(),
          max: PdfExportOptions.maxScale.toDouble(),
          divisions: 20,
          text: '${o.scalePercent}%',
          onChanged: (v) => onChanged(o.copyWith(scalePercent: v.round())),
        ),
        section('Content'),
        SwitchListTile(
          contentPadding: EdgeInsets.zero,
          dense: true,
          title: const Text('Title and composer'),
          value: o.includeTitle,
          onChanged: (v) => onChanged(o.copyWith(includeTitle: v)),
        ),
        if (o.includeTitle) ...[
          TextField(
            controller: title,
            decoration: const InputDecoration(
              labelText: 'Title',
              border: OutlineInputBorder(),
              isDense: true,
            ),
            onChanged: (v) => onChanged(o.copyWith(title: v)),
          ),
          const SizedBox(height: 8),
          TextField(
            controller: composer,
            decoration: const InputDecoration(
              labelText: 'Composer',
              border: OutlineInputBorder(),
              isDense: true,
            ),
            onChanged: (v) => onChanged(o.copyWith(composer: v)),
          ),
        ],
        SwitchListTile(
          contentPadding: EdgeInsets.zero,
          dense: true,
          title: const Text('Annotations'),
          subtitle: const Text(
            'Handwritten and typed annotations of the visible layers',
          ),
          value: o.includeAnnotations,
          onChanged: (v) => onChanged(o.copyWith(includeAnnotations: v)),
        ),
        SwitchListTile(
          contentPadding: EdgeInsets.zero,
          dense: true,
          title: const Text('Page numbers'),
          value: o.pageNumbers,
          onChanged: (v) => onChanged(o.copyWith(pageNumbers: v)),
        ),
        section('Pages'),
        SegmentedButton<PdfPageSelection>(
          segments: [
            ButtonSegment(
              value: PdfPageSelection.all,
              label: Text(
                totalPages == null ? 'All pages' : 'All ($totalPages)',
              ),
            ),
            const ButtonSegment(
              value: PdfPageSelection.range,
              label: Text('Selected'),
            ),
          ],
          selected: {o.pageSelection},
          onSelectionChanged: (v) =>
              onChanged(o.copyWith(pageSelection: v.first)),
        ),
        if (o.pageSelection == PdfPageSelection.range) ...[
          const SizedBox(height: 8),
          TextField(
            controller: range,
            decoration: const InputDecoration(
              labelText: 'Pages',
              hintText: 'e.g. 1-3, 5',
              border: OutlineInputBorder(),
              isDense: true,
            ),
            keyboardType: TextInputType.text,
            onChanged: (v) => onChanged(o.copyWith(pageRange: v)),
          ),
        ],
        const SizedBox(height: 8),
      ],
    );
  }
}

class _SliderRow extends StatelessWidget {
  const _SliderRow({
    required this.label,
    required this.value,
    required this.min,
    required this.max,
    required this.divisions,
    required this.text,
    required this.onChanged,
  });
  final String label, text;
  final double value, min, max;
  final int divisions;
  final ValueChanged<double> onChanged;

  @override
  Widget build(BuildContext context) => Padding(
    padding: const EdgeInsets.only(top: 8),
    child: Row(
      children: [
        SizedBox(width: 92, child: Text(label)),
        Expanded(
          child: Slider(
            value: value.clamp(min, max),
            min: min,
            max: max,
            divisions: divisions,
            label: text,
            onChanged: onChanged,
          ),
        ),
        SizedBox(width: 56, child: Text(text, textAlign: TextAlign.end)),
      ],
    ),
  );
}

class _Preview extends StatelessWidget {
  const _Preview({
    required this.image,
    required this.page,
    required this.count,
    required this.busy,
    required this.error,
    required this.onPage,
    required this.selectedPages,
  });
  final ui.Image? image;
  final int page, count;
  final String? busy, error;
  final ValueChanged<int> onPage;
  final List<int>? selectedPages;

  @override
  Widget build(BuildContext context) {
    final theme = Theme.of(context);
    final scorePage = selectedPages != null && page < selectedPages!.length
        ? selectedPages![page]
        : page + 1;
    return ColoredBox(
      color: theme.colorScheme.surfaceContainerHighest,
      child: Column(
        children: [
          if (busy != null) const LinearProgressIndicator(minHeight: 2),
          Expanded(
            child: Padding(
              padding: const EdgeInsets.all(16),
              child: Center(
                child: error != null
                    ? Semantics(
                        liveRegion: true,
                        child: Text(
                          error!,
                          textAlign: TextAlign.center,
                          style: TextStyle(color: theme.colorScheme.error),
                        ),
                      )
                    : image == null
                    ? Text(busy ?? 'Preparing the preview…')
                    : Semantics(
                        label: 'PDF preview, page ${page + 1} of $count',
                        image: true,
                        child: InteractiveViewer(
                          maxScale: 6,
                          child: DecoratedBox(
                            decoration: const BoxDecoration(
                              color: Colors.white,
                              boxShadow: [
                                BoxShadow(blurRadius: 6, color: Colors.black26),
                              ],
                            ),
                            child: RawImage(image: image, fit: BoxFit.contain),
                          ),
                        ),
                      ),
              ),
            ),
          ),
          if (count > 0 && error == null)
            Padding(
              padding: const EdgeInsets.only(bottom: 8),
              child: Row(
                mainAxisAlignment: MainAxisAlignment.center,
                children: [
                  IconButton(
                    tooltip: 'Previous page',
                    onPressed: page > 0 ? () => onPage(page - 1) : null,
                    icon: const Icon(Icons.chevron_left),
                  ),
                  Text(
                    'PDF page ${page + 1} of $count'
                    '${scorePage != page + 1 ? ' (score page $scorePage)' : ''}',
                  ),
                  IconButton(
                    tooltip: 'Next page',
                    onPressed: page + 1 < count ? () => onPage(page + 1) : null,
                    icon: const Icon(Icons.chevron_right),
                  ),
                ],
              ),
            ),
        ],
      ),
    );
  }
}

class _Warnings extends StatelessWidget {
  const _Warnings(this.warnings);
  final List<String> warnings;

  @override
  Widget build(BuildContext context) {
    if (warnings.isEmpty) return const SizedBox.shrink();
    final theme = Theme.of(context);
    return Card(
      color: theme.colorScheme.tertiaryContainer,
      margin: const EdgeInsets.only(bottom: 12),
      child: Padding(
        padding: const EdgeInsets.all(12),
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            Row(
              children: [
                Icon(
                  Icons.warning_amber,
                  size: 18,
                  color: theme.colorScheme.onTertiaryContainer,
                ),
                const SizedBox(width: 6),
                Text('Check before saving', style: theme.textTheme.titleSmall),
              ],
            ),
            for (final w in warnings)
              Padding(
                padding: const EdgeInsets.only(top: 6),
                child: Text('• $w', style: theme.textTheme.bodySmall),
              ),
          ],
        ),
      ),
    );
  }
}

class _Actions extends StatelessWidget {
  const _Actions({
    required this.ready,
    required this.busy,
    required this.canPrint,
    required this.canShare,
    required this.unavailable,
    required this.onPreview,
    required this.onSave,
    required this.onShare,
    required this.onPrint,
    required this.onCancel,
  });
  final bool ready, busy, canPrint, canShare;
  final String unavailable;
  final VoidCallback onPreview, onSave, onShare, onPrint, onCancel;

  @override
  Widget build(BuildContext context) => Material(
    elevation: 2,
    child: Padding(
      padding: const EdgeInsets.symmetric(horizontal: 12, vertical: 8),
      child: Wrap(
        alignment: WrapAlignment.end,
        spacing: 8,
        runSpacing: 4,
        children: [
          TextButton(onPressed: onCancel, child: const Text('Cancel')),
          OutlinedButton.icon(
            onPressed: busy ? null : onPreview,
            icon: const Icon(Icons.refresh),
            label: const Text('Preview'),
          ),
          Tooltip(
            message: canShare
                ? 'Open the PDF in the system viewer to send it'
                : unavailable,
            child: OutlinedButton.icon(
              onPressed: ready && canShare ? onShare : null,
              icon: const Icon(Icons.share),
              label: const Text('Share'),
            ),
          ),
          Tooltip(
            message: canPrint ? 'Print on the default printer' : unavailable,
            child: OutlinedButton.icon(
              onPressed: ready && canPrint ? onPrint : null,
              icon: const Icon(Icons.print),
              label: const Text('Print'),
            ),
          ),
          FilledButton.icon(
            onPressed: ready ? onSave : null,
            icon: const Icon(Icons.save_alt),
            label: const Text('Save'),
          ),
        ],
      ),
    ),
  );
}
