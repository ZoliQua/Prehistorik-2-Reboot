'use strict';
// Prehistorik 2 level viewer and editor.
// The game files come from the player (shared with the web game through IndexedDB, never bundled);
// the engine's decoders (web/editor/editor_tool.c) unpack them. An edited level is saved as
// LEVELx.EDT (the uncompressed level file), which the engine loads instead of LEVELx.SQZ.

const $ = (id) => document.getElementById(id);
const DATA_DIR = '/data';
// in the macOS app (mac/editor) the page is served from the app's data folder: ?native=<token>
const NATIVE = new URLSearchParams(location.search).get('native');
// p2/level.c: level_height_tbl, the map height in tiles (the map is always 256 tiles wide)
const LEVEL_HEIGHTS = [0x31, 0x68, 0x31, 0x2D, 0x80, 0x80, 0x80, 0x56, 0x6E, 0x0C, 0x18, 0x33, 0x33, 0x26, 0xAD, 0x54];
const MAX_GATES = LevelModel.LIMITS.gates, MAX_COLUMNS = 15, MAX_BONUSES = 80;
const SPR_MONSTERS_OFFSET = 312, SPR_COUNT = 461;
const TILE = 16;

let mod = null;
const state = {
  level: 0, light: false,
  raw: null,        // the uncompressed level file being edited
  original: null,   // as loaded (to show unsaved changes)
  union: null,      // UNION.SQZ
  sprites: null,    // SPRITES.SQZ
  sprSizes: null,
  sprOffsets: null,
  selected: null,   // the selected object: { kind: 'monsters' | 'items' | 'platforms', index }
  layout: null,     // offsets inside raw
  objects: null,    // gates and bonuses
  model: null,      // monsters, items and platforms: LevelModel.parseObjects
  animBytes: null,  // monster_anim_tbl of the engine
  anim: null,       // Map<type, sprite numbers>: LevelModel.parseAnimTable
  palette: null,    // 16 [r,g,b]
  tileImages: [],   // 256 canvases (null: empty tile)
  mapCanvas: null,
  spriteCache: new Map(),
  zoom: 1, ox: 0, oy: 0,   // view: screen = (map - o) * zoom
  tool: 'pan', tile: 0,
  undo: [], redo: [], // { label, before, after }: whole copies of raw
  hover: null,
  edited: false,    // an .EDT file exists for this level
};

function status(msg) { $('status').textContent = msg || ''; }
const u16 = (b, o) => b[o] | (b[o + 1] << 8);
const w16 = (b, o, v) => { b[o] = v & 255; b[o + 1] = (v >> 8) & 255; };
const levelChar = (n) => (n < 9 ? String(n + 1) : String.fromCharCode(65 + n - 9));
const levelName = (n) => (n < 10 ? `LEVEL ${n + 1}` : `SECRET ${n - 9}`);

// ---------------------------------------------------------------- files
function syncfs(populate) {
  if (NATIVE) return Promise.resolve();
  return new Promise((res, rej) => mod.FS.syncfs(populate, (e) => (e ? rej(e) : res())));
}
function findFile(name) {
  let names = [];
  try { names = mod.FS.readdir(DATA_DIR); } catch (e) { return null; }
  const hit = names.find((n) => n.toUpperCase() === name.toUpperCase());
  return hit ? `${DATA_DIR}/${hit}` : null;
}
function unpack(name) {
  const path = findFile(name);
  if (!path) return null;
  const p = mod.ccall('ed_unpack', 'number', ['string'], [path]);
  if (!p) return null;
  const size = mod.ccall('ed_size', 'number', [], []);
  const out = mod.HEAPU8.slice(p, p + size);
  mod.ccall('ed_free', null, ['number'], [p]);
  return out;
}
async function importFiles(files) {
  let count = 0;
  for (const f of files) {
    const name = f.name.split('/').pop().toUpperCase();
    if (!/\.(SQZ|TRK)$/.test(name)) continue;
    mod.FS.writeFile(`${DATA_DIR}/${name}`, new Uint8Array(await f.arrayBuffer()));
    count++;
  }
  await syncfs(false);
  return count;
}

// ---------------------------------------------------------------- level data
function parseLevel(raw, level) {
  const h = LEVEL_HEIGHTS[level];
  const mapSize = h << 8;
  let own = 0;
  for (let i = 0; i < 512; i += 2) {
    const n = u16(raw, mapSize + i);
    if (n !== 0xFFFF && n < 0x100) own++;
  }
  const base = mapSize + 512 + own * 128;
  const L = { h, mapSize, tileIndex: mapSize, tileData: mapSize + 512, base };
  L.attr0 = base; L.attr1 = base + 256; L.attr2 = base + 512;
  let p = base + 768;
  L.scrollingTop = p; L.startX = p + 2; L.startY = p + 4; L.tilemapW = p + 6;
  p += 9 + 512; // scrolling mask, front tiles lut
  const objects = { gates: [], bonuses: [] };
  for (let i = 0; i < MAX_GATES; ++i, p += 7) {
    const enter = u16(raw, p), dst = u16(raw, p + 4);
    if (enter !== 0xFFFF && enter !== 0) objects.gates.push({ enter, dst });
  }
  p += MAX_COLUMNS * 10;
  L.monsterAttr = p;
  // monsters, items and platforms: the level model (levelmodel.js)
  const model = LevelModel.parseObjects(raw, L.monsterAttr);
  p = L.monsterAttr + 0x800 + 4;
  for (let i = 0; i < MAX_BONUSES; ++i, p += 5) {
    const count = raw[p + 2], pos = u16(raw, p + 3);
    if (count) objects.bonuses.push({ pos, count, t0: raw[p], t1: raw[p + 1] });
  }
  return { L, objects, model };
}

