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
const MAX_GATES = 20, MAX_COLUMNS = 15, MAX_BONUSES = 80, MAX_ITEMS = 70, MAX_PLATFORMS = 16;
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
  selected: null,   // the object being moved: { kind, obj }
  layout: null,     // offsets inside raw
  objects: null,
  palette: null,    // 16 [r,g,b]
  tileImages: [],   // 256 canvases (null: empty tile)
  mapCanvas: null,
  spriteCache: new Map(),
  zoom: 1, ox: 0, oy: 0,   // view: screen = (map - o) * zoom
  tool: 'pan', tile: 0,
  undo: [], redo: [],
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
  const objects = { gates: [], monsters: [], items: [], platforms: [], bonuses: [] };
  for (let i = 0; i < MAX_GATES; ++i, p += 7) {
    const enter = u16(raw, p), dst = u16(raw, p + 4);
    if (enter !== 0xFFFF && enter !== 0) objects.gates.push({ enter, dst });
  }
  p += MAX_COLUMNS * 10;
  const monsterAttr = p;
  while (p < raw.length && raw[p] < 50 && raw[p] > 0) {
    const len = raw[p];
    objects.monsters.push({ offset: p, xo: p + 9, yo: p + 11, type: raw[p + 1] & 0x7F, spr: u16(raw, p + 2), energy: raw[p + 5],
      x: u16(raw, p + 9), y: u16(raw, p + 11) });
    p += len;
  }
  p = monsterAttr + 0x800;
  const itemsOff = u16(raw, p), monstersOff = u16(raw, p + 2);
  p += 4;
  for (let i = 0; i < MAX_BONUSES; ++i, p += 5) {
    const count = raw[p + 2], pos = u16(raw, p + 3);
    if (count) objects.bonuses.push({ pos, count, t0: raw[p], t1: raw[p + 1] });
  }
  p += 256; // tile attributes 3
  for (let i = 0; i < MAX_ITEMS; ++i, p += 7) {
    const spr = u16(raw, p + 4);
    if (spr !== 0xFFFF) objects.items.push({ offset: p, xo: p, yo: p + 2, x: u16(raw, p), y: u16(raw, p + 2), spr: spr - itemsOff + 53 });
  }
  for (let i = 0; i < MAX_PLATFORMS; ++i, p += 15) {
    const spr = u16(raw, p + 4);
    if (spr !== 0xFFFF) objects.platforms.push({ offset: p, xo: p, yo: p + 2, x: u16(raw, p), y: u16(raw, p + 2), spr: spr - itemsOff + 53 });
  }
  for (const m of objects.monsters) { // p2/level.c: load_level_data_fix_monsters_spr_num
    if (itemsOff === 0xFFFF || m.spr === 0xFFFF) continue;
    if (m.spr >= monstersOff) m.spr = m.spr - monstersOff + SPR_MONSTERS_OFFSET;
    else if (m.spr >= itemsOff) m.spr = m.spr - itemsOff + 53;
  }
  return { L, objects };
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
  const { L, objects } = parseLevel(raw, level);
  state.layout = L;
  state.objects = objects;
  state.palette = vgaPalette(level, state.light);
  state.spriteCache.clear();
  state.undo = []; state.redo = []; state.selected = null;
  buildTiles();
  buildMap();
  fitView();
  updateSaveState();
  status(`${levelName(level)} · ${256}×${L.h} csempe · ${objects.items.length} tárgy · ${objects.monsters.length} szörny`);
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

// the rectangle of an object's sprite, as p2/level.c level_draw_objects places it:
// the bottom at y, the anchor at spr_offs_tbl from the left
function objectRect(o) {
  const img = spriteImage(o.spr);
  const w = img ? img.width : 16, h = img ? img.height : 16;
  const ax = (img && state.sprOffsets && o.spr >= 0 && o.spr < SPR_COUNT) ? state.sprOffsets[o.spr * 2] : (w >> 1);
  return { img, x: o.x - ax, y: o.y - h, w, h };
}
const OBJECT_KINDS = [
  { list: 'items', color: '#ffd040', text: (o) => `#${o.spr}`, name: 'tárgy' },
  { list: 'platforms', color: '#40c0ff', text: () => 'platform', name: 'platform' },
  { list: 'monsters', color: '#ff5050', text: (o) => `type ${o.type}`, name: 'szörny' },
];

