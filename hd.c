#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hd.h"
#include "xbr.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO_WRITE
#include "third_party/stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "third_party/stb_image_write.h"

void hd_scale(const uint32_t *src, int w, int h, int src_pitch, uint32_t *dst, int dst_pitch, int scale) {
	if (scale == 2) {
		xbr2x(src, w, h, src_pitch, dst, dst_pitch);
	} else if (scale == 4) {
		uint32_t *tmp = (uint32_t *)malloc(w * 2 * h * 2 * sizeof(uint32_t));
		if (!tmp) {
			return;
		}
		xbr2x(src, w, h, src_pitch, tmp, w * 2);
		xbr2x(tmp, w * 2, h * 2, w * 2, dst, dst_pitch);
		free(tmp);
	} else {
		for (int y = 0; y < h; ++y) {
			memcpy(dst + y * dst_pitch, src + y * src_pitch, w * sizeof(uint32_t));
		}
	}
}

enum { REGION_PAD = 4 };

void hd_scale_region(const uint32_t *src, int w, int h, int x, int y, int rw, int rh, uint32_t *dst, int dst_pitch, int scale) {
	const int tw = rw + 2 * REGION_PAD, th = rh + 2 * REGION_PAD;
	static uint32_t tmp[(64 + 2 * REGION_PAD) * (64 + 2 * REGION_PAD)];
	static uint32_t out[(64 + 2 * REGION_PAD) * (64 + 2 * REGION_PAD) * 16];
	if (rw <= 0 || rh <= 0) {
		return;
	}
	if (rw > 64 || rh > 64) {
		for (int j = 0; j < rh; j += 64) {
			for (int i = 0; i < rw; i += 64) {
				const int cw = (rw - i < 64) ? rw - i : 64;
				const int ch = (rh - j < 64) ? rh - j : 64;
				hd_scale_region(src, w, h, x + i, y + j, cw, ch, dst + j * scale * dst_pitch + i * scale, dst_pitch, scale);
			}
		}
		return;
	}
	for (int j = 0; j < th; ++j) {
		int sy = y + j - REGION_PAD;
		sy = (sy < 0) ? 0 : (sy >= h ? h - 1 : sy);
		for (int i = 0; i < tw; ++i) {
			int sx = x + i - REGION_PAD;
			sx = (sx < 0) ? 0 : (sx >= w ? w - 1 : sx);
			tmp[j * tw + i] = src[sy * w + sx];
		}
	}
	hd_scale(tmp, tw, th, tw, out, tw * scale, scale);
	for (int j = 0; j < rh * scale; ++j) {
		memcpy(dst + j * dst_pitch, out + (j + REGION_PAD * scale) * tw * scale + REGION_PAD * scale, rw * scale * sizeof(uint32_t));
	}
}

uint64_t hd_hash(const uint8_t *idx, int w, int h, int pitch) {
	uint64_t hash = 0xcbf29ce484222325ULL;
	hash = (hash ^ (uint64_t)w) * 0x100000001b3ULL;
	hash = (hash ^ (uint64_t)h) * 0x100000001b3ULL;
	for (int y = 0; y < h; ++y) {
		for (int x = 0; x < w; ++x) {
			hash = (hash ^ idx[y * pitch + x]) * 0x100000001b3ULL;
		}
	}
	return hash;
}

uint64_t hd_cell_hash(uint64_t tile_hash, int cell) {
	return (tile_hash ^ ((uint64_t)(uint32_t)cell * 0x9E3779B97F4A7C15ULL)) * 0x100000001b3ULL;
}

