'use strict';
// Level object model: monsters, items, platforms (pure, DOM-free).
// Byte layouts follow p2/resource.c (load_level_data) and p2/level.c (sprite fix-ups).
(function () {
  const SPR_ITEMS_BASE = 53, SPR_MONSTERS_OFFSET = 312;
  // the level file's fixed tables (p2/resource.c): monsters in a 0x800 byte block, item, platform and gate slots
  const LIMITS = Object.freeze({ monsters: 150, monsterBytes: 0x800, items: 70, platforms: 16, gates: 20 });
  const MAX_ITEMS = LIMITS.items, MAX_PLATFORMS = LIMITS.platforms, MAX_BONUSES = 80;
  const MONSTER_LIMITS = Object.freeze({ count: LIMITS.monsters, bytes: LIMITS.monsterBytes });
  const ANIM_MARKER = 0x7D01, ANIM_END = 0x7D00;

  const f = (off, key, label, kind, min, max) => ({ off, key, label, kind: kind || 'u8', min, max });
  const U8 = (off, key, label) => f(off, key, label, 'u8', 0, 255);
  const S8 = (off, key, label) => f(off, key, label, 's8', -128, 127);
  const S16 = (off, key, label) => f(off, key, label, 's16', -32768, 32767);

  const MONSTER_TYPES = [
    { type: 0, len: 13, name: 'felülről érkezik (zóna)', zone: true, fields: [] },
    { type: 1, len: 13, name: 'álló', zone: false, fields: [] },
    { type: 2, len: 15, name: 'függőleges (fonalon)', zone: false, fields: [
      S8(0xD, 'y_range', 'függőleges táv'), S8(0xE, 'unkE', 'függőleges sebesség')] }, // y_range: int8 (monsters.c:145)
    { type: 3, len: 14, name: 'leesik és fut', zone: false, fields: [
      U8(0xD, 'unkD', 'kiváltó távolság')] },
    { type: 4, len: 17, name: 'lengő', zone: false, fields: [
      S8(0xD, 'radius', 'sugár'), U8(0xE, 'unkE', 'szögkorlát'), // radius: int8 (monsters.c:92)
      U8(0xF, 'angle', 'kezdőszög'), U8(0x10, 'angle_step', 'szöglépés')] },
    { type: 5, len: 16, name: 'rárepül', zone: false, fields: [
      U8(0xD, 'x_range', 'vízszintes táv'), U8(0xE, 'y_range', 'függőleges táv'),
      U8(0xF, 'unkF', 'sebesség')] },
    { type: 6, len: 21, name: 'rovar (cikázik)', zone: false, fields: [
      U8(0xD, 'x_range', 'vízszintes táv')] },
    { type: 7, len: 15, name: 'nekiugrik', zone: false, fields: [
      U8(0xD, 'unkD', 'kiváltó távolság'), U8(0xE, 'unkE', 'sebesség')] },
    { type: 8, len: 17, name: 'ugráló', zone: false, fields: [
      U8(0xD, 'x_range', 'vízszintes táv'), S8(0xE, 'y_step', 'függőleges lépés'),
      S8(0xF, 'x_step', 'vízszintes lépés'), U8(0x10, 'y_range', 'függőleges táv')] },
    { type: 9, len: 19, name: 'vízszintesen jár', zone: false, fields: [
      { ...S16(0xD, 'unkD', 'bal határ (x)'), pos: 'x' }, { ...S16(0xF, 'unkF', 'jobb határ (x)'), pos: 'x' },
      S8(0x11, 'x_step', 'vízszintes lépés'), U8(0x12, 'x_dist', 'vízszintes távolság')] },
    { type: 10, len: 14, name: 'földből bújik elő (zóna)', zone: true, fields: [
      U8(0xD, 'unkD', 'vízszintes sebesség')] },
    { type: 11, len: 16, name: 'felpattan', zone: false, fields: [
      U8(0xD, 'unkD', 'vízszintes sebesség'), U8(0xE, 'unkE', 'felfelé sebesség'),
      U8(0xF, 'unkF', 'sebességhatár')] },
    { type: 12, len: 15, name: 'lecsap', zone: false, fields: [
      U8(0xD, 'unkD', 'vízszintes sebesség')] },
  ];

  const u16 = (b, p) => b[p] | (b[p + 1] << 8);
  const typeInfo = t => MONSTER_TYPES.find(e => e.type === t);
  const recLen = m => { const t = typeInfo(m.type); return t ? t.len : 13 + m.params.length; };

  // file sprite number <-> engine sprite number (p2/level.c)
  function sprFromFile(n, itemsOff, monstersOff) {
    if (n === 0xFFFF || itemsOff === 0xFFFF) return n;
    if (n >= monstersOff) return n - monstersOff + SPR_MONSTERS_OFFSET;
    if (n >= itemsOff) return n - itemsOff + SPR_ITEMS_BASE;
    return n;
  }
  function sprToFile(n, itemsOff, monstersOff) {
    if (n === null || n === 0xFFFF) return 0xFFFF;
    if (itemsOff === 0xFFFF) return n;
    if (n >= SPR_MONSTERS_OFFSET) return n - SPR_MONSTERS_OFFSET + monstersOff;
    if (n >= SPR_ITEMS_BASE) return n - SPR_ITEMS_BASE + itemsOff;
    return n;
  }
  // itemsOff === 0xFFFF: none of the 16 original levels has it (checked), so the engine's item
  // fix-up for that case (p2/level.c:134, int16 offset: file + 54) is not modelled; numbers are kept
  const itemSprFromFile = (n, itemsOff) => (n === 0xFFFF || itemsOff === 0xFFFF) ? n : n - itemsOff + SPR_ITEMS_BASE;
  const itemSprToFile = (n, itemsOff) => (n === null || n === 0xFFFF) ? 0xFFFF : (itemsOff === 0xFFFF ? n : n - SPR_ITEMS_BASE + itemsOff);

  function parseObjects(raw, monsterAttr) {
    const tail = monsterAttr + 0x800;
    const itemsOff = u16(raw, tail), monstersOff = u16(raw, tail + 2);
    const monsters = [];
    let p = monsterAttr;
    while (p < raw.length && raw[p] > 0 && raw[p] < 50) {
      const len = raw[p];
      monsters.push({
        type: raw[p + 1] & 0x7F, expert: (raw[p + 1] & 0x80) !== 0,
        spr: sprFromFile(u16(raw, p + 2), itemsOff, monstersOff),
        flags: raw[p + 4], energy: raw[p + 5], delay: raw[p + 6], tick: raw[p + 7], score: raw[p + 8],
        x: u16(raw, p + 9), y: u16(raw, p + 11), params: raw.slice(p + 13, p + len),
      });
      p += len;
    }
    const bytesUsed = p - monsterAttr;
    const itemsBase = tail + 4 + MAX_BONUSES * 5 + 256;
    const platformsBase = itemsBase + MAX_ITEMS * 7;
    const items = [], platforms = [];
    for (let i = 0; i < MAX_ITEMS; ++i) {
      const q = itemsBase + i * 7, s = u16(raw, q + 4);
      if (s !== 0xFFFF) items.push({ slot: i, x: u16(raw, q), y: u16(raw, q + 2), spr: itemSprFromFile(s, itemsOff), ydelta: raw[q + 6] });
    }
    for (let i = 0; i < MAX_PLATFORMS; ++i) {
      const q = platformsBase + i * 15, s = u16(raw, q + 4);
      if (s !== 0xFFFF) platforms.push({ slot: i, x: u16(raw, q), y: u16(raw, q + 2), spr: itemSprFromFile(s, itemsOff), rest: raw.slice(q + 6, q + 15) });
    }
    return { monsters, items, platforms, itemsOff, monstersOff, itemsBase, platformsBase, bytesUsed };
  }

  function writeMonsters(raw, monsterAttr, monsters, itemsOff, monstersOff) {
    if (monsters.length > MONSTER_LIMITS.count)
      return { ok: false, error: `túl sok szörny (${monsters.length} > ${MONSTER_LIMITS.count})` };
    let total = 0;
    for (const m of monsters) total += recLen(m);
    if (total + 1 > MONSTER_LIMITS.bytes)
      return { ok: false, error: `a szörnyblokk túl nagy (${total + 1} > ${MONSTER_LIMITS.bytes} bájt)` };
    raw.fill(0xFF, monsterAttr, monsterAttr + MONSTER_LIMITS.bytes);
    let p = monsterAttr;
    for (const m of monsters) {
      const len = recLen(m), spr = sprToFile(m.spr, itemsOff, monstersOff);
      raw[p] = len; raw[p + 1] = (m.type & 0x7F) | (m.expert ? 0x80 : 0);
      raw[p + 2] = spr & 255; raw[p + 3] = spr >> 8;
      raw[p + 4] = m.flags; raw[p + 5] = m.energy; raw[p + 6] = m.delay; raw[p + 7] = m.tick; raw[p + 8] = m.score;
      raw[p + 9] = m.x & 255; raw[p + 10] = (m.x >> 8) & 255;
      raw[p + 11] = m.y & 255; raw[p + 12] = (m.y >> 8) & 255;
      for (let i = 13; i < len; ++i) raw[p + i] = m.params[i - 13] || 0;
      p += len;
    }
    return { ok: true };
  }

  function writeItem(raw, itemsBase, item, itemsOff) {
    const q = itemsBase + item.slot * 7, spr = itemSprToFile(item.spr, itemsOff);
    raw[q] = item.x & 255; raw[q + 1] = (item.x >> 8) & 255;
    raw[q + 2] = item.y & 255; raw[q + 3] = (item.y >> 8) & 255;
    raw[q + 4] = spr & 255; raw[q + 5] = spr >> 8;
    raw[q + 6] = item.ydelta;
  }

  function writePlatform(raw, platformsBase, p, itemsOff) {
    const q = platformsBase + p.slot * 15, spr = itemSprToFile(p.spr, itemsOff);
    raw[q] = p.x & 255; raw[q + 1] = (p.x >> 8) & 255;
    raw[q + 2] = p.y & 255; raw[q + 3] = (p.y >> 8) & 255;
    raw[q + 4] = spr & 255; raw[q + 5] = spr >> 8;
    for (let i = 0; i < 9; ++i) raw[q + 6 + i] = p.rest[i] || 0;
  }

  function changeType(monster, newType) {
    const t = typeInfo(newType);
    // the new type's params mean something else, so start from zero rather than reinterpret old bytes
    const params = new Uint8Array(t ? t.len - 13 : 0);
    return { ...monster, type: newType, params };
  }

  function parseAnimTable(bytes) {
    const map = new Map();
    let cur = null;
    for (let i = 0; i + 1 < bytes.length; i += 2) {
      const w = u16(bytes, i);
      if (w === ANIM_MARKER) {
        if (i + 3 >= bytes.length) break;
        i += 2;
        cur = u16(bytes, i);
        if (!map.has(cur)) map.set(cur, []);
      } else if (cur !== null && w < 0x8000 && w !== ANIM_END) {
        map.get(cur).push(w + SPR_MONSTERS_OFFSET);
      }
    }
    return map;
  }

  // read/write a field value inside a monster's params (field.off is the record offset, params start at 13)
  const FIELD_SIZE = { u8: 1, s8: 1, u16: 2, s16: 2 };
  function readField(params, field) {
    const i = field.off - 13, n = FIELD_SIZE[field.kind];
    if (i + n > params.length) return 0;
    let v = params[i] | (n === 2 ? params[i + 1] << 8 : 0);
    if (field.kind === 's8' && v > 127) v -= 256;
    if (field.kind === 's16' && v > 32767) v -= 65536;
    return v;
  }
  function writeField(params, field, value) {
    const i = field.off - 13, n = FIELD_SIZE[field.kind];
    if (i + n > params.length) return;
    params[i] = value & 255;
    if (n === 2) params[i + 1] = (value >> 8) & 255;
  }

  // a copy of a monster record placed at another point (map pixels): every common field and parameter
  // is kept, so it moves and times like the original. A zone type's x is the tile column and row of
  // the point (its width and height, the y bytes, are kept); fields holding an absolute x
  // (field.pos === 'x', the walking range of type 9) move with it. The copy is not expert-only.
  function copyMonsterAt(sample, x, y) {
    const t = typeInfo(sample.type);
    const m = { ...sample, expert: false, params: Uint8Array.from(sample.params) };
    if (t && t.zone) {
      m.x = Math.max(0, Math.min(255, Math.floor(x / 16))) | (Math.max(0, Math.min(255, Math.floor(y / 16))) << 8);
      return m;
    }
    return moveMonster(m, x, y);
  }

  // moves a (non-zone) monster to x, y (map pixels, clamped to 0..0xFFFF) in place; the fields holding
  // an absolute x (field.pos === 'x', the walking range of type 9) shift by the same dx, clamped to
  // the field's range. Returns the monster.
  function moveMonster(m, x, y) {
    const t = typeInfo(m.type);
    const nx = Math.max(0, Math.min(0xFFFF, Math.round(x))), dx = nx - m.x;
    m.x = nx;
    m.y = Math.max(0, Math.min(0xFFFF, Math.round(y)));
    if (dx) for (const f of (t ? t.fields : [])) {
      if (f.pos === 'x') writeField(m.params, f, Math.max(f.min, Math.min(f.max, readField(m.params, f) + dx)));
    }
    return m;
  }

  const api = { LIMITS, copyMonsterAt, moveMonster, readField, writeField, MONSTER_TYPES, MONSTER_LIMITS, parseObjects, writeMonsters, writeItem, writePlatform, changeType, parseAnimTable };
  globalThis.LevelModel = api;
  if (typeof module !== 'undefined') module.exports = api;
})();
