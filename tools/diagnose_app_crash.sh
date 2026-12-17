#!/usr/bin/env bash
# Starts the Linux release bundle so that a native crash (segmentation fault)
# leaves a symbolized stack trace instead of only "Segmentation fault".
#
#   tools/diagnose_app_crash.sh            # AddressSanitizer engine library
#   tools/diagnose_app_crash.sh --x11      # same, GTK on X11 instead of Wayland
#   tools/diagnose_app_crash.sh --gdb      # plain engine library under gdb
#
# Reproduce the crash, then send the file printed at the end. The AddressSanitizer
# engine library is build/asan/bindings/c_api/libnavasync_c.so; rebuild it with
#   cmake --build build/asan --target navasync_c
# The application itself is not modified.
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUNDLE="$ROOT/app/build/linux/x64/release/bundle"
OUT="${TMPDIR:-/tmp}/navasync-crash-$(date +%Y%m%d-%H%M%S)"
mkdir -p "$OUT"
mode=asan
for arg in "$@"; do
  case "$arg" in
    --x11) export GDK_BACKEND=x11 ;;
    --gdb) mode=gdb ;;
    *) echo "unknown option: $arg" >&2; exit 2 ;;
  esac
done
echo "GDK_BACKEND=${GDK_BACKEND:-default (Wayland under WSLg)}" | tee "$OUT/environment.txt"
cd "$BUNDLE"
if [ "$mode" = gdb ]; then
  command -v gdb >/dev/null || { echo "gdb is not installed (sudo apt install gdb)" >&2; exit 1; }
  gdb -q -batch -ex "handle SIGPIPE nostop noprint" -ex run -ex "thread apply all bt 40" \
      ./navasync_app >"$OUT/gdb.txt" 2>&1
  echo "Backtrace written to $OUT/gdb.txt"
  exit 0
fi
ASAN_LIB="$(gcc -print-file-name=libasan.so)"
LIB="$ROOT/build/asan/bindings/c_api/libnavasync_c.so"
[ -f "$LIB" ] || { echo "missing $LIB" >&2; exit 1; }
LD_PRELOAD="$ASAN_LIB" NAVASYNC_LIBRARY="$LIB" \
  ASAN_OPTIONS="detect_leaks=0:halt_on_error=1:handle_segv=1:log_path=$OUT/asan" \
  UBSAN_OPTIONS="print_stacktrace=1:log_path=$OUT/ubsan" \
  ./navasync_app >"$OUT/app.txt" 2>&1
echo "Exit status $?. Reports: $OUT (asan.*, ubsan.*, app.txt)"
