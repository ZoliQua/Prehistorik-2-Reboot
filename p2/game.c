
#include <time.h>
#include "game.h"
#include "resource.h"
#include "sys.h"
#include "util.h"

struct vars_t g_vars;

/*
 * Attract mode input (original: 1020:0dc1, buffer DS:003f, 0x400 words).
 * Each word is a key mask (low byte: bit0 left, bit1 right, bit2 up, bit3 down, bit4 fire, bit5 2nd button)
 * and a repeat count (high byte); 0x55AA ends the demo. The last two bytes of the buffer hold the
 * difficulty and the level. The buffer comes from KEYB.SQZ and every game started from the menu records
 * its input in it, so the next demo replays the start of the last game.
 */
#define DEMO_BUFFER_SIZE   0x800
#define DEMO_RECORD_LIMIT  0x7FC
#define DEMO_END_MARKER    0x55AA

static struct {
	uint8_t buffer[DEMO_BUFFER_SIZE];
	bool playback; /* DS:2879 */
	bool recording;
	bool end; /* DS:6be5 */
	uint16_t offset; /* DS:287a */
	uint8_t mask, counter; /* DS:287c, DS:287d */
} _demo;

bool game_demo_playback() {
	return _demo.playback;
}

static uint8_t demo_input_mask() {
	uint8_t mask = 0;
	if (g_vars.input.key_left)  mask |= 1;
	if (g_vars.input.key_right) mask |= 2;
	if (g_vars.input.key_up)    mask |= 4;
	if (g_vars.input.key_down)  mask |= 8;
	if (g_vars.input.key_space) mask |= 16;
	if (g_vars.input.key_look)  mask |= 32;
	return mask;
}

static void demo_init_buffer() {
	for (int i = 0; i < DEMO_BUFFER_SIZE; i += 2) {
		WRITE_LE_UINT16(_demo.buffer + i, DEMO_END_MARKER);
	}
	if (g_res.keyb) {
		memcpy(_demo.buffer, g_res.keyb, MIN(g_res.keyblen, DEMO_BUFFER_SIZE));
	}
}

/* original: 1020:8efd, a new game clears the buffer and stores its difficulty and level */
static void demo_start_recording(bool expert) {
	for (int i = 0; i < DEMO_BUFFER_SIZE; i += 2) {
		WRITE_LE_UINT16(_demo.buffer + i, DEMO_END_MARKER);
	}
	_demo.buffer[DEMO_BUFFER_SIZE - 2] = expert ? 1 : 0;
	_demo.buffer[DEMO_BUFFER_SIZE - 1] = g_vars.level_num;
	_demo.offset = 0;
	_demo.playback = false;
	_demo.recording = true;
}

static void demo_start_playback() {
	_demo.playback = true;
	_demo.end = false;
	_demo.offset = 0;
	_demo.mask = _demo.counter = 0;
	_demo.recording = false;
	g_vars.player_death_flag = 0;
	g_vars.level_num = _demo.buffer[DEMO_BUFFER_SIZE - 1];
	g_vars.beginner_flag = (_demo.buffer[DEMO_BUFFER_SIZE - 2] == 0);
}

static bool any_key_pressed() {
	return g_sys.input.direction != 0 || g_sys.input.space || g_sys.input.jump || g_sys.input.escape ||
		g_sys.input.digit1 || g_sys.input.digit2 || g_sys.input.digit3 || g_sys.input.hex != 0;
}

void update_input() {
	g_sys.process_events();

	g_vars.input.key_left  = (g_sys.input.direction & INPUT_DIRECTION_LEFT) != 0  ? 0xFF : 0;
	g_vars.input.key_right = (g_sys.input.direction & INPUT_DIRECTION_RIGHT) != 0 ? 0xFF : 0;
	g_vars.input.key_up    = (g_sys.input.direction & INPUT_DIRECTION_UP) != 0    ? 0xFF : 0;
	g_vars.input.key_down  = (g_sys.input.direction & INPUT_DIRECTION_DOWN) != 0  ? 0xFF : 0;
	g_vars.input.key_space = g_sys.input.space ? 0xFF : 0;
	g_vars.input.key_jump  = g_sys.input.jump  ? 0xFF : 0;
	g_vars.input.key_look  = g_sys.input.look  ? 0xFF : 0; /* original: 1020:0f03, keypad 5 */

	if (_demo.playback) { /* original: 1020:0dd6 */
		if (any_key_pressed() || g_vars.player_death_flag != 0) {
			/* a key, or the first death, ends the demo (the port leaves the level like Escape) */
			_demo.end = true;
		}
		if (_demo.offset == 0 || _demo.counter == 0) {
			const uint16_t num = (_demo.offset + 1 < DEMO_BUFFER_SIZE) ? READ_LE_UINT16(_demo.buffer + _demo.offset) : DEMO_END_MARKER;
			_demo.offset += 2;
			if (num == DEMO_END_MARKER) {
				_demo.end = true;
			}
			_demo.mask = num & 255;
			_demo.counter = num >> 8;
		} else {
			--_demo.counter;
		}
		g_vars.input.key_left  = (_demo.mask & 1)  ? 0xFF : 0;
		g_vars.input.key_right = (_demo.mask & 2)  ? 0xFF : 0;
		g_vars.input.key_up    = (_demo.mask & 4)  ? 0xFF : 0;
		g_vars.input.key_down  = (_demo.mask & 8)  ? 0xFF : 0;
		g_vars.input.key_space = (_demo.mask & 16) ? 0xFF : 0;
		g_vars.input.key_look  = (_demo.mask & 32) ? 0xFF : 0;
		g_vars.input.key_jump  = 0;
		if (_demo.end) {
			g_sys.input.escape = true;
		}
		return;
	}
	/* original: 1020:0f0a, record the input of the game, run length encoded */
	if (_demo.recording && _demo.offset < DEMO_RECORD_LIMIT) {
		const uint8_t mask = demo_input_mask();
		if (_demo.offset != 0 && _demo.buffer[_demo.offset - 2] == mask && _demo.buffer[_demo.offset - 1] != 0xFF) {
			++_demo.buffer[_demo.offset - 1];
		} else {
			if (_demo.offset == 0) {
				_demo.buffer[DEMO_BUFFER_SIZE - 1] = g_vars.level_num;
			}
			_demo.buffer[_demo.offset] = mask;
			_demo.buffer[_demo.offset + 1] = 0;
			_demo.offset += 2;
		}
	}
}

/* VGA refresh in modes 0Dh and 13h, used by the screens that wait on the vertical retrace (1020:44cd, 1020:9900) */
#define VSYNC_US 14268 /* 70.086 Hz */

static void wait_vsync(int count) {
	static uint64_t next_us;
	const uint64_t now_us = (uint64_t)g_sys.get_timestamp() * 1000;
	if (next_us == 0 || now_us > next_us + 4 * VSYNC_US || next_us > now_us + (count + 2) * VSYNC_US) {
		next_us = now_us;
	}
	next_us += count * VSYNC_US;
	if (next_us > now_us) {
		const int ms = (int)((next_us - now_us) / 1000);
		if (ms > 0) {
			g_sys.sleep(ms);
		}
	}
	g_sys.process_events();
}

/*
 * Palette fades done on the VGA DAC like the original (6 bit components).
 * fade in (1020:919f): from black, every component +2 while below its target and <= 0x3d, one vsync
 * every 32 colours, until nothing changes; only the first 'count' colours are faded in, the others stay black.
 * fade out (1020:9286): every component -4 down to 0 over the colours of the last fade in.
 */
static uint8_t _dac[256 * 3];
static int _dac_fade_count = 256; /* cs:9153 */
static const uint8_t *_screen_bitmap;
static int _screen_bitmap_w, _screen_bitmap_h;