function drawObjects(ctx, z) {
  const o = state.objects;
  for (const k of OBJECT_KINDS) {
    for (const obj of o[k.list]) {
      const r = objectRect(obj);
      if (r.img) ctx.drawImage(r.img, r.x, r.y);
      const sel = state.selected && state.selected.obj === obj;
      ctx.strokeStyle = sel ? '#ffffff' : k.color; ctx.lineWidth = (sel ? 2 : 1) / z;
      ctx.strokeRect(r.x, r.y, r.w, r.h);
      label(ctx, z, k.text(obj), r.x, r.y - 2, sel ? '#ffffff' : k.color);
    }
  }
  ctx.lineWidth = 2 / z;
  for (const g of o.gates) {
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
let stroke = null;
function setCell(mx, my, t) {
  const o = my * 256 + mx;
  const old = state.raw[o];
  if (old === t) return;
  stroke.push({ o, old, t });
  state.raw[o] = t;
  drawCell(state.mapCanvas.getContext('2d'), mx, my);
}
function applyChanges(list, forward) {
  for (const c of (forward ? list : [...list].reverse())) {
    if (c.kind === 'obj') {
      setObjectPos(c.obj, forward ? c.x : c.ox, forward ? c.y : c.oy);
      continue;
    }
    if (c.kind === 'start') {
      w16(state.raw, state.layout.startX, forward ? c.x : c.ox);
      w16(state.raw, state.layout.startY, forward ? c.y : c.oy);
      continue;
    }
    state.raw[c.o] = forward ? c.t : c.old;
    drawCell(state.mapCanvas.getContext('2d'), c.o & 255, c.o >> 8);
  }
  draw(); updateSaveState();
}
function setObjectPos(obj, x, y) {
  obj.x = Math.max(0, Math.min(0xFFFF, Math.round(x)));
  obj.y = Math.max(0, Math.min(0xFFFF, Math.round(y)));
  w16(state.raw, obj.xo, obj.x);
  w16(state.raw, obj.yo, obj.y);
}
function objectAt(p) {
  // the topmost first: monsters are drawn last
  for (let i = OBJECT_KINDS.length - 1; i >= 0; --i) {
    const k = OBJECT_KINDS[i], list = state.objects[k.list];
    for (let j = list.length - 1; j >= 0; --j) {
      const r = objectRect(list[j]);
      if (p.x >= r.x && p.x < r.x + r.w && p.y >= r.y && p.y < r.y + r.h) return { kind: k, obj: list[j] };
    }
  }
  return null;
}
function nudgeSelected(dx, dy) {
  const obj = state.selected.obj;
  const c = { kind: 'obj', obj, ox: obj.x, oy: obj.y, x: obj.x + dx, y: obj.y + dy };
  state.undo.push([c]); state.redo = [];
  applyChanges([c], true);
  showObjectInfo();
}
function showObjectInfo() {
  const s = state.selected;
  if (!s) return;
  const o = s.obj;
  $('info').textContent = `${s.kind.name}   sprite #${o.spr}${o.type !== undefined ? `  type ${o.type}` : ''}` +
    `${o.energy !== undefined ? `  energia ${o.energy}` : ''}\npozíció ${o.x}, ${o.y}\ncella   ${o.x >> 4}, ${o.y >> 4}`;
}

function undo() { const s = state.undo.pop(); if (s) { applyChanges(s, false); state.redo.push(s); } }
function redo() { const s = state.redo.pop(); if (s) { applyChanges(s, true); state.undo.push(s); } }
function pickTile(t) {
  state.tile = t;
  buildTiles();
  draw();
}
function setTool(t) {
  state.tool = t;
  if (t !== 'move') state.selected = null;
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
    const hit = objectAt(toMap(ev));
    state.selected = hit;
    if (hit) {
      const p = toMap(ev);
      moving = { obj: hit.obj, px: p.x, py: p.y, ox: hit.obj.x, oy: hit.obj.y };
      showObjectInfo();
    }
    draw();
    return;
  }
  if (state.tool === 'start') {
    const L = state.layout;
    const c = { kind: 'start', x: cell.x, y: cell.y, ox: u16(state.raw, L.startX), oy: u16(state.raw, L.startY) };
    state.undo.push([c]); state.redo = [];
    applyChanges([c], true);
    return;
  }
  if (state.tool === 'paint') {
    stroke = [];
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
    setObjectPos(moving.obj, x, y);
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
    const o = moving.obj;
    if (o.x !== moving.ox || o.y !== moving.oy) {
      state.undo.push([{ kind: 'obj', obj: o, ox: moving.ox, oy: moving.oy, x: o.x, y: o.y }]);
      state.redo = [];
    }
    moving = null;
    updateSaveState();
  }
  if (drag) { drag = null; setTool(state.tool); }
  if (stroke) { if (stroke.length) { state.undo.push(stroke); state.redo = []; } stroke = null; updateSaveState(); }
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
  document.querySelectorAll('[data-tool]').forEach((b) => { b.onclick = () => setTool(b.dataset.tool); });
  $('undo').onclick = undo;
  $('redo').onclick = redo;
  $('save').onclick = save;
  $('download').onclick = () => download(`LEVEL${levelChar(state.level)}.EDT`, state.raw, 'application/octet-stream');
  $('revert').onclick = revert;
  $('png').onclick = () => state.mapCanvas.toBlob((b) => download(`level${state.level + 1}.png`, b, 'image/png'));
  window.addEventListener('keydown', (ev) => {
    if (ev.target.tagName === 'SELECT') return;
    const k = ev.key.toLowerCase();
    if ((ev.metaKey || ev.ctrlKey) && k === 'z') { ev.preventDefault(); ev.shiftKey ? redo() : undo(); return; }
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
    else if (k === 'escape') { state.selected = null; draw(); }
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
function confirmDiscard() {
  return window.confirm('A nem mentett változások elvesznek. Folytatod?');
}

function start() {
  if (!findFile('LEVEL1.SQZ')) { $('drop').hidden = false; return; }
  $('drop').hidden = true;
  state.union = unpack('UNION.SQZ');
  state.sprites = unpack('SPRITES.SQZ');
  const p = mod.ccall('ed_sprite_sizes', 'number', [], []);
  state.sprSizes = mod.HEAPU8.slice(p, p + SPR_COUNT * 2);
  const q = mod.ccall('ed_sprite_offsets', 'number', [], []);
  state.sprOffsets = mod.HEAPU8.slice(q, q + SPR_COUNT * 2);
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
  window.__editor = { state, mod, changed };
  start();
})();
