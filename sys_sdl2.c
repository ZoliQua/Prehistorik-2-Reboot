#include <ctype.h>

#include <SDL.h>
#include "sys.h"
#include "util.h"
#include "xbr.h"
#include "hd.h"

#define COPPER_BARS_H 80
#define MAX_SPRITES 256

static const int FADE_STEPS = 16;

struct spritesheet_t {
	int count;
	SDL_Rect *r;
	SDL_Surface *surface;
	SDL_Texture *texture;
	/* HD: indexed pixels kept to rebuild the 2x texture when the palette changes */
	uint8_t *data;
	int w, h;
	uint8_t color_key;
	bool dirty;
	bool tiles; /* foreground tiles: drawn from the upscaled background through an upscaled mask */
	uint8_t *mask; /* HD alpha of the foreground tiles, 2w x 2h */
	bool update_pal;
	uint8_t built_palette[256 * 3];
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
static SDL_Rect _sprites_cliprect;

static int _screen_w, _screen_h;
static int _shake_dx, _shake_dy;
static SDL_Window *_window;
static SDL_Renderer *_renderer;
static SDL_Texture *_texture;
static SDL_PixelFormat *_fmt;
static SDL_Palette *_palette;
static uint32_t _screen_palette[256];
static uint32_t *_screen_buffer;
/* HD rendering: 2 when the graphics are upscaled 2x with xBR (--filter=xbr), else 1.
 * All game coordinates stay in the original resolution and are multiplied by _hd here. */
static int _hd = 1; /* scale of the HD buffers: 1, 2 or 4 */
static int _hd_mode = HD_MODE_OFF;
static char _hd_pack_path[1024];
static bool _hd_pack_available;
static uint8_t *_screen_idx; /* the indexed frame of the last copy_bitmap */
static uint32_t _palette_version;
/* how the game built the level frame (hd_record_*), for the HD pack mode */
static const uint8_t *_rec_background;
static int _rec_background_w, _rec_background_h;
#define MAX_TILE_RECS 2048
static struct hd_tile_rec_t _rec_tiles[MAX_TILE_RECS];
static int _rec_tiles_count;
static bool _rec_fresh; /* set by hd_record_background, until the next copy_bitmap */
static const char *_sd_scale_quality = "0"; /* SDL scale quality when HD is off */
static uint32_t *_hd_buffer;
/* the foreground tiles are copies of the background tiles under them: in HD they are taken
 * from the upscaled background (so they match it exactly) and composed in one overlay */
static uint32_t *_fg_buffer;
static SDL_Texture *_fg_texture;
static int _copper_color_key;
static uint32_t _copper_palette[COPPER_BARS_H];

static SDL_GameController *_controller;
static SDL_Joystick *_joystick;

static void sdl2_init() {
	SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER);
	SDL_ShowCursor(SDL_DISABLE);
	_screen_w = _screen_h = 0;
	memset(_screen_palette, 0, sizeof(_screen_palette));
	_palette = SDL_AllocPalette(256);
	_screen_buffer = 0;
	_copper_color_key = -1;
	SDL_GameControllerAddMappingsFromFile("gamecontrollerdb.txt");
	_controller = 0;
	const int count = SDL_NumJoysticks();
	if (count > 0) {
		for (int i = 0; i < count; ++i) {
			if (SDL_IsGameController(i)) {
				_controller = SDL_GameControllerOpen(i);
				if (_controller) {
					fprintf(stdout, "Using controller '%s'\n", SDL_GameControllerName(_controller));
					break;
				}
			}
		}
		if (!_controller) {
			_joystick = SDL_JoystickOpen(0);
			if (_joystick) {
				fprintf(stdout, "Using joystick '%s'\n", SDL_JoystickName(_joystick));
			}
		}
	}
}

static void sdl2_fini() {
	if (_fmt) {
		SDL_FreeFormat(_fmt);
		_fmt = 0;
	}
	if (_palette) {
		SDL_FreePalette(_palette);
		_palette = 0;
	}
	if (_texture) {
		SDL_DestroyTexture(_texture);
		_texture = 0;
	}
	if (_renderer) {
		SDL_DestroyRenderer(_renderer);
		_renderer = 0;
	}
	if (_window) {
		SDL_DestroyWindow(_window);
		_window = 0;
	}
	free(_screen_buffer);
	free(_hd_buffer);
	_hd_buffer = 0;
	free(_fg_buffer);
	_fg_buffer = 0;
	if (_controller) {
		SDL_GameControllerClose(_controller);
		_controller = 0;
	}
	if (_joystick) {
		SDL_JoystickClose(_joystick);
		_joystick = 0;
	}
	SDL_Quit();
}

static void create_screen_texture();

static void sdl2_set_screen_size(int w, int h, const char *caption, int scale, const char *filter, bool fullscreen) {
	assert(_screen_w == 0 && _screen_h == 0); // abort if called more than once
	_screen_w = w;
	_screen_h = h;
	if (!filter || strcmp(filter, "nearest") == 0) {
		SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
	} else if (strcmp(filter, "linear") == 0) {
		_sd_scale_quality = "1";
		SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
	} else if (strcmp(filter, "xbr") == 0 || strcmp(filter, "xbr2") == 0) {
		_hd = 2;
		_hd_mode = HD_MODE_XBR2;
		SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
	} else if (strcmp(filter, "xbr4") == 0) {
		_hd = 4;
		_hd_mode = HD_MODE_XBR4;
		SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
	} else if (strcmp(filter, "hdpack") == 0) {
		_hd = 4;
		_hd_mode = _hd_pack_available ? HD_MODE_PACK : HD_MODE_XBR4;
		SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
	} else {
		print_warning("Unhandled filter '%s'", filter);
	}
	const int window_w = w * scale;
	const int window_h = h * scale;
	const int flags = (fullscreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : SDL_WINDOW_RESIZABLE) | SDL_WINDOW_ALLOW_HIGHDPI; /* port: Retina */
	_window = SDL_CreateWindow(caption, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, window_w, window_h, flags);
	_renderer = SDL_CreateRenderer(_window, -1, 0);
	SDL_RenderSetLogicalSize(_renderer, w * _hd, h * _hd);
	print_debug(DBG_SYSTEM, "set_screen_size %d,%d", _screen_w, _screen_h);
	_screen_buffer = (uint32_t *)calloc(_screen_w * _screen_h, sizeof(uint32_t));
	_screen_idx = (uint8_t *)calloc(_screen_w * _screen_h, 1);
	if (!_screen_buffer || !_screen_idx) {
		print_error("Failed to allocate screen buffer");
	}
	static const uint32_t pfmt = SDL_PIXELFORMAT_RGB888;
	_fmt = SDL_AllocFormat(pfmt);
	create_screen_texture();
	_sprites_cliprect.x = 0;
	_sprites_cliprect.y = 0;
	_sprites_cliprect.w = w;
	_sprites_cliprect.h = h;
}

static void setup_sheet(struct spritesheet_t *sheet);
static void upload_screen();

/* hint taken when SDL creates the texture */
static void create_screen_texture() {
	SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, (_hd > 1) ? "1" : _sd_scale_quality);
	SDL_RenderSetLogicalSize(_renderer, _screen_w * _hd, _screen_h * _hd);
	free(_hd_buffer);
	free(_fg_buffer);
	_hd_buffer = _fg_buffer = 0;
	if (_hd > 1) {
		_hd_buffer = (uint32_t *)calloc(_screen_w * _hd * _screen_h * _hd, sizeof(uint32_t));
		_fg_buffer = (uint32_t *)calloc(_screen_w * _hd * _screen_h * _hd, sizeof(uint32_t));
		if (!_hd_buffer || !_fg_buffer) {
			print_error("Failed to allocate HD screen buffer");
		}
	}
	if (_texture) {
		SDL_DestroyTexture(_texture);
	}
	_texture = SDL_CreateTexture(_renderer, SDL_PIXELFORMAT_RGB888, SDL_TEXTUREACCESS_STREAMING, _screen_w * _hd, _screen_h * _hd);
	if (_fg_texture) {
		SDL_DestroyTexture(_fg_texture);
		_fg_texture = 0;
	}
}

