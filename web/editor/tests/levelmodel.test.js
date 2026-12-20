'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const LM = require('../levelmodel.js');

const MA = 0; // monsterAttr
const ITEMS = MA + 0x800 + 4 + 400 + 256;
const PLATS = ITEMS + 70 * 7;
const SIZE = PLATS + 16 * 15 + 16;

function rec(type, x, y, spr, opts = {}) {
  const t = LM.MONSTER_TYPES.find(e => e.type === type);
  const b = new Uint8Array(t.len);
  b[0] = t.len; b[1] = type | (opts.expert ? 0x80 : 0);
  b[2] = spr & 255; b[3] = spr >> 8;
  b[4] = opts.flags || 0; b[5] = opts.energy || 3; b[6] = opts.delay || 0; b[7] = opts.tick || 0; b[8] = opts.score || 0;
  b[9] = x & 255; b[10] = x >> 8; b[11] = y & 255; b[12] = y >> 8;
  for (let i = 13; i < t.len; ++i) b[i] = (opts.fill || 0x21) + i;
  return b;
}

function build(recs, itemsOff = 0, monstersOff = 400) {
  const raw = new Uint8Array(SIZE).fill(0xFF);
  let p = MA;
  for (const r of recs) { raw.set(r, p); p += r.length; }
  raw[p] = 0xFF;
  raw[MA + 0x800] = itemsOff & 255; raw[MA + 0x801] = itemsOff >> 8;
  raw[MA + 0x802] = monstersOff & 255; raw[MA + 0x803] = monstersOff >> 8;
  return raw;
}

test('roundtrip', () => {
  const raw = build([rec(1, 100, 200, 405), rec(9, 300, 50, 410, { expert: true }), rec(6, 7, 8, 420)]);
  const before = raw.slice();
  const o = LM.parseObjects(raw, MA);
  assert.equal(o.monsters.length, 3);
  assert.equal(o.monsters[1].type, 9);
  assert.equal(o.monsters[1].expert, true);
  assert.equal(o.monsters[1].params.length, 6);
  assert.equal(o.bytesUsed, 13 + 19 + 21);
  assert.deepEqual(LM.writeMonsters(raw, MA, o.monsters, o.itemsOff, o.monstersOff), { ok: true });
  assert.deepEqual(raw, before);
});

test('type change grows', () => {
  const raw = build([rec(1, 100, 200, 405), rec(2, 300, 50, 410)]);
  const second = raw.slice(13, 28);
  const o = LM.parseObjects(raw, MA);
  const m0 = LM.changeType(o.monsters[0], 9);
  assert.equal(m0.x, 100);
  assert.equal(m0.params.length, 6);
  assert.deepEqual([...m0.params], [0, 0, 0, 0, 0, 0]);
  o.monsters[0] = m0;
  assert.equal(LM.writeMonsters(raw, MA, o.monsters, o.itemsOff, o.monstersOff).ok, true);
  assert.equal(raw[0], 19);
  assert.deepEqual(raw.slice(19, 34), second);
  assert.equal(raw[34], 0xFF);
});

test('overflow refused', () => {
  const raw = build([rec(1, 1, 2, 405)]);
  const before = raw.slice();
  const o = LM.parseObjects(raw, MA);
  const many = [];
  for (let i = 0; i < Math.floor(0x800 / 13) + 1; ++i) many.push({ ...o.monsters[0] });
  const r = LM.writeMonsters(raw, MA, many, o.itemsOff, o.monstersOff);
  assert.equal(r.ok, false);
  assert.ok(r.error);
  assert.deepEqual(raw, before);
});

test('byte limit refused', () => {
  const raw = build([rec(1, 1, 2, 405)]);
  const before = raw.slice();
  const o = LM.parseObjects(raw, MA);
  const big = LM.changeType(o.monsters[0], 6);
  const many = [];
  for (let i = 0; i < 150; ++i) many.push({ ...big });
  const r = LM.writeMonsters(raw, MA, many, o.itemsOff, o.monstersOff);
  assert.equal(r.ok, false);
  assert.match(r.error, /túl nagy \(3151 > 2048 bájt\)/);
  assert.deepEqual(raw, before);
});

test('count limit refused', () => {
  const raw = build([rec(1, 1, 2, 405)]);
  const before = raw.slice();
  const o = LM.parseObjects(raw, MA);
  const many = [];
  for (let i = 0; i < 151; ++i) many.push({ ...o.monsters[0] });
  assert.equal(LM.writeMonsters(raw, MA, many, o.itemsOff, o.monstersOff).ok, false);
  assert.deepEqual(raw, before);
});

