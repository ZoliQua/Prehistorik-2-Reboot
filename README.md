# 🦴 Prehistorik 2 Reboot

**English** · [Magyar](README.hu.md)

A faithful, reverse-engineered port of **Prehistorik 2** (Titus, 1993) for **macOS** and the **browser** (WebAssembly), with an optional **HD renderer**, level select and settings, built on the [blues](https://github.com/cyxx/blues) engine reimplementation.

![version](https://img.shields.io/badge/version-0.1.0-blue)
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
- [Faithfulness to the original](#-faithfulness-to-the-original)
- [Project layout](#%EF%B8%8F-project-layout)
- [Testing](#-testing)
- [Versioning](#-versioning)
- [Contributing](#-contributing)
- [Licence](#-licence)

## ✨ Features

- **Faithful gameplay**: timings, monster spawning, front tiles, the attract demo and the hidden key combinations follow the original DOS executable, which was disassembled and compared routine by routine.
- **HD mode**: every sprite and tile is upscaled 2× with an xBR filter and the game draws at 640×400. Switchable at run time.
- **Title menu additions**: `3-LEVEL SELECT` (all 10 levels and 6 secret levels) and `4-SETTINGS` (HD mode, immortality). Settings are saved.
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
blues --datapath=PATH [--scale=N] [--filter=nearest|linear|xbr] [--level=NUM] [--fullscreen]
```

`--filter=xbr` starts in HD mode. `--level=NUM` (0–15) starts at a level.

## 🎮️ Controls

| Key | Action |
|-----|--------|
| Arrows | move, up = jump, down = crouch |
| Space / Ctrl | fire (club) |
| Num 5 | look ahead |
| P | pause |
| F1 / F2 | lose a life / quit to game over |
| Esc | back to the menu |
| 1–4 | menu choices |

## 🔍 Faithfulness to the original

The reverse engineering notes live outside this repository (the disassembly contains copyrighted code). Every behaviour change in the engine is commented with the address of the original routine, for example `/* original: 1020:2732 */`. Port-only additions are marked `/* port */`.

## 🗂️ Project layout

| Path | What it is |
|------|------------|
| `p2/` | Prehistorik 2 game code (levels, monsters, bosses, menus, `menu_ext.c` for the port menus) |
| `sys_sdl2.c` | SDL2 backend: window, input, HD renderer |
| `xbr.c` | xBR 2× upscaler |
| `web/` | WebAssembly backend (`src/`) and page (`shell/`) |
| `mac/` | macOS app bundle scripts |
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

With a sanitizer build (`make CFLAGS="-O1 -g -fsanitize=address,undefined"`) and `SDL_VIDEODRIVER=offscreen`, every level can be run headless.

## 🏷️ Versioning

[Semantic versioning](https://semver.org); the current version is in [`VERSION`](VERSION) and the changes in [`CHANGELOG.md`](CHANGELOG.md). Releases are tagged `vX.Y.Z`.

## 🤝 Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md) and the [Code of Conduct](CODE_OF_CONDUCT.md). Security issues: [SECURITY.md](SECURITY.md).

## 📜 Licence

See [LICENSE](LICENSE) and [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md). The original engine reimplementation is by Gregory Montoir and contributors ([cyxx/blues](https://github.com/cyxx/blues), README kept as [README.upstream.md](README.upstream.md)). Prehistorik 2 and its data are © Titus Interactive and are not part of this project.
