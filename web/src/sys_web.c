/*
 * Browser backend for the blues engine (Prehistorik 2).
 *
 * Video: the frame (background + sprites) is composited in software at the
 * native resolution into an RGBA buffer, which JavaScript uploads into a WebGL
 * texture and draws through an upscaling shader (see web/shell/renderer.js).
 * Input: keyboard / gamepad / touch are handled in JavaScript and pushed in
 * through the exported web_* functions.
 * Audio: SDL2 (Emscripten port) audio callback.
 * Blocking game loops yield to the browser through Asyncify (emscripten_sleep).
 */

#include <SDL.h>
#include <emscripten.h>
#include "sys.h"
#include "util.h"
#include "hd.h"

#define COPPER_BARS_H 80
#define MAX_SPRITES 256
#define FADE_STEPS 16

struct spritesheet_t {
	int count;
	struct sys_rect_t *r;
	int w, h;
	uint8_t *indices;   /* 8 bit source, kept when the sheet follows palette changes */
	uint32_t *rgba;     /* converted pixels, 0 = transparent */
	uint8_t color_key;
	bool update_pal;
	/* HD: the sheet upscaled by _hd, premultiplied ARGB (the front tiles keep only the alpha) */
	uint32_t *hd;
	uint8_t *hd_mask;
	int hd_scale;
	uint32_t hd_pal_version;
};

static struct spritesheet_t _spritesheets[RENDER_SPR_COUNT];

struct sprite_t {
	int sheet;
	int num;
	int x, y;
	bool xflip;
};

static struct sprite_t _sprites[MAX_SPRITES];
static int _sprites_count;
static struct sys_rect_t _sprites_cliprect;

static int _screen_w, _screen_h;
static int _shake_dx, _shake_dy;

/* Two palettes, mirroring the SDL2 backend: _screen_palette is used for the
 * background bitmap, _sheet_palette (the SDL_Palette there) for sprite sheets.
 * set_palette_color() only touches the former. */
static uint32_t _screen_palette[256];
static uint32_t _sheet_palette[256];

static uint32_t *_background;   /* converted copy_bitmap() output */
static uint32_t *_frame;        /* composited output handed to JS */
static int _copper_color_key;
static uint32_t _copper_palette[COPPER_BARS_H];

static bool _paused;
/* HD (per element, like the SDL2 backend): scale 1, 2 or 4 */
static int _hd = 1, _hd_mode = HD_MODE_OFF;
static uint32_t _pal_version;
static uint32_t *_argb_bg, *_hd_bg, *_hd_frame, *_hd_out;
/* diagnostics, read from JavaScript with web_debug() */
static uint32_t _dbg_polls, _dbg_sleeps, _dbg_last_sleep_ms, _dbg_presents;
static bool _audio_open;

static inline uint32_t rgba(int r, int g, int b) {
	/* little endian: bytes in memory are R,G,B,A */
	return 0xFF000000u | (b << 16) | (g << 8) | r;
}

static void web_init() {
	SDL_Init(SDL_INIT_AUDIO);
	_screen_w = _screen_h = 0;
	memset(_screen_palette, 0, sizeof(_screen_palette));
	memset(_sheet_palette, 0, sizeof(_sheet_palette));
	_copper_color_key = -1;
}

static void web_fini() {
	free(_background);
	_background = 0;
	free(_frame);
	_frame = 0;
	SDL_Quit();
}

static void apply_hd_mode(int mode);

static void web_set_screen_size(int w, int h, const char *caption, int scale, const char *filter, bool fullscreen) {
	assert(_screen_w == 0 && _screen_h == 0);
	_screen_w = w;
	_screen_h = h;
	_background = (uint32_t *)calloc(w * h, sizeof(uint32_t));
	_frame = (uint32_t *)calloc(w * h, sizeof(uint32_t));
	if (!_background || !_frame) {
		print_error("Failed to allocate screen buffer");
	}
	_sprites_cliprect.x = 0;
	_sprites_cliprect.y = 0;
	_sprites_cliprect.w = w;
	_sprites_cliprect.h = h;
	EM_ASM({ if (Module.onScreenSize) Module.onScreenSize($0, $1); }, w, h);
	apply_hd_mode(EM_ASM_INT({ return Module.getHdMode ? Module.getHdMode() : 0; }));
}