static int hd_scale_of(int mode) {
	switch (mode) {
	case HD_MODE_XBR2:
		return 2;
	case HD_MODE_XBR4:
	case HD_MODE_PACK:
		return 4;
	}
	return 1;
}

static void sdl2_set_hd_pack_path(const char *dir) {
	snprintf(_hd_pack_path, sizeof(_hd_pack_path), "%s", dir);
	_hd_pack_available = hd_pack_load(_hd_pack_path, 4);
	if (_hd_pack_available) {
		fprintf(stderr, "HD pack loaded from '%s'\n", dir);
	}
}

static int sdl2_get_hd_modes() {
	int modes = (1 << HD_MODE_OFF) | (1 << HD_MODE_XBR2) | (1 << HD_MODE_XBR4);
	if (_hd_pack_available) {
		modes |= 1 << HD_MODE_PACK;
	}
	return modes;
}

static void sdl2_set_hd_mode(int mode) {
	if (mode < 0 || mode >= HD_MODE_COUNT || (sdl2_get_hd_modes() & (1 << mode)) == 0) {
		mode = HD_MODE_OFF;
	}
	if (mode == _hd_mode || !_renderer) {
		return;
	}
	_hd_mode = mode;
	const int hd = hd_scale_of(mode);
	if (hd == _hd) {
		for (int i = 0; i < ARRAYSIZE(_spritesheets); ++i) {
			setup_sheet(&_spritesheets[i]);
		}
		upload_screen();
		return;
	}
	_hd = hd;
	create_screen_texture();
	for (int i = 0; i < ARRAYSIZE(_spritesheets); ++i) {
		setup_sheet(&_spritesheets[i]);
	}
	upload_screen();
}

static int sdl2_get_hd_mode() {
	return _hd_mode;
}

static void sdl2_hd_record_background(const uint8_t *bitmap, int w, int h) {
	_rec_background = bitmap;
	_rec_fresh = true;
	_rec_background_w = w;
	_rec_background_h = h;
	_rec_tiles_count = 0;
}

static void sdl2_hd_record_tile(const uint8_t *tile4bpp, int x, int y, int cell) {
	if (_rec_tiles_count < MAX_TILE_RECS) {
		struct hd_tile_rec_t *t = &_rec_tiles[_rec_tiles_count++];
		t->src = tile4bpp;
		t->x = x;
		t->y = y;
		t->cell = cell;
	}
}

static void sdl2_set_fullscreen(bool on) {
	if (_window) {
		SDL_SetWindowFullscreen(_window, on ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
	}
}

static bool sdl2_get_fullscreen() {
	return _window && (SDL_GetWindowFlags(_window) & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FULLSCREEN_DESKTOP)) != 0;
}

static const char *sdl2_get_pref_path() {
	static char *path;
	if (!path) {
		const char *test = getenv("BLUES_PREF_PATH"); /* tests: keep the player's settings untouched */
		path = test ? SDL_strdup(test) : SDL_GetPrefPath("Titus", "Prehistorik 2");
	}
	return path;
}

static uint32_t convert_amiga_color(uint16_t color) {
	uint8_t r = (color >> 8) & 15;
	r |= r << 4;
	uint8_t g = (color >> 4) & 15;
	g |= g << 4;
	uint8_t b =  color       & 15;
	b |= b << 4;
	return SDL_MapRGB(_fmt, r, g, b);
}

static void set_amiga_color(uint16_t color, SDL_Color *p) {
	const uint8_t r = (color >> 8) & 15;
	p->r = (r << 4) | r;
	const uint8_t g = (color >> 4) & 15;
	p->g = (g << 4) | g;
	const uint8_t b =  color       & 15;
	p->b = (b << 4) | b;
}

static void sdl2_set_palette_amiga(const uint16_t *colors, int offset) {
	SDL_Color *palette_colors = &_palette->colors[offset];
	for (int i = 0; i < 16; ++i) {
		_screen_palette[offset + i] = convert_amiga_color(colors[i]);
		set_amiga_color(colors[i], &palette_colors[i]);
	}
}

static void sdl2_set_copper_bars(const uint16_t *data) {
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

static void sdl2_set_screen_palette(const uint8_t *colors, int offset, int count, int depth) {
	SDL_Color *palette_colors = &_palette->colors[offset];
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
		_screen_palette[offset + i] = SDL_MapRGB(_fmt, r, g, b);
		++_palette_version;
		palette_colors[i].r = r;
		palette_colors[i].g = g;
		palette_colors[i].b = b;
	}
	for (int i = 0; i < ARRAYSIZE(_spritesheets); ++i) {
		struct spritesheet_t *sheet = &_spritesheets[i];
		if (_hd > 1 && sheet->data) {
			sheet->dirty = true; /* rebuilt when one of its sprites is drawn */
		} else if (sheet->surface) {
			SDL_DestroyTexture(sheet->texture);
			sheet->texture = SDL_CreateTextureFromSurface(_renderer, sheet->surface);
		}
	}
}

enum { HD_SPRITE_PAD = 2 };

/* xBR of one sprite of a sheet into pixels (pitch W), tmp and tmp2 sized for the biggest sprite */
static void upscale_sprite(const struct spritesheet_t *sheet, const SDL_Rect *r, const uint32_t *argb, uint32_t *pixels, int W, uint32_t *tmp, uint32_t *tmp2) {
	const int S = _hd;
	enum { PAD = HD_SPRITE_PAD };
	const int sw = r->w + 2 * PAD, sh = r->h + 2 * PAD;
	memset(tmp, 0, sw * sh * sizeof(uint32_t));
	for (int y = 0; y < sh; ++y) {
		int sy = y - PAD;
		if (sheet->tiles) {
			sy = MAX(0, MIN(sy, r->h - 1));
		} else if (sy < 0 || sy >= r->h) {
			continue;
		}
		const uint8_t *src = sheet->data + (r->y + sy) * sheet->w + r->x;
		for (int x = 0; x < sw; ++x) {
			int sx = x - PAD;
			if (sheet->tiles) {
				sx = MAX(0, MIN(sx, r->w - 1));
			} else if (sx < 0 || sx >= r->w) {
				continue;
			}
			tmp[y * sw + x] = argb[src[sx]];
		}
	}
	hd_scale(tmp, sw, sh, sw, tmp2, sw * S, S);
	for (int y = 0; y < r->h * S; ++y) {
		memcpy(pixels + (r->y * S + y) * W + r->x * S, tmp2 + (y + S * PAD) * sw * S + S * PAD, r->w * S * sizeof(uint32_t));
	}
}

static int compare_match_atlas(const void *a, const void *b) {
	const struct hd_match_t *p = (const struct hd_match_t *)a, *q = (const struct hd_match_t *)b;
	return (p->atlas != q->atlas) ? (p->atlas - q->atlas) : ((p->k >> 16) - (q->k >> 16));
}

