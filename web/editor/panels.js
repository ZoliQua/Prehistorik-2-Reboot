'use strict';
// The editor's panels: the toolbar icons, the object list (left) and the property panel (right).
// Every change goes through the editor's commit (editor.js, window.__editor), so it can be undone.
(function () {
  const $ = (id) => document.getElementById(id);
  const ed = () => window.__editor;

  // ---------------------------------------------------------------- icons (inline SVG, 24×24, stroked)
  const ICONS = {
    pan: '<path d="M12 3v18M3 12h18M12 3 9.5 5.5M12 3l2.5 2.5M12 21l-2.5-2.5M12 21l2.5-2.5M3 12l2.5-2.5M3 12l2.5 2.5M21 12l-2.5-2.5M21 12l-2.5 2.5"/>',
    paint: '<path d="M4 20l1-4L16 5l3 3L8 19z"/><path d="M14 7l3 3"/>',
    pick: '<path d="M15 3.5l5.5 5.5-2.5 2.5L12.5 6z"/><path d="M13.5 9 5 17.5V20h2.5L16 11.5"/>',
    move: '<path d="M5 3l13 6.5-5.5 1.5L10 17z"/><path d="M13 13l5 5"/>',
    start: '<path d="M6 21V4"/><path d="M6 4h11l-2.5 4L17 12H6"/>',
    undo: '<path d="M9 14 4 9l5-5"/><path d="M4 9h10a6 6 0 0 1 0 12h-3"/>',
    redo: '<path d="m15 14 5-5-5-5"/><path d="M20 9H10a6 6 0 0 0 0 12h3"/>',
    zoomOut: '<circle cx="10.5" cy="10.5" r="6.5"/><path d="M20 20l-4.8-4.8M7.5 10.5h6"/>',
    zoomIn: '<circle cx="10.5" cy="10.5" r="6.5"/><path d="M20 20l-4.8-4.8M7.5 10.5h6M10.5 7.5v6"/>',
    fit: '<path d="M4 9V4h5M20 9V4h-5M4 15v5h5M20 15v5h-5"/>',
    one: '<text x="12" y="16" text-anchor="middle" font-size="10.5" font-weight="700" font-family="ui-monospace, Menlo, monospace" fill="currentColor" stroke="none">1:1</text>',
    grid: '<path d="M4 4h16v16H4zM4 9.33h16M4 14.67h16M9.33 4v16M14.67 4v16"/>',
    objects: '<path d="M4 13h7v7H4z"/><circle cx="16.5" cy="16.5" r="3.5"/><path d="M12 3l4 6.5H8z"/>',
    zones: '<rect x="3.5" y="5.5" width="17" height="13" rx="1" stroke-dasharray="3 2.4"/><path d="M9 12h6M12 9v6"/>',
    light: '<circle cx="12" cy="12" r="4"/><path d="M12 2v2.5M12 19.5V22M2 12h2.5M19.5 12H22M4.9 4.9l1.8 1.8M17.3 17.3l1.8 1.8M4.9 19.1l1.8-1.8M17.3 6.7l1.8-1.8"/>',
    save: '<path d="M5 4h11l3 3v13H5z"/><path d="M8 4v5h7V4M8 20v-6h8v6"/>',
    download: '<path d="M12 4v11M7 10.5l5 5 5-5M4 20h16"/>',
    revert: '<path d="M4 12a8 8 0 1 0 2.4-5.7L4 8.5"/><path d="M4 3.5v5h5"/>',
    image: '<rect x="3.5" y="5" width="17" height="14" rx="1.5"/><circle cx="9" cy="10" r="1.6"/><path d="M20.5 16l-5-5-8.5 8"/>',
    library: '<path d="M4 4h4v16H4zM10 4h4v16h-4z"/><path d="M15.8 5.2l3.6-1 3.4 15.4-3.6 1z"/>',
    plus: '<path d="M12 5v14M5 12h14"/>',
    close: '<path d="M6 6l12 12M18 6 6 18"/>',
    trash: '<path d="M4 7h16M9.5 7V4.5h5V7M6 7l1 13h10l1-13M10 11v5.5M14 11v5.5"/>',
  };
  const svg = (name) => `<svg class="i" viewBox="0 0 24 24" aria-hidden="true">${ICONS[name] || ''}</svg>`;
  function fillIcons(root) {
    root.querySelectorAll('[data-icon]').forEach((el) => {
      if (el.querySelector('svg')) return;
      el.insertAdjacentHTML('afterbegin', svg(el.dataset.icon));
      const host = el.closest('[title]');
      if (host && !host.getAttribute('aria-label') && !host.textContent.trim()) host.setAttribute('aria-label', host.title);
    });
  }

  // ---------------------------------------------------------------- thumbnails
  // a sprite fitted into a size×size box (whole-number scale when it is smaller), drawn at 2× for sharpness
  function thumb(spr, size = 24, color) {
    const c = document.createElement('canvas');
    c.className = 'thumb';
    c.width = c.height = size * 2;
    const ctx = c.getContext('2d');
    ctx.imageSmoothingEnabled = false;
    const img = spr === null || spr === undefined || !ed() ? null : ed().spriteImage(spr);
    if (img) {
      let s = Math.min(c.width / img.width, c.height / img.height);
      if (s >= 1) s = Math.floor(s);
      const w = img.width * s, h = img.height * s;
      ctx.drawImage(img, Math.round((c.width - w) / 2), Math.round((c.height - h) / 2), w, h);
    } else {
      ctx.strokeStyle = color || '#5a4a38'; ctx.lineWidth = 3;
      ctx.strokeRect(c.width * 0.2, c.height * 0.2, c.width * 0.6, c.height * 0.6);
    }
    return c;
  }

  // the sprites a monster of this type can have: the type's section of monster_anim_tbl, as the
  // engine draws them (312 + (word & 0x1FFF)), without repeats, inside SPRITES.SQZ, and only the
  // ones the engine finds (it looks the monster's sprite up unmasked; not found: the monster is skipped)
  function monsterSprites(type) {
    const E = ed(), list = (E.state.anim && E.state.anim.get(type)) || [];
    const out = [], seen = new Set();
    for (const n of list) {
      const spr = E.SPR_MONSTERS_OFFSET + ((n - E.SPR_MONSTERS_OFFSET) & 0x1FFF);
      if (spr >= E.SPR_COUNT || seen.has(spr)) continue;
      seen.add(spr);
      if (E.monsterFrame({ type, spr }) !== null) out.push(spr);
    }
    return out;
  }
  const typeInfo = (t) => LevelModel.MONSTER_TYPES.find((e) => e.type === t);

  // ---------------------------------------------------------------- object list
  const TABS = ['monsters', 'items', 'platforms', 'gates'];
  const KIND_NAME = { monsters: 'szörny', items: 'tárgy', platforms: 'platform' };
  let tab = 'monsters';
  let gateSel = -1, gateLevel = -1; // the highlighted gate row (gates are not selectable on the map)

  function rows(which) {
    const E = ed(), m = E.state.model;
    if (which === 'gates') {
      return E.state.objects.gates.map((g, i) => ({
        index: i, spr: null, color: '#c060ff', name: `kapu ${i + 1}`,
        pos: `${g.enter & 255},${g.enter >> 8} → ${g.dst & 255},${g.dst >> 8}`,
      }));
    }
    return m[which].map((o, i) => {
      if (which === 'monsters') {
        const t = typeInfo(o.type), frame = E.monsterFrame(o), zone = E.isZone(o);
        return {
          index: i, obj: o, spr: frame, bad: frame === null, tag: o.expert ? 'expert' : '',
          name: t ? t.name : `típus ${o.type}`,
          pos: zone ? `${o.x & 255},${o.x >> 8} cs.` : `${o.x},${o.y}`,
        };
      }
      return { index: i, obj: o, spr: o.spr, name: which === 'items' ? `#${o.spr}` : `platform #${o.spr}`, pos: `${o.x},${o.y}` };
    });
  }

  function setTab(t) {
    if (!TABS.includes(t)) return;
    tab = t;
    const E = ed();
    if (E && E.state.selected && E.state.selected.kind !== t) E.select(null); // renders
    else renderList();
  }

  function renderList() {
    const E = ed();
    if (!E || !E.state.model) return;
    const st = E.state, m = st.model, sel = st.selected;
    if (gateLevel !== st.level) { gateLevel = st.level; gateSel = -1; }
    if (sel && sel.kind !== tab) tab = sel.kind; // selected on the map: show its list
    const counts = { monsters: m.monsters.length, items: m.items.length, platforms: m.platforms.length, gates: st.objects.gates.length };
    document.querySelectorAll('#tabs [data-tab]').forEach((b) => {
      b.classList.toggle('on', b.dataset.tab === tab);
      b.querySelector('span').textContent = counts[b.dataset.tab];
    });
    const ul = $('obj-list');
    ul.textContent = '';
    const list = rows(tab);
    let selLi = null;
    for (const r of list) {
      const li = document.createElement('li');
      const on = tab === 'gates' ? r.index === gateSel : !!(sel && sel.index === r.index);
      if (on) { li.className = 'on'; selLi = li; }
      if (r.bad) { li.classList.add('bad'); li.title = 'Nincs animációja ennél a típusnál: a játék kihagyja'; }
      const n = document.createElement('span'); n.className = 'n'; n.textContent = r.index + 1;
      const name = document.createElement('span'); name.className = 'name'; name.textContent = r.name;
      if (r.tag) { const t = document.createElement('span'); t.className = 'tag'; t.textContent = r.tag; name.appendChild(t); }
      const pos = document.createElement('span'); pos.className = 'pos'; pos.textContent = r.pos;
      li.append(n, thumb(r.spr, 24, r.color), name, pos);
      li.onclick = () => pickRow(r);
      ul.appendChild(li);
    }
    if (!list.length) {
      const li = document.createElement('li'); li.className = 'empty';
      li.textContent = tab === 'gates' ? 'Ezen a pályán nincs kapu.' : 'Üres. Újat a „+ új” gombbal adhatsz hozzá.';
      ul.appendChild(li);
    }
    if (selLi) selLi.scrollIntoView({ block: 'nearest' });
    const LIM = LevelModel.LIMITS;
    const info = {
      monsters: `${m.monsters.length} / ${LIM.monsters} szörny · ${m.bytesUsed + 1} / ${LIM.monsterBytes} bájt`,
      items: `${m.items.length} / ${LIM.items} hely foglalt`,
      platforms: `${m.platforms.length} / ${LIM.platforms} hely foglalt`,
      gates: `${counts.gates} / ${LIM.gates} kapu · csak megtekintés`,
    };
    $('list-info').textContent = info[tab];
    $('obj-new').disabled = tab === 'gates';
    $('obj-delete').disabled = tab === 'gates' || !sel;
  }

  function pickRow(r) {
    const E = ed();
    if (tab === 'gates') {
      gateSel = r.index;
      const g = E.state.objects.gates[r.index];
      E.centreAt((g.enter & 255) * E.TILE + 8, (g.enter >> 8) * E.TILE + 8);
      renderList();
      return;
    }
    if (E.state.tool !== 'move') E.setTool('move'); // the objects' tool: drag, arrows
    E.select(tab, r.index);
    E.centreOn(E.state.model[tab][r.index]);
  }

  function deleteSelected() {
    const E = ed(), s = E && E.state.selected;
    if (!s) return;
    const { kind, index } = s;
    const ok = E.commit(`${KIND_NAME[kind]} törlése`, () => {
      if (kind === 'monsters') E.state.model.monsters.splice(index, 1);
      else E.state.model[kind][index].spr = null; // the slot is free again (sprite 0xFFFF)
    });
    if (ok) { E.select(null); E.status(`Törölve: ${KIND_NAME[kind]} ${index + 1}`); }
  }

  // ---------------------------------------------------------------- property panel
  let propsKey = null;
  let updaters = []; // (obj) => void: refresh a control's value without rebuilding the panel

  const current = () => { const E = ed(), s = E.state.selected; return s ? E.state.model[s.kind][s.index] : null; };
  const el = (tag, cls, text) => { const e = document.createElement(tag); if (cls) e.className = cls; if (text !== undefined) e.textContent = text; return e; };

  // a number field: clamped to min..max, committed on change (Enter or leaving the field)
  function numField(form, key, label, min, max, get, set) {
    const E = ed();
    const id = `p-${key}`;
    const l = el('label', '', label); l.htmlFor = id;
    const inp = el('input'); inp.type = 'number'; inp.id = id; inp.min = min; inp.max = max; inp.step = 1;
    inp.title = `${label}: ${min} … ${max}`;
    inp.onchange = () => {
      const o = current();
      if (!o) return;
      let v = parseInt(inp.value, 10);
      if (!Number.isFinite(v)) { inp.value = get(o); return; }
      v = Math.max(min, Math.min(max, v));
      E.commit(label, () => set(current(), v));
      const now = current();
      if (now) inp.value = get(now); // also when nothing changed (a clamped value)
    };
    updaters.push((o) => { inp.value = get(o); });
    form.append(l, inp);
  }

  // a zone monster's x and y are tiles; converting between a zone type and another keeps the place
  function convertPos(old, m, h) {
    if (ed().isZone(m)) {
      const col = Math.max(0, Math.min(255, (old.x >> 4) - 1)), row = Math.max(0, Math.min(h - 1, (old.y >> 4) - 2));
      m.x = col | (row << 8);
      m.y = 2 | (2 << 8); // width and height bytes 2: the engine's test is inclusive, so 3×3 tiles around the old place
    } else {
      m.x = (old.x & 255) * 16 + 8; m.y = ((old.x >> 8) + 1) * 16;
    }
  }

  function buildMonster(body, o) {
    const E = ed(), form = el('div', 'form');
    const h = E.state.layout.h;
    const sel = el('select'); sel.id = 'p-type'; sel.className = 'wide';
    for (const t of LevelModel.MONSTER_TYPES) sel.add(new Option(`${t.type} · ${t.name}`, t.type));
    sel.onchange = () => {
      const t = +sel.value, idx = E.state.selected.index;
      E.commit('típus', () => {
        const ms = E.state.model.monsters, old = ms[idx], m = LevelModel.changeType(old, t);
        if (E.isZone(old) !== E.isZone(m)) convertPos(old, m, h);
        // the type's parameters from its first original record (zeros when there is none), the
        // absolute x fields (type 9's walking range) shifted to this monster's place
        const s = window.Library && Library.sampleOfType(t);
        if (s) {
          const x = m.x, y = m.y;
          m.params.set(s.params.subarray(0, m.params.length));
          m.x = s.x;
          LevelModel.moveMonster(m, x, y);
        }
        const sprs = monsterSprites(t);
        if (!sprs.includes(m.spr) && sprs.length) m.spr = sprs[0]; // a sprite the engine finds
        ms[idx] = m;
      });
    };
    const tl = el('label', 'wide', 'típus (mozgás)'); tl.htmlFor = 'p-type';
    form.append(tl, sel);
    updaters.push((m) => { sel.value = m.type; });

    const chk = el('label', 'check');
    const cb = el('input'); cb.type = 'checkbox'; cb.id = 'p-expert';
    cb.onchange = () => { E.commit('csak expert', () => { current().expert = cb.checked; }); };
    chk.append(cb, document.createTextNode('csak expert'));
    chk.title = 'Csak expert nehézségen jelenik meg';
    form.append(chk);
    updaters.push((m) => { cb.checked = m.expert; });

    form.append(el('h3', '', 'sprite'));
    const grid = el('div', 'sprites');
    const sprs = monsterSprites(o.type);
    const buttons = new Map();
    for (const spr of sprs) {
      const b = el('button'); b.type = 'button'; b.title = `#${spr}`;
      b.appendChild(thumb(spr, 32));
      b.onclick = () => { E.commit('sprite', () => { current().spr = spr; }); };
      buttons.set(spr, b);
      grid.appendChild(b);
    }
    if (!sprs.length) grid.appendChild(el('p', 'hint', 'Ennek a típusnak nincs animációja.'));
    form.append(grid);
    const warn = el('p', 'warn wide');
    form.append(warn);
    updaters.push((m) => {
      for (const [spr, b] of buttons) b.classList.toggle('on', spr === m.spr);
      const bad = E.monsterFrame(m) === null;
      warn.hidden = !bad;
      warn.textContent = bad ? `A #${m.spr} sprite-nak nincs animációja ennél a típusnál: a játék kihagyja ezt a szörnyet. Válassz a rácsból.` : '';
    });

    form.append(el('h3', '', 'tulajdonságok'));
    numField(form, 'energy', 'energia', 0, 255, (m) => m.energy, (m, v) => { m.energy = v; });
    numField(form, 'score', 'pontszám', 0, 255, (m) => m.score, (m, v) => { m.score = v; });
    numField(form, 'delay', 'késleltetés (×4 képkocka)', 0, 255, (m) => m.delay, (m, v) => { m.delay = v; });
    const t = typeInfo(o.type);
    if (t && t.fields.length) {
      form.append(el('h3', '', 'mozgás'));
      for (const f of t.fields) {
        numField(form, `f${f.off}`, f.label, f.min, f.max,
          (m) => LevelModel.readField(m.params, f), (m, v) => LevelModel.writeField(m.params, f, v));
      }
    }
    if (E.isZone(o)) {
      form.append(el('h3', '', 'zóna (csempe)'));
      numField(form, 'col', 'oszlop', 0, 255, (m) => m.x & 255, (m, v) => { m.x = (m.x & 0xFF00) | v; });
      numField(form, 'row', 'sor', 0, Math.min(255, h - 1), (m) => m.x >> 8, (m, v) => { m.x = (m.x & 255) | (v << 8); });
      // the size bytes hold tiles - 1 (the engine's test is inclusive): shown and edited as tiles
      numField(form, 'zw', 'szélesség (cs.)', 1, 256, (m) => (m.y & 255) + 1, (m, v) => { m.y = (m.y & 0xFF00) | (v - 1); });
      numField(form, 'zh', 'magasság (cs.)', 1, 256, (m) => (m.y >> 8) + 1, (m, v) => { m.y = (m.y & 255) | ((v - 1) << 8); });
    } else {
      form.append(el('h3', '', 'pozíció (pixel)'));
      numField(form, 'x', 'x', 0, 0xFFFF, (m) => m.x, (m, v) => { LevelModel.moveMonster(m, v, m.y); }); // a walker's range moves too
      numField(form, 'y', 'y', 0, 0xFFFF, (m) => m.y, (m, v) => { m.y = v; });
    }
    body.appendChild(form);
  }

  function buildSlot(body, kind) {
    const form = el('div', 'form');
    const prev = el('div', 'preview');
    form.append(prev);
    updaters.push((o) => { prev.textContent = ''; prev.append(thumb(o.spr, 40), document.createTextNode(`sprite #${o.spr} · hely ${o.slot + 1}`)); });
    numField(form, 'spr', 'sprite', 53, 311, (o) => o.spr, (o, v) => { o.spr = v; });
    form.append(el('h3', '', 'pozíció (pixel)'));
    numField(form, 'x', 'x', 0, 0xFFFF, (o) => o.x, (o, v) => { o.x = v; });
    numField(form, 'y', 'y', 0, 0xFFFF, (o) => o.y, (o, v) => { o.y = v; });
    if (kind === 'items') {
      numField(form, 'ydelta', 'y delta', 0, 255, (o) => o.ydelta, (o, v) => { o.ydelta = v; });
    } else {
      form.append(el('h3', '', 'további bájtok'));
      for (let i = 0; i < 9; ++i) {
        numField(form, `rest${i}`, i === 0 ? 'bájt 6 (flags)' : `bájt ${6 + i}`, 0, 255, (o) => o.rest[i], (o, v) => { o.rest[i] = v; });
      }
    }
    body.appendChild(form);
  }

  function renderProps() {
    const E = ed();
    if (!E || !E.state.model) return;
    const body = $('props-body'), s = E.state.selected, o = current();
    const key = o ? `${s.kind}:${s.index}:${s.kind === 'monsters' ? o.type : ''}:${E.state.level}` : 'none';
    $('props-title').textContent = o ? `${KIND_NAME[s.kind]} ${s.index + 1}` : '';
    if (key !== propsKey || !body.firstChild) {
      propsKey = key;
      updaters = [];
      body.textContent = '';
      if (!o) body.appendChild(el('p', 'hint', 'Válassz ki egy objektumot a térképen (áthelyezés eszköz, M) vagy a bal oldali listában.'));
      else if (s.kind === 'monsters') buildMonster(body, o);
      else buildSlot(body, s.kind);
    }
    if (o) for (const u of updaters) u(o);
  }

  // ---------------------------------------------------------------- wiring
  fillIcons(document);
  document.querySelectorAll('#tabs [data-tab]').forEach((b) => { b.onclick = () => setTab(b.dataset.tab); });
  $('obj-new').onclick = () => { const E = ed(); if (E && tab !== 'gates') E.openLibrary(tab); };
  $('obj-delete').onclick = deleteSelected;

  window.Panels = { renderList, renderProps, thumb, tab: () => tab, setTab, monsterSprites, icon: svg };
})();
