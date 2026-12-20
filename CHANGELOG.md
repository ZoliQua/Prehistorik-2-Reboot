# Changelog

All notable changes are documented here. The project follows [Semantic Versioning](https://semver.org).

## [0.1.0] - 2026-12-20

### Added
- HD mode: per-element xBR 2× upscaling, 640×400 rendering, switchable at run time.
- Title menu: `3-LEVEL SELECT` (16 levels) and `4-SETTINGS` (HD mode, immortality), saved settings.
- Browser (WebAssembly) version with keyboard and gamepad support.
- macOS application bundle (`make app`).
- Hidden extras of the original: developer photos (Ctrl+Alt+E), credits (Ctrl+Alt+W), F1/F2, look ahead (Num 5).
- Test hooks: scripted and random input, frame dumps, exit timer.

### Fixed
- Monsters stopped respawning until the player died (the "drawn this frame" flag was never cleared).
- Front tiles are redrawn only around objects, like the original.
- Attract demo ends after the first death or the level tally, like the original.
- Undefined behaviour (left shift of negative values) found by UBSan.
- macOS build without objcopy.