static uint32_t convert_amiga_color(uint16_t color) {
	const int r = ((color >> 8) & 15) * 17;
	const int g = ((color >> 4) & 15) * 17;
	const int b = ( color       & 15) * 17;
	return rgba(r, g, b);
}

static void convert_sheet(struct spritesheet_t *sheet, const uint8_t *src) {
	++_pal_version;
	for (int i = 0; i < sheet->w * sheet->h; ++i) {
		const uint8_t c = src[i];
		sheet->rgba[i] = (c == sheet->color_key) ? 0 : _sheet_palette[c];
	}
}

static void refresh_sheets() {
	for (int i = 0; i < RENDER_SPR_COUNT; ++i) {
		struct spritesheet_t *sheet = &_spritesheets[i];
		if (sheet->indices) {
			convert_sheet(sheet, sheet->indices);
		}
	}
}

static void web_set_palette_amiga(const uint16_t *colors, int offset) {
	for (int i = 0; i < 16; ++i) {
		_screen_palette[offset + i] = convert_amiga_color(colors[i]);
		_sheet_palette[offset + i] = _screen_palette[offset + i];
	}
}

static void web_set_copper_bars(const uint16_t *data) {
	if (!data) {
		_copper_color_key = -1;
	} else {
		_copper_color_key = (data[0] - 0x180) / 2;
		const uint16_t *src = data + 1;
		uint32_t *dst = _copper_palette;
		for (int i = 0; i < COPPER_BARS_H / 5; ++i) {
			const int j = i + 1;
			*dst++ = convert_amiga_color(src[j]);
			*dst++ = convert_amiga_color(src[i]);
			*dst++ = convert_amiga_color(src[j]);
			*dst++ = convert_amiga_color(src[i]);
			*dst++ = convert_amiga_color(src[j]);
		}
	}
}

static void web_set_screen_palette(const uint8_t *colors, int offset, int count, int depth) {
	const int shift = 8 - depth;
	for (int i = 0; i < count; ++i) {
		int r = *colors++;
		int g = *colors++;
		int b = *colors++;
		if (depth != 8) {
			r = (r << shift) | (r >> (depth - shift));
			g = (g << shift) | (g >> (depth - shift));
			b = (b << shift) | (b >> (depth - shift));
		}
		_screen_palette[offset + i] = rgba(r, g, b);
		_sheet_palette[offset + i] = _screen_palette[offset + i];
	}
	refresh_sheets();
}

static void web_set_palette_color(int i, const uint8_t *colors) {
	int r = colors[0];
	r = (r << 2) | (r >> 4);
	int g = colors[1];
	g = (g << 2) | (g >> 4);
	int b = colors[2];
	b = (b << 2) | (b >> 4);
	_screen_palette[i] = rgba(r, g, b);
}

/* --- compositing --------------------------------------------------------- */

static void blit_sprites(const struct sys_rect_t *clip) {
	const int cx0 = MAX(clip->x, 0);
	const int cy0 = MAX(clip->y, 0);
	const int cx1 = MIN(clip->x + clip->w, _screen_w);
	const int cy1 = MIN(clip->y + clip->h, _screen_h);
	for (int i = 0; i < _sprites_count; ++i) {
		const struct sprite_t *spr = &_sprites[i];
		const struct spritesheet_t *sheet = &_spritesheets[spr->sheet];
		if (!sheet->rgba || spr->num >= sheet->count) {
			continue;
		}
		const struct sys_rect_t *r = &sheet->r[spr->num];
		const int dx = spr->x + _shake_dx;
		const int dy = spr->y + _shake_dy;
		const int x0 = MAX(dx, cx0);
		const int y0 = MAX(dy, cy0);
		const int x1 = MIN(dx + r->w, cx1);
		const int y1 = MIN(dy + r->h, cy1);
		for (int y = y0; y < y1; ++y) {
			const uint32_t *src = sheet->rgba + (r->y + (y - dy)) * sheet->w + r->x;
			uint32_t *dst = _frame + y * _screen_w;
			for (int x = x0; x < x1; ++x) {
				const int sx = spr->xflip ? (r->w - 1 - (x - dx)) : (x - dx);
				const uint32_t c = src[sx];
				if (c) {
					dst[x] = c;
				}
			}
		}
	}
}

