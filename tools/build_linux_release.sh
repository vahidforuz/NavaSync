#!/usr/bin/env bash
# Builds the Linux release bundle with the complete Material icon font, then
# checks that every icon used in app/lib has a bundled glyph.
#
# Why --no-tree-shake-icons: in the installed Flutter SDK the Linux asset
# target (ReleaseBundleLinuxAssets) does not list app.dill among its inputs,
# so a Dart-only change that adds new Icons.* constants reuses the previously
# tree-shaken MaterialIcons font. The new icons then have no glyph and the
# system font draws CJK-looking fallback characters (Step 16.5 and 16.8).
#
# Usage: tools/build_linux_release.sh [extra flutter build arguments]
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
FLUTTER="${FLUTTER:-flutter}"
FLUTTER_ROOT="${FLUTTER_ROOT:-$(dirname "$(dirname "$(readlink -f "$(command -v "$FLUTTER")")")")}"
(cd "$ROOT/app" && "$FLUTTER" build linux --release --no-tree-shake-icons "$@")
python3 "$ROOT/tools/check_material_icons.py" --flutter-root "$FLUTTER_ROOT"
