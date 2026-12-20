# 🦴 Prehistorik 2 Reboot

**English** · [Magyar](README.hu.md)

A faithful, reverse-engineered port of **Prehistorik 2** (Titus, 1993) for **macOS** and the **browser** (WebAssembly), with an optional **HD renderer**, level select and settings, built on the [blues](https://github.com/cyxx/blues) engine reimplementation.

![version](https://img.shields.io/badge/version-0.4.1-blue)
![license](https://img.shields.io/badge/license-see%20LICENSE-lightgrey)
![C](https://img.shields.io/badge/C-99-00599C?logo=c&logoColor=white)
![SDL2](https://img.shields.io/badge/SDL-2-1d4f91)
![WebAssembly](https://img.shields.io/badge/WebAssembly-Emscripten-654ff0?logo=webassembly&logoColor=white)
![macOS](https://img.shields.io/badge/macOS-11%2B-000000?logo=apple&logoColor=white)

> ⚠️ **No game data is included.** Prehistorik 2 is © Titus Interactive. You need your own copy of the DOS game (for example the GOG release) and point the port at its `*.SQZ` / `*.TRK` files.

---

## 📑 Table of contents

- [Features](#-features)
- [Getting the game data](#-getting-the-game-data)
- [Building](#-building)
- [Running](#-running)
- [Controls](#%EF%B8%8F-controls)
- [HD packs (AI upscaled graphics)](#-hd-packs-ai-upscaled-graphics)
- [Level viewer and editor](#%EF%B8%8F-level-viewer-and-editor)
- [Faithfulness to the original](#-faithfulness-to-the-original)
- [Project layout](#%EF%B8%8F-project-layout)
- [Testing](#-testing)
- [Versioning](#-versioning)
- [Contributing](#-contributing)
- [Licence](#-licence)

## ✨ Features

- **Faithful gameplay**: timings, monster spawning, front tiles, the attract demo and the hidden key combinations follow the original DOS executable, which was disassembled and compared routine by routine.
- **HD modes** (Settings > HD MODE, both on macOS and in the browser):
  - `2X` / `4X`: every sprite, tile and picture is upscaled one by one with xBR (4× = two passes), so the 16-pixel tiles stay seamless;
  - `PACK`: your own **HD pack** of AI upscaled graphics (see below), xBR 4× wherever the pack has nothing. A pack image is only used when it matches what the game draws, so a pack can never show a wrong picture.
  - Native Retina resolution on macOS.
- **Title menu additions**: `3-LEVEL SELECT` (all 10 levels and 6 secret levels, plus `CONTINUE`) and `4-SETTINGS`:
  HD mode, immortality, fullscreen, screen width (320 / 400 / 432 widescreen) and `CONTROLS`.
- **Save and continue**: the game is saved at the start of every level; `LEVEL SELECT > CONTINUE` resumes it with the score, lives and club.
- **Remappable controls**: one key and one controller button for every action (left, right, up, down, fire, jump, look, pause). The arrows, Space/Return and Esc always work in the menus; Back/Select on a controller is Esc.
- **Level viewer and editor**, in the browser and in the macOS app (`SETTINGS > EDITOR`): every level with zoom and pan, tile painting, moving items, monsters, platforms and the start position, a property panel (movement type, parameters, sprite, energy, score, delay, expert-only, trigger zone), adding and deleting objects, and a library of all monsters, items and platforms of the original levels; the game plays the edited level.
- **macOS app** bundle and a **browser** version (keyboard, gamepad, settings saved in IndexedDB).
- Hidden extras of the original: the developers' photos (Ctrl+Alt+E on the game over screen), the credits (Ctrl+Alt+W), F1/F2.

## 💾 Getting the game data

Copy the data files of the DOS version (`*.SQZ`, `*.TRK`) into one folder. With the GOG release they are inside the application bundle. The demo version works too.

## 🔧 Building

### macOS (native)

```sh
brew install sdl2 libmodplug
make            # builds ./blues
make app        # installs the build into "../Prehistorik 2.app" (APP=path to override)
```

### Browser (WebAssembly)

Requires [emsdk](https://emscripten.org/docs/getting_started/downloads.html) in `~/emsdk` and libmodplug in `web/third_party/libmodplug`:

```sh
git clone https://github.com/Konstanty/libmodplug web/third_party/libmodplug
make web        # output in web/dist
web/serve.sh    # http://127.0.0.1:8642
```

The page asks for the game files; they stay in the browser and are never uploaded.

## ▶️ Running

```
blues --datapath=PATH [--scale=N] [--filter=nearest|linear|xbr|xbr4|hdpack] [--hdpack=DIR]
      [--level=NUM] [--fullscreen] [--screensize=WxH]
```

`--filter=xbr` starts in HD 2×, `xbr4` in 4×, `hdpack` with the HD pack (default `<datapath>/hd`, or `--hdpack=DIR`). `--level=NUM` (0–15) starts at a level. Settings, the save game and the controls are kept in the user preferences folder (`~/Library/Application Support/Titus/Prehistorik 2/`).

## 🎮️ Controls

| Key | Action |
|-----|--------|
| Arrows | move, up = jump, down = crouch |
| Space | fire (club) |
| Left Shift | jump (when the separate jump button is on) |
| Num 5 | look ahead |
| P | pause |
| F1 / F2 | lose a life / quit to game over |
| Esc | back to the menu |
| 1–4 | menu choices |
| Alt+Enter / Cmd+F | fullscreen |

Every action can be remapped in `SETTINGS > CONTROLS` (a key and a controller button each). Controllers: d-pad or left stick, A fire, B jump, X look, Start pause, Back = Esc.

## 🖼️ HD packs (AI upscaled graphics)

An HD pack is a folder with `pack.txt` and PNG atlases, built **from your own game data** on your own machine (packs are derived from the copyrighted graphics: never publish them).

```sh
# 1. dump every level, the sprites and the fixed pictures (indexed images + hashes)
./blues --datapath=DATA --hd-dump=/tmp/p2dump
# 2. upscale with an AI model (Upscayl, https://upscayl.org, installed in /Applications) and pack
python3 tools/hdpack/build_pack.py /tmp/p2dump DATA/hd --model ultramix-balanced-4x
#    the title and menu pictures, added to the same pack
python3 tools/hdpack/build_pack.py /tmp/p2dump DATA/hd --pictures /tmp/p2dump --levels none --append
```

Then choose `SETTINGS > HD MODE > PACK` (or start with `--filter=hdpack`). What the pack contains:

- `b` 16×16 blocks of the background and fixed pictures, `s` sprites (one per palette), `t` tiles;
- `c` tiles at one map cell, cut from an upscale of the whole map, so neighbouring tiles join without seams.

Each entry keeps its original 1× image; the renderer uses it only when the pixels on screen match (or a fade of them), and falls back to xBR 4× otherwise. Atlases are loaded on demand (LRU, 512 MB at most).

## 🗺️ Level viewer and editor

- **macOS app**: `SETTINGS > EDITOR > OPEN` in the game, or `open -a "Prehistorik 2" --args --editor`. The editor opens in a window of its own (`pre2-editor`, WebKit) and reads and saves the app's data folder directly through a server on 127.0.0.1 (writes need the window's random token and are limited to `LEVELx.EDT`).
- **Browser**: `web/dist/editor/` (the `pályák` link on the game page). It reads the same game files as the browser game (or asks for the folder).


- every level, normal or light palette; zoom (wheel, pinch, `+`/`-`, `0` = whole level, `1`/`2`/`4`) and pan (drag, arrows, trackpad);
- items, monsters, platforms, gates (with their destination) and the start position, drawn over the map; the cell, tile and its attributes under the cursor;
- tools: pan (`V`), paint (`B`, right click picks), pick (`I`), move objects (`M`: drag an item, monster or platform, Shift snaps to the 16-pixel grid, arrows move the selected one by 1 pixel, Shift+arrows by 16), start position (`S`), undo / redo (`Cmd/Ctrl+Z`), PNG of the whole level;
- **panels**: an icon toolbar (undo / redo, save, library…), on the left an object list with tabs (monsters, items, platforms, gates), on the right the property panel of the selected object;
- **property editing**: monster movement type (0–12, with names) and its parameters, sprite (only the ones with an animation for that type), energy, score, delay / respawn, expert-only flag, position, or the trigger zone in tiles (types 0 and 10, drawn as a frame inside the map); a new type starts from the parameters of its first original monster, and a walker's range (type 9) moves with it; items: sprite, position, y delta; platforms: sprite, position, raw bytes; gates: list only;
- **add and delete** monsters, items and platforms (`N` new, `Delete` removes); limits: 150 monsters, a 2048-byte monster block, 70 items, 16 platforms; undo restores the level byte for byte;
- **library** (`L`): animated cards of every monster, item and platform found in the 16 original levels, with their properties and the levels they appear in; search, and *Lerakás* places a copy in the current level;
- static decorations (type 1, such as the spider web) are drawn under the other monsters;
- **save into the game**: writes `LEVELx.EDT`, the uncompressed level file, which the engine loads instead of `LEVELx.SQZ` (at the next start of that level); in the browser, **download** gives the same file; **original** removes it.

## 🔍 Faithfulness to the original

The reverse engineering notes live outside this repository (the disassembly contains copyrighted code). Every behaviour change in the engine is commented with the address of the original routine, for example `/* original: 1020:2732 */`. Port-only additions are marked `/* port */`.

## 🗂️ Project layout

| Path | What it is |
|------|------------|
| `p2/` | Prehistorik 2 game code (levels, monsters, bosses, menus, `menu_ext.c` for the port menus) |
| `sys_sdl2.c` | SDL2 backend: window, input and remapping, HD renderer |
| `hd.c` | platform independent HD code: upscaling, HD pack loading and frame composition, dumps |
| `xbr.c` | xBR 2× upscaler |
| `third_party/` | stb_image / stb_image_write (PNG) |
| `tools/hdpack/` | HD pack builder (Python, Upscayl) |
| `web/` | WebAssembly backend (`src/`), page (`shell/`) and level editor (`editor/`) |
| `mac/` | macOS app bundle scripts, `mac/editor/` the level editor window and its local server |
| `bb/`, `ja/` | Blues Brothers and Jukebox Adventure (upstream, unchanged) |

## 🧪 Testing

The SDL backend has test hooks driven by environment variables:

| Variable | Effect |
|----------|--------|
| `BLUES_TEST_INPUT=1` | taps fire, then runs right and jumps |
| `BLUES_TEST_INPUT=2` | random explorer input (`BLUES_TEST_SEED`) |
| `BLUES_TEST_KEYS="ms:key,..."` | scripted key presses |
| `BLUES_TEST_EXIT_MS` | quit after the given time |
| `BLUES_DUMP_FRAMES=dir` | save frames as BMP (`BLUES_DUMP_EVERY`) |
| `BLUES_PREF_PATH=dir/` | settings, save game and controls in another folder |
| `BLUES_TEST_CAPTURE=Z` | a remapping prompt receives this key |
| `BLUES_HD_DUMP_PICTURES=dir` | save every distinct non-level screen for the HD pack |

With a sanitizer build (`make CFLAGS="-O1 -g -fsanitize=address,undefined"`) and `SDL_VIDEODRIVER=offscreen`, every level can be run headless.

## 🏷️ Versioning

[Semantic versioning](https://semver.org); the current version is in [`VERSION`](VERSION) and the changes in [`CHANGELOG.md`](CHANGELOG.md). Releases are tagged `vX.Y.Z`.

## 🤝 Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md) and the [Code of Conduct](CODE_OF_CONDUCT.md). Security issues: [SECURITY.md](SECURITY.md).

## 📜 Licence

See [LICENSE](LICENSE) and [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md). The original engine reimplementation is by Gregory Montoir and contributors ([cyxx/blues](https://github.com/cyxx/blues), README kept as [README.upstream.md](README.upstream.md)). Prehistorik 2 and its data are © Titus Interactive and are not part of this project.