function vgaPalette(level, light) {
  const p = mod.ccall('ed_palette', 'number', ['number', 'number'], [level, light ? 1 : 0]);
  const pal = [];
  for (let i = 0; i < 16; ++i) {
    const c = [0, 1, 2].map((k) => { const v = mod.HEAPU8[p + i * 3 + k] & 63; return (v << 2) | (v >> 4); });
    pal.push(c);
  }
  return pal;
}

// planar 4 bpp (4 planes of w*h/8 bytes) to an image, colour 0 transparent when asked
function planarImage(src, offset, w, h, pal, transparent) {
  const c = document.createElement('canvas');
  c.width = w; c.height = h;
  const ctx = c.getContext('2d');
  const img = ctx.createImageData(w, h);
  const plane = (w * h) >> 3;
  let any = false;
  for (let y = 0; y < h; ++y) {
    for (let x = 0; x < w; ++x) {
      const byte = offset + y * (w >> 3) + (x >> 3), mask = 0x80 >> (x & 7);
      let color = 0;
      for (let b = 0; b < 4; ++b) if (src[byte + b * plane] & mask) color |= 1 << b;
      const o = (y * w + x) * 4;
      if (transparent && color === 0) continue;
      const [r, g, bl] = pal[color];
      img.data[o] = r; img.data[o + 1] = g; img.data[o + 2] = bl; img.data[o + 3] = 255;
      any = true;
    }
  }
  ctx.putImageData(img, 0, 0);
  return any ? c : null;
}

function buildTiles() {
  const { raw, L, palette } = { raw: state.raw, L: state.layout, palette: state.palette };
  state.tileImages = [];
  for (let t = 0; t < 256; ++t) {
    const n = u16(raw, L.tileIndex + t * 2);
    if (n === 0xFFFF) { state.tileImages.push(null); continue; }
    if (n < 0x100) state.tileImages.push(planarImage(raw, L.tileData + n * 128, 16, 16, palette, false));
    else state.tileImages.push(state.union ? planarImage(state.union, (n - 256) * 128, 16, 16, palette, false) : null);
  }
  // the palette panel: 16x16 tiles
  const tc = $('tiles').getContext('2d');
  tc.fillStyle = '#000'; tc.fillRect(0, 0, 256, 256);
  for (let t = 0; t < 256; ++t) {
    const img = state.tileImages[t];
    if (img) tc.drawImage(img, (t & 15) * 16, (t >> 4) * 16);
  }
  tc.strokeStyle = '#e0a030'; tc.lineWidth = 1;
  tc.strokeRect((state.tile & 15) * 16 + 0.5, (state.tile >> 4) * 16 + 0.5, 15, 15);
  $('tile-sel').textContent = `#${state.tile}`;
}

function drawCell(ctx, mx, my) {
  const t = state.raw[my * 256 + mx];
  const img = state.tileImages[t];
  ctx.fillStyle = `rgb(${state.palette[0].join(',')})`;
  ctx.fillRect(mx * TILE, my * TILE, TILE, TILE);
  if (img) ctx.drawImage(img, mx * TILE, my * TILE);
}

function buildMap() {
  const L = state.layout;
  const c = state.mapCanvas || document.createElement('canvas');
  c.width = 256 * TILE; c.height = L.h * TILE;
  const ctx = c.getContext('2d');
  for (let my = 0; my < L.h; ++my) for (let mx = 0; mx < 256; ++mx) drawCell(ctx, mx, my);
  state.mapCanvas = c;
}

function spriteImage(num) {
  if (!state.sprites || num < 0 || num >= SPR_COUNT) return null;
  if (state.spriteCache.has(num)) return state.spriteCache.get(num);
  let offset = 0, img = null;
  for (let i = 0; i <= num; ++i) {
    let v = state.sprSizes[i * 2];
    v = ((v >> 3) | ((v & 7) << 5)) & 255;
    if (v & 0xE0) { v &= ~0xE0; ++v; }
    const w = v * 8, h = state.sprSizes[i * 2 + 1];
    if (i === num && w > 0 && h > 0 && offset + w * h / 2 <= state.sprites.length) {
      img = planarImage(state.sprites, offset, w, h, state.palette, true);
    }
    offset += w * h / 2;
  }
  state.spriteCache.set(num, img);
  return img;
}

function loadLevel(level) {
  state.level = level;
  const ch = levelChar(level);
  const edited = findFile(`LEVEL${ch}.EDT`);
  let raw = null;
  if (edited) raw = new Uint8Array(mod.FS.readFile(edited));
  if (!raw) raw = unpack(`LEVEL${ch}.SQZ`);
  if (!raw) { status(`LEVEL${ch}.SQZ nem található`); return; }
  state.edited = !!edited;
  state.raw = raw;
  state.original = raw.slice();
  reparse();
  const L = state.layout;
  state.palette = vgaPalette(level, state.light);
  state.spriteCache.clear();
  state.undo = []; state.redo = []; state.selected = null;
  buildTiles();
  buildMap();
  fitView();
  updateSaveState();
  refreshPanels();
  status(`${levelName(level)} · ${256}×${L.h} csempe · ${state.model.items.length} tárgy · ${state.model.monsters.length} szörny`);
}
function reparse() {
  const { L, objects, model } = parseLevel(state.raw, state.level);
  state.layout = L;
  state.objects = objects;
  state.model = model;
  const s = state.selected;
  if (s && !(s.index < model[s.kind].length)) state.selected = null;
}

