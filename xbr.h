#ifndef XBR_H__
#define XBR_H__

#include <stdint.h>

#define MIN255(x) ((x) > 255 ? 255 : (x))

/* 2x upscale, src w*h (pitch in pixels), dst 2w*2h. Pixels 0xAARRGGBB, premultiplied alpha. */
void xbr2x(const uint32_t *src, int w, int h, int src_pitch, uint32_t *dst, int dst_pitch);

/* convert premultiplied 0xAARRGGBB pixels to straight alpha */
void xbr_unpremultiply(uint32_t *p, int count);

#endif
