#!/usr/bin/env python3
"""Builds an HD pack for the Prehistorik 2 port from the game's own graphics.

1. Dump the graphics of your copy of the game (nothing leaves your machine):
       blues --datapath=DATA --hd-dump=DUMP
2. Build the pack with an AI upscaler (Upscayl / Real-ESRGAN, upscayl-bin):
       build_pack.py DUMP DATA/hd [--model ultramix-balanced-4x]
3. Start the game and choose HD MODE PACK in 4-SETTINGS (or --filter=hdpack).

Every pack entry keeps the original 1x image: the game uses an HD image only when the pixels
on screen are exactly the original ones, otherwise it falls back to xBR (see hd.h).
The pack is made from copyrighted game graphics: keep it for yourself, do not publish it.
"""
import argparse
import hashlib
import os
import shutil
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image

SCALE = 4
UPSCAYL = '/Applications/Upscayl.app/Contents/Resources/bin/upscayl-bin'
MODELS = '/Applications/Upscayl.app/Contents/Resources/models'
MASK64 = (1 << 64) - 1


def fnv(idx):
    """hd_hash() of hd.c: FNV-1a 64 over w, h and the indexed pixels."""
    h, w = idx.shape
    v = 0xcbf29ce484222325
    v = ((v ^ w) * 0x100000001b3) & MASK64
    v = ((v ^ h) * 0x100000001b3) & MASK64
    for b in idx.tobytes():
        v = ((v ^ b) * 0x100000001b3) & MASK64
    return v


def cell_hash(tile_hash, cell):
    """hd_cell_hash() of hd.c."""
    return ((tile_hash ^ ((cell & 0xFFFFFFFF) * 0x9E3779B97F4A7C15 & MASK64)) * 0x100000001b3) & MASK64


def read_idx(path):
    data = open(path, 'rb').read()
    w = data[0] | (data[1] << 8)
    h = data[2] | (data[3] << 8)
    return np.frombuffer(data[4:4 + w * h], dtype=np.uint8).reshape(h, w)


