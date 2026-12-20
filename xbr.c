/*
 * 2x pixel art scaler in the style of Hyllian's xBR (level 2 rules, 2x output).
 *
 * Pixels are 0xAARRGGBB with premultiplied colours, so transparent pixels (0) blend
 * correctly with the sprite edges and the output has smooth (partially transparent) borders.
 *
 * For every source pixel E and each of its four corners, the 5x5 neighbourhood decides whether
 * an edge runs across that corner; if so, the corner sub-pixel(s) are blended toward the colour
 * on the other side of the edge. The rule is evaluated once per corner with the neighbourhood
 * rotated, using this layout (for the bottom-right corner):
 *
 *        A1 B1 C1
 *     A0 A  B  C  C4
 *     D0 D  E  F  F4
 *     G0 G  H  I  I4
 *        G5 H5 I5
 */

#include <stdlib.h>
#include "xbr.h"

static inline int iabs(int x) {
	return x < 0 ? -x : x;
}

/* perceptual distance: luma weighs most, alpha is treated like luma */
static inline int df(uint32_t a, uint32_t b) {
	if (a == b) {
		return 0;
	}
	const int dr = (int)((a >> 16) & 255) - (int)((b >> 16) & 255);
	const int dg = (int)((a >>  8) & 255) - (int)((b >>  8) & 255);
	const int db = (int)( a        & 255) - (int)( b        & 255);
	const int da = (int)( a >> 24       ) - (int)( b >> 24       );
	const int y = ( 299 * dr + 587 * dg + 114 * db) / 1000;
	const int u = (-169 * dr - 331 * dg + 500 * db) / 1000;
	const int v = ( 500 * dr - 419 * dg -  81 * db) / 1000;
	return 48 * iabs(y) + 7 * iabs(u) + 6 * iabs(v) + 48 * iabs(da);
}

static inline int eq(uint32_t a, uint32_t b) {
	return df(a, b) < 155;
}

/* blend dst toward src by n/256, all four premultiplied channels */
static inline uint32_t blend(uint32_t dst, uint32_t src, int n) {
	uint32_t out = 0;
	for (int shift = 0; shift < 32; shift += 8) {
		const int d = (dst >> shift) & 255;
		const int s = (src >> shift) & 255;
		out |= (uint32_t)(d + (((s - d) * n) >> 8)) << shift;
	}
	return out;
}

/*
 * One corner. e,i,h,f,g,c,d,b,a and the outer pixels follow the bottom-right layout above,
 * rotated by the caller. n3 is the corner sub-pixel, n2 and n1 its two neighbours along the
 * edge directions (left / up in the unrotated layout).
 */
static inline void corner(uint32_t *out, int n1, int n2, int n3,
	uint32_t e, uint32_t i, uint32_t h, uint32_t f, uint32_t g, uint32_t c, uint32_t d, uint32_t b,
	uint32_t f4, uint32_t i4, uint32_t h5, uint32_t i5) {
	if (e == h || e == f) {
		return;
	}
	const int we = df(e, c) + df(e, g) + df(i, h5) + df(i, f4) + 4 * df(h, f);
	const int wi = df(h, d) + df(h, i5) + df(f, i4) + df(f, b) + 4 * df(e, i);
	if (we > wi) {
		return;
	}
	const uint32_t px = (df(e, f) <= df(e, h)) ? f : h;
	if (we < wi && ((!eq(f, b) && !eq(h, d)) || (eq(e, i) && !eq(f, i4) && !eq(h, i5)) || eq(e, g) || eq(e, c))) {
		const int ke = df(f, g);
		const int ki = df(h, c);
		const int left = (2 * ke <= ki) && e != g && d != g;
		const int up = (ke >= 2 * ki) && e != c && b != c;
		if (left && up) {
			out[n3] = blend(out[n3], px, 224);
			out[n2] = blend(out[n2], px, 64);
			out[n1] = out[n2];
		} else if (left) {
			out[n3] = blend(out[n3], px, 192);
			out[n2] = blend(out[n2], px, 64);
		} else if (up) {
			out[n3] = blend(out[n3], px, 192);
			out[n1] = blend(out[n1], px, 64);
		} else {
			out[n3] = blend(out[n3], px, 128);
		}
	} else {
		out[n3] = blend(out[n3], px, 128);
	}
}

void xbr2x(const uint32_t *src, int w, int h, int src_pitch, uint32_t *dst, int dst_pitch) {
#define P(dx, dy) src[CLAMP_Y(y + (dy)) * src_pitch + CLAMP_X(x + (dx))]
#define CLAMP_X(v) ((v) < 0 ? 0 : ((v) >= w ? w - 1 : (v)))
#define CLAMP_Y(v) ((v) < 0 ? 0 : ((v) >= h ? h - 1 : (v)))
	for (int y = 0; y < h; ++y) {
		for (int x = 0; x < w; ++x) {
			const uint32_t a1 = P(-1, -2), b1 = P(0, -2), c1 = P(1, -2);
			const uint32_t a0 = P(-2, -1), pa = P(-1, -1), pb = P(0, -1), pc = P(1, -1), c4 = P(2, -1);
			const uint32_t d0 = P(-2,  0), pd = P(-1,  0), pe = P(0,  0), pf = P(1,  0), f4 = P(2,  0);
			const uint32_t g0 = P(-2,  1), pg = P(-1,  1), ph = P(0,  1), pi = P(1,  1), i4 = P(2,  1);
			const uint32_t g5 = P(-1,  2), h5 = P(0,  2), i5 = P(1,  2);
			/* 0 1
			 * 2 3 */
			uint32_t out[4] = { pe, pe, pe, pe };
			corner(out, 1, 2, 3, pe, pi, ph, pf, pg, pc, pd, pb, f4, i4, h5, i5); /* bottom right */
			corner(out, 0, 3, 1, pe, pc, pf, pb, pi, pa, ph, pd, b1, c1, f4, c4); /* top right */
			corner(out, 2, 1, 0, pe, pa, pb, pd, pc, pg, pf, ph, d0, a0, b1, a1); /* top left */
			corner(out, 3, 0, 2, pe, pg, pd, ph, pa, pi, pb, pf, h5, g5, d0, g0); /* bottom left */
			uint32_t *o = dst + (2 * y) * dst_pitch + 2 * x;
			o[0] = out[0];
			o[1] = out[1];
			o[dst_pitch] = out[2];
			o[dst_pitch + 1] = out[3];
		}
	}
#undef P
#undef CLAMP_X
#undef CLAMP_Y
}

void xbr_unpremultiply(uint32_t *p, int count) {
	for (int i = 0; i < count; ++i) {
		const uint32_t c = p[i];
		const int a = c >> 24;
		if (a == 0 || a == 255) {
			continue;
		}
		const int r = MIN255(((c >> 16) & 255) * 255 / a);
		const int g = MIN255(((c >>  8) & 255) * 255 / a);
		const int b = MIN255(( c        & 255) * 255 / a);
		p[i] = (c & 0xFF000000) | (r << 16) | (g << 8) | b;
	}
}
