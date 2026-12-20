'use strict';
// Prehistorik 2 web shell: data import (kept in IndexedDB), input, settings.

const $ = (id) => document.getElementById(id);
const DATA_DIR = '/data';
const REQUIRED = ['MOTIF.SQZ', 'SPRITES.SQZ', 'LEVEL1.SQZ'];
const KEYS = { LEFT: 0, RIGHT: 1, UP: 2, DOWN: 3, FIRE: 4, JUMP: 5, ESCAPE: 6, D1: 7, D2: 8, D3: 9,
  LOOK: 10, F1: 11, F2: 12, CTRL: 13, ALT: 14, W: 15, E: 16, D4: 17, LAST: 17 };

const settings = Object.assign({
  filter: 'xbr', hd: 1, aspect: '4:3', width: 320, jumpButton: false, cheats: 0,
}, JSON.parse(localStorage.getItem('pre2.settings') || '{}'));
const saveSettings = () => localStorage.setItem('pre2.settings', JSON.stringify(settings));

let mod = null;          // emscripten module
let running = false;
let renderer = null;
let screenW = 320, screenH = 200;

function setStatus(msg) { $('status').textContent = msg || ''; }

// ---------------------------------------------------------------- layout
function layout() {
  const stage = $('stage');
  const avail = stage.getBoundingClientRect();
  // display aspect: 4:3 for 320x200 on a CRT (non-square pixels), or square pixels
  const pixelAspect = settings.aspect === '4:3' ? (4 / 3) / (320 / 200) : 1;
  const ratio = (screenW / screenH) * pixelAspect;
  let w = avail.width, h = w / ratio;
  if (h > avail.height) { h = avail.height; w = h * ratio; }
  const c = $('screen');
  c.style.width = Math.floor(w) + 'px';
  c.style.height = Math.floor(h) + 'px';
  if (renderer) renderer.resize();
}
window.addEventListener('resize', layout);

// ---------------------------------------------------------------- filesystem
function syncfs(populate) {
  return new Promise((res, rej) => mod.FS.syncfs(populate, (e) => (e ? rej(e) : res())));
}

function listData() {
  try { return mod.FS.readdir(DATA_DIR).filter((n) => n !== '.' && n !== '..'); } catch (e) { return []; }
}

function hasData() {
  const names = new Set(listData().map((n) => n.toUpperCase()));
  return REQUIRED.every((n) => names.has(n));
}

async function importFiles(files) {
  let count = 0;
  for (const f of files) {
    const name = f.name.split('/').pop().toUpperCase();
    if (!/\.(SQZ|TRK)$/.test(name)) continue;
    const buf = new Uint8Array(await f.arrayBuffer());
    mod.FS.writeFile(`${DATA_DIR}/${name}`, buf);
    count++;
  }
  await syncfs(false);
  return count;
}

async function collectDropped(items) {
  const out = [];
  const walk = (entry) => new Promise((res) => {
    if (entry.isFile) entry.file((f) => { out.push(f); res(); }, () => res());
    else if (entry.isDirectory) {
      const reader = entry.createReader();
      const readAll = () => reader.readEntries(async (ents) => {
        if (!ents.length) return res();
        await Promise.all(ents.map(walk));
        readAll();
      }, () => res());
      readAll();
    } else res();
  });
  await Promise.all([...items].map((it) => it.webkitGetAsEntry && it.webkitGetAsEntry()).filter(Boolean).map(walk));
  return out;
}

async function onFilesChosen(files) {
  setStatus('Importálás…');
  const n = await importFiles(files);
  if (hasData()) {
    setStatus(`${n} fájl importálva.`);
    showReady();
  } else {
    setStatus(n ? 'Hiányoznak fájlok (MOTIF.SQZ, SPRITES.SQZ, LEVEL*.SQZ…). Válaszd ki a teljes játékmappát.'
                : 'Nem találtam .SQZ/.TRK fájlt. A Prehistorik 2 DOS-os mappáját válaszd.');
  }
}

