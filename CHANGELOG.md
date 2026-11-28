# Changelog

All notable changes to glance are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/); glance uses
[Semantic Versioning](https://semver.org/). Releases are cut manually — see
[RELEASING.md](RELEASING.md).

## [Unreleased]

### Added
- Colour PNG decode via Google Wuffs on the untrusted `/capture` path: memory-safe and ~1.6× faster than stb (#28), with decode allocations bounded to a per-decode budget (#31).
- OCR-text table parser — OCR word boxes → pot / stacks / bets and player names (#27, closes #8).
- Image preprocessing + reference-region card detector helpers, compiled into the engine (#25, closes #9).
- X11 control-backend integration test, exercised under Xvfb in CI (#29; #12).
- `glance-bench`: end-to-end latency (grab → process → API → act), reported in milliseconds (#30).
- Manual release workflow + SemVer versioning (`.github/workflows/release.yml`, `RELEASING.md`).
- Foundation-model direction: Mamba / state-space models in the docs (#26).

### Changed
- CI binary-size ceiling raised 3 MB → 10 MB — headroom, still strict (#32).

### Fixed
- `decode_png_wuffs` catches `bad_alloc` / `cv::Exception` on the untrusted decode path (#28).

## [0.2.0]

Baseline: the card-vision port, the package system (`glance pkg`), the `glance`
CLI + read-only web dashboard, the Qt admin app, the Slumbot-mirroring control
plane, and the OpenCV `imgcodecs` → stb footprint cut (runtime shared libraries
~135 → ~22).
