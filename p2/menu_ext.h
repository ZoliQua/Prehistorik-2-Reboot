#ifndef MENU_EXT_H__
#define MENU_EXT_H__

#include "intern.h"

/* game.c screen helpers */
void set_screen_bitmap(const uint8_t *p, int w, int h);
void present_screen();
void fade_in_dac(const uint8_t *target, int count);
void fade_out_dac();

/* menu_ext.c: port additions to the title menu */
void menu_draw_extra_lines(uint8_t *bitmap);
void settings_load();
#define LEVEL_SELECT_CONTINUE 100
int do_level_select_screen();
void savegame_write();
bool savegame_restore();
void do_settings_screen();

#endif