static void set_screen_bitmap(const uint8_t *p, int w, int h) {
	_screen_bitmap = p;
	_screen_bitmap_w = w;
	_screen_bitmap_h = h;
}

static void present_screen() {
	g_sys.set_screen_palette(_dac, 0, 256, 6);
	if (_screen_bitmap) {
		g_sys.copy_bitmap(_screen_bitmap, _screen_bitmap_w, _screen_bitmap_h);
	} else {
		static const uint8_t black[320 * 200];
		g_sys.copy_bitmap(black, 320, 200);
	}
	g_sys.update_screen();
}

static void set_dac_palette(const uint8_t *pal, int count) { /* int 10h AX=1012h */
	memcpy(_dac, pal, count * 3);
}

static void fade_in_dac(const uint8_t *target, int count) {
	_dac_fade_count = count;
	memset(_dac, 0, sizeof(_dac));
	present_screen();
	wait_vsync(1);
	bool changed;
	do {
		changed = false;
		for (int i = 0; i < count && !g_sys.input.quit; ++i) {
			if ((i & 31) == 0) {
				present_screen();
				wait_vsync(1);
			}
			for (int j = 0; j < 3; ++j) {
				uint8_t *c = &_dac[i * 3 + j];
				if (target[i * 3 + j] > *c && *c <= 0x3D) {
					*c += 2;
					changed = true;
				}
			}
		}
	} while (changed && !g_sys.input.quit);
	present_screen();
}

static void fade_out_dac() {
	bool changed;
	do {
		changed = false;
		for (int i = 0; i < _dac_fade_count && !g_sys.input.quit; ++i) {
			if ((i & 31) == 0) {
				present_screen();
				wait_vsync(1);
			}
			for (int j = 0; j < 3; ++j) {
				uint8_t *c = &_dac[i * 3 + j];
				if (*c != 0) {
					changed = true;
					*c = (*c > 4) ? (*c - 4) : 0;
				}
			}
		}
	} while (changed && !g_sys.input.quit);
	present_screen();
}

/* original: 1020:0bbe, wait for a key press and its release */
static void wait_key() {
	while (!g_sys.input.quit) {
		g_sys.process_events();
		if (g_sys.input.space || g_sys.input.escape || g_sys.input.hex || g_sys.input.direction || g_sys.input.jump) {
			break;
		}
		g_sys.sleep(10);
	}
	while (!g_sys.input.quit && (g_sys.input.space || g_sys.input.direction || g_sys.input.jump)) {
		g_sys.process_events();
		g_sys.sleep(10);
	}
	g_sys.input.escape = false;
	g_sys.input.hex = 0;
}

static void wait_input(int timeout) {
	const uint32_t end = g_sys.get_timestamp() + timeout * 10;
	while (g_sys.get_timestamp() < end) {
		g_sys.process_events();
		if (g_sys.input.quit || g_sys.input.space) {
			break;
		}
		if (g_sys.input.escape) { /* skip the screen */
			g_sys.input.escape = false;
			break;
		}
		g_sys.sleep(20);
	}
}

static void do_programmed_in_1992_screen() {
	time_t now;
	time(&now);
	struct tm *t = localtime(&now);
	if (t->tm_year + 1900 < 1996) { /* || t->tm_year + 1900 >= 2067 */
		return;
	}
	video_clear();
	set_dac_palette(credits_palette_data, 16);
	int offset = 0x960;
	video_draw_string(offset, 5, "YEAAA > > >");
	char str[64];
	snprintf(str, sizeof(str), "MY GAME IS STILL WORKING IN %04d <<", 1900 + t->tm_year);
	offset += 0x1E0;
	video_draw_string(offset, 0, str);
	offset = 0x1680;
	video_draw_string(offset, 1, "PROGRAMMED IN 1992 ON AT >286 12MHZ>");
	offset += 0x1E0;
	video_draw_string(offset, 3, "> > > ENJOY OLDIES<<");
	set_screen_bitmap(g_res.vga, 320, 200);
	present_screen();
	wait_key(); /* original: 1020:2472, no timeout */
	video_clear();
}

static void do_credits() {
	video_clear();
	set_dac_palette(credits_palette_data, 16);
	int offset = 0x140;
	video_draw_string(offset, 1, "CODER> DESIGNER AND ARTIST DIRECTOR>");
	offset += 0x230;
	video_draw_string(offset, 14, "ERIC ZMIRO");
	offset += 0x460;
	video_draw_string(offset, 4, ">MAIN GRAPHICS AND BACKGROUND>");
	offset += 0x230;
	video_draw_string(offset, 11, "FRANCIS FOURNIER");
	offset += 0x460;
	video_draw_string(offset, 9, ">MONSTERS AND HEROS>");
	offset += 0x230;
	video_draw_string(offset, 11, "LYES  BELAIDOUNI");
	offset = 0x1770;
	video_draw_string(offset, 15, "THANKS TO");
	offset = 0x1A40;
	video_draw_string(offset, 2, "CRISTELLE> GIL ESPECHE AND CORINNE>");
	offset += 0x1E0;
	video_draw_string(offset, 0, "SEBASTIEN BECHET AND OLIVIER AKA DELTA>");
	set_screen_bitmap(g_res.vga, 320, 200);
	present_screen();
}

/* 256 colour picture: palette + 320x200 bitmap */
static void do_picture_fade_in(const uint8_t *data, int count) {
	set_screen_bitmap(data + 768, 320, 200);
	fade_in_dac(data, count);
}

/* original: 1020:912b */
static void do_titus_screen() {
	uint8_t *data = load_file("TITUS.SQZ");
	if (data) {
		do_picture_fade_in(data, 16);
		wait_vsync(70); /* not skippable */
		fade_out_dac();
		set_screen_bitmap(0, 0, 0);
		free(data);
	}
}

/* original: 1020:9090, returns true when the palette entries that reached their target changed */
static bool fade_palettes(const uint8_t *target, uint8_t *current, int *dac_writes) {
	bool flag = false;
	for (int i = 0; i < 768; ++i) {
		int al = current[i];
		const int diff = target[i] - al;
		if (diff != 0) {
			if (abs(diff) < 2) {
				flag = true;
				current[i] = target[i];
			} else {
				if (target[i] < al) {
					current[i] = al - 2;
				} else {
					current[i] = al + 2;
				}
			}
		}
		/* one vertical retrace every 82 DAC writes */
		if (++*dac_writes >= 0x52) {
			*dac_writes = 0;
			present_screen();
			wait_vsync(1);
		}
	}
	return flag;
}

/* the picture stays on screen, the main loop fades it out before the menu */
static uint8_t *do_present_screen() {
	uint8_t *data = load_file("PRESENT.SQZ");
	if (data) {
		if (g_uncompressed_size == 65536 + 768) { /* demo version */
			do_picture_fade_in(data, 255);
		} else {
			/* original: 1020:90a6, fades in the whole picture, then copies the 93 lines of the second one on top */
			do_picture_fade_in(data, 255);
			memmove(data + 768, data + 0x1030 * 16, 93 * 320);
			present_screen();
			int dac_writes = 0;
			while (fade_palettes(present_palette_data, _dac, &dac_writes) && !g_sys.input.quit) {
			}
			present_screen();
		}
	}
	return data;
}

static const uint8_t joystick_palette_data[] = {
	0x08,0x14,0x22,0x10,0x00,0x00,0x18,0x00,0x00,0x20,0x00,0x08,0x06,0x0F,0x1A,0x28,
	0x10,0x08,0x28,0x18,0x08,0x30,0x20,0x08,0x30,0x28,0x08,0x38,0x30,0x10,0x38,0x30,
	0x18,0x38,0x30,0x20,0x38,0x30,0x28,0x38,0x30,0x30,0x38,0x38,0x38,0x00,0x00,0x00
};