// ---------------------------------------------------------------- view
const view = $('map');
function resizeCanvas() {
  const r = view.getBoundingClientRect(), dpr = window.devicePixelRatio || 1;
  view.width = Math.round(r.width * dpr); view.height = Math.round(r.height * dpr);
  draw();
}
function fitView() {
  if (!state.layout) return;
  const dpr = window.devicePixelRatio || 1;
  const W = view.width / dpr, H = view.height / dpr;
  const mw = 256 * TILE, mh = state.layout.h * TILE;
  state.zoom = Math.min(W / mw, H / mh);
  state.ox = -(W / state.zoom - mw) / 2;
  state.oy = -(H / state.zoom - mh) / 2;
  draw();
}
function setZoom(z, cx, cy) {
  z = Math.max(0.05, Math.min(16, z));
  const dpr = window.devicePixelRatio || 1;
  if (cx === undefined) { cx = view.width / dpr / 2; cy = view.height / dpr / 2; }
  const mx = state.ox + cx / state.zoom, my = state.oy + cy / state.zoom;
  state.zoom = z;
  state.ox = mx - cx / z; state.oy = my - cy / z;
  draw();
}
function toMap(ev) {
  const r = view.getBoundingClientRect();
  return { x: state.ox + (ev.clientX - r.left) / state.zoom, y: state.oy + (ev.clientY - r.top) / state.zoom };
}

function draw() {
  const ctx = view.getContext('2d');
  const dpr = window.devicePixelRatio || 1;
  ctx.setTransform(1, 0, 0, 1, 0, 0);
  ctx.fillStyle = '#050403'; ctx.fillRect(0, 0, view.width, view.height);
  if (!state.mapCanvas) return;
  const z = state.zoom * dpr;
  ctx.imageSmoothingEnabled = state.zoom < 1;
  ctx.setTransform(z, 0, 0, z, -state.ox * z, -state.oy * z);
  ctx.drawImage(state.mapCanvas, 0, 0);
  const L = state.layout;
  if ($('show-grid').checked && state.zoom >= 1.5) {
    ctx.strokeStyle = 'rgba(255,255,255,0.12)'; ctx.lineWidth = 1 / z;
    ctx.beginPath();
    const x0 = Math.max(0, Math.floor(state.ox / TILE)), x1 = Math.min(256, Math.ceil((state.ox + view.width / z) / TILE));
    const y0 = Math.max(0, Math.floor(state.oy / TILE)), y1 = Math.min(L.h, Math.ceil((state.oy + view.height / z) / TILE));
    for (let x = x0; x <= x1; ++x) { ctx.moveTo(x * TILE, y0 * TILE); ctx.lineTo(x * TILE, y1 * TILE); }
    for (let y = y0; y <= y1; ++y) { ctx.moveTo(x0 * TILE, y * TILE); ctx.lineTo(x1 * TILE, y * TILE); }
    ctx.stroke();
  }
  if ($('show-objects').checked) drawObjects(ctx, z);
  // start position
  const sx = u16(state.raw, L.startX), sy = u16(state.raw, L.startY);
  ctx.strokeStyle = '#40ff60'; ctx.lineWidth = 2 / z;
  ctx.strokeRect(sx - 12, sy - 32, 24, 32);
  label(ctx, z, 'START', sx - 12, sy - 34, '#40ff60');
  if (state.hover && state.tool === 'paint') {
    ctx.globalAlpha = 0.6;
    const img = state.tileImages[state.tile];
    if (img) ctx.drawImage(img, state.hover.mx * TILE, state.hover.my * TILE);
    ctx.globalAlpha = 1;
  }
  if (state.hover) {
    ctx.strokeStyle = '#e0a030'; ctx.lineWidth = 2 / z;
    ctx.strokeRect(state.hover.mx * TILE, state.hover.my * TILE, TILE, TILE);
  }
  $('zoom-label').textContent = `${Math.round(state.zoom * 100)}%`;
}

function label(ctx, z, text, x, y, color) {
  if (state.zoom < 0.6) return;
  ctx.save();
  ctx.setTransform(1, 0, 0, 1, 0, 0);
  ctx.font = `${11 * (window.devicePixelRatio || 1)}px ui-monospace, Menlo, monospace`;
  ctx.fillStyle = color;
  ctx.fillText(text, (x - state.ox) * z, (y - state.oy) * z);
  ctx.restore();
}

// ---------------------------------------------------------------- objects
const isZone = (m) => m.type === 0 || m.type === 10; // x and y are a trigger zone in tiles

// the sprites the engine draws for a monster (p2/level.c: level_update_objects_monsters): the section
// of the monster's type in monster_anim_tbl, from there the first word equal to the sprite number;
// then each frame takes the next non-negative word (a negative one jumps back: the loop). The first
// frame is what the map shows; an empty list: no animation, the engine skips the monster.
const animCache = new Map();
function monsterAnim(m) {
  const b = state.animBytes;
  if (!b) return [];
  const key = m.type * 65536 + m.spr;
  if (animCache.has(key)) return animCache.get(key);
  const end = b.length;
  let p = 0;
  do { p += 2; } while (p < end && (u16(b, p) !== 0x7D01 || u16(b, p + 2) !== m.type));
  p += 4;
  const num = m.spr - SPR_MONSTERS_OFFSET;
  while (p < end && u16(b, p) !== num) p += 2;
  const frames = [], seen = new Set();
  for (let guard = 0; p >= 0 && p < end && guard < 64; ++guard) {
    const w = u16(b, p);
    if (w >= 0x8000) { p += w - 0x10000; continue; }
    if (seen.has(p) || (frames.length && (w === 0x7D00 || w === 0x7D01))) break; // looped, or the section ends
    seen.add(p);
    const f = SPR_MONSTERS_OFFSET + (w & 0x1FFF);
    if (f < SPR_COUNT) frames.push(f);
    p += 2;
  }
  animCache.set(key, frames);
  return frames;
}
const monsterFrame = (m) => { const a = monsterAnim(m); return a.length ? a[0] : null; };

