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

## Preprocessing (step 2)

* Median filtering removes 1-pixel-thick lines; it is opt-in only.
* Local methods (adaptive, Sauvola) hollow out filled shapes wider than the
  window (large noteheads, beams, titles at low resolution). The automatic
  window is 1/40 of the shorter image side (≈ 63 px at 300 dpi A4), which is
  sized for typical staff spacing at 300 dpi; set `window_size` explicitly
  for other resolutions.
* Percentile contrast stretching assumes at least ~0.5 % of the page is ink.
  Nearly empty pages fall back to the blank-page guard or to Otsu on paper
  texture.
* Bleed-through from the reverse side of thin paper is not compensated.

## Deskewing (step 3)

* Skew is searched within ±10° by default (`max_skew_deg`, up to 45°).
  Larger rotations that are not quarter turns are not recovered; an estimate
  at the search limit produces a warning.
* A single global angle is estimated: pages with differently skewed regions
  (book curvature, two scanned halves) or non-linear warping (photographs)
  are not dewarped.
* The 180° decision relies on music layout (clefs/key/time signatures at the
  left of staves). Pages without them (e.g. continuation staves without
  clefs, unusual layouts, tablature) may be reported as uncertain; the page
  is then assumed upright and a warning is returned.
* Pages with tables or ruled text can produce line evidence and will be
  deskewed according to those lines.
* Interpolated rotation slightly rounds stroke edges; thin lines are kept
  continuous by the gap bridge, but ink area can change by a few percent.

## Staff detection (step 4)

* Only five-line staves are detected. Percussion (1-line), tablature
  (6-line) and early-music (4-line) staves are ignored.
* Five long, equally spaced lines that are not a staff (ruled tables, form
  fields) are indistinguishable from a staff and will be detected.
* Staves shorter than 5 interlines (tiny ossia fragments, incipits) are
  ignored by default (`min_staff_length_interlines`).
* Heavily curved lines (photographs, book gutters) are followed only within
  ±0.3 interline per half-interline step; strong warping needs dewarping
  first.
* Staff sizes are taken from run-length peaks; a staff size present only
  once on a crowded page may be missed (set `min_interline`/`max_interline`
  to override the peaks).
* System grouping only recognises staves joined by a continuous system
  barline at their start; braces/brackets alone are not used.