static void do_demo_screen() {
	uint8_t *data = load_file("JOYSTICK.SQZ");
	if (data) {
		video_copy_img(data);
		g_sys.set_screen_palette(joystick_palette_data, 0, 16, 6);
		g_sys.copy_bitmap(g_res.background, 320, 200);
		g_sys.fade_in_palette();
		free(data);
		wait_input(1000);
	}
}

/* original: 1020:0171, the beginner game ends after level 8 */
static void do_castle_screen() {
	uint8_t *data = load_file("CASTLE.SQZ");
	if (data) {
		do_picture_fade_in(data, 255);
		wait_key();
		fade_out_dac();
		set_screen_bitmap(0, 0, 0);
		free(data);
	}
}

void do_gameover_animation();

static bool _game_over; /* the game returns to the menu */

/* original: 1020:9b23 */
void do_gameover_screen() {
	_game_over = true;
	if (_demo.playback) {
		return;
	}
	uint8_t *data = load_file("GAMEOVER.SQZ");
	if (data) {
		video_copy_img(data);
		set_dac_palette(gameover_palette_data, 16);
		g_sys.set_screen_palette(gameover_palette_data, 0, 16, 6);
		g_sys.copy_bitmap(g_res.background, 320, 200);
		do_gameover_animation();
		g_sys.fade_out_palette();
		memset(_dac, 0, sizeof(_dac));
		set_screen_bitmap(0, 0, 0);
		free(data);
	}
}

void do_demo_animation();

/* original: 1020:9155 + 1020:8f2d */
static void do_menu2() {
	uint8_t *data = load_file("MENU2.SQZ");
	if (data) {
		video_copy_img(data);
		video_copy_background();
		/* 16 colours from the file, the other entries of the last fade in count are black */
		uint8_t palette[256 * 3];
		memset(palette, 0, sizeof(palette));
		memcpy(palette, data + 32000, 16 * 3);
		set_screen_bitmap(g_res.vga, GAME_SCREEN_W, GAME_SCREEN_H);
		fade_in_dac(palette, _dac_fade_count);
		set_screen_bitmap(0, 0, 0);
		g_sys.set_screen_palette(_dac, 0, 256, 6);
		do_demo_animation();
		set_screen_bitmap(g_res.vga, GAME_SCREEN_W, GAME_SCREEN_H);
		fade_out_dac();
		set_screen_bitmap(0, 0, 0);
		free(data);
	}
}

/*
 * Planar VGA memory of the scrolling screens (difficulty, code entry, map). These use mode 0Dh with the
 * CRTC set so that the display address wraps every 8 KB (CR17 = 0xE2), the screen is 39 characters wide
 * (CR01 = 0x26) and it is scrolled with the start address and the pel panning register. The port keeps
 * the 8 KB of each plane as 8 KB x 8 pixels of 4 bit colours and replays the original memory updates.
 */
#define VRAM_SIZE  0x2000
#define VRAM_MASK  0x1FFF
#define VRAM_PITCH 40

static uint8_t _vram[VRAM_SIZE * 8];
static uint8_t _vram_screen[320 * 200];

static void vram_clear() {
	memset(_vram, 0, sizeof(_vram));
}

static void vram_write_planes(int addr, int planes_mask, const uint8_t *planes) { /* one byte per plane */
	if (addr >= VRAM_SIZE) { /* not displayed with the address wrap */
		return;
	}
	uint8_t *p = _vram + addr * 8;
	for (int i = 0; i < 8; ++i) {
		const uint8_t bit = 0x80 >> i;
		for (int b = 0; b < 4; ++b) {
			if (planes_mask & (1 << b)) {
				if (planes[b] & bit) {
					p[i] |= 1 << b;
				} else {
					p[i] &= ~(1 << b);
				}
			}
		}
	}
}

static void vram_copy(int dst, int src) { /* write mode 1, all planes */
	memcpy(_vram + (dst & VRAM_MASK) * 8, _vram + (src & VRAM_MASK) * 8, 8);
}

static void vram_present(int start, int pan) {
	memset(_vram_screen, 0, sizeof(_vram_screen));
	for (int y = 0; y < 200; ++y) {
		uint8_t *dst = _vram_screen + y * 320;
		const int line = start + y * VRAM_PITCH;
		for (int x = 0; x < 39 * 8; ++x) {
			const int px = x + pan;
			dst[x] = _vram[((line + (px >> 3)) & VRAM_MASK) * 8 + (px & 7)];
		}
	}
	set_screen_bitmap(_vram_screen, 320, 200);
	present_screen();
}

/* original: 1020:96d5, text on the scrolling MOTIF.SQZ background */

/* original: DS:b118 */
static const uint8_t code_palette_data[16 * 3] = {
	0x08,0x10,0x1C,0x00,0x04,0x04,0x0C,0x14,0x20,0x10,0x18,0x20,0x38,0x30,0x08,0x38,
	0x30,0x08,0x38,0x30,0x08,0x38,0x30,0x08,0x34,0x20,0x14,0x34,0x20,0x14,0x34,0x20,
	0x14,0x34,0x20,0x14,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00
};

#define CODE_FONT_OFFSET   0x1FE0 /* in ALLFONTS.SQZ, 16x16 glyphs, 2 planes */
#define CODE_FONT_WORDS    0x560
#define CODE_FONT_SHIFT_SIZE 0x1080

static struct {
	uint8_t font[8 * CODE_FONT_SHIFT_SIZE]; /* the font pre-shifted by 0..7 pixels, 3 bytes per glyph line */
	uint16_t x, y; /* DS:b19d, DS:b19f */
	uint16_t prev_x, prev_y; /* DS:b199, DS:b19b */
	uint8_t wobble; /* DS:b1a5 */
	int start, prev_start; /* DS:b1a1, DS:b1a3 */
	int font_shift; /* DS:b1ac */
	bool exit; /* DS:b1b2 */
	bool cancelled; /* port: Escape */
	/* code entry */
	int state; /* DS:b1aa, 1: wrong code, 2: good code */
	int state_counter; /* DS:b1b0 */
	char code[5]; /* DS:b170 */
	int code_len; /* DS:b1a8 */
	uint16_t code_value; /* DS:b1b9 */
	uint16_t wrong_codes[3]; /* DS:b1b3 */
} _code;

static bool _mode_expert; /* DS:b197, the selected difficulty, BEGINNER at start */

static void code_screen_init_font() {
	const uint8_t *src = g_res.allfonts + CODE_FONT_OFFSET;
	memset(_code.font, 0, sizeof(_code.font));
	for (int shift = 0; shift < 8; ++shift) {
		uint8_t *dst = _code.font + shift * CODE_FONT_SHIFT_SIZE;
		for (int i = 0; i < CODE_FONT_WORDS; ++i) {
			/* the last glyphs (after '[') are past the end of the file and not used */
			const uint16_t w = (CODE_FONT_OFFSET + i * 2 + 2 <= g_res.allfontslen) ? READ_BE_UINT16(src + i * 2) : 0;
			const uint32_t value = ((uint32_t)w << 8) >> shift;
			*dst++ = value >> 16;
			*dst++ = value >> 8;
			*dst++ = value;
		}
	}
}