async function forgetData() {
  for (const n of listData()) mod.FS.unlink(`${DATA_DIR}/${n}`);
  await syncfs(false);
  location.reload();
}

// ---------------------------------------------------------------- screens
function showImport() {
  $('panel-import').hidden = false;
  $('panel-ready').hidden = true;
}
function showReady() {
  $('panel-import').hidden = true;
  $('panel-ready').hidden = false;
  $('start').focus();
}

function startGame(level) {
  if (running) return;
  running = true;
  document.body.classList.add('playing');
  $('overlay').hidden = true;
  const args = [`--width=${settings.width}`];
  if (level) args.push(`--level=${level}`);
  if (settings.jumpButton) args.push('--jumpbutton');
  if (settings.cheats) args.push(`--cheats=${settings.cheats}`);
  layout();
  $('screen').focus();
  mod.callMain(args);
}

// ---------------------------------------------------------------- input
const keyMap = {
  ArrowLeft: KEYS.LEFT, ArrowRight: KEYS.RIGHT, ArrowUp: KEYS.UP, ArrowDown: KEYS.DOWN,
  Space: KEYS.FIRE, Enter: KEYS.FIRE, NumpadEnter: KEYS.FIRE, ControlLeft: KEYS.FIRE, ControlRight: KEYS.FIRE,
  ShiftLeft: KEYS.JUMP, ShiftRight: KEYS.JUMP, AltLeft: KEYS.JUMP,
  Escape: KEYS.ESCAPE,
  Numpad4: KEYS.LEFT, Numpad6: KEYS.RIGHT, Numpad8: KEYS.UP, Numpad2: KEYS.DOWN,
  Numpad5: KEYS.LOOK, F1: KEYS.F1, F2: KEYS.F2, KeyW: KEYS.W,
};
// keys that also have a second meaning: Ctrl/Alt are fire/jump and the modifiers of the
// original's Ctrl+Alt+W (credits) / Ctrl+Alt+E (photos); E is also a password digit
const extraMap = {
  ControlLeft: KEYS.CTRL, ControlRight: KEYS.CTRL, AltLeft: KEYS.ALT, AltRight: KEYS.ALT, KeyE: KEYS.E,
};

function resumeAudio() {
  const ctx = mod && mod.SDL2 && mod.SDL2.audioContext;
  if (ctx && ctx.state === 'suspended') ctx.resume();
}

function togglePause(force) {
  if (!running) return;
  const p = force !== undefined ? force : !mod._web_get_paused();
  mod._web_set_paused(p ? 1 : 0);
}

function toggleFullscreen() {
  if (document.fullscreenElement) document.exitFullscreen();
  else $('stage').requestFullscreen && $('stage').requestFullscreen().catch(() => {});
}

window.addEventListener('keydown', (e) => {
  if (!running) return;
  if (e.target && e.target.tagName === 'SELECT') return;
  resumeAudio();
  if ((e.code === 'Enter' && e.altKey) || e.code === 'F11') { e.preventDefault(); toggleFullscreen(); return; }
  if (e.code === 'KeyP' || e.code === 'Pause') { e.preventDefault(); if (!e.repeat) togglePause(); return; }
  const k = keyMap[e.code];
  if (k !== undefined) {
    e.preventDefault();
    if (!e.repeat || k <= KEYS.JUMP) mod._web_key(k, 1);
  }
  const x = extraMap[e.code];
  if (x !== undefined) {
    if (e.code !== 'KeyE') e.preventDefault();
    if (!e.repeat) mod._web_key(x, 1);
  }
  if (!e.repeat) {
    // password entry: 0-9, A-F, backspace; also the 1/2/3 menu digits
    const m = /^(Digit|Numpad)([0-9])$/.exec(e.code);
    if (m) {
      mod._web_hex(48 + +m[2]);
      if (m[2] >= '1' && m[2] <= '3') mod._web_key(KEYS.D1 + (+m[2] - 1), 1);
      if (m[2] === '4') mod._web_key(KEYS.D4, 1);
    } else if (/^Key[A-F]$/.test(e.code)) mod._web_hex(e.code.charCodeAt(3));
    else if (e.code === 'Backspace') { e.preventDefault(); mod._web_hex(0x7f); }
  }
}, true);