/* RGBA (bytes R,G,B,A) <-> ARGB */
static inline uint32_t to_argb(uint32_t c) {
	return (c & 0xFF00FF00u) | ((c & 255) << 16) | ((c >> 16) & 255);
}

static void build_hd_sheet(struct spritesheet_t *sheet, int spr_type) {
	const int S = _hd;
	if (sheet->hd && sheet->hd_scale == S && (sheet->hd_pal_version == _pal_version || !sheet->update_pal)) {
		return;
	}
	if (sheet->hd_mask && sheet->hd_scale == S) {
		return; /* the mask does not depend on the palette */
	}
	free(sheet->hd);
	free(sheet->hd_mask);
	sheet->hd = 0;
	sheet->hd_mask = 0;
	sheet->hd_scale = S;
	sheet->hd_pal_version = _pal_version;
	const bool tiles = (spr_type == RENDER_SPR_FG);
	const int W = sheet->w * S, H = sheet->h * S;
	uint32_t *pixels = (uint32_t *)calloc(W * H, sizeof(uint32_t));
	enum { PAD = 2 };
	int max_w = 0, max_h = 0;
	for (int n = 0; n < sheet->count; ++n) {
		max_w = MAX(max_w, sheet->r[n].w);
		max_h = MAX(max_h, sheet->r[n].h);
	}
	const int tw = max_w + 2 * PAD, th = max_h + 2 * PAD;
	uint32_t *tmp = (uint32_t *)malloc(tw * th * sizeof(uint32_t));
	uint32_t *tmp2 = (uint32_t *)malloc(tw * th * S * S * sizeof(uint32_t));
	if (!pixels || !tmp || !tmp2) {
		free(pixels); free(tmp); free(tmp2);
		return;
	}
	for (int n = 0; n < sheet->count; ++n) {
		const struct sys_rect_t *r = &sheet->r[n];
		if (r->w <= 0 || r->h <= 0) {
			continue;
		}
		const int sw = r->w + 2 * PAD, sh = r->h + 2 * PAD;
		memset(tmp, 0, sw * sh * sizeof(uint32_t));
		for (int y = 0; y < sh; ++y) {
			int sy = y - PAD;
			if (tiles) {
				sy = MAX(0, MIN(sy, r->h - 1));
			} else if (sy < 0 || sy >= r->h) {
				continue;
			}
			for (int x = 0; x < sw; ++x) {
				int sx = x - PAD;
				if (tiles) {
					sx = MAX(0, MIN(sx, r->w - 1));
				} else if (sx < 0 || sx >= r->w) {
					continue;
				}
				const uint32_t c = sheet->rgba[(r->y + sy) * sheet->w + r->x + sx];
				tmp[y * sw + x] = tiles ? (c ? 0xFFFFFFFF : 0) : to_argb(c);
			}
		}
		hd_scale(tmp, sw, sh, sw, tmp2, sw * S, S);
		for (int y = 0; y < r->h * S; ++y) {
			memcpy(pixels + (r->y * S + y) * W + r->x * S, tmp2 + (y + S * PAD) * sw * S + S * PAD, r->w * S * sizeof(uint32_t));
		}
	}
	free(tmp);
	free(tmp2);
	if (tiles) {
		sheet->hd_mask = (uint8_t *)malloc(W * H);
		for (int i = 0; sheet->hd_mask && i < W * H; ++i) {
			sheet->hd_mask[i] = pixels[i] >> 24;
		}
		free(pixels);
	} else {
		sheet->hd = pixels;
	}
}

static inline uint32_t blend_premul(uint32_t d, uint32_t s) {
	const uint32_t a = s >> 24;
	if (a == 255) {
		return s;
	}
	const uint32_t ia = 255 - a;
	uint32_t r = ((s >> 16) & 255) + (((d >> 16) & 255) * ia + 127) / 255;
	uint32_t g = ((s >> 8) & 255) + (((d >> 8) & 255) * ia + 127) / 255;
	uint32_t b = (s & 255) + ((d & 255) * ia + 127) / 255;
	return 0xFF000000u | (MIN(r, 255) << 16) | (MIN(g, 255) << 8) | MIN(b, 255);
}

