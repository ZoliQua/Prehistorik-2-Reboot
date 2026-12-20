# Prehistorik 2 – web port (blues engine → WebAssembly)

- `./build.sh` – builds `dist/` (needs ~/emsdk). Game data is **not** bundled.
- `./serve.sh` – serves it on http://localhost:8642 ; the player drops in their own DOS `*.SQZ`/`*.TRK`
  files once, they are kept in the browser (IndexedDB).
- `src/sys_web.c` – browser backend: software compositing → RGBA frame → `shell/renderer.js` (WebGL xBR / scanline / sharp / nearest).
- `src/main_web.c` – entry point (p2 only). Args: `--level= --width= --cheats= --jumpbutton --dosscroll`.
- Engine sources are used unmodified from `../blues`.
- URL `?autostart` skips the start panel (testing).

## libmodplug

`build.sh` expects libmodplug in `third_party/libmodplug` (not tracked here):

    git clone https://github.com/Konstanty/libmodplug web/third_party/libmodplug
