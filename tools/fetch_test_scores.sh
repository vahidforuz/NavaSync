#!/usr/bin/env bash
# Downloads freely licensed real scores from the Mutopia Project and derives
# GUI test variants from them. Nothing is committed: the files go to
# test-scores/ (git-ignored). Used by app/test/real_scores_test.dart.
#
# Sources (licence stated by the typesetter on each score's footer):
#   wtk1-prelude1-a4.pdf  Bach, WTK I Prelude 1 (piano, grand staff)  Public Domain
#   wtk1-fugue1-a4.pdf    Bach, WTK I Fugue 1 (piano, 2 pages)        Public Domain
#   bwv-1001_1-a4.pdf     Bach, Violin Sonata 1 Adagio (treble)       CC BY-SA 3.0
#   bwv1007-a4.pdf        Bach, Cello Suite 1 (bass clef, 6 pages)    Public Domain
#
# Derived variants (made locally from the downloaded pages with the engine's
# own PDF renderer and ImageMagick; they are synthetic degradations of real
# engravings, not real scans):
#   single_page_piano.png   page 1 of the prelude at 300 dpi
#   scanned_fugue.png       fugue page 1: grey paper, blur, noise, JPEG round trip, 0.8° skew
#   low_res_violin.png      violin page 1 at 72 dpi
#   rotated_cello.png       cello page 1 rotated by 2.5°
#   corrupted.pdf           truncated copy of the prelude PDF
#
# Usage: tools/fetch_test_scores.sh [output-dir]   (default: test-scores)
# Requires: curl, unzip, sha256sum, ImageMagick (convert) and a built
# navasync-cli (build/default/tools/navasync-cli).
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="${1:-$ROOT/test-scores}"
CLI="${NAVASYNC_CLI:-$ROOT/build/default/tools/navasync-cli}"
BASE=https://www.mutopiaproject.org/ftp/BachJS

mkdir -p "$OUT"
cd "$OUT"

fetch() { # url sha256 file
  if [[ ! -f "$3" ]] || ! echo "$2  $3" | sha256sum -c --quiet - 2>/dev/null; then
    echo "downloading $3"
    curl -fsSL --retry 3 -o "$3.part" "$1"
    echo "$2  $3.part" | sha256sum -c --quiet - || { echo "checksum mismatch for $3" >&2; exit 1; }
    mv "$3.part" "$3"
  fi
}

fetch "$BASE/BWV846/wtk1-prelude1/wtk1-prelude1-a4.pdf" \
  b1c5be9fb63954df9c1a3e7b651ae930c4e5e332a5ab3e14b197379cfa04c35a wtk1-prelude1-a4.pdf
fetch "$BASE/BWV846/wtk1-fugue1/wtk1-fugue1-a4.pdf" \
  bb1e08c6768256be507af65da04446af143b7033a7a067c939f2d63b779d218c wtk1-fugue1-a4.pdf
fetch "$BASE/BWV1001/bwv-1001_1/bwv-1001_1-a4.pdf" \
  a02781f52af4454795b3c08a3e033db7b33f419ace4854dae4c38382e11f5bca bwv-1001_1-a4.pdf
fetch "$BASE/BWV1007/bwv1007/bwv1007-a4-pdfs.zip" \
  97b91d9f4d0db9c4cb7be62d853183e389c44f351991da8c62b73c7a769dccaa bwv1007-a4-pdfs.zip
unzip -o -q bwv1007-a4-pdfs.zip bwv1007-a4.pdf

[[ -x "$CLI" ]] || { echo "navasync-cli not found at $CLI (build the C++ project first)" >&2; exit 1; }
render() { # pdf page dpi out.png
  local tmp
  tmp="$(mktemp -d)"
  "$CLI" "$1" --pages "$2" --dpi "$3" --debug --no-recognition -o "$tmp" >/dev/null 2>&1
  cp "$tmp/page-$(printf '%03d' "$2")/01_original.png" "$4"
  rm -rf "$tmp"
}

render wtk1-prelude1-a4.pdf 1 300 single_page_piano.png
render wtk1-fugue1-a4.pdf 1 200 fugue_p1.png
convert fugue_p1.png -colorspace Gray -level 0%,100%,1.0 -fill '#ece6d8' -tint 60 -blur 0x0.7 \
  -attenuate 0.35 +noise Gaussian -background white -rotate 0.8 +repage -quality 70 scanned_fugue.jpg
convert scanned_fugue.jpg -density 200 -units PixelsPerInch scanned_fugue.png
rm -f fugue_p1.png scanned_fugue.jpg
render bwv-1001_1-a4.pdf 1 72 low_res_violin.png
render bwv1007-a4.pdf 1 200 cello_p1.png
convert cello_p1.png -background white -rotate 2.5 +repage -density 200 -units PixelsPerInch rotated_cello.png
rm -f cello_p1.png
head -c 20000 wtk1-prelude1-a4.pdf > corrupted.pdf

cat > LICENSES.md <<'EOF'
Scores from the Mutopia Project (https://www.mutopiaproject.org), typeset
with LilyPond. Licence as printed on each score:

* wtk1-prelude1-a4.pdf, wtk1-fugue1-a4.pdf, bwv1007-a4.pdf: Public Domain
  ("Placed in the Public Domain by the typesetter").
* bwv-1001_1-a4.pdf: Creative Commons Attribution-ShareAlike 3.0.

The PNG files and corrupted.pdf are local derivatives produced by
tools/fetch_test_scores.sh (same licences as their sources).
EOF
echo "test scores in $OUT"
ls -1 "$OUT"
