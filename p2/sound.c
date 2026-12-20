
#include "game.h"
#include "resource.h"
#include "mixer.h"
#include "sys.h"
#include "util.h"

#define MAX_SOUNDS 11

static const uint16_t sound_sizes_tbl[] = {
	0x188E, 0x1C80, 0x235E, 0x19E6, 0x0AB2, 0x0912, 0x0000, 0x35D2,
	0x06C4, 0x1C86, 0x0E2E
};

static const char *trk_names_tbl[] = {
	"PRES.TRK",
	"CODE.TRK",
	"CARTE.TRK",
	"PRESENTA.TRK",
	"GLACE.TRK",
	0,
	0,
	0,
	0,
	"MINES.TRK",
	"MYSTERY.TRK",
	0,
	0,
	"MONSTER.TRK",
	"FINAL.TRK",
	"BRAVO.TRK",
	"KOOL.TRK",
	"BOULA.TRK"
};

static int _music_num;

static uint16_t sound_offsets_tbl[MAX_SOUNDS];

/*
 * Sound Blaster driver of the original (1020:1d6f .. 1020:23d2).
 *
 * The DSP plays 8 bit mono at time constant 0x89 (1000000 / (256 - 137) = 8403 Hz), in DMA blocks of
 * 168 bytes. Every block interrupt (8403 / 168 = 50.02 Hz) runs one tick of a small 4 voice .TRK
 * (ProTracker M.K.) player and mixes the next block:
 *  - all sample bytes (music and sound effects) are converted to 6 bit unsigned at load, (b + 0x80) >> 2
 *  - a voice adds volume_tbl[volume][byte] = byte * volume >> 6, so 4 voices fit in the 8 bit output
 *  - a sound effect is copied as is into the block and replaces music voice 4 while it plays
 *  - only the effects A (volume slide), B (position jump), C (volume), D (pattern break) and F (speed,
 *    no BPM) exist, the speed is in 50 Hz ticks
 * The port mixes the same 8403 Hz stream and outputs it at the host rate.
 */

#define TRK_RATE        8403 /* original: 1020:1f5b, DSP time constant 0x89 */
#define TRK_BLOCK_SIZE  168  /* original: 1020:2114, DMA block */
#define TRK_VOICES      4
#define TRK_SAMPLES     31
#define TRK_PATTERNS_OFFSET 1084

struct trk_sample_t {
	uint32_t offset; /* in _trk.data */
	uint32_t len;
	uint16_t volume;
	uint32_t loop_start;
	uint32_t loop_len;
};

struct trk_voice_t {
	int32_t pos; /* -1 when not playing */
	uint32_t end;
	int sample;
	uint16_t step; /* 8.8 */
	uint8_t frac;
	int volume; /* 0..64 */
	int volume_slide;
};

static struct {
	uint8_t *data;
	uint32_t size;
	struct trk_sample_t samples[TRK_SAMPLES];
	uint8_t song_len;
	uint8_t orders[128];
	uint8_t speed, speed_counter;
	uint16_t order;
	uint16_t row;
	struct trk_voice_t voices[TRK_VOICES];

	uint8_t *sfx_data; /* SAMPLE.SQZ converted to 6 bit */
	const uint8_t *sfx_ptr;
	uint32_t sfx_size;

	int16_t block[TRK_BLOCK_SIZE]; /* the 8 bit DSP block, centered on 0 */
	int block_pos;
	uint32_t resample_pos; /* 16.16, position in the 8403 Hz stream */
	int32_t lowpass;
} _trk;

/* original: 1020:2390 (jump table DS:0b64), ProTracker periods of DS:0e75 */
static const uint16_t trk_periods_tbl[36] = {
	856, 808, 762, 720, 678, 640, 604, 570, 538, 508, 480, 453,
	428, 404, 381, 360, 339, 320, 302, 285, 269, 254, 240, 226,
	214, 202, 190, 180, 170, 160, 151, 143, 135, 127, 120, 113
};