bool hd_write_indexed(const char *base, const uint8_t *idx, int w, int h, int pitch, const uint8_t *pal6, int key) {
	char path[1024];
	snprintf(path, sizeof(path), "%s.idx", base);
	FILE *fp = fopen(path, "wb");
	if (!fp) {
		return false;
	}
	const uint8_t hdr[4] = { (uint8_t)w, (uint8_t)(w >> 8), (uint8_t)h, (uint8_t)(h >> 8) };
	fwrite(hdr, 1, 4, fp);
	for (int y = 0; y < h; ++y) {
		fwrite(idx + y * pitch, 1, w, fp);
	}
	fclose(fp);
	uint8_t *rgba = (uint8_t *)malloc(w * h * 4);
	if (!rgba) {
		return false;
	}
	for (int y = 0; y < h; ++y) {
		for (int x = 0; x < w; ++x) {
			const int c = idx[y * pitch + x];
			uint8_t *p = rgba + (y * w + x) * 4;
			for (int i = 0; i < 3; ++i) {
				const int v = pal6[c * 3 + i];
				p[i] = (v << 2) | (v >> 4);
			}
			p[3] = (c == key) ? 0 : 255;
		}
	}
	snprintf(path, sizeof(path), "%s.png", base);
	const bool ok = stbi_write_png(path, w, h, 4, rgba, w * 4) != 0;
	free(rgba);
	return ok;
}

void hd_dump_picture(const char *dir, const uint8_t *idx, int w, int h, const uint32_t *pal) {
	enum { MAX_PICTURES = 4096 };
	static struct {
		uint64_t hash;
		int brightness;
	} seen[MAX_PICTURES];
	static int count;
	const uint64_t hash = hd_hash(idx, w, h, w);
	int brightness = 0;
	for (int i = 0; i < w * h; i += 7) {
		const uint32_t c = pal[idx[i]];
		brightness += ((c >> 16) & 255) + ((c >> 8) & 255) + (c & 255);
	}
	if (brightness == 0) {
		return;
	}
	int n = 0;
	while (n < count && seen[n].hash != hash) {
		++n;
	}
	if (n < count && seen[n].brightness >= brightness) {
		return;
	}
	if (n == count) {
		if (count == MAX_PICTURES) {
			return;
		}
		++count;
		seen[n].hash = hash;
		char path[1024];
		snprintf(path, sizeof(path), "%s/pictures.txt", dir);
		FILE *fp = fopen(path, "a");
		if (fp) {
			fprintf(fp, "picture %04d %016llx %d %d\n", n, (unsigned long long)hash, w, h);
			fclose(fp);
		}
	}
	seen[n].brightness = brightness;
	uint8_t pal6[256 * 3];
	for (int i = 0; i < 256; ++i) {
		pal6[i * 3] = ((pal[i] >> 16) & 255) >> 2;
		pal6[i * 3 + 1] = ((pal[i] >> 8) & 255) >> 2;
		pal6[i * 3 + 2] = (pal[i] & 255) >> 2;
	}
	char base[1024];
	snprintf(base, sizeof(base), "%s/picture%04d", dir, n);
	hd_write_indexed(base, idx, w, h, w, pal6, -1);
}

/* --- packs --- */

struct atlas_t {
	char *ref_path, *hd_path;
	uint8_t *ref, *hd; /* RGBA, loaded on first use */
	int ref_w, ref_h, hd_w, hd_h;
	bool failed;
	uint32_t last_used;
};

struct entry_t {
	uint64_t hash;
	char kind;
	uint16_t atlas;
	uint16_t x, y, w, h;
	bool used;
};

static struct {
	bool loaded;
	int scale, pack_scale;
	struct atlas_t *atlases;
	int atlases_count;
	struct entry_t *table; /* open addressing */
	int table_size;
} _pack;

static uint32_t slot_of(uint64_t hash, char kind) {
	return (uint32_t)((hash ^ ((uint64_t)kind << 56)) * 0x9E3779B97F4A7C15ULL >> 32);
}

static void table_insert(const struct entry_t *e) {
	uint32_t i = slot_of(e->hash, e->kind) & (_pack.table_size - 1);
	while (_pack.table[i].used) { /* several entries can share a hash (other palettes) */
		i = (i + 1) & (_pack.table_size - 1);
	}
	_pack.table[i] = *e;
	_pack.table[i].used = true;
}

/* the next entry with this hash after *pos (start with *pos = -1) */
static const struct entry_t *table_find(uint64_t hash, char kind, int *pos) {
	if (!_pack.table) {
		return 0;
	}
	uint32_t i = (*pos < 0) ? (slot_of(hash, kind) & (_pack.table_size - 1)) : ((*pos + 1) & (_pack.table_size - 1));
	while (_pack.table[i].used) {
		if (_pack.table[i].hash == hash && _pack.table[i].kind == kind) {
			*pos = i;
			return &_pack.table[i];
		}
		i = (i + 1) & (_pack.table_size - 1);
	}
	return 0;
}

