/* shared by game.c and menu_ext.c */
#include <stdio.h>
#include <string.h>
#include "game.h"
#include "resource.h"
#include "sys.h"
#include "util.h"
#include "menu_ext.h"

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
void menu_draw_extra_lines(uint8_t *bitmap) {
	draw_text(bitmap, 50, 155, "3-LEVEL SELECT", &_menu_words, &_menu_digits);
	draw_text(bitmap, 50, 170, "4-SETTINGS", &_menu_words, &_menu_digits);
	/* the digits of the picture are white with the dash in the word colours */
	draw_glyph(bitmap, 50, 155, '3', &_menu_digits);
	draw_glyph(bitmap, 50, 170, '4', &_menu_digits);
}

/* --- settings, saved in the preferences directory --- */

static struct {
	bool loaded;
	int hd;          /* enum sys_hd_mode_e */
	bool immortal;
	bool fullscreen;
	int width;       /* desktop: used at the next start */
	uint32_t base_cheats; /* the command line cheats */
} _settings;

#define IMMORTAL_CHEATS (CHEATS_NO_HIT | CHEATS_UNLIMITED_LIFES | CHEATS_UNLIMITED_ENERGY)

static int hd_modes() {
	return g_sys.get_hd_modes ? g_sys.get_hd_modes() : (g_sys.set_hd_mode ? 3 : 1);
}