/* 8.8 sample step for a period: period 428 (C-2) plays at the output rate (DS:0ebd) */
static uint16_t trk_period_step(int index) {
	if (index == 0) { /* the original table has 127 for period 856 */
		return 127;
	}
	return 428 * 256 / trk_periods_tbl[index];
}

/* original: 1020:042d, a period not in the table maps to the last entry */
static int trk_period_index(int period) {
	for (int i = 0; i < 36; ++i) {
		if (trk_periods_tbl[i] == period) {
			return i;
		}
	}
	return 35;
}

static uint8_t trk_sample_byte(uint32_t offset) {
	return (offset < _trk.size) ? _trk.data[offset] : 32;
}

/* original: 1020:02cc */
static void trk_load(const uint8_t *data, uint32_t size) {
	free(_trk.data);
	memset(&_trk.samples, 0, sizeof(_trk.samples));
	_trk.data = 0;
	_trk.size = 0;
	if (size < TRK_PATTERNS_OFFSET || memcmp(data + 1080, "M.K.", 4) != 0) {
		print_warning("Unsupported .TRK module, size %d", size);
		return;
	}
	_trk.data = (uint8_t *)malloc(size);
	if (!_trk.data) {
		return;
	}
	memcpy(_trk.data, data, size);
	_trk.size = size;
	const uint8_t *p = data + 20;
	for (int i = 0; i < TRK_SAMPLES; ++i, p += 30) {
		struct trk_sample_t *s = &_trk.samples[i];
		s->len = READ_BE_UINT16(p + 22) * 2;
		s->volume = READ_BE_UINT16(p + 24); /* finetune byte included, it is 0 in all the files */
		s->loop_start = READ_BE_UINT16(p + 26) * 2;
		s->loop_len = READ_BE_UINT16(p + 28) * 2;
	}
	_trk.song_len = data[950];
	memcpy(_trk.orders, data + 952, 128);
	/* original: 1020:03a1, the pattern count only looks at the played orders */
	int patterns_count = 0;
	for (int i = 0; i < _trk.song_len; ++i) {
		if (_trk.orders[i] > patterns_count) {
			patterns_count = _trk.orders[i];
		}
	}
	++patterns_count;
	uint32_t offset = TRK_PATTERNS_OFFSET + patterns_count * 1024;
	for (int i = 0; i < TRK_SAMPLES; ++i) {
		struct trk_sample_t *s = &_trk.samples[i];
		s->offset = offset;
		/* original: 1020:03f8, 6 bit unsigned samples */
		for (uint32_t j = 0; j < s->len && offset + j < size; ++j) {
			_trk.data[offset + j] = (uint8_t)(_trk.data[offset + j] + 0x80) >> 2;
		}
		offset += s->len;
	}
	/* original: 1020:0448 */
	_trk.order = 0;
	_trk.row = 0;
	_trk.speed_counter = 1;
	_trk.speed = 6;
	memset(_trk.voices, 0, sizeof(_trk.voices));
	for (int i = 0; i < TRK_VOICES; ++i) {
		_trk.voices[i].pos = -1;
	}
}