static char *join_path(const char *dir, const char *name) {
	const size_t len = strlen(dir) + strlen(name) + 2;
	char *p = (char *)malloc(len);
	snprintf(p, len, "%s/%s", dir, name);
	return p;
}

bool hd_pack_load(const char *dir, int scale) {
	hd_pack_unload();
	char *path = join_path(dir, "pack.txt");
	FILE *fp = fopen(path, "r");
	free(path);
	if (!fp) {
		return false;
	}
	int count = 0, atlases = 0;
	char line[1024];
	while (fgets(line, sizeof(line), fp)) {
		if (line[0] == 'e') {
			++count;
		} else if (strncmp(line, "atlas", 5) == 0) {
			++atlases;
		}
	}
	_pack.table_size = 1024;
	while (_pack.table_size < count * 2) {
		_pack.table_size <<= 1;
	}
	_pack.table = (struct entry_t *)calloc(_pack.table_size, sizeof(struct entry_t));
	_pack.atlases = (struct atlas_t *)calloc(atlases ? atlases : 1, sizeof(struct atlas_t));
	_pack.pack_scale = 4;
	_pack.scale = scale;
	rewind(fp);
	while (fgets(line, sizeof(line), fp)) {
		char a[512], b[512], kind;
		unsigned long long hash;
		int id, x, y, w, h, value;
		if (sscanf(line, "scale %d", &value) == 1) {
			_pack.pack_scale = value;
		} else if (sscanf(line, "atlas %d %511s %511s", &id, a, b) == 3 && id >= 0 && id < atlases) {
			_pack.atlases[id].ref_path = join_path(dir, a);
			_pack.atlases[id].hd_path = join_path(dir, b);
			if (id >= _pack.atlases_count) {
				_pack.atlases_count = id + 1;
			}
		} else if (sscanf(line, "e %c %llx %d %d %d %d %d", &kind, &hash, &id, &x, &y, &w, &h) == 7) {
			struct entry_t e = { (uint64_t)hash, kind, (uint16_t)id, (uint16_t)x, (uint16_t)y, (uint16_t)w, (uint16_t)h, false };
			table_insert(&e);
		}
	}
	fclose(fp);
	_pack.loaded = _pack.pack_scale >= scale && (_pack.pack_scale % scale) == 0;
	if (!_pack.loaded) {
		hd_pack_unload();
	}
	return _pack.loaded;
}

void hd_pack_unload() {
	for (int i = 0; i < _pack.atlases_count; ++i) {
		free(_pack.atlases[i].ref_path);
		free(_pack.atlases[i].hd_path);
		stbi_image_free(_pack.atlases[i].ref);
		stbi_image_free(_pack.atlases[i].hd);
	}
	free(_pack.atlases);
	free(_pack.table);
	memset(&_pack, 0, sizeof(_pack));
}

bool hd_pack_loaded() {
	return _pack.loaded;
}

/* the decoded atlases are kept under these budgets, the least recently used go first. The small
 * reference images are what a lookup compares against; the big HD image of an atlas is decoded only
 * when one of its entries matches, so probing the atlases of the other palettes stays cheap. */
enum { REF_MEMORY = 256 << 20, HD_MEMORY = 512 << 20 };

static void evict(struct atlas_t *keep, bool hd, size_t budget) {
	for (;;) {
		size_t total = 0;
		int lru = -1;
		for (int i = 0; i < _pack.atlases_count; ++i) {
			const struct atlas_t *b = &_pack.atlases[i];
			if (hd ? (b->hd != 0) : (b->ref != 0)) {
				total += hd ? (size_t)b->hd_w * b->hd_h * 4 : (size_t)b->ref_w * b->ref_h * 4;
				if (b != keep && (lru < 0 || b->last_used < _pack.atlases[lru].last_used)) {
					lru = i;
				}
			}
		}
		if (total < budget || lru < 0) {
			break;
		}
		struct atlas_t *v = &_pack.atlases[lru];
		if (hd) {
			stbi_image_free(v->hd);
			v->hd = 0;
		} else {
			stbi_image_free(v->ref);
			v->ref = 0;
		}
	}
}