// the rectangle of an object, as p2/level.c level_draw_objects places its sprite:
// the bottom at y, the anchor at spr_offs_tbl from the left; a zone monster: its trigger zone
// (the engine's test is inclusive: column .. column + width, row .. row + height)
function objectRect(kind, o) {
  const spr = kind === 'monsters' ? monsterFrame(o) : o.spr;
  const img = spr === null ? null : spriteImage(spr);
  if (kind === 'monsters' && isZone(o)) {
    return { img, zone: true, x: (o.x & 255) * TILE, y: (o.x >> 8) * TILE, w: ((o.y & 255) + 1) * TILE, h: ((o.y >> 8) + 1) * TILE };
  }
  const w = img ? img.width : 16, h = img ? img.height : 16;
  const ax = (img && state.sprOffsets) ? state.sprOffsets[spr * 2] : (w >> 1);
  return { img, x: o.x - ax, y: o.y - h, w, h };
}
const OBJECT_KINDS = {
  items: { color: '#ffd040', text: (o) => `#${o.spr}`, name: 'tárgy' },
  platforms: { color: '#40c0ff', text: () => 'platform', name: 'platform' },
  monsters: { color: '#ff5050', text: (o) => `type ${o.type}`, name: 'szörny' },
};
// the drawing order: standing decoration monsters (type 1) under everything, then items,
// platforms and the other monsters
function drawList() {
  const m = state.model, out = [];
  m.monsters.forEach((obj, index) => { if (obj.type === 1) out.push({ kind: 'monsters', index, obj }); });
  m.items.forEach((obj, index) => out.push({ kind: 'items', index, obj }));
  m.platforms.forEach((obj, index) => out.push({ kind: 'platforms', index, obj }));
  m.monsters.forEach((obj, index) => { if (obj.type !== 1) out.push({ kind: 'monsters', index, obj }); });
  return out;
}
const selectedObj = () => (state.selected ? state.model[state.selected.kind][state.selected.index] : null);

function drawObjects(ctx, z) {
  const selObj = selectedObj();
  const zones = $('show-zones').checked;
  for (const { kind, obj } of drawList()) {
    const k = OBJECT_KINDS[kind], r = objectRect(kind, obj);
    if (r.zone && !zones) continue;
    const sel = obj === selObj, color = sel ? '#ffffff' : k.color;
    if (r.img) ctx.drawImage(r.img, r.x, r.y);
    ctx.strokeStyle = color; ctx.lineWidth = (sel ? 2 : 1) / z;
    if (r.zone) {
      ctx.fillStyle = 'rgba(255,80,80,0.08)'; ctx.fillRect(r.x, r.y, r.w, r.h);
      ctx.setLineDash([6 / z, 4 / z]);
    } else if (kind === 'monsters' && !r.img) {
      ctx.setLineDash([2 / z, 2 / z]); // no animation for this type: the engine skips it
    }
    ctx.strokeRect(r.x, r.y, r.w, r.h);
    ctx.setLineDash([]);
    label(ctx, z, k.text(obj) + (r.zone ? ' zóna' : '') + (kind === 'monsters' && !r.img ? ' ?' : ''), r.x, r.y - 2, color);
  }
  ctx.lineWidth = 2 / z;
  for (const g of state.objects.gates) {
    const ex = (g.enter & 255) * TILE, ey = (g.enter >> 8) * TILE;
    const dx = (g.dst & 255) * TILE, dy = (g.dst >> 8) * TILE;
    ctx.strokeStyle = '#c060ff';
    ctx.strokeRect(ex, ey, TILE, TILE);
    ctx.setLineDash([6 / z, 4 / z]);
    ctx.beginPath(); ctx.moveTo(ex + 8, ey + 8); ctx.lineTo(dx + 8, dy + 8); ctx.stroke();
    ctx.setLineDash([]);
    label(ctx, z, 'gate', ex, ey - 2, '#c060ff');
  }
}

// ---------------------------------------------------------------- editing
function cellAt(ev) {
  const p = toMap(ev);
  const mx = Math.floor(p.x / TILE), my = Math.floor(p.y / TILE);
  if (!state.layout || mx < 0 || mx >= 256 || my < 0 || my >= state.layout.h) return null;
  return { mx, my, x: Math.round(p.x), y: Math.round(p.y) };
}
let stroke = null; // a paint stroke: { before } (one undo step at pointerup)
function setCell(mx, my, t) {
  const o = my * 256 + mx;
  if (state.raw[o] === t) return;
  state.raw[o] = t;
  drawCell(state.mapCanvas.getContext('2d'), mx, my);
}
const sameBytes = (a, b, from = 0, to = Math.max(a.length, b.length)) => {
  if (a.length !== b.length && to > Math.min(a.length, b.length)) return false;
  for (let i = from; i < to; ++i) if (a[i] !== b[i]) return false;
  return true;
};
const monstersKey = (list) => JSON.stringify(list, (k, v) => (v instanceof Uint8Array ? Array.from(v) : v));

