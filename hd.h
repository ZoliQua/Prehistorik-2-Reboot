#ifndef HD_H__
#define HD_H__

/*
 * HD graphics, independent of the platform backend.
 *
 * - hd_scale(): xBR 2x, or 4x (two passes), of an ARGB image.
 * - HD packs: replacement images (for example made with an AI upscaler) for the indexed
 *   images of the game. A pack is a directory with pack.txt and PNG atlases:
 *
 *     pack 1
 *     scale 4
 *     atlas <id> <reference png (1x)> <hd png (scale x)>
 *     e <kind> <hash> <atlas id> <x> <y> <w> <h>
 *
 *   kind: t = level tile (16x16, colour 0 transparent), s = sprite (colour key transparent),
 *   b = 16x16 block of a picture (opaque). hash = hd_hash() of the indexed pixels.
 *   The reference atlas holds the original 1x image of each entry: an entry is used only
 *   when the indexed pixels on screen give the same colours (possibly uniformly darker, for
 *   the palette fades), so a pack can never show a wrong picture.
 */

#include <stdbool.h>
#include <stdint.h>

/* scale is 2 or 4; src and dst are ARGB (premultiplied when there is transparency) */
void hd_scale(const uint32_t *src, int w, int h, int src_pitch, uint32_t *dst, int dst_pitch, int scale);

/* scales a region of an opaque image, using the pixels around it for the edges */
void hd_scale_region(const uint32_t *src, int w, int h, int x, int y, int rw, int rh, uint32_t *dst, int dst_pitch, int scale);

uint64_t hd_hash(const uint8_t *idx, int w, int h, int pitch);

/* hash of the entries of kind 'c' (a tile at one place of a level) */
uint64_t hd_cell_hash(uint64_t tile_hash, int cell);

/* tools: writes base.png (RGBA, key transparent, palette of 6 bit colours) and base.idx
 * (little endian uint16 w, h, then the indexed pixels) */
bool hd_write_indexed(const char *base, const uint8_t *idx, int w, int h, int pitch, const uint8_t *pal6, int key);

/* tools: called with every picture shown (not the level frames) when dir is set: writes each
 * different picture once, in its brightest palette (pictureNNNN.png/.idx + pictures.txt) */
void hd_dump_picture(const char *dir, const uint8_t *idx, int w, int h, const uint32_t *pal);

bool hd_pack_load(const char *dir, int scale);
void hd_pack_unload();
bool hd_pack_loaded();

/* Finds the HD image of an indexed image shown with the ARGB palette pal; key is the transparent
 * colour index or -1. On success dst receives (w * scale) x (h * scale) premultiplied ARGB. */
bool hd_pack_lookup(char kind, const uint8_t *idx, int w, int h, int pitch, const uint32_t *pal, int key, uint32_t *dst, int dst_pitch);
/* same with the hash given (kind 'c') */
bool hd_pack_lookup_hash(char kind, uint64_t hash, const uint8_t *idx, int w, int h, int pitch, const uint32_t *pal, int key, uint32_t *dst, int dst_pitch);

/* the lookup in two steps: hd_pack_match compares with the small reference images only, then
 * hd_pack_copy decodes the HD image of the matched atlas. Copying many matches grouped by atlas
 * decodes each HD image once (a sprite sheet of a level whose palette has no atlas of its own
 * matches in the atlases of several levels). */
struct hd_match_t {
	int pos;   /* entry */
	int atlas;
	int k;     /* brightness, 8.8 fixed point */
};
bool hd_pack_match(char kind, const uint8_t *idx, int w, int h, int pitch, const uint32_t *pal, int key, struct hd_match_t *m);
bool hd_pack_match_hash(char kind, uint64_t hash, const uint8_t *idx, int w, int h, int pitch, const uint32_t *pal, int key, struct hd_match_t *m);
bool hd_pack_copy(const struct hd_match_t *m, uint32_t *dst, int dst_pitch);

/* --- composition of a frame from the pack, with xBR where the pack has nothing --- */

struct hd_tile_rec_t {
	const uint8_t *src; /* 16x16, 4bpp, 2 pixels per byte, colour 0 transparent */
	int16_t x, y;
	int32_t cell;       /* (level << 16) | map offset, or -1 */
};

struct hd_frame_t {
	int w, h, scale;
	const uint8_t *idx;   /* the indexed frame */
	const uint32_t *rgb;  /* the same frame in xRGB */
	const uint32_t *pal;  /* 256 xRGB colours */
	uint32_t pal_version; /* changes with the palette */
	/* level frame: background picture tiled every bg_w pixels, then the tiles; 0 otherwise */
	const uint8_t *background;
	int bg_w, bg_h;
	const struct hd_tile_rec_t *tiles;
	int tiles_count;
	uint32_t *dst;        /* (w * scale) x (h * scale) */
};

/* Builds the HD frame from the pack. Every 8x8 block whose pixels differ from what the
 * background and the tiles give (panel, texts, effects), or that the pack has no image for,
 * is upscaled from the frame itself with xBR. */
void hd_compose(const struct hd_frame_t *f);

#endif
