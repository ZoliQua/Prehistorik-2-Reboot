/*
 * Level viewer and editor: the engine's own decoders, for the browser page in web/editor.
 * The page reads the player's game files (never bundled) and calls these functions.
 */

#include <emscripten.h>
#include <stdio.h>
#include <stdlib.h>
#include "intern.h"
#include "sys.h"
#include "p2/unpack.h"

extern const uint8_t *palettes_tbl[];
extern const uint8_t light_palette_data[];
extern const uint8_t spr_size_tbl[];
extern const uint8_t spr_offs_tbl[];

struct options_t g_options;
static void ed_print_log(FILE *fp, const char *s) {
	fprintf(fp, "%s\n", s);
}
struct sys_t g_sys = { .print_log = ed_print_log }; /* util.c logs through it */

static int _size;

/* unpacks a .SQZ file of the virtual file system, returns the buffer (free it with ed_free) */
EMSCRIPTEN_KEEPALIVE uint8_t *ed_unpack(const char *path) {
	FILE *fp = fopen(path, "rb");
	if (!fp) {
		_size = 0;
		return 0;
	}
	uint8_t *p = unpack(fp, &_size);
	fclose(fp);
	return p;
}

EMSCRIPTEN_KEEPALIVE int ed_size() {
	return _size;
}

EMSCRIPTEN_KEEPALIVE void ed_free(void *p) {
	free(p);
}

/* the 16 colours of a level (6 bit VGA components), or the light on/off palette */
EMSCRIPTEN_KEEPALIVE const uint8_t *ed_palette(int level, int light) {
	if (light) {
		return light_palette_data;
	}
	return (level >= 0 && level < 16) ? palettes_tbl[level] : palettes_tbl[0];
}

EMSCRIPTEN_KEEPALIVE const uint8_t *ed_sprite_sizes() {
	return spr_size_tbl;
}

/* the x offset of the sprites' anchor (p2/level.c: level_draw_objects) */
EMSCRIPTEN_KEEPALIVE const uint8_t *ed_sprite_offsets() {
	return spr_offs_tbl;
}

/* the monsters' animations per movement type (p2/level.c: level_update_objects_monsters) */
extern const uint8_t monster_anim_tbl[];

EMSCRIPTEN_KEEPALIVE const uint8_t *ed_monster_anim() {
	return monster_anim_tbl;
}

EMSCRIPTEN_KEEPALIVE int ed_monster_anim_size() {
	return 1100;
}