// every edit: snapshot raw, mutate (state.model objects and/or raw), write the model back into raw,
// re-parse, and push { label, before, after } to undo. `before` is given when raw was already changed
// live (a paint stroke, a drag). The monster block is rewritten only when the monsters changed, so
// an edit elsewhere keeps its bytes as they were. Returns false when the model refuses the change.
function commit(label, mutate, before) {
  if (!state.raw) return false;
  if (busy()) { status('Előbb fejezd be a húzást vagy a rajzolást'); return false; }
  before = before || state.raw.slice();
  if (mutate) mutate();
  const m = state.model, raw = state.raw;
  const old = LevelModel.parseObjects(before, state.layout.monsterAttr);
  if (monstersKey(old.monsters) !== monstersKey(m.monsters)) {
    const r = LevelModel.writeMonsters(raw, state.layout.monsterAttr, m.monsters, m.itemsOff, m.monstersOff);
    if (!r.ok) {
      state.raw = before;
      reparse(); afterChange();
      status(`Nem sikerült: ${r.error}`);
      return false;
    }
  }
  for (const it of m.items) LevelModel.writeItem(raw, m.itemsBase, it, m.itemsOff);
  for (const pl of m.platforms) LevelModel.writePlatform(raw, m.platformsBase, pl, m.itemsOff);
  reparse();
  if (!sameBytes(before, state.raw)) {
    state.undo.push({ label, before, after: state.raw.slice() });
    state.redo = [];
  }
  afterChange();
  return true;
}
// a drag or a paint stroke is changing raw live: no other edit, undo or redo until it ends
const busy = () => !!(moving || stroke);
function afterChange() { draw(); updateSaveState(); showObjectInfo(); refreshPanels(); }
// the object list and the property panel (panels.js)
function refreshPanels() {
  if (!window.Panels || !state.model) return;
  Panels.renderList();
  Panels.renderProps();
}
// undo / redo: the whole raw; the tile canvases are rebuilt only when the map or the tiles changed
function restore(bytes) {
  const L = state.layout, mapChanged = !sameBytes(bytes, state.raw, 0, L.base);
  state.raw = bytes.slice();
  reparse();
  if (mapChanged) { buildTiles(); buildMap(); }
  afterChange();
}
function undo() { if (busy()) return; const e = state.undo.pop(); if (e) { state.redo.push(e); restore(e.before); status(`Visszavonva: ${e.label}`); } }
function redo() { if (busy()) return; const e = state.redo.pop(); if (e) { state.undo.push(e); restore(e.after); status(`Újra: ${e.label}`); } }

const clamp = (v, lo, hi) => Math.max(lo, Math.min(hi, Math.round(v)));
// a position in pixels; a zone monster moves by whole tiles (the x bytes: column and row; the y bytes,
// the zone's width and height, are kept)
function setObjectPos(kind, obj, x, y) {
  if (kind === 'monsters' && isZone(obj)) {
    obj.x = clamp(x / TILE, 0, 255) | (clamp(y / TILE, 0, Math.min(255, state.layout.h - 1)) << 8);
    return;
  }
  if (kind === 'monsters') { LevelModel.moveMonster(obj, clamp(x, 0, 0xFFFF), clamp(y, 0, 0xFFFF)); return; } // a walker's range moves too
  obj.x = clamp(x, 0, 0xFFFF);
  obj.y = clamp(y, 0, 0xFFFF);
}
// the position setObjectPos takes (pixels; for a zone its top-left corner)
function objectPos(kind, obj) {
  if (kind === 'monsters' && isZone(obj)) return { x: (obj.x & 255) * TILE, y: (obj.x >> 8) * TILE };
  return { x: obj.x, y: obj.y };
}
// the topmost object under p (map pixels). A zone monster's frame can cover a big part of the
// level, so the other objects come first, and a zone is hit only at its sprite or its border.
function objectAt(p) {
  const list = drawList(); // the topmost first: the last drawn
  const inside = (x, y, w, h) => p.x >= x && p.x < x + w && p.y >= y && p.y < y + h;
  for (let i = list.length - 1; i >= 0; --i) {
    const r = objectRect(list[i].kind, list[i].obj);
    if (!r.zone && inside(r.x, r.y, r.w, r.h)) return list[i];
  }
  if (!$('show-zones').checked) return null;
  const b = Math.max(3, 6 / state.zoom); // the border band, about 6 screen pixels
  for (let i = list.length - 1; i >= 0; --i) {
    const r = objectRect(list[i].kind, list[i].obj);
    if (!r.zone) continue;
    if (r.img && inside(r.x, r.y, r.img.width, r.img.height)) return list[i];
    if (inside(r.x - b, r.y - b, r.w + 2 * b, r.h + 2 * b) && !inside(r.x + b, r.y + b, r.w - 2 * b, r.h - 2 * b)) return list[i];
  }
  return null;
}
function select(kind, index) {
  state.selected = (kind && index >= 0 && index < state.model[kind].length) ? { kind, index } : null;
  if (state.selected) showObjectInfo(); else $('info').textContent = '';
  draw();
  refreshPanels();
}
function kindOf(obj) {
  for (const kind of Object.keys(OBJECT_KINDS)) if (state.model[kind].includes(obj)) return kind;
  return null;
}
// centres the view on an object (of state.model)
function centreOn(obj) {
  const kind = kindOf(obj);
  if (!kind) return;
  const r = objectRect(kind, obj);
  centreAt(r.x + r.w / 2, r.y + r.h / 2);
}
// the map point (pixels) at the centre of the view, inside the map
function viewCentre() {
  const dpr = window.devicePixelRatio || 1;
  const x = state.ox + view.width / dpr / state.zoom / 2, y = state.oy + view.height / dpr / state.zoom / 2;
  return { x: clamp(x, 0, 256 * TILE - 1), y: clamp(y, 0, state.layout.h * TILE - 1) };
}
// centres the view on a point of the map (pixels)
function centreAt(x, y) {
  const dpr = window.devicePixelRatio || 1;
  state.ox = x - view.width / dpr / state.zoom / 2;
  state.oy = y - view.height / dpr / state.zoom / 2;
  draw();
}
function nudgeSelected(dx, dy) {
  const { kind } = state.selected, obj = selectedObj();
  const zone = kind === 'monsters' && isZone(obj);
  if (zone) { dx = Math.sign(dx) * TILE; dy = Math.sign(dy) * TILE; } // a zone: one tile
  commit('áthelyezés', () => { const p = objectPos(kind, obj); setObjectPos(kind, obj, p.x + dx, p.y + dy); });
}
function showObjectInfo() {
  const o = selectedObj();
  if (!o) return;
  const kind = state.selected.kind, k = OBJECT_KINDS[kind];
  let text = `${k.name}   sprite #${o.spr}`;
  if (kind === 'monsters') {
    const t = LevelModel.MONSTER_TYPES.find((e) => e.type === o.type);
    text += `  type ${o.type}${t ? ` (${t.name})` : ''}  energia ${o.energy}`;
    if (monsterFrame(o) === null) text += '\nnincs animációja ennél a típusnál: a játék kihagyja';
    if (isZone(o)) {
      text += `\nzóna    oszlop ${o.x & 255}, sor ${o.x >> 8}\n        szélesség ${o.y & 255}, magasság ${o.y >> 8} (csempe)`;
      $('info').textContent = text;
      return;
    }
  }
  $('info').textContent = `${text}\npozíció ${o.x}, ${o.y}\ncella   ${o.x >> 4}, ${o.y >> 4}`;
}

