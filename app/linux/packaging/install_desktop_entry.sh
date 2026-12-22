#!/usr/bin/env bash
# Installs the NavaSync launcher entry and icons for the current user, so
# that the application launcher, dock, taskbar and switcher show NavaSync
# with its icon (desktop environments match the running window to the
# entry through the application ID dev.navasync.navasync_app).
#
# Usage: install_desktop_entry.sh [BUNDLE_DIR]
#   BUNDLE_DIR defaults to the bundle this script is in, or to
#   app/build/linux/x64/release/bundle when run from the source tree.
# Remove with: install_desktop_entry.sh --uninstall
set -euo pipefail

APP_ID=dev.navasync.navasync_app
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
DATA="${XDG_DATA_HOME:-$HOME/.local/share}"
SIZES="16 24 32 48 64 128 256 512"

if [[ "${1:-}" == "--uninstall" ]]; then
  rm -f "$DATA/applications/$APP_ID.desktop"
  for n in $SIZES; do rm -f "$DATA/icons/hicolor/${n}x${n}/apps/$APP_ID.png"; done
  echo "Removed the MaestroVision launcher entry."
  exit 0
fi

# Default: the bundle this script was installed into (bundle/share/navasync),
# else the release bundle of the source tree (app/linux/packaging).
if [[ -n "${1:-}" ]]; then
  DEFAULT="$1"
elif [[ -x "$HERE/../../navasync_app" ]]; then
  DEFAULT="$HERE/../.."
else
  DEFAULT="$HERE/../../build/linux/x64/release/bundle"
fi
BUNDLE="$(cd "$DEFAULT" && pwd)"
if [[ ! -x "$BUNDLE/navasync_app" ]]; then
  echo "No MaestroVision bundle at $BUNDLE (build it with: flutter build linux --release)" >&2
  exit 1
fi

for n in $SIZES; do
  install -Dm644 "$HERE/icons/hicolor/${n}x${n}/apps/$APP_ID.png" \
    "$DATA/icons/hicolor/${n}x${n}/apps/$APP_ID.png"
done
mkdir -p "$DATA/applications"
sed "s|^Exec=.*|Exec=\"$BUNDLE/navasync_app\" %f|" "$HERE/$APP_ID.desktop" \
  > "$DATA/applications/$APP_ID.desktop.tmp"
mv "$DATA/applications/$APP_ID.desktop.tmp" "$DATA/applications/$APP_ID.desktop"
command -v update-desktop-database >/dev/null && update-desktop-database "$DATA/applications" || true
command -v gtk-update-icon-cache >/dev/null && gtk-update-icon-cache -q -t "$DATA/icons/hicolor" || true
echo "Installed MaestroVision for $USER: $DATA/applications/$APP_ID.desktop -> $BUNDLE"