/* HD frame: the background upscaled, the sprites upscaled one by one, the front tiles taken from
 * the upscaled background through their upscaled mask */
static void compose_frame_hd() {
	const int S = _hd, W = _screen_w * S, H = _screen_h * S;
	for (int i = 0; i < _screen_w * _screen_h; ++i) {
		_argb_bg[i] = to_argb(_background[i]);
	}
	hd_scale(_argb_bg, _screen_w, _screen_h, _screen_w, _hd_bg, W, S);
	const int sdx = _shake_dx * S, sdy = _shake_dy * S;
	for (int y = 0; y < H; ++y) {
		const int sy = y - sdy;
		uint32_t *dst = _hd_frame + y * W;
		if (sy < 0 || sy >= H) {
			memset(dst, 0, W * sizeof(uint32_t));
			continue;
		}
		for (int x = 0; x < W; ++x) {
			const int sx = x - sdx;
			dst[x] = (sx < 0 || sx >= W) ? 0xFF000000u : _hd_bg[sy * W + sx];
		}
	}
	const int cx0 = MAX(_sprites_cliprect.x, 0) * S, cy0 = MAX(_sprites_cliprect.y, 0) * S;
	const int cx1 = MIN(_sprites_cliprect.x + _sprites_cliprect.w, _screen_w) * S;
	const int cy1 = MIN(_sprites_cliprect.y + _sprites_cliprect.h, _screen_h) * S;
	for (int i = 0; i < _sprites_count; ++i) {
		const struct sprite_t *spr = &_sprites[i];
		struct spritesheet_t *sheet = &_spritesheets[spr->sheet];
		if (!sheet->rgba || spr->num >= sheet->count) {
			continue;
		}
		build_hd_sheet(sheet, spr->sheet);
		const struct sys_rect_t *r = &sheet->r[spr->num];
		const int dx = (spr->x + _shake_dx) * S, dy = (spr->y + _shake_dy) * S;
		const int rw = r->w * S, rh = r->h * S;
		const int x0 = MAX(dx, cx0), y0 = MAX(dy, cy0);
		const int x1 = MIN(dx + rw, cx1), y1 = MIN(dy + rh, cy1);
		for (int y = y0; y < y1; ++y) {
			uint32_t *dst = _hd_frame + y * W;
			for (int x = x0; x < x1; ++x) {
				const int sx = spr->xflip ? (rw - 1 - (x - dx)) : (x - dx);
				const int offset = (r->y * S + (y - dy)) * sheet->w * S + r->x * S + sx;
				if (sheet->hd_mask) {
					const uint32_t a = sheet->hd_mask[offset];
					const int by = y - sdy, bx = x - sdx;
					if (a && by >= 0 && by < H && bx >= 0 && bx < W) {
						const uint32_t c = _hd_bg[by * W + bx];
						const uint32_t s = (a << 24) | ((((c >> 16) & 255) * a / 255) << 16) | ((((c >> 8) & 255) * a / 255) << 8) | ((c & 255) * a / 255);
						dst[x] = blend_premul(dst[x], s);
					}
				} else if (sheet->hd) {
					const uint32_t c = sheet->hd[offset];
					if (c >> 24) {
						dst[x] = blend_premul(dst[x], c);
					}
				}
			}
		}
	}
	for (int i = 0; i < W * H; ++i) {
		_hd_out[i] = to_argb(_hd_frame[i]) | 0xFF000000u; /* the swap is its own inverse */
	}
}

static void compose_frame() {
	if (_hd > 1) {
		compose_frame_hd();
		return;
	}
	/* background, offset by the screen shake */
	const uint32_t black = rgba(0, 0, 0);
	for (int y = 0; y < _screen_h; ++y) {
		const int sy = y - _shake_dy;
		uint32_t *dst = _frame + y * _screen_w;
		if (sy < 0 || sy >= _screen_h) {
			for (int x = 0; x < _screen_w; ++x) dst[x] = black;
			continue;
		}
		const uint32_t *src = _background + sy * _screen_w;
		for (int x = 0; x < _screen_w; ++x) {
			const int sx = x - _shake_dx;
			dst[x] = (sx < 0 || sx >= _screen_w) ? black : src[sx];
		}
	}
	blit_sprites(&_sprites_cliprect);
}