/* original: 1020:2311 */
static void trk_play_note(struct trk_voice_t *v, const uint8_t *note) {
	v->volume_slide = 0;
	if ((note[0] | note[1] | note[2] | note[3]) == 0) {
		return;
	}
	/* the loader replaces the period with its table index, so the high bit of the sample number is lost */
	const int sample = note[2] >> 4;
	const int period = ((note[0] & 15) << 8) | note[1];
	const int effect = note[2] & 15;
	const int param = note[3];
	if (sample != 0) {
		const struct trk_sample_t *s = &_trk.samples[sample - 1];
		v->sample = sample - 1;
		v->pos = 0;
		v->end = s->len;
		v->volume = s->volume;
		v->frac = 0;
	}
	if (period != 0) { /* a note without sample number changes the pitch only */
		v->step = trk_period_step(trk_period_index(period));
	}
	switch (effect) {
	case 0xA: /* original: 1020:2391, applied on every tick */
		v->volume_slide = (param >> 4) != 0 ? (param >> 4) : -(param & 15);
		break;
	case 0xB: /* original: 1020:23aa */
		_trk.order = param;
		_trk.row = 0xFFFF;
		break;
	case 0xC: /* original: 1020:23b6 */
		v->volume = (param > 64) ? 64 : param;
		break;
	case 0xD: /* original: 1020:23c4, the row is not BCD */
		_trk.row = param - 1;
		++_trk.order;
		break;
	case 0xF: /* original: 1020:23cf, speed only */
		_trk.speed = param;
		break;
	default: /* arpeggio, portamento, vibrato, offset, Exx are not implemented */
		break;
	}
}

/* original: 1020:227c */
static void trk_tick() {
	for (int i = 0; i < TRK_VOICES; ++i) {
		struct trk_voice_t *v = &_trk.voices[i];
		if (v->volume_slide != 0) {
			v->volume += v->volume_slide;
			if (v->volume < 0) {
				v->volume = 0;
			} else if (v->volume > 64) {
				v->volume = 64;
			}
		}
	}
	if (--_trk.speed_counter != 0) {
		return;
	}
	_trk.speed_counter = _trk.speed;
	const int pattern = _trk.orders[_trk.order & 127];
	uint32_t offset = TRK_PATTERNS_OFFSET + pattern * 1024 + _trk.row * 16;
	for (int i = 0; i < TRK_VOICES; ++i, offset += 4) {
		if (offset + 4 <= _trk.size) {
			trk_play_note(&_trk.voices[i], _trk.data + offset);
		}
	}
	++_trk.row;
	if (_trk.row == 64) {
		/* original: 1020:22fa, plays orders[song_len] before restarting */
		++_trk.order;
		if (_trk.order > _trk.song_len) {
			_trk.order = 0;
		}
		_trk.row = 0;
	}
}

/* original: 1020:218f */
static void trk_mix_voice(struct trk_voice_t *v) {
	if (v->pos < 0) {
		return;
	}
	const struct trk_sample_t *s = &_trk.samples[v->sample];
	/* the output is unsigned, the port keeps it centered: remove the silence level of the voice */
	const int center = (32 * v->volume) >> 6;
	uint32_t pos = v->pos;
	uint32_t frac = v->frac;
	for (int i = 0; i < TRK_BLOCK_SIZE; ++i) {
		_trk.block[i] += ((trk_sample_byte(s->offset + pos) * v->volume) >> 6) - center;
		frac += v->step;
		pos += frac >> 8;
		frac &= 255;
		if (pos > v->end) { /* the byte at 'end' is still played */
			if (s->loop_len > 2) {
				pos = s->loop_start;
				v->end = s->loop_start + s->loop_len;
			} else {
				v->pos = -1;
				return;
			}
		}
	}
	v->pos = pos;
	v->frac = frac;
}

/* original: 1020:204d, Sound Blaster interrupt */
static void trk_mix_block() {
	if (_trk.data) {
		trk_tick();
	}
	int count = 0;
	if (_trk.sfx_size != 0) {
		count = (_trk.sfx_size < TRK_BLOCK_SIZE) ? _trk.sfx_size : TRK_BLOCK_SIZE;
		for (int i = 0; i < count; ++i) {
			_trk.block[i] = _trk.sfx_ptr[i] - 32;
		}
		_trk.sfx_ptr += count;
		_trk.sfx_size -= count;
	}
	for (int i = count; i < TRK_BLOCK_SIZE; ++i) {
		_trk.block[i] = 0;
	}
	if (_trk.data) {
		for (int i = 0; i < TRK_VOICES; ++i) {
			/* original: 1020:2133, a sound effect replaces the 4th voice */
			if (i == 3 && _trk.sfx_size != 0) {
				break;
			}
			trk_mix_voice(&_trk.voices[i]);
		}
	}
	_trk.block_pos = 0;
}