function pickTile(t) {
  state.tile = t;
  buildTiles();
  draw();
}
function setTool(t) {
  state.tool = t;
  if (t !== 'move' && state.selected) { state.selected = null; refreshPanels(); }
  document.querySelectorAll('[data-tool]').forEach((b) => b.classList.toggle('on', b.dataset.tool === t));
  view.style.cursor = t === 'pan' ? 'grab' : t === 'move' ? 'move' : 'crosshair';
}

let drag = null;
let moving = null;
view.addEventListener('pointerdown', (ev) => {
  if (!state.raw) return;
  view.setPointerCapture(ev.pointerId);
  const cell = cellAt(ev);
  if (ev.button === 1 || state.tool === 'pan' || ev.altKey) {
    drag = { x: ev.clientX, y: ev.clientY, ox: state.ox, oy: state.oy };
    view.style.cursor = 'grabbing';
    return;
  }
  if (!cell) return;
  if (ev.button === 2 || state.tool === 'pick') { pickTile(state.raw[cell.my * 256 + cell.mx]); return; }
  if (state.tool === 'move') {
    const p = toMap(ev), hit = objectAt(p);
    select(hit && hit.kind, hit ? hit.index : -1);
    if (hit) {
      const o = objectPos(hit.kind, hit.obj);
      moving = { kind: hit.kind, obj: hit.obj, px: p.x, py: p.y, ox: o.x, oy: o.y, before: state.raw.slice() };
    }
    return;
  }
  if (state.tool === 'start') {
    const L = state.layout;
    commit('kezdőpont', () => { w16(state.raw, L.startX, cell.x); w16(state.raw, L.startY, cell.y); });
    return;
  }
  if (state.tool === 'paint') {
    stroke = { before: state.raw.slice() };
    setCell(cell.mx, cell.my, state.tile);
    draw();
  }
});
view.addEventListener('pointermove', (ev) => {
  if (drag) {
    state.ox = drag.ox - (ev.clientX - drag.x) / state.zoom;
    state.oy = drag.oy - (ev.clientY - drag.y) / state.zoom;
    draw();
    return;
  }
  if (moving) {
    const p = toMap(ev);
    let x = moving.ox + (p.x - moving.px), y = moving.oy + (p.y - moving.py);
    if (ev.shiftKey) { x = Math.round(x / 16) * 16; y = Math.round(y / 16) * 16; } // Shift: on the tile grid
    setObjectPos(moving.kind, moving.obj, x, y);
    showObjectInfo();
    draw();
    return;
  }
  const cell = cellAt(ev);
  state.hover = state.tool === 'move' ? null : cell;
  if (stroke && cell) setCell(cell.mx, cell.my, state.tile);
  if (state.tool !== 'move' || !state.selected) showInfo(cell);
  draw();
});
const endPointer = () => {
  if (moving) {
    const m = moving;
    moving = null;
    commit('áthelyezés', null, m.before);
  }
  if (drag) { drag = null; setTool(state.tool); }
  if (stroke) { const s = stroke; stroke = null; commit('rajzolás', null, s.before); }
};
view.addEventListener('pointerup', endPointer);
view.addEventListener('pointercancel', endPointer);
view.addEventListener('pointerleave', () => { state.hover = null; draw(); });
view.addEventListener('contextmenu', (ev) => ev.preventDefault());
view.addEventListener('wheel', (ev) => {
  ev.preventDefault();
  const r = view.getBoundingClientRect();
  const cx = ev.clientX - r.left, cy = ev.clientY - r.top;
  if (ev.ctrlKey || ev.metaKey) { // trackpad pinch (or Ctrl + wheel)
    setZoom(state.zoom * Math.exp(-ev.deltaY * 0.01), cx, cy);
  } else if (ev.deltaMode !== 0 || (Math.abs(ev.deltaY) >= 50 && ev.deltaX === 0)) { // mouse wheel: zoom
    setZoom(state.zoom * (ev.deltaY < 0 ? 1.25 : 0.8), cx, cy);
  } else { // trackpad scroll: pan
    state.ox += ev.deltaX / state.zoom; state.oy += ev.deltaY / state.zoom; draw();
  }
}, { passive: false });

$('tiles').addEventListener('pointerdown', (ev) => {
  const r = $('tiles').getBoundingClientRect();
  const x = Math.floor((ev.clientX - r.left) / r.width * 16), y = Math.floor((ev.clientY - r.top) / r.height * 16);
  if (x >= 0 && x < 16 && y >= 0 && y < 16) {
    pickTile(y * 16 + x);
    if (state.tool !== 'paint') setTool('paint');
  }
});

function showInfo(cell) {
  if (!cell || !state.raw) { $('info').textContent = ''; return; }
  const L = state.layout;
  const t = state.raw[cell.my * 256 + cell.mx];
  const hex = (v) => v.toString(16).padStart(2, '0');
  $('info').textContent =
    `cella   ${cell.mx}, ${cell.my}\n` +
    `pixel   ${cell.x}, ${cell.y}\n` +
    `csempe  #${t}\n` +
    `attrib  ${hex(state.raw[L.attr0 + t])} ${hex(state.raw[L.attr1 + t])} ${hex(state.raw[L.attr2 + t])}` +
    `${state.raw[L.attr2 + t] & 0x80 ? '  (animált)' : ''}`;
}