static void settings_apply() {
	g_options.cheats = _settings.base_cheats | (_settings.immortal ? IMMORTAL_CHEATS : 0);
	if (g_sys.set_hd_mode) {
		g_sys.set_hd_mode(_settings.hd);
	}
	if (g_sys.set_fullscreen && g_sys.get_fullscreen && g_sys.get_fullscreen() != _settings.fullscreen) {
		g_sys.set_fullscreen(_settings.fullscreen);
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

void settings_load() {
	_settings.base_cheats = g_options.cheats;
	_settings.hd = g_sys.get_hd_mode ? g_sys.get_hd_mode() : HD_MODE_OFF;
	_settings.fullscreen = g_sys.get_fullscreen ? g_sys.get_fullscreen() : false;
	_settings.immortal = false;
	_settings.width = GAME_SCREEN_W;
	FILE *fp = settings_open("r");
	if (fp) {
		char line[64];
		while (fgets(line, sizeof(line), fp)) {
			int value;
			if (sscanf(line, "hd=%d", &value) == 1) {
				_settings.hd = (value >= 0 && value < HD_MODE_COUNT && (hd_modes() & (1 << value))) ? value : HD_MODE_OFF;
			} else if (sscanf(line, "immortal=%d", &value) == 1) {
				_settings.immortal = value != 0;
			} else if (sscanf(line, "fullscreen=%d", &value) == 1) {
				_settings.fullscreen = value != 0;
			} else if (sscanf(line, "width=%d", &value) == 1 && (value == 320 || value == 400 || value == 432)) {
				_settings.width = value;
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
		fprintf(fp, "hd=%d\nimmortal=%d\nfullscreen=%d\n", _settings.hd, _settings.immortal ? 1 : 0, _settings.fullscreen ? 1 : 0);
		if (g_options.width_setting) {
			fprintf(fp, "width=%d\n", _settings.width);
		}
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

/* --- save game: written at the start of every level, restored by CONTINUE --- */

static struct {
	bool valid;
	int level_num, lifes, club_power, club_type, bonus_letters;
	uint32_t score, score_extra_life;
	bool beginner;
} _save;

static FILE *savegame_open(const char *mode) {
	if (!g_sys.get_pref_path || !g_sys.get_pref_path()) {
		return 0;
	}
	char path[1024];
	snprintf(path, sizeof(path), "%ssavegame.cfg", g_sys.get_pref_path());
	return fopen(path, mode);
}

static void savegame_read() {
	memset(&_save, 0, sizeof(_save));
	FILE *fp = savegame_open("r");
	if (!fp) {
		return;
	}
	char line[64];
	int fields = 0;
	while (fgets(line, sizeof(line), fp)) {
		unsigned value;
		if (sscanf(line, "level=%u", &value) == 1 && value < 16) { _save.level_num = value; fields |= 1; }
		else if (sscanf(line, "lifes=%u", &value) == 1) { _save.lifes = value; fields |= 2; }
		else if (sscanf(line, "score=%u", &value) == 1) { _save.score = value; fields |= 4; }
		else if (sscanf(line, "score_extra_life=%u", &value) == 1) { _save.score_extra_life = value; }
		else if (sscanf(line, "club_power=%u", &value) == 1) { _save.club_power = value; }
		else if (sscanf(line, "club_type=%u", &value) == 1) { _save.club_type = value; }
		else if (sscanf(line, "bonus_letters=%u", &value) == 1) { _save.bonus_letters = value; }
		else if (sscanf(line, "beginner=%u", &value) == 1) { _save.beginner = value != 0; fields |= 8; }
	}
	fclose(fp);
	_save.valid = (fields == 15);
}

void savegame_write() {
	FILE *fp = savegame_open("w");
	if (!fp) {
		return;
	}
	fprintf(fp, "level=%d\nlifes=%d\nscore=%u\nscore_extra_life=%u\nclub_power=%d\nclub_type=%d\nbonus_letters=%d\nbeginner=%d\n",
		g_vars.level_num, g_vars.player_lifes, (unsigned)g_vars.score, (unsigned)g_vars.score_extra_life,
		g_vars.player_club_power, g_vars.player_club_type, g_vars.player_bonus_letters_mask, g_vars.beginner_flag ? 1 : 0);
	fclose(fp);
	if (g_sys.storage_changed) {
		g_sys.storage_changed();
	}
}

bool savegame_restore() {
	savegame_read();
	if (!_save.valid) {
		return false;
	}
	g_vars.level_num = _save.level_num;
	g_vars.player_lifes = _save.lifes;
	g_vars.score = _save.score;
	g_vars.score_extra_life = _save.score_extra_life;
	g_vars.player_club_power = _save.club_power;
	g_vars.player_club_type = _save.club_type;
	g_vars.player_bonus_letters_mask = _save.bonus_letters;
	g_vars.beginner_flag = _save.beginner;
	return true;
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
int do_level_select_screen() {
	if (!option_screen_open()) {
		return -1;
	}
	savegame_read();
	const int first_num = _save.valid ? -1 : 0; /* -1: CONTINUE */
	int num = first_num;
	bool first = true;
	for (;;) {
		memcpy(_option_bitmap, _option_background, sizeof(_option_bitmap));
		draw_text_centered(_option_bitmap, 104, "LEVEL SELECT", &_menu2_yellow);
		char name[16];
		char line[32];
		if (num < 0) {
			snprintf(line, sizeof(line), "- CONTINUE -");
			draw_text_centered(_option_bitmap, 134, line, &_menu2_yellow);
			level_select_name(_save.level_num, name, sizeof(name));
			draw_text_centered(_option_bitmap, 152, name, &_menu2_white);
		} else {
			level_select_name(num, name, sizeof(name));
			snprintf(line, sizeof(line), "- %-8s -", name);
			draw_text_centered(_option_bitmap, 134, line, &_menu2_white);
		}
		option_screen_present(first);
		first = false;
		const int keys = option_screen_wait_key();
		if (keys & OPT_KEY_BACK) {
			option_screen_close();
			return -1;
		}
		if (keys & OPT_KEY_FIRE) {
			break;
		}
		const int count = LEVEL_SELECT_COUNT - first_num;
		if (keys & (OPT_KEY_LEFT | OPT_KEY_UP)) {
			num = first_num + (num - first_num + count - 1) % count;
		} else if (keys & (OPT_KEY_RIGHT | OPT_KEY_DOWN)) {
			num = first_num + (num - first_num + 1) % count;
		}
	}
	option_screen_close();
	return (num == -1) ? LEVEL_SELECT_CONTINUE : num;
}

static const char *hd_mode_name(int mode) {
	static const char *names[] = { "OFF", "2X", "4X", "PACK" };
	return (mode >= 0 && mode < HD_MODE_COUNT) ? names[mode] : "OFF";
}

/* next available HD mode in the direction dir */
static int hd_mode_step(int mode, int dir) {
	const int modes = hd_modes();
	for (int i = 0; i < HD_MODE_COUNT; ++i) {
		mode = (mode + dir + HD_MODE_COUNT) % HD_MODE_COUNT;
		if (modes & (1 << mode)) {
			return mode;
		}
	}
	return HD_MODE_OFF;
}

enum {
	SETTING_HD,
	SETTING_IMMORTAL,
	SETTING_FULLSCREEN,
	SETTING_WIDTH,
	SETTING_CONTROLS,
	SETTING_EDITOR,
	SETTING_COUNT
};

/* the font has letters, digits and the dash: anything else becomes a space */
static void font_safe(char *s) {
	for (; *s; ++s) {
		if (!((*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '-')) {
			*s = ' ';
		}
	}
}

/* CONTROLS: one page per action (left/right), fire to set its key or controller button */
static void do_controls_screen() {
	const int count = g_sys.input_actions ? g_sys.input_actions() : 0;
	if (count <= 0) {
		return;
	}
	int num = 0; /* count: RESET */
	bool waiting = false;
	for (;;) {
		memcpy(_option_bitmap, _option_background, sizeof(_option_bitmap));
		draw_text_centered(_option_bitmap, 102, "CONTROLS", &_menu2_yellow);
		char line[32];
		if (num < count) {
			snprintf(line, sizeof(line), "- %s -", g_sys.input_action_name(num));
			draw_text_centered(_option_bitmap, 124, line, &_menu2_yellow);
			if (waiting) {
				draw_text_centered(_option_bitmap, 146, "PRESS A KEY", &_menu2_white);
				draw_text_centered(_option_bitmap, 162, "OR A BUTTON", &_menu2_white);
			} else {
				char key[16], pad[16];
				g_sys.input_binding_text(num, key, sizeof(key), pad, sizeof(pad));
				snprintf(line, sizeof(line), "KEY %.12s", key);
				font_safe(line);
				draw_text_centered(_option_bitmap, 146, line, &_menu2_white);
				snprintf(line, sizeof(line), "PAD %.12s", pad);
				font_safe(line);
				draw_text_centered(_option_bitmap, 162, line, &_menu2_white);
			}
		} else {
			draw_text_centered(_option_bitmap, 124, "- DEFAULTS -", &_menu2_yellow);
			draw_text_centered(_option_bitmap, 146, "FIRE TO RESET", &_menu2_white);
		}
		option_screen_present(false);
		if (waiting) {
			g_sys.input_capture(num);
			waiting = false;
			g_sys.input.space = g_sys.input.jump = false;
			g_sys.input.direction = 0;
			continue;
		}
		const int keys = option_screen_wait_key();
		if (keys & OPT_KEY_BACK) {
			break;
		}
		if (keys & OPT_KEY_FIRE) {
			if (num < count) {
				waiting = true;
			} else {
				g_sys.input_reset();
			}
		} else if (keys & (OPT_KEY_LEFT | OPT_KEY_UP)) {
			num = (num + count) % (count + 1);
		} else if (keys & (OPT_KEY_RIGHT | OPT_KEY_DOWN)) {
			num = (num + 1) % (count + 1);
		}
	}
	g_sys.input.escape = false;
}

void do_settings_screen() {
	if (!option_screen_open()) {
		return;
	}
	int row = 0;
	bool first = true;
	for (;;) {
		memcpy(_option_bitmap, _option_background, sizeof(_option_bitmap));
		const bool restart = g_options.width_setting && _settings.width != GAME_SCREEN_W;
		draw_text_centered(_option_bitmap, 100, restart ? "WIDTH AT RESTART" : "SETTINGS", &_menu2_yellow);
		for (int i = 0; i < SETTING_COUNT; ++i) {
			char line[32];
			switch (i) {
			case SETTING_HD:
				snprintf(line, sizeof(line), "HD MODE    %-4s", g_sys.set_hd_mode ? hd_mode_name(_settings.hd) : "-");
				break;
			case SETTING_IMMORTAL:
				snprintf(line, sizeof(line), "IMMORTAL   %-4s", _settings.immortal ? "ON" : "OFF");
				break;
			case SETTING_FULLSCREEN:
				snprintf(line, sizeof(line), "FULLSCREEN %-4s", !g_sys.set_fullscreen ? "-" : (_settings.fullscreen ? "ON" : "OFF"));
				break;
			case SETTING_WIDTH:
				if (g_options.width_setting) {
					snprintf(line, sizeof(line), "WIDTH      %-4d", _settings.width);
				} else {
					snprintf(line, sizeof(line), "WIDTH      %-4s", "-");
				}
				break;
			case SETTING_EDITOR:
				snprintf(line, sizeof(line), "EDITOR     %-4s", g_sys.open_editor ? "OPEN" : "-");
				break;
			case SETTING_CONTROLS:
				snprintf(line, sizeof(line), "CONTROLS   %-4s", (g_sys.input_actions && g_sys.input_actions() > 0) ? "SET" : "-");
				break;
			}
			draw_text_centered(_option_bitmap, 113 + i * 13, line, row == i ? &_menu2_yellow : &_menu2_white);
		}

		option_screen_present(first);
		first = false;
		const int keys = option_screen_wait_key();
		if (keys & OPT_KEY_BACK) {
			break;
		}
		if (keys & OPT_KEY_UP) {
			row = (row + SETTING_COUNT - 1) % SETTING_COUNT;
		} else if (keys & OPT_KEY_DOWN) {
			row = (row + 1) % SETTING_COUNT;
		} else if (keys & (OPT_KEY_FIRE | OPT_KEY_LEFT | OPT_KEY_RIGHT)) {
			const int dir = (keys & OPT_KEY_LEFT) ? -1 : 1;
			switch (row) {
			case SETTING_HD:
				if (g_sys.set_hd_mode) {
					_settings.hd = hd_mode_step(_settings.hd, dir);
				}
				break;
			case SETTING_IMMORTAL:
				_settings.immortal = !_settings.immortal;
				break;
			case SETTING_FULLSCREEN:
				if (g_sys.set_fullscreen) {
					_settings.fullscreen = !_settings.fullscreen;
				}
				break;
			case SETTING_WIDTH:
				if (g_options.width_setting) {
					static const int widths[] = { 320, 400, 432 };
					int i = 0;
					while (i < 3 && widths[i] != _settings.width) {
						++i;
					}
					_settings.width = widths[(i + (dir > 0 ? 1 : 2)) % 3];
				}
				break;
			case SETTING_EDITOR:
				if ((keys & OPT_KEY_FIRE) && g_sys.open_editor) {
					/* port: the level editor window; the game loads an edited level at its next start */
					g_sys.open_editor(g_options.data_path, g_vars.level_num);
					_settings.fullscreen = g_sys.get_fullscreen ? g_sys.get_fullscreen() : false;
				}
				break;
			case SETTING_CONTROLS:
				if (keys & OPT_KEY_FIRE) {
					do_controls_screen();
				}
				break;
			}
			settings_apply();
			settings_save();
		}
	}
	option_screen_close();
}