/* darken: 0 = unchanged, 255 = black */
static uint32_t *out_frame() {
	return (_hd > 1) ? _hd_out : _frame;
}

static void darken_frame(int alpha) {
	if (alpha <= 0) {
		return;
	}
	const int k = 255 - alpha;
	uint8_t *p = (uint8_t *)out_frame();
	for (int i = 0; i < _screen_w * _screen_h * _hd * _hd; ++i, p += 4) {
		p[0] = p[0] * k / 255;
		p[1] = p[1] * k / 255;
		p[2] = p[2] * k / 255;
	}
}

static void present() {
	++_dbg_presents;
	EM_ASM({ if (Module.presentFrame) Module.presentFrame($0, $1, $2); }, out_frame(), _screen_w * _hd, _screen_h * _hd);
}


static void web_sleep(int duration) {
	++_dbg_sleeps;
	_dbg_last_sleep_ms = duration;
	emscripten_sleep(duration > 0 ? duration : 0);
}

EMSCRIPTEN_KEEPALIVE uint32_t web_debug(int what) {
	switch (what) {
	case 0: return _dbg_polls;
	case 1: return _dbg_sleeps;
	case 2: return _dbg_last_sleep_ms;
	case 3: return _dbg_presents;
	case 5: { /* non-black pixels in the background */
		uint32_t n = 0;
		for (int i = 0; i < _screen_w * _screen_h; ++i) n += (_background[i] & 0xFFFFFF) != 0;
		return n;
	}
	case 6: { /* non-zero screen palette entries */
		uint32_t n = 0;
		for (int i = 0; i < 256; ++i) n += (_screen_palette[i] & 0xFFFFFF) != 0;
		return n;
	}
	case 7: return _sprites_count;
	case 8: return g_sys.input.ctrl | (g_sys.input.alt << 1) | (g_sys.input.key_w << 2) | (g_sys.input.f1 << 3);
	case 4: return g_sys.input.space | (g_sys.input.digit1 << 1) | (g_sys.input.escape << 2) | (g_sys.input.direction << 4);
	}
	return 0;
}

static void fade_palette_helper(int in) {
	for (int i = 0; i <= FADE_STEPS; ++i) {
		int alpha = 255 * i / FADE_STEPS;
		if (in) {
			alpha = 255 - alpha;
		}
		compose_frame();
		darken_frame(alpha);
		present();
		web_sleep(30);
	}
}

static void web_fade_in_palette() {
	if (!g_sys.input.quit) {
		fade_palette_helper(1);
	}
}

static void web_fade_out_palette() {
	if (!g_sys.input.quit) {
		fade_palette_helper(0);
	}
}

static void web_transition_screen(enum sys_transition_e type, bool open) {
	const int S = _hd, ow = _screen_w * S, oh = _screen_h * S;
	for (int i = 0; i <= FADE_STEPS; ++i) {
		const int step = open ? i : (FADE_STEPS - i);
		struct sys_rect_t r;
		r.w = _screen_w * step / FADE_STEPS;
		r.h = (type == TRANSITION_CURTAIN) ? _screen_h : (_screen_h * step / FADE_STEPS);
		r.x = (_screen_w - r.w) / 2;
		r.y = (_screen_h - r.h) / 2;
		/* the frame without the screen shake, black outside the reveal rectangle */
		const int sdx = _shake_dx, sdy = _shake_dy;
		_shake_dx = _shake_dy = 0;
		compose_frame();
		_shake_dx = sdx;
		_shake_dy = sdy;
		uint32_t *out = out_frame();
		const uint32_t black = rgba(0, 0, 0);
		for (int y = 0; y < oh; ++y) {
			const bool row_in = (y >= r.y * S && y < (r.y + r.h) * S);
			for (int x = 0; x < ow; ++x) {
				if (!row_in || x < r.x * S || x >= (r.x + r.w) * S) {
					out[y * ow + x] = black;
				}
			}
		}
		present();
		web_sleep(30);
	}
}