// ---------------------------------------------------------------- saving
function changed() {
  const a = state.raw, b = state.original;
  if (!a || !b) return false;
  for (let i = 0; i < a.length; ++i) if (a[i] !== b[i]) return true;
  return false;
}
function updateSaveState() {
  const ch = levelChar(state.level);
  const parts = [];
  if (state.edited) parts.push(`LEVEL${ch}.EDT a játékban`);
  else parts.push('eredeti pálya');
  if (changed()) parts.push('nem mentett változások');
  $('save-state').textContent = parts.join(' · ');
  $('undo').disabled = !state.undo.length;
  $('redo').disabled = !state.redo.length;
}
// the macOS app's server writes LEVELx.EDT into the data folder
async function nativeRequest(method, name, body) {
  const r = await fetch(`/data/${name}`, { method, body, headers: { 'X-Pre2-Token': NATIVE } });
  if (!r.ok) throw new Error(`${method} ${name}: ${r.status}`);
}
async function save() {
  const ch = levelChar(state.level);
  if (NATIVE) {
    try { await nativeRequest('PUT', `LEVEL${ch}.EDT`, state.raw); } catch (e) { status(`Nem sikerült menteni: ${e.message}`); return; }
  }
  mod.FS.writeFile(`${DATA_DIR}/LEVEL${ch}.EDT`, state.raw);
  await syncfs(false);
  state.original = state.raw.slice();
  state.edited = true;
  updateSaveState();
  status(NATIVE ? `Mentve: LEVEL${ch}.EDT a data mappába (a játék a pálya következő indításakor ezt tölti be)`
    : `Mentve: LEVEL${ch}.EDT (a böngészős játék ezt tölti be)`);
}
function download(name, bytes, type) {
  const url = URL.createObjectURL(new Blob([bytes], { type }));
  const a = document.createElement('a');
  a.href = url; a.download = name; a.click();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
}
async function revert() {
  const ch = levelChar(state.level);
  const path = findFile(`LEVEL${ch}.EDT`);
  if (NATIVE) {
    try { await nativeRequest('DELETE', `LEVEL${ch}.EDT`); } catch (e) { status(`Nem sikerült: ${e.message}`); return; }
  }
  if (path) { mod.FS.unlink(path); await syncfs(false); }
  loadLevel(state.level);
  status(`Az eredeti LEVEL${ch}.SQZ van használatban`);
}

