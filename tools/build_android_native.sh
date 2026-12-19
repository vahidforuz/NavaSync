#!/usr/bin/env bash
# Cross-compiles the NavaSync native engine (libnavasync_c.so) and all of its
# native dependencies for Android, and stages them for the Gradle build.
#
# Nothing built for the Linux desktop is reused: every dependency is compiled
# (OpenCV, Verovio) or downloaded (PDFium, pinned SHA-256) per Android ABI.
#
# Outputs (git-ignored, under build/android/):
#   jniLibs/<abi>/libnavasync_c.so   the C ABI used by Dart FFI
#   jniLibs/<abi>/libverovio.so      notation rendering (LGPL-3.0, linked dynamically)
#   jniLibs/<abi>/libpdfium.so       PDF import
#   jniLibs/<abi>/libc++_shared.so   the NDK C++ runtime shared by the libraries above
#   assets/verovio.zip (+ .sha256)   Verovio's music fonts (extracted on the device at start-up)
#
# Usage: tools/build_android_native.sh [--abi <abi>]... [--jobs N] [--ndk DIR]
#   ABIs: arm64-v8a (default set also includes armeabi-v7a and x86_64)
# Environment: ANDROID_NDK_HOME / ANDROID_SDK_ROOT, NAVASYNC_ANDROID_ABIS (space separated),
#              NAVASYNC_ANDROID_JOBS.
#
# The script is incremental: dependencies are rebuilt only when their pinned
# version changes, and the engine is rebuilt by CMake's own dependency tracking.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TP="${ROOT}/third_party"
DL="${TP}/downloads"
SRC="${TP}/src"
ANDROID_TP="${TP}/android"            # per-ABI dependency builds and installs
OUT="${ROOT}/build/android"           # engine builds and Gradle inputs

NDK_VERSION="28.2.13676358"
ANDROID_API=24                         # = Flutter's default minSdk
OPENCV_VERSION="4.10.0"
OPENCV_SHA256="b2171af5be6b26f7a06b1229948bbb2bdaa74fcf5cd097e0af6378fce50a6eb9"
VEROVIO_VERSION="6.4.1"
VEROVIO_SHA256="401e555ab19825d6843f662c8d4e40a310f0f63f349461d24b685d6e32209fbc"
PDFIUM_BUILD="8206"
declare -A PDFIUM_PLATFORM=([arm64-v8a]=android-arm64 [armeabi-v7a]=android-arm [x86_64]=android-x64)
declare -A PDFIUM_SHA256=(
  [android-arm64]="d8112248d71d55a8a6d95377ae3fb9a683fdc795f29577d41c11fc6d9646ff9f"
  [android-arm]="eaa5d74d15dd9f23c9b3cff1e143bfb4b408b89dde93e7287d962dd02a83dbe8"
  [android-x64]="19d6d72a623590912d43ffddbdc07fc34904d91932c143f2b7829b182a2b9ce0"
)
# Bump when the way a dependency is configured changes, to force a rebuild.
RECIPE_REVISION=1
# OpenCV's own revision (2: parallel-backend plugin probing disabled).
OPENCV_RECIPE_REVISION=2

log() { printf '\033[1;34m[android-native]\033[0m %s\n' "$*"; }
die() { printf '\033[1;31m[android-native] error:\033[0m %s\n' "$*" >&2; exit 1; }

# ------------------------------------------------------------------ arguments
ABIS=()
JOBS="${NAVASYNC_ANDROID_JOBS:-}"
NDK="${ANDROID_NDK_HOME:-}"
while [[ $# -gt 0 ]]; do
  case "$1" in
    --abi) ABIS+=("$2"); shift 2 ;;
    --jobs) JOBS="$2"; shift 2 ;;
    --ndk) NDK="$2"; shift 2 ;;
    -h|--help) sed -n '2,22p' "${BASH_SOURCE[0]}"; exit 0 ;;
    *) die "unknown argument: $1" ;;
  esac
