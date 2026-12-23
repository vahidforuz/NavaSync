// ignore_for_file: library_private_types_in_public_api
// Raw Dart FFI declarations of the NavaSync C ABI
// (bindings/c_api/include/navasync/navasync_c.h). Keep in sync with the
// header; NavaSyncBindings.abiVersion is checked at load time.

import 'dart:ffi';

import 'package:ffi/ffi.dart';

/// Version of the C ABI these bindings were written for (NS_ABI_VERSION).
const int kExpectedAbiVersion =
    16; // 5: ledger lines (stage 13, views 19-20, JSON 21-25, recalculation)
// 6: pitch interpretation (stage 14, view 21, JSON 26-29, note pitch,
//    pitch correction, recalculation)
// 7: augmentation dots and durations (stage 15, views 22-23, JSON 30-35,
//    event duration, duration correction, recalculation)
// 8: MusicXML preview (step 16.5: preview_musicxml, export_preview)
// 9: SVG rendering (step 16.5.2: render_preview, rendered_page_count,
//    rendered_svg, rendered_json, export_rendered_preview)
// 10: musical editing of the digital score (step 16.6: music_edit)
// 11: metronome musical clock, pause/resume, score follow plan
// 12: PDF export (step 21.5: session_render_export, pdf_write,
//     pdf_file_page_count, pdf_render_file_page)
// 13: microphone pitch detection (step 23: ns_pitch_*; bound in
//     lib/src/pitch/native_pitch.dart; additive)
// 14: real-time performance evaluation (step 24: ns_practice_*; bound in
//     lib/src/practice/native_practice.dart; additive)
// 15: blank score creation and page management (ns_session_pages; additive)
// 16: selectable evaluation criteria (step 24.5: ns_practice_config grew)

/// ns_status values.
abstract final class NsStatus {
  static const ok = 0;
  static const invalidArgument = 1;
  static const io = 2;
  static const unsupported = 3;
  static const processing = 4;
  static const cancelled = 5;
  static const state = 6;
  static const internal = 7;
}

/// ns_image.
final class NsImage extends Struct {
  @Int32()
  external int width;
  @Int32()
  external int height;
  @Int32()
  external int stride;
  external Pointer<Uint8> pixels;
}

/// Opaque ns_session.
final class NsSession extends Opaque {}