// ---------------------------------------------------------------- start
function initUi() {
  const sel = $('level');
  for (let n = 0; n < 16; ++n) sel.add(new Option(levelName(n), n));
  sel.addEventListener('change', () => { if (!changed() || confirmDiscard()) loadLevel(+sel.value); else sel.value = state.level; });
  $('light').addEventListener('change', () => {
    state.light = $('light').checked;
    state.palette = vgaPalette(state.level, state.light);
    state.spriteCache.clear(); buildTiles(); buildMap(); draw();
  });
  $('zoom-in').onclick = () => setZoom(state.zoom * 1.25);
  $('zoom-out').onclick = () => setZoom(state.zoom * 0.8);
  $('zoom-fit').onclick = fitView;
  $('zoom-1').onclick = () => setZoom(1);
  $('show-grid').onchange = draw;
  $('show-objects').onchange = draw;
  $('show-zones').onchange = draw;
  const toggle = (id) => { const c = $(id); c.checked = !c.checked; c.dispatchEvent(new Event('change')); };
  document.querySelectorAll('[data-tool]').forEach((b) => { b.onclick = () => setTool(b.dataset.tool); });
  $('undo').onclick = undo;
  $('redo').onclick = redo;
  $('save').onclick = save;
  $('library').onclick = () => openLibrary();
  $('download').onclick = () => download(`LEVEL${levelChar(state.level)}.EDT`, state.raw, 'application/octet-stream');
  $('revert').onclick = revert;
  $('png').onclick = () => state.mapCanvas.toBlob((b) => download(`level${state.level + 1}.png`, b, 'image/png'));
  // a mouse click leaves no focus on a toolbar button, so the shortcuts keep working (Tab focus stays)
  document.addEventListener('click', (ev) => {
    const b = ev.target.closest && ev.target.closest('button');
    if (b && ev.detail > 0 && !b.closest('dialog, #props')) b.blur();
    // in the property panel the sprite buttons and the checkbox let go of the focus too (after the
    // label's forwarded click); number fields and selects keep it
    if (ev.detail > 0 && ev.target.closest && ev.target.closest('#props')) {
      const letGo = () => {
        const a = document.activeElement;
        if (a && a.closest('#props') && (a.tagName === 'BUTTON' || (a.tagName === 'INPUT' && ['checkbox', 'radio'].includes(a.type)))) a.blur();
      };
      letGo();
      setTimeout(letGo, 0);
    }
  });
  window.addEventListener('keydown', (ev) => {
    const t = ev.target;
    const mod = ev.metaKey || ev.ctrlKey;
    // one guard: text entry, the property panel and the library dialog keep their keys (only the
    // Cmd/Ctrl shortcuts pass); a focused checkbox/radio must not turn Delete/Backspace into a map action
    const typing = t.tagName === 'SELECT' || t.tagName === 'TEXTAREA' ||
      (t.tagName === 'INPUT' && !['checkbox', 'radio', 'button'].includes(t.type));
    const checkbox = t.tagName === 'INPUT' && ['checkbox', 'radio'].includes(t.type);
    if (!mod && (typing || (t.closest && t.closest('dialog, #props')) ||
        (checkbox && (ev.key === 'Delete' || ev.key === 'Backspace')))) return;
    const k = ev.key.toLowerCase();
    if ((ev.metaKey || ev.ctrlKey) && k === 'z') { ev.preventDefault(); dropFieldEdit(); ev.shiftKey ? redo() : undo(); return; }
    if ((ev.metaKey || ev.ctrlKey) && k === 's') {
      ev.preventDefault();
      if (!state.raw) return;
      if (!ev.shiftKey) save();
      else if (!NATIVE) $('download').click();
      return;
    }
    if (ev.metaKey || ev.ctrlKey) return;
    const step = 64 / state.zoom;
    if (k === '+' || k === '=') setZoom(state.zoom * 1.25);
    else if (k === '-') setZoom(state.zoom * 0.8);
    else if (k === '0') fitView();
    else if (k === '1') setZoom(1);
    else if (k === '2') setZoom(2);
    else if (k === '4') setZoom(4);
    else if (k === 'v') setTool('pan');
    else if (k === 'b') setTool('paint');
    else if (k === 'i') setTool('pick');
    else if (k === 's') setTool('start');
    else if (k === 'm') setTool('move');
    else if (k === 'escape') select(null);
    else if (k === 'g') toggle('show-grid');
    else if (k === 'o') toggle('show-objects');
    else if (k === 'z') toggle('show-zones');
    else if (k === 'p') toggle('light');
    else if (k === 'l') openLibrary();
    else if (k === 'n') $('obj-new').click();
    else if ((k === 'delete' || k === 'backspace') && state.selected) $('obj-delete').click();
    else if (state.selected && k.startsWith('arrow')) {
      const d = ev.shiftKey ? 16 : 1;
      nudgeSelected(k === 'arrowleft' ? -d : k === 'arrowright' ? d : 0, k === 'arrowup' ? -d : k === 'arrowdown' ? d : 0);
    }
    else if (k === 'arrowleft') { state.ox -= step; draw(); }
    else if (k === 'arrowright') { state.ox += step; draw(); }
    else if (k === 'arrowup') { state.oy -= step; draw(); }
    else if (k === 'arrowdown') { state.oy += step; draw(); }
    else return;
    ev.preventDefault();
  });
  window.addEventListener('resize', resizeCanvas);
  window.addEventListener('beforeunload', (ev) => { if (changed()) { ev.preventDefault(); ev.returnValue = ''; } });
  $('pick').addEventListener('change', async (ev) => {
    const n = await importFiles(ev.target.files);
    status(`${n} fájl betöltve`);
    start();
  });
}
// a half-typed property field: back to the model's value and blurred, so its change event cannot
// commit after an undo or redo
function dropFieldEdit() {
  const a = document.activeElement;
  if (!a || a.tagName !== 'INPUT' || !a.closest('#props')) return;
  if (window.Panels) Panels.renderProps(); // the updaters write the model values into the fields
  a.blur();
}
// the library (library.js) opens on the object list's tab
function openLibrary(tab) {
  tab = tab || (window.Panels ? Panels.tab() : 'monsters');
  if (tab === 'gates') tab = 'monsters'; // the library has monsters, items and platforms
  if (window.Library && state.raw) window.Library.open(tab);
}
function confirmDiscard() {
  return window.confirm('A nem mentett változások elvesznek. Folytatod?');
}

function start() {
  if (!findFile('LEVEL1.SQZ')) { $('drop').hidden = false; return; }
  $('drop').hidden = true;
  if (window.Library) Library.reset(); // the library harvests the (maybe new) original levels again
  state.union = unpack('UNION.SQZ');
  state.sprites = unpack('SPRITES.SQZ');
  const p = mod.ccall('ed_sprite_sizes', 'number', [], []);
  state.sprSizes = mod.HEAPU8.slice(p, p + SPR_COUNT * 2);
  const q = mod.ccall('ed_sprite_offsets', 'number', [], []);
  state.sprOffsets = mod.HEAPU8.slice(q, q + SPR_COUNT * 2);
  const a = mod.ccall('ed_monster_anim', 'number', [], []);
  state.animBytes = mod.HEAPU8.slice(a, a + mod.ccall('ed_monster_anim_size', 'number', [], []));
  state.anim = LevelModel.parseAnimTable(state.animBytes);
  resizeCanvas();
  const want = parseInt(new URLSearchParams(location.search).get('level') || '1', 10) - 1;
  const level = want >= 0 && want < 16 ? want : 0;
  $('level').value = level;
  loadLevel(level);
}

(async () => {
  initUi();
  setTool('pan');
  mod = await createPre2Editor({ print: () => {}, printErr: (t) => console.warn(t) });
  mod.FS.mkdir(DATA_DIR);
  if (NATIVE) {
    // the files the editor reads, from the app's data folder
    document.body.classList.add('native');
    const names = await (await fetch('/api/files')).json();
    const want = names.filter((n) => /^(LEVEL[1-9A-G]\.(SQZ|EDT)|UNION\.SQZ|SPRITES\.SQZ)$/i.test(n));
    await Promise.all(want.map(async (n) => {
      const r = await fetch(`/data/${n}`);
      if (r.ok) mod.FS.writeFile(`${DATA_DIR}/${n.toUpperCase()}`, new Uint8Array(await r.arrayBuffer()));
    }));
  } else {
    mod.FS.mount(mod.IDBFS, {}, DATA_DIR);
    await syncfs(true);
  }
  window.__editor = {
    state, mod, changed, commit, select, centreOn, centreAt, status, setTool, openLibrary,
    spriteImage, monsterFrame, monsterAnim, objectRect, isZone, busy, SPR_COUNT, SPR_MONSTERS_OFFSET, TILE,
    unpack, parseLevel, levelChar, viewCentre,
  };
  start();
})();