/* original: 1020:9886 */
static void code_screen_draw_string(int offset, int spacing, const char *s) {
	for (; *s; ++s) {
		int chr = *s;
		if (chr == ' ') {
			chr = 0x2B;
		} else {
			chr -= '0';
			if (chr < 0) {
				break;
			}
			if (chr > 9) {
				chr -= 7;
			}
		}
		const uint8_t *glyph = _code.font + _code.font_shift + chr * 0x60 + 6;
		offset += spacing;
		const int pos = offset + 0x50;
		/* clear the planes 2 and 3 at the previous position, then draw them at the current one */
		static const uint8_t zero[4];
		int addr = (pos + _code.prev_start) & VRAM_MASK;
		for (int y = 0; y < 12; ++y, addr = (addr + VRAM_PITCH) & VRAM_MASK) {
			for (int i = 0; i < 3; ++i) {
				vram_write_planes(addr + i, 0xC, zero);
			}
		}
		for (int plane = 2; plane < 4; ++plane, glyph += 48) {
			addr = (pos + _code.start) & VRAM_MASK;
			for (int y = 0; y < 12; ++y, addr = (addr + VRAM_PITCH) & VRAM_MASK) {
				for (int i = 0; i < 3; ++i) {
					uint8_t planes[4];
					planes[plane] = glyph[y * 3 + i];
					vram_write_planes(addr + i, 1 << plane, planes);
				}
			}
		}
	}
}

/* original: 1020:9ae0, scroll left 4 pixels per frame and wobble vertically */
static void code_screen_scroll() {
	_code.prev_x = _code.x;
	_code.x -= 4;
	++_code.wobble;
	/* DS:6f90 is cos_tbl */
	const int value = (int8_t)cos_tbl[_code.wobble];
	_code.prev_y = _code.y;
	_code.y += value >> 4;
	_code.font_shift = (_code.prev_x & 7) * CODE_FONT_SHIFT_SIZE;
}

/* original: 1020:991f */
static void difficulty_screen_update() {
	code_screen_scroll();
	code_screen_draw_string(0xC38, 4, "MODE");
	code_screen_draw_string(0x1185, 3, _mode_expert ? " EXPERT " : "BEGINNER");
	if (g_sys.input.space) {
		_code.exit = true;
		return;
	}
	static uint8_t prev_direction;
	const uint8_t direction = g_sys.input.direction;
	if ((direction & ~prev_direction) != 0) { /* any arrow key */
		_mode_expert = !_mode_expert;
	}
	prev_direction = direction;
}

/* original: 1020:9a27, hash of the three previous wrong codes */
static bool code_screen_check_wrong_codes() {
	const uint16_t di = _code.wrong_codes[0];
	const uint16_t si = _code.wrong_codes[1];
	const uint16_t bp = _code.wrong_codes[2];
	uint16_t ax = (di << 2) | (di >> 14);
	ax = (ax & 255) * (ax >> 8);
	ax ^= si;
	const uint32_t m = (uint32_t)ax * bp;
	ax = m & 0xFFFF;
	const uint16_t dx = m >> 16;
	uint16_t bx = ax + si;
	bx = (bx >> 1) | (bx << 15);
	uint8_t bl = bx & 255;
	const uint8_t bh = bx >> 8;
	bl = (bl << 1) | (bl >> 7);
	bl ^= bh;
	bx = ((bh << 8) | bl) ^ bp;
	return ax == 0x36C8 && bx == 0x8BD1 && dx == 0x8E71;
}

static void code_screen_set_level(int num) {
	_mode_expert = (num >= 10);
	g_vars.level_num = (num >= 10) ? (num - 10) : num;
	_code.state = 2;
}

static void code_screen_reset() {
	strcpy(_code.code, "[[[[");
	_code.state = 0;
	_code.code_len = 0;
}

/* original: 1020:9985 */
static void code_screen_update() {
	code_screen_scroll();
	code_screen_draw_string(0xAF2, 3, "ENTER CODE");
	code_screen_draw_string(0x12C9, 4, _code.code);
	if (_code.state == 1) { /* the wrong code stays 140 frames (2 seconds) */
		if (++_code.state_counter >= 0x8C) {
			code_screen_reset();
		}
		return;
	}
	if (_code.state == 2 || g_sys.input.space) {
		_code.exit = true;
		code_screen_reset();
		return;
	}
	const char chr = g_sys.input.hex;
	if (chr == 0 || chr == 0x7F) {
		g_sys.input.hex = 0;
		return;
	}
	g_sys.input.hex = 0;
	const int digit = (chr <= '9') ? (chr - '0') : (chr - 'A' + 10);
	_code.code_value = (_code.code_value << 4) | digit;
	_code.code[_code.code_len++] = chr;
	if (_code.code_len < 4) {
		return;
	}
	_code.state_counter = 0;
	if (code_screen_check_wrong_codes() && (uint16_t)(_code.code_value - 1) <= 0x13) {
		/* hidden level select after the codes DEAD, C0DE and F00D: 0001..0014 */
		code_screen_set_level(_code.code_value - 1);
		return;
	}
	/* 0..9: beginner levels 1..10, 10..18: expert levels 1..9 */
	for (int i = 0; i <= 0x12; ++i) {
		if (random_get_number3(i) == _code.code_value) {
			code_screen_set_level(i);
			return;
		}
	}
	_code.wrong_codes[0] = _code.wrong_codes[1];
	_code.wrong_codes[1] = _code.wrong_codes[2];
	_code.wrong_codes[2] = _code.code_value;
	_code.state = 1;
}

/* original: 1020:96d5 */
static void do_scrolling_text_screen(void (*update)()) {
	play_music(1); /* CODE.TRK */
	if (!g_res.motif || !g_res.allfonts) {
		return;
	}
	vram_clear();
	for (int y = 0; y < 200; ++y) {
		for (int x = 0; x < VRAM_PITCH; ++x) {
			uint8_t planes[4];
			for (int b = 0; b < 4; ++b) {
				planes[b] = g_res.motif[b * 8000 + y * VRAM_PITCH + x];
			}
			vram_write_planes(y * VRAM_PITCH + x, 0xF, planes);
		}
	}
	code_screen_init_font();
	_code.x = _code.y = _code.prev_x = _code.prev_y = 0;
	_code.start = 0;
	_code.exit = _code.cancelled = false;
	_code.wobble = 2;
	_code.state = 0;
	_code.code_len = 0;
	g_sys.input.hex = 0;
	set_dac_palette(code_palette_data, 16);
	bool first_frame = true;
	while (!_code.exit && !g_sys.input.quit) {
		_code.prev_start = _code.start;
		_code.start = (VRAM_PITCH * _code.y + (_code.x >> 3)) & VRAM_MASK;
		if (first_frame) { /* the display is enabled with the first pel panning write */
			memset(_vram_screen, 0, sizeof(_vram_screen));
			set_screen_bitmap(_vram_screen, 320, 200);
			present_screen();
		} else {
			vram_present(_code.start, _code.x & 7);
		}
		first_frame = false;
		wait_vsync(1);
		if (g_sys.input.escape) { /* port: Escape cancels */
			g_sys.input.escape = false;
			_code.exit = _code.cancelled = true;
			code_screen_reset();
			break;
		}
		update();
		/* scrolled one byte: copy the column entering the screen */
		if (((_code.prev_x ^ _code.x) & 8) != 0) {
			int src = _code.start + 0x27;
			for (int y = 0; y < 200; ++y, src += VRAM_PITCH) {
				vram_copy(src - VRAM_PITCH, src);
			}
		}
		/* scrolled vertically: copy the lines entering the screen */
		int dy = (int16_t)(_code.y - _code.prev_y);
		if (dy != 0) {
			int src, dst;
			if (dy > 0) {
				src = _code.start - 1;
				dst = src + 0x1F18;
			} else {
				dy = -dy;
				dst = _code.start - 1 - VRAM_PITCH * dy;
				src = dst + 0x1F18;
			}
			for (int i = 0; i < (VRAM_PITCH + 1) * dy; ++i) {
				vram_copy(dst + i, src + i);
			}
		}
	}
	fade_out_dac();
	set_screen_bitmap(0, 0, 0);
}

static bool do_difficulty_screen() {
	do_scrolling_text_screen(difficulty_screen_update);
	return !_code.cancelled;
}