typedef _IntVoidC = Int32 Function();
typedef _IntVoid = int Function();
typedef _StrVoidC = Pointer<Utf8> Function();
typedef _StrVoid = Pointer<Utf8> Function();
typedef _FreeStrC = Void Function(Pointer<Utf8>);
typedef _FreeStr = void Function(Pointer<Utf8>);
typedef _FreeImgC = Void Function(Pointer<NsImage>);
typedef _FreeImg = void Function(Pointer<NsImage>);
typedef _SetLevelC = Void Function(Int32);
typedef _SetLevel = void Function(int);
typedef _CreateC = Pointer<NsSession> Function();
typedef _Create = Pointer<NsSession> Function();
typedef _SessC = Void Function(Pointer<NsSession>);
typedef _Sess = void Function(Pointer<NsSession>);
typedef _SessStatusC = Int32 Function(Pointer<NsSession>);
typedef _SessStatus = int Function(Pointer<NsSession>);
typedef _SessStrC = Int32 Function(Pointer<NsSession>, Pointer<Utf8>);
typedef _SessStr = int Function(Pointer<NsSession>, Pointer<Utf8>);
typedef _SessStrStrC = Int32 Function(
  Pointer<NsSession>,
  Pointer<Utf8>,
  Pointer<Utf8>,
);
typedef _SessStrStr = int Function(
  Pointer<NsSession>,
  Pointer<Utf8>,
  Pointer<Utf8>,
);
typedef _Run3C = Int32 Function(Pointer<NsSession>, Int32, Int32, Int32);
typedef _Run3 = int Function(Pointer<NsSession>, int, int, int);
typedef _State2C = Int32 Function(Pointer<NsSession>, Int32, Int32);
typedef _State2 = int Function(Pointer<NsSession>, int, int);
typedef _PageC = Int32 Function(Pointer<NsSession>, Int32);
typedef _Page = int Function(Pointer<NsSession>, int);
typedef _ProgressC = Int32 Function(
  Pointer<NsSession>,
  Pointer<Int32>,
  Pointer<Int32>,
);
typedef _Progress = int Function(
  Pointer<NsSession>,
  Pointer<Int32>,
  Pointer<Int32>,
);
typedef _JsonC = Pointer<Utf8> Function(Pointer<NsSession>, Int32, Int32);
typedef _Json = Pointer<Utf8> Function(Pointer<NsSession>, int, int);
typedef _ImageC = Int32 Function(
  Pointer<NsSession>,
  Int32,
  Int32,
  Int32,
  Pointer<NsImage>,
);
typedef _Image = int Function(
  Pointer<NsSession>,
  int,
  int,
  int,
  Pointer<NsImage>,
);
typedef _ThumbC = Int32 Function(
  Pointer<NsSession>,
  Int32,
  Int32,
  Pointer<NsImage>,
);
typedef _Thumb = int Function(Pointer<NsSession>, int, int, Pointer<NsImage>);
typedef _EditC = Int32 Function(
  Pointer<NsSession>,
  Int32,
  Pointer<Utf8>,
  Pointer<Pointer<Utf8>>,
);
typedef _Edit = int Function(
  Pointer<NsSession>,
  int,
  Pointer<Utf8>,
  Pointer<Pointer<Utf8>>,
);
typedef _PagesC = Int32 Function(
  Pointer<NsSession>,
  Pointer<Utf8>,
  Pointer<Pointer<Utf8>>,
);
typedef _Pages = int Function(
  Pointer<NsSession>,
  Pointer<Utf8>,
  Pointer<Pointer<Utf8>>,
);
typedef _ExportPreviewC = Int32 Function(
  Pointer<NsSession>,
  Int32,
  Pointer<Utf8>,
  Pointer<Utf8>,
);
typedef _ExportPreview = int Function(
  Pointer<NsSession>,
  int,
  Pointer<Utf8>,
  Pointer<Utf8>,
);
typedef _RenderedC = Int32 Function(
  Pointer<NsSession>,
  Int32,
  Pointer<Pointer<Utf8>>,
);
typedef _Rendered = int Function(Pointer<NsSession>, int, Pointer<Pointer<Utf8>>);
typedef _UndoC = Int32 Function(
  Pointer<NsSession>,
  Int32,
  Pointer<Pointer<Utf8>>,
);
typedef _Undo = int Function(Pointer<NsSession>, int, Pointer<Pointer<Utf8>>);
typedef _RecalcLedgerC = Int32 Function(
  Pointer<NsSession>,
  Int32,
  Int32,
  Pointer<Pointer<Utf8>>,
);
typedef _RecalcLedger = int Function(
  Pointer<NsSession>,
  int,
  int,
  Pointer<Pointer<Utf8>>,
);
typedef _NotePitchC = Pointer<Utf8> Function(
  Pointer<NsSession>,
  Int32,
  Pointer<Utf8>,
);
typedef _NotePitch = Pointer<Utf8> Function(
  Pointer<NsSession>,
  int,
  Pointer<Utf8>,
);
typedef _ImportC = Int32 Function(Pointer<NsSession>, Int32, Pointer<Utf8>);
typedef _Import = int Function(Pointer<NsSession>, int, Pointer<Utf8>);
typedef _DiscardC = Int32 Function(Pointer<NsSession>, Int32);
typedef _Discard = int Function(Pointer<NsSession>, int);
typedef _AssistC = Pointer<Utf8> Function(
  Pointer<NsSession>,
  Int32,
  Pointer<Utf8>,
);
typedef _Assist = Pointer<Utf8> Function(
  Pointer<NsSession>,
  int,
  Pointer<Utf8>,
);
typedef _ExportC = Int32 Function(
  Pointer<NsSession>,
  Int32,
  Pointer<Utf8>,
  Int32,
  Int32,
);
typedef _Export = int Function(
  Pointer<NsSession>,
  int,
  Pointer<Utf8>,
  int,
  int,
);
typedef _ContextAtC = Pointer<Utf8> Function(
  Pointer<NsSession>,
  Int32,
  Int32,
  Pointer<Utf8>,
  Double,
);
typedef _ContextAt = Pointer<Utf8> Function(
  Pointer<NsSession>,
  int,
  int,
  Pointer<Utf8>,
  double,
);
typedef _ExportDocumentC = Int32 Function(
  Pointer<NsSession>,
  Pointer<Utf8>,
  Int32,
  Int32,
);
typedef _ExportDocument = int Function(
  Pointer<NsSession>,
  Pointer<Utf8>,
  int,
  int,
);

typedef _PdfWriteC = Int32 Function(
  Pointer<Utf8>,
  Pointer<Pointer<Utf8>>,
  Int32,
  Pointer<Utf8>,
  Pointer<Pointer<Utf8>>,
);
typedef _PdfWrite = int Function(
  Pointer<Utf8>,
  Pointer<Pointer<Utf8>>,
  int,
  Pointer<Utf8>,
  Pointer<Pointer<Utf8>>,
);
typedef _PdfCountC = Int32 Function(Pointer<Utf8>);
typedef _PdfCount = int Function(Pointer<Utf8>);
typedef _PdfRenderC = Int32 Function(
  Pointer<Utf8>,
  Int32,
  Int32,
  Pointer<NsImage>,
);
typedef _PdfRender = int Function(Pointer<Utf8>, int, int, Pointer<NsImage>);

