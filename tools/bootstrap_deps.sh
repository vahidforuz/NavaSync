#!/usr/bin/env bash
# Reproducible, user-space bootstrap of NavaSync's native build dependencies.
#
# Installs (without root) into third_party/ (git-ignored):
#   * CMake 3.31.6 + Ninja (Python venv, only if no suitable cmake is on PATH)
#   * OpenCV 4.10.0      (static; core, imgproc, imgcodecs; bundled png/jpeg/tiff/zlib)
#   * GoogleTest 1.15.2  (static)
#   * PDFium chromium/8206 prebuilt by bblanchon/pdfium-binaries
#
# Every download is verified against a pinned SHA-256.
# Usage: tools/bootstrap_deps.sh [--jobs N]
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TP="${ROOT}/third_party"
DL="${TP}/downloads"
SRC="${TP}/src"
BUILD="${TP}/build"
PREFIX="${TP}/install"
TOOLCHAIN="${TP}/toolchain"

JOBS="$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)"
if [[ "${1:-}" == "--jobs" && -n "${2:-}" ]]; then JOBS="$2"; fi

OPENCV_VERSION="4.10.0"
OPENCV_SHA256="b2171af5be6b26f7a06b1229948bbb2bdaa74fcf5cd097e0af6378fce50a6eb9"
GTEST_VERSION="1.15.2"
GTEST_SHA256="7b42b4d6ed48810c5362c265a17faebe90dc2373c885e5216439d37927f02926"
# Verovio (notation rendering, step 16.5.2; LGPL-3.0, built as a shared library).
VEROVIO_VERSION="6.4.1"
VEROVIO_SHA256="401e555ab19825d6843f662c8d4e40a310f0f63f349461d24b685d6e32209fbc"
PDFIUM_BUILD="8206"
# SHA-256 of the per-platform PDFium archives (add a line when enabling a new host).
declare -A PDFIUM_SHA256=(
  [linux-x64]="d9a0530e58ba813240eb699ad47c1c699e4dd6f967941b4a76ca1e9e61f38d89"
)
CMAKE_PIP_VERSION="3.31.6"
NINJA_PIP_VERSION="1.11.1.4"

log() { printf '\033[1;34m[bootstrap]\033[0m %s\n' "$*"; }
die() { printf '\033[1;31m[bootstrap] error:\033[0m %s\n' "$*" >&2; exit 1; }

sha256_of() {
  if command -v sha256sum >/dev/null; then sha256sum "$1" | cut -d' ' -f1
  else shasum -a 256 "$1" | cut -d' ' -f1; fi
}

fetch() { # url dest sha256
  local url="$1" dest="$2" sum="$3"
  if [[ -f "$dest" && "$(sha256_of "$dest")" == "$sum" ]]; then return 0; fi
  log "downloading $(basename "$dest")"
  curl -fsSL --retry 3 -o "$dest.part" "$url"
  local got; got="$(sha256_of "$dest.part")"
  [[ "$got" == "$sum" ]] || die "checksum mismatch for $dest (expected $sum, got $got)"
  mv "$dest.part" "$dest"
}

mkdir -p "$DL" "$SRC" "$BUILD" "$PREFIX"

# ---------------------------------------------------------------- CMake/Ninja
need_cmake=1
if command -v cmake >/dev/null; then
  v="$(cmake --version | head -1 | awk '{print $3}')"
  if [[ "$(printf '%s\n3.24\n' "$v" | sort -V | head -1)" == "3.24" ]]; then need_cmake=0; fi
fi
if [[ $need_cmake == 1 ]]; then
  if [[ ! -x "${TOOLCHAIN}/bin/cmake" ]]; then
    log "installing CMake ${CMAKE_PIP_VERSION} + Ninja into ${TOOLCHAIN}"
    python3 -m venv "$TOOLCHAIN"
    "${TOOLCHAIN}/bin/pip" install -q "cmake==${CMAKE_PIP_VERSION}" "ninja==${NINJA_PIP_VERSION}"
  fi
  export PATH="${TOOLCHAIN}/bin:${PATH}"