test('signed fields round-trip negative values', () => {
  const t9 = LM.MONSTER_TYPES[9], t8 = LM.MONSTER_TYPES[8];
  assert.equal(t9.fields.find(f => f.key === 'unkD').kind, 's16');
  assert.equal(t8.fields.find(f => f.key === 'y_step').kind, 's8');
  assert.equal(LM.MONSTER_TYPES[2].fields.find(f => f.key === 'unkE').kind, 's8');
  const raw = build([rec(9, 1, 2, 405), rec(8, 1, 2, 405)]);
  const o = LM.parseObjects(raw, MA);
  const [a, b] = o.monsters;
  const left = t9.fields[0], step = t9.fields[2], ys = t8.fields[1];
  LM.writeField(a.params, left, -300); LM.writeField(a.params, step, -5); LM.writeField(b.params, ys, -2);
  assert.equal(LM.writeMonsters(raw, MA, o.monsters, o.itemsOff, o.monstersOff).ok, true);
  const o2 = LM.parseObjects(raw, MA);
  assert.equal(LM.readField(o2.monsters[0].params, left), -300);
  assert.equal(LM.readField(o2.monsters[0].params, step), -5);
  assert.equal(LM.readField(o2.monsters[1].params, ys), -2);
});

test('sprite mapping', () => {
  const raw = build([rec(1, 1, 2, 405)], 0, 400);
  const o = LM.parseObjects(raw, MA);
  assert.equal(o.monsters[0].spr, 317);
  o.monsters[0].spr = 317;
  LM.writeMonsters(raw, MA, o.monsters, o.itemsOff, o.monstersOff);
  assert.equal(raw[2] | raw[3] << 8, 405);
});

test('items and platforms', () => {
  const raw = build([rec(1, 1, 2, 405)], 100, 400);
  raw.set([0x10, 0x00, 0x20, 0x00, 110, 0, 5], ITEMS + 7 * 3);
  const rest = [1, 2, 3, 4, 5, 6, 7, 8, 9];
  raw.set([0x30, 0x00, 0x40, 0x00, 120, 0, ...rest], PLATS + 15 * 2);
  const o = LM.parseObjects(raw, MA);
  assert.equal(o.itemsBase, ITEMS);
  assert.equal(o.platformsBase, PLATS);
  assert.deepEqual(o.items, [{ slot: 3, x: 16, y: 32, spr: 63, ydelta: 5 }]);
  assert.equal(o.platforms.length, 1);
  assert.equal(o.platforms[0].slot, 2);
  assert.equal(o.platforms[0].spr, 73);
  assert.deepEqual([...o.platforms[0].rest], rest);
  const before = raw.slice();
  LM.writeItem(raw, o.itemsBase, o.items[0], o.itemsOff);
  LM.writePlatform(raw, o.platformsBase, o.platforms[0], o.itemsOff);
  assert.deepEqual(raw, before);
});

test('free slot', () => {
  const raw = build([rec(1, 1, 2, 405)], 100, 400);
  raw.set([1, 0, 2, 0, 110, 0, 5], ITEMS);
  LM.writeItem(raw, ITEMS, { slot: 0, x: 0, y: 0, spr: null, ydelta: 0 }, 100);
  assert.equal(raw[ITEMS + 4], 0xFF);
  assert.equal(raw[ITEMS + 5], 0xFF);
  LM.writePlatform(raw, PLATS, { slot: 1, x: 0, y: 0, spr: null, rest: new Uint8Array(9) }, 100);
  assert.equal(raw[PLATS + 15 + 4], 0xFF);
  assert.equal(raw[PLATS + 15 + 5], 0xFF);
});

test('anim table', () => {
  const bytes = Uint8Array.from([0x01, 0x7D, 0x02, 0x00, 0x06, 0x00, 0x07, 0x00, 0xFE, 0xFF, 0x00, 0x7D, 0x11, 0x00, 0xFE, 0xFF, 0x01, 0x7D, 0x03, 0x00]);
  const m = LM.parseAnimTable(bytes);
  assert.deepEqual(m.get(2), [318, 319, 329]);
  assert.deepEqual(m.get(3), []);
});

test('type table sanity', () => {
  assert.equal(LM.MONSTER_TYPES.length, 13);
  assert.deepEqual(LM.MONSTER_TYPES.filter(t => t.zone).map(t => t.type), [0, 10]);
  assert.deepEqual(LM.MONSTER_LIMITS, { count: 150, bytes: 0x800 });
  for (const t of LM.MONSTER_TYPES) for (const f of t.fields) assert.ok(f.off >= 13 && f.off < t.len, `type ${t.type} ${f.key}`);
});