/* the atlas with its reference image decoded, or 0 */
static struct atlas_t *get_atlas(int id) {
	if (id < 0 || id >= _pack.atlases_count) {
		return 0;
	}
	struct atlas_t *a = &_pack.atlases[id];
	if (a->failed) {
		return 0;
	}
	static uint32_t clock;
	a->last_used = ++clock;
	if (!a->ref) {
		evict(a, false, REF_MEMORY);
		int n;
		a->ref = stbi_load(a->ref_path, &a->ref_w, &a->ref_h, &n, 4);
		if (!a->ref) {
			fprintf(stderr, "HD pack: cannot use atlas '%s'\n", a->ref_path);
			a->failed = true;
			return 0;
		}
	}
	return a;
}

/* the HD image of an atlas whose reference image is decoded */
static const uint8_t *get_atlas_hd(struct atlas_t *a) {
	if (!a->hd) {
		evict(a, true, HD_MEMORY);
		int n;
		a->hd = stbi_load(a->hd_path, &a->hd_w, &a->hd_h, &n, 4);
		if (!a->hd || a->hd_w != a->ref_w * _pack.pack_scale || a->hd_h != a->ref_h * _pack.pack_scale) {
			fprintf(stderr, "HD pack: cannot use atlas '%s'\n", a->hd_path);
			stbi_image_free(a->hd);
			a->hd = 0;
			a->failed = true;
		}
	}
	return a->hd;
}

static int match_entry(const struct entry_t *e, const uint8_t *idx, int w, int h, int pitch, const uint32_t *pal, int key);
static bool copy_entry(const struct entry_t *e, int k, uint32_t *dst, int dst_pitch);

bool hd_pack_lookup(char kind, const uint8_t *idx, int w, int h, int pitch, const uint32_t *pal, int key, uint32_t *dst, int dst_pitch) {
	if (!_pack.loaded) {
		return false;
	}
	return hd_pack_lookup_hash(kind, hd_hash(idx, w, h, pitch), idx, w, h, pitch, pal, key, dst, dst_pitch);
}

bool hd_pack_match(char kind, const uint8_t *idx, int w, int h, int pitch, const uint32_t *pal, int key, struct hd_match_t *m) {
	return _pack.loaded && hd_pack_match_hash(kind, hd_hash(idx, w, h, pitch), idx, w, h, pitch, pal, key, m);
}

bool hd_pack_match_hash(char kind, uint64_t hash, const uint8_t *idx, int w, int h, int pitch, const uint32_t *pal, int key, struct hd_match_t *m) {
	if (!_pack.loaded) {
		return false;
	}
	/* the entries of one picture differ by palette (one atlas per level): the atlas of the last
	 * match is tried first, it is the right one for every picture drawn with the same palette */
	static int last_atlas[256];
	static bool last_init;
	if (!last_init) {
		for (int i = 0; i < 256; ++i) {
			last_atlas[i] = -1;
		}
		last_init = true;
	}
	int *last = &last_atlas[(uint8_t)kind];
	for (int pass = (*last >= 0) ? 0 : 1; pass < 2; ++pass) {
		int pos = -1;
		const struct entry_t *e;
		while ((e = table_find(hash, kind, &pos)) != 0) {
			if ((pass == 0) != (e->atlas == *last) || e->w != w || e->h != h) {
				continue;
			}
			const int k = match_entry(e, idx, w, h, pitch, pal, key);
			if (k >= 0) {
				*last = e->atlas;
				m->pos = pos;
				m->atlas = e->atlas;
				m->k = k;
				return true;
			}
		}
	}
	return false;
}

bool hd_pack_copy(const struct hd_match_t *m, uint32_t *dst, int dst_pitch) {
	if (!_pack.loaded || m->pos < 0 || m->pos >= _pack.table_size || !_pack.table[m->pos].used) {
		return false;
	}
	return copy_entry(&_pack.table[m->pos], m->k, dst, dst_pitch);
}

bool hd_pack_lookup_hash(char kind, uint64_t hash, const uint8_t *idx, int w, int h, int pitch, const uint32_t *pal, int key, uint32_t *dst, int dst_pitch) {
	struct hd_match_t m;
	return hd_pack_match_hash(kind, hash, idx, w, h, pitch, pal, key, &m) && hd_pack_copy(&m, dst, dst_pitch);
}