/// Function pointers of one loaded libnavasync_c.
class NavaSyncBindings {
  NavaSyncBindings(this.library)
    : abiVersion = library.lookupFunction<_IntVoidC, _IntVoid>(
        'ns_abi_version',
      ),
      engineVersion = library.lookupFunction<_StrVoidC, _StrVoid>(
        'ns_engine_version',
      ),
      pdfSupported = library.lookupFunction<_IntVoidC, _IntVoid>(
        'ns_pdf_supported',
      ),
      lastError = library.lookupFunction<_StrVoidC, _StrVoid>('ns_last_error'),
      stringFree = library.lookupFunction<_FreeStrC, _FreeStr>(
        'ns_string_free',
      ),
      imageFree = library.lookupFunction<_FreeImgC, _FreeImg>('ns_image_free'),
      logDrain = library.lookupFunction<_StrVoidC, _StrVoid>('ns_log_drain'),
      logSetLevel = library.lookupFunction<_SetLevelC, _SetLevel>(
        'ns_log_set_level',
      ),
      sessionCreate = library.lookupFunction<_CreateC, _Create>(
        'ns_session_create',
      ),
      sessionDestroy = library.lookupFunction<_SessC, _Sess>(
        'ns_session_destroy',
      ),
      sessionOpen = library.lookupFunction<_SessStrC, _SessStr>(
        'ns_session_open',
      ),
      sessionClose = library.lookupFunction<_SessStatusC, _SessStatus>(
        'ns_session_close',
      ),
      sessionPageCount = library.lookupFunction<_SessStatusC, _SessStatus>(
        'ns_session_page_count',
      ),
      sessionSetParameter = library.lookupFunction<_SessStrStrC, _SessStrStr>(
        'ns_session_set_parameter',
      ),
      sessionResetParameters = library
          .lookupFunction<_SessStatusC, _SessStatus>(
            'ns_session_reset_parameters',
          ),
      sessionRun = library.lookupFunction<_Run3C, _Run3>('ns_session_run'),
      sessionCancel = library.lookupFunction<_SessC, _Sess>(
        'ns_session_cancel',
      ),
      sessionInvalidate = library.lookupFunction<_Run3C, _Run3>(
        'ns_session_invalidate',
      ),
      sessionStageState = library.lookupFunction<_State2C, _State2>(
        'ns_session_stage_state',
      ),
      sessionProgress = library.lookupFunction<_ProgressC, _Progress>(
        'ns_session_progress',
      ),
      sessionJson = library.lookupFunction<_JsonC, _Json>('ns_session_json'),
      sessionImage = library.lookupFunction<_ImageC, _Image>(
        'ns_session_image',
      ),
      sessionThumbnail = library.lookupFunction<_ThumbC, _Thumb>(
        'ns_session_thumbnail',
      ),
      sessionExport = library.lookupFunction<_ExportC, _Export>(
        'ns_session_export',
      ),
      sessionContextAt = library.lookupFunction<_ContextAtC, _ContextAt>(
        'ns_session_context_at',
      ),
      sessionRecalculateContext = library.lookupFunction<_PageC, _Page>(
        'ns_session_recalculate_context',
      ),
      sessionRecalculateLedgerLines = library
          .lookupFunction<_RecalcLedgerC, _RecalcLedger>(
            'ns_session_recalculate_ledger_lines',
          ),
      sessionNotePitch = library.lookupFunction<_NotePitchC, _NotePitch>(
        'ns_session_note_pitch',
      ),
      sessionPitchCorrection = library.lookupFunction<_EditC, _Edit>(
        'ns_session_pitch_correction',
      ),
      sessionRecalculatePitches = library.lookupFunction<_UndoC, _Undo>(
        'ns_session_recalculate_pitches',
      ),
      sessionEventDuration = library.lookupFunction<_NotePitchC, _NotePitch>(
        'ns_session_event_duration',
      ),
      sessionDurationCorrection = library.lookupFunction<_EditC, _Edit>(
        'ns_session_duration_correction',
      ),
      sessionMusicEdit = library.lookupFunction<_EditC, _Edit>(
        'ns_session_music_edit',
      ),
      sessionPages = library.lookupFunction<_PagesC, _Pages>(
        'ns_session_pages',
      ),
      sessionRecalculateDurations = library.lookupFunction<_UndoC, _Undo>(
        'ns_session_recalculate_durations',
      ),
      sessionPreviewMusicXml = library.lookupFunction<_EditC, _Edit>(
        'ns_session_preview_musicxml',
      ),
      sessionExportPreview = library
          .lookupFunction<_ExportPreviewC, _ExportPreview>(
            'ns_session_export_preview',
          ),
      sessionRenderPreview = library.lookupFunction<_EditC, _Edit>(
        'ns_session_render_preview',
      ),
      sessionRenderedPageCount = library
          .lookupFunction<_SessStatusC, _SessStatus>(
            'ns_session_rendered_page_count',
          ),
      sessionRenderedSvg = library.lookupFunction<_RenderedC, _Rendered>(
        'ns_session_rendered_svg',
      ),
      sessionRenderedJson = library.lookupFunction<_RenderedC, _Rendered>(
        'ns_session_rendered_json',
      ),
      sessionExportRenderedPreview = library
          .lookupFunction<_ExportPreviewC, _ExportPreview>(
            'ns_session_export_rendered_preview',
          ),
      sessionExportDocument = library
          .lookupFunction<_ExportDocumentC, _ExportDocument>(
            'ns_session_export_document',
          ),
      sessionEdit = library.lookupFunction<_EditC, _Edit>('ns_session_edit'),
      sessionUndo = library.lookupFunction<_UndoC, _Undo>('ns_session_undo'),
      sessionRedo = library.lookupFunction<_UndoC, _Undo>('ns_session_redo'),
      sessionImportCorrections = library.lookupFunction<_ImportC, _Import>(
        'ns_session_import_corrections',
      ),
      sessionDiscardCorrections = library.lookupFunction<_DiscardC, _Discard>(
        'ns_session_discard_corrections',
      ),
      sessionAssist = library.lookupFunction<_AssistC, _Assist>(
        'ns_session_assist',
      );