fi
CMAKE="$(command -v cmake)"
GEN=()
if command -v ninja >/dev/null; then GEN=(-G Ninja); fi
log "using $("$CMAKE" --version | head -1)"

# ---------------------------------------------------------------- OpenCV
if [[ ! -f "${PREFIX}/opencv/.navasync-${OPENCV_VERSION}" ]]; then
  fetch "https://github.com/opencv/opencv/archive/refs/tags/${OPENCV_VERSION}.tar.gz" \
        "${DL}/opencv-${OPENCV_VERSION}.tar.gz" "$OPENCV_SHA256"
  rm -rf "${SRC}/opencv-${OPENCV_VERSION}" "${BUILD}/opencv"
  tar xzf "${DL}/opencv-${OPENCV_VERSION}.tar.gz" -C "$SRC"
  log "building OpenCV ${OPENCV_VERSION} (static, core/imgproc/imgcodecs)"
  "$CMAKE" -S "${SRC}/opencv-${OPENCV_VERSION}" -B "${BUILD}/opencv" "${GEN[@]}" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="${PREFIX}/opencv" \
    -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
    -DBUILD_SHARED_LIBS=OFF \
    -DBUILD_LIST=core,imgproc,imgcodecs \
    -DBUILD_ZLIB=ON -DBUILD_PNG=ON -DBUILD_JPEG=ON -DBUILD_TIFF=ON \
    -DWITH_PNG=ON -DWITH_JPEG=ON -DWITH_TIFF=ON \
    -DWITH_WEBP=OFF -DWITH_OPENJPEG=OFF -DWITH_JASPER=OFF -DWITH_OPENEXR=OFF \
    -DWITH_IMGCODEC_HDR=OFF -DWITH_IMGCODEC_SUNRASTER=OFF -DWITH_IMGCODEC_PXM=OFF -DWITH_IMGCODEC_PFM=OFF \
    -DWITH_AVIF=OFF -DWITH_GDAL=OFF -DWITH_GDCM=OFF -DWITH_SPNG=OFF \
    -DWITH_IPP=OFF -DWITH_ITT=OFF -DWITH_OPENCL=OFF -DWITH_TBB=OFF -DWITH_OPENMP=OFF \
    -DWITH_EIGEN=OFF -DWITH_LAPACK=OFF -DWITH_PROTOBUF=OFF -DWITH_ADE=OFF -DWITH_QUIRC=OFF \
    -DWITH_GTK=OFF -DWITH_QT=OFF -DWITH_FFMPEG=OFF -DWITH_GSTREAMER=OFF -DWITH_V4L=OFF \
    -DWITH_1394=OFF -DWITH_VA=OFF -DWITH_VA_INTEL=OFF -DWITH_CUDA=OFF -DWITH_VTK=OFF \
    -DBUILD_TESTS=OFF -DBUILD_PERF_TESTS=OFF -DBUILD_EXAMPLES=OFF -DBUILD_DOCS=OFF \
    -DBUILD_opencv_apps=OFF -DBUILD_JAVA=OFF -DBUILD_opencv_python3=OFF -DBUILD_opencv_python2=OFF \
    -DOPENCV_GENERATE_PKGCONFIG=OFF >/dev/null
  "$CMAKE" --build "${BUILD}/opencv" --parallel "$JOBS"
  "$CMAKE" --install "${BUILD}/opencv" >/dev/null
  touch "${PREFIX}/opencv/.navasync-${OPENCV_VERSION}"
else
  log "OpenCV ${OPENCV_VERSION} already installed"
fi

# ---------------------------------------------------------------- GoogleTest
if [[ ! -f "${PREFIX}/googletest/.navasync-${GTEST_VERSION}" ]]; then
  fetch "https://github.com/google/googletest/archive/refs/tags/v${GTEST_VERSION}.tar.gz" \
        "${DL}/googletest-${GTEST_VERSION}.tar.gz" "$GTEST_SHA256"
  rm -rf "${SRC}/googletest-${GTEST_VERSION}" "${BUILD}/googletest"
  tar xzf "${DL}/googletest-${GTEST_VERSION}.tar.gz" -C "$SRC"
  log "building GoogleTest ${GTEST_VERSION}"
  "$CMAKE" -S "${SRC}/googletest-${GTEST_VERSION}" -B "${BUILD}/googletest" "${GEN[@]}" \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="${PREFIX}/googletest" \
    -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DBUILD_GMOCK=OFF -DINSTALL_GTEST=ON >/dev/null
  "$CMAKE" --build "${BUILD}/googletest" --parallel "$JOBS"
  "$CMAKE" --install "${BUILD}/googletest" >/dev/null
  touch "${PREFIX}/googletest/.navasync-${GTEST_VERSION}"