class Upscaler:
    def __init__(self, model, tmp):
        self.model = model
        self.tmp = tmp
        self.count = 0

    def rgb(self, img):
        """img: HxWx3 uint8 -> (4H)x(4W)x3 uint8, in chunks for big images."""
        h, w, _ = img.shape
        chunk, pad = 512, 16
        if w <= chunk + 2 * pad and h <= chunk + 2 * pad:
            return self._run(img)
        out = np.zeros((h * SCALE, w * SCALE, 3), dtype=np.uint8)
        for y in range(0, h, chunk):
            for x in range(0, w, chunk):
                x0, y0 = max(0, x - pad), max(0, y - pad)
                x1, y1 = min(w, x + chunk + pad), min(h, y + chunk + pad)
                part = img[y0:y1, x0:x1]
                if not part.any():
                    continue
                up = self._run(part)
                cx1, cy1 = min(w, x + chunk), min(h, y + chunk)
                out[y * SCALE:cy1 * SCALE, x * SCALE:cx1 * SCALE] = \
                    up[(y - y0) * SCALE:(cy1 - y0) * SCALE, (x - x0) * SCALE:(cx1 - x0) * SCALE]
        return out

    def _run(self, img):
        self.count += 1
        src = os.path.join(self.tmp, 'in%d.png' % self.count)
        dst = os.path.join(self.tmp, 'out%d.png' % self.count)
        Image.fromarray(img, 'RGB').save(src)
        subprocess.run([UPSCAYL, '-i', src, '-o', dst, '-s', str(SCALE), '-m', MODELS, '-n', self.model, '-f', 'png'],
                       check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        out = np.asarray(Image.open(dst).convert('RGB'))
        os.remove(src)
        os.remove(dst)
        h, w, _ = img.shape
        if out.shape[:2] != (h * SCALE, w * SCALE):
            out = np.asarray(Image.fromarray(out).resize((w * SCALE, h * SCALE), Image.LANCZOS))
        return out

    def rgba(self, img):
        """img: HxWx4 uint8 with hard alpha -> (4H)x(4W)x4, colours bled under the transparent pixels."""
        alpha = img[:, :, 3]
        rgb = bleed(img[:, :, :3], alpha > 0)
        up = self.rgb(rgb)
        if alpha.min() == 255:
            a = np.full(up.shape[:2], 255, dtype=np.uint8)
        else:
            mask = np.repeat(alpha[:, :, None], 3, axis=2)
            am = self.rgb(mask)[:, :, 0].astype(np.float32) / 255.0
            am = np.clip((am - 0.5) * 3.0 + 0.5, 0.0, 1.0)  # keep the pixel art edges crisp
            a = (am * 255 + 0.5).astype(np.uint8)
        return np.dstack([up, a])


def bleed(rgb, opaque, steps=6):
    """Fills the transparent pixels with the colour of their opaque neighbours (no dark halos)."""
    rgb = rgb.astype(np.float32).copy()
    known = opaque.copy()
    if known.all():
        return rgb.astype(np.uint8)
    if not known.any():
        return np.zeros_like(rgb, dtype=np.uint8)
    for _ in range(steps):
        acc = np.zeros_like(rgb)
        cnt = np.zeros(known.shape, dtype=np.float32)
        for dy, dx in ((-1, 0), (1, 0), (0, -1), (0, 1)):
            k = np.roll(known, (dy, dx), axis=(0, 1))
            c = np.roll(rgb, (dy, dx), axis=(0, 1))
            acc += c * k[:, :, None]
            cnt += k
        new = (~known) & (cnt > 0)
        rgb[new] = acc[new] / cnt[new][:, None]
        known |= new
        if known.all():
            break
    rgb[~known] = rgb[known].mean(axis=0)
    return np.clip(rgb, 0, 255).astype(np.uint8)


def parse_dump(path):
    sprites, levels = [], []
    lines = open(path).read().split('\n')
    i = 0
    while i < len(lines):
        f = lines[i].split()
        i += 1
        if not f:
            continue
        if f[0] == 'sprite':
            sprites.append((int(f[2], 16), int(f[3]), int(f[4]), int(f[5]), int(f[6])))
        elif f[0] == 'level':
            light = len(f) > 2 and f[2] == 'light'
            levels.append({'num': int(f[1]), 'suffix': '_light' if light else '', 'tiles': {}, 'map': None})
        elif f[0] == 'tile':
            levels[-1]['tiles'][int(f[1])] = (int(f[2], 16), int(f[3]), int(f[4]))
        elif f[0] == 'map':
            w, h = int(f[1]), int(f[2])
            levels[-1]['map'] = [list(map(int, lines[i + j].split())) for j in range(h)]
            i += h
    return sprites, levels


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('dump', help='directory written by blues --hd-dump')
    ap.add_argument('out', help='pack directory, usually DATA/hd')
    ap.add_argument('--model', default='ultramix-balanced-4x', help='Upscayl model name')
    ap.add_argument('--levels', default='', help='comma separated level numbers, or none (default: all)')
    ap.add_argument('--pictures', default='', help='directory written with BLUES_HD_DUMP_PICTURES (menus, screens)')
    ap.add_argument('--append', action='store_true', help='add to an existing pack.txt instead of replacing it')
    args = ap.parse_args()
    if not os.path.exists(UPSCAYL):
        sys.exit('upscayl-bin not found: install Upscayl (brew install --cask upscayl)')
    sprites, levels = parse_dump(os.path.join(args.dump, 'dump.txt'))
    if args.levels:
        keep = set() if args.levels == 'none' else set(int(n) for n in args.levels.split(','))
        levels = [lv for lv in levels if lv['num'] in keep]
    os.makedirs(args.out, exist_ok=True)
    tmp = tempfile.mkdtemp(prefix='hdpack')
    up = Upscaler(args.model, tmp)
    atlases, entries = [], []
    done = {}  # content digest -> atlas id, to share identical images between levels

    def add_atlas(name, ref_rgba, hd_rgba):
        aid = len(atlases)
        Image.fromarray(ref_rgba, 'RGBA').save(os.path.join(args.out, name + '.png'))
        Image.fromarray(hd_rgba, 'RGBA').save(os.path.join(args.out, name + '_hd.png'), compress_level=6)
        atlases.append((aid, name + '.png', name + '_hd.png'))
        return aid

    for lv in levels:
        n = lv['num']
        tag = '%02d%s' % (n, lv['suffix'])
        print('level %s' % tag, flush=True)
        base = os.path.join(args.dump, 'level' + tag)
        # background picture: 16x16 blocks
        idx = read_idx(base + '_back.idx')
        ref = np.asarray(Image.open(base + '_back.png').convert('RGBA'))
        key = hashlib.sha1(idx.tobytes() + ref.tobytes()).hexdigest()
        if key not in done:
            hd = up.rgba(ref)
            aid = done[key] = add_atlas('back' + tag, ref, hd)
            for y in range(0, idx.shape[0] - 15, 16):
                for x in range(0, idx.shape[1] - 15, 16):
                    entries.append(('b', fnv(idx[y:y + 16, x:x + 16]), aid, x, y, 16, 16))
        # sprites, once per palette
        ref = np.asarray(Image.open(base + '_sprites.png').convert('RGBA'))
        key = hashlib.sha1(ref.tobytes()).hexdigest()
        if key not in done:
            hd = up.rgba(ref)
            aid = done[key] = add_atlas('sprites' + tag, ref, hd)
            for h_, x, y, w, h in sprites:
                entries.append(('s', h_, aid, x, y, w, h))
        # the map, upscaled whole: each place of a tile ('c' entries) comes from it, seamless with its
        # neighbours; the tiles alone ('t', used when a tile changed or is animated) are the median
        # of their places, or for the animation frames upscaled tiled with themselves
        tref = np.asarray(Image.open(base + '_tiles.png').convert('RGBA'))
        mref = np.asarray(Image.open(base + '_map.png').convert('RGBA'))
        mhd = up.rgba(mref)
        T = 16 * SCALE
        CH = 256  # map chunk, in 1x pixels
        mh, mw = mref.shape[:2]
        for cy in range(0, mh, CH):
            for cx in range(0, mw, CH):
                cref = mref[cy:cy + CH, cx:cx + CH]
                if not cref[:, :, 3].any():
                    continue
                aid = add_atlas('map%s_%d_%d' % (tag, cx // CH, cy // CH), np.ascontiguousarray(cref),
                                np.ascontiguousarray(mhd[cy * SCALE:(cy + CH) * SCALE, cx * SCALE:(cx + CH) * SCALE]))
                for my in range(cy // 16, min(mh, cy + CH) // 16):
                    for mx in range(cx // 16, min(mw, cx + CH) // 16):
                        t = lv['map'][my][mx]
                        if t in lv['tiles']:
                            cell = (n << 16) | ((my << 8) | mx)
                            entries.append(('c', cell_hash(lv['tiles'][t][0], cell), aid, mx * 16 - cx, my * 16 - cy, 16, 16))
        samples = {}
        for my, row in enumerate(lv['map']):
            for mx, t in enumerate(row):
                if t not in lv['tiles'] or len(samples.get(t, ())) >= 31:
                    continue
                samples.setdefault(t, []).append(mhd[my * T:(my + 1) * T, mx * T:(mx + 1) * T])
        del mhd
        thd = np.zeros((256 * SCALE, 256 * SCALE, 4), dtype=np.uint8)
        missing = [t for t in lv['tiles'] if t not in samples]
        if missing:
            cols = 16
            rows = (len(missing) + cols - 1) // cols
            sheet = np.zeros((rows * 48, cols * 48, 4), dtype=np.uint8)
            for k, t in enumerate(missing):
                _, tx, ty = lv['tiles'][t]
                tile = tref[ty:ty + 16, tx:tx + 16]
                sx, sy = (k % cols) * 48, (k // cols) * 48
                sheet[sy:sy + 48, sx:sx + 48] = np.tile(tile, (3, 3, 1))
            shd = up.rgba(sheet)
            for k, t in enumerate(missing):
                _, tx, ty = lv['tiles'][t]
                sx, sy = (k % cols) * 48 * SCALE + T, (k // cols) * 48 * SCALE + T
                thd[ty * SCALE:ty * SCALE + T, tx * SCALE:tx * SCALE + T] = shd[sy:sy + T, sx:sx + T]
        for t, crops in samples.items():
            _, tx, ty = lv['tiles'][t]
            thd[ty * SCALE:ty * SCALE + T, tx * SCALE:tx * SCALE + T] = np.median(np.stack(crops), axis=0).astype(np.uint8)
        aid = add_atlas('tiles' + tag, tref, thd)
        for t, (h_, tx, ty) in lv['tiles'].items():
            entries.append(('t', h_, aid, tx, ty, 16, 16))
    if args.pictures:
        seen = set()
        names = sorted(f[:-4] for f in os.listdir(args.pictures) if f.startswith('picture') and f.endswith('.idx'))
        for name in names:
            idx = read_idx(os.path.join(args.pictures, name + '.idx'))
            ref = np.asarray(Image.open(os.path.join(args.pictures, name + '.png')).convert('RGBA'))
            if (ref[:, :, :3].max(axis=2) < 8).mean() > 0.6:
                continue  # mostly black: transitions, fades
            blocks = []
            for y in range(0, idx.shape[0] - 15, 16):
                for x in range(0, idx.shape[1] - 15, 16):
                    key = (fnv(idx[y:y + 16, x:x + 16]), ref[y:y + 16, x:x + 16].tobytes())
                    if key not in seen:
                        blocks.append((key, x, y))
            if len(blocks) < 8:
                continue  # already covered by an earlier picture
            print('picture %s: %d new blocks' % (name, len(blocks)), flush=True)
            aid = add_atlas('p' + name, ref, up.rgba(ref))
            for key, x, y in blocks:
                seen.add(key)
                entries.append(('b', key[0], aid, x, y, 16, 16))
    first = 0
    mode = 'w'
    if args.append and os.path.exists(os.path.join(args.out, 'pack.txt')):
        old = [l for l in open(os.path.join(args.out, 'pack.txt')) if l.startswith('atlas')]
        first = 1 + max(int(l.split()[1]) for l in old) if old else 0
        mode = 'a'
    with open(os.path.join(args.out, 'pack.txt'), mode) as fp:
        if mode == 'w':
            fp.write('pack 1\nscale %d\n# made with %s\n' % (SCALE, args.model))
        atlases = [(aid + first, ref, hd) for aid, ref, hd in atlases]
        entries = [(k, h_, aid + first, x, y, w, h) for k, h_, aid, x, y, w, h in entries]
        for aid, ref, hd in atlases:
            fp.write('atlas %d %s %s\n' % (aid, ref, hd))
        for kind, h_, aid, x, y, w, h in entries:
            fp.write('e %s %016x %d %d %d %d %d\n' % (kind, h_, aid, x, y, w, h))
    shutil.rmtree(tmp, ignore_errors=True)
    print('%d atlases, %d entries, %d upscaler runs -> %s' % (len(atlases), len(entries), up.count, args.out))


if __name__ == '__main__':
    main()