test('limits', () => {
  assert.deepEqual({ ...LM.LIMITS }, { monsters: 150, monsterBytes: 0x800, items: 70, platforms: 16, gates: 20 });
  assert.equal(LM.MONSTER_LIMITS.count, LM.LIMITS.monsters);
  assert.equal(LM.MONSTER_LIMITS.bytes, LM.LIMITS.monsterBytes);
  // the item and platform tables are LIMITS long: a sprite in the last slot is parsed
  const raw = build([rec(1, 1, 2, 405)], 0xFFFF, 400);
  raw.set([1, 0, 2, 0, 60, 0, 0], ITEMS + 7 * (LM.LIMITS.items - 1));
  raw.set([1, 0, 2, 0, 70, 0], PLATS + 15 * (LM.LIMITS.platforms - 1));
  const o = LM.parseObjects(raw, MA);
  assert.deepEqual(o.items.map(i => i.slot), [LM.LIMITS.items - 1]);
  assert.deepEqual(o.platforms.map(p => p.slot), [LM.LIMITS.platforms - 1]);
  // 150 monsters fit, the 151st does not
  const m = LM.parseObjects(build([rec(1, 1, 2, 405)]), MA).monsters[0];
  const out = new Uint8Array(SIZE);
  assert.equal(LM.writeMonsters(out, MA, Array(LM.LIMITS.monsters).fill(m), 0, 400).ok, true);
  assert.equal(LM.writeMonsters(out, MA, Array(LM.LIMITS.monsters + 1).fill(m), 0, 400).ok, false);
});

test('copy a monster to another place', () => {
  const raw = build([rec(9, 300, 50, 410, { expert: true, energy: 7, delay: 9, score: 4 }), rec(10, 5 | (6 << 8), 2 | (3 << 8), 420)]);
  const [walker, zone] = LM.parseObjects(raw, MA).monsters;
  const t9 = LM.MONSTER_TYPES.find(t => t.type === 9);
  const [left, right, step, dist] = t9.fields;
  LM.writeField(walker.params, left, 250); LM.writeField(walker.params, right, 400);
  const c = LM.copyMonsterAt(walker, 1000, 64);
  assert.equal(c.x, 1000); assert.equal(c.y, 64);
  assert.equal(c.expert, false);
  assert.deepEqual([c.type, c.spr, c.flags, c.energy, c.delay, c.tick, c.score], [walker.type, walker.spr, walker.flags, 7, 9, walker.tick, 4]);
  assert.equal(LM.readField(c.params, left), 950); // the walking range moves with it
  assert.equal(LM.readField(c.params, right), 1100);
  assert.equal(LM.readField(c.params, step), LM.readField(walker.params, step));
  assert.equal(LM.readField(c.params, dist), LM.readField(walker.params, dist));
  assert.notEqual(c.params, walker.params);
  assert.equal(LM.readField(walker.params, left), 250); // the sample is untouched
  const z = LM.copyMonsterAt(zone, 40 * 16 + 5, 12 * 16 + 15);
  assert.equal(z.x, 40 | (12 << 8)); // column, row: the tile under the point
  assert.equal(z.y, zone.y);          // width, height kept
  assert.deepEqual([...z.params], [...zone.params]);
});

test('move a monster: the walking range moves with it', () => {
  const raw = build([rec(9, 300, 50, 410), rec(5, 100, 60, 410)]);
  const [walker, flyer] = LM.parseObjects(raw, MA).monsters;
  const t9 = LM.MONSTER_TYPES.find(t => t.type === 9);
  const [left, right, step, dist] = t9.fields;
  LM.writeField(walker.params, left, 250); LM.writeField(walker.params, right, 400);
  LM.writeField(walker.params, step, -2); LM.writeField(walker.params, dist, 30);
  assert.equal(LM.moveMonster(walker, 340, 80), walker); // in place
  assert.deepEqual([walker.x, walker.y], [340, 80]);
  assert.equal(LM.readField(walker.params, left), 290);
  assert.equal(LM.readField(walker.params, right), 440);
  assert.equal(LM.readField(walker.params, step), -2); // not a position
  assert.equal(LM.readField(walker.params, dist), 30);
  LM.moveMonster(walker, 0, -5); // clamped to the map, the range shifts by the clamped dx
  assert.deepEqual([walker.x, walker.y], [0, 0]);
  assert.equal(LM.readField(walker.params, left), -50);
  assert.equal(LM.readField(walker.params, right), 100);
  const before = [...flyer.params];
  LM.moveMonster(flyer, 200, 70); // no position fields: params kept
  assert.deepEqual([flyer.x, flyer.y, [...flyer.params]], [200, 70, before]);
  // written back, it reads the same
  assert.equal(LM.writeMonsters(raw, MA, [walker, flyer], 0, 400).ok, true);
  const w2 = LM.parseObjects(raw, MA).monsters[0];
  assert.equal(LM.readField(w2.params, left), -50);
});

test('signed type 2 y_range and type 4 radius', () => {
  assert.equal(LM.MONSTER_TYPES[2].fields.find(f => f.key === 'y_range').kind, 's8');
  assert.equal(LM.MONSTER_TYPES[4].fields.find(f => f.key === 'radius').kind, 's8');
});