done
if [[ ${#ABIS[@]} -eq 0 ]]; then
  read -r -a ABIS <<< "${NAVASYNC_ANDROID_ABIS:-arm64-v8a armeabi-v7a x86_64}"
fi
for abi in "${ABIS[@]}"; do
  [[ -n "${PDFIUM_PLATFORM[$abi]:-}" ]] || die "unsupported ABI '$abi' (arm64-v8a, armeabi-v7a, x86_64)"
done
# OpenCV and Verovio translation units are memory hungry: keep the default
# parallelism modest so the build also fits a WSL2 VM with ~8 GB of RAM.
if [[ -z "$JOBS" ]]; then
  cpus="$(nproc 2>/dev/null || echo 4)"
  JOBS=$(( cpus > 4 ? 4 : cpus ))
fi

if [[ -z "$NDK" ]]; then
  sdk="${ANDROID_SDK_ROOT:-${ANDROID_HOME:-}}"
  if [[ -z "$sdk" && -f "${ROOT}/app/android/local.properties" ]]; then
    sdk="$(sed -n 's/^sdk\.dir=//p' "${ROOT}/app/android/local.properties")"
  fi
  [[ -n "$sdk" ]] || sdk="${HOME}/Android/Sdk"
  NDK="${sdk}/ndk/${NDK_VERSION}"
fi
TOOLCHAIN_FILE="${NDK}/build/cmake/android.toolchain.cmake"
[[ -f "$TOOLCHAIN_FILE" ]] || die "Android NDK ${NDK_VERSION} not found at ${NDK} (set ANDROID_NDK_HOME or use --ndk)"
LLVM="${NDK}/toolchains/llvm/prebuilt/linux-x86_64"
[[ -d "$LLVM" ]] || LLVM="$(ls -d "${NDK}"/toolchains/llvm/prebuilt/* | head -1)"

# ------------------------------------------------------------------ host tools
if ! command -v cmake >/dev/null && [[ -x "${TP}/toolchain/bin/cmake" ]]; then
  export PATH="${TP}/toolchain/bin:${PATH}"
fi
command -v cmake >/dev/null || die "CMake >= 3.24 not found: run tools/bootstrap_deps.sh first"
CMAKE="$(command -v cmake)"
GEN=()
if command -v ninja >/dev/null; then GEN=(-G Ninja); fi

sha256_of() { sha256sum "$1" | cut -d' ' -f1; }
fetch() { # url dest sha256
  local url="$1" dest="$2" sum="$3"
  if [[ -f "$dest" && "$(sha256_of "$dest")" == "$sum" ]]; then return 0; fi
  log "downloading $(basename "$dest")"
  curl -fsSL --retry 3 -o "$dest.part" "$url"
  local got; got="$(sha256_of "$dest.part")"
  [[ "$got" == "$sum" ]] || die "checksum mismatch for $dest (expected $sum, got $got)"
  mv "$dest.part" "$dest"
}
unpack_once() { # archive sha256 top-level-dir
  local archive="$1" sum="$2" dir="$3"
  if [[ ! -f "${SRC}/${dir}/.navasync-sha256" || "$(cat "${SRC}/${dir}/.navasync-sha256")" != "$sum" ]]; then
    rm -rf "${SRC:?}/${dir}"
    tar xzf "$archive" -C "$SRC"
    echo "$sum" > "${SRC}/${dir}/.navasync-sha256"
  fi
}

mkdir -p "$DL" "$SRC" "$ANDROID_TP" "$OUT"

fetch "https://github.com/opencv/opencv/archive/refs/tags/${OPENCV_VERSION}.tar.gz" \
      "${DL}/opencv-${OPENCV_VERSION}.tar.gz" "$OPENCV_SHA256"
fetch "https://github.com/rism-digital/verovio/archive/refs/tags/version-${VEROVIO_VERSION}.tar.gz" \
      "${DL}/verovio-${VEROVIO_VERSION}.tar.gz" "$VEROVIO_SHA256"
unpack_once "${DL}/opencv-${OPENCV_VERSION}.tar.gz" "$OPENCV_SHA256" "opencv-${OPENCV_VERSION}"
unpack_once "${DL}/verovio-${VEROVIO_VERSION}.tar.gz" "$VEROVIO_SHA256" "verovio-version-${VEROVIO_VERSION}"

# Settings shared by every cross-compiled project.
android_args() { # abi
  local abi="$1"
  local args=(
    -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN_FILE"
    -DANDROID_ABI="$abi"
    -DANDROID_PLATFORM="android-${ANDROID_API}"
    -DANDROID_STL=c++_shared
    -DCMAKE_BUILD_TYPE=Release
    -DCMAKE_POSITION_INDEPENDENT_CODE=ON
    # 16 KB page alignment (required by Android 15+ devices with 16 KB pages).
    -DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON
  )
  # NEON is mandatory on every armeabi-v7a device supported by API 24.
  [[ "$abi" == "armeabi-v7a" ]] && args+=(-DANDROID_ARM_NEON=ON)
  printf '%s\n' "${args[@]}"
}

stamp_ok() { [[ -f "$1" && "$(cat "$1")" == "$2" ]]; }

build_opencv() { # abi
  local abi="$1" prefix="${ANDROID_TP}/${abi}/opencv" build="${ANDROID_TP}/${abi}/build/opencv"
  local stamp="${prefix}/.navasync" want="${OPENCV_VERSION}-r${RECIPE_REVISION}.${OPENCV_RECIPE_REVISION}-api${ANDROID_API}"
  if stamp_ok "$stamp" "$want"; then log "[$abi] OpenCV ${OPENCV_VERSION} up to date"; return; fi
  log "[$abi] building OpenCV ${OPENCV_VERSION} (static: core, imgproc, imgcodecs)"
  rm -rf "$build" "$prefix"
  mapfile -t common < <(android_args "$abi")
  "$CMAKE" -S "${SRC}/opencv-${OPENCV_VERSION}" -B "$build" "${GEN[@]}" "${common[@]}" \
    -DCMAKE_INSTALL_PREFIX="$prefix" \
    -DBUILD_SHARED_LIBS=OFF \
    -DBUILD_LIST=core,imgproc,imgcodecs \
    -DBUILD_ZLIB=ON -DBUILD_PNG=ON -DBUILD_JPEG=ON -DBUILD_TIFF=ON \
    -DWITH_PNG=ON -DWITH_JPEG=ON -DWITH_TIFF=ON \
    -DWITH_WEBP=OFF -DWITH_OPENJPEG=OFF -DWITH_JASPER=OFF -DWITH_OPENEXR=OFF \
    -DWITH_IMGCODEC_HDR=OFF -DWITH_IMGCODEC_SUNRASTER=OFF -DWITH_IMGCODEC_PXM=OFF -DWITH_IMGCODEC_PFM=OFF \
    -DWITH_AVIF=OFF -DWITH_GDAL=OFF -DWITH_GDCM=OFF -DWITH_SPNG=OFF \
    -DWITH_IPP=OFF -DWITH_ITT=OFF -DWITH_OPENCL=OFF -DWITH_TBB=OFF -DWITH_OPENMP=OFF \
    -DWITH_EIGEN=OFF -DWITH_LAPACK=OFF -DWITH_PROTOBUF=OFF -DWITH_ADE=OFF -DWITH_QUIRC=OFF \
    -DWITH_ANDROID_MEDIANDK=OFF -DWITH_ANDROID_NATIVE_CAMERA=OFF -DWITH_KLEIDICV=OFF \
    -DPARALLEL_ENABLE_PLUGINS=OFF \
    -DWITH_FFMPEG=OFF -DWITH_GSTREAMER=OFF -DWITH_V4L=OFF -DWITH_CUDA=OFF -DWITH_VTK=OFF \
    -DBUILD_TESTS=OFF -DBUILD_PERF_TESTS=OFF -DBUILD_EXAMPLES=OFF -DBUILD_DOCS=OFF \
    -DBUILD_opencv_apps=OFF -DBUILD_JAVA=OFF -DBUILD_ANDROID_PROJECTS=OFF -DBUILD_ANDROID_EXAMPLES=OFF \
    -DBUILD_opencv_python3=OFF -DBUILD_opencv_python2=OFF -DBUILD_FAT_JAVA_LIB=OFF \
    -DOPENCV_GENERATE_PKGCONFIG=OFF >/dev/null
  "$CMAKE" --build "$build" --parallel "$JOBS"
  "$CMAKE" --install "$build" >/dev/null
  echo "$want" > "$stamp"
}

build_verovio() { # abi
  local abi="$1" prefix="${ANDROID_TP}/${abi}/verovio" build="${ANDROID_TP}/${abi}/build/verovio"
  local stamp="${prefix}/.navasync" want="${VEROVIO_VERSION}-r${RECIPE_REVISION}-api${ANDROID_API}"
  if stamp_ok "$stamp" "$want"; then log "[$abi] Verovio ${VEROVIO_VERSION} up to date"; return; fi
  log "[$abi] building Verovio ${VEROVIO_VERSION} (shared; MusicXML input; several minutes)"
  rm -rf "$build" "$prefix"
  mapfile -t common < <(android_args "$abi")
  # Same input formats as the desktop build (tools/bootstrap_deps.sh). Verovio's
  # logging uses __android_log_* when ANDROID is defined, hence -llog.
  "$CMAKE" -S "${SRC}/verovio-version-${VEROVIO_VERSION}/cmake" -B "$build" "${GEN[@]}" "${common[@]}" \
    -DCMAKE_INSTALL_PREFIX="$prefix" -DBUILD_AS_LIBRARY=ON \
    -DCMAKE_SHARED_LINKER_FLAGS="-llog" \
    -DNO_HUMDRUM_SUPPORT=ON -DNO_PAE_SUPPORT=ON -DNO_ABC_SUPPORT=ON -DNO_GABC_SUPPORT=ON \
    -DNO_DARMS_SUPPORT=ON >/dev/null
  "$CMAKE" --build "$build" --parallel "$JOBS"
  "$CMAKE" --install "$build" >/dev/null
  echo "$want" > "$stamp"
}

install_pdfium() { # abi
  local abi="$1" platform="${PDFIUM_PLATFORM[$1]}" prefix="${ANDROID_TP}/${1}/pdfium"
  local sum="${PDFIUM_SHA256[$platform]}"
  if stamp_ok "${prefix}/.navasync" "$sum"; then log "[$abi] PDFium chromium/${PDFIUM_BUILD} up to date"; return; fi
  fetch "https://github.com/bblanchon/pdfium-binaries/releases/download/chromium%2F${PDFIUM_BUILD}/pdfium-${platform}.tgz" \
        "${DL}/pdfium-${platform}-${PDFIUM_BUILD}.tgz" "$sum"
  rm -rf "$prefix" && mkdir -p "$prefix"
  tar xzf "${DL}/pdfium-${platform}-${PDFIUM_BUILD}.tgz" -C "$prefix"
  echo "$sum" > "${prefix}/.navasync"
}

build_engine() { # abi
  local abi="$1" deps="${ANDROID_TP}/${abi}" build="${OUT}/${abi}"
  log "[$abi] building libnavasync_c.so"
  mapfile -t common < <(android_args "$abi")
  # The NDK toolchain confines find_* to its sysroot; the per-ABI dependency
  # prefixes below are Android builds, so they may be searched as well.
  "$CMAKE" -S "$ROOT" -B "$build" "${GEN[@]}" "${common[@]}" \
    -DNAVASYNC_DEPS_PREFIX="$deps" \
    -DOpenCV_DIR="${deps}/opencv/sdk/native/jni" \
    -DPDFium_DIR="${deps}/pdfium" \
    -DNAVASYNC_VEROVIO_PREFIX="${deps}/verovio" \
    -DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=BOTH \
    -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=BOTH \
    -DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=BOTH \
    -DNAVASYNC_BUILD_TESTS=OFF -DNAVASYNC_BUILD_TOOLS=OFF -DNAVASYNC_BUILD_C_API=ON \
    -DNAVASYNC_WITH_PDFIUM=ON -DNAVASYNC_WITH_VEROVIO=ON \
    -DNAVASYNC_WARNINGS_AS_ERRORS=OFF >/dev/null
  "$CMAKE" --build "$build" --parallel "$JOBS" --target navasync_c
}

stage() { # abi
  local abi="$1" deps="${ANDROID_TP}/${abi}" dest="${OUT}/jniLibs/${abi}"
  local triple
  case "$abi" in
    arm64-v8a) triple=aarch64-linux-android ;;
    armeabi-v7a) triple=arm-linux-androideabi ;;
    x86_64) triple=x86_64-linux-android ;;
  esac
  rm -rf "$dest" && mkdir -p "$dest"
  cp "${OUT}/${abi}/bindings/c_api/libnavasync_c.so" \
     "${deps}/verovio/lib/libverovio.so" \
     "${deps}/pdfium/lib/libpdfium.so" \
     "${LLVM}/sysroot/usr/lib/${triple}/libc++_shared.so" "$dest/"
  # Release libraries without debug sections (the Gradle strip step is then a no-op).
  for so in "$dest"/*.so; do "${LLVM}/bin/llvm-strip" --strip-unneeded "$so"; done
  # Every C++ library must unwind with its own private NDK libunwind. Only
  # libpdfium.so (prebuilt, Chromium's libunwind) may export _Unwind_* (and,
  # on armeabi-v7a, the EHABI __aeabi_unwind_cpp_pr*), and
  # nothing may bind to that copy: doing so crashed exception unwinding with
  # SIGBUS at 0xaaaa... (see bindings/c_api/CMakeLists.txt).
  for so in "$dest"/*.so; do
    unwind_imports="$("${LLVM}/bin/llvm-nm" -D --undefined-only "$so" | grep -E ' (_Unwind_|__gnu_Unwind|__aeabi_unwind_cpp_pr)' || true)"
    if [[ -n "$unwind_imports" ]]; then
      die "[$abi] $(basename "$so") imports the unwinder from another library: $(echo "$unwind_imports" | tr -s ' ' | tr '\n' ' ')"
    fi
  done
  # Fail early if the staged set is not self-contained.
  local needed
  for so in "$dest"/*.so; do
    while read -r needed; do
      case "$needed" in
        libc.so|libm.so|libdl.so|liblog.so|libandroid.so) ;;
        *) [[ -f "${dest}/${needed}" ]] || die "[$abi] $(basename "$so") needs ${needed}, which is not packaged" ;;
      esac
    done < <("${LLVM}/bin/llvm-readelf" -d "$so" | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p')
  done
  "${LLVM}/bin/llvm-nm" -D --defined-only "${dest}/libnavasync_c.so" | grep -q ' T ns_abi_version$' \
    || die "[$abi] libnavasync_c.so does not export ns_abi_version"
  log "[$abi] staged: $(cd "$dest" && ls | tr '\n' ' ')"
}

for abi in "${ABIS[@]}"; do
  build_opencv "$abi"
  build_verovio "$abi"
  install_pdfium "$abi"
  build_engine "$abi"
  stage "$abi"
done

# Verovio's fonts (architecture independent; ~2,700 small files) are packaged
# as one deterministic zip asset, extracted by MainActivity on first start and
# again only when verovio.sha256 changes.
data="${ANDROID_TP}/${ABIS[0]}/verovio/share/verovio"
assets="${OUT}/assets"
mkdir -p "$assets"
rm -rf "${assets}/verovio"   # layout of an earlier revision of this script
hash="$(cd "$data" && find . -type f -print0 | sort -z | xargs -0 sha256sum | sha256sum | cut -d' ' -f1)"
if [[ ! -f "${assets}/verovio.zip" || "$(cat "${assets}/verovio.sha256" 2>/dev/null)" != "$hash" ]]; then
  python3 -I - "$data" "${assets}/verovio.zip" <<'PY'
import os, sys, zipfile
src, dest = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(dest + ".part", "w", zipfile.ZIP_DEFLATED) as z:
    for root, dirs, files in os.walk(src):
        dirs.sort()
        for name in sorted(files):
            path = os.path.join(root, name)
            info = zipfile.ZipInfo(os.path.relpath(path, src), date_time=(1980, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o644 << 16
            with open(path, "rb") as f:
                z.writestr(info, f.read())
os.replace(dest + ".part", dest)
PY
  echo "$hash" > "${assets}/verovio.sha256"
fi
log "done: ${OUT}/jniLibs/{$(IFS=,; echo "${ABIS[*]}")} and ${assets}/verovio.zip"
