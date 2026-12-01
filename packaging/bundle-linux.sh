#!/usr/bin/env bash
# Build glance against the LAPACK-free OpenCV (packaging/build-opencv-nolapack.sh)
# and assemble a self-contained Linux release bundle: the glance + glance-server
# binaries, the bundled OpenCV .so, the acr package, and the README. The binaries
# carry an $ORIGIN/lib rpath, so the bundle runs with no system OpenCV and no
# LD_LIBRARY_PATH — and without liblapack/libblas/libgfortran at all (#41).
#
# Gates before packaging: the full ctest suite (card-vision accuracy gates incl.)
# must pass against the LAPACK-free build, and the packaged binary must resolve
# OpenCV from the bundle with no lapack in its closure.
#
# Usage: bundle-linux.sh VERSION
#   env OPENCV_NOLAPACK_PREFIX  where build-opencv-nolapack.sh installed (default ./opencv-nolapack)
#   env OUT                     output dir (default ./dist)
#   env JOBS                    parallel jobs (default nproc)
set -euo pipefail

VERSION="${1:-dev}"
REPO="$(cd "$(dirname "$0")/.." && pwd)"
GLANCE="$REPO/glance"
INSTALL="${OPENCV_NOLAPACK_PREFIX:-$PWD/opencv-nolapack}/install"
OUT="${OUT:-$PWD/dist}"
JOBS="${JOBS:-$(nproc)}"
BUILD="$GLANCE/build-release"

[ -d "$INSTALL/lib" ] || { echo "no LAPACK-free OpenCV at $INSTALL — run build-opencv-nolapack.sh first" >&2; exit 1; }

echo "[bundle] building glance against LAPACK-free OpenCV ($VERSION)"
cmake -B "$BUILD" -S "$GLANCE" -DCMAKE_BUILD_TYPE=Release \
  -DGLANCE_VERSION="$VERSION" \
  -DOpenCV_DIR="$INSTALL/lib/cmake/opencv4" \
  -DCMAKE_BUILD_WITH_INSTALL_RPATH=ON -DCMAKE_INSTALL_RPATH='$ORIGIN/lib'
cmake --build "$BUILD" -j"$JOBS"

echo "[bundle] gate: ctest against the LAPACK-free build"
LD_LIBRARY_PATH="$INSTALL/lib" ctest --test-dir "$BUILD" --output-on-failure

echo "[bundle] assembling"
NAME="glance-$VERSION-linux-x64"
B="$OUT/$NAME"
rm -rf "$B"; mkdir -p "$B/lib" "$B/packages"
cp "$BUILD/glance" "$BUILD/glance-server" "$B/"
strip --strip-unneeded "$B/glance" "$B/glance-server" 2>/dev/null || true
# Copy exactly the OpenCV .so the binaries NEED (by soname), resolving symlinks.
for bin in "$B/glance" "$B/glance-server"; do
  for so in $(objdump -p "$bin" | awk '/NEEDED/ && /libopencv/ {print $2}'); do
    [ -f "$B/lib/$so" ] || cp "$(readlink -f "$INSTALL/lib/$so")" "$B/lib/$so"
  done
done
cp -r "$GLANCE/packages/acr" "$B/packages/acr"
cp "$REPO/docs/README.md" "$B/README.md" 2>/dev/null || cp "$REPO/README.md" "$B/README.md" 2>/dev/null || true

echo "[bundle] verifying self-containment"
# $ORIGIN/lib rpath must resolve OpenCV to the bundle, with no lapack/blas/gfortran.
# Match the soname field only ($1) and anchor it, so a version/path that contains
# the substring "nolapack" cannot false-positive.
if ldd "$B/glance" | awk '{print $1}' | grep -iqE '^lib(lapack|blas|gfortran|quadmath|openblas)'; then
  echo "[bundle] ERROR: lapack/blas/gfortran in closure:" >&2
  ldd "$B/glance" | awk '{print $1}' | grep -iE '^lib(lapack|blas|gfortran|quadmath|openblas)' >&2
  exit 1
fi
if ! ldd "$B/glance" | grep -q "$B/lib/libopencv_core"; then
  echo "[bundle] ERROR: glance does not resolve OpenCV from the bundle:" >&2; ldd "$B/glance" | grep -i opencv >&2; exit 1
fi
# Run with a cleared LD_LIBRARY_PATH to prove the $ORIGIN rpath alone suffices.
env -u LD_LIBRARY_PATH "$B/glance" --version

( cd "$OUT" && tar czf "$NAME.tar.gz" "$NAME" )
echo "[bundle] -> $OUT/$NAME.tar.gz"
du -sh "$B" "$OUT/$NAME.tar.gz"
