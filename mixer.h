
#ifndef MIXER_H__
#define MIXER_H__

#include "intern.h"

typedef void (*mix_repeat_sound_cb)(const uint8_t **data, uint32_t *size);

/* fills 'count' mono int16 samples at 'rate' Hz; when set, replaces libmodplug and the sound channel */
typedef void (*mix_custom_cb)(void *param, int16_t *buf, int count, int rate);

struct mixer_t {
	void (*init)();
	void (*fini)();
	void (*play_sound)(const uint8_t *data, uint32_t size, int freq, mix_repeat_sound_cb repeat_cb);
	void (*play_music)(const uint8_t *data, uint32_t size);
	void (*set_custom_mixer)(mix_custom_cb cb, void *param); /* 0 restores the default mixing */
};

extern struct mixer_t g_mix;

#endif