static bool do_code_screen() {
	const uint8_t level_num = g_vars.level_num;
	g_vars.level_num = 0xFF;
	do_scrolling_text_screen(code_screen_update);
	if (g_vars.level_num == 0xFF) { /* cancelled */
		g_vars.level_num = level_num;
		return false;
	}
	return true;
}

/* original: 1020:9520, MAP.SQZ (640x200) scrolled from the right with the position of the next level */

/* original: DS:b0e8 */
static const uint8_t map_palette_data[16 * 3] = {
	0x00,0x00,0x00,0x38,0x28,0x20,0x28,0x18,0x10,0x20,0x10,0x08,0x10,0x28,0x38,0x28,
	0x00,0x08,0x00,0x00,0x00,0x38,0x30,0x08,0x00,0x14,0x00,0x00,0x20,0x00,0x08,0x30,
	0x08,0x34,0x20,0x14,0x14,0x18,0x1C,0x1C,0x20,0x24,0x28,0x28,0x2C,0x38,0x38,0x38
};

/* original: DS:b148 */
static const uint16_t map_levels_pos_tbl[10 * 2] = {
	5, 85, 81, 95, 120, 127, 152, 147, 233, 138, 329, 113, 425, 106, 532, 178, 606, 108, 606, 80
};

#define MAP_W 640
#define MAP_MARKER_SPR 457 /* original: DS:62da, DS:7522 */

/* draws a sprite of SPRITES.SQZ (4 planes, color 0 is transparent) in a 8 bit buffer */
static void draw_sprite_to_buffer(int num, uint8_t *dst, int dst_w, int dst_h, int x_pos, int y_pos) {
	if (!g_res.sprites || g_res.dos_demo) {
		return;
	}
	int offset = 0;
	for (int i = 0; i < num; ++i) {
		offset += (spr_size_tbl[i * 2] >> 3) * spr_size_tbl[i * 2 + 1] * 4;
	}
	const int w = spr_size_tbl[num * 2];
	const int h = spr_size_tbl[num * 2 + 1];
	const uint8_t *src = g_res.sprites + offset;
	const int plane_size = h * w / 8;
	for (int y = 0; y < h; ++y) {
		for (int x = 0; x < w; ++x) {
			uint8_t color = 0;
			for (int b = 0; b < 4; ++b) {
				if (src[b * plane_size + y * (w / 8) + (x >> 3)] & (0x80 >> (x & 7))) {
					color |= 1 << b;
				}
			}
			const int dx = x_pos + x;
			const int dy = y_pos + y;
			if (color != 0 && dx >= 0 && dx < dst_w && dy >= 0 && dy < dst_h) {
				dst[dy * dst_w + dx] = color;
			}
		}
	}
}

static void do_map_screen() {
	play_music(2); /* CARTE.TRK */
	if (!g_res.maps || g_vars.level_num >= 10) {
		return;
	}
	static uint8_t map[MAP_W * 200];
	/* 4 planes of 80 bytes per line */
	for (int y = 0; y < 200; ++y) {
		for (int x = 0; x < MAP_W; ++x) {
			uint8_t color = 0;
			for (int b = 0; b < 4; ++b) {
				if (g_res.maps[b * 16000 + y * 80 + (x >> 3)] & (0x80 >> (x & 7))) {
					color |= 1 << b;
				}
			}
			map[y * MAP_W + x] = color;
		}
	}
	/* the marker is drawn at a byte boundary, 32 lines above the table position */
	draw_sprite_to_buffer(MAP_MARKER_SPR, map, MAP_W, 200, map_levels_pos_tbl[g_vars.level_num * 2] & ~7, map_levels_pos_tbl[g_vars.level_num * 2 + 1] - 32);
	vram_clear(); /* video mode set */
	set_dac_palette(map_palette_data, 16);
	uint16_t x = 8;
	bool skip = false;
	while (!g_sys.input.quit) {
		const int start = (x >> 3) & VRAM_MASK;
		update_input();
		vram_present(start, x & 7);
		wait_vsync(1);
		const uint16_t prev_x = x++;
		if ((prev_x & 7) == 0) {
			/* copy the map column at the left of the screen start into the 40 bytes wide video memory */
			const int column = (prev_x >> 3) - 1;
			for (int y = 0; y < 200; ++y) {
				memcpy(_vram + ((column + y * VRAM_PITCH) & VRAM_MASK) * 8, map + y * MAP_W + column * 8, 8);
			}
		}
		if (g_vars.input.key_space || g_sys.input.escape) {
			skip = true;
			break;
		}
		if (x >= MAP_W) {
			break;
		}
	}
	if (!skip) { /* hold for 70 frames */
		for (int i = 0; i < 70 && !g_sys.input.quit; ++i) {
			wait_vsync(1);
			update_input();
			if (g_vars.input.key_space || g_sys.input.escape) {
				break;
			}
		}
	}
	if (!_demo.playback) {
		g_sys.input.escape = false;
	}
	fade_out_dac();
	set_screen_bitmap(0, 0, 0);
	g_sys.input.space = false;
}

/*
 * Port additions to the title menu: 3-LEVEL SELECT and 4-SETTINGS.
 *
 * The texts use the game's own 16x11 glyphs: the letters are the sprites 241..266 (the font of
 * "LEVEL COMPLETED"), the digits are in ALLFONTS.SQZ at 0x1C70 (the font of the level tally).
 * Both are 4 planes of 2 bytes x 11 lines; colour 6 is the outline, 13/2 the edge, 15/7 the fill.
 */

#define GLYPH_W 16
#define GLYPH_H 11
#define GLYPH_SIZE (2 * GLYPH_H * 4)

struct text_style_t {
	uint8_t outline, edge, fill;
};

/* MENU.SQZ (256 colours): the colours of the menu words and of the digits */
static const struct text_style_t _menu_words = { 0, 56, 7 };
static const struct text_style_t _menu_digits = { 0, 47, 33 };
/* MENU2.SQZ (16 colours, the game palette) */
static const struct text_style_t _menu2_yellow = { 6, 3, 7 };
static const struct text_style_t _menu2_white = { 6, 13, 15 };

static const uint8_t *glyph_data(char c) {
	if (c >= '0' && c <= '9') {
		const int offset = 0x1C70 + (c - '0') * GLYPH_SIZE;
		return (g_res.allfonts && offset + GLYPH_SIZE <= g_res.allfontslen) ? g_res.allfonts + offset : 0;
	}
	if (c >= 'A' && c <= 'Z' && g_res.sprites) {
		static int letters_offset = -1;
		if (letters_offset < 0) { /* same size computation as video_load_sprites */
			int offset = 0;
			for (int i = 0; i < 241; ++i) {
				uint8_t value = spr_size_tbl[i * 2];
				value = (value >> 3) | ((value & 7) << 5);
				if ((value & 0xE0) != 0) {
					value &= ~0xE0;
					++value;
				}
				offset += spr_size_tbl[i * 2 + 1] * value * 4;
			}
			letters_offset = offset;
		}
		return g_res.sprites + letters_offset + (c - 'A') * GLYPH_SIZE;
	}
	return 0;
}

static void draw_glyph(uint8_t *dst, int x0, int y0, char c, const struct text_style_t *style) {
	if (c == '-') { /* no dash glyph: a bar like the one of the menu picture */
		for (int y = 3; y <= 7; ++y) {
			for (int x = 2; x <= 13; ++x) {
				uint8_t color = style->fill;
				if (y == 3 || y == 7 || x == 2 || x == 13) {
					color = style->outline;
				} else if (y == 6 || x == 12) {
					color = style->edge;
				}
				dst[(y0 + y) * 320 + x0 + x] = color;
			}
		}
		return;
	}
	const uint8_t *src = glyph_data(c);
	if (!src) {
		return;
	}
	for (int y = 0; y < GLYPH_H; ++y) {
		for (int x = 0; x < GLYPH_W; ++x) {
			const int offset = y * 2 + (x >> 3);
			const uint8_t mask = 0x80 >> (x & 7);
			int color = 0;
			for (int b = 0; b < 4; ++b) {
				if (src[b * 2 * GLYPH_H + offset] & mask) {
					color |= 1 << b;
				}
			}
			if (color == 0) {
				continue;
			}
			uint8_t out = color;
			if (color == 6) {
				out = style->outline;
			} else if (color == 13 || color == 2) {
				out = style->edge;
			} else if (color == 15 || color == 7) {
				out = style->fill;
			}
			const int dx = x0 + x, dy = y0 + y;
			if (dx >= 0 && dx < 320 && dy >= 0 && dy < 200) {
				dst[dy * 320 + dx] = out;
			}
		}
	}
}