window.addEventListener('keyup', (e) => {
  if (!running) return;
  const k = keyMap[e.code];
  if (k !== undefined) { e.preventDefault(); mod._web_key(k, 0); }
  const x = extraMap[e.code];
  if (x !== undefined) mod._web_key(x, 0);
  const m = /^(Digit|Numpad)([1-3])$/.exec(e.code);
  if (m) mod._web_key(KEYS.D1 + (+m[2] - 1), 0);
  if (/^(Digit|Numpad)4$/.test(e.code)) mod._web_key(KEYS.D4, 0);
}, true);

window.addEventListener('blur', () => {
  if (!running) return;
  for (let k = 0; k <= KEYS.LAST; k++) mod._web_key(k, 0);
  togglePause(true);
});
document.addEventListener('visibilitychange', () => { if (document.hidden) togglePause(true); });

// Gamepad (standard mapping): d-pad / left stick, A = fire, B = jump, Start = pause, Select = escape
const padState = {};
function pollGamepads() {
  if (running && navigator.getGamepads) {
    const pads = navigator.getGamepads();
    const want = {};
    for (const gp of pads) {
      if (!gp || !gp.connected) continue;
      const b = (i) => gp.buttons[i] && gp.buttons[i].pressed;
      const ax = gp.axes[0] || 0, ay = gp.axes[1] || 0;
      want[KEYS.LEFT] = want[KEYS.LEFT] || b(14) || ax < -0.4;
      want[KEYS.RIGHT] = want[KEYS.RIGHT] || b(15) || ax > 0.4;
      want[KEYS.UP] = want[KEYS.UP] || b(12) || ay < -0.5;
      want[KEYS.DOWN] = want[KEYS.DOWN] || b(13) || ay > 0.5;
      want[KEYS.FIRE] = want[KEYS.FIRE] || b(0) || b(2);
      want[KEYS.JUMP] = want[KEYS.JUMP] || b(1) || b(3);
      want[KEYS.ESCAPE] = want[KEYS.ESCAPE] || b(8);
      want[KEYS.LOOK] = want[KEYS.LOOK] || b(4) || b(5); // shoulder buttons: joystick button 2 (look ahead)
      want.start = want.start || b(9);
    }
    for (const k of [0, 1, 2, 3, 4, 5, 6, KEYS.LOOK]) {
      const v = !!want[k];
      if (padState[k] !== v) {
        if (padState[k] !== undefined || v) mod._web_key(k, v ? 1 : 0);
        padState[k] = v;
        if (v) resumeAudio();
      }
    }
    if (want.start && !padState.start) togglePause();
    padState.start = !!want.start;
  }
  requestAnimationFrame(pollGamepads);
}

// Touch controls
function setupTouch() {
  const pad = $('touch');
  if (!('ontouchstart' in window) && !navigator.maxTouchPoints) return;
  pad.hidden = false;
  const active = new Map(); // touch id -> key
  const keyAt = (x, y) => {
    const el = document.elementFromPoint(x, y);
    return el && el.dataset && el.dataset.key !== undefined ? +el.dataset.key : -1;
  };
  const refresh = () => {
    const down = new Set(active.values());
    pad.querySelectorAll('[data-key]').forEach((el) => {
      const k = +el.dataset.key;
      const on = down.has(k);
      if (el.classList.contains('on') !== on) {
        el.classList.toggle('on', on);
        if (running) mod._web_key(k, on ? 1 : 0);
      }
    });
  };
  const handle = (e) => {
    e.preventDefault();
    resumeAudio();
    for (const t of e.changedTouches) {
      if (e.type === 'touchend' || e.type === 'touchcancel') active.delete(t.identifier);
      else active.set(t.identifier, keyAt(t.clientX, t.clientY));
    }
    refresh();
  };
  ['touchstart', 'touchmove', 'touchend', 'touchcancel'].forEach((t) => pad.addEventListener(t, handle, { passive: false }));
  $('touch-pause').addEventListener('click', () => togglePause());
}