/* compares an entry with the picture on screen using the reference image only: the brightness
 * factor (8.8 fixed point) if it matches, or -1 */
static int match_entry(const struct entry_t *e, const uint8_t *idx, int w, int h, int pitch, const uint32_t *pal, int key) {
	struct atlas_t *a = get_atlas(e->atlas);
	if (!a || e->x + w > a->ref_w || e->y + h > a->ref_h) {
		return -1;
	}
	/* the colours on screen must be the reference ones, or all of them darker by the same factor */
	int sum_screen = 0, sum_ref = 0;
	for (int y = 0; y < h; ++y) {
		const uint8_t *r = a->ref + ((e->y + y) * a->ref_w + e->x) * 4;
		for (int x = 0; x < w; ++x, r += 4) {
			const uint8_t c = idx[y * pitch + x];
			if (c == key) {
				if (r[3] != 0) {
					return -1;
				}
				continue;
			}
			if (r[3] != 255) {
				return -1;
			}
			const uint32_t p = pal[c];
			sum_screen += ((p >> 16) & 255) + ((p >> 8) & 255) + (p & 255);
			sum_ref += r[0] + r[1] + r[2];
		}
	}
	const int k = (sum_ref == 0) ? 256 : (sum_screen * 256 + sum_ref / 2) / sum_ref; /* 8.8 fixed point */
	if (k > 260) {
		return -1;
	}
	for (int y = 0; y < h; ++y) {
		const uint8_t *r = a->ref + ((e->y + y) * a->ref_w + e->x) * 4;
		for (int x = 0; x < w; ++x, r += 4) {
			const uint8_t c = idx[y * pitch + x];
			if (c == key) {
				continue;
			}
			const uint32_t p = pal[c];
			const int d[3] = {
				(int)((p >> 16) & 255) - (r[0] * k >> 8),
				(int)((p >> 8) & 255) - (r[1] * k >> 8),
				(int)(p & 255) - (r[2] * k >> 8)
			};
			for (int i = 0; i < 3; ++i) {
				if (d[i] < -6 || d[i] > 6) {
					return -1;
				}
			}
		}
	}
	return k;
}

/* the HD picture of a matched entry, (w * scale) x (h * scale) premultiplied ARGB */
static bool copy_entry(const struct entry_t *e, int k, uint32_t *dst, int dst_pitch) {
	struct atlas_t *a = get_atlas(e->atlas);
	if (!a) {
		return false;
	}
	const uint8_t *hd = get_atlas_hd(a);
	if (!hd) {
		return false;
	}
	const int w = e->w, h = e->h;
	/* copy, box-filtered down from the pack scale to the screen scale */
	const int f = _pack.pack_scale / _pack.scale;
	const int kk = (k > 256) ? 256 : k;
	for (int y = 0; y < h * _pack.scale; ++y) {
		for (int x = 0; x < w * _pack.scale; ++x) {
			int acc[4] = { 0, 0, 0, 0 };
			for (int j = 0; j < f; ++j) {
				const uint8_t *s = hd + (((e->y * _pack.pack_scale) + y * f + j) * a->hd_w + e->x * _pack.pack_scale + x * f) * 4;
				for (int i = 0; i < f; ++i, s += 4) {
					const int alpha = s[3];
					acc[0] += s[0] * alpha;
					acc[1] += s[1] * alpha;
					acc[2] += s[2] * alpha;
					acc[3] += alpha;
				}
			}
			const int n = f * f;
			const int alpha = acc[3] / n;
			/* premultiplied: colour * alpha / 255, then the fade factor */
			const int cr = ((acc[0] / n / 255) * kk) >> 8;
			const int cg = ((acc[1] / n / 255) * kk) >> 8;
			const int cb = ((acc[2] / n / 255) * kk) >> 8;
			dst[y * dst_pitch + x] = ((uint32_t)alpha << 24) | (cr << 16) | (cg << 8) | cb;
		}
	}
	return true;
}

/* --- composition --- */

enum { BLOCK = 8 };