/* digits and letters can have their own style, like the menu picture */
static void draw_text(uint8_t *dst, int x, int y, const char *s, const struct text_style_t *words, const struct text_style_t *digits) {
	for (; *s; ++s, x += GLYPH_W) {
		if (*s != ' ') {
			draw_glyph(dst, x, y, *s, (*s >= '0' && *s <= '9') ? digits : words);
		}
	}
}

static void draw_text_centered(uint8_t *dst, int y, const char *s, const struct text_style_t *style) {
	draw_text(dst, (320 - (int)strlen(s) * GLYPH_W) / 2, y, s, style, style);
}

/* the two new lines, below the two of the picture (1020:8e45 draws nothing, they are in MENU.SQZ) */
static void menu_draw_extra_lines(uint8_t *bitmap) {
	draw_text(bitmap, 50, 155, "3-LEVEL SELECT", &_menu_words, &_menu_digits);
	draw_text(bitmap, 50, 170, "4-SETTINGS", &_menu_words, &_menu_digits);
	/* the digits of the picture are white with the dash in the word colours */
	draw_glyph(bitmap, 50, 155, '3', &_menu_digits);
	draw_glyph(bitmap, 50, 170, '4', &_menu_digits);
}

/* --- settings, saved in the preferences directory --- */

static struct {
	bool loaded;
	bool hd;
	bool immortal;
	uint32_t base_cheats; /* the command line cheats */
} _settings;

#define IMMORTAL_CHEATS (CHEATS_NO_HIT | CHEATS_UNLIMITED_LIFES | CHEATS_UNLIMITED_ENERGY)

static void settings_apply() {
	g_options.cheats = _settings.base_cheats | (_settings.immortal ? IMMORTAL_CHEATS : 0);
	if (g_sys.set_hd_mode) {
		g_sys.set_hd_mode(_settings.hd);
	}
}

static FILE *settings_open(const char *mode) {
	if (!g_sys.get_pref_path || !g_sys.get_pref_path()) {
		return 0;
	}
	char path[1024];
	snprintf(path, sizeof(path), "%ssettings.cfg", g_sys.get_pref_path());
	return fopen(path, mode);
}

static void settings_load() {
	_settings.base_cheats = g_options.cheats;
	_settings.hd = g_sys.get_hd_mode ? g_sys.get_hd_mode() : false;
	_settings.immortal = false;
	FILE *fp = settings_open("r");
	if (fp) {
		char line[64];
		while (fgets(line, sizeof(line), fp)) {
			int value;
			if (sscanf(line, "hd=%d", &value) == 1) {
				_settings.hd = value != 0;
			} else if (sscanf(line, "immortal=%d", &value) == 1) {
				_settings.immortal = value != 0;
			}
		}
		fclose(fp);
		settings_apply();
	}
	_settings.loaded = true;
}

static void settings_save() {
	FILE *fp = settings_open("w");
	if (fp) {
		fprintf(fp, "hd=%d\nimmortal=%d\n", _settings.hd ? 1 : 0, _settings.immortal ? 1 : 0);
		fclose(fp);
		if (g_sys.storage_changed) {
			g_sys.storage_changed();
		}
	}
}

/* --- the two screens, drawn over MENU2.SQZ (the title picture without the texts) --- */

static uint8_t _option_bitmap[320 * 200];
static uint8_t _option_background[320 * 200];
static uint8_t _option_palette[16 * 3];

static bool option_screen_open() {
	uint8_t *data = load_file("MENU2.SQZ");
	if (!data) {
		return false;
	}
	for (int y = 0; y < 200; ++y) { /* 4 planes of 320x200 */
		for (int x = 0; x < 320; ++x) {
			const int offset = y * 40 + (x >> 3);
			const uint8_t mask = 0x80 >> (x & 7);
			uint8_t color = 0;
			for (int b = 0; b < 4; ++b) {
				if (data[b * 8000 + offset] & mask) {
					color |= 1 << b;
				}
			}
			_option_background[y * 320 + x] = color;
		}
	}
	memcpy(_option_palette, data + 32000, sizeof(_option_palette));
	free(data);
	return true;
}

/* edge triggered keys of the option screens */
enum {
	OPT_KEY_UP = 1, OPT_KEY_DOWN = 2, OPT_KEY_LEFT = 4, OPT_KEY_RIGHT = 8, OPT_KEY_FIRE = 16, OPT_KEY_BACK = 32
};

static int option_screen_wait_key() {
	static int prev;
	while (!g_sys.input.quit) {
		g_sys.process_events();
		int keys = 0;
		if (g_sys.input.direction & INPUT_DIRECTION_UP) keys |= OPT_KEY_UP;
		if (g_sys.input.direction & INPUT_DIRECTION_DOWN) keys |= OPT_KEY_DOWN;
		if (g_sys.input.direction & INPUT_DIRECTION_LEFT) keys |= OPT_KEY_LEFT;
		if (g_sys.input.direction & INPUT_DIRECTION_RIGHT) keys |= OPT_KEY_RIGHT;
		if (g_sys.input.space || g_sys.input.jump) keys |= OPT_KEY_FIRE;
		if (g_sys.input.escape) {
			g_sys.input.escape = false;
			keys |= OPT_KEY_BACK;
		}
		const int pressed = keys & ~prev;
		prev = keys & ~OPT_KEY_BACK;
		if (pressed) {
			return pressed;
		}
		g_sys.sleep(10);
	}
	return OPT_KEY_BACK;
}

static void option_screen_present(bool fade_in) {
	set_screen_bitmap(_option_bitmap, 320, 200);
	if (fade_in) {
		uint8_t palette[256 * 3];
		memset(palette, 0, sizeof(palette));
		memcpy(palette, _option_palette, sizeof(_option_palette));
		fade_in_dac(palette, 16);
	} else {
		present_screen();
	}
}

static void option_screen_close() {
	fade_out_dac();
	set_screen_bitmap(0, 0, 0);
	g_sys.input.space = g_sys.input.jump = false;
}

#define LEVEL_SELECT_COUNT 16

static void level_select_name(int num, char *buf, int size) {
	if (num < 10) {
		snprintf(buf, size, "LEVEL %d", num + 1);
	} else {
		snprintf(buf, size, "SECRET %d", num - 9);
	}
}

/* returns the selected level (0..15) or -1 */
static int do_level_select_screen() {
	if (!option_screen_open()) {
		return -1;
	}
	int num = 0;
	bool first = true;
	for (;;) {
		memcpy(_option_bitmap, _option_background, sizeof(_option_bitmap));
		draw_text_centered(_option_bitmap, 104, "LEVEL SELECT", &_menu2_yellow);
		char name[16];
		level_select_name(num, name, sizeof(name));
		char line[32];
		snprintf(line, sizeof(line), "- %-8s -", name);
		draw_text_centered(_option_bitmap, 134, line, &_menu2_white);
		option_screen_present(first);
		first = false;
		const int keys = option_screen_wait_key();
		if (keys & OPT_KEY_BACK) {
			num = -1;
			break;
		}
		if (keys & OPT_KEY_FIRE) {
			break;
		}
		if (keys & (OPT_KEY_LEFT | OPT_KEY_UP)) {
			num = (num + LEVEL_SELECT_COUNT - 1) % LEVEL_SELECT_COUNT;
		} else if (keys & (OPT_KEY_RIGHT | OPT_KEY_DOWN)) {
			num = (num + 1) % LEVEL_SELECT_COUNT;
		}
	}
	option_screen_close();
	return num;
}

