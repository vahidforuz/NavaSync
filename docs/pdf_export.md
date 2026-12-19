# PDF export and printing (Step 21.5)

**Status:** implemented and tested automatically (native, C API, Dart and FFI).
The dialog has not been verified graphically in the running application.
Android and iOS have not been built.

## What it does

**Export PDF…** writes the digital score as a vector PDF. It is available in:

- the digital score's Export menu;
- **File → Export PDF…** (Ctrl+Shift+P);
- the touch layouts' **More tools** sheet.

The dialog offers these options:

| Option | Values |
|---|---|
| File name | sanitised, always `.pdf`; the folder is chosen when saving |
| Export mode | **Clean musical score** (Mode A). *Preserve original appearance* (Mode B) is shown disabled with the reason |
| Paper | A4, A3, US Letter, in portrait or landscape |
| Margins | 5–40 mm (the bottom margin is at least 12 mm when page numbers are on) |
| Score scale | 50–150 % (100 % ≈ a 7 mm staff) |
| Title and composer | on or off, editable; Unicode |
| Annotations | handwritten and typed annotations of the visible layers, on or off |
| Page numbers | "n / N", centred in the bottom margin |
| Pages | all, or a selection such as `1-3, 5` or `4-` |

The dialog has these actions:

- **Preview** renders the PDF that will be saved, page by page, through the PDF reader. The preview also updates by itself 0.6 s after an option changes.
- **Save** opens the system save dialog. An existing file is replaced only by a complete export.
- **Share** opens the PDF in the system viewer and says where the file is.
- **Print** sends the PDF to the default printer (`lp`). If there is no printer, it opens the system viewer instead.
- **Cancel** closes the dialog.

Before saving, the dialog lists everything that is not in the PDF or may differ from the screen:

- events that were not exported (unknown pitch or duration, or unsupported notation);
- events the renderer could not place;
- annotations whose measure or note is not in the exported score;
- page-anchored annotations when the paper layout differs from the screen;
- fonts that could not be embedded, unsupported SVG content, and text in scripts that are not shaped.

## Architecture

```
musical data (SymbolGraph, all edits)        ← unchanged by export
   │ ns_session_render_export (C ABI 12)      new: does not replace the editor's render
   ▼
MusicXML (+ composer/title credits) → Verovio SVG at paper size (tenths of mm)
   │ Dart: PdfExporter.prepare
   │   staffSlotsOf(export render) → composeAnnotatedSvg(inkScale = scale/screen scale)
   │   page selection, warnings
   ▼
SVG pages ──ns_pdf_write──▶ core/notation/pdf_writer.cpp (PDFium, vector paths + embedded TrueType)
   ▼
file.pdf ──ns_pdf_render_file_page──▶ preview images
```

**Native writer** (`core/include/navasync/notation/pdf_writer.hpp`, `core/src/notation/pdf_writer.cpp`):

- Parses the SVG with pugixml.
- Converts each element to PDF objects:
  - `path` (all commands; arcs become Béziers), `rect`, `circle`, `ellipse`, `line`, `polyline` and `polygon` become PDF paths;
  - glyph `use`/`defs` references are drawn as paths, so the music is exact vectors;
  - `text`/`tspan` become PDF text in embedded TrueType fonts (CID, Identity-H, with ToUnicode), so the text is searchable;
  - SMuFL code points use the bundled Leipzig font.
- Supports these attributes: transforms, fill, stroke, opacity, dash, caps, joins, `currentColor`, and the bold or italic classes that Verovio sets.
- Content it cannot draw (`image`, `foreignObject`, unknown elements) is counted in the report and becomes a warning; nothing is dropped silently.
- Writes to `file.pdf.part` first, then renames it.

**Separation:**

- The export code lives in `lib/src/export/`: `pdf_export_options.dart` (pure), `pdf_export.dart` (service) and `pdf_platform.dart` (Save, Share, Print).
- The dialog is `lib/src/ui/pdf_export_dialog.dart`.
- There is no second score model: the export renders the same musical data through the same pipeline as the digital score.

**Fonts:** `app/assets/fonts/`, about 2 MB, all under the SIL Open Font License 1.1 (`LICENSE-fonts.txt`):

- Liberation Serif in regular, bold, italic and bold italic;
- Liberation Sans;
- Leipzig (Verovio's SMuFL font).

They are copied once to a temporary cache folder, because the native writer reads font files.

## Limitations

- **Mode B (preserve original appearance) is disabled.** NavaSync cannot reliably erase the scanned notes and draw the edited ones in their place.
- **Android and iOS:**
  - Share and Print are disabled with an explanation. The system share and print sheets need platform plugins, which this offline build does not include.
  - Save uses `file_selector`'s save dialog. On mobile platforms it is not supported, so Save reports an error there.
  - Only the Linux build is configured and verified in this repository.
- **Printing** uses the default printer through `lp`. Printer selection and copies are made in the system viewer, which opens when `lp` fails.
- **Complex scripts are not shaped.** Text in scripts other than Latin, Greek, Cyrillic and Hebrew (for example Persian or Arabic) is written as individual glyphs and reported in the warnings, and characters missing from Liberation are not drawn. Hebrew is not reordered right to left.
- **Page-anchored annotations** stay at the same place on the paper. When the export pages are laid out differently from the screen, they may no longer sit over the same music. The dialog warns about this.
- **Grand staves have no brace.** The score's staves are exported as separate parts, so there is no brace or bracket, as on screen.
- **Verovio does not justify the last system** of the score, as is usual in engraving.
- **Clean output:**
  - no provisional or voice colours;
  - no "Staff N" labels;
  - no "N omitted" marks (those events are listed in the dialog instead).

## Manual graphical verification (pending)

1. **Desktop, 1280×800 or larger:**
   - the dialog shows the options on the left and the preview on the right;
   - the preview updates after changing the paper, orientation, scale or margins;
   - the Mode B row is greyed out and its explanation is readable.
2. **Tablet, about 768×1024:** the dialog stacks the preview above the options, and all actions are reachable.
3. **Mobile, about 390×844:**
   - the dialog opens full screen, with Close on the left and Save in the app bar;
   - the preview is 420 px high and the options scroll below it;
   - the action bar wraps without overflow.
4. **Saved PDF:** open it in a PDF reader and check:
   - the notes, beams, clefs, time signatures and chords match the digital score, including recent edits;
   - text can be selected;
   - zooming stays sharp (vector);
   - the page numbers and margins are right;
   - nothing is clipped.
5. **Annotations:** draw ink and a text note on a measure, export, and check they sit on the same measure at the same relative size.
6. **Print:** print to a real or PDF printer (CUPS). Without a printer, the system viewer should open.

## Manual test instructions

1. Open a score image and run recognition up to **Duration** (F5).
2. Open the digital score and make an edit (move a note).
3. Open **Export PDF**:
   - **Desktop:** File → Export PDF…, Ctrl+Shift+P, or the digital score's download menu;
   - **Tablet and mobile:** More tools → Export PDF.
4. Try each paper size, both orientations, the margins and the scale. Check the preview each time.
5. Turn the title and composer, annotations and page numbers off and on.
6. Select pages, for example `2-` on a multi-page score. Then try an invalid range: the error is shown and Save is disabled.
7. Save, then Share and Print.
8. Check that the score is unchanged (undo history, digital score) and that the imported file is untouched.
9. On a test build, `NAVASYNC_KEEP_PDF_DIR=<dir> flutter test test/pdf_export_service_test.dart` keeps the PDFs that the tests export (layouts, paper sizes, an annotated and edited score) for inspection.