static void web_copy_bitmap(const uint8_t *p, int w, int h) {
	if (w != _screen_w || h != _screen_h) {
		memset(_background, 0, _screen_w * _screen_h * sizeof(uint32_t));
		const int offset_x = (_screen_w - w) / 2;
		const int offset_y = (_screen_h - h) / 2;
		for (int j = 0; j < h; ++j) {
			for (int i = 0; i < w; ++i) {
				_background[(offset_y + j) * _screen_w + (offset_x + i)] = _screen_palette[*p++];
			}
		}
	} else if (_copper_color_key != -1) {
		for (int j = 0; j < _screen_h; ++j) {
			const int color = (j * 200 / _screen_h) / 2;
			if (color < COPPER_BARS_H) {
				const uint32_t line_color = _copper_palette[color];
				for (int i = 0; i < _screen_w; ++i) {
					_background[j * _screen_w + i] = (p[i] == _copper_color_key) ? line_color : _screen_palette[p[i]];
				}
			} else {
				for (int i = 0; i < _screen_w; ++i) {
					_background[j * _screen_w + i] = _screen_palette[p[i]];
				}
			}
			p += _screen_w;
		}
	} else {
		for (int i = 0; i < _screen_w * _screen_h; ++i) {
			_background[i] = _screen_palette[p[i]];
		}
	}
}

static void web_update_screen() {
	compose_frame();
	present();
}

static void render_pause_overlay() {
	compose_frame();
	darken_frame(160);
	/* pause icon: two vertical bars */
	const int ow = _screen_w * _hd, oh = _screen_h * _hd;
	uint32_t *out = out_frame();
	const int bar_w = MAX(ow / 53, 2);
	const int bar_h = oh / 8;
	const int gap = bar_w;
	const int y0 = (oh - bar_h) / 2;
	const int xs[2] = { (ow - gap) / 2 - bar_w, (ow + gap) / 2 };
	for (int b = 0; b < 2; ++b) {
		for (int y = y0; y < y0 + bar_h; ++y) {
			for (int x = xs[b]; x < xs[b] + bar_w; ++x) {
				out[y * ow + x] = rgba(230, 230, 230);
			}
		}
	}
	present();
}

static void web_shake_screen(int dx, int dy) {
	_shake_dx = dx;
	_shake_dy = dy;
}

/* Key releases are applied one poll late, so a press and release that both
 * happen between two engine polls (a quick tap) is still seen as pressed. */
static uint32_t _release_pending, _release_deferred;

static void apply_key(int key, int down);

static void web_process_events() {
	++_dbg_polls;
	for (int k = 0; k < 32; ++k) {
		if (_release_deferred & (1u << k)) {
			apply_key(k, 0);
		}
	}
	_release_deferred = _release_pending;
	_release_pending = 0;
	bool was_paused = false;
	while (_paused && !g_sys.input.quit) {
		if (!was_paused) {
			was_paused = true;
			if (_audio_open) SDL_PauseAudio(1);
		}
		render_pause_overlay();
		web_sleep(100);
	}
	if (was_paused && _audio_open) {
		SDL_PauseAudio(0);
	}
}

static uint32_t web_get_timestamp() {
	return (uint32_t)emscripten_get_now();
}

static void web_start_audio(sys_audio_cb callback, void *param) {
	SDL_AudioSpec desired;
	memset(&desired, 0, sizeof(desired));
	desired.freq = SYS_AUDIO_FREQ;
	desired.format = AUDIO_S16;
	desired.channels = 1;
	desired.samples = 1024;
	desired.callback = callback;
	desired.userdata = param;
	if (SDL_OpenAudio(&desired, 0) == 0) {
		_audio_open = true;
		SDL_PauseAudio(0);
	} else {
		print_warning("SDL_OpenAudio failed: %s", SDL_GetError());
	}
}

static void web_stop_audio() {
	if (_audio_open) {
		SDL_CloseAudio();
		_audio_open = false;
	}
}

static void web_lock_audio() {
	if (_audio_open) SDL_LockAudio();
}

static void web_unlock_audio() {
	if (_audio_open) SDL_UnlockAudio();
}

static void render_unload_sprites(int spr_type);

