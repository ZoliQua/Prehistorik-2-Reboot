'use strict';
// The object library: every monster, item and platform of the original levels (LEVELx.SQZ, never the
// edited .EDT files), one card per kind of object, and „Lerakás”: a copy at the centre of the view.
// Monsters are grouped by (type, sprite), items and platforms by sprite; each entry keeps the first
// record found as its sample, so a placed copy moves and times like the original.
(function () {
  const $ = (id) => document.getElementById(id);
  const ed = () => window.__editor;
  const TABS = ['monsters', 'items', 'platforms'];
  const KIND_NAME = { monsters: 'szörny', items: 'tárgy', platforms: 'platform' };
  const typeInfo = (t) => LevelModel.MONSTER_TYPES.find((e) => e.type === t);
  const el = (tag, cls, text) => { const e = document.createElement(tag); if (cls) e.className = cls; if (text !== undefined) e.textContent = text; return e; };

  // ---------------------------------------------------------------- harvest (once per set of game files)
  let cache = null, firstOfType = null;
  function harvest() {
    if (cache) return cache;
    const E = ed(), maps = { monsters: new Map(), items: new Map(), platforms: new Map() };
    firstOfType = new Map(); // monster type -> the first original record of that type (level order)
    const add = (kind, key, obj, type, level) => {
      const map = maps[kind];
      let e = map.get(key);
      if (!e) { e = { kind, type, spr: obj.spr, sample: obj, levels: [], count: 0 }; map.set(key, e); }
      e.count++;
      if (!e.levels.includes(level)) e.levels.push(level);
    };
    for (let level = 0; level < 16; ++level) {
      const raw = E.unpack(`LEVEL${E.levelChar(level)}.SQZ`);
      if (!raw) continue;
      const { model } = E.parseLevel(raw, level);
      for (const m of model.monsters) if (!firstOfType.has(m.type)) firstOfType.set(m.type, m);
      for (const m of model.monsters) add('monsters', `${m.type}:${m.spr}`, m, m.type, level + 1);
      for (const it of model.items) add('items', `${it.spr}`, it, null, level + 1);
      for (const p of model.platforms) add('platforms', `${p.spr}`, p, null, level + 1);
    }
    cache = {};
    for (const kind of TABS) {
      cache[kind] = [...maps[kind].values()].sort((a, b) => (a.type || 0) - (b.type || 0) || a.spr - b.spr);
    }
    return cache;
  }

  // ---------------------------------------------------------------- cards
  // a monster's animation, every frame with the same scale and anchor (bottom, spr_offs_tbl), so it
  // does not jump about
  function animator(canvas, frames) {
    const E = ed(), offs = E.state.sprOffsets;
    const imgs = frames.map((spr) => ({ spr, img: E.spriteImage(spr) })).filter((f) => f.img);
    if (!imgs.length) return null;
    let l = Infinity, r = -Infinity, h = 0;
    for (const f of imgs) {
      f.ax = offs ? offs[f.spr * 2] : f.img.width >> 1;
      l = Math.min(l, -f.ax); r = Math.max(r, f.img.width - f.ax); h = Math.max(h, f.img.height);
    }
    const pad = 8, W = canvas.width - 2 * pad, H = canvas.height - 2 * pad;
    let s = Math.min(W / (r - l), H / h);
    if (s >= 1) s = Math.floor(s);
    const x0 = pad + (W - (r - l) * s) / 2, y0 = pad + (H + h * s) / 2;
    const ctx = canvas.getContext('2d');
    ctx.imageSmoothingEnabled = false;
    return (tick) => {
      const f = imgs[tick % imgs.length];
      ctx.clearRect(0, 0, canvas.width, canvas.height);
      ctx.drawImage(f.img, Math.round(x0 + (-f.ax - l) * s), Math.round(y0 - f.img.height * s), f.img.width * s, f.img.height * s);
    };
  }

  function stat(dl, label, value) { dl.append(el('dt', '', label), el('dd', '', String(value))); }

  function card(e) {
    const E = ed(), c = el('div', 'card');
    const pic = el('div', 'pic');
    let frames = [];
    if (e.kind === 'monsters') {
      frames = E.monsterAnim(e.sample);
      const cv = el('canvas'); cv.width = 192; cv.height = 144;
      const anim = animator(cv, frames);
      if (anim) { anim(0); animators.push(anim); }
      pic.append(cv);
    } else {
      pic.append(Panels.thumb(e.spr, 72));
    }
    const body = el('div', 'body');
    const t = e.kind === 'monsters' ? typeInfo(e.type) : null;
    const title = el('h3', '', e.kind === 'monsters' ? `${e.type} · ${t ? t.name : `típus ${e.type}`}` : `${KIND_NAME[e.kind]} #${e.spr}`);
    if (e.kind === 'monsters') title.append(el('span', 'spr', `#${e.spr}`));
    body.append(title);
    const dl = el('dl');
    const s = e.sample;
    if (e.kind === 'monsters') {
      stat(dl, 'energia', s.energy);
      stat(dl, 'késleltetés', s.delay);
      stat(dl, 'pontszám', s.score);
      if (t) for (const f of t.fields) stat(dl, f.label, LevelModel.readField(s.params, f));
      if (t && t.zone) stat(dl, 'zóna (cs.)', `${(s.y & 255) + 1}×${(s.y >> 8) + 1}`);
      stat(dl, 'képkocka', frames.length);
    } else if (e.kind === 'items') {
      stat(dl, 'y delta', s.ydelta);
    } else {
      stat(dl, 'típus (bájt 6)', s.rest[0] & 15);
      stat(dl, 'bájtok 7–14', Array.from(s.rest.slice(1)).join(' '));
    }
    body.append(dl);
    body.append(el('p', 'levels', `pályák: ${e.levels.join(', ')} · ${e.count}×`));
    const b = el('button', 'place', 'Lerakás');
    b.type = 'button';
    if (e.kind === 'monsters' && !frames.length) {
      b.disabled = true;
      b.title = 'Nincs animációja ennél a típusnál: a játék kihagyná';
    } else {
      b.title = 'Egy másolat a nézet közepére';
    }
    b.onclick = () => place(e);
    body.append(b);
    c.append(pic, body);
    c.dataset.search = c.textContent.toLowerCase();
    return c;
  }

  // ---------------------------------------------------------------- dialog
  const dlg = $('lib');
  let tab = 'monsters', animators = [], timer = 0, tick = 0;

  function render() {
    const lib = harvest();
    document.querySelectorAll('#lib [data-lib-tab]').forEach((b) => {
      b.classList.toggle('on', b.dataset.libTab === tab);
      b.querySelector('span').textContent = lib[b.dataset.libTab].length;
    });
    const box = $('lib-cards');
    box.textContent = '';
    animators = [];
    for (const e of lib[tab]) box.appendChild(card(e));
    filter();
  }
  function filter() {
    const q = $('lib-search').value.trim().toLowerCase();
    let n = 0;
    for (const c of $('lib-cards').children) {
      const show = !q || q.split(/\s+/).every((w) => c.dataset.search.includes(w));
      c.hidden = !show;
      if (show) n++;
    }
    $('lib-count').textContent = `${n} / ${$('lib-cards').children.length}`;
  }

  function open(filterTab) {
    const E = ed();
    if (!E || !E.state.raw) return;
    tab = TABS.includes(filterTab) ? filterTab : 'monsters';
    $('lib-search').value = '';
    render();
    if (!dlg.open) dlg.showModal();
    $('lib-search').focus();
    clearInterval(timer);
    timer = setInterval(() => { ++tick; for (const a of animators) a(tick); }, 150);
  }
  function close() { if (dlg.open) dlg.close(); }
  dlg.addEventListener('close', () => { clearInterval(timer); timer = 0; });
  dlg.addEventListener('click', (ev) => { if (ev.target === dlg) close(); }); // the backdrop
  // Escape closes at once, also in the search field (where the browser would first clear the text)
  dlg.addEventListener('keydown', (ev) => { if (ev.key === 'Escape') { ev.preventDefault(); close(); } });
  $('lib-close').onclick = close;
  $('lib-search').oninput = filter;
  document.querySelectorAll('#lib [data-lib-tab]').forEach((b) => { b.onclick = () => { tab = b.dataset.libTab; render(); }; });

  // ---------------------------------------------------------------- placing
  function freeSlot(list, n) {
    const used = new Set(list.map((o) => o.slot));
    for (let i = 0; i < n; ++i) if (!used.has(i)) return i;
    return -1;
  }
  function place(e) {
    const E = ed(), st = E.state, LIM = LevelModel.LIMITS;
    close();
    const c = E.viewCentre();
    const x = Math.round(c.x / 16) * 16, y = Math.round(c.y / 16) * 16;
    const m = st.model;
    let index = -1;
    if (e.kind === 'monsters') {
      const zone = typeInfo(e.type) && typeInfo(e.type).zone;
      const obj = zone ? LevelModel.copyMonsterAt(e.sample, c.x, c.y) : LevelModel.copyMonsterAt(e.sample, x, y);
      if (!E.commit('új szörny', () => { m.monsters.push(obj); })) return; // the status line has the reason
      index = st.model.monsters.length - 1;
    } else {
      const n = e.kind === 'items' ? LIM.items : LIM.platforms;
      const slot = freeSlot(m[e.kind], n);
      if (slot < 0) { E.status(`Nem sikerült: nincs szabad ${KIND_NAME[e.kind]}hely (${n} / ${n})`); return; }
      const obj = e.kind === 'items'
        ? { slot, x, y, spr: e.spr, ydelta: e.sample.ydelta }
        : { slot, x, y, spr: e.spr, rest: Uint8Array.from(e.sample.rest) };
      if (!E.commit(`új ${KIND_NAME[e.kind]}`, () => { m[e.kind].push(obj); })) return;
      index = st.model[e.kind].findIndex((o) => o.slot === slot);
    }
    if (st.tool !== 'move') E.setTool('move');
    E.select(e.kind, index);
    E.status(`Lerakva: ${KIND_NAME[e.kind]} ${index + 1} (${e.kind === 'monsters' ? `típus ${e.type}, ` : ''}#${e.spr})`);
  }

  // the first original monster of type t (its params are the type's defaults), or null
  function sampleOfType(t) { harvest(); return firstOfType.get(t) || null; }
  // new game files: harvest again
  function reset() { cache = null; firstOfType = null; }

  window.Library = { open, close, entries: () => harvest(), sampleOfType, reset };
})();