static uint8_t *_expected;
static uint8_t *_fallback; /* one byte per 8x8 block */
static int _expected_size, _fallback_size;

static bool ensure(void **p, int *size, int needed) {
	if (*size < needed) {
		free(*p);
		*p = malloc(needed);
		*size = *p ? needed : 0;
	}
	return *p != 0;
}

/* HD background picture, built from 16x16 blocks */
static struct {
	uint64_t hash;
	uint32_t pal_version;
	int w, h, scale;
	uint32_t *hd;
	uint32_t *rgb;
	uint8_t *missing; /* 8x8 blocks the pack did not give */
} _bg;

/* HD tiles, by source pointer */
#define TILE_CACHE_SIZE 4096
static struct tile_cache_t {
	const uint8_t *src;
	int32_t cell;
	uint32_t pal_version;
	int scale;
	bool ok;
	uint32_t *hd;
} _tiles[TILE_CACHE_SIZE];

static void unpack_tile(const uint8_t *src, uint8_t *dst) {
	for (int y = 0; y < 16; ++y) {
		for (int x = 0; x < 8; ++x) {
			const uint8_t c = src[y * 8 + x];
			dst[y * 16 + x * 2] = c >> 4;
			dst[y * 16 + x * 2 + 1] = c & 15;
		}
	}
}

static const struct tile_cache_t *get_tile(const uint8_t *src, int cell, const uint32_t *pal, uint32_t pal_version, int scale) {
	uint32_t i = (uint32_t)((((uintptr_t)src >> 7) ^ ((uint32_t)cell * 40503u)) * 2654435761u) & (TILE_CACHE_SIZE - 1);
	for (int probe = 0; probe < 8; ++probe, i = (i + 1) & (TILE_CACHE_SIZE - 1)) {
		struct tile_cache_t *t = &_tiles[i];
		const bool same = t->src == src && t->cell == cell;
		if (same || !t->src || probe == 7) {
			if (same && t->pal_version == pal_version && t->scale == scale) {
				return t;
			}
			t->src = src;
			t->cell = cell;
			t->pal_version = pal_version;
			t->scale = scale;
			if (!t->hd) {
				t->hd = (uint32_t *)malloc(64 * 64 * sizeof(uint32_t));
			}
			uint8_t idx[256];
			unpack_tile(src, idx);
			t->ok = false;
			if (t->hd) {
				const uint64_t hash = hd_hash(idx, 16, 16, 16);
				t->ok = (cell >= 0 && hd_pack_lookup_hash('c', hd_cell_hash(hash, cell), idx, 16, 16, 16, pal, 0, t->hd, 16 * scale)) ||
					hd_pack_lookup_hash('t', hash, idx, 16, 16, 16, pal, 0, t->hd, 16 * scale);
			}
			return t;
		}
	}
	return 0;
}

static void build_background(const struct hd_frame_t *f) {
	const int S = f->scale, w = f->bg_w, h = f->bg_h;
	const uint64_t hash = hd_hash(f->background, w, h, w);
	if (_bg.hd && _bg.hash == hash && _bg.pal_version == f->pal_version && _bg.scale == S && _bg.w == w && _bg.h == h) {
		return;
	}
	free(_bg.hd);
	free(_bg.rgb);
	free(_bg.missing);
	_bg.hash = hash;
	_bg.pal_version = f->pal_version;
	_bg.scale = S;
	_bg.w = w;
	_bg.h = h;
	_bg.hd = (uint32_t *)malloc(w * S * h * S * sizeof(uint32_t));
	_bg.rgb = (uint32_t *)malloc(w * h * sizeof(uint32_t));
	const int bw = (w + BLOCK - 1) / BLOCK, bh = (h + BLOCK - 1) / BLOCK;
	_bg.missing = (uint8_t *)calloc(bw * bh, 1);
	if (!_bg.hd || !_bg.rgb || !_bg.missing) {
		return;
	}
	for (int i = 0; i < w * h; ++i) {
		_bg.rgb[i] = f->pal[f->background[i]];
	}
	for (int y = 0; y < h; y += 16) {
		for (int x = 0; x < w; x += 16) {
			const bool full = (x + 16 <= w) && (y + 16 <= h);
			if (full && hd_pack_lookup('b', f->background + y * w + x, 16, 16, w, f->pal, -1, _bg.hd + y * S * w * S + x * S, w * S)) {
				continue;
			}
			for (int j = y / BLOCK; j < (y + 16) / BLOCK && j < bh; ++j) {
				for (int i = x / BLOCK; i < (x + 16) / BLOCK && i < bw; ++i) {
					_bg.missing[j * bw + i] = 1;
				}
			}
		}
	}
	if (getenv("BLUES_HD_DEBUG")) {
		int missing = 0;
		for (int i = 0; i < bw * bh; ++i) {
			missing += _bg.missing[i];
		}
		fprintf(stderr, "HD background %016llx pal %u: %d of %d blocks from xBR\n", (unsigned long long)hash, f->pal_version, missing, bw * bh);
	}
	for (int j = 0; j < bh; ++j) {
		for (int i = 0; i < bw; ++i) {
			if (_bg.missing[j * bw + i]) {
				const int rw = (i * BLOCK + BLOCK <= w) ? BLOCK : w - i * BLOCK;
				const int rh = (j * BLOCK + BLOCK <= h) ? BLOCK : h - j * BLOCK;
				hd_scale_region(_bg.rgb, w, h, i * BLOCK, j * BLOCK, rw, rh, _bg.hd + j * BLOCK * S * w * S + i * BLOCK * S, w * S, S);
			}
		}
	}
}