  final DynamicLibrary library;
  final _IntVoid abiVersion;
  final _StrVoid engineVersion;
  final _IntVoid pdfSupported;
  final _StrVoid lastError;
  final _FreeStr stringFree;
  final _FreeImg imageFree;
  final _StrVoid logDrain;
  final _SetLevel logSetLevel;
  final _Create sessionCreate;
  final _Sess sessionDestroy;
  final _SessStr sessionOpen;
  final _SessStatus sessionClose;
  final _SessStatus sessionPageCount;
  final _SessStrStr sessionSetParameter;
  final _SessStatus sessionResetParameters;
  final _Run3 sessionRun;
  final _Sess sessionCancel;
  final _Run3 sessionInvalidate;
  final _State2 sessionStageState;
  final _Progress sessionProgress;
  final _Json sessionJson;
  final _Image sessionImage;
  final _Thumb sessionThumbnail;
  final _Export sessionExport;
  final _ContextAt sessionContextAt;
  final _Page sessionRecalculateContext;
  final _RecalcLedger sessionRecalculateLedgerLines;
  final _NotePitch sessionNotePitch;
  final _Edit sessionPitchCorrection;
  final _Undo sessionRecalculatePitches;
  final _NotePitch sessionEventDuration;
  final _Edit sessionDurationCorrection;
  final _Edit sessionMusicEdit;
  /// Blank score creation and page management (ABI 15).
  final _Pages sessionPages;
  final _Undo sessionRecalculateDurations;
  final _Edit sessionPreviewMusicXml;
  final _ExportPreview sessionExportPreview;
  final _Edit sessionRenderPreview;

  // Step 21.5: PDF export.
  late final _Edit sessionRenderExport = library.lookupFunction<_EditC, _Edit>(
    'ns_session_render_export',
  );
  late final _PdfWrite pdfWrite = library.lookupFunction<_PdfWriteC, _PdfWrite>(
    'ns_pdf_write',
  );
  late final _PdfCount pdfFilePageCount = library
      .lookupFunction<_PdfCountC, _PdfCount>('ns_pdf_file_page_count');
  late final _PdfRender pdfRenderFilePage = library
      .lookupFunction<_PdfRenderC, _PdfRender>('ns_pdf_render_file_page');
  final _SessStatus sessionRenderedPageCount;
  final _Rendered sessionRenderedSvg;
  final _Rendered sessionRenderedJson;
  final _ExportPreview sessionExportRenderedPreview;
  final _ExportDocument sessionExportDocument;
  final _Edit sessionEdit;
  final _Undo sessionUndo;
  final _Undo sessionRedo;
  final _Import sessionImportCorrections;
  final _Discard sessionDiscardCorrections;
  final _Assist sessionAssist;

  /// Takes ownership of a string returned by the library.
  String? takeString(Pointer<Utf8> p) {
    if (p == nullptr) return null;
    try {
      return p.toDartString();
    } finally {
      stringFree(p);
    }
  }

  String takeLastError() => takeString(lastError()) ?? '';
}