/* HD: build the 2x texture of a sheet, each sprite upscaled on its own with a transparent border */
static void build_hd_sheet(struct spritesheet_t *sheet) {
	uint8_t pal[256 * 3];
	for (int i = 0; i < 256; ++i) {
		pal[i * 3] = _palette->colors[i].r;
		pal[i * 3 + 1] = _palette->colors[i].g;
		pal[i * 3 + 2] = _palette->colors[i].b;
	}
	sheet->dirty = false;
	if (sheet->tiles && sheet->mask) {
		return; /* the mask does not depend on the palette */
	}
	if (sheet->texture && memcmp(pal, sheet->built_palette, sizeof(pal)) == 0) {
		return;
	}
	memcpy(sheet->built_palette, pal, sizeof(pal));
	uint32_t argb[256];
	for (int i = 0; i < 256; ++i) {
		argb[i] = 0xFF000000 | (pal[i * 3] << 16) | (pal[i * 3 + 1] << 8) | pal[i * 3 + 2];
	}
	if (sheet->tiles) { /* opaque/transparent only */
		for (int i = 0; i < 256; ++i) {
			argb[i] = 0xFFFFFFFF;
		}
	}
	argb[sheet->color_key] = 0;
	const int S = _hd;
	const int W = sheet->w * S, H = sheet->h * S;
	uint32_t *pixels = (uint32_t *)calloc(W * H, sizeof(uint32_t));
	int max_w = 0, max_h = 0;
	for (int n = 0; n < sheet->count; ++n) {
		max_w = MAX(max_w, sheet->r[n].w);
		max_h = MAX(max_h, sheet->r[n].h);
	}
	enum { PAD = HD_SPRITE_PAD };
	const int tw = max_w + 2 * PAD, th = max_h + 2 * PAD;
	uint32_t *tmp = (uint32_t *)malloc(tw * th * sizeof(uint32_t));
	uint32_t *tmp2 = (uint32_t *)malloc(tw * th * S * S * sizeof(uint32_t));
	if (!pixels || !tmp || !tmp2) {
		print_error("Failed to allocate HD sprite buffers");
	}
	/* pack: the matches first (reference images only), copied below grouped by atlas so that
	 * each big HD image is decoded once for the whole sheet */
	struct hd_match_t *matches = 0;
	int matches_count = 0;
	if (_hd_mode == HD_MODE_PACK && !sheet->tiles) {
		matches = (struct hd_match_t *)malloc(sheet->count * sizeof(struct hd_match_t));
	}
	for (int n = 0; n < sheet->count; ++n) {
		const SDL_Rect *r = &sheet->r[n];
		if (r->w <= 0 || r->h <= 0) {
			continue;
		}
		if (matches) {
			const uint8_t *idx = sheet->data + r->y * sheet->w + r->x;
			struct hd_match_t *m = &matches[matches_count];
			if (hd_pack_match('s', idx, r->w, r->h, sheet->w, argb, sheet->color_key, m)) {
				m->k |= n << 16; /* the sprite, k is at most 260 */
				++matches_count;
				continue;
			}
		}
		upscale_sprite(sheet, r, argb, pixels, W, tmp, tmp2);
	}
	if (matches) {
		qsort(matches, matches_count, sizeof(struct hd_match_t), compare_match_atlas);
		for (int i = 0; i < matches_count; ++i) {
			struct hd_match_t m = matches[i];
			const SDL_Rect *r = &sheet->r[m.k >> 16];
			m.k &= 0xFFFF;
			if (!hd_pack_copy(&m, pixels + r->y * S * W + r->x * S, W)) {
				upscale_sprite(sheet, r, argb, pixels, W, tmp, tmp2); /* the HD image cannot be read */
			}
		}
		free(matches);
	}
	free(tmp);
	free(tmp2);
	if (sheet->tiles) {
		sheet->mask = (uint8_t *)malloc(W * H);
		for (int i = 0; i < W * H; ++i) {
			sheet->mask[i] = pixels[i] >> 24;
		}
		free(pixels);
		return;
	}
	xbr_unpremultiply(pixels, W * H);
	if (!sheet->texture) {
		sheet->texture = SDL_CreateTexture(_renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, W, H);
		SDL_SetTextureBlendMode(sheet->texture, SDL_BLENDMODE_BLEND);
	}
	SDL_UpdateTexture(sheet->texture, 0, pixels, W * sizeof(uint32_t));
	free(pixels);
}

static SDL_Rect hd_rect(const SDL_Rect *r) {
	SDL_Rect out = { r->x * _hd, r->y * _hd, r->w * _hd, r->h * _hd };
	return out;
}

static void sdl2_set_palette_color(int i, const uint8_t *colors) {
	int r = colors[0];
	r = (r << 2) | (r >> 4);
	int g = colors[1];
	g = (g << 2) | (g >> 4);
	int b = colors[2];
	b = (b << 2) | (b >> 4);
	_screen_palette[i] = SDL_MapRGB(_fmt, r, g, b);
	++_palette_version;
}

static void render_frame();
static void render_sprites();

static void fade_palette_helper(int in) {
	SDL_SetRenderDrawBlendMode(_renderer, SDL_BLENDMODE_BLEND);
	SDL_Rect r;
	r.x = r.y = 0;
	r.w = _screen_w * _hd;
	r.h = _screen_h * _hd;
	for (int i = 0; i <= FADE_STEPS; ++i) {
		int alpha = 255 * i / FADE_STEPS;
		if (in) {
			alpha = 255 - alpha;
		}
		SDL_SetRenderDrawColor(_renderer, 0, 0, 0, alpha);
		render_frame();
		SDL_RenderFillRect(_renderer, &r);
		SDL_RenderPresent(_renderer);
		SDL_Delay(30);
	}
}

static void sdl2_fade_in_palette() {
	if (!g_sys.input.quit) {
		fade_palette_helper(1);
	}
}

static void sdl2_fade_out_palette() {
	if (!g_sys.input.quit) {
		fade_palette_helper(0);
	}
}

static void sdl2_transition_screen(enum sys_transition_e type, bool open) {
	SDL_SetRenderDrawColor(_renderer, 0, 0, 0, 255);
	for (int i = 0; i <= FADE_STEPS; ++i) {
		const int step = open ? i : (FADE_STEPS - i);
		SDL_Rect r;
		r.w = _screen_w * step / FADE_STEPS;
		r.h = (type == TRANSITION_CURTAIN) ? _screen_h : (_screen_h * step / FADE_STEPS);
		r.x = (_screen_w - r.w) / 2;
		r.y = (_screen_h - r.h) / 2;
		SDL_RenderClear(_renderer);
		if (r.w > 0 && r.h > 0) {
			const SDL_Rect rhd = hd_rect(&r);
			SDL_RenderCopy(_renderer, _texture, &rhd, &rhd);
			SDL_Rect clip;
			if (SDL_IntersectRect(&r, &_sprites_cliprect, &clip)) {
				const SDL_Rect saved = _sprites_cliprect;
				_sprites_cliprect = clip;
				render_sprites();
				_sprites_cliprect = saved;
			}
		}
		SDL_RenderPresent(_renderer);
		SDL_Delay(30);
	}
}

static void sdl2_copy_bitmap(const uint8_t *p, int w, int h) {
	if (!_rec_fresh) {
		_rec_background = 0; /* not a level frame */
	}
	_rec_fresh = false;
	if (w == _screen_w && h == _screen_h) {
		memcpy(_screen_idx, p, w * h);
	} else {
		memset(_screen_idx, 0, _screen_w * _screen_h);
		for (int j = 0; j < h; ++j) {
			memcpy(_screen_idx + ((_screen_h - h) / 2 + j) * _screen_w + (_screen_w - w) / 2, p + j * w, w);
		}
		_rec_background = 0; /* not a level frame */
	}
	if (w != _screen_w || h != _screen_h) {
		memset(_screen_buffer, 0, _screen_w * _screen_h * sizeof(uint32_t));
		const int offset_x = (_screen_w - w) / 2;
		const int offset_y = (_screen_h - h) / 2;
		for (int j = 0; j < h; ++j) {
			for (int i = 0; i < w; ++i) {
				_screen_buffer[(offset_y + j) * _screen_w + (offset_x + i)] = _screen_palette[*p++];
			}
		}
	} else if (_copper_color_key != -1) {
		for (int j = 0; j < _screen_h; ++j) {
			const int color = (j * 200 / _screen_h) / 2;
			if (color < COPPER_BARS_H) {
				const uint32_t line_color = _copper_palette[color];
				for (int i = 0; i < _screen_w; ++i) {
					_screen_buffer[j * _screen_w + i] = (p[i] == _copper_color_key) ? line_color : _screen_palette[p[i]];
				}
			} else {
				for (int i = 0; i < _screen_w; ++i) {
					_screen_buffer[j * _screen_w + i] = _screen_palette[p[i]];
				}
			}
			p += _screen_w;
		}
	} else {
		for (int i = 0; i < _screen_w * _screen_h; ++i) {
			_screen_buffer[i] = _screen_palette[p[i]];
		}
	}
	upload_screen();
}