// ---------------------------------------------------------------- settings UI
function bindSettings() {
  const f = $('opt-filter'), a = $('opt-aspect'), w = $('opt-width'), j = $('opt-jump');
  f.value = settings.filter; a.value = settings.aspect; w.value = String(settings.width); j.checked = settings.jumpButton;
  f.addEventListener('change', () => { settings.filter = f.value; saveSettings(); renderer.setFilter(f.value); f.blur(); });
  a.addEventListener('change', () => { settings.aspect = a.value; saveSettings(); layout(); a.blur(); });
  w.addEventListener('change', () => {
    settings.width = +w.value; saveSettings(); w.blur();
    if (running) setStatus('A képszélesség az újraindítás után érvényes.');
  });
  j.addEventListener('change', () => { settings.jumpButton = j.checked; saveSettings(); });
  $('btn-fullscreen').addEventListener('click', toggleFullscreen);
  $('btn-forget').addEventListener('click', () => { if (confirm('Törlöd a böngészőből a betöltött játékfájlokat?')) forgetData(); });
}

// ---------------------------------------------------------------- boot
async function boot() {
  renderer = new Pre2Renderer($('screen'));
  renderer.setFilter(settings.filter);
  bindSettings();
  layout();
  new ResizeObserver(layout).observe($('stage'));

  mod = await createPre2({
    print: (t) => console.log(t),
    printErr: (t) => console.warn(t),
    presentFrame: (ptr, w, h) => {
      // an HD frame (upscaled per element by the engine) is only scaled to the canvas
      const hdFrame = w > screenW;
      const want = hdFrame && settings.filter === 'xbr' ? 'sharp' : settings.filter;
      if (renderer.filter !== want) renderer.setFilter(want);
      renderer.upload(mod.HEAPU8.subarray(ptr, ptr + w * h * 4), w, h);
    },
    onScreenSize: (w, h) => { screenW = w; screenH = h; layout(); },
    onMissingData: () => { running = false; document.body.classList.remove('playing'); $('overlay').hidden = false; showImport(); },
    onGameExit: () => { running = false; location.reload(); },
  });
  window.__pre2 = mod; // diagnostics
  // in-game SETTINGS > HD MODE: 0 off, 1 = 2x, 2 = 4x (per element, done by the engine)
  mod.getHdMode = () => (settings.hd | 0);
  mod.setHdMode = (mode) => { settings.hd = mode; saveSettings(); };
  mod.FS.mkdir(DATA_DIR);
  mod.FS.mount(mod.IDBFS, {}, DATA_DIR);
  await syncfs(true);

  $('pick-folder').addEventListener('change', (e) => onFilesChosen(e.target.files));
  $('pick-files').addEventListener('change', (e) => onFilesChosen(e.target.files));
  const drop = $('panel-import');
  drop.addEventListener('dragover', (e) => { e.preventDefault(); drop.classList.add('drag'); });
  drop.addEventListener('dragleave', () => drop.classList.remove('drag'));
  drop.addEventListener('drop', async (e) => {
    e.preventDefault(); drop.classList.remove('drag');
    onFilesChosen(await collectDropped(e.dataTransfer.items));
  });
  $('start').addEventListener('click', () => startGame(0));

  setupTouch();
  requestAnimationFrame(pollGamepads);
  if (hasData()) showReady(); else showImport();
  $('loading').hidden = true;

  // ?autostart (handy for testing)
  const q = new URLSearchParams(location.search);
  if (q.has('autostart') && hasData()) startGame(+q.get('level') || 0);
}

boot().catch((e) => { console.error(e); setStatus('Hiba: ' + e.message); });
