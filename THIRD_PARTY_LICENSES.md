# Third-party components

| Component | Used for | Licence | Source |
|-----------|----------|---------|--------|
| blues | the engine this port is based on | no licence file upstream, © Gregory Montoir and contributors | https://github.com/cyxx/blues |
| SDL2 | window, input, audio (macOS build, bundled in the app; Emscripten port in the browser) | zlib | https://libsdl.org |
| libmodplug | music playback (linked, not included in the repository) | public domain | https://github.com/Konstanty/libmodplug |
| Emscripten | WebAssembly toolchain and runtime (browser build) | MIT / University of Illinois NCSA | https://emscripten.org |
| stb_image, stb_image_write | PNG reading and writing of HD packs (`third_party/`) | public domain or MIT | https://github.com/nothings/stb |
| Upscayl / Real-ESRGAN models | external tool run by `tools/hdpack/build_pack.py` on the player's machine; not included or linked | AGPL-3.0 (Upscayl), model licences as published | https://github.com/upscayl/upscayl |
| xBR algorithm | HD upscaling; `xbr.c` is an independent C implementation of the published algorithm | algorithm by Hyllian, reference shaders under MIT | https://github.com/libretro/glsl-shaders/tree/master/xbr |

## Not included

**Prehistorik 2** (game code and data, `*.SQZ`, `*.TRK`, the DOS executable) is © 1993 Titus Interactive. Nothing of it is part of this repository; players supply their own copy.
