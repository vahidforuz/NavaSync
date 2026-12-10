# Known limitations

## Import (step 1)

* JPEG EXIF orientation is not applied: pixels are imported exactly as stored.
  Orientation is corrected by the deskew stage instead.
* JPEG resolution is read from the JFIF APP0 segment only (EXIF
  `XResolution` is ignored); PNG resolution requires a `pHYs` chunk.
* Images are normalised to 8-bit; 16-bit precision is not kept.
* Multi-page TIFF files are decoded completely when opened (PDF pages are
  rendered lazily).
* Encrypted PDFs need `ImportOptions::pdf_password`; PDFs using unsupported
  security handlers return `kUnsupportedFormat`.
* PDF forms (XFA) and JavaScript are not supported (PDFium is built without
  V8/XFA).
* The bootstrap script maps Linux and macOS hosts only; Windows and mobile
  builds must point `PDFium_DIR`/`OpenCV_DIR` at the matching packages.
