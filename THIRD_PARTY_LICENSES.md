# Third-party components

| Component | Used for | Licence | Source |
|-----------|----------|---------|--------|
| blues | the engine this port is based on | no licence file upstream, © Gregory Montoir and contributors | https://github.com/cyxx/blues |
| SDL2 | window, input, audio (macOS build, bundled in the app; Emscripten port in the browser) | zlib | https://libsdl.org |
| libmodplug | music playback (linked, not included in the repository) | public domain | https://github.com/Konstanty/libmodplug |
| Emscripten | WebAssembly toolchain and runtime (browser build) | MIT / University of Illinois NCSA | https://emscripten.org |
| xBR algorithm | HD upscaling; `xbr.c` is an independent C implementation of the published algorithm | algorithm by Hyllian, reference shaders under MIT | https://github.com/libretro/glsl-shaders/tree/master/xbr |

## Not included

**Prehistorik 2** (game code and data, `*.SQZ`, `*.TRK`, the DOS executable) is © 1993 Titus Interactive. Nothing of it is part of this repository; players supply their own copy.
