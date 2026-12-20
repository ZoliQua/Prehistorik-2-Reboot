/* Browser entry point: Prehistorik 2 only (the bb/ja engines are not linked). */

#include <emscripten.h>
#include "sys.h"
#include "mixer.h"
#include "util.h"

struct options_t g_options;

extern struct game_t game_p2;

static int arg_int(const char *arg, const char *name, int *out) {
	const size_t len = strlen(name);
	if (strncmp(arg, name, len) == 0 && arg[len] == '=') {
		*out = atoi(arg + len + 1);
		return 1;
	}
	return 0;
}

int main(int argc, char *argv[]) {
	const char *data_path = "/data";
	int screen_w = 320;
	int screen_h = 200;
	g_options.start_xpos16 = -1;
	g_options.start_ypos16 = -1;
	g_options.amiga_copper_bars = true;
	g_options.amiga_colors = true;
	for (int i = 1; i < argc; ++i) {
		int v;
		if (arg_int(argv[i], "--level", &v)) {
			g_options.start_level = v;
		} else if (arg_int(argv[i], "--cheats", &v)) {
			g_options.cheats = v;
		} else if (arg_int(argv[i], "--debug", &v)) {
			g_debug_mask = v;
		} else if (arg_int(argv[i], "--width", &v)) {
			screen_w = v;
		} else if (strcmp(argv[i], "--dosscroll") == 0) {
			g_options.dos_scrolling = true;
		} else if (strcmp(argv[i], "--hybrid") == 0) {
			g_options.hybrid_color = true;
		} else if (strcmp(argv[i], "--jumpbutton") == 0) {
			g_options.jump_button = true;
		}
	}
	/* widescreen: width aligned to the 16 pixel tiles, never below the original */
	screen_w = (screen_w + 15) & ~15;
	if (screen_w < 320) screen_w = 320;
	if (screen_w > 512) screen_w = 512;
	g_options.screen_w = screen_w;
	g_options.screen_h = screen_h;

	FILE *fp = fopen_nocase(data_path, "MOTIF.SQZ");
	if (!fp) {
		EM_ASM({ if (Module.onMissingData) Module.onMissingData(); });
		return 1;
	}
	fclose(fp);

	g_sys.init();
	g_sys.set_screen_size(GAME_SCREEN_W, GAME_SCREEN_H, game_p2.name, 1, 0, false);
	game_p2.res_init(data_path, GAME_SCREEN_W * GAME_SCREEN_H);
	game_p2.snd_init();
	g_mix.init();
	game_p2.run();
	g_mix.fini();
	game_p2.snd_fini();
	game_p2.res_fini();
	g_sys.fini();
	EM_ASM({ if (Module.onGameExit) Module.onGameExit(); });
	return 0;
}