static void blend(uint32_t *dst, uint32_t src) {
	const uint32_t a = src >> 24;
	if (a == 255) {
		*dst = src;
	} else if (a != 0) {
		const uint32_t d = *dst, ia = 255 - a;
		const uint32_t r = ((src >> 16) & 255) + (((d >> 16) & 255) * ia + 127) / 255;
		const uint32_t g = ((src >> 8) & 255) + (((d >> 8) & 255) * ia + 127) / 255;
		const uint32_t b = (src & 255) + ((d & 255) * ia + 127) / 255;
		*dst = 0xFF000000 | ((r > 255 ? 255 : r) << 16) | ((g > 255 ? 255 : g) << 8) | (b > 255 ? 255 : b);
	}
}

static void mark_rect(int bw, int bh, int x, int y, int w, int h) {
	const int x0 = (x < 0 ? 0 : x) / BLOCK, y0 = (y < 0 ? 0 : y) / BLOCK;
	const int x1 = (x + w - 1) / BLOCK, y1 = (y + h - 1) / BLOCK;
	for (int j = y0; j <= y1 && j < bh; ++j) {
		for (int i = x0; i <= x1 && i < bw; ++i) {
			_fallback[j * bw + i] = 1;
		}
	}
}

void hd_compose(const struct hd_frame_t *f) {
	const int W = f->w, H = f->h, S = f->scale, DW = W * S;
	const int bw = (W + BLOCK - 1) / BLOCK, bh = (H + BLOCK - 1) / BLOCK;
	if (!ensure((void **)&_expected, &_expected_size, W * H) || !ensure((void **)&_fallback, &_fallback_size, bw * bh)) {
		hd_scale(f->rgb, W, H, W, f->dst, DW, S);
		return;
	}
	memset(_fallback, 0, bw * bh);
	if (f->background) {
		/* the background, tiled like video_copy_background */
		build_background(f);
		if (!_bg.hd || !_bg.missing) {
			hd_scale(f->rgb, W, H, W, f->dst, DW, S);
			return;
		}
		const int bgw = f->bg_w, bgh = f->bg_h;
		const int bbw = (bgw + BLOCK - 1) / BLOCK;
		memset(_expected, 0, W * H);
		for (int y = 0; y < H * S; ++y) {
			memset(f->dst + y * DW, 0, DW * sizeof(uint32_t));
		}
		for (int x = 0; x < W; x += bgw) {
			const int cw = (W - x < bgw) ? W - x : bgw;
			for (int y = 0; y < bgh && y < H; ++y) {
				memcpy(_expected + y * W + x, f->background + y * bgw, cw);
			}
			for (int y = 0; y < bgh * S && y < H * S; ++y) {
				memcpy(f->dst + y * DW + x * S, _bg.hd + y * bgw * S, cw * S * sizeof(uint32_t));
			}
			for (int j = 0; j * BLOCK < bgh && j < bh; ++j) {
				for (int i = 0; i * BLOCK < cw; ++i) {
					if (_bg.missing[j * bbw + i]) {
						_fallback[j * bw + (x / BLOCK) + i] = 1;
					}
				}
			}
		}
		/* the tiles, clipped like video_draw_tile */
		for (int n = 0; n < f->tiles_count; ++n) {
			const struct hd_tile_rec_t *t = &f->tiles[n];
			uint8_t idx[256];
			unpack_tile(t->src, idx);
			for (int y = 0; y < 16; ++y) {
				const int dy = t->y + y;
				if (dy < 0 || dy >= H) {
					continue;
				}
				for (int x = 0; x < 16; ++x) {
					const int dx = t->x + x;
					if (dx >= 0 && dx < W && idx[y * 16 + x] != 0) {
						_expected[dy * W + dx] = idx[y * 16 + x];
					}
				}
			}
			const struct tile_cache_t *c = get_tile(t->src, t->cell, f->pal, f->pal_version, S);
			if (!c || !c->ok) {
				mark_rect(bw, bh, t->x, t->y, 16, 16);
				continue;
			}
			for (int y = 0; y < 16 * S; ++y) {
				const int dy = t->y * S + y;
				if (dy < 0 || dy >= H * S) {
					continue;
				}
				for (int x = 0; x < 16 * S; ++x) {
					const int dx = t->x * S + x;
					if (dx >= 0 && dx < DW) {
						blend(f->dst + dy * DW + dx, c->hd[y * 16 * S + x]);
					}
				}
			}
		}
		/* what the game drew over it */
		for (int j = 0; j < bh; ++j) {
			for (int i = 0; i < bw; ++i) {
				if (_fallback[j * bw + i]) {
					continue;
				}
				for (int y = j * BLOCK; y < (j + 1) * BLOCK && y < H; ++y) {
					const int x0 = i * BLOCK, len = (x0 + BLOCK <= W) ? BLOCK : W - x0;
					if (memcmp(_expected + y * W + x0, f->idx + y * W + x0, len) != 0) {
						_fallback[j * bw + i] = 1;
						break;
					}
				}
			}
		}
	} else {
		/* a picture: xBR, then the 16x16 blocks the pack has; kept while the frame does not change */
		static uint64_t last_hash;
		static uint32_t last_pal_version;
		static uint32_t *last;
		static int last_size;
		const uint64_t hash = hd_hash(f->idx, W, H, W) ^ ((uint64_t)S << 60);
		if (last && hash == last_hash && f->pal_version == last_pal_version && last_size == DW * H * S) {
			memcpy(f->dst, last, DW * H * S * sizeof(uint32_t));
			return;
		}
		hd_scale(f->rgb, W, H, W, f->dst, DW, S);
		for (int y = 0; y + 16 <= H; y += 16) {
			for (int x = 0; x + 16 <= W; x += 16) {
				hd_pack_lookup('b', f->idx + y * W + x, 16, 16, W, f->pal, -1, f->dst + y * S * DW + x * S, DW);
			}
		}
		if (last_size != DW * H * S) {
			free(last);
			last = (uint32_t *)malloc(DW * H * S * sizeof(uint32_t));
			last_size = last ? DW * H * S : 0;
		}
		if (last) {
			memcpy(last, f->dst, DW * H * S * sizeof(uint32_t));
			last_hash = hash;
			last_pal_version = f->pal_version;
		}
		return;
	}
	/* xBR for the rest, by runs of blocks */
	for (int j = 0; j < bh; ++j) {
		for (int i = 0; i < bw; ) {
			if (!_fallback[j * bw + i]) {
				++i;
				continue;
			}
			int n = 1;
			while (i + n < bw && _fallback[j * bw + i + n] && n < 8) {
				++n;
			}
			const int x = i * BLOCK, y = j * BLOCK;
			const int rw = (x + n * BLOCK <= W) ? n * BLOCK : W - x;
			const int rh = (y + BLOCK <= H) ? BLOCK : H - y;
			hd_scale_region(f->rgb, W, H, x, y, rw, rh, f->dst + y * S * DW + x * S, DW, S);
			i += n;
		}
	}
}