else
  log "GoogleTest ${GTEST_VERSION} already installed"
fi

if [[ "${NAVASYNC_SKIP_VEROVIO:-0}" != 1 && ! -f "${PREFIX}/verovio/.navasync-${VEROVIO_VERSION}" ]]; then
  fetch "https://github.com/rism-digital/verovio/archive/refs/tags/version-${VEROVIO_VERSION}.tar.gz" \
        "${DL}/verovio-${VEROVIO_VERSION}.tar.gz" "$VEROVIO_SHA256"
  rm -rf "${SRC}/verovio-version-${VEROVIO_VERSION}" "${BUILD}/verovio"
  tar xzf "${DL}/verovio-${VEROVIO_VERSION}.tar.gz" -C "$SRC"
  log "building Verovio ${VEROVIO_VERSION} (MusicXML input only; several minutes)"
  "$CMAKE" -S "${SRC}/verovio-version-${VEROVIO_VERSION}/cmake" -B "${BUILD}/verovio" "${GEN[@]}" \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="${PREFIX}/verovio" -DBUILD_AS_LIBRARY=ON \
    -DNO_HUMDRUM_SUPPORT=ON -DNO_PAE_SUPPORT=ON -DNO_ABC_SUPPORT=ON -DNO_GABC_SUPPORT=ON \
    -DNO_DARMS_SUPPORT=ON >/dev/null
  "$CMAKE" --build "${BUILD}/verovio" --parallel "$JOBS"
  "$CMAKE" --install "${BUILD}/verovio" >/dev/null
  touch "${PREFIX}/verovio/.navasync-${VEROVIO_VERSION}"
else
  log "Verovio ${VEROVIO_VERSION} already installed or skipped"
fi

# ---------------------------------------------------------------- PDFium
case "$(uname -s)-$(uname -m)" in
  Linux-x86_64)  PDFIUM_PLATFORM="linux-x64" ;;
  Linux-aarch64) PDFIUM_PLATFORM="linux-arm64" ;;
  Darwin-x86_64) PDFIUM_PLATFORM="mac-x64" ;;
  Darwin-arm64)  PDFIUM_PLATFORM="mac-arm64" ;;
  *) die "no PDFium prebuilt mapping for $(uname -s)-$(uname -m); set PDFium_DIR manually" ;;
esac
if [[ ! -f "${PREFIX}/pdfium/.navasync-${PDFIUM_BUILD}" ]]; then
  sum="${PDFIUM_SHA256[$PDFIUM_PLATFORM]:-}"
  [[ -n "$sum" ]] || die "no pinned checksum for pdfium-${PDFIUM_PLATFORM}; add one to PDFIUM_SHA256"
  fetch "https://github.com/bblanchon/pdfium-binaries/releases/download/chromium%2F${PDFIUM_BUILD}/pdfium-${PDFIUM_PLATFORM}.tgz" \
        "${DL}/pdfium-${PDFIUM_PLATFORM}-${PDFIUM_BUILD}.tgz" "$sum"
  rm -rf "${PREFIX}/pdfium" && mkdir -p "${PREFIX}/pdfium"
  tar xzf "${DL}/pdfium-${PDFIUM_PLATFORM}-${PDFIUM_BUILD}.tgz" -C "${PREFIX}/pdfium"
  touch "${PREFIX}/pdfium/.navasync-${PDFIUM_BUILD}"
else
  log "PDFium chromium/${PDFIUM_BUILD} already installed"
fi

log "done. Configure with:"
echo "  cmake --preset default && cmake --build --preset default && ctest --preset default"
[[ $need_cmake == 1 ]] && echo "  (add ${TOOLCHAIN}/bin to PATH first)"
exit 0
