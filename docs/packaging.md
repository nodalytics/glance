# Release packaging

`glance` releases are cut by `.github/workflows/release.yml` (manual, from the
Actions tab). It builds on Linux, macOS and Windows, packages each as an archive
(the `glance` + `glance-server` binaries, the `packages/` app packages, the
README), and — with *publish* ticked — creates the `vX.Y.Z` tag and a GitHub
Release. The dev/CI build is unchanged: it links each OS's **prebuilt** OpenCV
(see AGENTS.md, "OpenCV is never built from source").

## The Linux bundle is LAPACK-free (#41)

The distro's `libopencv_core` is built `WITH_LAPACK`, so linking it drags
`liblapack` + `libblas` + `libgfortran` + `libquadmath` — **~11 MB** — into
glance's runtime closure. glance never calls any of it: no SVD / solve / eigen,
and `nm -D` shows zero lapack/blas symbols. It's pure dead weight that rides in
only because the distro package was built with LAPACK.

So the **Linux release** (only) builds a minimal OpenCV with `-DWITH_LAPACK=OFF`
and ships that in a self-contained bundle. Same OpenCV code glance already uses,
just without a backend it never touches — the full card-vision accuracy suite
passes against it, bit-for-bit (the bundle script gates on `ctest`).

This is a **release-only** source build. The "never build OpenCV from source"
convention is about the dev workflow's build time; a one-off build for the shipped
artifact is a different trade (and the result is cached across release runs).

### How it's built

Two scripts under `packaging/`, run by the Linux release job:

- **`build-opencv-nolapack.sh [PREFIX]`** — downloads OpenCV (pinned
  `OPENCV_VERSION`, default 4.6.0 to match the distro ABI), builds just
  `core,imgproc,photo` with `-DWITH_LAPACK=OFF`, and installs to `PREFIX/install`.
  The `.so` get an `$ORIGIN` rpath so they find each other from any directory.
  Idempotent — an existing install is a no-op, so CI caches `PREFIX/install`.
- **`bundle-linux.sh VERSION`** — builds glance against that OpenCV (binaries get
  an `$ORIGIN/lib` rpath), **gates on the full `ctest` suite** (card-vision
  accuracy included), then assembles `glance-<version>-linux-x64/` with the
  binaries, the OpenCV `.so` under `lib/`, the `acr` package and the README, and
  verifies the result resolves OpenCV from the bundle with **no lapack/blas/gfortran
  in its closure** and runs with no `LD_LIBRARY_PATH`.

### Build a release bundle locally

```sh
# from the repo root
packaging/build-opencv-nolapack.sh                 # -> ./opencv-nolapack/install
packaging/bundle-linux.sh 0.3.0                     # -> ./dist/glance-0.3.0-linux-x64.tar.gz
```

The bundle runs anywhere with a stock glibc — no system OpenCV, no LAPACK,
no `LD_LIBRARY_PATH`.

### Footprint

The ~11 MB `liblapack`/`libblas`/`libgfortran`/`libquadmath` closure is gone. The
minimal OpenCV `.so` are a little larger than the distro's tuned build (no shared
IPP/optimizer blobs), so the **net** saving is in the ~7–8 MB range as built, and
can be pushed toward the full 11 MB by matching the distro's optimization flags.
The resulting bundle is ~15 MB unpacked (binaries + the three OpenCV `.so` + the
`acr` package), ~6 MB as a `.tar.gz`, and runs with no system OpenCV or LAPACK at
all.

### macOS / Windows

Unchanged. The Windows archive already bundles `opencv_world*.dll`; macOS links
Homebrew's OpenCV. Their footprint story differs from the Linux LAPACK pull and is
out of scope for #41.