static void render_load_sprites(int spr_type, int count, const struct sys_rect_t *r, const uint8_t *data, int w, int h, uint8_t color_key, bool update_pal) {
	assert(spr_type < RENDER_SPR_COUNT);
	struct spritesheet_t *sheet = &_spritesheets[spr_type];
	if (sheet->rgba) {
		render_unload_sprites(spr_type);
	}
	sheet->count = count;
	sheet->r = (struct sys_rect_t *)malloc(count * sizeof(struct sys_rect_t));
	memcpy(sheet->r, r, count * sizeof(struct sys_rect_t));
	sheet->w = w;
	sheet->h = h;
	sheet->color_key = color_key;
	sheet->update_pal = update_pal;
	sheet->rgba = (uint32_t *)malloc(w * h * sizeof(uint32_t));
	if (update_pal) {
		sheet->indices = (uint8_t *)malloc(w * h);
		memcpy(sheet->indices, data, w * h);
	}
	convert_sheet(sheet, data);
}

static void render_unload_sprites(int spr_type) {
	struct spritesheet_t *sheet = &_spritesheets[spr_type];
	free(sheet->r);
	free(sheet->indices);
	free(sheet->rgba);
	free(sheet->hd);
	free(sheet->hd_mask);
	memset(sheet, 0, sizeof(struct spritesheet_t));
}

static void render_add_sprite(int spr_type, int frame, int x, int y, int xflip) {
	if (_sprites_count >= MAX_SPRITES) {
		return;
	}
	struct sprite_t *spr = &_sprites[_sprites_count];
	spr->sheet = spr_type;
	spr->num = frame;
	spr->x = x;
	spr->y = y;
	spr->xflip = xflip;
	++_sprites_count;
}

static void render_clear_sprites() {
	_sprites_count = 0;
}

static void render_set_sprites_clipping_rect(int x, int y, int w, int h) {
	_sprites_cliprect.x = x;
	_sprites_cliprect.y = y;
	_sprites_cliprect.w = w;
	_sprites_cliprect.h = h;
}

static void print_log(FILE *fp, const char *s) {
}

/* HD mode = the xBR filter of the page renderer (the page keeps it in its own settings too) */
static int web_get_hd_modes() {
	return (1 << HD_MODE_OFF) | (1 << HD_MODE_XBR2) | (1 << HD_MODE_XBR4);
}

static void apply_hd_mode(int mode) {
	if (mode < 0 || mode >= HD_MODE_COUNT || (web_get_hd_modes() & (1 << mode)) == 0) {
		mode = HD_MODE_OFF;
	}
	_hd_mode = mode;
	_hd = (mode == HD_MODE_XBR4) ? 4 : (mode == HD_MODE_XBR2 ? 2 : 1);
	free(_argb_bg); free(_hd_bg); free(_hd_frame); free(_hd_out);
	_argb_bg = _hd_bg = _hd_frame = _hd_out = 0;
	if (_hd > 1 && _screen_w) {
		const int n = _screen_w * _hd * _screen_h * _hd;
		_argb_bg = (uint32_t *)malloc(_screen_w * _screen_h * sizeof(uint32_t));
		_hd_bg = (uint32_t *)malloc(n * sizeof(uint32_t));
		_hd_frame = (uint32_t *)malloc(n * sizeof(uint32_t));
		_hd_out = (uint32_t *)malloc(n * sizeof(uint32_t));
		if (!_argb_bg || !_hd_bg || !_hd_frame || !_hd_out) {
			_hd = 1;
			_hd_mode = HD_MODE_OFF;
		}
	}
}

/* HD mode: per element upscaling done here; the page keeps the choice in its settings */
static void web_set_hd_mode(int mode) {
	if (mode == _hd_mode) {
		return;
	}
	apply_hd_mode(mode);
	EM_ASM({ if (Module.setHdMode) Module.setHdMode($0); }, _hd_mode);
	compose_frame();
	present();
}

static int web_get_hd_mode() {
	return _hd_mode;
}

static const char *web_get_pref_path() {
	return "/data/";
}

static void web_storage_changed() {
	EM_ASM({ if (Module.FS) Module.FS.syncfs(false, function() {}); });
}

/* --- exported to JavaScript ---------------------------------------------- */

enum {
	WEB_KEY_LEFT = 0, WEB_KEY_RIGHT, WEB_KEY_UP, WEB_KEY_DOWN,
	WEB_KEY_FIRE, WEB_KEY_JUMP, WEB_KEY_ESCAPE,
	WEB_KEY_DIGIT1, WEB_KEY_DIGIT2, WEB_KEY_DIGIT3,
	WEB_KEY_LOOK, WEB_KEY_F1, WEB_KEY_F2, WEB_KEY_CTRL, WEB_KEY_ALT, WEB_KEY_W, WEB_KEY_E,
	WEB_KEY_DIGIT4
};