static void trk_mix(void *param, int16_t *buf, int count, int rate) {
	const uint32_t step = ((uint64_t)TRK_RATE << 16) / rate;
	static int alpha_rate, alpha;
	if (alpha_rate != rate) {
		alpha_rate = rate;
		const double w = 6.283185307 * 3200. / rate;
		alpha = (int)(w / (1. + w) * 65536);
	}
	for (int i = 0; i < count; ++i) {
		while (_trk.resample_pos >= (1 << 16)) {
			_trk.resample_pos -= 1 << 16;
			if (++_trk.block_pos >= TRK_BLOCK_SIZE) {
				trk_mix_block();
			}
		}
		_trk.resample_pos += step;
		/* sample and hold of the 8 bit DAC followed by the ~3.2 kHz output low pass of the card */
		const int32_t sample = _trk.block[_trk.block_pos] * 256;
		_trk.lowpass += (int32_t)(((int64_t)(sample - _trk.lowpass) * alpha) >> 16);
		buf[i] = (_trk.lowpass < -32768) ? -32768 : ((_trk.lowpass > 32767) ? 32767 : _trk.lowpass);
	}
}

void sound_init() {
	uint16_t offset = 0;
	for (int i = 0; i < MAX_SOUNDS; ++i) {
		sound_offsets_tbl[i] = offset;
		offset += sound_sizes_tbl[i];
	}
	_music_num = -1;
	memset(&_trk, 0, sizeof(_trk));
	_trk.block_pos = TRK_BLOCK_SIZE - 1;
	if (g_res.samples) {
		/* original: 1020:1f3f, the sound effects are converted to 6 bit at init */
		const int size = offset;
		_trk.sfx_data = (uint8_t *)malloc(size);
		if (_trk.sfx_data) {
			for (int i = 0; i < size; ++i) {
				_trk.sfx_data[i] = (uint8_t)(g_res.samples[i] + 0x80) >> 2;
			}
		}
	}
	g_mix.set_custom_mixer(trk_mix, 0);
}

void sound_fini() {
	g_mix.set_custom_mixer(0, 0);
	free(_trk.data);
	_trk.data = 0;
	free(_trk.sfx_data);
	_trk.sfx_data = 0;
}

/* original: 1020:0282 */
void play_sound(int num) {
	assert(num < MAX_SOUNDS);
	print_debug(DBG_SOUND, "play_sound %d", num);
	if (!_trk.sfx_data) { /* no SAMPLE. file with demo */
		return;
	}
	const int sample_offset = sound_offsets_tbl[num];
	const int sample_size = sound_sizes_tbl[num];
	print_debug(DBG_SOUND, "sample num %d offset 0x%x size %d", num, sample_offset, sample_size);
	if (sample_size == 0) {
		return;
	}
	g_sys.lock_audio();
	_trk.sfx_ptr = _trk.sfx_data + sample_offset;
	_trk.sfx_size = sample_size;
	g_sys.unlock_audio();
}

/* original: 1020:02cc */
void play_music(int num) {
	if (g_res.dos_demo) { /* no .TRK files with demo */
		return;
	}
	if (game_demo_playback()) { /* original: 1020:02ed, the music is not changed during the attract demo */
		return;
	}
	if (_music_num == num) {
		return;
	}
	const char *filename = trk_names_tbl[num];
	if (filename) {
		print_debug(DBG_SOUND, "play_music '%s'", filename);
		uint8_t *data = load_file(filename);
		if (data) {
			g_sys.lock_audio();
			trk_load(data, g_uncompressed_size);
			g_sys.unlock_audio();
			free(data);
			_music_num = num;
		}
	}
}
