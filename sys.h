
#ifndef SYS_H__
#define SYS_H__

#include "intern.h"

#define INPUT_DIRECTION_LEFT  (1 << 0)
#define INPUT_DIRECTION_RIGHT (1 << 1)
#define INPUT_DIRECTION_UP    (1 << 2)
#define INPUT_DIRECTION_DOWN  (1 << 3)

#define SYS_AUDIO_FREQ 22050

#define RENDER_SPR_GAME  0 /* player sprites */
#define RENDER_SPR_LEVEL 1 /* level sprites */
#define RENDER_SPR_FG    2 /* foreground tiles */
#define RENDER_SPR_COUNT 3

struct input_t {
	uint8_t direction;
	bool quit;
	bool escape;
	bool space;
	bool jump;
	bool digit1, digit2, digit3, digit4;
	char hex; /* last pressed 0-9A-F key, consumed by the game */
	bool look; /* second fire button: keypad 5 or joystick button 2 */
	bool f1, f2; /* p2: lose a life, quit to game over */
	bool ctrl, alt, key_w, key_e; /* p2: Ctrl+Alt+W credits, Ctrl+Alt+E photos */
};

typedef void (*sys_audio_cb)(void *, uint8_t *data, int len);

struct sys_rect_t {
	int x, y;
	int w, h;
};

enum sys_transition_e {
	TRANSITION_SQUARE,
	TRANSITION_CURTAIN
};

enum sys_hd_mode_e {
	HD_MODE_OFF,   /* original pixels */
	HD_MODE_XBR2,  /* xBR 2x */
	HD_MODE_XBR4,  /* xBR 4x */
	HD_MODE_PACK,  /* HD pack images (4x), xBR 4x where the pack has none */
	HD_MODE_COUNT
};

struct sys_t {
	struct input_t	input;
	void	(*init)();
	void	(*fini)();
	void	(*set_screen_size)(int w, int h, const char *caption, int scale, const char *filter, bool fullscreen);
	void	(*set_screen_palette)(const uint8_t *colors, int offset, int count, int depth);
	void	(*set_palette_amiga)(const uint16_t *colors, int offset);
	void	(*set_copper_bars)(const uint16_t *data);
	void	(*set_palette_color)(int i, const uint8_t *colors);
	void	(*fade_in_palette)();
	void	(*fade_out_palette)();
	void	(*copy_bitmap)(const uint8_t *p, int w, int h);
	void	(*update_screen)();
	void	(*shake_screen)(int dx, int dy);
	void	(*transition_screen)(enum sys_transition_e type, bool open);
	void	(*process_events)();
	void	(*sleep)(int duration);
	uint32_t	(*get_timestamp)();
	void	(*start_audio)(sys_audio_cb callback, void *param);
	void	(*stop_audio)();
	void	(*lock_audio)();
	void	(*unlock_audio)();
	void	(*render_load_sprites)(int spr_type, int count, const struct sys_rect_t *r, const uint8_t *data, int w, int h, uint8_t color_key, bool update_pal);
	void	(*render_unload_sprites)(int spr_type);
	void	(*render_add_sprite)(int spr_type, int frame, int x, int y, int xflip);
	void	(*render_clear_sprites)();
	void	(*render_set_sprites_clipping_rect)(int x, int y, int w, int h);
	void	(*print_log)(FILE *fp, const char *s);
	/* optional (may be 0): HD graphics, one of enum sys_hd_mode_e; get_hd_modes returns the
	 * bitmask of the modes the backend offers (1 << mode) */
	void	(*set_hd_mode)(int mode);
	int	(*get_hd_mode)();
	int	(*get_hd_modes)();
	/* optional (may be 0): how the game builds a level frame, for the HD packs: the background
	 * picture copied (tiled every 320 pixels) and each 16x16 tile (4bpp, 2 pixels per byte,
	 * colour 0 transparent) drawn at x, y (before clipping); cell identifies the place of the
	 * tile in the level ((level << 16) | map offset) or is -1 */
	void	(*hd_record_background)(const uint8_t *bitmap, int w, int h);
	void	(*hd_record_tile)(const uint8_t *tile4bpp, int x, int y, int cell);
	/* optional (may be 0): directory of the HD pack (pack.txt), set before set_screen_size */
	void	(*set_hd_pack_path)(const char *dir);
	/* optional (may be 0): window settings */
	/* key and button remapping (0 actions when the backend has none) */
	int	(*input_actions)();
	const char *(*input_action_name)(int action);
	void	(*input_binding_text)(int action, char *key, int key_size, char *pad, int pad_size);
	bool	(*input_capture)(int action); /* waits for a key or a button, false when cancelled (Esc) */
	void	(*input_reset)();
	bool	(*open_editor)(const char *data_path, int level); /* desktop: the level editor window, false if it cannot start */
	void	(*set_fullscreen)(bool on);
	bool	(*get_fullscreen)();
	/* optional (may be 0): directory for the settings file, ends with '/'; storage_changed is
	 * called after writing there */
	const char *	(*get_pref_path)();
	void	(*storage_changed)();
};

extern struct sys_t g_sys;

#endif /* SYS_H__ */
