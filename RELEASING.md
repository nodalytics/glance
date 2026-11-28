# Releasing glance

glance uses [Semantic Versioning](https://semver.org/): `MAJOR.MINOR.PATCH`.
The version is baked into every binary at build time via `GLANCE_VERSION` (see
`glance/CMakeLists.txt`); the default there is the in-development version
between releases, and the release workflow overrides it from the version you
enter. Releases are **manual** — nothing publishes on its own.

## Cut a release

1. Update `CHANGELOG.md`: move the `[Unreleased]` items into a new `[x.y.z]`
   section with the date, and open/merge that as a normal PR.
2. Actions tab → **release** → **Run workflow**. Enter the **version** (e.g.
   `0.3.0`, no leading `v`) and tick **publish**.
3. The workflow builds glance on Linux, macOS and Windows (prebuilt OpenCV,
   never a source build), packages each as an archive (the `glance` +
   `glance-server` binaries, the `acr` package, README), creates the `vX.Y.Z`
   tag at the current `main`, and publishes a GitHub Release with the archives
   and auto-generated notes.

## Dry run

Run the same workflow with **publish** off: it builds and uploads the per-OS
archives as workflow artifacts without creating a tag or a release — handy for
checking the packaging before you publish.

## Notes

- The Windows archive bundles the OpenCV runtime DLL (`opencv_world*.dll`) so it
  runs standalone; the Linux/macOS archives expect the distro / Homebrew OpenCV
  at runtime.
- The release build sets `-DGLANCE_APP=OFF` — it ships the CLI + server, not the
  optional Qt admin app.
- CI (`.github/workflows/ci.yml`) is the correctness gate on every PR; the
  release workflow only builds, packages and publishes.