static void do_settings_screen() {
	if (!option_screen_open()) {
		return;
	}
	int row = 0;
	bool first = true;
	for (;;) {
		memcpy(_option_bitmap, _option_background, sizeof(_option_bitmap));
		draw_text_centered(_option_bitmap, 104, "SETTINGS", &_menu2_yellow);
		char line[32];
		snprintf(line, sizeof(line), "HD MODE   %s", !g_sys.set_hd_mode ? " - " : (_settings.hd ? "ON " : "OFF"));
		draw_text_centered(_option_bitmap, 130, line, row == 0 ? &_menu2_yellow : &_menu2_white);
		snprintf(line, sizeof(line), "IMMORTAL  %s", _settings.immortal ? "ON " : "OFF");
		draw_text_centered(_option_bitmap, 148, line, row == 1 ? &_menu2_yellow : &_menu2_white);
		option_screen_present(first);
		first = false;
		const int keys = option_screen_wait_key();
		if (keys & OPT_KEY_BACK) {
			break;
		}
		if (keys & (OPT_KEY_UP | OPT_KEY_DOWN)) {
			row ^= 1;
		} else if (keys & (OPT_KEY_FIRE | OPT_KEY_LEFT | OPT_KEY_RIGHT)) {
			if (row == 0) {
				if (g_sys.set_hd_mode) {
					_settings.hd = !_settings.hd;
				}
			} else {
				_settings.immortal = !_settings.immortal;
			}
			settings_apply();
			settings_save();
		}
	}
	option_screen_close();
}

enum {
	MENU_QUIT,
	MENU_START_GAME,
	MENU_DEMO
};

/* original: 1020:8e45 */
static int do_menu() {
	for (;;) {
		_demo.playback = false;
		_demo.recording = false;
		uint8_t *data = load_file("MENU.SQZ");
		if (!data) {
			return MENU_QUIT;
		}
		menu_draw_extra_lines(data + 768); /* port: 3-LEVEL SELECT, 4-SETTINGS */
		do_picture_fade_in(data, 0xA0);
		g_vars.starttime = g_sys.get_timestamp(); /* original: 1020:8e73, reset of the 18.2 Hz counter */
		int choice = 0;
		while (!g_sys.input.quit) {
			update_input();
			if (g_sys.input.escape) {
				g_sys.input.escape = false;
				g_sys.input.quit = true;
				break;
			}
			if (g_sys.input.digit1 || g_sys.input.space) {
				choice = 1;
				break;
			}
			if (g_sys.input.digit2 || g_vars.input.key_down) { /* key down: port */
				choice = 2;
				break;
			}
			if (g_sys.input.digit3) { /* port */
				g_sys.input.digit3 = false;
				choice = 4;
				break;
			}
			if (g_sys.input.digit4) { /* port */
				g_sys.input.digit4 = false;
				choice = 5;
				break;
			}
			g_sys.sleep(10);
			if (!g_res.dos_demo && timer_get_counter() >= 0x10E) { /* 270 ticks = 14.8 seconds */
				choice = 3;
				break;
			}
		}
		set_screen_bitmap(0, 0, 0);
		free(data);
		if (g_sys.input.quit) {
			return MENU_QUIT;
		}
		g_sys.input.hex = 0;
		if (choice == 3) {
			fade_out_dac();
			do_menu2();
			if (g_sys.input.quit) {
				return MENU_QUIT;
			}
			demo_start_playback();
			return MENU_DEMO;
		}
		if (choice == 5) {
			fade_out_dac();
			do_settings_screen();
			if (g_sys.input.quit) {
				return MENU_QUIT;
			}
			continue;
		}
		g_vars.level_num = 0;
		if (choice == 4) {
			fade_out_dac();
			const int num = do_level_select_screen();
			if (g_sys.input.quit) {
				return MENU_QUIT;
			}
			if (num < 0) {
				continue;
			}
			if (num == 8 || num == 9) { /* the castle levels are only played in expert mode */
				_mode_expert = true;
			} else if (!do_difficulty_screen()) {
				continue;
			}
			if (g_sys.input.quit) {
				return MENU_QUIT;
			}
			g_vars.level_num = num;
		} else if (choice == 1) {
			if (!do_difficulty_screen()) {
				continue;
			}
			if (g_sys.input.quit) {
				return MENU_QUIT;
			}
			g_vars.level_num = g_options.start_level; /* 0 unless the port option is used */
		} else {
			if (!do_code_screen()) {
				/* original: 1020:8ef8, code entry cancelled, show the menu again (CODE.TRK keeps playing) */
				continue;
			}
		}
		g_vars.beginner_flag = !_mode_expert; /* original: 1020:8f12 */
		g_vars.score = 0;
		g_vars.score_extra_life = 0;
		demo_start_recording(_mode_expert);
		return MENU_START_GAME;
	}
}

/*
 * original: 1020:25f6, Ctrl+Alt+E at the game over (only if the DOS date is 1994 or later).
 * The "photos" are hidden in LEVELH.SQZ (bit planes 0 and 1) and LEVELI.SQZ (bit planes 2 and 3):
 * a 640x415 picture shown in VGA mode 12h (640x480, 16 colours) with a grey ramp palette
 * (DAC colour i = 4*i), until fire or F4 is pressed (1020:0bbe).
 * The port has a 320x200 screen with the same 4:3 shape: each screen pixel is the area average
 * of the 2x2.4 mode 12h pixels it covers, shown with a 61 level grey palette.
 * Also shown after THEEND.SQZ when the game is finished (1020:5034 -> 1020:505b).
 */
void do_photos_screen() {
	enum { SRC_W = 640, SRC_H = 480, PIC_H = 415, PLANE = SRC_W / 8 * PIC_H, DST_W = 320, DST_H = 200 };
	uint8_t *planes[2];
	for (int i = 0; i < 2; ++i) {
		planes[i] = load_file(i == 0 ? "LEVELH.SQZ" : "LEVELI.SQZ");
		if (!planes[i] || g_uncompressed_size < 2 * PLANE) {
			free(planes[0]);
			free(planes[1]);
			return;
		}
	}
	/* port: Ctrl may also be the fire key, wait until the combination is released */
	while (!g_sys.input.quit && (g_sys.input.ctrl || g_sys.input.alt || g_sys.input.key_e || g_sys.input.space)) {
		g_sys.process_events();
		g_sys.sleep(10);
	}
	uint8_t palette[64 * 3];
	for (int i = 0; i < 64; ++i) {
		palette[i * 3] = palette[i * 3 + 1] = palette[i * 3 + 2] = i;
	}
	for (int y = 0; y < DST_H; ++y) {
		/* source rows [y*2.4, (y+1)*2.4), in tenths */
		const int y0 = y * 24, y1 = (y + 1) * 24;
		for (int x = 0; x < DST_W; ++x) {
			int sum = 0;
			for (int sy = y0 / 10; sy * 10 < y1; ++sy) {
				const int w = MIN(y1, (sy + 1) * 10) - MAX(y0, sy * 10); /* row weight in tenths */
				if (sy >= PIC_H) {
					break;
				}
				for (int sx = x * 2; sx < x * 2 + 2; ++sx) {
					const int offset = sy * (SRC_W / 8) + (sx >> 3);
					const int bit = 7 - (sx & 7);
					int color = 0;
					color |= ((planes[0][offset] >> bit) & 1);
					color |= ((planes[0][PLANE + offset] >> bit) & 1) << 1;
					color |= ((planes[1][offset] >> bit) & 1) << 2;
					color |= ((planes[1][PLANE + offset] >> bit) & 1) << 3;
					sum += color * w;
				}
			}
			/* average over 2 x 24 tenths, DAC level = 4 * colour */
			g_res.vga[y * DST_W + x] = (sum * 4 + 24) / 48;
		}
	}
	free(planes[0]);
	free(planes[1]);
	set_dac_palette(palette, 64);
	set_screen_bitmap(g_res.vga, DST_W, DST_H);
	present_screen();
	/* original: 1020:0bbe, wait for fire (or F4) pressed then released */
	while (!g_sys.input.quit && !g_sys.input.space && !g_sys.input.jump && !g_sys.input.escape) {
		g_sys.process_events();
		g_sys.sleep(10);
	}
	while (!g_sys.input.quit && (g_sys.input.space || g_sys.input.jump)) {
		g_sys.process_events();
		g_sys.sleep(10);
	}
	g_sys.input.escape = false;
	video_clear();
	set_screen_bitmap(0, 0, 0);
}

