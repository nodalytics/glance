#!/usr/bin/env bash
# Build + install a minimal, LAPACK-free OpenCV (core, imgproc, photo) for glance
# RELEASE bundles.
#
# Why (#41): the distro's libopencv_core is built WITH_LAPACK, so linking it drags
# liblapack + libblas + libgfortran + libquadmath (~11 MB) into glance's runtime
# closure — linear algebra glance never calls (no SVD/solve/eigen; nm shows zero
# lapack/blas symbols). Building OpenCV with -DWITH_LAPACK=OFF drops that closure
# entirely while keeping every op glance uses, bit-for-bit (proven: the full
# card-vision gate suite passes against this build).
#
# This is a RELEASE-only build. The dev/CI build keeps linking the distro package
# (see AGENTS.md "OpenCV is never built from source" — that convention is about
# the dev workflow's build time, not the shipped artifact).
#
# The installed .so get an $ORIGIN rpath so they find each other (imgproc->core,
# photo->imgproc) from whatever directory a bundle places them in — no
# LD_LIBRARY_PATH, no patchelf. Idempotent: re-running with an existing install is
# a no-op, so CI can cache $PREFIX across runs.
#
# Usage: build-opencv-nolapack.sh [PREFIX]
#   PREFIX            install root (default ./opencv-nolapack); installs to PREFIX/install
#   env OPENCV_VERSION  OpenCV tag to build (default 4.6.0, matching the distro ABI)
#   env JOBS            parallel build jobs (default nproc)
set -euo pipefail

OPENCV_VERSION="${OPENCV_VERSION:-4.6.0}"
PREFIX="${1:-${OPENCV_NOLAPACK_PREFIX:-$PWD/opencv-nolapack}}"
JOBS="${JOBS:-$(nproc)}"
INSTALL="$PREFIX/install"
SRC_ROOT="$PREFIX/src"

if ls "$INSTALL"/lib/libopencv_core.so.* >/dev/null 2>&1; then
  echo "[opencv-nolapack] already installed at $INSTALL (nothing to do)"
  exit 0
fi

mkdir -p "$SRC_ROOT"
SRC="$SRC_ROOT/opencv-$OPENCV_VERSION"
if [ ! -d "$SRC" ]; then
  echo "[opencv-nolapack] downloading OpenCV $OPENCV_VERSION"
  curl -fsSL "https://github.com/opencv/opencv/archive/refs/tags/$OPENCV_VERSION.tar.gz" -o "$SRC_ROOT/opencv.tgz"
  tar xzf "$SRC_ROOT/opencv.tgz" -C "$SRC_ROOT"
fi

echo "[opencv-nolapack] configuring (BUILD_LIST=core,imgproc,photo  WITH_LAPACK=OFF)"
cmake -B "$SRC/build" -S "$SRC" -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_LIST=core,imgproc,photo \
  -DWITH_LAPACK=OFF \
  -DBUILD_SHARED_LIBS=ON \
  -DBUILD_TESTS=OFF -DBUILD_PERF_TESTS=OFF -DBUILD_EXAMPLES=OFF -DBUILD_opencv_apps=OFF \
  -DBUILD_JAVA=OFF -DWITH_IPP=OFF -DWITH_ITT=OFF -DWITH_PROTOBUF=OFF \
  -DWITH_GTK=OFF -DWITH_QT=OFF -DWITH_FFMPEG=OFF -DWITH_V4L=OFF -DWITH_GSTREAMER=OFF \
  -DOPENCV_GENERATE_PKGCONFIG=OFF \
  -DCMAKE_INSTALL_RPATH='$ORIGIN' -DCMAKE_INSTALL_RPATH_USE_LINK_PATH=OFF \
  -DCMAKE_INSTALL_PREFIX="$INSTALL"

echo "[opencv-nolapack] building + installing (-j$JOBS)"
cmake --build "$SRC/build" -j"$JOBS"
cmake --install "$SRC/build"

# Strip for release size.
find "$INSTALL/lib" -name 'libopencv_*.so.*' -type f -exec strip --strip-unneeded {} + 2>/dev/null || true

# Gate: the whole point is a LAPACK-free core.
CORE="$(ls "$INSTALL"/lib/libopencv_core.so.4* | head -1)"
if objdump -p "$CORE" | grep NEEDED | grep -iqE 'lapack|blas|gfortran'; then
  echo "[opencv-nolapack] ERROR: $CORE still needs lapack/blas:" >&2
  objdump -p "$CORE" | grep NEEDED | grep -iE 'lapack|blas|gfortran' >&2
  exit 1
fi
echo "[opencv-nolapack] installed LAPACK-free OpenCV at $INSTALL"
