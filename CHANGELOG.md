# Changelog

All notable changes are documented here. The project follows [Semantic Versioning](https://semver.org).

## [0.4.2] - 2026-12-26

### Fixed
- HD pack: the game no longer seems to freeze at a level end (seen at the end of level 2). A pack lookup used to decode the big HD image of every atlas it compared with. When the cache was full and a sprite matched no atlas, each sprite decoded several 56 MB images again. The comparison now uses the small reference images only. A sprite sheet decodes each matched HD image once, grouped by atlas. If an HD image cannot be read, the sprite falls back to xBR.

## [0.4.1] - 2026-12-20

### Fixed
- Editor: keyboard shortcuts keep working after clicking a toolbar button, a sprite button or the expert-only checkbox.
- Editor: a monster whose type is changed takes the parameters of the first original monster of that type (the walking range of type 9 placed around it) instead of zeros, so it moves.
- Editor: a walker (type 9) keeps its walking range when it is dragged, nudged with the arrows or given a new x.
- Editor: the zone width and height are shown and edited in tiles, as the map frame and the library show them.
- Editor: type 2 vertical range and type 4 radius are signed bytes, as the engine reads them.
- Editor: Cmd/Ctrl+Z while a number field is half typed drops the typed value instead of committing it after the undo.
- Editor: the library is harvested again when new game files are imported.
- README: what the property panel edits for items, platforms and gates.

## [0.4.0] - 2026-12-20

### Added
- Level editor: icon toolbar with undo / redo, object list with tabs (monsters, items, platforms, gates) and a property panel (movement type 0-12, parameters, sprite, energy, score, delay, expert-only flag, position or trigger zone).
- Level editor: add and delete monsters, items and platforms (limits: 150 monsters, 2048-byte monster block, 70 items, 16 platforms); byte-exact undo.
- Level editor: library of the monsters, items and platforms of the 16 original levels with animated cards, properties and levels; place a copy into the current level.
- The Mac app bundles every editor script.

### Fixed
- Zone monsters were drawn off the map; they are now zone frames inside it.
- Static decorations (the spider web) are drawn under the other monsters, not over them.
- Editor: library search resets on open; keys do not act while a form control has focus; the map and the library use the same sprite frames.

## [0.3.0] - 2026-12-20

### Added
- Level editor: move items, monsters and platforms (drag, Shift snaps to the tile grid, arrows nudge, undo).
- Level editor in the macOS app: `SETTINGS > EDITOR` opens a WebKit window (`pre2-editor`) that edits the app's data folder through a local server; `--editor` in the launcher.
- `web/build_editor.sh` builds only the editor page.

## [0.2.0] - 2026-12-20

### Added
- HD modes `4X` (two xBR passes) and `PACK` (AI upscaled HD packs with a pixel-exact match check and xBR 4× fallback), native Retina resolution on macOS.
- HD pack tool chain: `--hd-dump` (levels, sprites, fixed pictures), `tools/hdpack/build_pack.py` (Upscayl models, continuous map upscale cut into per-cell tiles).
- Per element HD (xBR 2×/4×) in the browser too, driven by the in-game settings.
- Save at the start of every level and `CONTINUE` in `LEVEL SELECT`.
- `SETTINGS > CONTROLS`: a key and a controller button for every action; Back = Esc; larger stick dead zone.
- `SETTINGS > FULLSCREEN` and `SETTINGS > WIDTH` (320 / 400 / 432, desktop, at the next start).
- Level viewer and editor (`web/editor`), and `LEVELx.EDT` edited levels in the engine.

### Fixed
- Monster club damage with unsigned energy (1020:8c48) and the 8-bit boss counter clamp (1020:8206).
- More undefined behaviour found by UBSan.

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