/* original: 1020:247b / 1020:25c7, Ctrl+Alt+key with no other key down (fire/jump may be
 * mapped on Ctrl/Alt by the port, so only the directions are checked) */
static bool ctrl_alt_pressed(bool key) {
	return g_sys.input.ctrl && g_sys.input.alt && key && g_sys.input.direction == 0;
}

void input_check_ctrl_alt_e() {
	if (ctrl_alt_pressed(g_sys.input.key_e)) {
		do_photos_screen();
	}
}

void input_check_ctrl_alt_w() {
	if (ctrl_alt_pressed(g_sys.input.key_w)) {
		g_sys.input.key_w = false;
		do_credits();
		/* original: 1020:24d0, closes after 360 ticks of the 18.2 Hz counter (19.8 s) or a key */
		const uint32_t start = g_sys.get_timestamp();
		/* port: Ctrl/Alt may also be fire/jump, wait until the combination is released */
		while (!g_sys.input.quit && (g_sys.input.ctrl || g_sys.input.alt || g_sys.input.key_w || g_sys.input.space || g_sys.input.jump)) {
			g_sys.process_events();
			g_sys.sleep(10);
		}
		while (!g_sys.input.quit && g_sys.get_timestamp() - start < 360 * 65536ULL * 1000 / 1193182) {
			g_sys.process_events();
			if (g_sys.input.space || g_sys.input.escape || g_sys.input.hex || g_sys.input.direction || g_sys.input.jump) {
				break;
			}
			g_sys.sleep(10);
		}
		while (!g_sys.input.quit && (g_sys.input.space || g_sys.input.direction || g_sys.input.jump)) {
			g_sys.process_events();
			g_sys.sleep(10);
		}
		g_sys.input.escape = false;
		g_sys.input.hex = 0;
		level_redraw_screen();
	}
}

/* original: 1020:5034 */
void do_theend_screen() {
	_game_over = true;
	uint8_t *data = load_file("THEEND.SQZ");
	if (data) {
		do_picture_fade_in(data, 16);
		wait_key();
		fade_out_dac();
		set_screen_bitmap(0, 0, 0);
		free(data);
	}
	time_t now;
	time(&now);
	struct tm *t = localtime(&now);
	if (t->tm_year + 1900 < 1994) {
		return;
	}
	do_photos_screen();
}

uint32_t timer_get_counter() {
	const uint32_t current = g_sys.get_timestamp();
	/* original: DS:27f0, incremented every 4th tick of the 72.8 Hz timer (1020:17c0), 18.2 Hz */
	return (uint32_t)(((uint64_t)(current - g_vars.starttime) * 1193182 / 0x10000) / 1000);
}

void random_reset() {
	g_vars.random.a = 5;
	g_vars.random.b = 34;
	g_vars.random.c = 134;
	g_vars.random.d = 58765;
}

uint8_t random_get_number() {
	g_vars.random.d += g_vars.random.a;
	g_vars.random.a += 3 + (g_vars.random.d >> 8);

	g_vars.random.b += g_vars.random.c;
	g_vars.random.b *= 2;
	g_vars.random.b += g_vars.random.a;

	g_vars.random.c ^= g_vars.random.a;
	g_vars.random.c ^= g_vars.random.b;

	return g_vars.random.b;
}

static uint16_t ror16(uint16_t x, int c) {
	return (x >> c) | (x << (16 - c));
}

uint16_t random_get_number2() {
	const uint16_t x = g_vars.random.e + 0x9248;
	g_vars.random.e = ror16(x, 3);
	return g_vars.random.e;
}

static uint16_t rol16(uint16_t x, int c) {
	return (x << c) | (x >> (16 - c));
}

/* original code returns a machine specific value, based on BIOS and CPU */
uint16_t random_get_number3(uint16_t x) {
	x ^= 0x55a3;
	x *= 0xb297; /* to match dosbox */
	return rol16(x, 3);
}

static void game_run() {
	video_init();
	video_convert_tiles(g_res.uniondat, g_res.unionlen);
	g_vars.level_num = g_options.start_level;
	settings_load(); /* port: HD mode and immortal, from the settings screen */
	demo_init_buffer(); /* original: 1020:00c2, KEYB.SQZ */
	/* the first game starts as expert when the menu is skipped with the start level option */
	g_vars.beginner_flag = false;
	do_programmed_in_1992_screen();
	uint8_t *present = 0;
	if (!g_sys.input.space && !g_sys.input.quit) {
		do_titus_screen();
		play_music(3);
		present = do_present_screen();
	}
	g_sys.render_set_sprites_clipping_rect(0, 0, TILEMAP_SCREEN_W, TILEMAP_SCREEN_H);
	g_vars.random.e = 0x1234;
	g_vars.starttime = g_sys.get_timestamp();
	while (!g_sys.input.quit) {
		/* original: 1020:012f */
		if (present) {
			fade_out_dac();
		} else { /* the previous screen is already faded out */
			memset(_dac, 0, sizeof(_dac));
		}
		set_screen_bitmap(0, 0, 0);
		free(present);
		present = 0;
		g_vars.player_lifes = 2;
		g_vars.player_bonus_letters_mask = 0;
		g_vars.player_club_power = 20;
		g_vars.player_club_type = 0;
		if (g_res.dos_demo) {
			do_demo_screen();
		}
		play_music(3);
		const int choice = do_menu();
		if (choice == MENU_QUIT || g_sys.input.quit) {
			break;
		}
		_game_over = false;
		uint8_t level_num;
		do {
			level_num = g_vars.level_num;
			/* original: 1020:0163 */
			if (g_vars.level_num >= 8 && g_vars.level_num < 10 && g_vars.beginner_flag) {
				do_castle_screen();
				break;
			}
			/* original: 1020:019e */
			if (!g_res.dos_demo && g_vars.level_num < 10) {
				do_map_screen();
				if (_demo.playback && _demo.end) {
					break;
				}
			}
			do_level();
			print_debug(DBG_GAME, "previous level %d current %d", level_num, g_vars.level_num);
			if (_demo.playback) { /* original: 1020:4c69, the demo ends with the level */
				break;
			}
		} while (!g_res.dos_demo && !_game_over && g_vars.level_num != level_num && !g_sys.input.quit);
		if (_demo.playback) {
			_demo.playback = false;
			g_sys.input.escape = false;
			g_vars.level_num = 0;
			g_vars.score = 0;
			g_vars.score_extra_life = 0;
		}
	}
	free(present);
}

EXPORT_SYMBOL struct game_t game_p2 = {
	"Prehistorik 2",
	res_init,
	res_fini,
	sound_init,
	sound_fini,
	game_run
};