static void compose_pack_frame() {
	struct hd_frame_t f;
	f.w = _screen_w;
	f.h = _screen_h;
	f.scale = _hd;
	f.idx = _screen_idx;
	f.rgb = _screen_buffer;
	f.pal = _screen_palette;
	f.pal_version = _palette_version;
	f.background = _rec_background;
	f.bg_w = _rec_background_w;
	f.bg_h = _rec_background_h;
	f.tiles = (const struct hd_tile_rec_t *)_rec_tiles;
	f.tiles_count = _rec_tiles_count;
	f.dst = _hd_buffer;
	hd_compose(&f);
}

static void upload_screen() {
	if (!_screen_buffer) {
		return;
	}
	static const char *dump_pictures = (const char *)-1;
	if (dump_pictures == (const char *)-1) {
		dump_pictures = getenv("BLUES_HD_DUMP_PICTURES"); /* tools/hdpack */
	}
	if (dump_pictures && !_rec_background && _copper_color_key == -1) {
		hd_dump_picture(dump_pictures, _screen_idx, _screen_w, _screen_h, _screen_palette);
	}
	if (_hd > 1) {
		if (_hd_mode == HD_MODE_PACK && hd_pack_loaded() && _copper_color_key == -1) {
			compose_pack_frame();
		} else {
			hd_scale(_screen_buffer, _screen_w, _screen_h, _screen_w, _hd_buffer, _screen_w * _hd, _hd);
		}
		SDL_UpdateTexture(_texture, 0, _hd_buffer, _screen_w * _hd * sizeof(uint32_t));
	} else {
		SDL_UpdateTexture(_texture, 0, _screen_buffer, _screen_w * sizeof(uint32_t));
	}
}

/* HD: compose every foreground tile of the sprite list into the overlay, from the upscaled background */
static void render_fg_overlay(const struct spritesheet_t *sheet) {
	const int W = _screen_w * _hd, H = _screen_h * _hd;
	memset(_fg_buffer, 0, W * H * sizeof(uint32_t));
	for (int i = 0; i < _sprites_count; ++i) {
		const struct sprite_t *spr = &_sprites[i];
		if (&_spritesheets[spr->sheet] != sheet || spr->num >= sheet->count) {
			continue;
		}
		const SDL_Rect *r = &sheet->r[spr->num];
		const int S = _hd;
		const int x0 = spr->x * S, y0 = spr->y * S;
		for (int y = 0; y < r->h * S; ++y) {
			const int dy = y0 + y;
			if (dy < 0 || dy >= H) {
				continue;
			}
			const uint8_t *m = sheet->mask + (r->y * S + y) * sheet->w * S + r->x * S;
			for (int x = 0; x < r->w * S; ++x) {
				const int dx = x0 + x;
				if (dx < 0 || dx >= W || m[x] == 0) {
					continue;
				}
				const uint32_t a = MAX(m[x], _fg_buffer[dy * W + dx] >> 24);
				_fg_buffer[dy * W + dx] = (a << 24) | (_hd_buffer[dy * W + dx] & 0xFFFFFF);
			}
		}
	}
	if (!_fg_texture) {
		_fg_texture = SDL_CreateTexture(_renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, W, H);
		SDL_SetTextureBlendMode(_fg_texture, SDL_BLENDMODE_BLEND);
	}
	SDL_UpdateTexture(_fg_texture, 0, _fg_buffer, W * sizeof(uint32_t));
	const SDL_Rect dst = { _shake_dx * _hd, _shake_dy * _hd, W, H };
	SDL_RenderCopy(_renderer, _fg_texture, 0, &dst);
}

static void render_sprites() {
	const SDL_Rect clip = hd_rect(&_sprites_cliprect);
	SDL_RenderSetClipRect(_renderer, &clip);
	bool fg_done = false;
	for (int i = 0; i < _sprites_count; ++i) {
		const struct sprite_t *spr = &_sprites[i];
		struct spritesheet_t *sheet = &_spritesheets[spr->sheet];
		if (spr->num >= sheet->count) {
			continue;
		}
		if (_hd > 1 && sheet->data && (sheet->dirty || (!sheet->texture && !sheet->mask))) {
			build_hd_sheet(sheet);
		}
		if (!sheet->texture && !(_hd > 1 && sheet->tiles)) {
			continue;
		}
		if (_hd > 1 && sheet->tiles) {
			if (!fg_done) {
				fg_done = true;
				render_fg_overlay(sheet);
			}
			continue;
		}
		SDL_Rect r;
		r.x = spr->x + _shake_dx;
		r.y = spr->y + _shake_dy;
		r.w = sheet->r[spr->num].w;
		r.h = sheet->r[spr->num].h;
		r = hd_rect(&r);
		const SDL_Rect src = hd_rect(&sheet->r[spr->num]);
		if (!spr->xflip) {
			SDL_RenderCopy(_renderer, sheet->texture, &src, &r);
		} else {
			SDL_RenderCopyEx(_renderer, sheet->texture, &src, &r, 0., 0, SDL_FLIP_HORIZONTAL);
		}
	}
	SDL_RenderSetClipRect(_renderer, 0);
}

static void render_frame() {
	SDL_Rect r;
	r.x = _shake_dx * _hd;
	r.y = _shake_dy * _hd;
	r.w = _screen_w * _hd;
	r.h = _screen_h * _hd;
	SDL_RenderClear(_renderer);
	SDL_RenderCopy(_renderer, _texture, 0, &r);
	render_sprites();
}

/* testing: BLUES_DUMP_FRAMES=<dir> saves every 24th presented frame as a BMP */
static void dump_frame() {
	static const char *dir;
	static int checked, counter;
	if (!checked) {
		checked = 1;
		dir = getenv("BLUES_DUMP_FRAMES");
	}
	static int every = 24;
	if (checked == 1) {
		checked = 2;
		const char *e = getenv("BLUES_DUMP_EVERY");
		if (e && atoi(e) > 0) {
			every = atoi(e);
		}
	}
	if (!dir || (counter++ % every) != 0) {
		return;
	}
	int w, h;
	SDL_GetRendererOutputSize(_renderer, &w, &h);
	SDL_Surface *surface = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
	if (surface) {
		if (SDL_RenderReadPixels(_renderer, 0, SDL_PIXELFORMAT_ARGB8888, surface->pixels, surface->pitch) == 0) {
			char path[1024];
			snprintf(path, sizeof(path), "%s/frame%05d_%07u.bmp", dir, counter, (unsigned)SDL_GetTicks());
			SDL_SaveBMP(surface, path);
		}
		SDL_FreeSurface(surface);
	}
}

static void sdl2_update_screen() {
	render_frame();
	dump_frame();
	SDL_RenderPresent(_renderer);
}