static void apply_key(int key, int down) {
	struct input_t *input = &g_sys.input;
	uint8_t mask = 0;
	switch (key) {
	case WEB_KEY_LEFT:  mask = INPUT_DIRECTION_LEFT; break;
	case WEB_KEY_RIGHT: mask = INPUT_DIRECTION_RIGHT; break;
	case WEB_KEY_UP:    mask = INPUT_DIRECTION_UP; break;
	case WEB_KEY_DOWN:  mask = INPUT_DIRECTION_DOWN; break;
	case WEB_KEY_FIRE:  input->space = down; break;
	case WEB_KEY_JUMP:  input->jump = down; break;
	case WEB_KEY_ESCAPE: input->escape = down; break;
	case WEB_KEY_DIGIT1: input->digit1 = down; break;
	case WEB_KEY_DIGIT2: input->digit2 = down; break;
	case WEB_KEY_DIGIT3: input->digit3 = down; break;
	case WEB_KEY_DIGIT4: input->digit4 = down; break;
	case WEB_KEY_LOOK:   input->look = down; break;
	case WEB_KEY_F1:     input->f1 = down; break;
	case WEB_KEY_F2:     input->f2 = down; break;
	case WEB_KEY_CTRL:   input->ctrl = down; break;
	case WEB_KEY_ALT:    input->alt = down; break;
	case WEB_KEY_W:      input->key_w = down; break;
	case WEB_KEY_E:      input->key_e = down; break;
	}
	if (mask) {
		if (down) {
			input->direction |= mask;
		} else {
			input->direction &= ~mask;
		}
	}
}

static uint32_t _keys_down;

EMSCRIPTEN_KEEPALIVE void web_key(int key, int down) {
	if (key < 0 || key >= 32) {
		return;
	}
	const uint32_t bit = 1u << key;
	if (down) {
		_keys_down |= bit;
		_release_pending &= ~bit;
		_release_deferred &= ~bit;
		apply_key(key, 1);
	} else if (_keys_down & bit) {
		_keys_down &= ~bit;
		_release_pending |= bit;
	}
}

/* last typed password character: '0'-'9', 'A'-'F' or 0x7F (backspace) */
EMSCRIPTEN_KEEPALIVE void web_hex(int c) {
	g_sys.input.hex = (char)c;
}

EMSCRIPTEN_KEEPALIVE void web_set_paused(int paused) {
	_paused = paused != 0;
}

EMSCRIPTEN_KEEPALIVE int web_get_paused() {
	return _paused;
}

EMSCRIPTEN_KEEPALIVE void web_quit() {
	g_sys.input.quit = true;
	_paused = false;
}

struct sys_t g_sys = {
	.init = web_init,
	.fini = web_fini,
	.set_screen_size = web_set_screen_size,
	.set_screen_palette = web_set_screen_palette,
	.set_palette_amiga = web_set_palette_amiga,
	.set_copper_bars = web_set_copper_bars,
	.set_palette_color = web_set_palette_color,
	.fade_in_palette = web_fade_in_palette,
	.fade_out_palette = web_fade_out_palette,
	.copy_bitmap = web_copy_bitmap,
	.update_screen = web_update_screen,
	.shake_screen = web_shake_screen,
	.transition_screen = web_transition_screen,
	.process_events = web_process_events,
	.sleep = web_sleep,
	.get_timestamp = web_get_timestamp,
	.start_audio = web_start_audio,
	.stop_audio = web_stop_audio,
	.lock_audio = web_lock_audio,
	.unlock_audio = web_unlock_audio,
	.render_load_sprites = render_load_sprites,
	.render_unload_sprites = render_unload_sprites,
	.render_add_sprite = render_add_sprite,
	.render_clear_sprites = render_clear_sprites,
	.render_set_sprites_clipping_rect = render_set_sprites_clipping_rect,
	.print_log = print_log,
	.set_hd_mode = web_set_hd_mode,
	.get_hd_mode = web_get_hd_mode,
	.get_hd_modes = web_get_hd_modes,
	.get_pref_path = web_get_pref_path,
	.storage_changed = web_storage_changed,
};