static void render_pause_overlay() {
	render_frame();
	SDL_SetRenderDrawBlendMode(_renderer, SDL_BLENDMODE_BLEND);
	SDL_SetRenderDrawColor(_renderer, 0, 0, 0, 160);
	const int sw = _screen_w * _hd, sh = _screen_h * _hd;
	SDL_Rect r = { 0, 0, sw, sh };
	SDL_RenderFillRect(_renderer, &r);
	/* pause icon: two vertical bars */
	const int bar_w = sw / 53;
	const int bar_h = sh / 8;
	const int gap = bar_w;
	SDL_SetRenderDrawColor(_renderer, 255, 255, 255, 220);
	SDL_Rect bar = { (sw - gap) / 2 - bar_w, (sh - bar_h) / 2, bar_w, bar_h };
	SDL_RenderFillRect(_renderer, &bar);
	bar.x = (sw + gap) / 2;
	SDL_RenderFillRect(_renderer, &bar);
	SDL_RenderPresent(_renderer);
}

static void sdl2_shake_screen(int dx, int dy) {
	_shake_dx = dx;
	_shake_dy = dy;
}

static void toggle_fullscreen() {
	const uint32_t flags = SDL_GetWindowFlags(_window) & SDL_WINDOW_FULLSCREEN_DESKTOP;
	SDL_SetWindowFullscreen(_window, flags ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
}

/* --- remappable controls: one key and one controller button per action, kept in controls.cfg;
 * the arrow keys, Space/Return and Esc always work, so the menus stay usable --- */

enum {
	ACTION_LEFT, ACTION_RIGHT, ACTION_UP, ACTION_DOWN, ACTION_FIRE, ACTION_JUMP, ACTION_LOOK, ACTION_PAUSE,
	ACTION_COUNT
};

static const char *_action_names[ACTION_COUNT] = { "LEFT", "RIGHT", "UP", "DOWN", "FIRE", "JUMP", "LOOK", "PAUSE" };
static const SDL_Scancode _default_keys[ACTION_COUNT] = {
	SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT, SDL_SCANCODE_UP, SDL_SCANCODE_DOWN,
	SDL_SCANCODE_SPACE, SDL_SCANCODE_LSHIFT, SDL_SCANCODE_KP_5, SDL_SCANCODE_P
};
static const int _default_buttons[ACTION_COUNT] = {
	SDL_CONTROLLER_BUTTON_DPAD_LEFT, SDL_CONTROLLER_BUTTON_DPAD_RIGHT, SDL_CONTROLLER_BUTTON_DPAD_UP, SDL_CONTROLLER_BUTTON_DPAD_DOWN,
	SDL_CONTROLLER_BUTTON_A, SDL_CONTROLLER_BUTTON_B, SDL_CONTROLLER_BUTTON_X, SDL_CONTROLLER_BUTTON_START
};
static SDL_Scancode _keys[ACTION_COUNT];
static int _buttons[ACTION_COUNT];
static bool _bindings_loaded;
static const char *sdl2_get_pref_path();

static FILE *controls_open(const char *mode) {
	const char *dir = sdl2_get_pref_path();
	if (!dir) {
		return 0;
	}
	char path[1024];
	snprintf(path, sizeof(path), "%scontrols.cfg", dir);
	return fopen(path, mode);
}

static void bindings_load() {
	_bindings_loaded = true;
	memcpy(_keys, _default_keys, sizeof(_keys));
	memcpy(_buttons, _default_buttons, sizeof(_buttons));
	FILE *fp = controls_open("r");
	if (!fp) {
		return;
	}
	char line[128], kind[8], name[16];
	int value;
	while (fgets(line, sizeof(line), fp)) {
		if (sscanf(line, "%7s %15s %d", kind, name, &value) != 3) {
			continue;
		}
		for (int i = 0; i < ACTION_COUNT; ++i) {
			if (strcmp(name, _action_names[i]) != 0) {
				continue;
			}
			if (!strcmp(kind, "key") && value >= 0 && value < SDL_NUM_SCANCODES) {
				_keys[i] = (SDL_Scancode)value;
			} else if (!strcmp(kind, "pad") && value >= -1 && value < SDL_CONTROLLER_BUTTON_MAX) {
				_buttons[i] = value;
			}
		}
	}
	fclose(fp);
}

static void bindings_save() {
	FILE *fp = controls_open("w");
	if (!fp) {
		return;
	}
	for (int i = 0; i < ACTION_COUNT; ++i) {
		fprintf(fp, "key %s %d\npad %s %d\n", _action_names[i], _keys[i], _action_names[i], _buttons[i]);
	}
	fclose(fp);
}

static void apply_action(int action, bool pressed, struct input_t *input, bool *paused) {
	static const uint8_t dirs[4] = { INPUT_DIRECTION_LEFT, INPUT_DIRECTION_RIGHT, INPUT_DIRECTION_UP, INPUT_DIRECTION_DOWN };
	switch (action) {
	case ACTION_LEFT: case ACTION_RIGHT: case ACTION_UP: case ACTION_DOWN:
		if (pressed) {
			input->direction |= dirs[action];
		} else {
			input->direction &= ~dirs[action];
		}
		break;
	case ACTION_FIRE:
		input->space = pressed;
		break;
	case ACTION_JUMP:
		input->jump = pressed;
		break;
	case ACTION_LOOK:
		input->look = pressed;
		break;
	case ACTION_PAUSE:
		if (!pressed) {
			*paused = !*paused;
		}
		break;
	}
}

/* returns true when the key is bound to an action */
static bool bound_key(SDL_Scancode code, bool pressed, struct input_t *input, bool *paused) {
	if (!_bindings_loaded) {
		bindings_load();
	}
	bool found = false;
	for (int i = 0; i < ACTION_COUNT; ++i) {
		if (_keys[i] == code) {
			apply_action(i, pressed, input, paused);
			found = true;
		}
	}
	return found;
}

static int sdl2_input_actions() {
	return ACTION_COUNT;
}

static const char *sdl2_input_action_name(int action) {
	return (action >= 0 && action < ACTION_COUNT) ? _action_names[action] : "";
}

static void upper_name(const char *src, char *dst, int size) {
	int i = 0;
	for (; src && src[i] && i < size - 1; ++i) {
		dst[i] = toupper((unsigned char)src[i]);
	}
	dst[i] = 0;
}

static void sdl2_input_binding_text(int action, char *key, int key_size, char *pad, int pad_size) {
	if (!_bindings_loaded) {
		bindings_load();
	}
	upper_name((action >= 0 && action < ACTION_COUNT && _keys[action]) ? SDL_GetScancodeName(_keys[action]) : "-", key, key_size);
	const int b = (action >= 0 && action < ACTION_COUNT) ? _buttons[action] : -1;
	upper_name(b >= 0 ? SDL_GameControllerGetStringForButton((SDL_GameControllerButton)b) : "-", pad, pad_size);
}

static bool sdl2_input_capture(int action) {
	if (action < 0 || action >= ACTION_COUNT) {
		return false;
	}
	if (!_bindings_loaded) {
		bindings_load();
	}
	SDL_Event ev;
	while (SDL_PollEvent(&ev)) { /* drop the key that opened the prompt */
	}
	if (getenv("BLUES_TEST_CAPTURE")) { /* testing: the named key is "pressed" */
		memset(&ev, 0, sizeof(ev));
		ev.type = SDL_KEYDOWN;
		ev.key.keysym.scancode = SDL_GetScancodeFromName(getenv("BLUES_TEST_CAPTURE"));
		SDL_PushEvent(&ev);
	}
	for (;;) {
		while (SDL_PollEvent(&ev)) {
			if (ev.type == SDL_QUIT) {
				g_sys.input.quit = true;
				return false;
			}
			if (ev.type == SDL_KEYDOWN && !ev.key.repeat) {
				if (ev.key.keysym.scancode == SDL_SCANCODE_ESCAPE) {
					return false;
				}
				_keys[action] = ev.key.keysym.scancode;
				bindings_save();
				return true;
			}
			if (ev.type == SDL_CONTROLLERBUTTONDOWN) {
				if (!_controller) {
					continue;
				}
				_buttons[action] = ev.cbutton.button;
				bindings_save();
				return true;
			}
			if (ev.type == SDL_CONTROLLERDEVICEADDED && !_controller) {
				_controller = SDL_GameControllerOpen(ev.cdevice.which);
			}
		}
		SDL_Delay(10);
	}
}

/* --- the level editor window (mac/editor), a separate process of the app --- */

#include <limits.h>
#include <spawn.h>
#include <unistd.h>
#include <sys/wait.h>
#include <signal.h>

extern char **environ;
static pid_t _editor_pid;

static bool sdl2_open_editor(const char *data_path, int level) {
	if (_editor_pid > 0) {
		int status;
		if (waitpid(_editor_pid, &status, WNOHANG) == 0) {
			return true; /* already open */
		}
		_editor_pid = 0;
	}
	char *base = SDL_GetBasePath(); /* Contents/Resources/ in the app, the executable's folder otherwise */
	if (!base) {
		return false;
	}
	char exe[2048];
	static const char *candidates[] = { "../MacOS/pre2-editor", "pre2-editor", 0 };
	bool found = false;
	for (int i = 0; candidates[i] && !found; ++i) {
		snprintf(exe, sizeof(exe), "%s%s", base, candidates[i]);
		found = access(exe, X_OK) == 0;
	}
	SDL_free(base);
	if (!found || !data_path) {
		fprintf(stderr, "Level editor not found\n");
		return false;
	}
	char data[2048], level_arg[32];
	char resolved[PATH_MAX];
	snprintf(data, sizeof(data), "--datapath=%s", realpath(data_path, resolved) ? resolved : data_path);
	snprintf(level_arg, sizeof(level_arg), "--level=%d", level);
	char *argv[] = { exe, data, level_arg, 0 };
	if (posix_spawn(&_editor_pid, exe, 0, 0, argv, environ) != 0) {
		_editor_pid = 0;
		return false;
	}
	if (sdl2_get_fullscreen()) { /* the editor opens in a window of its own */
		sdl2_set_fullscreen(false);
	}
	return true;
}

static void sdl2_input_reset() {
	memcpy(_keys, _default_keys, sizeof(_keys));
	memcpy(_buttons, _default_buttons, sizeof(_buttons));
	_bindings_loaded = true;
	bindings_save();
}

static void handle_keyevent(const SDL_Keysym *keysym, bool keydown, bool repeat, struct input_t *input, bool *paused) {
	if (keydown && !repeat) {
		const bool alt_enter = (keysym->sym == SDLK_RETURN) && (keysym->mod & KMOD_ALT) != 0;
		const bool gui_f = (keysym->sym == SDLK_f) && (keysym->mod & KMOD_GUI) != 0;
		if (alt_enter || gui_f) {
			toggle_fullscreen();
			return;
		}
		if (keysym->sym >= SDLK_0 && keysym->sym <= SDLK_9) {
			input->hex = '0' + (keysym->sym - SDLK_0);
		} else if (keysym->sym >= SDLK_a && keysym->sym <= SDLK_f) {
			input->hex = 'A' + (keysym->sym - SDLK_a);
		}
	}
	if (!(keydown && repeat) && bound_key(keysym->scancode, keydown, input, paused)) {
		return;
	}
	switch (keysym->sym) {
	case SDLK_LEFT:
		if (keydown) {
			input->direction |= INPUT_DIRECTION_LEFT;
		} else {
			input->direction &= ~INPUT_DIRECTION_LEFT;
		}
		break;
	case SDLK_RIGHT:
		if (keydown) {
			input->direction |= INPUT_DIRECTION_RIGHT;
		} else {
			input->direction &= ~INPUT_DIRECTION_RIGHT;
		}
		break;
	case SDLK_UP:
		if (keydown) {
			input->direction |= INPUT_DIRECTION_UP;
		} else {
			input->direction &= ~INPUT_DIRECTION_UP;
		}
		break;
	case SDLK_DOWN:
		if (keydown) {
			input->direction |= INPUT_DIRECTION_DOWN;
		} else {
			input->direction &= ~INPUT_DIRECTION_DOWN;
		}
		break;
	case SDLK_RETURN:
	case SDLK_SPACE:
		input->space = keydown;
		break;
	case SDLK_RSHIFT:
		input->jump = keydown;
		break;
	case SDLK_ESCAPE:
		if (!repeat) {
			input->escape = keydown;
		}
		break;
	case SDLK_1:
		input->digit1 = keydown;
		break;
	case SDLK_2:
		input->digit2 = keydown;
		break;
	case SDLK_3:
		input->digit3 = keydown;
		break;
	case SDLK_4:
		input->digit4 = keydown;
		break;
	case SDLK_BACKSPACE:
		if (keydown && !repeat) {
			input->hex = 0x7F;
		}
		break;
	case SDLK_F1:
		input->f1 = keydown;
		break;
	case SDLK_F2:
		input->f2 = keydown;
		break;
	case SDLK_LCTRL:
	case SDLK_RCTRL:
		input->ctrl = keydown;
		break;
	case SDLK_LALT:
	case SDLK_RALT:
		input->alt = keydown;
		break;
	case SDLK_w:
		input->key_w = keydown;
		break;
	case SDLK_e:
		input->key_e = keydown;
		break;
	}
}

static void handle_controlleraxis(int axis, int value, struct input_t *input) {
	static const int THRESHOLD = 12000; /* port: a dead zone that worn sticks do not cross */
	switch (axis) {
	case SDL_CONTROLLER_AXIS_LEFTX:
	case SDL_CONTROLLER_AXIS_RIGHTX:
		if (value < -THRESHOLD) {
			input->direction |= INPUT_DIRECTION_LEFT;
		} else {
			input->direction &= ~INPUT_DIRECTION_LEFT;
		}
		if (value > THRESHOLD) {
			input->direction |= INPUT_DIRECTION_RIGHT;
		} else {
			input->direction &= ~INPUT_DIRECTION_RIGHT;
		}
		break;
	case SDL_CONTROLLER_AXIS_LEFTY:
	case SDL_CONTROLLER_AXIS_RIGHTY:
		if (value < -THRESHOLD) {
			input->direction |= INPUT_DIRECTION_UP;
		} else {
			input->direction &= ~INPUT_DIRECTION_UP;
		}
		if (value > THRESHOLD) {
			input->direction |= INPUT_DIRECTION_DOWN;
		} else {
			input->direction &= ~INPUT_DIRECTION_DOWN;
		}
		break;
	}
}

static void handle_controllerbutton(int button, bool pressed, struct input_t *input, bool *paused) {
	if (!_bindings_loaded) {
		bindings_load();
	}
	bool found = false;
	for (int i = 0; i < ACTION_COUNT; ++i) {
		if (_buttons[i] == button) {
			apply_action(i, pressed, input, paused);
			found = true;
		}
	}
	if (button == SDL_CONTROLLER_BUTTON_BACK) { /* port: Back/Select leaves the screen, like Esc */
		input->escape = pressed;
		return;
	}
	if (found) {
		return;
	}
	switch (button) { /* the d-pad always moves, so the menus stay usable */
	case SDL_CONTROLLER_BUTTON_DPAD_UP:
		if (pressed) {
			input->direction |= INPUT_DIRECTION_UP;
		} else {
			input->direction &= ~INPUT_DIRECTION_UP;
		}
		break;
	case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
		if (pressed) {
			input->direction |= INPUT_DIRECTION_DOWN;
		} else {
			input->direction &= ~INPUT_DIRECTION_DOWN;
		}
		break;
	case SDL_CONTROLLER_BUTTON_DPAD_LEFT:
		if (pressed) {
			input->direction |= INPUT_DIRECTION_LEFT;
		} else {
			input->direction &= ~INPUT_DIRECTION_LEFT;
		}
		break;
	case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
		if (pressed) {
			input->direction |= INPUT_DIRECTION_RIGHT;
		} else {
			input->direction &= ~INPUT_DIRECTION_RIGHT;
		}
		break;
	}
}

static void handle_joystickhatmotion(int value, struct input_t *input) {
	input->direction = 0;
	if (value & SDL_HAT_UP) {
		input->direction |= INPUT_DIRECTION_UP;
	}
	if (value & SDL_HAT_DOWN) {
		input->direction |= INPUT_DIRECTION_DOWN;
	}
	if (value & SDL_HAT_LEFT) {
		input->direction |= INPUT_DIRECTION_LEFT;
	}
	if (value & SDL_HAT_RIGHT) {
		input->direction |= INPUT_DIRECTION_RIGHT;
	}
}

static void handle_joystickaxismotion(int axis, int value, struct input_t *input) {
	static const int THRESHOLD = 3200;
	switch (axis) {
	case 0:
		input->direction &= ~(INPUT_DIRECTION_RIGHT | INPUT_DIRECTION_LEFT);
		if (value > THRESHOLD) {
			input->direction |= INPUT_DIRECTION_RIGHT;
		} else if (value < -THRESHOLD) {
			input->direction |= INPUT_DIRECTION_LEFT;
		}
		break;
	case 1:
		input->direction &= ~(INPUT_DIRECTION_UP | INPUT_DIRECTION_DOWN);
		if (value > THRESHOLD) {
			input->direction |= INPUT_DIRECTION_DOWN;
		} else if (value < -THRESHOLD) {
			input->direction |= INPUT_DIRECTION_UP;
		}
		break;
	}
}

static void handle_joystickbutton(int button, int pressed, struct input_t *input) {
	switch (button) {
	case 0:
		input->space = pressed;
		break;
	case 1:
		input->jump = pressed;
		break;
	}
}

static int handle_event(const SDL_Event *ev, bool *paused) {
	switch (ev->type) {
	case SDL_QUIT:
		g_sys.input.quit = true;
		break;
	case SDL_WINDOWEVENT:
		switch (ev->window.event) {
		case SDL_WINDOWEVENT_FOCUS_GAINED:
		case SDL_WINDOWEVENT_FOCUS_LOST:
			if (!getenv("BLUES_TEST_INPUT") && !getenv("BLUES_TEST_KEYS")) { /* tests run in the background */
				*paused = (ev->window.event == SDL_WINDOWEVENT_FOCUS_LOST);
			}
			break;
		}
		break;
	case SDL_KEYUP:
		handle_keyevent(&ev->key.keysym, 0, ev->key.repeat != 0, &g_sys.input, paused);
		break;
	case SDL_KEYDOWN:
		handle_keyevent(&ev->key.keysym, 1, ev->key.repeat != 0, &g_sys.input, paused);
		break;
	case SDL_CONTROLLERDEVICEADDED:
		if (!_controller) {
			_controller = SDL_GameControllerOpen(ev->cdevice.which);
			if (_controller) {
				fprintf(stdout, "Using controller '%s'\n", SDL_GameControllerName(_controller));
			}
		}
		break;
	case SDL_CONTROLLERDEVICEREMOVED:
		if (_controller == SDL_GameControllerFromInstanceID(ev->cdevice.which)) {
			fprintf(stdout, "Removed controller '%s'\n", SDL_GameControllerName(_controller));
			SDL_GameControllerClose(_controller);
			_controller = 0;
		}
		break;
	case SDL_CONTROLLERBUTTONUP:
		if (_controller) {
			handle_controllerbutton(ev->cbutton.button, 0, &g_sys.input, paused);
		}
		break;
	case SDL_CONTROLLERBUTTONDOWN:
		if (_controller) {
			handle_controllerbutton(ev->cbutton.button, 1, &g_sys.input, paused);
		}
		break;
	case SDL_CONTROLLERAXISMOTION:
		if (_controller) {
			handle_controlleraxis(ev->caxis.axis, ev->caxis.value, &g_sys.input);
		}
		break;
	case SDL_JOYHATMOTION:
		if (_joystick) {
			handle_joystickhatmotion(ev->jhat.value, &g_sys.input);
		}
		break;
	case SDL_JOYAXISMOTION:
		if (_joystick) {
			handle_joystickaxismotion(ev->jaxis.axis, ev->jaxis.value, &g_sys.input);
		}
		break;
	case SDL_JOYBUTTONUP:
		if (_joystick) {
			handle_joystickbutton(ev->jbutton.button, 0, &g_sys.input);
		}
		break;
	case SDL_JOYBUTTONDOWN:
		if (_joystick) {
			handle_joystickbutton(ev->jbutton.button, 1, &g_sys.input);
		}
		break;
	default:
		return -1;
	}
	return 0;
}

/* testing: BLUES_TEST_INPUT=1 taps fire every 2 s for the first 30 s (skips the screens and
 * starts level 1), then holds right with a jump every 3 s */
static void test_input() {
	static int enabled = -1;
	static uint32_t start;
	if (enabled < 0) {
		enabled = getenv("BLUES_TEST_INPUT") ? atoi(getenv("BLUES_TEST_INPUT")) : 0;
		start = SDL_GetTicks();
	}
	static uint32_t exit_ms;
	if (!exit_ms) {
		const char *e = getenv("BLUES_TEST_EXIT_MS");
		exit_ms = e ? atoi(e) : 0xFFFFFFFF;
	}
	if (SDL_GetTicks() - start >= exit_ms) {
		g_sys.input.quit = true;
		return;
	}
	/* BLUES_TEST_KEYS="ms:key,..." presses each key for 150 ms (space, esc, 1-4, up, down, left, right) */
	static const char *script;
	if (!script) {
		script = getenv("BLUES_TEST_KEYS");
		if (!script) {
			script = "";
		}
	}
	if (script && *script) {
		const uint32_t now = SDL_GetTicks() - start;
		bool space = false, esc = false, d[4] = { false, false, false, false };
		uint8_t dir = 0;
		const char *p = script;
		while (*p) {
			char key[16];
			unsigned ms;
			int n = 0;
			if (sscanf(p, "%u:%15[^,]%n", &ms, key, &n) != 2) {
				break;
			}
			p += n;
			if (*p == ',') {
				++p;
			}
			if (now < ms || now >= ms + 150) {
				continue;
			}
			if (!strcmp(key, "space")) space = true;
			else if (!strcmp(key, "esc")) esc = true;
			else if (key[0] >= '1' && key[0] <= '4' && !key[1]) d[key[0] - '1'] = true;
			else if (!strcmp(key, "up")) dir |= INPUT_DIRECTION_UP;
			else if (!strcmp(key, "down")) dir |= INPUT_DIRECTION_DOWN;
			else if (!strcmp(key, "left")) dir |= INPUT_DIRECTION_LEFT;
			else if (!strcmp(key, "right")) dir |= INPUT_DIRECTION_RIGHT;
		}
		static bool prev_esc;
		g_sys.input.space = space;
		g_sys.input.direction = dir;
		g_sys.input.digit1 = d[0];
		g_sys.input.digit2 = d[1];
		g_sys.input.digit3 = d[2];
		g_sys.input.digit4 = d[3];
		if (esc && !prev_esc) {
			g_sys.input.escape = true;
		}
		prev_esc = esc;
		return;
	}
	if (!enabled) {
		return;
	}
	const uint32_t t = SDL_GetTicks() - start;
	if (enabled == 2 && t >= 30000) { /* random explorer, biased to the right; BLUES_TEST_SEED */
		static uint32_t seed, next_change;
		if (!seed) {
			const char *e = getenv("BLUES_TEST_SEED");
			seed = (e ? atoi(e) : 1) * 2654435761u + 1;
		}
		if (t >= next_change) {
			seed = seed * 1103515245 + 12345;
			const uint32_t r = seed >> 8;
			uint8_t dir = 0;
			switch (r % 10) {
			case 0: case 1: dir = INPUT_DIRECTION_LEFT; break;
			case 2: break;
			case 3: dir = INPUT_DIRECTION_DOWN; break;
			default: dir = INPUT_DIRECTION_RIGHT; break;
			}
			if ((r >> 4) % 3 == 0) {
				dir |= INPUT_DIRECTION_UP;
			}
			g_sys.input.direction = dir;
			g_sys.input.space = ((r >> 8) % 4) == 0;
			next_change = t + 300 + (r >> 12) % 900;
		}
		return;
	}
	if (t < 30000) {
		g_sys.input.space = (t % 2000) < 200;
	} else {
		g_sys.input.space = false;
		g_sys.input.direction = INPUT_DIRECTION_RIGHT | (((t % 3000) < 400) ? INPUT_DIRECTION_UP : 0);
	}
}

static void sdl2_process_events() {
	test_input();
	bool paused = false;
	while (1) {
		SDL_Event ev;
		while (SDL_PollEvent(&ev)) {
			const bool prev = paused;
			handle_event(&ev, &paused);
			if (g_sys.input.quit) {
				break;
			}
			if (prev != paused) {
				SDL_PauseAudio(paused);
			}
		}
		if (!paused) {
			break;
		}
		render_pause_overlay();
		SDL_Delay(100);
	}
}

static void sdl2_sleep(int duration) {
	SDL_Delay(duration);
}

static uint32_t sdl2_get_timestamp() {
	return SDL_GetTicks();
}

static void sdl2_start_audio(sys_audio_cb callback, void *param) {
	SDL_AudioSpec desired;
	memset(&desired, 0, sizeof(desired));
	desired.freq = SYS_AUDIO_FREQ;
	desired.format = AUDIO_S16;
	desired.channels = 1;
	desired.samples = 2048;
	desired.callback = callback;
	desired.userdata = param;
	if (SDL_OpenAudio(&desired, 0) == 0) {
		SDL_PauseAudio(0);
	}
}

static void sdl2_stop_audio() {
	SDL_CloseAudio();
}

static void sdl2_lock_audio() {
	SDL_LockAudio();
}

static void sdl2_unlock_audio() {
	SDL_UnlockAudio();
}

static void render_load_sprites(int spr_type, int count, const struct sys_rect_t *r, const uint8_t *data, int w, int h, uint8_t color_key, bool update_pal) {
	assert(spr_type < ARRAYSIZE(_spritesheets));
	struct spritesheet_t *sheet = &_spritesheets[spr_type];
	sheet->count = count;
	sheet->r = (SDL_Rect *)malloc(count * sizeof(SDL_Rect));
	for (int i = 0; i < count; ++i) {
		SDL_Rect *rect = &sheet->r[i];
		rect->x = r[i].x;
		rect->y = r[i].y;
		rect->w = r[i].w;
		rect->h = r[i].h;
	}
	/* the indexed pixels are kept, to switch the HD mode on and off */
	sheet->data = (uint8_t *)malloc(w * h);
	memcpy(sheet->data, data, w * h);
	sheet->w = w;
	sheet->h = h;
	sheet->color_key = color_key;
	sheet->tiles = (spr_type == RENDER_SPR_FG);
	sheet->update_pal = update_pal;
	setup_sheet(sheet);
}

/* (re)create the textures of a sheet for the current mode */
static void setup_sheet(struct spritesheet_t *sheet) {
	if (!sheet->data) {
		return;
	}
	if (sheet->texture) {
		SDL_DestroyTexture(sheet->texture);
		sheet->texture = 0;
	}
	if (sheet->surface) {
		SDL_FreeSurface(sheet->surface);
		sheet->surface = 0;
	}
	free(sheet->mask);
	sheet->mask = 0;
	if (_hd > 1) {
		/* HD: the 2x texture is built when first drawn */
		sheet->dirty = true;
		return;
	}
	SDL_Surface *surface = SDL_CreateRGBSurface(0, sheet->w, sheet->h, 8, 0x0, 0x0, 0x0, 0x0);
	SDL_SetSurfacePalette(surface, _palette);
	SDL_SetColorKey(surface, 1, sheet->color_key);
	SDL_LockSurface(surface);
	for (int y = 0; y < sheet->h; ++y) {
		memcpy(((uint8_t *)surface->pixels) + y * surface->pitch, sheet->data + y * sheet->w, sheet->w);
	}
	SDL_UnlockSurface(surface);
	sheet->texture = SDL_CreateTextureFromSurface(_renderer, surface);
	if (sheet->update_pal) { /* update texture on palette change */
		sheet->surface = surface;
	} else  {
		SDL_FreeSurface(surface);
	}
}

static void render_unload_sprites(int spr_type) {
	struct spritesheet_t *sheet = &_spritesheets[spr_type];
	free(sheet->r);
	free(sheet->data);
	free(sheet->mask);
	if (sheet->surface) {
		SDL_FreeSurface(sheet->surface);
	}
	if (sheet->texture) {
		SDL_DestroyTexture(sheet->texture);
	}
	memset(sheet, 0, sizeof(struct spritesheet_t));
}

static void render_add_sprite(int spr_type, int frame, int x, int y, int xflip) {
	assert(_sprites_count < ARRAYSIZE(_sprites));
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

struct sys_t g_sys = {
	.init = sdl2_init,
	.fini = sdl2_fini,
	.set_screen_size = sdl2_set_screen_size,
	.set_screen_palette = sdl2_set_screen_palette,
	.set_palette_amiga = sdl2_set_palette_amiga,
	.set_copper_bars = sdl2_set_copper_bars,
	.set_palette_color = sdl2_set_palette_color,
	.fade_in_palette = sdl2_fade_in_palette,
	.fade_out_palette = sdl2_fade_out_palette,
	.copy_bitmap = sdl2_copy_bitmap,
	.update_screen = sdl2_update_screen,
	.shake_screen = sdl2_shake_screen,
	.transition_screen = sdl2_transition_screen,
	.process_events = sdl2_process_events,
	.sleep = sdl2_sleep,
	.get_timestamp = sdl2_get_timestamp,
	.start_audio = sdl2_start_audio,
	.stop_audio = sdl2_stop_audio,
	.lock_audio = sdl2_lock_audio,
	.unlock_audio = sdl2_unlock_audio,
	.render_load_sprites = render_load_sprites,
	.render_unload_sprites = render_unload_sprites,
	.render_add_sprite = render_add_sprite,
	.render_clear_sprites = render_clear_sprites,
	.render_set_sprites_clipping_rect = render_set_sprites_clipping_rect,
	.print_log = print_log,
	.set_hd_mode = sdl2_set_hd_mode,
	.get_hd_mode = sdl2_get_hd_mode,
	.get_hd_modes = sdl2_get_hd_modes,
	.hd_record_background = sdl2_hd_record_background,
	.hd_record_tile = sdl2_hd_record_tile,
	.set_hd_pack_path = sdl2_set_hd_pack_path,
	.input_actions = sdl2_input_actions,
	.input_action_name = sdl2_input_action_name,
	.input_binding_text = sdl2_input_binding_text,
	.input_capture = sdl2_input_capture,
	.input_reset = sdl2_input_reset,
	.open_editor = sdl2_open_editor,
	.set_fullscreen = sdl2_set_fullscreen,
	.get_fullscreen = sdl2_get_fullscreen,
	.get_pref_path = sdl2_get_pref_path,
};
